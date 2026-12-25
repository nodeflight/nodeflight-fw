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

#include "lib/strops.h"
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include "integration/rtos.h"

/* TODO: unit test */
int strops_cmp(
    const char *stra,
    const char *strb)
{
    while (*stra != '\0' && *strb != '\0') {
        if (*stra < *strb) {
            return -1;
        }
        if (*stra > *strb) {
            return 1;
        }
        stra++;
        strb++;
    }
    if (*stra == '\0' && *strb != '\0') {
        return -1;
    }
    if (*stra != '\0' && *strb == '\0') {
        return 1;
    }
    return 0;
}

/* TODO: unit test */
int strops_line_copy(
    char *dst,
    int dst_len,
    const char **ptr)
{
    int status = 0;

    /* Always keep space for termination */
    dst_len--;

    while (**ptr != '\n' && **ptr != '\0') {
        if (dst_len > 0) {
            *dst = **ptr;
            dst++;
            dst_len--;
        } else {
            status = -1;
        }
        (*ptr)++;
    }
    *dst = '\0';

    /* Skip newline, to start on next line next time */
    if (**ptr == '\n') {
        (*ptr)++;
    }

    return status;
}

char *strops_dup(
    const char *source)
{
    int len;
    int i;
    char *dest;

    len = 0;
    while (source[len] != '\0') {
        len++;
    }
    dest = rtos_malloc(len + 1);
    for (i = 0; i < len; i++) {
        dest[i] = source[i];
    }
    dest[len] = '\0';
    return dest;
}

int strops_parse_int(
    const char *word,
    int32_t *value)
{
    bool neg = false;
    int32_t res = 0;

    if (*word == '-') {
        word++;
        neg = true;
    }

    if (*word < '0' || *word > '9') {
        return -1;
    }

    while (*word >= '0' && *word <= '9') {
        int32_t digit = *word - '0';
        if (res > (INT32_MAX - digit) / 10) {
            return -1;
        }
        res = (res * 10) + digit;
        word++;
    }

    if (*word != '\0') {
        return -1;
    }

    *value = neg ? -res : res;
    return 0;
}

/* Every binary32 value and every midpoint between two neighbours has at most 113 significant digits, the most for
 * an odd multiple of 2^-150 near 2^-125. A word of more digits keeps 113: no rounding boundary lies strictly between
 * the kept digits and the kept digits plus one unit in their last place, so the dropped digits only break ties. */
#define STROPS_FLOAT_DIGITS 113

/* The divisor of strops_parse_float() reaches 399 bits, 5^158 * 2^32 for 113 digits just above 2^-150, and the
 * dividend stays below twice the divisor */
#define STROPS_BIG_WORDS    13

/* The integer helpers below are neither inlined nor unrolled: -O3 would take 4.4 KB for the parse instead of 0.9 KB on
 * the Cortex-M7, a speed a parse at configuration load does not need */

/**
 * Multiplies an unsigned integer of STROPS_BIG_WORDS words, least significant first, by mul and adds add
 */
static __attribute__((noinline)) void strops_big_mul_add(
    uint32_t *big,
    uint32_t mul,
    uint32_t add)
{
    uint64_t carry = add;
    int32_t i;

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (i = 0; i < STROPS_BIG_WORDS; i++) {
        carry += (uint64_t) big[i] * mul;
        big[i] = (uint32_t) carry;
        carry >>= 32;
    }
}

static __attribute__((noinline)) void strops_big_shl(
    uint32_t *big,
    int32_t bits)
{
    int32_t words = bits / 32;
    int32_t rest = bits % 32;
    int32_t i;

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (i = STROPS_BIG_WORDS - 1; i >= 0; i--) {
        uint32_t high = (i >= words) ? big[i - words] : 0;
        uint32_t low = (i > words) ? big[i - words - 1] : 0;
        big[i] = (rest == 0) ? high : ((high << rest) | (low >> (32 - rest)));
    }
}

static __attribute__((noinline)) int32_t strops_big_bitlen(
    const uint32_t *big)
{
    int32_t i;

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (i = STROPS_BIG_WORDS - 1; i >= 0; i--) {
        if (big[i] != 0) {
            return (i * 32) + 32 - __builtin_clz(big[i]);
        }
    }
    return 0;
}

static __attribute__((noinline)) int strops_big_cmp(
    const uint32_t *a,
    const uint32_t *b)
{
    int32_t i;

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (i = STROPS_BIG_WORDS - 1; i >= 0; i--) {
        if (a[i] != b[i]) {
            return (a[i] < b[i]) ? -1 : 1;
        }
    }
    return 0;
}

/**
 * Subtracts sub from big, which is not less than sub
 */
static __attribute__((noinline)) void strops_big_sub(
    uint32_t *big,
    const uint32_t *sub)
{
    uint64_t borrow = 0;
    int32_t i;

#if defined(__clang__)
#pragma clang loop unroll(disable)
#endif
    for (i = 0; i < STROPS_BIG_WORDS; i++) {
        uint64_t diff = (uint64_t) big[i] - sub[i] - borrow;
        big[i] = (uint32_t) diff;
        borrow = diff >> 63;
    }
}

int strops_parse_float(
    const char *word,
    float *value)
{
    /* The word is num * 10^exp10 plus the dropped digits, then num / den * 2^exp2 */
    uint32_t num[STROPS_BIG_WORDS] = {0};
    uint32_t den[STROPS_BIG_WORDS] = {1};
    uint32_t bits = 0;
    bool has_digits = false;
    bool in_fraction = false;
    bool dropped = false;
    int32_t kept = 0;
    int32_t exp10 = 0;
    int32_t exp2 = 0;
    int32_t shift;
    int32_t i;

    if (*word == '-') {
        word++;
        bits = 0x80000000u;
    }

    /* The length of a word is bounded by the line buffer, so the counters cannot overflow */
    for (; *word != '\0'; word++) {
        if (*word == '.' && !in_fraction) {
            in_fraction = true;
            continue;
        }
        if (*word < '0' || *word > '9') {
            return -1;
        }
        uint32_t digit = (uint32_t) (*word - '0');
        has_digits = true;
        if (kept == STROPS_FLOAT_DIGITS) {
            dropped |= digit != 0;
            if (!in_fraction) {
                exp10++;
            }
            continue;
        }
        /* A leading zero only moves the point */
        if (digit != 0 || kept > 0) {
            strops_big_mul_add(num, 10, digit);
            kept++;
        }
        if (in_fraction) {
            exp10--;
        }
    }
    if (!has_digits) {
        return -1;
    }

    /* The leading digit is at 10^(exp10 + kept - 1): below 10^-46 the word rounds to zero, being below 2^-150, half
     * the smallest subnormal; from 10^39 it exceeds 2^128 and overflows */
    if (kept > 0 && exp10 + kept > -46) {
        if (exp10 + kept > 39) {
            return -1;
        }
        for (; exp10 > 0; exp10--) {
            strops_big_mul_add(num, 10, 0);
        }
        for (; exp10 < 0; exp10++) {
            strops_big_mul_add(den, 5, 0);
            exp2--;
        }

        /* Scales num / den into [2^24, 2^25), the 24 bits of a significand and a rounding bit. The scale stops at
         * 2^-150, where the rounding bit is that of the subnormals. den gets the 24 shifts of the division below. */
        shift = 24 - (strops_big_bitlen(num) - strops_big_bitlen(den));
        if (shift > exp2 + 150) {
            shift = exp2 + 150;
        }
        if (shift >= 0) {
            strops_big_shl(num, shift);
            strops_big_shl(den, 24);
        } else {
            strops_big_shl(den, 24 - shift);
        }
        /* The bit lengths leave the quotient below 2^25, and above 2^23 before the clamp */
        if (shift < exp2 + 150 && strops_big_cmp(num, den) < 0) {
            strops_big_shl(num, 1);
            shift++;
        }

        uint32_t quot = 0;
        for (i = 0; i < 25; i++) {
            quot <<= 1;
            if (strops_big_cmp(num, den) >= 0) {
                strops_big_sub(num, den);
                quot |= 1;
            }
            strops_big_shl(num, 1);
        }

        /* Round half to even; a remainder or a dropped nonzero digit puts the word above the half */
        uint32_t mant = quot >> 1;
        if ((quot & 1) != 0 && (dropped || strops_big_bitlen(num) > 0 || (mant & 1) != 0)) {
            mant++;
        }
        /* A carry of mant into bit 24 or from subnormal into bit 23 steps the exponent field */
        mant += (uint32_t) (exp2 - shift + 150) << 23;
        if (mant >= 0x7f800000u) {
            return -1;
        }
        bits |= mant;
    }

    memcpy(value, &bits, sizeof(bits));
    return 0;
}

char **strops_argv_dup(
    char *const *argv)
{
    const char *cur_char;
    int argc = 0;
    int buflen = 0;

    /* Calculate memory usage */
    argc = 0;
    buflen = 0;
    while (argv[argc] != NULL) {
        for (cur_char = argv[argc]; *cur_char != '\0'; cur_char++) {
            buflen++;
        }
        buflen++; /* null byte */
        argc++;
    }

    /* Allocate */
    char **out_argv;
    char *out_buf;

    out_argv = rtos_malloc(sizeof(char *) * (argc + 1));
    out_buf = rtos_malloc(sizeof(char) * buflen);

    /* Copy */
    argc = 0;
    buflen = 0;
    while (argv[argc] != NULL) {
        out_argv[argc] = &out_buf[buflen];
        for (cur_char = argv[argc]; *cur_char != '\0'; cur_char++) {
            out_buf[buflen++] = *cur_char;
        }
        out_buf[buflen++] = '\0';
        argc++;
    }
    out_argv[argc] = NULL;

    return out_argv;
}

int strops_get_argc(
    char *const *argv)
{
    int argc = 0;
    while (argv[argc] != NULL) {
        argc++;
    }
    return argc;
}

int strops_split_argv(
    char *src,
    char **argv,
    int max_argc)
{
    char *in_ptr = src;
    char *out_ptr = src;
    int argc = 0;

    while (*in_ptr != '\n' && *in_ptr != '\0') {
        /* Locate start of argument */
        while (*in_ptr == ' ') {
            in_ptr++;
        }

        /* Exit if end of string */
        if (*in_ptr == '\n' || *in_ptr == '\0') {
            break;
        }

        if (argc == max_argc) {
            return -1;
        }

        /* A quote anywhere in a word opens or closes a quoted part, as in a shell: a"b c"d gives "ab cd". An
         * unterminated quote runs to the end of the string, the newline included. */
        argv[argc++] = out_ptr;
        bool quoted = false;
        while (*in_ptr != '\0') {
            if (*in_ptr == '"') {
                quoted = !quoted;
                in_ptr++;
            } else if (!quoted && (*in_ptr == ' ' || *in_ptr == '\n')) {
                break;
            } else {
                *(out_ptr++) = *(in_ptr++);
            }
        }
        if (*in_ptr != '\0') {
            /* Make sure to skip null-byte written by out_ptr on next line, if overlaps */
            in_ptr++;
        }
        *(out_ptr)++ = '\0';
    }
    argv[argc] = NULL;
    return argc;
}
