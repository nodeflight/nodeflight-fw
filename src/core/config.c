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

#include "core/config.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/link.h"
#include "core/module.h"
#include "core/param.h"
#include "core/peripheral.h"
#include "core/scheduler.h"
#include "core/log.h"
#include "core/version.h"
#include "integration/heap.h"
#include "integration/rtos.h"
#include "integration/stage.h"
#include "integration/sys_allocation.h"
#include "lib/strops.h"
#include "core/map.h"
#include "core/str_dup.h"

#include "tinyprintf.h"

#include <stdarg.h>
#include <stdbool.h>
#include <string.h>

#define DEBUG_CONFIG 1

#if DEBUG_CONFIG
#define D_CONFIG_PRINTLN(...) log_synced_println(__VA_ARGS__);
#else
#define D_CONFIG_PRINTLN(...) \
    do {                      \
    } while (0)
#endif

#define CONFIG_PATH_QUEUE_LENGTH 16

/* Static: the heap never frees, so a buffer allocated for loading would stay allocated */
#define LINEBUF_MAX      509
#define LINEBUF_NUM_ARGS 32

/* Bytes of a stage name, with the terminator */
#define CF_STAGE_NAME_SIZE 32

typedef enum {
    CF_STAGE_OUTSIDE,
    CF_STAGE_OPEN,
} cf_stage_tag_t;

/* The position of the loader relative to the stages; the member in use follows from tag */
typedef struct {
    cf_stage_tag_t tag;
    union {
        /* CF_STAGE_OPEN */
        struct {
            char name[CF_STAGE_NAME_SIZE];
            /* Of the begin line: the location of the error when the file ends inside the stage */
            uint32_t line;
        } open;
    } u;
} cf_stage_t;

static const char *cf_path_queue[CONFIG_PATH_QUEUE_LENGTH];
static int cf_queue_head;
static int cf_queue_tail;

/* Location of the line being loaded. The path is that of all lines of a stage, which cannot include a file */
static const char *cf_cur_path;
static uint32_t cf_cur_line;

/* With the newline and the terminator */
static char cf_linebuf[LINEBUF_MAX + 2];
static file_t *cf_file;
static map_t cf_peripherals;

static cf_stage_t cf_stage;
/* Names of the stages begun in the load: a name is unique over the whole load */
static map_t cf_stage_names;

static void cf_report(
    uint32_t line,
    const char *fmt,
    va_list ap)
{
    char reason[LOG_MAX_LEN + 1];

    tfp_vsnprintf(reason, sizeof(reason), fmt, ap);
    log_synced_println("[config error]: %s:%lu: %s", cf_cur_path, (unsigned long) line, reason);
    identity_load_stop_config(cf_cur_path, line, reason, (cf_stage.tag == CF_STAGE_OPEN) ? cf_stage.u.open.name : NULL);
}

void cf_error(
    const char *fmt,
    ...)
{
    va_list ap;

    va_start(ap, fmt);
    cf_report(cf_cur_line, fmt, ap);
    va_end(ap);
}

void cf_error_at(
    uint32_t line,
    const char *fmt,
    ...)
{
    va_list ap;

    va_start(ap, fmt);
    cf_report(line, fmt, ap);
    va_end(ap);
}

uint32_t cf_get_line(
    void)
{
    return cf_cur_line;
}

/**
 * Reports a line that needs more memory or kernel objects than are left, before the errors that follow from it
 */
static void cf_out_of_memory(
    rtos_limit_t limit,
    size_t count)
{
    if (limit == RTOS_LIMIT_LOAD) {
        /* Of any task, and no line of the configuration has caused it: no cf_error(), and no wait for the log */
        log_println("[memory error]: Request after load: %lu B", (unsigned long) count);
        return;
    }
    if (limit == RTOS_LIMIT_OBJECTS) {
        cf_error("Kernel objects >%lu", (unsigned long) count);
        return;
    }
    cf_error(
        "Out of memory: %lu B, left %lu B",
        (unsigned long) count,
        (unsigned long) (heap_get_size() - heap_get_usage()));
}

int cf_parse_value(
    lk_type_t type,
    const char *word,
    void *value)
{
    switch (type) {
    case LK_TYPE_FLOAT:
        if (strops_parse_float(word, value) < 0) {
            cf_error("Bad float %s", word);
            return -1;
        }
        return 0;

    case LK_TYPE_INT:
        if (strops_parse_int(word, value) < 0) {
            cf_error("Bad int %s", word);
            return -1;
        }
        return 0;

    case LK_TYPE_BOOL:
        if (strops_cmp(word, "true") != 0 && strops_cmp(word, "false") != 0) {
            cf_error("Bad bool %s", word);
            return -1;
        }
        *(bool *) value = word[0] == 't';
        return 0;

    case LK_TYPE_NULL:
    case LK_TYPE_ARMING:
    case LK_TYPE_HEARTBEAT:
    case LK_TYPE_FLOAT_VECTOR_BASE:
    case LK_TYPE_FLOAT_VECTOR_LAST:
        break;
    }
    cf_error("Invalid const type %d", (int) type);
    return -1;
}

/**
 * Rejects a line of other than need words; the message counts the words after the instruction
 */
static int cf_check_argc(
    int argc,
    int need)
{
    if (argc != need) {
        cf_error("Args %d, need %d", argc - 1, need - 1);
        return -1;
    }
    return 0;
}

static int cf_process_per(
    int argc,
    char **argv)
{
    const pp_inst_decl_t *pp;
    char **words;
    int i;

    if (argc < 3) {
        return cf_check_argc(argc, 3);
    }
    pp = pp_get_by_tag(argv[2]);
    if (pp == NULL) {
        cf_error("Unknown peripheral %s", argv[2]);
        return -1;
    }
    if (cf_check_argc(argc, 3 + pp->decl->num_rscs) < 0) {
        return -1;
    }
    for (i = 3; i < argc; i++) {
        if (pp_get_rs_by_tag(pp, i - 3, argv[i]) == NULL) {
            cf_error("Bad resource %s", argv[i]);
            return -1;
        }
    }

    /* A later line with the same tag replaces the template */
    if (str_dup_argv(&words, &argv[1]) < 0) {
        return -1;
    }
    return map_set(&cf_peripherals, words[0], &words[1]);
}

static int cf_process_sch(
    int argc,
    char **argv)
{
    int32_t prio;

    if (cf_check_argc(argc, 3) < 0) {
        return -1;
    }
    if (strops_parse_int(argv[2], &prio) < 0) {
        cf_error("Bad int %s", argv[2]);
        return -1;
    }
    if (prio < 0 || prio >= SYS_ALLOCATION_SC_PRIORITY_COUNT) {
        cf_error("Prio %d, 0<=x<%d", (int) prio, SYS_ALLOCATION_SC_PRIORITY_COUNT);
        return -1;
    }
    if (sc_get(argv[1]) != NULL) {
        cf_error("Dup sch %s", argv[1]);
        return -1;
    }
    return (sc_define(argv[1], prio) == NULL) ? -1 : 0;
}

static int cf_process_mod(
    int argc,
    char **argv)
{
    char *name = argv[1];

    if (argc < 3) {
        return cf_check_argc(argc, 3);
    }

    /* Name is optional */
    if (strops_cmp("-", name) == 0) {
        name = NULL;
    }
    return md_init(argv[2], name, argc - 3, &argv[3]);
}

static int cf_process_inc(
    int argc,
    char **argv)
{
    int next_tail = (cf_queue_tail + 1) % CONFIG_PATH_QUEUE_LENGTH;

    if (cf_check_argc(argc, 2) < 0) {
        return -1;
    }
    if (next_tail == cf_queue_head) {
        cf_error("Inc queue full");
        return -1;
    }

    /* Push the netlist path to the queue */
    if (str_dup(&cf_path_queue[cf_queue_tail], argv[1]) < 0) {
        return -1;
    }
    cf_queue_tail = next_tail;
    return 0;
}

/**
 * Rejects an instruction of a stage outside of a stage
 */
static bool cf_in_stage(
    void)
{
    if (cf_stage.tag != CF_STAGE_OPEN) {
        cf_error("Not in stage");
        return false;
    }
    return true;
}

/**
 * Checks the version of a begin line: two decimal integers, <major>.<minor>; the major of the firmware, and a minor
 * up to that of the firmware
 */
static int cf_check_version(
    char *word)
{
    char *dot;
    int32_t major = 0;
    int32_t minor = 0;
    int status = -1;

    for (dot = word; *dot != '\0' && *dot != '.'; dot++) {
    }
    /* strops_parse_int() takes a sign, a version has none */
    if (*dot == '.' && word[0] >= '0' && word[0] <= '9' && dot[1] >= '0' && dot[1] <= '9') {
        *dot = '\0';
        status = strops_parse_int(word, &major) | strops_parse_int(&dot[1], &minor);
        *dot = '.';
    }
    if (status != 0) {
        cf_error("Bad version %s", word);
        return -1;
    }
    if (major != VERSION_MAJOR || minor > VERSION_MINOR) {
        cf_error("Version %s, need %d.%d", word, VERSION_MAJOR, VERSION_MINOR);
        return -1;
    }
    return 0;
}

static int cf_process_begin(
    int argc,
    char **argv)
{
    const char *name;
    int len;

    /* Nesting is not supported */
    if (cf_stage.tag == CF_STAGE_OPEN) {
        cf_error("Begin in stage");
        return -1;
    }
    if (cf_check_argc(argc, 3) < 0) {
        return -1;
    }
    for (len = 0; argv[1][len] != '\0'; len++) {
        if ((uint8_t) argv[1][len] < 0x21 || (uint8_t) argv[1][len] > 0x7e || len >= CF_STAGE_NAME_SIZE - 1) {
            break;
        }
    }
    if (len == 0 || argv[1][len] != '\0') {
        cf_error("Bad stage name");
        return -1;
    }
    if (cf_check_version(argv[2]) < 0) {
        return -1;
    }
    if (map_get(&cf_stage_names, argv[1]) != NULL) {
        cf_error("Dup stage %s", argv[1]);
        return -1;
    }

    /* Any value other than NULL marks the name */
    if (str_dup(&name, argv[1]) < 0 || map_set(&cf_stage_names, name, &cf_stage) < 0 || stage_begin() < 0) {
        return -1;
    }
    cf_stage.tag = CF_STAGE_OPEN;
    memcpy(cf_stage.u.open.name, argv[1], (size_t) len + 1);
    cf_stage.u.open.line = cf_cur_line;
    return 0;
}

/**
 * Checks the end of the open stage; cf_start_stage() closes and starts it once the line is in the digest
 */
static int cf_process_end(
    int argc,
    char **argv)
{
    if (!cf_in_stage() || cf_check_argc(argc, 2) < 0) {
        return -1;
    }
    if (strops_cmp(argv[1], cf_stage.u.open.name) != 0) {
        cf_error("End %s, open %s", argv[1], cf_stage.u.open.name);
        return -1;
    }
    return 0;
}

/**
 * Starts the stage that an end line closed: connects the links requested in it, then starts its schedules
 */
static int cf_start_stage(
    void)
{
    if (lk_connect() < 0 || sc_start() < 0) {
        return -1;
    }
    identity_stage_started();
    log_synced_println("loaded stage: %s", cf_stage.u.open.name);
    cf_stage.tag = CF_STAGE_OUTSIDE;
    return 0;
}

static int cf_exec_line(
    int argc,
    char **argv)
{
    if (0 == strops_cmp("begin", argv[0])) {
        return cf_process_begin(argc, argv);
    } else if (0 == strops_cmp("end", argv[0])) {
        return cf_process_end(argc, argv);
    } else if (0 == strops_cmp("inc", argv[0])) {
        /* The queued file loads after the current one, so it cannot belong to the stage */
        if (cf_stage.tag == CF_STAGE_OPEN) {
            cf_error("Inc in stage");
            return -1;
        }
        return cf_process_inc(argc, argv);
    } else if (0 == strops_cmp("per", argv[0])) {
        return cf_in_stage() ? cf_process_per(argc, argv) : -1;
    } else if (0 == strops_cmp("sch", argv[0])) {
        return cf_in_stage() ? cf_process_sch(argc, argv) : -1;
    } else if (0 == strops_cmp("mod", argv[0])) {
        return cf_in_stage() ? cf_process_mod(argc, argv) : -1;
    } else if (0 == strops_cmp("var", argv[0])) {
        return cf_in_stage() ? param_define(argc - 1, &argv[1]) : -1;
    }

    cf_error("Unknown instr %s", argv[0]);
    return -1;
}

static int cf_process_line(
    int argc,
    char **argv)
{
    if (argc == 0) {
        /* Ignore empty lines */
        return 0;
    }

#if DEBUG_CONFIG
    /* Log config line. Debug output should be loaded as early as possible if available. Anything before that will
     * be discarded from output */
    /* Don't use D_CONFIG_PRINTF, since it won't handle multiple writes on single line */
    {
        int i;
        log_line_t line;
        log_begin_line(&line);
        for (i = 0; i < argc; i++) {
            log_printf(&line, " %s", argv[i]);
        }
        log_synced_finish_line(&line);
    }
#endif

    if (argv[0][0] == '#') {
        /* Comment, ignore */
        return 0;
    }
    /* A rejected line stays out of the digest: it stops the load, and the digest covers what was loaded */
    if (cf_exec_line(argc, argv) < 0) {
        return -1;
    }
    /* A module such as nfcp loads without its port. Memory that ran out in the configure of the port ends the load */
    if (identity_get_load_state() != IDENTITY_LOAD_RUNNING) {
        return -1;
    }
    identity_config_line(argc, argv);
    /* A stage that fails to start stops the load at its links or schedules, after all of its lines: its end too */
    if (0 == strops_cmp("end", argv[0])) {
        return cf_start_stage();
    }
    return 0;
}

/**
 * Reads the next line of cf_file into cf_linebuf, with its newline
 *
 * @return 1, 0 after the last line, or -1 after reporting an error
 */
static int cf_read_line(
    void)
{
    int len = 0;
    uint32_t done;
    char c;

    do {
        if (file_read(cf_file, &c, 1, &done) != FILE_OK) {
            cf_error("Cannot read");
            return -1;
        }
        if (done == 0) {
            break;
        }
        if (c == '\0') {
            /* It would end the line for the code that reads the words */
            cf_error("NUL byte");
            return -1;
        }
        if (len == LINEBUF_MAX && c != '\n') {
            cf_error("Line >%dB", LINEBUF_MAX);
            return -1;
        }
        cf_linebuf[len++] = c;
    } while (c != '\n');
    cf_linebuf[len] = '\0';
    return (len > 0) ? 1 : 0;
}

static int cf_exec_linebuf(
    void)
{
    char *argv[LINEBUF_NUM_ARGS + 1];
    int argc = strops_split_argv(cf_linebuf, argv, LINEBUF_NUM_ARGS);

    if (argc < 0) {
        cf_error("Words >%d", LINEBUF_NUM_ARGS);
        return -1;
    }
    return cf_process_line(argc, argv);
}

static int cf_load_file(
    const char *path)
{
    file_status_t res;
    int status;

    D_CONFIG_PRINTLN("%s", path);

    /* Line 0 stands for the file itself */
    cf_cur_path = path;
    cf_cur_line = 0;

    res = file_open(cf_file, path, FILE_MODE_READ);
    if (res != FILE_OK) {
        cf_error("Cannot open, error %d", (int) res);
        return -1;
    }

    /* A file cut short inside a stage leaves the stage without its end; the stage does not start */
    do {
        cf_cur_line++;
        status = cf_read_line();
        if (status > 0) {
            status = (cf_exec_linebuf() < 0) ? -1 : 1;
        }
    } while (status > 0);
    file_close(cf_file);

    if (status == 0 && cf_stage.tag == CF_STAGE_OPEN) {
        cf_error_at(cf_stage.u.open.line, "No end %s", cf_stage.u.open.name);
        status = -1;
    }

    return status;
}

int cf_begin(
    const char *path)
{
    cf_cur_path = path;
    cf_cur_line = 0;
    cf_stage.tag = CF_STAGE_OUTSIDE;
    rtos_set_out_of_memory(cf_out_of_memory);
    cf_file = file_alloc();
    return (cf_file == NULL) ? -1 : 0;
}

int cf_init(
    const char *path)
{
    const char *cur;

    cf_stage.tag = CF_STAGE_OUTSIDE;
    map_init(&cf_peripherals);
    map_init(&cf_stage_names);

    /* Initialize queue and load initial path */
    cf_queue_head = 0;
    cf_queue_tail = 0;

    cf_path_queue[cf_queue_tail] = path;
    cf_queue_tail = (cf_queue_tail + 1) % CONFIG_PATH_QUEUE_LENGTH;

    /* An included file loads after the current one ends; its queue slot is free from the start of its load */
    while (cf_queue_head != cf_queue_tail) {
        cur = cf_path_queue[cf_queue_head];
        cf_queue_head = (cf_queue_head + 1) % CONFIG_PATH_QUEUE_LENGTH;
        if (cf_load_file(cur) < 0) {
            return -1;
        }
    }

    identity_load_complete();
    return 0;
}

char *const *cf_get_pp_config(
    const char *tag)
{
    return map_get(&cf_peripherals, tag);
}
