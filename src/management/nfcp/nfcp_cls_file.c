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
 * The class FILE of docs/nfcp-specification.md section 7.3: the files of the volumes, through core/file.h.
 * Every operation is a request, answered from the status byte on.
 *
 * The response is built in a buffer on the stack before the transmission is taken: a file operation can take
 * hundreds of milliseconds on an SD card, and the log waits for the transmission meanwhile.
 *
 * The storage holds the open file of the session, a second file for CHECKSUM, which leaves the open one as it is, and a
 * directory for LIST, for the life of the instance.
 *
 * The open file holds its volume, so EXPORT of the volume gets BUSY in every session meanwhile. The directory of LIST
 * does not: LIST opens it again after an export.
 */

#include "management/nfcp/nfcp_cls_file.h"
#include "management/nfcp/nfcp.h"
#include "management/nfcp/nfcp_cls_file_pkt.h"
#include "management/nfcp/nfcp_cls_mgmt.h"

#include "core/disk_access.h"
#include "core/file.h"
#include "core/identity.h"
#include "integration/rtos.h"
#include "lib/crc32.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* Room for the payload of a response, after its header */
#define NFCP_CLS_FILE_PAYLOAD_SIZE (NFCP_MAX_PACKET_LENGTH - NFCP_PKT_HDR_CALL_LEN)

/* Largest chunk of READ: the maximum packet size minus 8 */
#define NFCP_CLS_FILE_CHUNK_MAX (NFCP_CLS_FILE_PAYLOAD_SIZE - NFCP_CLS_FILE_PKT_READ_RESP_LEN)

/* Longest name in a response of LIST, in bytes */
#define NFCP_CLS_FILE_NAME_MAX (NFCP_CLS_FILE_PAYLOAD_SIZE - NFCP_CLS_FILE_PKT_LIST_RESP_LEN)

/* One byte more than fits, which tells a longer name, and the terminator */
typedef char nfcp_cls_file_name_t[NFCP_CLS_FILE_NAME_MAX + 2];

_Static_assert(
    NFCP_PKT_HDR_CALL_LEN + NFCP_CLS_FILE_PKT_RENAME_REQ_LEN + 2 * NFCP_CLS_FILE_PATH_MAX + 1 <= NFCP_MAX_PACKET_LENGTH,
    "RENAME with two paths does not fit");

/* An entry of STAT and LIST */
typedef struct nfcp_cls_file_entry_s {
    uint8_t type;
    uint8_t flags;
    uint32_t size;
} nfcp_cls_file_entry_t;

/**
 * Writes the payload of a response from the status byte on
 *
 * @param dst room for NFCP_CLS_FILE_PAYLOAD_SIZE bytes
 * @return the length of the payload
 */
typedef int (*nfcp_cls_file_build_t)(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len);

static const uint8_t nfcp_cls_file_statuses[] = {
    [FILE_OK] = NFCP_STATUS_OK,
    [FILE_NOT_FOUND] = NFCP_STATUS_NOT_FOUND,
    [FILE_EXISTS] = NFCP_STATUS_EXISTS,
    [FILE_DENIED] = NFCP_STATUS_DENIED,
    [FILE_FULL] = NFCP_STATUS_FULL,
    [FILE_BUSY] = NFCP_STATUS_BUSY,
    [FILE_EXPORTED] = NFCP_STATUS_BUSY,
    [FILE_READ_ONLY] = NFCP_STATUS_READ_ONLY,
    [FILE_INVALID] = NFCP_STATUS_INVALID,
    [FILE_NO_FILE_SYSTEM] = NFCP_STATUS_IO,
    [FILE_NOT_READY] = NFCP_STATUS_IO,
    [FILE_STALE] = NFCP_STATUS_IO,
    [FILE_IO] = NFCP_STATUS_IO,
};

_Static_assert(
    sizeof(nfcp_cls_file_statuses) == FILE_IO + 1,
    "File status without an NFCP status");

static int nfcp_cls_file_init(
    nfcp_t *nfcp,
    void *cls_storage);

static void nfcp_cls_file_reset(
    nfcp_t *nfcp,
    void *cls_storage);

static nfcp_status_t nfcp_cls_file_from_file(
    file_status_t res)
{
    return (nfcp_status_t) nfcp_cls_file_statuses[res];
}

/**
 * Writes a response of the status byte alone
 */
static int nfcp_cls_file_status(
    uint8_t *dst,
    nfcp_status_t status)
{
    return nfcp_cls_file_pkt_status_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_status_t) {
            .status = status,
        });
}

/**
 * Copies the path of a request into dst with a terminator, checks the path rules, and finds its volume
 *
 * @param root  true where / alone, the root, is allowed; *dacc is then NULL
 * @return OK; INVALID for a broken rule; NOT_FOUND for an unknown volume; BUSY for a volume that the USB host owns
 */
static nfcp_status_t nfcp_cls_file_path(
    char *dst,
    const char *src,
    uint16_t len,
    bool root,
    const disk_access_t **dacc)
{
    uint16_t start = 1;
    uint16_t i;
    char *vol_end;

    *dacc = NULL;
    if (len < 1 || len > NFCP_CLS_FILE_PATH_MAX || src[0] != '/') {
        return NFCP_STATUS_INVALID;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
    if (len == 1) {
        return root ? NFCP_STATUS_OK : NFCP_STATUS_INVALID;
    }

    /* FatFs takes \ as a separator too; the terminator at len ends the last component */
    for (i = 1; i <= len; i++) {
        char c = dst[i];
        if ((c == '\0' && i < len) || c == '\\') {
            return NFCP_STATUS_INVALID;
        }
        if (c == '/' || i == len) {
            uint16_t n = i - start;
            if (n == 0 || (dst[start] == '.' && (n == 1 || (n == 2 && dst[start + 1] == '.')))) {
                return NFCP_STATUS_INVALID;
            }
            start = i + 1;
        }
    }

    /* The volume, bytewise; FatFs would match it without case */
    vol_end = strchr(&dst[1], '/');
    if (vol_end != NULL) {
        *vol_end = '\0';
    }
    *dacc = disk_access_get(&dst[1]);
    if (vol_end != NULL) {
        *vol_end = '/';
    }
    if (*dacc == NULL) {
        return NFCP_STATUS_NOT_FOUND;
    }
    return (disk_access_get_owner(*dacc) == DISK_ACCESS_OWNER_HOST) ? NFCP_STATUS_BUSY : NFCP_STATUS_OK;
}

/**
 * Checks a write to the volume dacc: BUSY while the configuration loads, as the loader may have the files open;
 * READ_ONLY on a volume that cannot be written
 *
 * Forgets the directory of LIST, which the write can change or remove.
 */
static nfcp_status_t nfcp_cls_file_writable(
    nfcp_cls_file_t *file,
    const disk_access_t *dacc)
{
    file->list.state = NFCP_CLS_FILE_LIST_NONE;
    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        return NFCP_STATUS_BUSY;
    }
    return disk_access_is_read_only(dacc) ? NFCP_STATUS_READ_ONLY : NFCP_STATUS_OK;
}

static void nfcp_cls_file_entry(
    nfcp_cls_file_entry_t *entry,
    const file_info_t *info)
{
    bool is_dir = info->type == FILE_TYPE_DIR;

    entry->type = is_dir ? NFCP_CLS_FILE_TYPE_DIR : NFCP_CLS_FILE_TYPE_FILE;
    entry->flags = info->read_only ? NFCP_CLS_FILE_FLAG_READ_ONLY : 0;
    entry->size = is_dir ? 0 : info->u.file.size;
}

/**
 * Closes the open file of the session, if any
 */
static file_status_t nfcp_cls_file_close_file(
    nfcp_cls_file_t *file)
{
    return (file_get_state(file->file) == FILE_CLOSED) ? FILE_OK : file_close(file->file);
}

/**
 * Returns the length of a name cut to room bytes at a UTF-8 character boundary, and sets the flag NAME_CUT if cut
 */
static uint16_t nfcp_cls_file_name_len(
    const char *name,
    uint16_t room,
    uint8_t *flags)
{
    size_t len = strlen(name);

    if (len <= room) {
        return (uint16_t) len;
    }
    /* name[room] is the first byte left out: a continuation byte belongs to a character that starts before */
    while (room > 0 && ((uint8_t) name[room] & 0xc0) == 0x80) {
        room--;
    }
    *flags |= NFCP_CLS_FILE_FLAG_NAME_CUT;
    return room;
}

/**
 * Opens the directory path for LIST, before entry 0
 */
static file_status_t nfcp_cls_file_opendir(
    nfcp_cls_file_t *file,
    const char *path)
{
    nfcp_cls_file_list_t *list = &file->list;
    file_status_t res = file_dir_open(file->dir, path);

    if (res != FILE_OK) {
        list->state = NFCP_CLS_FILE_LIST_NONE;
        return res;
    }
    list->state = NFCP_CLS_FILE_LIST_OPEN;
    list->u.open.next = 0;
    strcpy(list->u.open.path, path);
    return FILE_OK;
}

/**
 * Reads the directory of LIST up to entry index; the name is empty after the last entry
 */
static file_status_t nfcp_cls_file_readdir_to(
    nfcp_cls_file_t *file,
    uint16_t index,
    nfcp_cls_file_name_t name,
    file_info_t *info)
{
    nfcp_cls_file_list_t *list = &file->list;
    file_status_t res;

    for (;;) {
        res = file_dir_read(file->dir, name, sizeof(nfcp_cls_file_name_t), info);
        if (res != FILE_OK) {
            list->state = NFCP_CLS_FILE_LIST_NONE;
            return res;
        }
        /* After the last entry, next stays: a later index ends too */
        if (name[0] == '\0' || list->u.open.next++ == index) {
            return FILE_OK;
        }
    }
}

/**
 * Reads entry index of the directory path; the name is empty after the last entry
 *
 * Continues the directory of the previous LIST when it is the same and index is not before it, else reads from the
 * start. Index 0 always reads from the start: after an empty directory, it is not before the previous LIST, and the
 * firmware can have added files meanwhile.
 */
static file_status_t nfcp_cls_file_readdir(
    nfcp_cls_file_t *file,
    const char *path,
    uint16_t index,
    nfcp_cls_file_name_t name,
    file_info_t *info)
{
    nfcp_cls_file_list_t *list = &file->list;
    file_status_t res;

    if (index > 0 && list->state == NFCP_CLS_FILE_LIST_OPEN && index >= list->u.open.next &&
        strcmp(path, list->u.open.path) == 0) {
        res = nfcp_cls_file_readdir_to(file, index, name, info);
        if (res != FILE_STALE) {
            return res;
        }
        /* The disk was exported since the previous LIST */
    }
    res = nfcp_cls_file_opendir(file, path);
    return (res == FILE_OK) ? nfcp_cls_file_readdir_to(file, index, name, info) : res;
}

static int nfcp_cls_file_stat_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_path_req_t preq;
    nfcp_cls_file_path_t path;
    const disk_access_t *dacc;
    nfcp_cls_file_entry_t entry;
    file_info_t info;
    nfcp_status_t status;

    if (nfcp_cls_file_pkt_path_req_unpack(&preq, req, req_len) < 0) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_file_path(path, preq.path, preq.path_len, false, &dacc);
    if (status == NFCP_STATUS_OK) {
        status = nfcp_cls_file_from_file(file_get_info(path, &info));
    }
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }
    nfcp_cls_file_entry(&entry, &info);
    return nfcp_cls_file_pkt_stat_resp_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_stat_resp_t) {
            .status = NFCP_STATUS_OK,
            .type = entry.type,
            .flags = entry.flags,
            .size = entry.size,
        });
}

static int nfcp_cls_file_list_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_list_req_t lreq;
    nfcp_cls_file_path_t path;
    const disk_access_t *dacc;
    nfcp_cls_file_entry_t entry = {
        .type = NFCP_CLS_FILE_TYPE_NONE,
    };
    nfcp_cls_file_name_t name = "";
    uint16_t name_len;
    file_info_t info;
    nfcp_status_t status;

    if (nfcp_cls_file_pkt_list_req_unpack(&lreq, req, req_len) < 0) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_file_path(path, lreq.path, lreq.path_len, true, &dacc);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }

    if (dacc == NULL) {
        /* The root: the volumes */
        const disk_access_t *vol = disk_access_get_by_index(lreq.index);
        if (vol != NULL) {
            entry.type = NFCP_CLS_FILE_TYPE_DIR;
            entry.flags = disk_access_is_read_only(vol) ? NFCP_CLS_FILE_FLAG_READ_ONLY : 0;
            strncat(name, disk_access_get_name(vol), sizeof(name) - 1);
        }
    } else {
        status = nfcp_cls_file_from_file(nfcp_cls_file_readdir(file, path, lreq.index, name, &info));
        if (status != NFCP_STATUS_OK) {
            return nfcp_cls_file_status(dst, status);
        }
        if (name[0] != '\0') {
            nfcp_cls_file_entry(&entry, &info);
        }
    }

    /* Before the pack, as it sets a flag */
    name_len = nfcp_cls_file_name_len(name, NFCP_CLS_FILE_NAME_MAX, &entry.flags);
    return nfcp_cls_file_pkt_list_resp_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_list_resp_t) {
            .status = NFCP_STATUS_OK,
            .type = entry.type,
            .flags = entry.flags,
            .size = entry.size,
            .name = name,
            .name_len = name_len,
        });
}

static int nfcp_cls_file_open_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_open_req_t oreq;
    nfcp_cls_file_path_t path;
    const disk_access_t *dacc;
    nfcp_status_t status;

    if (nfcp_cls_file_pkt_open_req_unpack(&oreq, req, req_len) < 0 || oreq.mode > NFCP_CLS_FILE_MODE_WRITE) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_file_path(path, oreq.path, oreq.path_len, false, &dacc);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }
    if (!nfcp_cls_mgmt_has_session(nfcp)) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_NO_SESSION);
    }

    /* Closed first, so that an OPEN that fails leaves no file open */
    nfcp_cls_file_close_file(file);
    if (oreq.mode == NFCP_CLS_FILE_MODE_WRITE) {
        status = nfcp_cls_file_writable(file, dacc);
        if (status != NFCP_STATUS_OK) {
            return nfcp_cls_file_status(dst, status);
        }
    }

    status = nfcp_cls_file_from_file(
        file_open(file->file, path, (oreq.mode == NFCP_CLS_FILE_MODE_READ) ? FILE_MODE_READ : FILE_MODE_REPLACE));
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }
    return nfcp_cls_file_pkt_open_resp_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_open_resp_t) {
            .status = NFCP_STATUS_OK,
            .size = file_get_size(file->file),
        });
}

/**
 * Reads size bytes from offset on: fewer at the end of the file, none after it
 */
static file_status_t nfcp_cls_file_read_at(
    file_t *file,
    uint32_t offset,
    uint8_t *dst,
    uint32_t size,
    uint32_t *done)
{
    file_status_t res;

    if (offset >= file_get_size(file)) {
        *done = 0;
        return FILE_OK;
    }
    res = file_seek(file, offset);
    return (res == FILE_OK) ? file_read(file, dst, size, done) : res;
}

static int nfcp_cls_file_read_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_read_req_t rreq;
    uint8_t *data = &dst[NFCP_CLS_FILE_PKT_READ_RESP_LEN];
    uint32_t len;
    file_status_t res;

    if (req_len != NFCP_CLS_FILE_PKT_READ_REQ_LEN) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    if (file_get_state(file->file) == FILE_CLOSED) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_NOT_OPEN);
    }
    nfcp_cls_file_pkt_read_req_unpack(&rreq, req, req_len);

    len = (rreq.length < NFCP_CLS_FILE_CHUNK_MAX) ? rreq.length : NFCP_CLS_FILE_CHUNK_MAX;
    res = nfcp_cls_file_read_at(file->file, rreq.offset, data, len, &len);
    if (res != FILE_OK) {
        return nfcp_cls_file_status(dst, nfcp_cls_file_from_file(res));
    }

    return nfcp_cls_file_pkt_read_resp_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_read_resp_t) {
            .status = NFCP_STATUS_OK,
            .crc32 = crc32_update(0, data, len),
            .data = data,
            .data_len = (uint16_t) len,
        });
}

static int nfcp_cls_file_write_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_write_req_t wreq;
    nfcp_status_t status = NFCP_STATUS_OK;
    file_status_t res;

    if (nfcp_cls_file_pkt_write_req_unpack(&wreq, req, req_len) < 0 || wreq.data_len == 0) {
        status = NFCP_STATUS_INVALID;
    } else if (file_get_state(file->file) == FILE_CLOSED) {
        status = NFCP_STATUS_NOT_OPEN;
    } else if (crc32_update(0, wreq.data, wreq.data_len) != wreq.crc32) {
        status = NFCP_STATUS_CHECKSUM;
    } else if (file_get_state(file->file) != FILE_OPEN_WRITE) {
        status = NFCP_STATUS_DENIED;
    } else if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        status = NFCP_STATUS_BUSY;
    } else if (wreq.offset > file_get_size(file->file)) {
        /* A write never leaves a gap */
        status = NFCP_STATUS_RANGE;
    } else {
        res = file_seek(file->file, wreq.offset);
        if (res == FILE_OK) {
            res = file_write(file->file, wreq.data, wreq.data_len);
        }
        status = nfcp_cls_file_from_file(res);
    }
    return nfcp_cls_file_status(dst, status);
}

static int nfcp_cls_file_close_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    if (req_len != 0) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    return nfcp_cls_file_status(dst, nfcp_cls_file_from_file(nfcp_cls_file_close_file(file)));
}

static int nfcp_cls_file_rename_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_rename_req_t rreq;
    nfcp_cls_file_path_t from;
    nfcp_cls_file_path_t to;
    const disk_access_t *dacc_from;
    const disk_access_t *dacc_to;
    const char *sep;
    uint16_t from_len;
    nfcp_status_t status;

    if (nfcp_cls_file_pkt_rename_req_unpack(&rreq, req, req_len) < 0 ||
        (rreq.flags & ~NFCP_CLS_FILE_RENAME_REPLACE) != 0 || (sep = memchr(rreq.paths, '\0', rreq.paths_len)) == NULL) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    from_len = (uint16_t) (sep - rreq.paths);
    status = nfcp_cls_file_path(from, rreq.paths, from_len, false, &dacc_from);
    if (status == NFCP_STATUS_OK) {
        status = nfcp_cls_file_path(to, sep + 1, rreq.paths_len - from_len - 1, false, &dacc_to);
    }
    if (status == NFCP_STATUS_OK && dacc_from != dacc_to) {
        status = NFCP_STATUS_DENIED;
    } else if (status == NFCP_STATUS_OK && file_get_state(file->file) != FILE_CLOSED) {
        status = NFCP_STATUS_BUSY;
    } else if (status == NFCP_STATUS_OK) {
        status = nfcp_cls_file_writable(file, dacc_from);
    }
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }

    /*
     * The rename goes first, and to is removed only when it failed on an existing to: a request sent anew,
     * after from was renamed, gets NOT_FOUND and keeps to, also a to that is open for writing. Not atomic, as specified.
     */
    status = nfcp_cls_file_from_file(file_rename(from, to, (rreq.flags & NFCP_CLS_FILE_RENAME_REPLACE) != 0));
    return nfcp_cls_file_status(dst, status);
}

/**
 * Copies and checks the path of REMOVE or MKDIR, then checks a write to its volume
 */
static nfcp_status_t nfcp_cls_file_write_path(
    nfcp_cls_file_t *file,
    char *path,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_path_req_t preq;
    const disk_access_t *dacc;
    nfcp_status_t status;

    if (nfcp_cls_file_pkt_path_req_unpack(&preq, req, req_len) < 0) {
        return NFCP_STATUS_INVALID;
    }
    status = nfcp_cls_file_path(path, preq.path, preq.path_len, false, &dacc);
    if (status != NFCP_STATUS_OK) {
        return status;
    }
    return nfcp_cls_file_writable(file, dacc);
}

static int nfcp_cls_file_remove_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_path_t path;
    nfcp_status_t status = nfcp_cls_file_write_path(file, path, req, req_len);

    if (status == NFCP_STATUS_OK && file_get_state(file->file) != FILE_CLOSED) {
        status = NFCP_STATUS_BUSY;
    } else if (status == NFCP_STATUS_OK) {
        status = nfcp_cls_file_from_file(file_remove(path));
    }
    return nfcp_cls_file_status(dst, status);
}

static int nfcp_cls_file_mkdir_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_path_t path;
    nfcp_status_t status = nfcp_cls_file_write_path(file, path, req, req_len);

    if (status == NFCP_STATUS_OK) {
        status = nfcp_cls_file_from_file(file_make_dir(path));
    }
    return nfcp_cls_file_status(dst, status);
}

static int nfcp_cls_file_checksum_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_checksum_req_t creq;
    nfcp_cls_file_path_t path;
    const disk_access_t *dacc;
    nfcp_status_t status;
    uint32_t size;
    uint32_t covered = 0;
    uint32_t done;
    uint32_t crc = 0;
    uint32_t len;
    uint32_t got;
    file_status_t res;

    if (nfcp_cls_file_pkt_checksum_req_unpack(&creq, req, req_len) < 0) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    status = nfcp_cls_file_path(path, creq.path, creq.path_len, false, &dacc);
    if (status != NFCP_STATUS_OK) {
        return nfcp_cls_file_status(dst, status);
    }
    res = file_open(file->check, path, FILE_MODE_READ);
    if (res != FILE_OK) {
        return nfcp_cls_file_status(dst, nfcp_cls_file_from_file(res));
    }

    size = file_get_size(file->check);
    if (creq.offset < size) {
        covered = (creq.length < NFCP_CLS_FILE_CHECKSUM_MAX) ? creq.length : NFCP_CLS_FILE_CHECKSUM_MAX;
        if (size - creq.offset < covered) {
            covered = size - creq.offset;
        }
        res = file_seek(file->check, creq.offset);
    }
    /* dst holds the bytes read until the response is packed */
    for (done = 0; res == FILE_OK && done < covered; done += got) {
        len = (covered - done < NFCP_CLS_FILE_PAYLOAD_SIZE) ? covered - done : NFCP_CLS_FILE_PAYLOAD_SIZE;
        res = file_read(file->check, dst, len, &got);
        if (res == FILE_OK && got != len) {
            /* Shorter than its size: the volume is inconsistent */
            res = FILE_IO;
        }
        crc = crc32_update(crc, dst, got);
    }
    file_close(file->check);
    if (res != FILE_OK) {
        return nfcp_cls_file_status(dst, nfcp_cls_file_from_file(res));
    }

    return nfcp_cls_file_pkt_checksum_resp_pack(
        dst,
        NFCP_CLS_FILE_PAYLOAD_SIZE,
        &(const nfcp_cls_file_pkt_checksum_resp_t) {
            .status = NFCP_STATUS_OK,
            .covered = covered,
            .crc32 = crc,
        });
}

static int nfcp_cls_file_export_build(
    nfcp_t *nfcp,
    nfcp_cls_file_t *file,
    uint8_t *dst,
    const uint8_t *req,
    int req_len)
{
    nfcp_cls_file_pkt_export_req_t ereq;
    nfcp_cls_file_path_t name;
    const disk_access_t *dacc;
    disk_access_export_t res;

    if (nfcp_cls_file_pkt_export_req_unpack(&ereq, req, req_len) < 0 || ereq.name_len < 1 ||
        ereq.name_len > NFCP_CLS_FILE_PATH_MAX - 1 || memchr(ereq.name, '\0', ereq.name_len) != NULL ||
        memchr(ereq.name, '/', ereq.name_len) != NULL) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_INVALID);
    }
    memcpy(name, ereq.name, ereq.name_len);
    name[ereq.name_len] = '\0';
    dacc = disk_access_get(name);
    if (dacc == NULL) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    if (!nfcp_cls_mgmt_has_session(nfcp)) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_NO_SESSION);
    }
    /* The loader holds a volume only while it reads a file of it */
    if (identity_get_load_state() == IDENTITY_LOAD_RUNNING) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_BUSY);
    }

    res = disk_access_export(dacc);
    if (res == DISK_ACCESS_EXPORT_NOT_EXPORTABLE) {
        return nfcp_cls_file_status(dst, NFCP_STATUS_NOT_FOUND);
    }
    return nfcp_cls_file_status(dst, (res == DISK_ACCESS_EXPORT_OK) ? NFCP_STATUS_OK : NFCP_STATUS_BUSY);
}

/**
 * Sends the response that build writes
 *
 * Not inlined: -O3 would copy it into the handler of every operation.
 */
static __attribute__((noinline)) nfcp_op_status_t nfcp_cls_file_reply(
    nfcp_t *nfcp,
    void *cls_storage,
    uint8_t op,
    uint8_t seq_nr,
    const uint8_t *req,
    int req_len,
    nfcp_cls_file_build_t build)
{
    uint8_t resp[NFCP_CLS_FILE_PAYLOAD_SIZE];
    int resp_len = build(nfcp, cls_storage, resp, req, req_len);
    int len;

    if (0 != nfcp_tx_take(nfcp)) {
        return NFCP_OP_STATUS_ERROR;
    }
    len = nfcp_set_header(nfcp->tx_buffer, NFCP_CLS_FILE, op, true, true, seq_nr);
    memcpy(&nfcp->tx_buffer[len], resp, (size_t) resp_len);
    nfcp_tx_packet(nfcp, nfcp->tx_buffer, len + resp_len);
    nfcp_tx_give(nfcp);
    return NFCP_OP_STATUS_SUCCESS;
}

/* The handler of an operation: the reply of nfcp_cls_file_<name>_build() */
#define NFCP_CLS_FILE_HANDLER(_name, _op) \
    static nfcp_op_status_t nfcp_cls_file_op_ ## _name( \
        nfcp_t *nfcp, \
        void *cls_storage, \
        bool is_call, \
        uint8_t seq_nr, \
        uint8_t *payload, \
        int length) \
    { \
        return nfcp_cls_file_reply(nfcp, cls_storage, _op, seq_nr, payload, length, \
            nfcp_cls_file_ ## _name ## _build); \
    }

NFCP_CLS_FILE_HANDLER(stat, NFCP_CLS_FILE_OP_STAT)
NFCP_CLS_FILE_HANDLER(list, NFCP_CLS_FILE_OP_LIST)
NFCP_CLS_FILE_HANDLER(open, NFCP_CLS_FILE_OP_OPEN)
NFCP_CLS_FILE_HANDLER(read, NFCP_CLS_FILE_OP_READ)
NFCP_CLS_FILE_HANDLER(write, NFCP_CLS_FILE_OP_WRITE)
NFCP_CLS_FILE_HANDLER(close, NFCP_CLS_FILE_OP_CLOSE)
NFCP_CLS_FILE_HANDLER(rename, NFCP_CLS_FILE_OP_RENAME)
NFCP_CLS_FILE_HANDLER(remove, NFCP_CLS_FILE_OP_REMOVE)
NFCP_CLS_FILE_HANDLER(mkdir, NFCP_CLS_FILE_OP_MKDIR)
NFCP_CLS_FILE_HANDLER(checksum, NFCP_CLS_FILE_OP_CHECKSUM)
NFCP_CLS_FILE_HANDLER(export, NFCP_CLS_FILE_OP_EXPORT)

const static nfcp_operation_t nfcp_cls_file_ops[NFCP_CLS_FILE_NUM_OPS] = {
    [NFCP_CLS_FILE_OP_STAT] = {.handler = nfcp_cls_file_op_stat, .handle_call = true},
    [NFCP_CLS_FILE_OP_LIST] = {.handler = nfcp_cls_file_op_list, .handle_call = true},
    [NFCP_CLS_FILE_OP_OPEN] = {.handler = nfcp_cls_file_op_open, .handle_call = true},
    [NFCP_CLS_FILE_OP_READ] = {.handler = nfcp_cls_file_op_read, .handle_call = true},
    [NFCP_CLS_FILE_OP_WRITE] = {.handler = nfcp_cls_file_op_write, .handle_call = true},
    [NFCP_CLS_FILE_OP_CLOSE] = {.handler = nfcp_cls_file_op_close, .handle_call = true},
    [NFCP_CLS_FILE_OP_RENAME] = {.handler = nfcp_cls_file_op_rename, .handle_call = true},
    [NFCP_CLS_FILE_OP_REMOVE] = {.handler = nfcp_cls_file_op_remove, .handle_call = true},
    [NFCP_CLS_FILE_OP_MKDIR] = {.handler = nfcp_cls_file_op_mkdir, .handle_call = true},
    [NFCP_CLS_FILE_OP_CHECKSUM] = {.handler = nfcp_cls_file_op_checksum, .handle_call = true},
    [NFCP_CLS_FILE_OP_EXPORT] = {.handler = nfcp_cls_file_op_export, .handle_call = true},
};

const nfcp_cls_t nfcp_cls_file = {
    .cls_id = NFCP_CLS_FILE,
    .init = nfcp_cls_file_init,
    .reset = nfcp_cls_file_reset,
    .num_ops = NFCP_CLS_FILE_NUM_OPS,
    .ops = nfcp_cls_file_ops,
};

static int nfcp_cls_file_init(
    nfcp_t *nfcp,
    void *cls_storage)
{
    nfcp_cls_file_t *file = cls_storage;

    file->file = file_alloc();
    if (file->file == NULL) {
        return -1;
    }
    file->check = file_alloc();
    if (file->check == NULL) {
        return -1;
    }
    file->dir = file_dir_alloc();
    return (file->dir == NULL) ? -1 : 0;
}

/* The end of a session closes its open file */
static void nfcp_cls_file_reset(
    nfcp_t *nfcp,
    void *cls_storage)
{
    nfcp_cls_file_close_file(cls_storage);
}
