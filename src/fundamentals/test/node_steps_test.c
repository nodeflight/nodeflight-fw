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
 * Checks that the run of each node ends after a limited number of instructions, whatever its inputs have: the ends of
 * their ranges, values near 0, infinity, and values that are not a number. A table has a line for each node, as in
 * start_values_test.c; those with a peripheral are in src/common/test/device_steps_test.c.
 */

#include "core/identity.h"
#include "core/module.h"
#include "core/param.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "core/test/test_steps.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <float.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The parameters, from which every node reads: f0 to f4, b0 to b4 and i0 */
#define NODE_STEPS_TEST_INPUTS 5

/* Instructions of a run, and of one that writes a line to the log */
#define NODE_STEPS_TEST_LIMIT      500
#define NODE_STEPS_TEST_LINE_LIMIT 4000

typedef struct node_steps_test_node_s {
    const char *module;
    /* The words after the schedule */
    const char *args;
} node_steps_test_node_t;

/* A source before the nodes that read it. The instance has the name of its module, with the line if it repeats */
static const node_steps_test_node_t node_steps_test_nodes[] = {
    {"arming_always", ""},
    {"arming_from_bool", "@b0"},
    {"arming_gate", "@b0 @b1 @b2 @b3"},
    {"arming_to_bool", "arming_gate.out"},
    {"heartbeat_source", ""},
    {"heartbeat_source_gated", "@b0"},
    {"heartbeat_monitor", "heartbeat_source_gated.out 1"},
    {"add_f", "@f0 @f1"},
    {"add_f", "@f0 @f1 @f2 @f3 @f4 @f0 @f1 @f2 @f3 @f4"},
    {"sub_f", "@f0 @f1"},
    {"mul_f", "@f0 @f1"},
    {"div_f", "@f0 @f1"},
    {"neg_f", "@f0"},
    {"min_f", "@f0 @f1"},
    {"max_f", "@f0 @f1"},
    {"clamp_f", "@f0 @f1 @f2"},
    {"map_f", "@f0 0 10 20 30"},
    {"int_f", "@f0"},
    {"int_wrap_f", "@f0 -1 2"},
    {"int_limit_f", "@f0 @b0 @f1 @f2 @f3"},
    {"der_f", "@f0 50"},
    {"sin_f", "@f0"},
    {"and_b", "@b0 @b1"},
    {"and_b", "@b0 @b1 @b2 @b3 @b4 @b0 @b1 @b2 @b3 @b4"},
    {"or_b", "@b0 @b1"},
    {"or_b", "@b0 @b1 @b2 @b3 @b4 @b0 @b1 @b2 @b3 @b4"},
    {"not_b", "@b0"},
    {"threshold_f", "@f0 1 0.5"},
    {"select_f", "@b0 @f0 @f1"},
    {"hold_f", "@f0 @b0"},
    {"hold_b", "@b0 @b1"},
    {"hold_i", "@i0 @b0"},
    {"lowpass_f", "@f0 200"},
    {"lowpass_coef_f", "@f0 50"},
    {"lowpass_apply_f", "@f0 lowpass_coef_f.coef"},
    {"lowpass2_f", "@f0 200"},
    {"lowpass2_coef_f", "@f0 50"},
    {"lowpass2_apply_f", "@f0 lowpass2_coef_f.coef"},
    {"highpass_f", "@f0 200"},
    {"highpass_coef_f", "@f0 50"},
    {"highpass_apply_f", "@f0 highpass_coef_f.coef"},
    {"notch_f", "@f0 200 30"},
    {"notch_coef_f", "@f0 30 50"},
    {"notch_apply_f", "@f0 notch_coef_f.coef"},
    {"bandpass_f", "@f0 200 30"},
    {"bandpass_coef_f", "@f0 30 50"},
    {"bandpass_apply_f", "@f0 bandpass_coef_f.coef"},
    {"time_diff_f", ""},
    {"sim_in_f", "in_f"},
    {"sim_in_b", "in_b"},
    {"print_f", "@f0 1"},
};
#define NODE_STEPS_TEST_NODES (sizeof(node_steps_test_nodes) / sizeof(node_steps_test_nodes[0]))

static test_steps_t node_steps_test_steps[NODE_STEPS_TEST_NODES];

static float *node_steps_test_floats[NODE_STEPS_TEST_INPUTS];
static bool *node_steps_test_bools[NODE_STEPS_TEST_INPUTS];
static int32_t *node_steps_test_int;
static sc_t *node_steps_test_sched;

/* A filter keeps a value that is not finite, so these are last */
static const float node_steps_test_values[] = {
    0.0f,
    1.0f,
    -1.0f,
    0.3f,
    49.9f,
    5000.0f,
    -0.0f,
    1e-30f,
    -FLT_TRUE_MIN,
    1e8f,
    -1e30f,
    FLT_MAX,
    -FLT_MAX,
    INFINITY,
    -INFINITY,
    NAN,
};
#define NODE_STEPS_TEST_FINITE 13
#define NODE_STEPS_TEST_VALUES (sizeof(node_steps_test_values) / sizeof(node_steps_test_values[0]))

static bool node_steps_test_create(
    void)
{
    static char cfg[1024];
    char name[32];
    char line[128];
    char *argv[24];
    char *save;
    size_t i;
    int argc;
    int len;

    len = snprintf(cfg, sizeof(cfg), "begin main 0.1\nsch s 0\nmod - sch_manual s 1000\nvar i0 int 0\n");
    for (i = 0; i < NODE_STEPS_TEST_INPUTS; i++) {
        len += snprintf(&cfg[len], sizeof(cfg) - len, "var f%d float 0\nvar b%d bool false\n", (int) i, (int) i);
    }
    len += snprintf(&cfg[len], sizeof(cfg) - len, "end main\n");
    if (test_disk_load(cfg, len) < 0) {
        return false;
    }
    node_steps_test_int = (int32_t *) param_get_value_ptr(param_get("i0"));
    for (i = 0; i < NODE_STEPS_TEST_INPUTS; i++) {
        snprintf(name, sizeof(name), "f%d", (int) i);
        node_steps_test_floats[i] = (float *) param_get_value_ptr(param_get(name));
        name[0] = 'b';
        node_steps_test_bools[i] = (bool *) param_get_value_ptr(param_get(name));
    }

    node_steps_test_sched = sc_get("s");
    if (test_steps_start(node_steps_test_sched) < 0) {
        return false;
    }
    for (i = 0; i < NODE_STEPS_TEST_NODES; i++) {
        const node_steps_test_node_t *node = &node_steps_test_nodes[i];
        bool again = i > 0 && strcmp(node->module, node[-1].module) == 0;

        snprintf(name, sizeof(name), again ? "%s%d" : "%s", node->module, (int) i);
        snprintf(line, sizeof(line), "s %s", node->args);
        argc = 0;
        for (argv[argc] = strtok_r(line, " ", &save); argv[argc] != NULL; argv[argc] = strtok_r(NULL, " ", &save)) {
            argc++;
        }
        if (md_init(node->module, name, argc, argv) < 0 ||
            test_steps_after(node_steps_test_sched, &node_steps_test_steps[i], node->module) < 0) {
            fprintf(stderr, "[test error]: Cannot create %s\n", node->module);
            return false;
        }
    }
    return true;
}

static void node_steps_test_run(
    void)
{
    sc_trigger(node_steps_test_sched);
    rtos_delay(1);
}

/**
 * Runs each node with a range of the values at the first two inputs in turn, then with a mix of all up to its end
 */
static void node_steps_test_sweep(
    size_t first,
    size_t end,
    int mixed)
{
    /* Fixed, so that each run of the test has the same values */
    uint32_t random = 1;
    size_t input;
    size_t i;

    for (input = 0; input < 2; input++) {
        for (i = first; i < end; i++) {
            *node_steps_test_floats[input] = node_steps_test_values[i];
            *node_steps_test_bools[input] = i % 2 != 0;
            *node_steps_test_int = (i % 2 != 0) ? INT32_MIN : INT32_MAX;
            node_steps_test_run();
        }
    }
    for (; mixed > 0; mixed--) {
        for (input = 0; input < NODE_STEPS_TEST_INPUTS; input++) {
            random = random * 1664525 + 1013904223;
            *node_steps_test_floats[input] = node_steps_test_values[(random >> 16) % end];
            *node_steps_test_bools[input] = random >> 31;
        }
        node_steps_test_run();
    }
}

/* Each node with an output, except one with a peripheral */
TEST node_steps_test_complete(
    void)
{
    const md_arg_decl_t *arg;
    size_t node;
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        const md_decl_t *decl = md_get_decl_by_id(i);
        bool needed = decl->outputs != NULL && decl->outputs[0].name != NULL;

        for (arg = decl->args; arg != NULL && arg->name != NULL; arg++) {
            needed &= arg->type != MD_ARG_TYPE_PERIPHERAL;
        }
        for (node = 0; needed && node < NODE_STEPS_TEST_NODES; node++) {
            needed = strcmp(node_steps_test_nodes[node].module, decl->name) != 0;
        }
        ASSERT_FALSEm(decl->name, needed);
    }
    PASS();
}

/*
 * The limits are above the highest count, about 300, and below that of a loop that repeats as often as a value says:
 * the largest finite values would take more than 2^100 rounds, and 5000 more than 1000
 *
 * @verifies nffwfun-calc-3@1
 */
TEST node_steps_test_limit(
    void)
{
    char reason[IDENTITY_REASON_SIZE];
    sc_timing_t timing;
    size_t i;

    ASSERT(node_steps_test_create());
    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(0, sc_start(reason));
    node_steps_test_sweep(0, NODE_STEPS_TEST_FINITE, 30);
    node_steps_test_sweep(NODE_STEPS_TEST_FINITE, NODE_STEPS_TEST_VALUES, 15);
    sc_get_timing(node_steps_test_sched, &timing);
    ASSERT_EQ(2 * NODE_STEPS_TEST_VALUES + 45, timing.runs);

    for (i = 0; i < NODE_STEPS_TEST_NODES; i++) {
        const test_steps_t *steps = &node_steps_test_steps[i];
        /* A line of the log has up to 10 digits before the point */
        bool line = strcmp(steps->name, "print_f") == 0;

        ASSERT_GTm(steps->name, steps->min, 10);
        ASSERT_LTm(steps->name, steps->max, line ? NODE_STEPS_TEST_LINE_LIMIT : NODE_STEPS_TEST_LIMIT);
    }
    PASS();
}

GREATEST_MAIN_DEFS();

static void node_steps_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_TEST(node_steps_test_complete);
    RUN_TEST(node_steps_test_limit);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, node_steps_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
