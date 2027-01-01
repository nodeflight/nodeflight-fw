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

#include "core/link.h"
#include "core/module.h"
#include "integration/rtos.h"
#include "lib/arming.h"
#include "management/nfcp/nfcp_armed.h"
#include "management/nfcp/nfcp_armed_md.h"

#include <stdbool.h>
#include <stddef.h>

typedef struct nfcp_armed_s nfcp_armed_t;

struct nfcp_armed_s {
    /* NULL until the link resolves at the end of the stage. Stays NULL if the stage stops before that */
    const arming_permit_t *permit;
    nfcp_armed_t *next;
};

/* Entries are only added: the memory of a stage that stopped is not used again */
static nfcp_armed_t *nfcp_armed_list;

MD_STORAGE(nfcp_armed, nfcp_armed_t);

int nfcp_armed_init(
    const md_decl_t *md,
    const char *name,
    md_arg_t *args,
    void *storage)
{
    nfcp_armed_t *armed = storage;

    if (lk_request(args[NFCP_ARMED_ARG_PERMIT].name, LK_TYPE_ARMING, (const void **) &armed->permit) < 0) {
        return -1;
    }

    /* The NFCP tasks of an earlier stage read the list during the load */
    rtos_critical_enter();
    armed->next = nfcp_armed_list;
    nfcp_armed_list = armed;
    rtos_critical_exit();
    return 0;
}

bool nfcp_armed_is_any(
    void)
{
    const nfcp_armed_t *armed;

    for (armed = nfcp_armed_list; armed != NULL; armed = armed->next) {
        if (armed->permit != NULL && arming_is_valid(armed->permit)) {
            return true;
        }
    }
    return false;
}
