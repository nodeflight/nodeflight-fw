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
#include "core/identity.h"
#include "core/log.h"
#include "core/module.h"
#include "core/param.h"
#include "integration/rtos.h"

#include "greatest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const lk_named_type_t link_test_outputs[] = {
    {.name = "out", .type = LK_TYPE_FLOAT},
    {.name = "ok", .type = LK_TYPE_BOOL},
    {.name = "count", .type = LK_TYPE_INT},
    LK_NULL_TYPE,
};
static const md_decl_t link_test_md = {.name = "test", .outputs = link_test_outputs};
static const md_decl_t link_test_md_none = {.name = "none"};

typedef struct {
    float out;
    bool ok;
    int32_t count;
} link_test_storage_t;

static link_test_storage_t link_test_a;
static link_test_storage_t link_test_ab;
static link_test_storage_t link_test_level;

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

TEST link_test_connect(
    void)
{
    char reason[IDENTITY_REASON_SIZE];
    float *out = NULL;
    float *kp = NULL;
    int32_t *count = NULL;

    /* A parameter resolves at once, an output in lk_connect() */
    ASSERT_EQ(0, lk_request("@kp", LK_TYPE_FLOAT, (void **) &kp));
    ASSERT_EQ(param_get_value_ptr(param_get("kp")), kp);
    ASSERT_EQ(0, lk_request("ab.out", LK_TYPE_FLOAT, (void **) &out));
    ASSERT_EQ(NULL, out);
    ASSERT_EQ(0, lk_connect(reason));
    ASSERT_EQ(&link_test_ab.out, out);

    ASSERT_EQ(-1, lk_request("a", LK_TYPE_FLOAT, (void **) &out));
    ASSERT_EQ(-1, lk_request("@ki", LK_TYPE_FLOAT, (void **) &out));
    ASSERT_EQ(-1, lk_request("@kp", LK_TYPE_INT, (void **) &count));

    ASSERT_EQ(0, lk_request("a.out", LK_TYPE_INT, (void **) &count));
    ASSERT_EQ(-1, lk_connect(reason));
    ASSERT_STR_EQ("Bad type a.out", reason);
    ASSERT_EQ(0, lk_request("c.out", LK_TYPE_INT, (void **) &count));
    ASSERT_EQ(-1, lk_connect(reason));
    ASSERT_STR_EQ("Unknown c.out", reason);
    ASSERT_EQ(NULL, count);
    PASS();
}

SUITE(link_test_suite)
{
    RUN_TEST(link_test_find_output);
    RUN_TEST(link_test_find_param);
    RUN_TEST(link_test_find_unknown);
    RUN_TEST(link_test_connect);
}

GREATEST_MAIN_DEFS();

static void link_test_task(
    void *storage)
{
    static char *kp[] = {"kp", "float", "1.5", NULL};
    static char *armed[] = {"armed", "bool", "true", NULL};

    log_init();
    lk_init();
    param_init();
    if (param_define(3, kp) < 0 || param_define(3, armed) < 0 ||
        lk_register(&link_test_md, "a", &link_test_a.out, &link_test_a.ok, &link_test_a.count) < 0 ||
        lk_register(&link_test_md, "ab", &link_test_ab.out, &link_test_ab.ok, &link_test_ab.count) < 0 ||
        lk_register(&link_test_md, "ctrl/roll", &link_test_level.out, &link_test_level.ok, &link_test_level.count) <
            0 ||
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
