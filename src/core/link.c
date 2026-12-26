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
#include "lib/map.h"
#include "lib/strops.h"

#include "integration/rtos.h"

#include "core/log.h"

#include "tinyprintf.h"

#include <stdarg.h>
#include <stddef.h>

typedef struct lk_source_s lk_source_t;
typedef struct lk_request_s lk_request_t;

struct lk_source_s {
    const lk_named_type_t *outputs; /**< Output declaration of the module, terminated by LK_TYPE_NULL */
    void **storage;                 /**< Storage of each output, in the order of outputs */
};

struct lk_request_s {
    lk_request_t *next;
    char *module; /**< Module part of the link name */
    char *output; /**< Output part of the link name */
    lk_type_t type;
    void **target;
};

/** Sources by module instance name */
static map_t *lk_sources;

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
 * Resolves a request; returns NULL, or the first word of the error
 */
static const char *lk_resolve(
    const lk_request_t *req)
{
    const lk_source_t *src;
    int i;

    src = map_get(lk_sources, req->module);
    if (src == NULL) {
        return "Unknown";
    }

    for (i = 0; i < lk_output_count(src->outputs); i++) {
        if (strops_cmp(src->outputs[i].name, req->output) == 0) {
            if (src->outputs[i].type != req->type) {
                return "Bad type";
            }
            *req->target = src->storage[i];
            return NULL;
        }
    }

    return "Unknown";
}

void lk_init(
    void)
{
    lk_sources = map_create();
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
            tfp_snprintf(text, sizeof(text), "%s %s.%s", what, req->module, req->output);
            log_println("[link error]: %s", text);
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
    if (map_get(lk_sources, name) != NULL) {
        log_println("[link error]: Dup source %s", name);
        return -1;
    }

    num_outputs = lk_output_count(md->outputs);

    src = rtos_malloc(sizeof(lk_source_t));
    src->outputs = md->outputs;
    src->storage = rtos_malloc(sizeof(void *) * num_outputs);

    va_start(ap, name);
    for (i = 0; i < num_outputs; i++) {
        src->storage[i] = va_arg(ap, void *);
    }
    va_end(ap);

    map_set(lk_sources, name, src);
    return 0;
}

int lk_request(
    const char *name,
    lk_type_t type,
    void **target)
{
    lk_request_t *req;
    param_t *param;
    int dot;

    if (name[0] == '@') {
        /* A var line comes before its first use, so a parameter resolves at once */
        param = param_get(&name[1]);
        if (param == NULL) {
            log_println("[link error]: Unknown %s", name);
            return -1;
        }
        if (param_get_type(param) != type) {
            log_println("[link error]: Bad type %s", name);
            return -1;
        }
        *target = param_get_value_ptr(param);
        return 0;
    }

    for (dot = 0; name[dot] != '\0' && name[dot] != '.'; dot++) {
    }
    if (name[dot] == '\0' || dot == 0 || name[dot + 1] == '\0') {
        log_println("[link error]: Bad name %s", name);
        return -1;
    }

    req = rtos_malloc(sizeof(lk_request_t));
    /* One copy holds both parts: the dot becomes the terminator of the module part */
    req->module = strops_dup(name);
    req->module[dot] = '\0';
    req->output = &req->module[dot + 1];
    req->type = type;
    req->target = target;

    *lk_requests_tail = req;
    lk_requests_tail = &req->next;
    return 0;
}
