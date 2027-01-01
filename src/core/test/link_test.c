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
 * Checks lk_find() on the outputs of module instances and on parameters, and lk_connect(), which resolves through it.
 * The tests run in a task of the RTOS, as the link registry logs.
 */

#include "core/link.h"
#include "core/config.h"
#include "core/file.h"
#include "core/identity.h"
#include "core/log.h"
#include "core/module.h"
#include "core/param.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "lib/heartbeat.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const lk_named_type_t link_test_outputs[] = {
    {.name = "out", .type = LK_TYPE_FLOAT},
    {.name = "ok", .type = LK_TYPE_BOOL},
    {.name = "count", .type = LK_TYPE_INT},
    {.name = "coef", .type = LK_TYPE_FLOAT_VECTOR(4)},
    LK_NULL_TYPE,
};
static const md_decl_t link_test_md = {.name = "test", .outputs = link_test_outputs};
static const lk_named_type_t link_test_valueless_outputs[] = {
    {.name = "permit", .type = LK_TYPE_ARMING},
    {.name = "beat", .type = LK_TYPE_HEARTBEAT},
    LK_NULL_TYPE,
};
static const md_decl_t link_test_md_valueless = {.name = "valueless", .outputs = link_test_valueless_outputs};
static const md_decl_t link_test_md_none = {.name = "none"};

typedef struct {
    float out;
    bool ok;
    int32_t count;
    float coef[4];
} link_test_storage_t;

static link_test_storage_t link_test_a;
static link_test_storage_t link_test_ab;
static link_test_storage_t link_test_level;
static arming_permit_t link_test_permit;
static heartbeat_t link_test_beat;

TEST link_test_find_output(
    void)
{
    lk_type_t type = LK_TYPE_NULL;

    ASSERT_EQ(&link_test_a.out, lk_find("a.out", &type));
    ASSERT_EQ(LK_TYPE_FLOAT, type);
    ASSERT_EQ(&link_test_a.ok, lk_find("a.ok", &type));
    ASSERT_EQ(LK_TYPE_BOOL, type);
    ASSERT_EQ(&link_test_a.count, lk_find("a.count", &type));
    ASSERT_EQ(LK_TYPE_INT, type);
    ASSERT_EQ(link_test_a.coef, lk_find("a.coef", &type));
    ASSERT_EQ(LK_TYPE_FLOAT_VECTOR(4), type);
    /* A name that starts with the name of another instance, and one with levels */
    ASSERT_EQ(&link_test_ab.out, lk_find("ab.out", &type));
    ASSERT_EQ(LK_TYPE_FLOAT, type);
    ASSERT_EQ(&link_test_level.count, lk_find("ctrl/roll.count", &type));
    ASSERT_EQ(LK_TYPE_INT, type);
    PASS();
}

TEST link_test_find_param(
    void)
{
    lk_type_t type = LK_TYPE_NULL;

    ASSERT_EQ(param_get_value_ptr(param_get("kp")), lk_find("@kp", &type));
    ASSERT_EQ(LK_TYPE_FLOAT, type);
    ASSERT_EQ(param_get_value_ptr(param_get("armed")), lk_find("@armed", &type));
    ASSERT_EQ(LK_TYPE_BOOL, type);
    PASS();
}

/* @verifies nffwplt-link-3@1 */
TEST link_test_find_unknown(
    void)
{
    static const char *const names[] = {
        "",
        ".",
        "a",
        "a.",
        ".out",
        "b.out",
        "a.ou",
        "a.outs",
        "a.out.x",
        "none.out",
        "ctrl.out",
        "@",
        "@ki",
        "kp",
        "@a.out",
    };
    size_t i;

    for (i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        lk_type_t type = LK_TYPE_INT;

        ASSERT_EQm(names[i], NULL, lk_find(names[i], &type));
        ASSERT_EQm(names[i], LK_TYPE_INT, type);
    }
    PASS();
}

/* @verifies nffwplt-link-1@1 */
TEST link_test_connect(
    void)
{
    const float *out = NULL;
    const float *kp = NULL;
    const int32_t *count = NULL;

    /* A parameter resolves at once, an output in lk_connect() */
    ASSERT_EQ(0, lk_request("@kp", LK_TYPE_FLOAT, (const void **) &kp));
    ASSERT_EQ(param_get_value_ptr(param_get("kp")), kp);
    ASSERT_EQ(0, lk_request("ab.out", LK_TYPE_FLOAT, (const void **) &out));
    ASSERT_EQ(NULL, out);
    ASSERT_EQ(0, lk_connect());
    ASSERT_EQ(&link_test_ab.out, out);

    ASSERT_EQ(-1, lk_request("a", LK_TYPE_FLOAT, (const void **) &out));
    ASSERT_EQ(-1, lk_request("@ki", LK_TYPE_FLOAT, (const void **) &out));
    ASSERT_EQ(-1, lk_request("@kp", LK_TYPE_INT, (const void **) &count));

    /* The first error since identity_init() is the load status */
    identity_init();
    ASSERT_EQ(0, lk_request("a.out", LK_TYPE_INT, (const void **) &count));
    ASSERT_EQ(-1, lk_connect());
    ASSERT_STR_EQ("Bad type a.out", identity_get_load_reason());
    identity_init();
    ASSERT_EQ(0, lk_request("c.out", LK_TYPE_INT, (const void **) &count));
    ASSERT_EQ(-1, lk_connect());
    ASSERT_STR_EQ("Unknown c.out", identity_get_load_reason());
    ASSERT_EQ(NULL, count);
    PASS();
}

TEST link_test_connect_vector(
    void)
{
    static const struct {
        const char *name;
        lk_type_t type;
    } bad[] = {
        {"a.coef", LK_TYPE_FLOAT_VECTOR(3)},
        {"a.coef", LK_TYPE_FLOAT_VECTOR(5)},
        {"a.coef", LK_TYPE_FLOAT},
        {"a.out", LK_TYPE_FLOAT_VECTOR(4)},
    };
    char expected[IDENTITY_REASON_SIZE];
    const float *coef = NULL;
    size_t i;

    ASSERT_EQ(0, lk_request("a.coef", LK_TYPE_FLOAT_VECTOR(4), (const void **) &coef));
    ASSERT_EQ(0, lk_connect());
    ASSERT_EQ(link_test_a.coef, coef);

    coef = NULL;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        identity_init();
        ASSERT_EQ(0, lk_request(bad[i].name, bad[i].type, (const void **) &coef));
        ASSERT_EQ(-1, lk_connect());
        snprintf(expected, sizeof(expected), "Bad type %s", bad[i].name);
        ASSERT_STR_EQ(expected, identity_get_load_reason());
        ASSERT_EQ(NULL, coef);
    }
    /* A parameter is one value */
    ASSERT_EQ(-1, lk_request("@kp", LK_TYPE_FLOAT_VECTOR(4), (const void **) &coef));
    PASS();
}

/* A permit and a heartbeat connect to their own type only, and no parameter has either */
TEST link_test_connect_valueless(
    void)
{
    static const struct {
        const char *name;
        lk_type_t type;
    } bad[] = {
        {"v.permit", LK_TYPE_HEARTBEAT},
        {"v.permit", LK_TYPE_BOOL},
        {"v.beat", LK_TYPE_ARMING},
        {"v.beat", LK_TYPE_BOOL},
        {"a.ok", LK_TYPE_ARMING},
        {"a.ok", LK_TYPE_HEARTBEAT},
    };
    char expected[IDENTITY_REASON_SIZE];
    const void *value = NULL;
    size_t i;

    ASSERT_EQ(0, lk_request("v.beat", LK_TYPE_HEARTBEAT, &value));
    ASSERT_EQ(0, lk_connect());
    ASSERT_EQ((void *) &link_test_beat, value);

    value = NULL;
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        identity_init();
        ASSERT_EQ(0, lk_request(bad[i].name, bad[i].type, &value));
        ASSERT_EQ(-1, lk_connect());
        snprintf(expected, sizeof(expected), "Bad type %s", bad[i].name);
        ASSERT_STR_EQ(expected, identity_get_load_reason());
        ASSERT_EQ(NULL, value);
    }
    ASSERT_EQ(-1, lk_request("@kp", LK_TYPE_HEARTBEAT, &value));
    PASS();
}

/**
 * Each type of an output with each type of an input: they connect only if they are equal. A parameter with each type
 *
 * @verifies nffwplt-link-2@1
 */
TEST link_test_type_pairs(
    void)
{
    static const struct {
        const char *name;
        lk_type_t type;
    } outputs[] = {
        {"a.out", LK_TYPE_FLOAT},
        {"a.ok", LK_TYPE_BOOL},
        {"a.count", LK_TYPE_INT},
        {"a.coef", LK_TYPE_FLOAT_VECTOR(4)},
        {"v.permit", LK_TYPE_ARMING},
        {"v.beat", LK_TYPE_HEARTBEAT},
        {"@kp", LK_TYPE_FLOAT},
        {"@armed", LK_TYPE_BOOL},
        {"@number", LK_TYPE_INT},
    };
    static const lk_type_t inputs[] = {
        LK_TYPE_FLOAT,
        LK_TYPE_BOOL,
        LK_TYPE_INT,
        LK_TYPE_FLOAT_VECTOR(2),
        LK_TYPE_FLOAT_VECTOR(3),
        LK_TYPE_FLOAT_VECTOR(4),
        LK_TYPE_ARMING,
        LK_TYPE_HEARTBEAT,
    };
    char expected[IDENTITY_REASON_SIZE];
    lk_type_t type;
    size_t out;
    size_t in;

    for (out = 0; out < sizeof(outputs) / sizeof(outputs[0]); out++) {
        for (in = 0; in < sizeof(inputs) / sizeof(inputs[0]); in++) {
            const bool equal = outputs[out].type == inputs[in];
            const void *value = NULL;
            int status;

            identity_init();
            status = lk_request(outputs[out].name, inputs[in], &value);
            if (outputs[out].name[0] == '@') {
                ASSERT_EQ(equal ? 0 : -1, status);
            } else {
                ASSERT_EQ(0, status);
                ASSERT_EQ(equal ? 0 : -1, lk_connect());
                if (!equal) {
                    snprintf(expected, sizeof(expected), "Bad type %s", outputs[out].name);
                    ASSERT_STR_EQ(expected, identity_get_load_reason());
                }
            }
            ASSERT_EQ(equal ? lk_find(outputs[out].name, &type) : NULL, value);
        }
    }
    PASS();
}

SUITE(link_test_suite)
{
    RUN_TEST(link_test_find_output);
    RUN_TEST(link_test_find_param);
    RUN_TEST(link_test_find_unknown);
    RUN_TEST(link_test_connect);
    RUN_TEST(link_test_connect_vector);
    RUN_TEST(link_test_connect_valueless);
    RUN_TEST(link_test_type_pairs);
}

GREATEST_MAIN_DEFS();

static void link_test_task(
    void *storage)
{
    static char *kp[] = {"kp", "float", "1.5", NULL};
    static char *armed[] = {"armed", "bool", "true", NULL};
    static char *number[] = {"number", "int", "5", NULL};

    log_init();
    file_init();
    lk_init();
    param_init();
    if (cf_begin("link_test") < 0 || param_define(3, kp) < 0 || param_define(3, armed) < 0 ||
        param_define(3, number) < 0 ||
        lk_register(&link_test_md, "a", &link_test_a.out, &link_test_a.ok, &link_test_a.count, link_test_a.coef) < 0 ||
        lk_register(&link_test_md, "ab", &link_test_ab.out, &link_test_ab.ok, &link_test_ab.count, link_test_ab.coef) <
            0 ||
        lk_register(
            &link_test_md,
            "ctrl/roll",
            &link_test_level.out,
            &link_test_level.ok,
            &link_test_level.count,
            link_test_level.coef) < 0 ||
        lk_register(&link_test_md_valueless, "v", &link_test_permit, &link_test_beat) < 0 ||
        lk_register(&link_test_md_none, "none") < 0) {
        fprintf(stderr, "[test error]: Cannot set up\n");
        exit(EXIT_FAILURE);
    }

    RUN_SUITE(link_test_suite);
    GREATEST_PRINT_REPORT();
    exit(greatest_all_passed() ? EXIT_SUCCESS : EXIT_FAILURE);
}

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();

    rtos_init();
    RTOS_TASK_SYSTEM(MAIN, NULL, link_test_task, NULL);
    rtos_start();
    fprintf(stderr, "[rtos error]: Cannot start scheduler\n");
    return EXIT_FAILURE;
}
