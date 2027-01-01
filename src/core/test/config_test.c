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
 * Checks the loader of core/config.c through cf_init(): NUL bytes in a line, the limit of the length of a line, the
 * configuration stages (their syntax, their version, and the start of each stage at its end, with the stages before a
 * stop left running), links to instances with long names that hold `/`, and the length of a log line. The schedules of
 * the tests run in their own tasks; a test triggers a schedule and waits for its run. Each schedule gets a period from
 * sch_manual, which never triggers it.
 */

#include "core/config.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/log.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/version.h"
#include "integration/stage.h"

#include "greatest.h"

#include <stdio.h>
#include <string.h>

/* Ticks to wait for a schedule task or the log task, both of a higher priority than the test task */
#define CONFIG_TEST_WAIT_TICKS 20

#define CONFIG_TEST_LOG_LINES 8

/* The last lines of the log, oldest first, written by the log task */
static char config_test_log[CONFIG_TEST_LOG_LINES][LOG_MAX_LEN + 1];
static int config_test_log_count;

static void config_test_log_handler(
    rtos_task_t *task,
    rtos_tick_t tick,
    const char *message,
    void *storage)
{
    if (config_test_log_count == CONFIG_TEST_LOG_LINES) {
        memmove(config_test_log[0], config_test_log[1], sizeof(config_test_log[0]) * (CONFIG_TEST_LOG_LINES - 1));
        config_test_log_count--;
    }
    snprintf(config_test_log[config_test_log_count], sizeof(config_test_log[0]), "%s", message);
    config_test_log_count++;
}

/**
 * Loads text as /int/boot.nfnet
 */
static int config_test_load(
    const char *text)
{
    return test_disk_load(text, strlen(text));
}

/**
 * Asserts a load stopped at a line, with its reason
 */
static enum greatest_test_res config_test_stop_at(
    uint32_t line,
    const char *reason)
{
    uint32_t stop_line = 0;

    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    ASSERT_STR_EQ(reason, identity_get_load_reason());
    ASSERT_STR_EQ("/int/boot.nfnet", identity_get_load_path(&stop_line));
    ASSERT_EQ_FMT(line, stop_line, "%u");
    PASS();
}

/**
 * Returns the output of a module of the last load, resolved the way a stage resolves its links
 */
static const float *config_test_output(
    const char *name)
{
    const float *out = NULL;

    if (lk_request(name, LK_TYPE_FLOAT, (const void **) &out) < 0 || lk_connect() < 0) {
        return NULL;
    }
    return out;
}

/**
 * Gives a schedule of a load stopped at `No period` a period source: the schedules stay from load to load, and the end
 * of a stage of a later load starts every schedule not started before
 */
static void config_test_give_period(
    const char *name)
{
    sc_configure_source(sc_get(name), 0.001f);
}

/**
 * Triggers a schedule and waits for its run; returns its runs after
 */
static uint32_t config_test_run(
    const char *name)
{
    sc_t *sched = sc_get(name);
    sc_timing_t timing;

    if (sched == NULL) {
        return UINT32_MAX;
    }
    sc_trigger(sched);
    rtos_delay(CONFIG_TEST_WAIT_TICKS);
    sc_get_timing(sched, &timing);
    return timing.runs;
}

TEST config_test_nul(
    void)
{
    static const char cfg[] = "begin n 0.1\nvar a int 0\0\nend n\n";

    ASSERT_EQ(-1, test_disk_load(cfg, sizeof(cfg) - 1));
    PASS();
}

/* Bytes outside ASCII are taken as they are: each counts once to the length of the line */
TEST config_test_bytes(
    void)
{
    char cfg[600];

    memset(cfg, 0xe9, sizeof(cfg));
    memcpy(cfg, "# ", 2);
    cfg[509] = '\n';
    ASSERT_EQ(0, test_disk_load(cfg, 510));
    PASS();
}

TEST config_test_line_limit(
    void)
{
    char cfg[600];

    memset(cfg, 'x', sizeof(cfg));
    /* 509 bytes before the newline fit; 510 do not */
    memcpy(cfg, "# ", 2);
    cfg[509] = '\n';
    ASSERT_EQ(0, test_disk_load(cfg, 510));
    cfg[509] = 'x';
    cfg[510] = '\n';
    ASSERT_EQ_FMT(-1, test_disk_load(cfg, 511), "%d");
    PASS();
}

/* The end line connects the links of the stage, initializes its clients and starts its schedules */
TEST config_test_stage_starts(
    void)
{
    const float *x;
    const float *y;

    ASSERT_EQ(
        0,
        config_test_load(
            "# Outside a stage: comments, empty lines\n"
            "\n"
            "begin st 0.1\n"
            "sch st_a 0\n"
            "mod - sch_manual st_a 1\n"
            "var k float 1\n"
            "mod x add_f st_a @k @k\n"
            "mod y add_f st_a x.out x.out\n"
            "end st\n"));
    ASSERT_EQ(IDENTITY_LOAD_COMPLETE, identity_get_load_state());
    ASSERT_EQ(1, identity_get_stages_started());
    x = config_test_output("x.out");
    y = config_test_output("y.out");
    ASSERT(x != NULL && y != NULL);
    ASSERT_EQ(0.0f, *y);
    ASSERT_EQ(1, config_test_run("st_a"));
    ASSERT_EQ(2.0f, *x);
    ASSERT_EQ(4.0f, *y);
    PASS();
}

TEST config_test_no_end(
    void)
{
    ASSERT_EQ(-1, config_test_load("begin ne 0.1\nvar k float 1\n"));
    CHECK_CALL(config_test_stop_at(1, "No end ne"));
    ASSERT_EQ(0, identity_get_stages_started());
    PASS();
}

TEST config_test_end_name(
    void)
{
    ASSERT_EQ(-1, config_test_load("begin en 0.1\nend x\n"));
    CHECK_CALL(config_test_stop_at(2, "End x, open en"));
    PASS();
}

TEST config_test_dup_name(
    void)
{
    ASSERT_EQ(-1, config_test_load("begin dn 0.1\nend dn\nbegin dn 0.1\nend dn\n"));
    CHECK_CALL(config_test_stop_at(3, "Dup stage dn"));
    ASSERT_EQ(1, identity_get_stages_started());
    PASS();
}

typedef struct {
    const char *name;
    const char *text;
    uint32_t line;
    const char *reason;
} config_test_reject_t;

static const config_test_reject_t config_test_rejects[] = {
    {"inc", "begin ib 0.1\ninc /int/x.nfnet\nend ib\n", 2, "Inc in stage"},
    {"mod", "mod - sch_manual a 1\n", 1, "Not in stage"},
    {"var", "begin ob 0.1\nend ob\nvar k float 1\n", 3, "Not in stage"},
    {"end", "end x\n", 1, "Not in stage"},
    {"nested", "begin nb 0.1\nbegin nc 0.1\n", 2, "Begin in stage"},
    {"args", "begin ab\n", 1, "Args 1, need 2"},
    {"unknown", "foo\n", 1, "Unknown instr foo"},
    {"empty name", "begin \"\" 0.1\n", 1, "Bad stage name"},
    {"space name", "begin \"a b\" 0.1\n", 1, "Bad stage name"},
    {"name 32", "begin aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 0.1\n", 1, "Bad stage name"},
    {"version 0.2", "begin vb 0.2\n", 1, "Version 0.2, need 0.1"},
    {"version 1.0", "begin vb 1.0\n", 1, "Version 1.0, need 0.1"},
    {"version 0", "begin vb 0\n", 1, "Bad version 0"},
    {"version 0.1.0", "begin vb 0.1.0\n", 1, "Bad version 0.1.0"},
    {"version a.b", "begin vb a.b\n", 1, "Bad version a.b"},
    {"version -0.1", "begin vb -0.1\n", 1, "Bad version -0.1"},
    {"version 0.", "begin vb 0.\n", 1, "Bad version 0."},
    {"version .1", "begin vb .1\n", 1, "Bad version .1"},
    /* Pins that the chip lacks: as a peripheral, and as the pin of one. The chip of this test has pin_a00 to pin_a15 */
    {"pin peripheral", "begin pa 0.1\nper p gpio_i12\nend pa\n", 2, "Unknown peripheral gpio_i12"},
    {"pin resource", "begin pb 0.1\nper p host_pins pin_i12 pin_none\nend pb\n", 2, "Bad resource pin_i12"},
    {"unknown var", "begin la 0.1\nsch la 0\nmod - sch_manual la 1\nmod - add_f la @k\nend la\n", 4, "Unknown @k"},
    {"type of var",
     "begin lb 0.1\nsch lb 0\nmod - sch_manual lb 1\nvar k bool true\nmod - sin_f lb @k\nend lb\n",
     5,
     "Bad type @k"},
    {"link name", "begin lc 0.1\nsch lc 0\nmod - sch_manual lc 1\nmod - sin_f lc x\nend lc\n", 4, "Bad name x"},
    {"source",
     "begin ld 0.1\nsch ld 0\nmod - sch_manual ld 1\nvar k float 1\nmod x sin_f ld @k\nmod x sin_f ld @k\nend ld\n",
     6,
     "Dup source x"},
};

TEST config_test_reject(
    const config_test_reject_t *test)
{
    ASSERT_EQ(-1, config_test_load(test->text));
    CHECK_CALL(config_test_stop_at(test->line, test->reason));
    PASS();
}

/**
 * Each number from 0 to one above that of the firmware, for both parts. A lower major version exists only from major
 * version 1 of the firmware on
 *
 * @verifies nffwplt-load-7@1
 */
TEST config_test_versions(
    void)
{
    char text[64];
    char reason[IDENTITY_REASON_SIZE];
    int major;
    int minor;

    for (major = 0; major <= VERSION_MAJOR + 1; major++) {
        for (minor = 0; minor <= VERSION_MINOR + 1; minor++) {
            snprintf(text, sizeof(text), "begin v %d.%d\nend v\n", major, minor);
            if (major == VERSION_MAJOR && minor <= VERSION_MINOR) {
                ASSERT_EQ(0, config_test_load(text));
                ASSERT_EQ(1, identity_get_stages_started());
            } else {
                snprintf(
                    reason, sizeof(reason), "Version %d.%d, need %d.%d", major, minor, VERSION_MAJOR, VERSION_MINOR);
                ASSERT_EQ(-1, config_test_load(text));
                CHECK_CALL(config_test_stop_at(1, reason));
                ASSERT_EQ(0, identity_get_stages_started());
            }
        }
    }
    PASS();
}

/**
 * An error in the first, a middle and the last line of the second of three stages: only the first one runs, and nothing
 * of the third one is there
 *
 * @verifies nffwplt-load-4@1
 */
TEST config_test_three_stages(
    char load,
    uint32_t line,
    const char *begin,
    const char *middle,
    const char *end)
{
    char text[512];
    char first[8];
    char second[8];
    uint32_t stopped = 0;
    const float *x;
    const float *y;
    lk_type_t type;

    snprintf(first, sizeof(first), "t%c_a", load);
    snprintf(second, sizeof(second), "t%c_b", load);
    snprintf(
        text,
        sizeof(text),
        "begin t1 0.1\nsch %s 0\nmod - sch_manual %s 1\nvar k float 1\nmod x add_f %s @k @k\nend t1\n"
        "%s\nsch %s 0\nmod - sch_manual %s 1\nmod y add_f %s @k\n%s\nmod z add_f %s @k\n%s\n"
        "begin t3 0.1\nsch t_third 0\nmod - sch_manual t_third 1\nmod w add_f t_third @k\nend t3\n",
        first,
        first,
        first,
        begin,
        second,
        second,
        second,
        middle,
        second,
        end);
    ASSERT_EQ(-1, config_test_load(text));
    ASSERT_EQ(IDENTITY_LOAD_STOP_CONFIG, identity_get_load_state());
    identity_get_load_path(&stopped);
    ASSERT_EQ_FMT(line, stopped, "%u");
    ASSERT_EQ(1, identity_get_stages_started());

    x = lk_find("x.out", &type);
    ASSERT(x != NULL);
    ASSERT_EQ(1, config_test_run(first));
    ASSERT_EQ(2.0f, *x);
    if (sc_get(second) != NULL) {
        y = lk_find("y.out", &type);
        ASSERT(y != NULL);
        config_test_run(second);
        ASSERT_EQ(0.0f, *y);
    }
    ASSERT_EQ(NULL, sc_get("t_third"));
    ASSERT_EQ(NULL, lk_find("w.out", &type));
    PASS();
}

TEST config_test_name_31(
    void)
{
    ASSERT_EQ(0, config_test_load("begin aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa 0.1\nend aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"));
    ASSERT_EQ(IDENTITY_LOAD_COMPLETE, identity_get_load_state());
    PASS();
}

/**
 * A link resolves at the end of its stage: an output of a later stage is unknown there
 *
 * @verifies nffwplt-link-3@1
 */
TEST config_test_link_later(
    void)
{
    ASSERT_EQ(
        -1,
        config_test_load(
            "begin l1 0.1\n"
            "sch ll_a 0\n"
            "mod - sch_manual ll_a 1\n"
            "mod y add_f ll_a z.out z.out\n"
            "end l1\n"
            "begin l2 0.1\n"
            "var k float 1\n"
            "mod z add_f ll_a @k @k\n"
            "end l2\n"));
    CHECK_CALL(config_test_stop_at(4, "Unknown z.out"));
    ASSERT_EQ(0, identity_get_stages_started());
    PASS();
}

/**
 * A schedule follows a running one of an earlier stage, and its modules link to outputs there; across files
 *
 * @verifies nffwplt-link-1@1
 */
TEST config_test_follow(
    void)
{
    static const char stage_2[] = "begin j2 0.1\nsch jn_b 1\nmod - sch_decim jn_a jn_b 2\n"
                                  "mod y add_f jn_b x.out x.out\nend j2\n";
    const float *x;
    const float *y;

    ASSERT_EQ(0, test_disk_file("/int/j2.nfnet", stage_2, sizeof(stage_2) - 1));
    ASSERT_EQ(
        0,
        config_test_load(
            "begin j1 0.1\n"
            "sch jn_a 0\n"
            "mod - sch_manual jn_a 1\n"
            "var k float 1\n"
            "mod x add_f jn_a @k @k\n"
            "end j1\n"
            "inc /int/j2.nfnet\n"));
    ASSERT_EQ(2, identity_get_stages_started());
    x = config_test_output("x.out");
    y = config_test_output("y.out");
    ASSERT(x != NULL && y != NULL);
    ASSERT_EQ(1, config_test_run("jn_a"));
    ASSERT_EQ(2.0f, *x);
    ASSERT_EQ(0.0f, *y);
    ASSERT_EQ(2, config_test_run("jn_a"));
    ASSERT_EQ(4.0f, *y);
    PASS();
}

static void config_test_writer_init(
    float period_sec,
    void *storage)
{
}

/* Within the run of the writer: the reader above it runs at once, then the writer stops for good */
static void config_test_writer_run(
    void *storage)
{
    sc_trigger(sc_get("lr_r"));
    *(float *) storage = *config_test_output("r.out");
    rtos_task_suspend_self();
}

/**
 * A schedule reads an output of another one: before the first run of that, in the middle of a run that it interrupts,
 * and while that run does not go on
 *
 * @verifies nffwplt-link-4@1
 */
TEST config_test_read_link(
    void)
{
    static float within;
    const float *r;
    float *k;
    int i;

    ASSERT_EQ(
        0,
        config_test_load(
            "begin lr 0.1\n"
            "sch lr_w 0\n"
            "mod - sch_manual lr_w 1\n"
            "sch lr_r 3\n"
            "mod - sch_manual lr_r 1\n"
            "var k float 2\n"
            "mod w add_f lr_w @k @k\n"
            "mod r add_f lr_r w.out @k\n"
            "end lr\n"));
    r = config_test_output("r.out");
    k = (float *) param_get_value_ptr(param_get("k"));
    ASSERT(r != NULL);
    ASSERT_EQ(1, config_test_run("lr_r"));
    ASSERT_EQ(2.0f, *r);

    ASSERT_EQ(0, sc_register_client(sc_get("lr_w"), config_test_writer_init, config_test_writer_run, &within));
    ASSERT_EQ(0, sc_start());
    /* The run of the writer never ends, so it does not count */
    ASSERT_EQ(0, config_test_run("lr_w"));
    ASSERT_EQ(6.0f, within);
    for (i = 0; i < 10; i++) {
        *k = (float) i;
        ASSERT_EQ(3 + i, config_test_run("lr_r"));
        ASSERT_EQ(4.0f + (float) i, *r);
    }
    PASS();
}

/**
 * A module joins no schedule of another stage, and is no source of one. The earlier stage runs on
 *
 * @verifies nffwplt-sch-8@1
 */
TEST config_test_other_stage(
    void)
{
    static const struct {
        const char *text;
        uint32_t line;
    } later[] = {
        {"begin o2 0.1\nvar ok float 1\nmod y add_f %s @ok @ok\nend o2\n", 7},
        {"begin o2 0.1\nsch ot_c 1\nmod - sch_decim ot_c %s 2\nend o2\n", 7},
    };
    char text[256];
    char name[8];
    char reason[32];
    size_t i;

    for (i = 0; i < sizeof(later) / sizeof(later[0]); i++) {
        int len;

        snprintf(name, sizeof(name), "ot_%u", (unsigned) i);
        len = snprintf(text, sizeof(text), "begin o1 0.1\nsch %s 0\nmod - sch_manual %s 1\nend o1\n", name, name);
        snprintf(&text[len], sizeof(text) - len, later[i].text, name);
        snprintf(reason, sizeof(reason), "Sch %s of other stage", name);
        ASSERT_EQ(-1, config_test_load(text));
        CHECK_CALL(config_test_stop_at(later[i].line, reason));
        ASSERT_EQ(1, identity_get_stages_started());
        ASSERT_EQ(1, config_test_run(name));
    }
    /* Later loads start all schedules */
    config_test_give_period("ot_c");
    PASS();
}

/* Each stage has the memory of its modules and parameters, across files; schedules and tasks are in none */
TEST config_test_stage_memory(
    void)
{
    static const char later[] = "begin m2 0.1\nvar my float 3\nend m2\n"
                                "begin m3 0.1\nvar mv float 2\nsch m_c 1\nmod - sch_decim m_a m_c 1000\n"
                                "mod mz add_f m_c @my @mv\nend m3\n";
    const uint16_t before = stage_get_count();
    stage_range_t range[3];
    lk_type_t type;
    int i;

    ASSERT_EQ(0, test_disk_file("/int/m2.nfnet", later, sizeof(later) - 1));
    ASSERT_EQ(
        0,
        config_test_load(
            "begin m1 0.1\n"
            "sch m_a 0\n"
            "mod - sch_manual m_a 1\n"
            "var mk float 1\n"
            "mod mx add_f m_a @mk @mk\n"
            "end m1\n"
            "inc /int/m2.nfnet\n"));
    ASSERT_EQ(before + 3, stage_get_count());

    ASSERT_EQ(before + 1, stage_get_by_address(lk_find("mx.out", &type)));
    ASSERT_EQ(before + 1, stage_get_by_address(lk_find("@mk", &type)));
    /* The name and the range of a parameter are not */
    ASSERT_EQ(0, stage_get_by_address(param_get("mk")));
    ASSERT_EQ(0, stage_get_by_address(param_get_name(param_get("mk"))));
    ASSERT_EQ(before + 2, stage_get_by_address(lk_find("@my", &type)));
    ASSERT_EQ(before + 3, stage_get_by_address(lk_find("mz.out", &type)));
    ASSERT_EQ(before + 3, stage_get_by_address(lk_find("@mv", &type)));
    ASSERT_EQ(0, stage_get_by_address(sc_get("m_a")));
    ASSERT_EQ(0, stage_get_by_address(sc_get("m_c")));

    for (i = 0; i < 3; i++) {
        range[i] = stage_get_range(before + 1 + i);
        ASSERT(range[i].start < range[i].end);
    }
    ASSERT_EQ(range[0].end, range[1].start);
    ASSERT_EQ(range[1].end, range[2].start);
    /* The stacks of the schedules are in the stages that define them */
    ASSERT(range[0].end - range[0].start > SYS_ALLOCATION_SC_STACK_WORDS * 4);
    ASSERT(range[1].end - range[1].start < SYS_ALLOCATION_SC_STACK_WORDS * 4);
    ASSERT(range[2].end - range[2].start > SYS_ALLOCATION_SC_STACK_WORDS * 4);
    PASS();
}

/* A rejected begin line starts no stage. A stage that stops keeps its number and its memory, and the next one follows */
TEST config_test_stage_memory_stopped(
    void)
{
    const uint16_t before = stage_get_count();
    stage_range_t stopped;
    stage_range_t next;

    ASSERT_EQ(-1, config_test_load("begin ms1 9.9\n"));
    ASSERT_EQ(before, stage_get_count());
    ASSERT_EQ(-1, config_test_load("begin ms2 0.1\nvar msv float 1\nmod x nothing\nend ms2\n"));
    ASSERT_EQ(before + 1, stage_get_count());
    ASSERT_EQ(0, config_test_load("begin ms3 0.1\nvar msw float 1\nend ms3\n"));
    ASSERT_EQ(before + 2, stage_get_count());

    stopped = stage_get_range(before + 1);
    next = stage_get_range(before + 2);
    ASSERT(stopped.start < stopped.end);
    ASSERT_EQ(stopped.end, next.start);
    ASSERT(next.start < next.end);
    PASS();
}

/* `/` in an instance name is part of the name: a link splits at the first `.`, within a stage */
TEST config_test_nested_name(
    void)
{
    const float *sum;
    const float *sine;

    ASSERT_EQ(
        0,
        config_test_load(
            "begin h1 0.1\n"
            "sch hn_a 0\n"
            "mod - sch_manual hn_a 1\n"
            "var k float 1\n"
            "mod gen/sum add_f hn_a @k @k\n"
            "mod gen/sin sin_f hn_a gen/sum.out\n"
            "end h1\n"));
    sum = config_test_output("gen/sum.out");
    sine = config_test_output("gen/sin.out");
    ASSERT(sum != NULL && sine != NULL);
    ASSERT_EQ(1, config_test_run("hn_a"));
    ASSERT_EQ(2.0f, *sum);
    ASSERT_IN_RANGE(0.9093f, *sine, 0.0001f);
    PASS();
}

/* A `var` of a stage of only `var` lines and an instance of an earlier stage serve a later stage */
TEST config_test_nested_later(
    void)
{
    const float *kp;
    const float *out;

    ASSERT_EQ(
        0,
        config_test_load(
            "begin vars 0.1\n"
            "var gen/omega float 6.25 -1000 1000\n"
            "end vars\n"
            "begin h2 0.1\n"
            "sch hl_a 0\n"
            "mod - sch_manual hl_a 1\n"
            "mod ctrl/roll/kp add_f hl_a @gen/omega @gen/omega\n"
            "end h2\n"
            "begin h3 0.1\n"
            "sch hl_b 1\n"
            "mod - sch_decim hl_a hl_b 1\n"
            "mod ctrl/out add_f hl_b ctrl/roll/kp.out ctrl/roll/kp.out\n"
            "end h3\n"));
    ASSERT_EQ(3, identity_get_stages_started());
    kp = config_test_output("ctrl/roll/kp.out");
    out = config_test_output("ctrl/out.out");
    ASSERT(kp != NULL && out != NULL);
    ASSERT_EQ(1, config_test_run("hl_a"));
    ASSERT_EQ(12.5f, *kp);
    ASSERT_EQ(25.0f, *out);
    PASS();
}

/* 62 bytes of 31 levels; one more byte makes a 64-byte name */
#define CONFIG_TEST_LEVELS "a/b/c/d/e/f/g/h/i/j/k/l/m/n/o/p/q/r/s/t/u/v/w/x/y/z/0/1/2/3/4/"
#define CONFIG_TEST_LONG_1 CONFIG_TEST_LEVELS "n1"
#define CONFIG_TEST_LONG_2 CONFIG_TEST_LEVELS "n2"

_Static_assert(
    sizeof(CONFIG_TEST_LONG_1) == 64 + 1,
    "Invalid length of long name");

/* Instance names are kept and compared whole, past the 31 characters of a task name */
TEST config_test_long_name(
    void)
{
    const float *x;
    const float *y;
    const float *diff;

    ASSERT_EQ(
        0,
        config_test_load(
            "begin h4 0.1\n"
            "sch ln_a 0\n"
            "mod - sch_manual ln_a 1\n"
            "var one float 1\n"
            "var two float 2\n"
            "mod " CONFIG_TEST_LONG_1 " add_f ln_a @one @one\n"
            "mod " CONFIG_TEST_LONG_2 " add_f ln_a @two @two\n"
            "mod diff sub_f ln_a " CONFIG_TEST_LONG_2 ".out " CONFIG_TEST_LONG_1 ".out\n"
            "end h4\n"));
    x = config_test_output(CONFIG_TEST_LONG_1 ".out");
    y = config_test_output(CONFIG_TEST_LONG_2 ".out");
    diff = config_test_output("diff.out");
    ASSERT(x != NULL && y != NULL && diff != NULL);
    ASSERT_EQ(1, config_test_run("ln_a"));
    ASSERT_EQ(2.0f, *x);
    ASSERT_EQ(4.0f, *y);
    ASSERT_EQ(2.0f, *diff);
    PASS();
}

/* @verifies nffwplt-link-3@1 */
TEST config_test_nested_unknown(
    void)
{
    ASSERT_EQ(
        -1,
        config_test_load(
            "begin h5 0.1\n"
            "sch hu_a 0\n"
            "mod - sch_manual hu_a 1\n"
            "var k float 1\n"
            "mod gen/sum add_f hu_a @k @k\n"
            "mod gen/sin sin_f hu_a gen/nosuch.out\n"
            "end h5\n"));
    CHECK_CALL(config_test_stop_at(6, "Unknown gen/nosuch.out"));
    PASS();
}

typedef struct {
    const char *name;
    /* Lines of stage 2 from line 12 on, after those of its schedule fs_a and of z, which reads y */
    const char *stage_2;
    uint32_t line;
    const char *reason;
} config_test_fail_t;

static const config_test_fail_t config_test_fails[] = {
    {"line", "mod - foo\n", 12, "Unknown type foo"},
    {"no end", "", 8, "No end f2"},
    {"link", "mod - add_f fs_a nosuch.out @k\nend f2\n", 12, "Unknown nosuch.out"},
    {"list link", "mod - add_f fs_a @k x.out nosuch.out\nend f2\n", 12, "Unknown nosuch.out"},
    {"list type", "mod b threshold_f fs_a @k 0 0\nmod - add_f fs_a @k x.out b.out\nend f2\n", 13, "Bad type b.out"},
    {"list var", "mod - or_b fs_a @k\nend f2\n", 12, "Bad type @k"},
    {"list and", "mod - and_b fs_a\nend f2\n", 12, "Args 3, need 4"},
    {"list or", "mod - or_b fs_a\nend f2\n", 12, "Args 3, need 4"},
    {"list alone", "mod - add_f\nend f2\n", 12, "Args 2, need 3"},
    {"no list", "mod - sub_f fs_a @k @k @k\nend f2\n", 12, "Args 6, need 5"},
    {"arming var", "var p arming 0\nend f2\n", 12, "Unknown type arming"},
    {"arming as float", "mod p arming_always fs_a\nmod - add_f fs_a p.out @k\nend f2\n", 13, "Bad type p.out"},
    {"arming as bool", "mod p arming_always fs_a\nmod - not_b fs_a p.out\nend f2\n", 13, "Bad type p.out"},
    {"arming record",
     "mod p arming_always fs_a\nmod r recorder fs_a int 1 4096 1 -\nmod - rec_b r p.out\nend f2\n",
     14,
     "Bad type p.out"},
    {"vector record",
     "mod c notch_coef_f fs_a @k 0.3 0.5\nmod v recorder fs_a int 1 4096 1 -\nmod - rec_f v c.coef\nend f2\n",
     14,
     "Bad type c.coef"},
    {"bool as arming",
     "mod b threshold_f fs_a @k 0 0\nmod - arming_to_bool fs_a b.out\nend f2\n",
     13,
     "Bad type b.out"},
    {"period", "sch fs_c 0\nend f2\n", 12, "No period fs_c"},
};

/**
 * Stage 1 starts and keeps running when stage 2 fails: its links are connected, its clients initialized, its
 * schedule runs. The schedule of stage 2, which follows that of stage 1, never runs.
 *
 * @verifies nffwplt-link-3@1
 * @verifies nffwplt-sch-2@1
 */
TEST config_test_fail(
    const config_test_fail_t *test)
{
    static int count;
    char text[512];
    char first[16];
    char sched[16];
    const float *x;
    const float *y;
    const float *z;
    char *at;

    /* Schedules of their own per load: f1_A to f1_Z, and fs_A to fs_Z in place of fs_a. The clients of a failed stage stay
     * in its schedule and initialize in a later load, so their constants fit the period of 1 s */
    snprintf(first, sizeof(first), "f1_%c", 'A' + count);
    snprintf(sched, sizeof(sched), "fs_%c", 'A' + count++);
    snprintf(
        text,
        sizeof(text),
        "begin f1 0.1\n"
        "sch %s 0\n"
        "mod - sch_manual %s 1\n"
        "var k float 1\n"
        "mod x add_f %s @k @k\n"
        "mod y add_f %s x.out x.out\n"
        "end f1\n"
        "begin f2 0.1\n"
        "sch %s 1\n"
        "mod - sch_manual %s 1\n"
        "mod z add_f %s y.out y.out\n"
        "%s",
        first,
        first,
        first,
        first,
        sched,
        sched,
        sched,
        test->stage_2);
    /* The schedule of the test case stands in for fs_a */
    for (at = strstr(text, "fs_a"); at != NULL; at = strstr(at, "fs_a")) {
        memcpy(at, sched, 4);
    }
    ASSERT_EQ(-1, config_test_load(text));
    if (strcmp(test->reason, "No period fs_c") == 0) {
        config_test_give_period("fs_c");
    }
    CHECK_CALL(config_test_stop_at(test->line, test->reason));
    ASSERT_EQ(1, identity_get_stages_started());
    x = config_test_output("x.out");
    y = config_test_output("y.out");
    z = config_test_output("z.out");
    ASSERT(x != NULL && y != NULL && z != NULL);
    ASSERT_EQ(1, config_test_run(first));
    ASSERT_EQ(2.0f, *x);
    ASSERT_EQ(4.0f, *y);
    ASSERT_EQ(0.0f, *z);
    PASS();
}

/**
 * Logs the degraded warning and the identity, and asserts the load line and the warning
 */
static enum greatest_test_res config_test_log_end(
    const char *warning,
    const char *load)
{
    int first = (warning != NULL) ? 1 : 0;
    char version[sizeof("version: 255.255")];

    rtos_delay(CONFIG_TEST_WAIT_TICKS);
    config_test_log_count = 0;
    identity_log_degraded();
    identity_log();
    rtos_delay(CONFIG_TEST_WAIT_TICKS);
    ASSERT_EQ(first + 5, config_test_log_count);
    if (warning != NULL) {
        ASSERT_STR_EQ(warning, config_test_log[0]);
    }
    snprintf(version, sizeof(version), "version: %d.%d", VERSION_MAJOR, VERSION_MINOR);
    ASSERT_STR_EQ(version, config_test_log[first + 1]);
    ASSERT_STR_EQ(load, config_test_log[first + 4]);
    PASS();
}

/**
 * Asserts that the log holds the line, after a delay for the log task
 */
static enum greatest_test_res config_test_log_has(
    const char *line)
{
    int i;

    rtos_delay(CONFIG_TEST_WAIT_TICKS);
    for (i = 0; i < config_test_log_count; i++) {
        if (0 == strcmp(line, config_test_log[i])) {
            PASS();
        }
    }
    FAILm(line);
}

/* A stop after a started stage warns with the stage that did not start; a stop before the first does not */
TEST config_test_degraded_log(
    void)
{
    config_test_log_count = 0;
    ASSERT_EQ(-1, config_test_load("begin d1 0.1\nend d1\nbegin d2 0.1\nmod - foo\n"));
    CHECK_CALL(config_test_log_has("loaded stage: d1"));
    CHECK_CALL(config_test_log_end(
        "WARNING: DEGRADED, stage d2 not started", "load: degraded, stop /int/boot.nfnet:4: Unknown type foo"));
    ASSERT_EQ(-1, config_test_load("begin d1 0.1\nend d1\nbegin d2 0.1\nsch dg_a 0\nend d2\n"));
    config_test_give_period("dg_a");
    CHECK_CALL(config_test_log_end(
        "WARNING: DEGRADED, stage d2 not started", "load: degraded, stop /int/boot.nfnet:4: No period dg_a"));
    ASSERT_EQ(-1, config_test_load("begin d1 0.1\nend d1\nbegin d2 0.1\n"));
    CHECK_CALL(config_test_log_end(
        "WARNING: DEGRADED, stage d2 not started", "load: degraded, stop /int/boot.nfnet:3: No end d2"));
    ASSERT_EQ(-1, config_test_load("begin d1 0.1\nend d1\nbegin d2 0.1\nend d2\nmod - foo\n"));
    CHECK_CALL(config_test_log_has("loaded stage: d2"));
    CHECK_CALL(config_test_log_end(
        "WARNING: DEGRADED, stop outside a stage", "load: degraded, stop /int/boot.nfnet:5: Not in stage"));
    ASSERT_EQ(-1, config_test_load("begin d1 0.1\nmod - foo\n"));
    CHECK_CALL(config_test_log_end(NULL, "load: stop /int/boot.nfnet:2: Unknown type foo"));
    PASS();
}

/**
 * Each broken link of a stage is logged with its line, in the included file that has it. The first one is the load status
 *
 * @verifies nffwplt-load-6@1
 */
TEST config_test_links_log(
    void)
{
    static const char included[] = "begin el 0.1\nsch el 0\nmod - sch_manual el 1\nmod a sin_f el no.out\n"
                                   "mod b threshold_f el a.out 0 0\nmod c sin_f el b.out\nend el\n";
    uint32_t line = 0;

    ASSERT_EQ(0, test_disk_file("/int/el.nfnet", included, sizeof(included) - 1));
    config_test_log_count = 0;
    ASSERT_EQ(-1, config_test_load("# First\ninc /int/el.nfnet\n"));
    CHECK_CALL(config_test_log_has("[config error]: /int/el.nfnet:4: Unknown no.out"));
    CHECK_CALL(config_test_log_has("[config error]: /int/el.nfnet:6: Bad type b.out"));
    ASSERT_STR_EQ("/int/el.nfnet", identity_get_load_path(&line));
    ASSERT_EQ_FMT(4, line, "%u");
    ASSERT_STR_EQ("Unknown no.out", identity_get_load_reason());
    ASSERT_STR_EQ("el", identity_get_load_stage());
    PASS();
}

/* log_println() keeps LOG_MAX_LEN characters of a line */
TEST config_test_log_line_length(
    void)
{
    char full[LOG_MAX_LEN + 1];
    char over[LOG_MAX_LEN + 2];

    memset(full, 'a', LOG_MAX_LEN - 1);
    full[LOG_MAX_LEN - 1] = 'b';
    full[LOG_MAX_LEN] = '\0';
    memcpy(over, full, LOG_MAX_LEN);
    over[LOG_MAX_LEN] = 'c';
    over[LOG_MAX_LEN + 1] = '\0';
    config_test_log_count = 0;
    log_println("%s", full);
    log_println("%s", over);
    rtos_delay(CONFIG_TEST_WAIT_TICKS);
    ASSERT_EQ(2, config_test_log_count);
    ASSERT_STR_EQ(full, config_test_log[0]);
    ASSERT_STR_EQ(full, config_test_log[1]);
    PASS();
}

/**
 * Two tags of one instance: only the second module is refused. Runs last: the log goes to stdout after
 *
 * @verifies nffwplt-per-2@1
 */
TEST config_test_peripheral_busy(
    void)
{
    ASSERT_EQ(
        -1,
        config_test_load(
            "begin pb 0.1\n"
            "per one host_stdio\n"
            "per two host_stdio\n"
            "mod - stdout one\n"
            "mod - stdout two\n"
            "end pb\n"));
    CHECK_CALL(config_test_stop_at(5, "Peripheral busy host_stdio"));
    PASS();
}

SUITE(config_suite)
{
    int i;

    RUN_TEST(config_test_nul);
    RUN_TEST(config_test_bytes);
    RUN_TEST(config_test_line_limit);
    RUN_TEST(config_test_log_line_length);
    RUN_TEST(config_test_stage_starts);
    RUN_TEST(config_test_no_end);
    RUN_TEST(config_test_end_name);
    RUN_TEST(config_test_dup_name);
    for (i = 0; i < (int) (sizeof(config_test_rejects) / sizeof(config_test_rejects[0])); i++) {
        greatest_set_test_suffix(config_test_rejects[i].name);
        RUN_TEST1(config_test_reject, &config_test_rejects[i]);
    }
    RUN_TEST(config_test_versions);
    greatest_set_test_suffix("first");
    RUN_TESTp(config_test_three_stages, 'f', 7, "begin t2 9.0", "", "end t2");
    greatest_set_test_suffix("middle");
    RUN_TESTp(config_test_three_stages, 'm', 11, "begin t2 0.1", "mod - nothing", "end t2");
    greatest_set_test_suffix("last");
    RUN_TESTp(config_test_three_stages, 'l', 13, "begin t2 0.1", "", "end other");
    RUN_TEST(config_test_name_31);
    RUN_TEST(config_test_link_later);
    RUN_TEST(config_test_follow);
    RUN_TEST(config_test_read_link);
    RUN_TEST(config_test_other_stage);
    RUN_TEST(config_test_stage_memory);
    RUN_TEST(config_test_stage_memory_stopped);
    RUN_TEST(config_test_nested_name);
    RUN_TEST(config_test_nested_later);
    RUN_TEST(config_test_long_name);
    RUN_TEST(config_test_nested_unknown);
    for (i = 0; i < (int) (sizeof(config_test_fails) / sizeof(config_test_fails[0])); i++) {
        greatest_set_test_suffix(config_test_fails[i].name);
        RUN_TEST1(config_test_fail, &config_test_fails[i]);
    }
    RUN_TEST(config_test_links_log);
    RUN_TEST(config_test_degraded_log);
    RUN_TEST(config_test_peripheral_busy);
}

GREATEST_MAIN_DEFS();

static void config_test_task(
    void *storage)
{
    static log_output_t output;
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    log_register(&output, config_test_log_handler, NULL);
    RUN_SUITE(config_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, config_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
