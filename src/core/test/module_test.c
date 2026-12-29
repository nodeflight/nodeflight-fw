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
 * Checks the table of module types of core/module.c, generated from the module descriptions: the CAP class numbers the
 * module types by their position, which is the order of their names (docs/nfcp-specification.md, GET_MODULE).
 */

#include "core/module.h"

#include "greatest.h"

#include <stddef.h>
#include <string.h>

TEST module_test_sorted(
    void)
{
    int count = md_get_decl_count();
    int i;

    ASSERT(count > 0);
    for (i = 1; i < count; i++) {
        ASSERT(strcmp(md_get_decl_by_id(i - 1)->name, md_get_decl_by_id(i)->name) < 0);
    }
    PASS();
}

TEST module_test_bounds(
    void)
{
    ASSERT_EQ(NULL, md_get_decl_by_id(-1));
    ASSERT_EQ(NULL, md_get_decl_by_id(md_get_decl_count()));
    PASS();
}

TEST module_test_decls(
    void)
{
    int count = md_get_decl_count();
    int i;

    for (i = 0; i < count; i++) {
        const md_decl_t *md = md_get_decl_by_id(i);
        ASSERT(md->name != NULL);
        ASSERT(md->init != NULL);
        ASSERT(md->storage_size != NULL);
    }
    PASS();
}

SUITE(module_test_index)
{
    RUN_TEST(module_test_sorted);
    RUN_TEST(module_test_bounds);
    RUN_TEST(module_test_decls);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(module_test_index);
    GREATEST_MAIN_END();
}
