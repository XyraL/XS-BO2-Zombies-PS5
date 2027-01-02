/*
 * Finds the game's own entries for its scripts, in any version of the game.
 *
 * Black Ops II keeps all compiled scripts in one list in its program memory.
 * An entry is 24 bytes: a pointer to the name, the size, and a pointer to the
 * compiled script. An entry counts only if its name is one that we look for and
 * it points to a compiled script. Nothing in here writes to the game.
 *
 * Every read of the game costs the PS5 several writes to its kernel, however small
 * the read is. So this reads in large pieces, and follows a pointer only if three
 * entries in a row look like entries, as in a list.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

#define GSC_MAGIC_T6  0x06000A0D43534780ULL
#define NAME_ROOM     64
#define SCAN_CHUNK    0x10000u
#define SCAN_PAGE     0x4000u
#define MAX_FOUND     16
#define MOST_NAMES    6000
#define KNOWN_NAMES   0x10000u

typedef struct {
    uint64_t name;
    uint32_t size;
    uint32_t zero;
    uint64_t content;
} record_t;
_Static_assert(sizeof(record_t) == 24, "must match the game");

typedef struct {
    uint64_t at;
    record_t now;
    size_t   script;    /* which of the names */
} found_t;

typedef struct {
    /* Both read all of it or return false; `read_twice` makes sure that it is right. */
    bool (*read)(uint64_t addr, void *out, size_t len);
    bool (*read_twice)(uint64_t addr, void *out, size_t len);
    const char *(*name)(size_t script);
    size_t name_count;

    found_t  found[MAX_FOUND];
    size_t   count;
    uint64_t other_names[KNOWN_NAMES];  /* seen before, and not ours */
    uint64_t bytes;
    uint32_t looked_at;             /* names read */
    uint32_t scripts;               /* of them names of scripts */
    char     last_script[NAME_ROOM];
} scan_t;

static bool is_game_pointer(uint64_t p)
{
    return p >= 0x10000 && p < 0x800000000000ULL;
}

static bool is_likely_record(const record_t *r)
{
    return r->zero == 0 && r->size >= 0x40 && r->size <= 0x200000 && r->name != r->content &&
           is_game_pointer(r->name) && is_game_pointer(r->content);
}

static size_t name_slot(uint64_t name)
{
    return ((name >> 3) ^ (name >> 19)) % KNOWN_NAMES;
}

/* Returns name_count when it is none of ours. */
static size_t script_named(scan_t *scan, uint64_t name)
{
    static const char start[] = "maps/mp/";
    char text[NAME_ROOM] = {0};
    uint64_t *seen = &scan->other_names[name_slot(name)];
    if (*seen == name || scan->looked_at >= MOST_NAMES)
        return scan->name_count;
    scan->looked_at++;
    *seen = name;
    /* Close to the end of a mapping there may be less than that. */
    size_t room = sizeof(text);
    while (room > 16 && !scan->read(name, text, room))
        room /= 2;
    if (memcmp(text, start, sizeof(start) - 1) != 0)
        return scan->name_count;
    scan->scripts++;
    memcpy(scan->last_script, text, sizeof(text) - 1);
    for (size_t i = 0; i < scan->name_count; i++) {
        const size_t len = strlen(scan->name(i)) + 1;
        if (strncmp(text, scan->name(i), room) == 0 && len <= sizeof(text) &&
            scan->read_twice(name, text, len) && memcmp(text, scan->name(i), len) == 0) {
            *seen = 0;
            return i;
        }
    }
    return scan->name_count;
}

static bool is_found(const scan_t *scan, uint64_t at)
{
    for (size_t i = 0; i < scan->count; i++)
        if (scan->found[i].at == at)
            return true;
    return false;
}

/* `bytes` starts two entries before addr and ends two after the last. */
static void scan_bytes(scan_t *scan, uint64_t addr, const uint8_t *bytes, size_t len)
{
    for (size_t at = 0; at + sizeof(record_t) <= len && scan->count < MAX_FOUND; at += 8) {
        record_t near[5];
        memcpy(near, bytes + at, sizeof(near));
        const record_t *r = &near[2];
        if (!is_likely_record(r) || is_found(scan, addr + at))
            continue;
        const bool before = is_likely_record(&near[1]), after = is_likely_record(&near[3]);
        if (!(before && after) && !(before && is_likely_record(&near[0])) && !(after && is_likely_record(&near[4])))
            continue;
        const size_t script = script_named(scan, r->name);
        uint64_t magic = 0;
        if (script < scan->name_count && scan->read_twice(r->content, &magic, sizeof(magic)) &&
            magic == GSC_MAGIC_T6)
            scan->found[scan->count++] = (found_t){ .at = addr + at, .now = *r, .script = script };
    }
}

#define SCAN_ROOM (SCAN_CHUNK + 5 * sizeof(record_t))

/* `room` holds SCAN_ROOM bytes. A read may leave bytes alone that it can't get, so
   they are cleared first. */
static void scan_range(scan_t *scan, uint64_t start, uint64_t end, uint8_t *room)
{
    const size_t two = 2 * sizeof(record_t);
    start = (start + 7) & ~7ULL;
    memset(room, 0, SCAN_ROOM);
    for (uint64_t at = start; at < end; at += SCAN_CHUNK) {
        /* Two entries before, which are there from the last piece, this piece, and
           three after it. */
        uint8_t *piece = room + two;
        size_t len = SCAN_ROOM - two;
        if (at > start)
            memcpy(room, room + SCAN_CHUNK, two);
        if (len > end - at)
            len = (size_t)(end - at);
        memset(piece, 0, SCAN_ROOM - two);
        if (scan->read(at, piece, len)) {
            scan->bytes += len;
        } else {
            memset(piece, 0, len);
            for (size_t i = 0; i < len;) {
                size_t n = SCAN_PAGE - (size_t)((at + i) % SCAN_PAGE);
                if (n > len - i)
                    n = len - i;
                if (scan->read(at + i, piece + i, n))
                    scan->bytes += n;
                else
                    memset(piece + i, 0, n);
                i += n;
            }
        }
        scan_bytes(scan, at, room, len < SCAN_CHUNK + 16 ? len : SCAN_CHUNK + 16);
    }
}

/* Whether every script has an entry. */
static bool has_all(const scan_t *scan)
{
    for (size_t script = 0; script < scan->name_count; script++) {
        bool has = false;
        for (size_t i = 0; i < scan->count; i++)
            has |= scan->found[i].script == script;
        if (!has)
            return false;
    }
    return true;
}

/* ---- functions of a compiled script ---------------------------------------- */

/* Where its table of functions is, and how many there are; 0 if it is damaged. */
static uint16_t function_table(const uint8_t *script, size_t len, uint32_t *table)
{
    uint64_t magic;
    uint16_t count;
    if (len < 0x40)
        return 0;
    memcpy(&magic, script, sizeof(magic));
    memcpy(table, script + 28, sizeof(*table));
    memcpy(&count, script + 52, sizeof(count));
    return magic == GSC_MAGIC_T6 && *table <= len && (size_t)count * 12 <= len - *table ? count : 0;
}

static const char *function_name(const uint8_t *script, size_t len, uint32_t table, uint16_t i)
{
    uint16_t at;
    memcpy(&at, script + table + (size_t)i * 12 + 8, sizeof(at));
    return at < len && memchr(script + at, 0, len - at) ? (const char *)script + at : "";
}

/* How many functions the first script has that the second one lacks. Writes the
   first of their names, as far as there is room. */
static size_t missing_functions(const uint8_t *script, size_t len, const uint8_t *in, size_t in_len,
                                char *names, size_t room)
{
    uint32_t table, in_table;
    const uint16_t count = function_table(script, len, &table);
    const uint16_t in_count = function_table(in, in_len, &in_table);
    size_t missing = 0, used = 0;
    if (room > 0)
        names[0] = '\0';
    for (uint16_t i = 0; i < count; i++) {
        const char *name = function_name(script, len, table, i);
        bool has = false;
        for (uint16_t k = 0; k < in_count && !has; k++)
            has = strcasecmp(name, function_name(in, in_len, in_table, k)) == 0;
        if (has)
            continue;
        missing++;
        const size_t n = strlen(name);
        if (used + n + 2 <= room) {
            names[used++] = ' ';
            memcpy(names + used, name, n + 1);
            used += n;
        }
    }
    return missing;
}
