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
 * Checks lib/sha256.c against the test vectors of FIPS 180-4 (NIST CSRC examples) and FIPS 180-2 appendix B.3.
 *
 * @program-verifies nffwlib-std-1@1
 */

#include "lib/sha256.h"

#include "greatest.h"
#include "lib/test/test_guard.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    const char *name;
    const char *message;
    uint32_t repeat;
    const char *digest;
} sha256_test_vector_t;

static const sha256_test_vector_t sha256_test_vectors[] = {
    {"empty", "", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
    {"abc", "abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
    {"448_bits",
     "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
     1,
     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
    {"896_bits",
     "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrst"
     "nopqrstu",
     1,
     "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"},
    {"million_a", "a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"},
    /*
     * 55, 56 and 64 bytes: the length fits in the last block, needs a block of its own, or follows a full block.
     * Digests from coreutils sha256sum.
     */
    {"55_bytes",
     "0123456789012345678901234567890123456789012345678901234",
     1,
     "f34d5a0f80c0cbf84c8c0b90218c22637abd199965249da736a20143c8c9c9d9"},
    {"56_bytes",
     "01234567890123456789012345678901234567890123456789012345",
     1,
     "83aa034bda83e458a0dc9cbce0d4e354716aa0ff770ed37ac0ed2b292052e4af"},
    {"64_bytes",
     "0123456789012345678901234567890123456789012345678901234567890123",
     1,
     "9674d9e078535b7cec43284387a6ee39956188e735a85452b0050b55341cda56"},
};

/* @verifies nffwlib-fn-2@1 */
TEST sha256_test_vector(
    const sha256_test_vector_t *vec)
{
    TEST_GUARDED(sha256_t) ctx;
    TEST_GUARDED(uint8_t[SHA256_SIZE]) digest;
    char hex[2 * SHA256_SIZE + 1];
    uint32_t len = strlen(vec->message);
    uint32_t i;
    uint32_t pos;
    uint32_t step;

    /* Fed in uneven pieces, so a piece crosses the end of a block */
    TEST_GUARD_SET(ctx);
    TEST_GUARD_SET(digest);
    sha256_init(&ctx.value);
    for (i = 0; i < vec->repeat; i++) {
        for (pos = 0, step = 1; pos < len; pos += step, step = step * 2 + 1) {
            sha256_update(&ctx.value, vec->message + pos, (pos + step > len) ? len - pos : step);
        }
    }
    sha256_final(&ctx.value, digest.value);
    ASSERT_GUARD(ctx);
    ASSERT_GUARD(digest);

    for (i = 0; i < SHA256_SIZE; i++) {
        snprintf(&hex[2 * i], 3, "%02x", digest.value[i]);
    }
    ASSERT_STR_EQ(vec->digest, hex);
    PASS();
}

SUITE(sha256_vectors)
{
    size_t i;

    for (i = 0; i < sizeof(sha256_test_vectors) / sizeof(sha256_test_vectors[0]); i++) {
        greatest_set_test_suffix(sha256_test_vectors[i].name);
        RUN_TEST1(sha256_test_vector, &sha256_test_vectors[i]);
    }
}

GREATEST_MAIN_DEFS();

int main(
    int argc,
    char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(sha256_vectors);
    GREATEST_MAIN_END();
}
