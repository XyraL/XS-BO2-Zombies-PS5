/*
 * The whole loader against a pretend PS5: processes, memory, a debugger and a clock.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <sys/param.h>

static long fake_syscall(long, int, pid_t, void *, int);
static pid_t fake_waitpid(pid_t, int *, int);
static int fake_kill(pid_t, int);
static int fake_usleep(useconds_t);
static int fake_clock(clockid_t, struct timespec *);
static int fake_open(const char *, int, ...);
static ssize_t fake_write(int, const void *, size_t);
static ssize_t fake_read(int, void *, size_t);
#define syscall(a, b, c, d, e) fake_syscall(a, b, c, d, e)
#define waitpid fake_waitpid
#define kill fake_kill
#define usleep fake_usleep
#define clock_gettime fake_clock
#define open fake_open
#define write fake_write
#define close(fd) ((void)(fd), 0)
#define read fake_read
#define ftruncate(fd, n) ((void)(fd), (void)(n), 0)
#define fsync(fd) ((void)(fd), 0)
#define rename(a, b) ((void)0)
#define lseek(fd, n, w) ((void)(fd), (void)(n), 0)
#define mkdir(p, m) ((void)0)
#define unlink(p) ((void)0)
#undef fstat
#define main loader_main
#include "../src/main.c"
#undef main
#undef write
#undef read
#undef kill

/* ---- the pretend PS5 --------------------------------------------------------- */

typedef struct {
    uint64_t start;
    size_t   len;
    uint8_t *mem;
    int      prot;
    bool     is_listed, no_read, no_mdbg_write, no_debug_write;
} seg_t;

typedef struct {
    pid_t       pid;
    const char *name;
    bool        is_alive, is_title, is_attached, is_paused, has_stop;
    uint64_t    base;
    struct reg  reg;
    seg_t       seg[16];
    int         segs;
    int         attaches;
} proc;

static proc g_proc[8];
static int g_procs;
static uint64_t g_us;                   /* the clock */
static char g_log[1 << 20], g_told[1 << 16];
static size_t g_log_len;
static uint64_t g_reads;                /* how often the game was read */
static void (*g_tick)(long ms);
static bool g_in_tick;
static jmp_buf g_stop;

static void pass(uint64_t us)
{
    g_us += us;
    if (g_tick && !g_in_tick) {
        g_in_tick = true;
        g_tick((long)(g_us / 1000));
        g_in_tick = false;
    }
    if (g_us > 3600ULL * 1000000)
        longjmp(g_stop, 1);
}

static proc *by_pid(pid_t pid)
{
    for (int i = 0; i < g_procs; i++)
        if (g_proc[i].pid == pid && g_proc[i].is_alive)
            return &g_proc[i];
    return NULL;
}

static seg_t *seg_at(proc *p, uint64_t at)
{
    for (int i = 0; p && i < p->segs; i++)
        if (at >= p->seg[i].start && at < p->seg[i].start + p->seg[i].len)
            return &p->seg[i];
    return NULL;
}

static uint8_t *mem_at(proc *p, uint64_t at)
{
    seg_t *s = seg_at(p, at);
    return s ? s->mem + (at - s->start) : NULL;
}

static seg_t *add_seg(proc *p, uint64_t start, size_t len, int prot, bool is_listed)
{
    seg_t *s = &p->seg[p->segs++];
    *s = (seg_t){ .start = start, .len = len, .mem = calloc(1, len), .prot = prot, .is_listed = is_listed };
    return s;
}

static int io(pid_t pid, uint64_t at, uint8_t *buf, size_t len, bool is_write, bool is_debug)
{
    proc *p = by_pid(pid);
    if (!p || p->is_attached != is_debug)
        return -1;
    for (size_t i = 0; i < len;) {
        seg_t *s = seg_at(p, at + i);
        if (!s)
            return -1;
        size_t n = s->start + s->len - (at + i);
        if (n > len - i)
            n = len - i;
        uint8_t *mem = s->mem + (at + i - s->start);
        if (is_write && (is_debug ? s->no_debug_write : s->no_mdbg_write || !(s->prot & PROT_WRITE)))
            return is_debug ? -1 : 0;   /* mdbg says yes and does nothing */
        if (is_write)
            memcpy(mem, buf + i, n);
        else if (!s->no_read)
            memcpy(buf + i, mem, n);
        i += n;
    }
    return 0;
}

int mdbg_copyout(pid_t pid, intptr_t at, void *out, size_t len)
{
    g_reads++;
    pass(3 + len / 2000);
    return io(pid, (uint64_t)at, out, len, false, false);
}

int mdbg_copyin(pid_t pid, const void *in, intptr_t at, size_t len)
{
    pass(3 + len / 2000);
    return io(pid, (uint64_t)at, (uint8_t *)(uintptr_t)in, len, true, false);
}

#define GETPID_AT 0x900000000ULL

static long fake_syscall(long no, int req, pid_t pid, void *addr, int data)
{
    (void)no; (void)data;
    proc *p = by_pid(pid);
    if (!p || (req != PT_ATTACH && !p->is_attached)) {
        errno = ESRCH;
        return -1;
    }
    pass(20);
    switch (req) {
    case PT_ATTACH: p->is_attached = p->has_stop = true; p->attaches++; return 0;
    case PT_DETACH: p->is_attached = false; return 0;
    case PT_GETREGS: memcpy(addr, &p->reg, sizeof(p->reg)); return 0;
    case PT_SETREGS: memcpy(&p->reg, addr, sizeof(p->reg)); return 0;
    case PT_STEP:
        p->has_stop = true;
        if ((uint64_t)p->reg.r_rip == GETPID_AT + 0xA) {
            if (p->reg.r_rax == SYS_getpid) {
                p->reg.r_rax = pid;
            } else if (p->reg.r_rax == SYS_mmap) {
                static uint64_t next = 0x200000000ULL;
                add_seg(p, next, (size_t)p->reg.r_rsi, PROT_READ | PROT_WRITE, true);
                p->reg.r_rax = (long)next;
                next += (uint64_t)p->reg.r_rsi + 0x10000;
            }
            p->reg.r_rip += 2;
        } else if (p->reg.r_rip == (long)GETPID_AT + 0xC) {
            p->reg.r_rsp += 8;
        } else {
            p->reg.r_rip += 3;          /* the first instruction of the hook */
        }
        return 0;
    case PT_IO: {
        struct ptrace_io_desc *d = addr;
        if (d->piod_len > 0x8000)
            d->piod_len = 0x8000;
        return io(pid, (uint64_t)d->piod_offs, d->piod_addr, d->piod_len, d->piod_op == PIOD_WRITE_D, true);
    }
    }
    return -1;
}

static pid_t fake_waitpid(pid_t pid, int *status, int flags)
{
    (void)flags;
    proc *p = by_pid(pid);
    if (!p || !p->has_stop)
        return p ? 0 : -1;
    p->has_stop = false;
    *status = (SIGTRAP << 8) | 0x7f;
    return pid;
}

static int fake_kill(pid_t pid, int sig)
{
    proc *p = by_pid(pid);
    if (!p)
        return -1;
    if (sig == SIGSTOP || sig == SIGCONT)
        p->is_paused = sig == SIGSTOP;
    return 0;
}

static int fake_usleep(useconds_t us) { pass(us); return 0; }
static int fake_clock(clockid_t id, struct timespec *t)
{
    (void)id;
    t->tv_sec = (time_t)(g_us / 1000000);
    t->tv_nsec = (long)(g_us % 1000000) * 1000;
    return 0;
}

static int fake_open(const char *path, int flags, ...)
{
    (void)flags;
    return strstr(path, "log") ? 77 : -1;
}

static ssize_t fake_read(int fd, void *buf, size_t len)
{
    (void)fd; (void)buf; (void)len;
    return 0;
}

static ssize_t fake_write(int fd, const void *buf, size_t len)
{
    (void)fd;
    if (g_log_len + len < sizeof(g_log)) {
        memcpy(g_log + g_log_len, buf, len);
        g_log_len += len;
    }
    return (ssize_t)len;
}

int sceKernelGetAppInfo(pid_t pid, app_info_t *info)
{
    proc *p = by_pid(pid);
    if (!p)
        return -1;
    strcpy(info->title_id, p->is_title ? "PPSA34502" : "CUSA00001");
    return 0;
}

int sceKernelSendNotificationRequest(int d, const void *req, size_t n, int b)
{
    (void)d; (void)n; (void)b;
    strcat(strcat(g_told, (const char *)req + 45), "\n");
    return 0;
}

intptr_t kernel_get_root_vnode(void) { return 1; }
uint32_t kernel_get_fw_version(void) { return 0x14400000; }
int kernel_set_proc_rootdir(pid_t p, intptr_t v) { (void)p; (void)v; return 0; }
int kernel_set_proc_jaildir(pid_t p, intptr_t v) { (void)p; (void)v; return 0; }
int kernel_set_ucred_uid(pid_t p, uid_t v) { (void)p; (void)v; return 0; }
int kernel_set_ucred_ruid(pid_t p, uid_t v) { (void)p; (void)v; return 0; }
int kernel_set_ucred_svuid(pid_t p, uid_t v) { (void)p; (void)v; return 0; }
int kernel_set_ucred_rgid(pid_t p, gid_t v) { (void)p; (void)v; return 0; }
int kernel_set_ucred_svgid(pid_t p, gid_t v) { (void)p; (void)v; return 0; }
uint64_t kernel_get_ucred_authid(pid_t p) { (void)p; return 0; }
int kernel_set_ucred_authid(pid_t p, uint64_t v) { (void)p; (void)v; return 0; }
intptr_t kernel_dynlib_resolve(pid_t p, uint32_t h, const char *n) { (void)p; (void)h; (void)n; return (intptr_t)GETPID_AT; }
intptr_t kernel_dynlib_mapbase_addr(pid_t pid, uint32_t h) { (void)h; proc *p = by_pid(pid); return p ? (intptr_t)p->base : 0; }
int kernel_get_vmem_protection(pid_t pid, intptr_t at, size_t n) { (void)n; seg_t *s = seg_at(by_pid(pid), (uint64_t)at); return s ? s->prot : -1; }
int kernel_mprotect(pid_t pid, intptr_t at, size_t n, int prot)
{
    (void)n;
    seg_t *s = seg_at(by_pid(pid), (uint64_t)at);
    if (s)
        s->prot = prot;
    return s ? 0 : -1;
}

int sysctl(const int *mib, unsigned n, void *out, size_t *size, const void *in, size_t in_size)
{
    (void)n; (void)in; (void)in_size;
    pass(100);
    size_t used = 0;
    if (mib[2] == KERN_PROC_PROC) {
        for (int i = 0; i < g_procs; i++) {
            if (!g_proc[i].is_alive)
                continue;
            struct kinfo_proc k = { .ki_structsize = sizeof(k), .ki_pid = g_proc[i].pid };
            snprintf(k.ki_comm, sizeof(k.ki_comm), "%s", g_proc[i].name);
            snprintf(k.ki_tdname, sizeof(k.ki_tdname), "main");
            if (out)
                memcpy((uint8_t *)out + used, &k, sizeof(k));
            used += sizeof(k);
        }
    } else {
        proc *p = by_pid(mib[3]);
        if (!p)
            return -1;
        for (int i = 0; i < p->segs; i++) {
            if (!p->seg[i].is_listed)
                continue;
            struct kinfo_vmentry e = { .kve_start = p->seg[i].start, .kve_end = p->seg[i].start + p->seg[i].len,
                                       .kve_protection = p->seg[i].prot };
            e.kve_structsize = (int)(offsetof(struct kinfo_vmentry, kve_rest) + 16 + (unsigned)(i % 3) * 8);
            if (out)
                memcpy((uint8_t *)out + used, &e, (size_t)e.kve_structsize);
            used += (size_t)e.kve_structsize;
        }
    }
    *size = used;
    return 0;
}

/* ---- the pretend game --------------------------------------------------------- */

#define DATA_AT    0xC00000ULL
#define LIST_AT    0x148B4E0ULL
#define DIRECT_AT  0x4001400000ULL
#define LIST_LEN   900

static uint64_t g_text;     /* where the next name or script goes */
static uint64_t g_list;     /* the list, from the base of the program */

static uint64_t put(proc *p, const void *bytes, size_t len)
{
    const uint64_t at = g_text;
    memcpy(mem_at(p, at), bytes, len);
    g_text += (len + 15) & ~15ULL;
    return at;
}

/* A compiled script with these functions. */
static uint64_t put_script(proc *p, const char *functions, uint32_t *size)
{
    uint8_t s[0x400] = {0};
    const uint64_t magic = GSC_MAGIC_T6;
    uint16_t count = 0;
    uint32_t table = 0x300;
    size_t at = 0x40;
    const uint32_t check = 0x11223344;
    memcpy(s, &magic, 8);
    memcpy(s + CHECK_AT, &check, 4);
    for (const char *f = functions; *f; count++) {
        const size_t n = strcspn(f, " ");
        const uint16_t name = (uint16_t)at;
        memcpy(s + at, f, n);
        memcpy(s + table + count * 12u + 8, &name, 2);
        at += n + 1;
        f += n + (f[n] == ' ');
    }
    memcpy(s + 28, &table, 4);
    memcpy(s + 52, &count, 2);
    *size = table + count * 12u;
    return put(p, s, sizeof(s));
}

static void put_record(proc *p, uint64_t at, uint64_t name, uint32_t size, uint64_t content)
{
    const record_t r = { name, size, 0, content };
    memcpy(mem_at(p, at), &r, sizeof(r));
}

static record_t record_at(proc *p, uint64_t at)
{
    record_t r;
    memcpy(&r, mem_at(p, at), sizeof(r));
    return r;
}

static proc *add_proc(pid_t pid, const char *name)
{
    proc *p = &g_proc[g_procs++];
    *p = (proc){ .pid = pid, .name = name, .is_alive = true, .is_title = true, .base = 0x800000 + (uint64_t)pid * 0x4000 };
    p->reg.r_rsp = 0x7fff0000;
    seg_t *code = add_seg(p, p->base, 0xA00000, PROT_EXEC, true);
    code->no_read = true;
    add_seg(p, p->base + 0xA00000, 0x200000, PROT_READ, true);
    add_seg(p, p->base + DATA_AT, 0x1800000, PROT_READ | PROT_WRITE, true);
    add_seg(p, DIRECT_AT, 0x1000000, PROT_READ | PROT_WRITE, false);
    return p;
}

/* 01.010.000: the known string and the known start of the function. */
static void make_known(proc *p)
{
    memcpy(mem_at(p, p->base + OFF_DETECT), "ui_multiplayer", 15);
    memcpy(mem_at(p, p->base + OFF_DB_FIND), k_prologue, PATCH_SIZE);
    p->seg[0].no_read = false;      /* as on our PS5, mdbg can read it */
}

static uint64_t slot(proc *p, size_t script) { return p->base + g_list + (100 + script * 7) * 24; }

static void load_scripts(proc *p, size_t leave_out)
{
    char name[64];
    uint32_t size;
    g_text = DIRECT_AT + 0x100;
    for (int i = 0; i < LIST_LEN; i++) {
        snprintf(name, sizeof(name), "maps/mp/gametypes/_other_%d.gsc", i);
        const uint64_t at = put(p, name, strlen(name) + 1);
        put_record(p, p->base + g_list + (uint64_t)i * 24, at, 0, 0);
        const uint64_t script = put_script(p, "main init", &size);
        put_record(p, p->base + g_list + (uint64_t)i * 24, at, size, script);
    }
    for (size_t i = 0; i < SCRIPT_COUNT; i++) {
        if (i == leave_out)
            continue;
        const uint64_t at = put(p, script_name(i), strlen(script_name(i)) + 1);
        const uint64_t script = put_script(p, "init onplayerconnect some_new_function", &size);
        put_record(p, slot(p, i), at, size, script);
        /* Looks right, but is no script. */
        put_record(p, p->base + DATA_AT + 0x1000 + i * 0x100, at, size, at);
    }
    /* A longer name. */
    snprintf(name, sizeof(name), "%sx", script_name(0));
    put_record(p, p->base + DATA_AT + 0x8000, put(p, name, strlen(name) + 1), size, put_script(p, "main", &size));
}

/* A game has lots of structures with pointers and sizes that are no scripts. */
static void add_noise(proc *p)
{
    uint64_t *q = (uint64_t *)(void *)mem_at(p, p->base + DATA_AT + 0x900000);
    uint32_t r = 12345;
    for (size_t i = 0; i < 0xC00000 / 8; i++) {
        r = r * 1664525u + 1013904223u;
        q[i] = (r >> 16) % 3 == 0 ? DIRECT_AT + 0x800000 + (r % 0x600000 & ~7u) : (r >> 16) % 3 == 1 ? 0x40 + r % 5000 : 0;
    }
}

/* The pretend game plays a map: it loads the scripts of the map, and if `own` is set,
   all of its own once more. */
static void load_map(proc *p, bool own, bool is_second)
{
    char name[64];
    uint32_t size;
    for (int i = 0; i < 40; i++) {
        snprintf(name, sizeof(name), "maps/mp/mp_map_%d_%d.gsc", (int)(g_us / 1000000), i);
        const uint64_t at = put(p, name, strlen(name) + 1);
        const uint64_t script = put_script(p, "main", &size);
        put_record(p, p->base + g_list + (uint64_t)(LIST_LEN + 20 + i) * 24, at, size, script);
    }
    for (size_t i = 0; own && i < SCRIPT_COUNT; i++) {
        const uint64_t at = put(p, script_name(i), strlen(script_name(i)) + 1);
        const uint64_t script = put_script(p, "init onplayerconnect", &size);
        put_record(p, is_second ? p->base + g_list + (uint64_t)(LIST_LEN + i) * 24 : slot(p, i), at, size, script);
    }
}

static bool is_loaded_into(proc *p, uint64_t at, size_t script)
{
    const record_t r = record_at(p, at);
    const uint8_t *now = seg_at(p, r.content) ? mem_at(p, r.content) : NULL, *own = script_start(script);
    const uint32_t check = 0x11223344;
    return r.size == script_len(script) && r.zero == 0 && now && r.content % 16 == 0 &&
           memcmp(now, own, CHECK_AT) == 0 && memcmp(now + CHECK_AT, &check, CHECK_LEN) == 0 &&
           memcmp(now + CHECK_AT + CHECK_LEN, own + CHECK_AT + CHECK_LEN, script_len(script) - CHECK_AT - CHECK_LEN) == 0 &&
           strcmp((char *)mem_at(p, r.name), script_name(script)) == 0;
}

static bool all_loaded(proc *p)
{
    bool ok = true;
    for (size_t i = 0; i < SCRIPT_COUNT; i++)
        ok &= is_loaded_into(p, slot(p, i), i);
    return ok;
}

/* ---- tests --------------------------------------------------------------------- */

static int g_failed, g_checks;
static const char *g_test;
#define CHECK(x) do { g_checks++; if (!(x)) { g_failed++; printf("  WRONG in %s, line %d: %s\n", g_test, __LINE__, #x); } } while (0)
#define TOLD(x)   (strstr(g_told, x) != NULL)
#define LOGGED(x) (strstr(g_log, x) != NULL)

static proc *A, *B;
static uint8_t *g_before;
static size_t g_before_len;

static void keep(proc *p)
{
    free(g_before);
    g_before_len = p->seg[2].len;
    g_before = malloc(g_before_len);
    memcpy(g_before, p->seg[2].mem, g_before_len);
}

/* How many bytes of the program's data are different from before. */
static size_t differences(proc *p)
{
    size_t n = 0;
    for (size_t i = 0; i < g_before_len; i++)
        n += g_before[i] != p->seg[2].mem[i];
    return n;
}

static void fresh(const char *name, void (*tick)(long))
{
    for (int i = 0; i < g_procs; i++)
        for (int k = 0; k < g_proc[i].segs; k++)
            free(g_proc[i].seg[k].mem);
    memset(g_proc, 0, sizeof(g_proc));
    memset(g_log, 0, sizeof(g_log));
    memset(g_told, 0, sizeof(g_told));
    memset(&swap, 0, sizeof(swap));
    memset(&g_scan, 0, sizeof(g_scan));
    memset(&watch, 0, sizeof(watch));
    memset(g_handled, 0, sizeof(g_handled));
    g_handled_count = g_procs = 0;
    g_log_len = 0;
    g_us = g_reads = 0;
    g_tick = NULL;
    A = B = NULL;
    g_test = name;
    g_list = LIST_AT;
    g_tick = tick;
}

static void run(void)
{
    if (setjmp(g_stop) == 0)
        loader_main();
    else
        CHECK(!"the loader never ended");
    for (int i = 0; i < g_procs; i++) {
        CHECK(!g_proc[i].is_attached);
        CHECK(!g_proc[i].is_paused);
    }
    printf("%-50s %6.0f s, %7llu reads, %d wrong\n", g_test, (double)g_us / 1e6, (unsigned long long)g_reads, g_failed);
    if (getenv("SHOW"))
        printf("%s\n--- told\n%s\n", g_log, g_told);
}

#ifdef MP
#define OURS   "codmp.elf"
#define OTHERS "codzm.elf"
#define DONE_TEXT "Menu loaded."
#else
#define OURS   "codzm.elf"
#define OTHERS "codmp.elf"
#define DONE_TEXT "XyraLScripts loaded."
#endif

#define AT(ms_, ...) do { static int done_; if (now < 200) done_ = 0; if (!done_ && now >= (ms_)) { done_ = 1; __VA_ARGS__ } } while (0)

/* 01.010.000 goes the way that it always did. */
static void t_known(long now)
{
    AT(5000, { A = add_proc(41, OURS); make_known(A); load_scripts(A, 99); keep(A); });
    AT(60000, {
        const uint8_t *code = mem_at(A, A->base + OFF_DB_FIND);
        CHECK(code[0] == 0x48 && code[1] == 0xB8 && code[10] == 0xFF && code[11] == 0xE0 && code[12] == 0x90);
        CHECK(differences(A) == 0);
        CHECK(TOLD(DONE_TEXT));
        CHECK(A->seg[0].prot == PROT_EXEC);
        A->is_alive = false;
    });
}

/* 01.011.000, with the launcher first, and the scripts a while after the start. */
static void t_new(long now)
{
    AT(3000, { B = add_proc(40, "eboot.bin"); });
    AT(20000, { B->is_alive = false; A = add_proc(41, OURS); });
    /* Nothing touches it while it starts. */
    AT(31000, { CHECK(g_reads == 0); });
    AT(45000, { CHECK(!TOLD(DONE_TEXT)); CHECK(TOLD("found. Wait")); load_scripts(A, 99); keep(A); });
    AT(65000, {
        CHECK(all_loaded(A));
        CHECK(TOLD(DONE_TEXT));
        CHECK(differences(A) > 0 && differences(A) <= SCRIPT_COUNT * 16);
        CHECK(A->attaches == 1);
        CHECK(LOGGED("some_new_function"));
        CHECK(LOGGED("program+0x148"));
        A->is_alive = false;
    });
}

/* The same in a game full of other data. */
static void t_noise(long now)
{
    AT(1000, { A = add_proc(41, OURS); add_noise(A); });
    AT(15000, { load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); CHECK(g_reads < 6000); A->is_alive = false; });
}

/* Only the program for the other mode is there. */
static void t_other_mode(long now)
{
    AT(3000, { B = add_proc(40, OTHERS); load_scripts(B, 99); keep(B); });
    AT(290000, { CHECK(differences(B) == 0); CHECK(B->attaches == 0); CHECK(!TOLD("found")); });
}

/* The list lies across two reads, for each of the places that an entry can break. */
static uint64_t g_shift;
static void t_border(long now)
{
    AT(1000, {
        g_list = 0xF00000 - (100 * 24) - g_shift;
        A = add_proc(41, OURS);
        load_scripts(A, 99);
    });
    AT(40000, { CHECK(all_loaded(A)); A->is_alive = false; });
}

/* The debugger can't write, so the game is paused instead. */
static void t_no_debugger(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); A->seg[2].no_debug_write = true; });
    AT(40000, { CHECK(all_loaded(A)); CHECK(TOLD(DONE_TEXT)); CHECK(LOGGED("paused:")); A->is_alive = false; });
}

/* Nothing can write. */
static void t_no_write(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); keep(A);
               A->seg[2].no_debug_write = A->seg[2].no_mdbg_write = true; });
    AT(60000, { CHECK(differences(A) == 0); CHECK(TOLD("The game was not changed")); CHECK(!TOLD(DONE_TEXT));
                CHECK(A->attaches == MOST_TRIES); A->is_alive = false; });
}

/* The program's list can be written only in part: everything goes back. */
static void t_half(long now)
{
    AT(1000, {
        A = add_proc(41, OURS);
        load_scripts(A, 99);
        /* The last script is in memory that does not take changes. */
        seg_t *s = add_seg(A, A->base + 0x3000000, 0x4000, PROT_READ | PROT_WRITE, true);
        s->no_debug_write = s->no_mdbg_write = true;
        const record_t r = record_at(A, slot(A, SCRIPT_COUNT - 1));
        const record_t other = record_at(A, A->base + g_list);
        put_record(A, slot(A, SCRIPT_COUNT - 1), 0, 0, 0);
        put_record(A, s->start + 0x80, r.name, r.size, r.content);
        put_record(A, s->start + 0x98, other.name, other.size, other.content);
        put_record(A, s->start + 0xB0, other.name, other.size, other.content);
        keep(A);
    });
    AT(60000, { CHECK(differences(A) == 0); CHECK(TOLD("The game was not changed")); A->is_alive = false; });
}

/* Two entries for one script: both change. */
static void t_twice(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99);
               const record_t r = record_at(A, slot(A, 0));
               put_record(A, A->base + g_list + 24 * LIST_LEN, r.name, r.size, r.content); });
    AT(40000, { CHECK(all_loaded(A)); CHECK(is_loaded_into(A, A->base + g_list + 24 * LIST_LEN, 0)); A->is_alive = false; });
}

/* The game puts its own scripts back for a match, twice. */
static void t_match(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); load_map(A, true, false); CHECK(!all_loaded(A)); });
    AT(41800, { CHECK(all_loaded(A)); CHECK(LOGGED("ours are back")); CHECK(LOGGED("mp_map_40_")); });
    AT(300000, { CHECK(A->attaches == 2); load_map(A, true, false); });
    AT(301800, { CHECK(all_loaded(A)); CHECK(A->attaches == 3); A->is_alive = false; });
}

/* It gets a second entry for each instead. */
static void t_second(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); load_map(A, true, true); });
    AT(41800, { CHECK(all_loaded(A)); CHECK(A->attaches == 2);
                for (size_t i = 0; i < SCRIPT_COUNT; i++)
                    CHECK(is_loaded_into(A, A->base + g_list + (LIST_LEN + i) * 24, i));
                /* The game starts the first one. */
                memset(mem_at(A, record_at(A, slot(A, 0)).content) + 0x80, 0xEE, 64); });
    AT(70000, { char line[128];
                snprintf(line, sizeof(line), "our %s: the game uses it", script_name(0));
                CHECK(LOGGED(line));
                CHECK(SCRIPT_COUNT < 2 || LOGGED("not used"));
                A->is_alive = false; });
}

/* Maps that leave our entries alone, for most of an hour: nothing is touched, few reads. */
static void t_long(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); load_map(A, false, false); g_reads = 0; });
    AT(600000, { load_map(A, false, false); });
    AT(3000000, { CHECK(all_loaded(A)); CHECK(A->attaches == 1); CHECK(g_reads < 3500); A->is_alive = false; });
}

/* The list can't be changed any more: it gives up after a while. */
static void t_stuck(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); load_map(A, true, false); keep(A);
                A->seg[2].no_debug_write = A->seg[2].no_mdbg_write = true; });
    AT(200000, { CHECK(differences(A) == 0); CHECK(A->attaches == 1 + MOST_RETURNS); CHECK(LOGGED("often enough"));
                 A->is_alive = false; });
}

/* Someone stays in the launcher: it is looked at once. */
static void t_launcher(long now)
{
    AT(3000, { B = add_proc(40, "eboot.bin"); keep(B); });
    AT(290000, { CHECK(g_reads <= 2); CHECK(B->attaches == 0); CHECK(differences(B) == 0); });
}

/* Out to the launcher and back in: a new process, and the menu comes back. */
static void t_again(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); A->is_alive = false; B = add_proc(42, "eboot.bin"); });
    AT(60000, { B->is_alive = false; B = add_proc(43, OURS); });
    AT(70000, { load_scripts(B, 99); });
    AT(90000, { CHECK(all_loaded(B)); B->is_alive = false; });
}

/* 01.010.000 with code that can't be read takes the new way. */
static void t_known_protected(long now)
{
    AT(1000, { A = add_proc(41, OURS); make_known(A); A->seg[0].no_read = true; load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); CHECK(TOLD(DONE_TEXT));
                CHECK(memcmp(mem_at(A, A->base + OFF_DB_FIND), k_prologue, PATCH_SIZE) == 0); A->is_alive = false; });
}

/* The names of processes can't be read: still fine. */
static void t_unnamed(long now)
{
    AT(1000, { A = add_proc(41, "x"); load_scripts(A, 99); });
    AT(40000, { CHECK(all_loaded(A)); A->is_alive = false; });
}

/* The program's own data is not in the list of mappings. */
static void t_hidden(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); A->seg[2].is_listed = false; });
    AT(40000, { CHECK(all_loaded(A)); A->is_alive = false; });
}
/* An entry outside of the program's data is left alone. */
static void t_far(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); A->seg[3].is_listed = true;
               for (size_t i = 0; i < SCRIPT_COUNT; i++) {
                   const record_t r = record_at(A, slot(A, i));
                   put_record(A, DIRECT_AT + 0xE00000 + i * 24, r.name, r.size, r.content);
                   put_record(A, slot(A, i), 0, 0, 0);
               }
               keep(A); });
    AT(290000, { CHECK(differences(A) == 0); CHECK(A->attaches == 0); });
}

/* One script is not in the game: nothing changes, and the log says which. */
static void t_missing(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, SCRIPT_COUNT - 1); keep(A); });
    AT(290000, { CHECK(differences(A) == 0); CHECK(A->attaches == 0); });
}

/* The game closes while the loader works. */
static void t_closes(long now)
{
    AT(1000, { A = add_proc(41, OURS); load_scripts(A, 99); });
    AT(1500 + (long)g_shift * 200, { A->is_alive = false; });
}

int main(void)
{
#define RUN(t, what) do { fresh(what, t); run(); } while (0)
    RUN(t_known, "01.010.000: hook as before");
    CHECK(g_us / 1000000 < 130);
    RUN(t_new, "01.011.000: launcher, game, scripts");
    RUN(t_noise, "01.011.000 full of other data");
    RUN(t_other_mode, "only the other mode is open");
    CHECK(TOLD("Timed out waiting for BO2"));
    for (g_shift = 0; g_shift <= 32; g_shift += 8)
        RUN(t_border, "list across two reads");
    g_shift = 0;
    RUN(t_no_debugger, "debugger can't write");
    RUN(t_no_write, "nothing can write");
    RUN(t_half, "one of the entries can't change");
    RUN(t_twice, "two entries for one script");
    RUN(t_match, "the game's own scripts come back for a match");
    RUN(t_second, "a match brings a second entry for each");
    RUN(t_long, "matches for most of an hour");
    RUN(t_stuck, "putting them back does not work");
    RUN(t_launcher, "only the launcher");
    CHECK(TOLD("Timed out waiting for BO2"));
    RUN(t_again, "back to the launcher and in again");
    RUN(t_known_protected, "01.010.000 with protected code");
    RUN(t_unnamed, "no process names");
    RUN(t_hidden, "program data not listed");
    RUN(t_far, "list outside of the program");
    CHECK(TOLD("not in this game version"));
    RUN(t_missing, "a script is not in the game");
    CHECK(TOLD("not in this game version"));
    CHECK(LOGGED("not in the game: maps/mp/"));
    for (g_shift = 0; g_shift <= 120; g_shift += 10)
        RUN(t_closes, "game closes in the middle");
    fresh("end", NULL);
    free(g_before);
    printf("%d checks, %d wrong\n", g_checks, g_failed);
    return g_failed != 0;
}
