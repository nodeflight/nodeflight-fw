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

#include "management/nfcp/nfcp_identity.h"
#include "management/nfcp/nfcp_pkt.h"

#include "core/identity.h"
#include "core/param.h"
#include "core/version.h"

#include <string.h>

_Static_assert(
    NFCP_IDENTITY_DIGEST_SIZE == SHA256_SIZE,
    "Digest field differs from SHA-256");

uint8_t nfcp_identity_commit(
    uint8_t *dst,
    const char *commit)
{
    uint8_t i;
    uint8_t nibble;

    /* The bound is the end of the text, not a constant, so the compiler keeps a loop instead of unrolling it */
    for (i = 0; commit[i] != '\0' && commit[i] != '-'; i++) {
        nibble = (uint8_t) (commit[i] - '0');
        if (nibble > 9) {
            nibble = (uint8_t) (commit[i] - 'a' + 10);
        }
        if (nibble > 15 || i >= 2 * NFCP_IDENTITY_COMMIT_SIZE) {
            break;
        }
        dst[i / 2] = (uint8_t) (dst[i / 2] << 4 | nibble);
    }
    if (i != 2 * NFCP_IDENTITY_COMMIT_SIZE || (commit[i] != '\0' && commit[i] != '-')) {
        memset(dst, 0, NFCP_IDENTITY_COMMIT_SIZE);
        return 0;
    }
    return (commit[i] == '-') ? NFCP_IDENTITY_FLAG_COMMIT | NFCP_IDENTITY_FLAG_DIRTY : NFCP_IDENTITY_FLAG_COMMIT;
}

int nfcp_identity_pack(
    uint8_t *dst)
{
    uint8_t *cur = dst + NFCP_PKT_IDENTITY_LEN;
    const uint8_t *bytes;
    uint8_t build_id_len = identity_get_build_id(&bytes);
    uint8_t flags;
    /* Read once, as the load may end meanwhile: the digest is final in every state but running, and never changes */
    identity_load_state_t load_state = identity_get_load_state();

    memset(cur, 0, NFCP_IDENTITY_LEN - NFCP_PKT_IDENTITY_LEN);
    if (build_id_len > NFCP_IDENTITY_BUILD_ID_SIZE) {
        build_id_len = NFCP_IDENTITY_BUILD_ID_SIZE;
    }
    memcpy(cur, bytes, build_id_len);
    cur += NFCP_IDENTITY_BUILD_ID_SIZE;

    flags = nfcp_identity_commit(cur, identity_get_commit());
    cur += NFCP_IDENTITY_COMMIT_SIZE;

    /* Both digests zero while loading: the configuration and the set of parameters are not final */
    if (load_state != IDENTITY_LOAD_RUNNING) {
        memcpy(cur, identity_get_config_digest(), NFCP_IDENTITY_DIGEST_SIZE);
        param_get_digest(cur + NFCP_IDENTITY_DIGEST_SIZE);
        flags |= NFCP_IDENTITY_FLAG_PARAM_DIGEST;
    }

    nfcp_pkt_identity_pack(
        dst,
        NFCP_PKT_IDENTITY_LEN,
        &(const nfcp_pkt_identity_t) {
            .load_state = (uint8_t) load_state,
            .flags = flags,
            .build_id_len = build_id_len,
            .version_major = VERSION_MAJOR,
            .version_minor = VERSION_MINOR,
        });
    return NFCP_IDENTITY_LEN;
}
