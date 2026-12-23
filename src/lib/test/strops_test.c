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
 * Checks strops_split_argv() of lib/strops.c: words, quotes inside a word, empty quoted words and an unterminated quote.
 */

#include "lib/strops.h"

#include "greatest.h"

#include <stddef.h>
#include <string.h>

#define MAX_ARGS 8

/* Splits a copy of line; the words stay in buf */
static int split(
    const char *line,
    char *buf,
    char **argv)
{
    strcpy(buf, line);
    return strops_split_argv(buf, argv, MAX_ARGS);
}

TEST strops_test_plain(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    ASSERT_EQ(3, split("per  a   b ", buf, argv));
    ASSERT_STR_EQ("per", argv[0]);
    ASSERT_STR_EQ("a", argv[1]);
    ASSERT_STR_EQ("b", argv[2]);
    ASSERT_EQ(NULL, argv[3]);
    ASSERT_EQ(0, split("   \n", buf, argv));
    ASSERT_EQ(NULL, argv[0]);
    PASS();
}

TEST strops_test_quoted_word(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    ASSERT_EQ(2, split("var \"a b\"", buf, argv));
    ASSERT_STR_EQ("var", argv[0]);
    ASSERT_STR_EQ("a b", argv[1]);
    PASS();
}

TEST strops_test_quote_in_word(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    ASSERT_EQ(2, split("key=\"a b\" next", buf, argv));
    ASSERT_STR_EQ("key=a b", argv[0]);
    ASSERT_STR_EQ("next", argv[1]);
    ASSERT_EQ(1, split("a\"b c\"d", buf, argv));
    ASSERT_STR_EQ("ab cd", argv[0]);
    ASSERT_EQ(1, split("\"a b\"c", buf, argv));
    ASSERT_STR_EQ("a bc", argv[0]);
    PASS();
}

TEST strops_test_empty_quoted(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    ASSERT_EQ(3, split("a \"\" b", buf, argv));
    ASSERT_STR_EQ("a", argv[0]);
    ASSERT_STR_EQ("", argv[1]);
    ASSERT_STR_EQ("b", argv[2]);
    PASS();
}

TEST strops_test_unterminated(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    /* The quoted part runs to the end of the string, the newline included */
    ASSERT_EQ(2, split("a \"b c\n", buf, argv));
    ASSERT_STR_EQ("a", argv[0]);
    ASSERT_STR_EQ("b c\n", argv[1]);
    ASSERT_EQ(1, split("x=\"b c", buf, argv));
    ASSERT_STR_EQ("x=b c", argv[0]);
    PASS();
}

TEST strops_test_too_many(
    void)
{
    char buf[64];
    char *argv[MAX_ARGS + 1];

    ASSERT_EQ(-1, split("1 2 3 4 5 6 7 8 9", buf, argv));
    ASSERT_EQ(MAX_ARGS, split("1 2 3 4 5 6 7 8", buf, argv));
    PASS();
}

SUITE(strops_split_argv_suite)
{
    RUN_TEST(strops_test_plain);
    RUN_TEST(strops_test_quoted_word);
    RUN_TEST(strops_test_quote_in_word);
    RUN_TEST(strops_test_empty_quoted);
    RUN_TEST(strops_test_unterminated);
    RUN_TEST(strops_test_too_many);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(strops_split_argv_suite);
    GREATEST_MAIN_END();
}
