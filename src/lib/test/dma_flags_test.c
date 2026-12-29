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

#include "lib/dma_flags.h"

#include "greatest.h"

/* RM0431 rev 5, 8.5.1, page 245: the first flag of streams 0 to 3, and of 4 to 7 */
static const uint8_t dma_flags_test_bits[4] = {0, 6, 16, 22};

/* The end of a transfer, TCIF, of streams 0 to 3 in LISR */
static const uint32_t dma_flags_test_complete[4] = {1UL << 5, 1UL << 11, 1UL << 21, 1UL << 27};

/* Every stream has ended a transfer at once: each handler takes and clears its own flag only */
TEST dma_flags_test_other_streams(
    void)
{
    uint32_t status = 0;
    unsigned int i;

    for (i = 0; i < 4; i++) {
        status |= dma_flags_test_complete[i];
    }
    for (i = 0; i < 4; i++) {
        uint32_t flags = dma_flags_get(status, dma_flags_test_bits[i]);

        ASSERT_EQ_FMT(1u << 5, (unsigned int) flags, "0x%x");
        ASSERT_EQ_FMT(
            (unsigned int) dma_flags_test_complete[i], (unsigned int) (flags << dma_flags_test_bits[i]), "0x%x");
    }
    PASS();
}

/* All flags of all streams: together the handlers clear each of them once */
TEST dma_flags_test_all_flags(
    void)
{
    const uint32_t status = 0x0f7d0f7dUL;
    uint32_t cleared = 0;
    unsigned int i;

    for (i = 0; i < 4; i++) {
        uint32_t clear = dma_flags_get(status, dma_flags_test_bits[i]) << dma_flags_test_bits[i];

        ASSERT_EQ_FMT(0u, (unsigned int) (cleared & clear), "0x%x");
        cleared |= clear;
    }
    ASSERT_EQ_FMT((unsigned int) status, (unsigned int) cleared, "0x%x");
    PASS();
}
SUITE(dma_flags)
{
    RUN_TEST(dma_flags_test_other_streams);
    RUN_TEST(dma_flags_test_all_flags);
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(dma_flags);
    GREATEST_MAIN_END();
}
