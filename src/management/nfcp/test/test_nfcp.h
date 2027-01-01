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

#pragma once

#include "management/nfcp/nfcp.h"
#include "integration/rtos.h"
#include "integration/test/test_alloc.h"

/**
 * Gives a class of an instance that no module init has set up its storage, and initializes it
 *
 * @param size of the storage, 0 for a class without
 */
static inline void test_nfcp_init_class(
    nfcp_t *nfcp,
    const nfcp_cls_t *cls,
    size_t size)
{
    nfcp->class_storage[cls->cls_id] = (size > 0) ? test_alloc(size) : NULL;
    if (cls->init(nfcp, nfcp->class_storage[cls->cls_id]) < 0) {
        fprintf(stderr, "[test error]: Cannot init class %u\n", cls->cls_id);
        exit(EXIT_FAILURE);
    }
}
