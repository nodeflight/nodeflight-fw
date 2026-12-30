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
#include "core/identity.h"
#include "core/module.h"
#include "core/param.h"
#include "core/map.h"
#include "lib/strops.h"

#include "integration/rtos.h"

#include "core/log.h"

#include "tinyprintf.h"

#include <stdarg.h>
#include <stddef.h>
#include <string.h>

typedef struct lk_source_s lk_source_t;
typedef struct lk_request_s lk_request_t;

struct lk_source_s {
    const lk_named_type_t *outputs; /**< Output declaration of the module, terminated by LK_TYPE_NULL */
    const void *storage[];          /**< Storage of each output, in the order of outputs */
};

struct lk_request_s {
    lk_request_t *next;
    lk_type_t type;
    const void **target;
    char name[]; /**< Link name, <module>.<output> */
};

/** Sources by module instance name */
static map_t lk_sources;

/** Requests in configuration order, resolved by lk_connect() */
static lk_request_t *lk_requests;
static lk_request_t **lk_requests_tail;
/** The link to the first request after the last lk_connect(); the requests from there on are not resolved */
static lk_request_t **lk_requests_unresolved;

static int lk_output_count(
    const lk_named_type_t *outputs)
{
    int count = 0;
    while (outputs != NULL && outputs[count].type != LK_TYPE_NULL) {
        count++;
    }
    return count;
}

/**
 * Returns the length of the module part of a link name <module>.<output>, or 0 for a name of another form
 */
static size_t lk_module_len(
    const char *name)
{
    size_t dot = 0;

    while (name[dot] != '\0' && name[dot] != '.') {
        dot++;
    }
    return (name[dot] == '\0' || name[dot + 1] == '\0') ? 0 : dot;
}

const void *lk_find(
    const char *name,
    lk_type_t *type)
{
    map_iter_t iter;
    const char *module;
    void *value;
    size_t len;
    int i;

    if (name[0] == '@') {
        param_t *param = param_get(&name[1]);

        if (param == NULL) {
            return NULL;
        }
        *type = param_get_type(param);
        return param_get_value_ptr(param);
    }

    len = lk_module_len(name);
    if (len == 0) {
        return NULL;
    }
    /* Not map_get(), which needs a terminated copy of the module part */
    map_iter_start(&iter, &lk_sources);
    while (map_iter_next(&iter, &module, &value)) {
        if (strncmp(module, name, len) == 0 && module[len] == '\0') {
            const lk_source_t *src = value;

            for (i = 0; i < lk_output_count(src->outputs); i++) {
                if (strops_cmp(src->outputs[i].name, &name[len + 1]) == 0) {
                    *type = src->outputs[i].type;
                    return src->storage[i];
                }
            }
            return NULL;
        }
    }
    return NULL;
}

/**
 * Resolves a request; returns NULL, or the first word of the error
 */
static const char *lk_resolve(
    const lk_request_t *req)
{
    lk_type_t type;
    const void *storage = lk_find(req->name, &type);

    if (storage == NULL) {
        return "Unknown";
    }
    if (type != req->type) {
        return "Bad type";
    }
    *req->target = storage;
    return NULL;
}

void lk_init(
    void)
{
    map_init(&lk_sources);
    lk_requests = NULL;
    lk_requests_tail = &lk_requests;
    lk_requests_unresolved = &lk_requests;
}

int lk_connect(
    char *reason)
{
    const lk_request_t *req;
    const char *what;
    char text[LOG_MAX_LEN + 1];
    int status = 0;

    /* Every request is resolved, so the log names every broken link of the stage */
    for (req = *lk_requests_unresolved; req != NULL; req = req->next) {
        what = lk_resolve(req);
        if (what != NULL) {
            tfp_snprintf(text, sizeof(text), "%s %s", what, req->name);
            log_synced_println("[link error]: %s", text);
            if (status == 0) {
                tfp_snprintf(reason, IDENTITY_REASON_SIZE, "%s", text);
            }
            status = -1;
        }
    }
    lk_requests_unresolved = lk_requests_tail;
    return status;
}

int lk_register(
    const md_decl_t *md,
    const char *name,
    ...)
{
    lk_source_t *src;
    int num_outputs;
    int i;
    va_list ap;

    if (name == NULL) {
        /* No link name can refer to the outputs of an unnamed instance */
        return 0;
    }
    if (map_get(&lk_sources, name) != NULL) {
        log_synced_println("[link error]: Dup source %s", name);
        return -1;
    }

    num_outputs = lk_output_count(md->outputs);

    if (rtos_alloc((void **) &src, sizeof(lk_source_t) + sizeof(void *) * num_outputs) < 0) {
        return -1;
    }
    src->outputs = md->outputs;

    va_start(ap, name);
    for (i = 0; i < num_outputs; i++) {
        src->storage[i] = va_arg(ap, void *);
    }
    va_end(ap);

    return map_set(&lk_sources, name, src);
}

int lk_request(
    const char *name,
    lk_type_t type,
    const void **target)
{
    lk_request_t *req;
    lk_type_t found;
    const void *value;

    if (name[0] == '@') {
        /* A var line comes before its first use, so a parameter resolves at once */
        value = lk_find(name, &found);
        if (value == NULL) {
            log_synced_println("[link error]: Unknown %s", name);
            return -1;
        }
        if (found != type) {
            log_synced_println("[link error]: Bad type %s", name);
            return -1;
        }
        *target = value;
        return 0;
    }

    if (lk_module_len(name) == 0) {
        log_synced_println("[link error]: Bad name %s", name);
        return -1;
    }

    if (rtos_alloc((void **) &req, sizeof(lk_request_t) + strlen(name) + 1) < 0) {
        return -1;
    }
    strcpy(req->name, name);
    req->type = type;
    req->target = target;

    *lk_requests_tail = req;
    lk_requests_tail = &req->next;
    return 0;
}
