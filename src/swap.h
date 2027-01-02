/*
 * Loads our scripts by pointing the game's own entries for them at our copies
 * (see records.h). Works in every version of the game, and changes no code.
 *
 * Included by main.c, which has the access to the game's memory, and these:
 *     SCRIPT_COUNT, script_name(), script_start() and script_len().
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <sys/param.h>
#include <sys/user.h>

#include "records.h"

#define LOOK_EVERY_MS    3000
#define MOST_TRIES       2
#define MAX_ZONES        2048

/* The game's number for the contents of a script. Ours take it over. */
#define CHECK_AT         8
#define CHECK_LEN        4

/* The program is mapped from its base. The list of scripts is behind the code. */
#define PROGRAM_ROOM     0x10000000ULL
#define DATA_FROM        0xA00000ULL
#define DATA_TO          0x4000000ULL

typedef struct {
    uint64_t start, end;
} zone_t;

typedef enum {
    SWAP_LOOKING,   /* the game has not loaded its scripts yet */
    SWAP_LOADED,
    SWAP_FAILED,    /* the game is as it was */
    SWAP_UNSURE,    /* and nobody knows how the game is now */
} swap_state;

static struct {
    pid_t      pid;
    intptr_t   base;
    swap_state state;
    int        looks;
    int        tries;
    bool       is_complete;             /* the last look found all of them */
    long       next;                    /* when to look again */
    found_t    record[MAX_FOUND];
    size_t     count;
    bool       is_placed;
    uint64_t   content[SCRIPT_COUNT];   /* our scripts in the game */
    uint8_t    check[SCRIPT_COUNT][CHECK_LEN];
    bool       has_check[SCRIPT_COUNT];
} swap;

static scan_t g_scan;
static zone_t g_zones[MAX_ZONES];
static uint8_t g_room[SCAN_ROOM];

/* ---- looking ---------------------------------------------------------------- */

static bool look_twice(uint64_t addr, void *out, size_t len)
{
    return game_read(swap.pid, (intptr_t)addr, out, len);
}

static bool look_once(uint64_t addr, void *out, size_t len)
{
    usleep(len > 0x1000 ? 500 : 50);    /* give the PS5 some air */
    return mdbg_copyout(swap.pid, (intptr_t)addr, out, len) == 0;
}

/* The mappings of the game that can be read and written but hold no code. */
static size_t list_zones(pid_t pid, zone_t *out, size_t max)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_VMMAP, pid };
    size_t size = 0;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
        return 0;
    size += size / 4 + 0x10000;
    uint8_t *buf = malloc(size);
    if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
        free(buf);
        return 0;
    }
    size_t count = 0;
    const size_t needed = offsetof(struct kinfo_vmentry, kve_protection) + sizeof(int);
    for (size_t at = 0; at + needed <= size && count < max;) {
        struct kinfo_vmentry entry;
        memcpy(&entry, buf + at, needed);
        if (entry.kve_structsize < (int)needed)
            break;
        const int access = entry.kve_protection & (KVME_PROT_READ | KVME_PROT_WRITE | KVME_PROT_EXEC);
        if (access == (KVME_PROT_READ | KVME_PROT_WRITE) && entry.kve_end > entry.kve_start)
            out[count++] = (zone_t){ entry.kve_start, entry.kve_end };
        at += (size_t)entry.kve_structsize;
    }
    free(buf);
    return count;
}

static bool is_in_program(const zone_t *zone)
{
    const uint64_t base = (uint64_t)swap.base;
    return zone->start >= base && zone->start < base + PROGRAM_ROOM;
}

/* What it knows about other names stays for a few looks, which saves most reads. */
static void scan_start(int look)
{
    if (look % 8 == 0)
        memset(g_scan.other_names, 0, sizeof(g_scan.other_names));
    memset(g_scan.found, 0, sizeof(g_scan.found));
    g_scan.count = 0;
    g_scan.bytes = 0;
    g_scan.looked_at = g_scan.scripts = 0;
    g_scan.read = look_once;
    g_scan.read_twice = look_twice;
    g_scan.name = script_name;
    g_scan.name_count = SCRIPT_COUNT;
}

static void look_at(uint64_t start, uint64_t end)
{
    scan_range(&g_scan, start, end, g_room);
}

/* The list is in the program's own data. This does not look anywhere else: what the
   game shares with the graphics chip is better left alone. */
static void look_everywhere(int look)
{
    const size_t zones = list_zones(swap.pid, g_zones, MAX_ZONES);
    size_t own = 0;
    scan_start(look);
    for (size_t i = 0; i < zones && !has_all(&g_scan); i++) {
        if (is_in_program(&g_zones[i])) {
            if (look == 0)
                logmsg("reading program+0x%llx, %llu KB", (unsigned long long)(g_zones[i].start - (uint64_t)swap.base),
                       (unsigned long long)(g_zones[i].end - g_zones[i].start) >> 10);
            look_at(g_zones[i].start, g_zones[i].end);
            own++;
        }
    }
    if (own == 0)
        look_at((uint64_t)swap.base + DATA_FROM, (uint64_t)swap.base + DATA_TO);
    if (look % 10 == 0 || g_scan.scripts > 0)
        logmsg("look %d: %zu mappings, %zu of the program, %llu KB read, %u names, %u of scripts, %zu of ours", look + 1,
               zones, own, (unsigned long long)(g_scan.bytes >> 10), g_scan.looked_at, g_scan.scripts, g_scan.count);
}

/* ---- changing --------------------------------------------------------------- */

static bool is_same_record(pid_t pid, const found_t *f, const record_t *r, code_read rd)
{
    record_t now;
    return rd(pid, (intptr_t)f->at, &now, sizeof(now)) && memcmp(&now, r, sizeof(now)) == 0;
}

static record_t changed(const found_t *f)
{
    record_t r = f->now;
    r.size = (uint32_t)script_len(f->script);
    r.content = swap.content[f->script];
    return r;
}

static bool write_record(pid_t pid, const found_t *f, const record_t *r, code_read rd, code_write wr)
{
    const size_t from = offsetof(record_t, size);
    return wr(pid, (intptr_t)(f->at + from), (const uint8_t *)r + from, sizeof(*r) - from) &&
           is_same_record(pid, f, r, rd);
}

/* All of them or none. */
static patch_result change_records(pid_t pid, const found_t *list, size_t count, code_read rd, code_write wr,
                                   const char *how)
{
    for (size_t i = 0; i < count; i++) {
        if (!is_same_record(pid, &list[i], &list[i].now, rd)) {
            logmsg("%s: entry 0x%llx can't be read or is not the same any more (errno %d)", how,
                   (unsigned long long)list[i].at, errno);
            return PATCH_UNTOUCHED;
        }
    }
    for (size_t i = 0; i < count; i++) {
        const record_t r = changed(&list[i]);
        if (write_record(pid, &list[i], &r, rd, wr))
            continue;
        logmsg("%s: entry 0x%llx does not change (errno %d)", how, (unsigned long long)list[i].at, errno);
        bool is_back = true;
        for (size_t k = 0; k <= i; k++)
            is_back &= is_same_record(pid, &list[k], &list[k].now, rd) ||
                       write_record(pid, &list[k], &list[k].now, rd, wr);
        return is_back ? PATCH_UNTOUCHED : PATCH_UNSURE;
    }
    logmsg("%s: %zu entries changed", how, count);
    return PATCH_DONE;
}

/* Puts our scripts into memory that the game itself asks for. Call while attached. */
static bool place_scripts(pid_t pid)
{
    size_t at[SCRIPT_COUNT], len = 0;
    for (size_t i = 0; i < SCRIPT_COUNT; i++) {
        at[i] = len;
        len += (script_len(i) + 15) & ~(size_t)15;
    }
    if (!remote_calls_work(pid))
        return false;
    logmsg("asking the game for %zu bytes", len);
    const long mem = alloc_in_game(pid, (len + 0x3FFF) & ~(size_t)0x3FFF, "script memory");
    uint8_t *all = mem > 0 ? calloc(1, len) : NULL;
    if (!all)
        return false;
    for (size_t i = 0; i < SCRIPT_COUNT; i++) {
        memcpy(all + at[i], script_start(i), script_len(i));
        if (swap.has_check[i])
            memcpy(all + at[i] + CHECK_AT, swap.check[i], CHECK_LEN);
        swap.content[i] = (uint64_t)mem + at[i];
    }
    swap.is_placed = fill_own_memory(pid, mem, all, len, "scripts");
    free(all);
    return swap.is_placed;
}

static patch_result change_game(pid_t pid, const found_t *list, size_t count)
{
    logmsg("stopping the game for a moment");
    if (sys_ptrace(PT_ATTACH, pid, 0, 0) != 0 || wait_stopped(pid, 2000) != 0) {
        logmsg("could not attach to BO2 (pid %d, errno %d)", pid, errno);
        sys_ptrace(PT_DETACH, pid, (caddr_t)1, 0);
        return PATCH_UNTOUCHED;
    }
    patch_result result = PATCH_UNTOUCHED;
    if (swap.is_placed || place_scripts(pid))
        result = change_records(pid, list, count, debug_read, debug_write, "debugger");
    logmsg("letting it run again: %d", sys_ptrace(PT_DETACH, pid, (caddr_t)1, 0));

    if (result == PATCH_UNTOUCHED && swap.is_placed) {
        /* mdbg refuses while a debugger is attached, so pause the game instead. */
        if (kill(pid, SIGSTOP) != 0) {
            logmsg("could not pause BO2 (errno %d)", errno);
            return PATCH_UNTOUCHED;
        }
        usleep(100000);
        result = change_records(pid, list, count, game_read, game_write, "paused");
        kill(pid, SIGCONT);
    }
    return result;
}

/* ---- what is in the game ----------------------------------------------------- */

/* Takes what the last look found. */
static void keep_found(void)
{
    memcpy(swap.record, g_scan.found, sizeof(swap.record));
    swap.count = g_scan.count;
}

/* For the log: if a version's scripts have functions that ours lack, a match may
   stop with a script error, and then this line says why. */
static void describe(const found_t *f)
{
    char names[200] = "";
    size_t missing = 0;
    uint32_t sum = 2166136261u;
    uint8_t *own = calloc(1, f->now.size);
    if (own && mdbg_copyout(swap.pid, (intptr_t)f->now.content, own, f->now.size) == 0) {
        missing = missing_functions(own, f->now.size, script_start(f->script), script_len(f->script), names,
                                    sizeof(names));
        for (uint32_t i = 0; i < f->now.size; i++)
            sum = (sum ^ own[i]) * 16777619u;
        uint64_t magic;
        memcpy(&magic, own, sizeof(magic));
        if (magic == GSC_MAGIC_T6) {
            memcpy(swap.check[f->script], own + CHECK_AT, CHECK_LEN);
            swap.has_check[f->script] = true;
        }
    }
    free(own);
    logmsg("%s: entry at program+0x%llx, %u bytes, sum %08x, %zu functions that ours lacks%s%s",
           script_name(f->script), (unsigned long long)(f->at - (uint64_t)swap.base), f->now.size, sum, missing,
           missing ? ":" : "", names);
}

static void log_missing(void)
{
    for (size_t script = 0; script < SCRIPT_COUNT; script++) {
        bool has = false;
        for (size_t i = 0; i < swap.count; i++)
            has |= swap.record[i].script == script;
        if (!has)
            logmsg("not in the game: %s", script_name(script));
    }
}

/* ---- keeping it that way ------------------------------------------------------ */

/* When the game loads a map, it may put its own scripts back or add a second entry
   for one of them. So this keeps an eye on the part of the list around our entries:
   one read a second, and a few more while the list changes. */
#define WATCH_ROOM      0x6000ULL
#define WATCH_SLOW_MS   1000
#define WATCH_FAST_MS   200
#define WATCH_FAST_FOR  20000
#define MOST_RETURNS    20
#define MOST_LINES      60

static struct {
    uint64_t from;
    size_t   len;               /* 0: nothing to watch */
    size_t   first;             /* where an entry starts in it */
    long     next, fast_until;
    bool     is_undone;         /* ours have to go in again, and did not yet */
    bool     was_busy;
    int      returns, lines;
} watch;

static uint8_t g_list_before[SCAN_CHUNK], g_list_now[SCAN_CHUNK];

static bool read_list(uint8_t *out)
{
    memset(out, 0, watch.len);
    return look_once(watch.from, out, watch.len);
}

static void watch_start(void)
{
    uint64_t low = UINT64_MAX, high = 0;
    for (size_t i = 0; i < swap.count; i++) {
        low = swap.record[i].at < low ? swap.record[i].at : low;
        high = swap.record[i].at > high ? swap.record[i].at : high;
    }
    for (int wide = 1; wide >= 0; wide--) {
        const uint64_t room = wide ? WATCH_ROOM : 0;
        watch.from = low - room;
        watch.first = (size_t)(room % sizeof(record_t));
        watch.len = (size_t)(high - low + sizeof(record_t) + 2 * room);
        if (watch.len > SCAN_CHUNK)
            watch.len = SCAN_CHUNK;
        record_t r;
        if (!read_list(g_list_before))
            continue;
        memcpy(&r, g_list_before + room, sizeof(r));
        for (size_t i = 0; i < SCRIPT_COUNT; i++)
            if (r.content == swap.content[i])
                return;
    }
    watch.len = 0;
    logmsg("the list can't be watched");
}

static bool is_busy(void)
{
    return swap.state == SWAP_LOADED && watch.len > 0 && now_ms() < watch.fast_until;
}

/* Our scripts go into every entry that has the game's own again. */
static void put_back(void)
{
    found_t list[MAX_FOUND];
    size_t count = 0;
    for (size_t i = 0; i < g_scan.count; i++)
        if (g_scan.found[i].now.content != swap.content[g_scan.found[i].script])
            list[count++] = g_scan.found[i];
    watch.is_undone = false;
    if (count == 0)
        return;
    for (size_t i = 0; i < count; i++)
        logmsg("the game has its own %s again: program+0x%llx, %u bytes", script_name(list[i].script),
               (unsigned long long)(list[i].at - (uint64_t)swap.base), list[i].now.size);
    if (watch.returns >= MOST_RETURNS) {
        logmsg("that was often enough, leaving it alone");
        watch.len = 0;
        return;
    }
    watch.returns++;
    const patch_result result = change_game(swap.pid, list, count);
    logmsg(result == PATCH_DONE ? "ours are back" : "ours are not back");
    watch.is_undone = result == PATCH_UNTOUCHED;
    if (result == PATCH_UNSURE)
        watch.len = 0;
    else if (result == PATCH_DONE)
        (void)read_list(g_list_before);
}

/* For the log: the game fills in numbers and addresses in a script when it starts it.
   So a copy that is still the same was not used yet. */
static void log_use(void)
{
    for (size_t script = 0; script < SCRIPT_COUNT && watch.lines < MOST_LINES; script++) {
        size_t other = 0, empty = 0;
        for (size_t at = 0; at < script_len(script); at += SCAN_CHUNK) {
            size_t n = script_len(script) - at;
            if (n > SCAN_CHUNK)
                n = SCAN_CHUNK;
            memset(g_room, 0, n);
            if (!look_once(swap.content[script] + at, g_room, n))
                memset(g_room, 0, n);
            for (size_t i = 0; i < n; i++) {
                other += g_room[i] != script_start(script)[at + i];
                empty += g_room[i] == 0;
            }
        }
        watch.lines++;
        if (empty == script_len(script))
            logmsg("our %s: can't be read", script_name(script));
        else
            logmsg("our %s: %s (%zu bytes are different)", script_name(script),
                   other > CHECK_LEN ? "the game uses it" : "not used", other);
    }
}

/* Call it again and again while the game runs. */
static void swap_watch(void)
{
    if (swap.state != SWAP_LOADED || watch.len == 0 || now_ms() < watch.next)
        return;
    const bool is_read = read_list(g_list_now);
    watch.next = now_ms() + (is_busy() ? WATCH_FAST_MS : WATCH_SLOW_MS);
    if (watch.was_busy && !is_busy())
        log_use();
    watch.was_busy = is_busy();
    if (!is_read)
        return;

    scan_start(1);
    size_t changes = 0;
    for (size_t at = watch.first; at + sizeof(record_t) <= watch.len; at += sizeof(record_t)) {
        if (memcmp(g_list_now + at, g_list_before + at, sizeof(record_t)) == 0)
            continue;
        record_t r;
        memcpy(&r, g_list_now + at, sizeof(r));
        g_scan.other_names[name_slot(r.name)] = 0;      /* may be another name now */
        changes++;
    }
    if (changes == 0 && !watch.is_undone)
        return;
    memcpy(g_list_before, g_list_now, watch.len);
    if (changes > 0)
        watch.fast_until = now_ms() + WATCH_FAST_FOR;
    look_at(watch.from, watch.from + watch.len);
    if (changes > 0 && watch.lines++ < MOST_LINES)
        logmsg("the game changed its list: %zu entries, %u names of scripts, the last one is %s", changes,
               g_scan.scripts, g_scan.scripts ? g_scan.last_script : "-");
    put_back();
}

/* ---- from the start ------------------------------------------------------------ */

static void swap_start(pid_t pid, intptr_t base)
{
    memset(&swap, 0, sizeof(swap));
    memset(&watch, 0, sizeof(watch));
    swap.pid = pid;
    swap.base = base;
    logmsg("pid %d: base 0x%lx, looking for the game's script list", pid, (long)base);
}

/* Looks for the entries until they are all there and stay the same, and then
   changes them. Call it again and again while it returns SWAP_LOOKING. */
static swap_state swap_step(void)
{
    if (swap.state != SWAP_LOOKING || now_ms() < swap.next)
        return swap.state;
    bool is_settled = swap.is_complete;
    for (size_t i = 0; i < swap.count && is_settled; i++)
        is_settled = is_same_record(swap.pid, &swap.record[i], &swap.record[i].now, game_read);
    swap.is_complete = false;
    if (!is_settled) {
        look_everywhere(swap.looks++);
        keep_found();
        swap.is_complete = has_all(&g_scan);
        swap.next = now_ms() + LOOK_EVERY_MS;
        return SWAP_LOOKING;
    }

    if (swap.tries == 0)
        for (size_t i = 0; i < swap.count; i++)
            describe(&swap.record[i]);
    const patch_result result = change_game(swap.pid, swap.record, swap.count);
    if (result == PATCH_DONE) {
        swap.state = SWAP_LOADED;
        watch_start();
    } else if (result == PATCH_UNSURE) {
        swap.state = SWAP_UNSURE;
    } else if (++swap.tries >= MOST_TRIES) {
        swap.state = SWAP_FAILED;
    } else {
        swap.next = now_ms() + LOOK_EVERY_MS;
    }
    return swap.state;
}
