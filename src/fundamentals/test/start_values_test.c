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
 * Checks the outputs of the nodes after the load, before any run. A table has a line for each node with an output, with
 * inputs and constants for which a run gives another value. A node that is missing in the table fails the test, except
 * one with a peripheral: the test of its own directory has the port or the chip.
 */

#include "core/identity.h"
#include "core/link.h"
#include "core/module.h"
#include "core/scheduler.h"
#include "core/test/test_disk.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "lib/heartbeat.h"

#include "greatest.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *module;
    /* The words after the schedule. The parameters are f 3.0, g 2.0, b true, n false and i 5 */
    const char *args;
    /* Of a float */
    float start;
} start_values_test_node_t;

/* A source before the nodes that read it. The instance of each node has the name of its module */
static const start_values_test_node_t start_values_test_nodes[] = {
    {"arming_always", ""},
    {"arming_from_bool", "@b"},
    {"arming_gate", "@b @b @b @b"},
    {"arming_to_bool", "arming_always.out"},
    {"heartbeat_source", ""},
    {"heartbeat_source_gated", "@b"},
    {"heartbeat_monitor", "heartbeat_source.out 1"},
    {"add_f", "@f @g"},
    {"sub_f", "@f @g"},
    {"mul_f", "@f @g"},
    {"div_f", "@f @g"},
    {"neg_f", "@f"},
    {"min_f", "@f @g"},
    {"max_f", "@f @g"},
    {"clamp_f", "@f @g @f"},
    {"map_f", "@f 0 10 20 30"},
    {"int_f", "@f"},
    /* An interval without 0 is in calculus_test_start() */
    {"int_wrap_f", "@f -1 2"},
    {"int_limit_f", "@f @b @g @g @f"},
    {"der_f", "@f 50"},
    {"sin_f", "@f"},
    {"and_b", "@b @b"},
    {"or_b", "@b @n"},
    {"not_b", "@n"},
    {"threshold_f", "@f 1 0"},
    {"select_f", "@b @f @g"},
    {"hold_f", "@f @b"},
    {"hold_b", "@b @b"},
    {"hold_i", "@i @b"},
    {"lowpass_f", "@f 200"},
    {"lowpass_coef_f", "@f 50"},
    {"lowpass_apply_f", "@f lowpass_coef_f.coef"},
    {"lowpass2_f", "@f 200"},
    {"lowpass2_coef_f", "@f 50"},
    {"lowpass2_apply_f", "@f lowpass2_coef_f.coef"},
    {"highpass_f", "@f 200"},
    {"highpass_coef_f", "@f 50"},
    {"highpass_apply_f", "@f highpass_coef_f.coef"},
    {"notch_f", "@f 200 30"},
    {"notch_coef_f", "@f 30 50"},
    {"notch_apply_f", "@f notch_coef_f.coef"},
    {"bandpass_f", "@f 200 30"},
    {"bandpass_coef_f", "@f 30 50"},
    {"bandpass_apply_f", "@f bandpass_coef_f.coef"},
    /* The period of the schedule: 0 is no valid time step */
    {"time_diff_f", "", 1e-3f},
    {"sim_in_f", "in_f"},
    {"sim_in_b", "in_b"},
};
#define START_VALUES_TEST_NODES (sizeof(start_values_test_nodes) / sizeof(start_values_test_nodes[0]))

static const md_decl_t *start_values_test_decl(
    const char *name)
{
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        if (strcmp(md_get_decl_by_id(i)->name, name) == 0) {
            return md_get_decl_by_id(i);
        }
    }
    return NULL;
}

static bool start_values_test_has_peripheral(
    const md_decl_t *decl)
{
    const md_arg_decl_t *arg;

    for (arg = decl->args; arg != NULL && arg->name != NULL; arg++) {
        if (arg->type == MD_ARG_TYPE_PERIPHERAL) {
            return true;
        }
    }
    return false;
}

TEST start_values_test_complete(
    void)
{
    size_t node;
    int i;

    for (i = 0; i < md_get_decl_count(); i++) {
        const md_decl_t *decl = md_get_decl_by_id(i);

        if (decl->outputs == NULL || decl->outputs[0].name == NULL || start_values_test_has_peripheral(decl)) {
            continue;
        }
        for (node = 0; node < START_VALUES_TEST_NODES; node++) {
            if (strcmp(start_values_test_nodes[node].module, decl->name) == 0) {
                break;
            }
        }
        ASSERTm(decl->name, node < START_VALUES_TEST_NODES);
    }
    PASS();
}

/**
 * Checks one output: 0, false, or no permit and no heartbeat; coefficients of a filter have valid values instead, as a
 * filter with only zeros would not pass a signal
 */
static enum greatest_test_res start_values_test_output(
    const start_values_test_node_t *node,
    const lk_named_type_t *output)
{
    /* The message of a failure points to it */
    static char name[48];
    lk_type_t type;
    const void *value;
    int size;
    int i;

    snprintf(name, sizeof(name), "%s.%s", node->module, output->name);
    value = lk_find(name, &type);
    ASSERTm(name, value != NULL);
    ASSERT_EQm(name, output->type, type);
    if (strcmp(output->name, "coef") == 0) {
        float sum = 0.0f;

        size = (type == LK_TYPE_FLOAT) ? 1 : (int) (type - LK_TYPE_FLOAT_VECTOR_BASE);
        for (i = 0; i < size; i++) {
            sum += fabsf(((const float *) value)[i]);
        }
        ASSERTm(name, sum > 0.0f && sum < (float) size + 1.0f);
        PASS();
    }
    switch (type) {
    case LK_TYPE_FLOAT:
        ASSERT_EQm(name, node->start, *(const float *) value);
        break;
    case LK_TYPE_INT:
        ASSERT_EQm(name, 0, *(const int32_t *) value);
        break;
    case LK_TYPE_BOOL:
        ASSERT_FALSEm(name, *(const bool *) value);
        break;
    case LK_TYPE_ARMING:
        ASSERT_FALSEm(name, arming_is_valid(value));
        break;
    case LK_TYPE_HEARTBEAT:
        ASSERT_FALSEm(name, heartbeat_is_younger(value, HEARTBEAT_AGE_MAX_MS));
        break;
    default:
        FAILm(name);
    }
    PASS();
}

/* @verifies nffwfun-calc-7@1 */
TEST start_values_test_outputs(
    void)
{
    static char cfg[4096];
    sc_timing_t timing;
    size_t node;
    int len;

    len = snprintf(
        cfg,
        sizeof(cfg),
        "begin main 0.1\nsch s 0\nmod - sch_manual s 1000\n"
        "var f float 3\nvar g float 2\nvar b bool true\nvar n bool false\nvar i int 5\n");
    for (node = 0; node < START_VALUES_TEST_NODES; node++) {
        const start_values_test_node_t *cur = &start_values_test_nodes[node];

        len += snprintf(&cfg[len], sizeof(cfg) - len, "mod %s %s s %s\n", cur->module, cur->module, cur->args);
        ASSERT((size_t) len < sizeof(cfg));
    }
    len += snprintf(&cfg[len], sizeof(cfg) - len, "end main\n");
    ASSERT((size_t) len < sizeof(cfg));
    ASSERT_EQm(identity_get_load_reason(), 0, test_disk_load(cfg, len));
    rtos_delay(rtos_ms_to_ticks(50));

    for (node = 0; node < START_VALUES_TEST_NODES; node++) {
        const char *module = start_values_test_nodes[node].module;
        const md_decl_t *decl = start_values_test_decl(module);
        const lk_named_type_t *output;

        ASSERTm(module, decl != NULL);
        for (output = decl->outputs; output->name != NULL; output++) {
            CHECK_CALL(start_values_test_output(&start_values_test_nodes[node], output));
        }
    }
    sc_get_timing(sc_get("s"), &timing);
    ASSERT_EQ(0, timing.runs);
    PASS();
}

SUITE(start_values_suite)
{
    RUN_TEST(start_values_test_complete);
    RUN_TEST(start_values_test_outputs);
}

GREATEST_MAIN_DEFS();

static void start_values_test_task(
    void *storage)
{
    if (!test_disk_start()) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }
    RUN_SUITE(start_values_suite);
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
    RTOS_TASK_SYSTEM(MAIN, NULL, start_values_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
