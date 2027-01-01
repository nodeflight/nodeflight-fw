/*
 * NodeFlight - platform for embedded control systems
 * Copyright (C) Max Sikström
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * Checks what the loader of core/config.c makes of a file: the items that its lines name and no other ones, the files
 * that it includes from two disks, the time at which its nodes start, the peripheral and the period that a node gets,
 * and the identity of the lines and of the firmware. The disk "ext" signals a schedule at each read of the loader.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/heap.h"
#include "integration/stage.h"
#include "lib/strops.h"

#include "greatest.h"

#include <elf.h>
#include <fcntl.h>
#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* Longest wait for a schedule task or the log task */
#define LOAD_TEST_LIMIT_TICKS 2000

static uint8_t load_test_ext_data[TEST_DISK_SECTORS * FF_MAX_SS];

/* While it is set, each read of the disk "ext" signals the schedule of this name */
static const char *load_test_signalled;
/* The reads with the schedule there, those of them with the node there, and those with a value of the node */
static int load_test_signals;
static int load_test_nodes;
static int load_test_values;

static int load_test_ext_read(
    void *storage,
    uint8_t *dst,
    uint32_t sector,
    uint32_t count)
{
    sc_t *sched = (load_test_signalled != NULL) ? sc_get(load_test_signalled) : NULL;
    const float *out;
    lk_type_t type;

    if (sched != NULL) {
        sc_trigger(sched);
        load_test_signals++;
        out = lk_find("node.out", &type);
        load_test_nodes += out != NULL;
        load_test_values += out != NULL && *out != 0.0f;
    }
    return test_disk_read(storage, dst, sector, count);
}

/**
 * Mounts the disk "ext"
 */
static bool load_test_ext_start(
    void)
{
    static const disk_driver_t driver = {
        .read_only = false,
        .initialize = test_disk_initialize,
        .is_ready = test_disk_is_ready,
        .read = load_test_ext_read,
        .write = test_disk_write,
        .sync = test_disk_sync,
        .get_sector_count = test_disk_get_sector_count,
    };
    static BYTE work[FF_MAX_SS];
    const MKFS_PARM parm = {.fmt = FM_FAT};

    return disk_access_register(&driver, "ext", load_test_ext_data) == 0 &&
           f_mkfs("/ext", &parm, work, sizeof(work)) == FR_OK;
}

static int load_test_load(
    const char *text)
{
    return test_disk_load(text, strlen(text));
}

/**
 * Signals a schedule once, and waits for the end of the run
 */
static bool load_test_run(
    const char *name)
{
    sc_t *sched = sc_get(name);
    sc_timing_t before;
    sc_timing_t after;
    int i;

    sc_get_timing(sched, &before);
    sc_trigger(sched);
    for (i = 0; i < LOAD_TEST_LIMIT_TICKS; i++) {
        sc_get_timing(sched, &after);
        if (after.runs != before.runs) {
            return after.runs == before.runs + 1;
        }
        rtos_delay(1);
    }
    return false;
}

typedef struct {
    const char *name;
    const char *text;
    /* What the load adds */
    int stages;
    int schedules;
    int params;
    bool peripheral;
    bool node;
    bool link;
} load_test_items_t;

static const load_test_items_t load_test_items[] = {
    {.name = "empty", .text = ""},
    {.name = "comment", .text = "# begin x 0.1\n\n   \n# mod n not_b s @v\n"},
    {.name = "stage", .text = "begin i1 0.1\nend i1\n", .stages = 1},
    {.name = "parameter", .text = "begin i2 0.1\nvar v bool true\nend i2\n", .stages = 1, .params = 1},
    {.name = "peripheral", .text = "begin i3 0.1\nper p host_stdio\nend i3\n", .stages = 1, .peripheral = true},
    {.name = "schedule",
     .text = "begin i4 0.1\nsch i_a 0\nmod - sch_manual i_a 100\nend i4\n",
     .stages = 1,
     .schedules = 1},
    {.name = "node",
     .text = "begin i5 0.1\nsch i_b 0\nmod - sch_manual i_b 100\nvar v bool true\nmod n not_b i_b @v\nend i5\n",
     .stages = 1,
     .schedules = 1,
     .params = 1,
     .node = true},
    {.name = "link",
     .text = "begin i6 0.1\nsch i_c 0\nmod - sch_manual i_c 100\nvar v bool false\nmod n not_b i_c @v\n"
             "mod m and_b i_c n.out\nend i6\n",
     .stages = 1,
     .schedules = 1,
     .params = 1,
     .node = true,
     .link = true},
};
#define LOAD_TEST_ITEMS (sizeof(load_test_items) / sizeof(load_test_items[0]))

/**
 * Each load adds the items of its lines. A load without a stage also takes no memory
 *
 * @verifies nffwplt-load-1@1
 */
TEST load_test_named(
    const load_test_items_t *items)
{
    const int schedules = sc_get_count();
    const int stages = stage_get_count();
    const uint32_t usage = heap_get_usage();
    lk_type_t type;

    ASSERT_EQ(0, load_test_load(items->text));
    ASSERT_EQ(items->schedules, sc_get_count() - schedules);
    ASSERT_EQ(items->stages, stage_get_count() - stages);
    ASSERT_EQ(items->stages, identity_get_stages_started());
    ASSERT_EQ(items->params, param_get_count());
    ASSERT_EQ(items->peripheral, cf_get_pp_config("p") != NULL);
    ASSERT_EQ(items->node, lk_find("n.out", &type) != NULL);
    ASSERT_EQ(items->link, lk_find("m.out", &type) != NULL);
    if (items->stages == 0) {
        ASSERT_EQ(usage, heap_get_usage());
    }
    if (items->link) {
        const bool *out = lk_find("m.out", &type);

        ASSERT_FALSE(*out);
        ASSERT(load_test_run("i_c"));
        ASSERT(*out);
    }
    PASS();
}

/**
 * A file on the other disk names the third one. A fourth one that no file names stays out
 *
 * @verifies nffwplt-load-2@1
 */
TEST load_test_files(
    void)
{
    static const char second[] = "begin f2 0.1\nvar second int 2\nend f2\ninc /int/third.nfnet\n";
    static const char third[] = "begin f3 0.1\nvar third int 3\nend f3\n";
    static const char fourth[] = "begin f4 0.1\nvar fourth int 4\nend f4\n";

    ASSERT_EQ(0, test_disk_file("/ext/second.nfnet", second, sizeof(second) - 1));
    ASSERT_EQ(0, test_disk_file("/int/third.nfnet", third, sizeof(third) - 1));
    ASSERT_EQ(0, test_disk_file("/ext/fourth.nfnet", fourth, sizeof(fourth) - 1));
    /* What an automatic search could take */
    ASSERT_EQ(0, test_disk_file("/ext/boot.nfnet", fourth, sizeof(fourth) - 1));
    ASSERT_EQ(0, load_test_load("begin f1 0.1\nvar first int 1\nend f1\ninc /ext/second.nfnet\n"));
    ASSERT_EQ(3, identity_get_stages_started());
    ASSERT_EQ(3, param_get_count());
    ASSERT_EQ(1, param_get_value(param_get("first")).i);
    ASSERT_EQ(2, param_get_value(param_get("second")).i);
    ASSERT_EQ(3, param_get_value(param_get("third")).i);
    PASS();
}

/* More than the sector that FatFs reads at a time, in lines within the limit */
#define LOAD_TEST_COMMENT "# 3456789 123456789 123456789 123456789 123456789 123456789 123456789 123456789 1234567\n"
#define LOAD_TEST_COMMENTS                                                                                      \
    LOAD_TEST_COMMENT LOAD_TEST_COMMENT LOAD_TEST_COMMENT LOAD_TEST_COMMENT LOAD_TEST_COMMENT LOAD_TEST_COMMENT \
        LOAD_TEST_COMMENT

/**
 * Each read of the file signals the schedule. The stage has no end, so the node has no run at any of them
 *
 * @verifies nffwplt-load-3@1
 */
TEST load_test_start_time(
    void)
{
    static const char text[] = "begin t1 0.1\nsch t_a 0\nmod - sch_manual t_a 100\nvar k float 1\n" LOAD_TEST_COMMENTS
                               "mod node add_f t_a @k @k\n" LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS
                               "mod other add_f t_a node.out\n" LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS;
    const float *out;
    sc_timing_t timing;
    lk_type_t type;

    ASSERT_EQ(0, test_disk_file("/ext/time.nfnet", text, sizeof(text) - 1));
    load_test_signalled = "t_a";
    ASSERT_EQ(-1, load_test_load("inc /ext/time.nfnet\n"));
    load_test_signalled = NULL;
    ASSERT_GT(load_test_nodes, 3);
    ASSERT_GT(load_test_signals, load_test_nodes);
    ASSERT_EQ(0, load_test_values);
    out = lk_find("node.out", &type);
    ASSERT(out != NULL);
    sc_trigger(sc_get("t_a"));
    rtos_delay(20);
    ASSERT_EQ(0.0f, *out);
    sc_get_timing(sc_get("t_a"), &timing);
    ASSERT_EQ(0, timing.runs);
    PASS();
}

/**
 * As load_test_start_time(), with the end of the stage, and a later stage in the file: the node runs from the end on
 *
 * @verifies nffwplt-load-3@1
 */
TEST load_test_start_running(
    void)
{
    static const char text[] = "begin u1 0.1\nsch u_a 0\nmod - sch_manual u_a 100\nvar k float 1\n"
                               "mod node add_f u_a @k @k\n" LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS "end u1\n"
                               "begin u2 0.1\n" LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS LOAD_TEST_COMMENTS "end u2\n";

    ASSERT_EQ(0, test_disk_file("/ext/running.nfnet", text, sizeof(text) - 1));
    load_test_nodes = 0;
    load_test_values = 0;
    load_test_signalled = "u_a";
    ASSERT_EQ(0, load_test_load("inc /ext/running.nfnet\n"));
    load_test_signalled = NULL;
    ASSERT_EQ(2, identity_get_stages_started());
    /* The reads within the first stage, then those within the second one, from the run of the first of them on */
    ASSERT_GT(load_test_values, 0);
    ASSERT_GT(load_test_nodes - load_test_values, 1);
    PASS();
}

/**
 * The signals have other times than the rate of the schedule says. A node has the nominal period before the first run,
 * and calculates with it
 *
 * @verifies nffwplt-time-2@1
 */
TEST load_test_period(
    void)
{
    static const int delays[] = {1, 9, 2, 30, 1, 5};
    const float *own;
    const float *followed;
    const float *own_sum;
    const float *followed_sum;
    lk_type_t type;
    size_t i;

    ASSERT_EQ(
        0,
        load_test_load(
            "begin p1 0.1\nsch p_a 0\nsch p_b 1\nmod - sch_manual p_a 250\nmod - sch_decim p_a p_b 3\n"
            "var one float 1\nmod own time_diff_f p_a\nmod followed time_diff_f p_b\n"
            "mod own_sum int_f p_a @one\nmod followed_sum int_f p_b @one\nend p1\n"));
    own = lk_find("own.out", &type);
    followed = lk_find("followed.out", &type);
    own_sum = lk_find("own_sum.out", &type);
    followed_sum = lk_find("followed_sum.out", &type);
    ASSERT(own != NULL && followed != NULL && own_sum != NULL && followed_sum != NULL);
    ASSERT_IN_RANGE(0.004f, *own, 1e-9f);
    ASSERT_IN_RANGE(0.012f, *followed, 1e-9f);
    ASSERT_EQ(0.0f, *own_sum);
    for (i = 0; i < sizeof(delays) / sizeof(delays[0]); i++) {
        rtos_delay(delays[i]);
        ASSERT(load_test_run("p_a"));
    }
    ASSERT_IN_RANGE(6 * 0.004f, *own_sum, 1e-7f);
    ASSERT_IN_RANGE(2 * 0.012f, *followed_sum, 1e-7f);
    PASS();
}

/**
 * The same `mod` line, in two files that give the name of its port to a socket and to the standard output: the node
 * takes the data of the socket, and with the other file no other node gets the standard output
 *
 * @verifies nffwplt-per-1@1
 */
TEST load_test_peripheral(
    void)
{
    static const char node[] = "mod rx crsf port - 250\n";
    /* Link statistics with a link quality of 99 %, from crsf_test.c */
    static const uint8_t frame[] = {0xc8, 0x0c, 0x14, 0x3c, 0x46, 0x63, 0xfb, 0x01, 0x06, 0x03, 0x32, 0x64, 0x0a, 0xa1};
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    char text[256];
    const float *quality;
    lk_type_t type;
    int sock;
    int i;

    snprintf(addr.sun_path, sizeof(addr.sun_path), "/tmp/load_test.%d", (int) getpid());
    setenv("NODEFLIGHT_NFCP", addr.sun_path, 1);

    snprintf(text, sizeof(text), "begin n1 0.1\nper port host_socket\n%send n1\n", node);
    ASSERT_EQ(0, load_test_load(text));
    quality = lk_find("rx.link_quality", &type);
    ASSERT(quality != NULL);
    sock = socket(AF_UNIX, SOCK_STREAM, 0);
    ASSERT_EQ(0, connect(sock, (const struct sockaddr *) &addr, sizeof(addr)));
    unlink(addr.sun_path);
    ASSERT_EQ(sizeof(frame), write(sock, frame, sizeof(frame)));
    for (i = 0; i < LOAD_TEST_LIMIT_TICKS && *(volatile const float *) quality != 99.0f; i++) {
        rtos_delay(1);
    }
    ASSERT_EQ(99.0f, *quality);

    snprintf(
        text,
        sizeof(text),
        "begin n1 0.1\nper port host_stdio\n%sper other host_stdio\nmod - stdout other\nend n1\n",
        node);
    ASSERT_EQ(-1, load_test_load(text));
    ASSERT_STR_EQ("Peripheral busy host_stdio", identity_get_load_reason());
    ASSERT(lk_find("rx.link_quality", &type) != NULL);
    close(sock);
    PASS();
}

/* The lines of a file; no two neighbours and no two words are equal, so each change gives another file */
static const char *const load_test_lines[] = {
    "begin main 0.1",
    "per port host_stdio",
    "sch fast 1",
    "mod - sch_manual fast 8000",
    "var gain float 0.5 -1 1",
    "mod filter lowpass_f fast @gain 200",
    "mod sum add_f fast filter.out @gain",
    "end main",
};
#define LOAD_TEST_LINES (sizeof(load_test_lines) / sizeof(load_test_lines[0]))

#define LOAD_TEST_IDENTITIES 64
static uint8_t load_test_identities[LOAD_TEST_IDENTITIES][SHA256_SIZE];
static int load_test_identity_count;

/**
 * Loads the text and stores its identity
 *
 * @return true if it differs from all identities before
 */
static bool load_test_identity_is_new(
    const char *text)
{
    int i;

    /* A changed word can end the load. The identity covers the lines up to there, of which the last one differs */
    load_test_load(text);
    memcpy(load_test_identities[load_test_identity_count], identity_get_config_digest(), SHA256_SIZE);
    for (i = 0; i < load_test_identity_count; i++) {
        if (memcmp(load_test_identities[i], load_test_identities[load_test_identity_count], SHA256_SIZE) == 0) {
            return false;
        }
    }
    load_test_identity_count++;
    return true;
}

/**
 * Passes the lines to the identity, as the loader does with the lines that it accepts, and compares as
 * load_test_identity_is_new()
 *
 * @param changed_line line with another word, or -1
 * @param changed_word the word, which gets one more character
 */
static bool load_test_lines_are_new(
    const char *const *lines,
    int count,
    int changed_line,
    int changed_word)
{
    char text[128];
    char changed[32];
    char *argv[16];
    int argc;
    int line;
    int i;

    identity_init();
    for (line = 0; line < count; line++) {
        snprintf(text, sizeof(text), "%s", lines[line]);
        argc = strops_split_argv(text, argv, 15);
        if (line == changed_line) {
            snprintf(changed, sizeof(changed), "%s1", argv[changed_word]);
            argv[changed_word] = changed;
        }
        identity_config_line(argc, argv);
    }
    identity_load_complete();
    memcpy(load_test_identities[load_test_identity_count], identity_get_config_digest(), SHA256_SIZE);
    for (i = 0; i < load_test_identity_count; i++) {
        if (memcmp(load_test_identities[i], load_test_identities[load_test_identity_count], SHA256_SIZE) == 0) {
            return false;
        }
    }
    load_test_identity_count++;
    return true;
}

/**
 * Changes each word, swaps each two neighbours, and adds a line at each place
 *
 * @verifies nffwplt-id-1@1
 */
TEST load_test_identity_words(
    void)
{
    const char *lines[LOAD_TEST_LINES + 1];
    int line;
    int word;

    load_test_identity_count = 0;
    ASSERT(load_test_lines_are_new(load_test_lines, LOAD_TEST_LINES, -1, 0));
    /* The comparison finds an equal one */
    ASSERT_FALSE(load_test_lines_are_new(load_test_lines, LOAD_TEST_LINES, -1, 0));
    for (line = 0; line < (int) LOAD_TEST_LINES; line++) {
        const char *at = load_test_lines[line];

        for (word = 0; at != NULL; word++) {
            ASSERT(load_test_lines_are_new(load_test_lines, LOAD_TEST_LINES, line, word));
            at = strchr(at, ' ');
            at = (at != NULL) ? at + 1 : NULL;
        }
    }
    for (line = 0; line + 1 < (int) LOAD_TEST_LINES; line++) {
        memcpy(lines, load_test_lines, sizeof(load_test_lines));
        lines[line] = load_test_lines[line + 1];
        lines[line + 1] = load_test_lines[line];
        ASSERT(load_test_lines_are_new(lines, LOAD_TEST_LINES, -1, 0));
    }
    for (line = 0; line <= (int) LOAD_TEST_LINES; line++) {
        memcpy(lines, load_test_lines, line * sizeof(lines[0]));
        lines[line] = "var more int 1";
        memcpy(&lines[line + 1], &load_test_lines[line], (LOAD_TEST_LINES - line) * sizeof(lines[0]));
        ASSERT(load_test_lines_are_new(lines, LOAD_TEST_LINES + 1, -1, 0));
    }
    /* The same characters in other words */
    lines[0] = "sch ab c";
    ASSERT(load_test_lines_are_new(lines, 1, -1, 0));
    lines[0] = "sch a bc";
    ASSERT(load_test_lines_are_new(lines, 1, -1, 0));
    PASS();
}

/**
 * The same through files: comments and spaces give the same identity
 *
 * @verifies nffwplt-id-1@1
 */
TEST load_test_identity_files(
    void)
{
    load_test_identity_count = 0;
    ASSERT(load_test_identity_is_new("begin d 0.1\nvar a int 1\nvar b int 2\nend d\n"));
    ASSERT_EQ(IDENTITY_LOAD_COMPLETE, identity_get_load_state());
    ASSERT_FALSE(
        load_test_identity_is_new("# Text\nbegin d 0.1\n\n  var a  int 1\n# var c int 3\nvar b int 2 \nend d\n# x\n"));
    ASSERT(load_test_identity_is_new("begin d 0.1\nvar a int 3\nvar b int 2\nend d\n"));
    ASSERT(load_test_identity_is_new("begin d 0.1\nvar b int 2\nvar a int 1\nend d\n"));
    ASSERT(load_test_identity_is_new("begin d 0.1\nvar a int 1\nvar b int 2\nvar c int 3\nend d\n"));
    ASSERT(load_test_identity_is_new("begin d 0.1\nvar a int 1\nend d\n"));
    ASSERT(load_test_identity_is_new("begin d 0.0\nvar a int 1\nvar b int 2\nend d\n"));
    PASS();
}

/**
 * Finds the build ID in the notes of the file of this program. The linker makes it from the content of the program
 *
 * @return its length, or 0
 */
static uint32_t load_test_file_build_id(
    uint8_t *id,
    uint32_t size)
{
    uint32_t found = 0;
    ElfW(Ehdr) head;
    int fd = open("/proc/self/exe", O_RDONLY);
    int i;

    if (fd < 0 || pread(fd, &head, sizeof(head), 0) != sizeof(head)) {
        return 0;
    }
    for (i = 0; i < head.e_phnum; i++) {
        ElfW(Phdr) segment;
        ElfW(Nhdr) note;
        uint64_t at;

        if (pread(fd, &segment, sizeof(segment), head.e_phoff + i * sizeof(segment)) != sizeof(segment) ||
            segment.p_type != PT_NOTE) {
            continue;
        }
        for (at = segment.p_offset; at < segment.p_offset + segment.p_filesz;
             at += sizeof(note) + ((note.n_namesz + 3) & ~3u) + ((note.n_descsz + 3) & ~3u)) {
            if (pread(fd, &note, sizeof(note), at) != sizeof(note)) {
                break;
            }
            if (note.n_type == NT_GNU_BUILD_ID && note.n_namesz == 4 && note.n_descsz <= size &&
                pread(fd, id, note.n_descsz, at + sizeof(note) + 4) == (ssize_t) note.n_descsz) {
                found = note.n_descsz;
            }
        }
    }
    close(fd);
    return found;
}

/* @verifies nffwplt-id-1@1 */
TEST load_test_identity_firmware(
    void)
{
    uint8_t file[32];
    const uint8_t *id = NULL;

    ASSERT_EQ(20, load_test_file_build_id(file, sizeof(file)));
    ASSERT_EQ(20, identity_get_build_id(&id));
    ASSERT_MEM_EQ(file, id, 20);
    PASS();
}

SUITE(load_suite)
{
    size_t i;

    for (i = 0; i < LOAD_TEST_ITEMS; i++) {
        greatest_set_test_suffix(load_test_items[i].name);
        RUN_TESTp(load_test_named, &load_test_items[i]);
    }
    RUN_TEST(load_test_files);
    RUN_TEST(load_test_start_time);
    RUN_TEST(load_test_start_running);
    RUN_TEST(load_test_period);
    RUN_TEST(load_test_identity_words);
    RUN_TEST(load_test_identity_files);
    RUN_TEST(load_test_identity_firmware);
    RUN_TEST(load_test_peripheral);
}

GREATEST_MAIN_DEFS();

static void load_test_task(
    void *storage)
{
    if (!test_disk_start() || !load_test_ext_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(load_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    sc_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, load_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
