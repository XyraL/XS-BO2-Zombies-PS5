/*
 * DeadOps-PS5: DeadOps' script override for the native PS5 build of Black Ops II
 * Zombies (PPSA34502), as an ELF-loader payload instead of an in-game sprx.
 *
 * Compiles /data/DeadOps/t6_zm/_clientids.gsc with DeadOps' T6 compiler, waits
 * for the zombies executable, then hooks DB_FindXAssetHeader from outside so
 * the game gets the compiled script in place of its own _clientids.gsc.
 * Based on DeadOps by ItsJokerZz (MIT).
 *
 * Modified 2026-12-25 from TheRealRetro/BO2-PS5-Mod-Menu (GPL-3.0-or-later):
 *  - Scripts are compiled on the PC. The menu is built in, and a compiled
 *    /data/DeadOps/t6_zm/_clientids.gsc replaces it when present.
 *  - Game memory is only accessed through mdbg or ptrace. The SDK's kernel_proc_copy*
 *    helpers fall back to the physical memory map, which has been reported to
 *    crash whole consoles when used on game code on firmware 14.x.
 *  - Game code is changed only if it can be read and matches the known bytes,
 *    and every write is read back. Otherwise it logs the reason and stops.
 *  - Memory returned by the game is validated, and the hook is single-stepped
 *    once to prove it can run before any game code is changed.
 *  - Game versions other than 01.010.000 get the scripts through the game's own
 *    list of scripts instead. That changes no code. See swap.h and records.h.
 */

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <machine/reg.h>
#include <sys/mman.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysctl.h>
#include <sys/user.h>
#include <sys/wait.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

#include "records.h"

#define LOADER_VERSION  "v0.2"
#define TITLE_ID        "PPSA34502"
#define SCRIPT_PATH     "/data/DeadOps/t6_zm/_clientids.gsc"
#define SCRIPT_NAME     "maps/mp/gametypes_zm/_clientids.gsc"
#define LOG_PATH        "/data/DeadOps/log.txt"
#define OLD_LOG_PATH    "/data/DeadOps/log-before.txt"
#define LOCK_PATH       "/data/DeadOps/deadops-ps5.lock"

/* PPSA34502 codzm.elf. DB_FindXAssetHeader is the function called as
   (0x31, "..._clientids.gsc", 1, -1) by the script loader, which then checks
   the returned buffer at +0x10 for the T6 GSC magic. */
#define OFF_DETECT      0xA95144    /* "ui_multiplayer" */
#define OFF_DB_FIND     0x1C5940    /* DB_FindXAssetHeader */
#define PATCH_SIZE      20

#define NID_GETPID      "HoLVWNanBBc"
#define AUTHID_DEBUGGER 0x4800000000010003ULL

#define WAIT_FOR_GAME_MS   (5 * 60 * 1000)
#define LINGER_AFTER_MS    (60 * 1000)
#define WAIT_FOR_START_MS  (12 * 1000)  /* leave the game alone while it starts */
#define WAIT_LAUNCHER_MS   (25 * 1000)
#define WAIT_FOR_TEXT_MS   (30 * 1000)
#define MAX_SEEN           64

static const uint8_t k_prologue[PATCH_SIZE] = {
    0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55,
    0x41, 0x54, 0x53, 0x48, 0x81, 0xec, 0xb8, 0x00, 0x00, 0x00,
};

extern const uint8_t deadops_hook_begin[];
extern const uint8_t deadops_hook_name_imm[];
extern const uint8_t deadops_hook_tree_imm[];
extern const uint8_t deadops_hook_ret_imm[];
extern const uint8_t deadops_hook_end[];

typedef struct {
    uint32_t app_id;
    uint64_t unknown1;
    char     title_id[16];
    char     unknown2[0x40];
} app_info_t;

int sceKernelGetAppInfo(pid_t pid, app_info_t *info);
int sceKernelSendNotificationRequest(int device, const void *req, size_t size, int blocking);

/* ---- logging ------------------------------------------------------------- */

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

static void logmsg(const char *fmt, ...)
{
    static long first;
    char line[512];
    if (first == 0)
        first = now_ms();
    const long ms = now_ms() - first;
    const int at = snprintf(line, sizeof(line), "%ld.%ld  ", ms / 1000, ms % 1000 / 100);
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line + at, sizeof(line) - 1 - (size_t)at, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    n += at;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';
    int fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) {
        (void)write(fd, line, (size_t)n);
        fsync(fd);      /* so that it is still there if the PS5 goes down */
        close(fd);
    }
}

static void notify(const char *fmt, ...)
{
    struct {
        char unused[45];
        char message[3075];
    } req;
    memset(&req, 0, sizeof(req));
    char msg[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(req.message, sizeof(req.message), "[DeadOps] %s", msg);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
    logmsg("%s", msg);
}

/* ---- process privileges ---------------------------------------------------- */

/* Full filesystem view and root ids for this payload (the loader may start it
   sandboxed), as the patched ploader does for itself. */
static void escalate_self(void)
{
    pid_t self = getpid();
    intptr_t root = kernel_get_root_vnode();
    if (root) {
        kernel_set_proc_rootdir(self, root);
        kernel_set_proc_jaildir(self, root);
    }
    kernel_set_ucred_uid(self, 0);
    kernel_set_ucred_ruid(self, 0);
    kernel_set_ucred_svuid(self, 0);
    kernel_set_ucred_rgid(self, 0);
    kernel_set_ucred_svgid(self, 0);
}

static int sys_ptrace(int req, pid_t pid, caddr_t addr, int data)
{
    pid_t self = getpid();
    uint64_t authid = kernel_get_ucred_authid(self);
    kernel_set_ucred_authid(self, AUTHID_DEBUGGER);
    int ret = (int)syscall(SYS_ptrace, req, pid, addr, data);
    int err = errno;
    kernel_set_ucred_authid(self, authid);
    errno = err;
    return ret;
}

static int wait_stopped(pid_t pid, int timeout_ms)
{
    for (int waited = 0; waited <= timeout_ms; waited += 10) {
        int status = 0;
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid)
            return WIFSTOPPED(status) ? 0 : -1;
        if (r < 0 && errno != EINTR)
            return -1;
        usleep(10000);
    }
    return -1;
}

/* ---- remote syscalls ------------------------------------------------------- */

/* The kernel only accepts syscalls issued from libkernel, so the game runs the
   syscall instruction inside its own libkernel getpid wrapper (+0xA) and is
   single-stepped until that wrapper returns. */
static long remote_syscall(pid_t pid, long sysno, uint64_t a1, uint64_t a2, uint64_t a3,
                           uint64_t a4, uint64_t a5, uint64_t a6)
{
    intptr_t getpid_fn = kernel_dynlib_resolve(pid, 0x1, NID_GETPID);
    if (!getpid_fn)
        getpid_fn = kernel_dynlib_resolve(pid, 0x2001, NID_GETPID);
    if (!getpid_fn)
        return -1;

    struct reg saved, r;
    if (sys_ptrace(PT_GETREGS, pid, (caddr_t)&saved, 0))
        return -1;
    r = saved;
    r.r_rip = getpid_fn + 0xA;
    r.r_rax = sysno;
    r.r_rdi = a1;
    r.r_rsi = a2;
    r.r_rdx = a3;
    r.r_r10 = a4;
    r.r_r8 = a5;
    r.r_r9 = a6;
    if (sys_ptrace(PT_SETREGS, pid, (caddr_t)&r, 0))
        return -1;

    long result = -1;
    for (int i = 0; i < 10000; i++) {
        if (sys_ptrace(PT_STEP, pid, (caddr_t)1, 0) || wait_stopped(pid, 1000))
            break;
        if (sys_ptrace(PT_GETREGS, pid, (caddr_t)&r, 0))
            break;
        if (r.r_rsp > saved.r_rsp) {
            result = (long)r.r_rax;
            break;
        }
    }
    sys_ptrace(PT_SETREGS, pid, (caddr_t)&saved, 0);
    return result;
}

/* ---- script ---------------------------------------------------------------- */

extern const uint8_t builtin_script[];
extern const uint8_t builtin_script_end[];

static const uint8_t *g_script;
static size_t g_script_len;

/* A compiled script in /data/DeadOps wins; otherwise use the built-in menu. */
static bool load_script(void)
{
    g_script = builtin_script;
    g_script_len = (size_t)(builtin_script_end - builtin_script);

    int fd = open(SCRIPT_PATH, O_RDONLY);
    if (fd < 0) {
        logmsg("no script file, using the built-in menu (%zu bytes)", g_script_len);
        return true;
    }
    struct stat st;
    uint8_t *buf = NULL;
    size_t size = 0, got = 0;
    if (fstat(fd, &st) == 0 && st.st_size >= 0x40 && st.st_size <= 16 * 1024 * 1024) {
        size = (size_t)st.st_size;
        buf = malloc(size);
    }
    ssize_t n;
    while (buf && got < size && (n = read(fd, buf + got, size - got)) > 0)
        got += (size_t)n;
    close(fd);

    uint64_t magic = 0;
    if (buf && got == size)
        memcpy(&magic, buf, sizeof(magic));
    if (magic == GSC_MAGIC_T6) {
        g_script = buf;
        g_script_len = size;
        logmsg("using compiled %s (%zu bytes)", SCRIPT_PATH, size);
    } else {
        free(buf);
        logmsg("%s is not a compiled script, using the built-in menu", SCRIPT_PATH);
    }
    return true;
}

/* For swap.h. */
#define SCRIPT_COUNT 1

static const char *script_name(size_t i)
{
    (void)i;
    return SCRIPT_NAME;
}

static const uint8_t *script_start(size_t i)
{
    (void)i;
    return g_script;
}

static size_t script_len(size_t i)
{
    (void)i;
    return g_script_len;
}

/* ---- game memory ----------------------------------------------------------- */

/* A blocked mdbg read can report success and copy nothing, so read twice into
   differently filled buffers: untouched bytes will not agree. */
static bool game_read(pid_t pid, intptr_t addr, void *out, size_t len)
{
    uint8_t again[64];
    if (len > sizeof(again))
        return false;
    memset(out, 0xA5, len);
    memset(again, 0x5A, sizeof(again));
    return mdbg_copyout(pid, addr, out, len) == 0 &&
           mdbg_copyout(pid, addr, again, len) == 0 &&
           memcmp(out, again, len) == 0;
}

/* Writes, then reads everything back. */
static bool game_write(pid_t pid, intptr_t addr, const void *bytes, size_t len)
{
    if (mdbg_copyin(pid, bytes, addr, len) != 0)
        return false;
    for (size_t i = 0; i < len; i += 64) {
        uint8_t check[64];
        size_t n = len - i < sizeof(check) ? len - i : sizeof(check);
        if (!game_read(pid, addr + (intptr_t)i, check, n) ||
            memcmp(check, (const uint8_t *)bytes + i, n) != 0)
            return false;
    }
    return true;
}

/* ---- game detection and patching ------------------------------------------- */

/* Debugger I/O: works only while attached. */
static bool debug_io(pid_t pid, int op, intptr_t addr, void *buf, size_t len)
{
    size_t done = 0;
    while (done < len) {
        struct ptrace_io_desc io = {
            .piod_op = op,
            .piod_offs = (void *)(addr + (intptr_t)done),
            .piod_addr = (uint8_t *)buf + done,
            .piod_len = len - done,
        };
        if (sys_ptrace(PT_IO, pid, (caddr_t)&io, 0) != 0 || io.piod_len == 0)
            return false;
        done += io.piod_len;
    }
    return true;
}

/* Fills memory we allocated in the game, by whichever method works. */
static bool fill_own_memory(pid_t pid, intptr_t addr, const uint8_t *bytes, size_t len, const char *what)
{
    if (game_write(pid, addr, bytes, len)) {
        logmsg("%s: written with mdbg", what);
        return true;
    }
    logmsg("%s: mdbg write not confirmed (errno %d), trying the debugger", what, errno);

    uint8_t *check = malloc(len);
    bool ok = check != NULL;
    if (ok && !debug_io(pid, PIOD_WRITE_D, addr, (void *)(uintptr_t)bytes, len)) {
        logmsg("%s: debugger write failed (errno %d)", what, errno);
        ok = false;
    }
    if (ok) {
        memset(check, 0xA5, len);
        if (!debug_io(pid, PIOD_READ_D, addr, check, len) || memcmp(check, bytes, len) != 0) {
            logmsg("%s: debugger write did not read back (errno %d)", what, errno);
            ok = false;
        }
    }
    free(check);
    if (ok)
        logmsg("%s: written with the debugger", what);
    return ok;
}

/* mmap can come back as a small positive errno, so check it looks like memory. */
static bool is_mapping(long addr)
{
    return addr >= 0x10000 && addr < 0x800000000000L && (addr & 0x3FFF) == 0;
}

static long alloc_in_game(pid_t pid, size_t len, const char *what)
{
    long addr = -1;
    for (int i = 0; i < 3; i++) {
        addr = remote_syscall(pid, SYS_mmap, 0, len, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANON, (uint64_t)-1, 0);
        logmsg("%s: game returned 0x%lx for %zu bytes", what, addr, len);
        if (is_mapping(addr))
            return addr;
    }
    return -1;
}

/* A thread caught inside a system call can spoil the first remote call, so
   repeat a harmless one until the answer is right. */
static bool remote_calls_work(pid_t pid)
{
    for (int i = 0; i < 5; i++) {
        long r = remote_syscall(pid, SYS_getpid, 0, 0, 0, 0, 0, 0);
        logmsg("remote call check: %ld (expected %d)", r, pid);
        if (r == pid)
            return true;
    }
    return false;
}

/* Steps over the hook's first instruction (cmp edi, 0x31: 3 bytes, touches only
   flags) and restores the registers. */
static bool hook_can_run(pid_t pid, intptr_t hook)
{
    struct reg saved, r;
    if (sys_ptrace(PT_GETREGS, pid, (caddr_t)&saved, 0))
        return false;
    r = saved;
    r.r_rip = hook;
    bool ok = false;
    if (sys_ptrace(PT_SETREGS, pid, (caddr_t)&r, 0) == 0 &&
        sys_ptrace(PT_STEP, pid, (caddr_t)1, 0) == 0) {
        int status = 0;
        pid_t w = 0;
        for (int i = 0; i < 100 && w == 0; i++) {
            w = waitpid(pid, &status, WNOHANG);
            if (w == 0)
                usleep(10000);
        }
        int sig = w == pid && WIFSTOPPED(status) ? WSTOPSIG(status) : -1;
        if (sig > 0 && sys_ptrace(PT_GETREGS, pid, (caddr_t)&r, 0) == 0)
            ok = sig == SIGTRAP && r.r_rip == hook + 3;
        logmsg("hook run check: signal %d, moved %ld bytes", sig, (long)(r.r_rip - hook));
    }
    if (sys_ptrace(PT_SETREGS, pid, (caddr_t)&saved, 0))
        return false;
    return ok;
}

typedef enum {
    PATCH_DONE,
    PATCH_UNTOUCHED,    /* the game is as it was */
    PATCH_UNSURE,       /* and nobody knows how the game is now */
    PATCH_ALREADY,      /* an earlier loader did it */
} patch_result;

typedef bool (*code_read)(pid_t pid, intptr_t addr, void *out, size_t len);
typedef bool (*code_write)(pid_t pid, intptr_t addr, const void *bytes, size_t len);

static bool debug_read(pid_t pid, intptr_t addr, void *out, size_t len)
{
    memset(out, 0xA5, len);
    return debug_io(pid, PIOD_READ_D, addr, out, len);
}

static bool debug_write(pid_t pid, intptr_t addr, const void *bytes, size_t len)
{
    uint8_t check[PATCH_SIZE];
    return len <= sizeof(check) &&
           debug_io(pid, PIOD_WRITE_D, addr, (void *)(uintptr_t)bytes, len) &&
           debug_read(pid, addr, check, len) && memcmp(check, bytes, len) == 0;
}

/* Changes the game code only from the known original bytes, and puts them back
   if the change can't be confirmed. */
static patch_result patch_code(pid_t pid, intptr_t target, const uint8_t *patch,
                               code_read rd, code_write wr, const char *how)
{
    uint8_t now[PATCH_SIZE];
    errno = 0;
    if (!rd(pid, target, now, sizeof(now))) {
        logmsg("%s: can't read the game code (errno %d)", how, errno);
        return PATCH_UNTOUCHED;
    }
    if (memcmp(now, k_prologue, PATCH_SIZE) != 0) {
        logmsg("%s: game code is not the original, leaving it alone", how);
        return PATCH_UNTOUCHED;
    }
    errno = 0;
    if (wr(pid, target, patch, PATCH_SIZE)) {
        logmsg("%s: game code changed", how);
        return PATCH_DONE;
    }
    logmsg("%s: change not accepted (errno %d)", how, errno);
    if (rd(pid, target, now, sizeof(now)) && memcmp(now, k_prologue, PATCH_SIZE) == 0)
        return PATCH_UNTOUCHED;
    return wr(pid, target, k_prologue, PATCH_SIZE) ? PATCH_UNTOUCHED : PATCH_UNSURE;
}

/* Same, with the code's permission opened for the duration. Call only while the
   game is stopped: the permission covers the whole code mapping. */
static patch_result patch_code_opened(pid_t pid, intptr_t target, const uint8_t *patch,
                                      code_read rd, code_write wr, const char *how)
{
    const intptr_t page = target & ~(intptr_t)0x3FFF;
    const size_t span = (size_t)(((target + PATCH_SIZE + 0x3FFF) & ~(intptr_t)0x3FFF) - page);
    const int old = kernel_get_vmem_protection(pid, page, span);
    logmsg("%s: code permission is 0x%x", how, old);
    if (old < 0)
        return PATCH_UNTOUCHED;

    patch_result result = PATCH_UNTOUCHED;
    if (kernel_mprotect(pid, page, span, old | PROT_READ | PROT_WRITE) == 0)
        result = patch_code(pid, target, patch, rd, wr, how);
    else
        logmsg("%s: could not open the permission (errno %d)", how, errno);

    if (kernel_mprotect(pid, page, span, old) != 0)
        logmsg("%s: WARNING, permission not restored (errno %d)", how, errno);
    return result;
}

#include "swap.h"

typedef enum { VERSION_UNREADABLE, VERSION_KNOWN, VERSION_OTHER } game_version;

/* The string is at this address only in 01.010.000, in the program for this mode. */
static game_version read_version(pid_t pid, intptr_t base)
{
    char probe[16] = {0};
    if (!game_read(pid, base + OFF_DETECT, probe, sizeof(probe)))
        return VERSION_UNREADABLE;
    return memcmp(probe, "ui_multiplayer", 15) == 0 ? VERSION_KNOWN : VERSION_OTHER;
}

/* For 01.010.000. Hooks the function that the game gets its scripts from. */
static patch_result patch_game(pid_t pid, intptr_t base)
{
    const intptr_t target = base + OFF_DB_FIND;

    uint8_t current[PATCH_SIZE];
    if (!game_read(pid, target, current, sizeof(current))) {
        logmsg("game code is protected and can't be read");
        return PATCH_UNTOUCHED;
    }
    if (current[0] == 0x48 && current[1] == 0xB8 && current[10] == 0xFF && current[11] == 0xE0) {
        notify("Already hooked: restart Zombies before loading again");
        return PATCH_ALREADY;
    }
    if (memcmp(current, k_prologue, PATCH_SIZE) != 0) {
        logmsg("found %02x %02x %02x %02x %02x %02x %02x %02x", current[0], current[1], current[2],
               current[3], current[4], current[5], current[6], current[7]);
        logmsg("the game code is not the one we know");
        return PATCH_UNTOUCHED;
    }
    logmsg("pid %d: game code is readable and matches 01.010.000", pid);

    /* Two allocations, because PS5 executable memory is execute-only: the
       hook code (never read as data), and the tree, name and script that the
       hook and the game read. Data layout: tree at 0, name at 0x20, script
       at 0x80. */
    const size_t code_len = (size_t)(deadops_hook_end - deadops_hook_begin);
    const size_t code_map = 0x4000;
    const size_t data_len = 0x80 + g_script_len;
    const size_t data_map = (data_len + 0x3FFF) & ~(size_t)0x3FFF;

    uint8_t *code = malloc(code_len);
    uint8_t *data = calloc(1, data_len);
    if (!code || !data) {
        free(code);
        free(data);
        return PATCH_UNTOUCHED;
    }

    if (sys_ptrace(PT_ATTACH, pid, 0, 0) != 0 || wait_stopped(pid, 2000) != 0) {
        logmsg("could not attach to BO2 (pid %d, errno %d)", pid, errno);
        sys_ptrace(PT_DETACH, pid, (caddr_t)1, 0);
        free(code);
        free(data);
        return PATCH_UNTOUCHED;
    }

    patch_result result = PATCH_UNTOUCHED;
    bool attached = true;
    long data_mem = -1, code_mem = -1;
    if (!remote_calls_work(pid)) {
        logmsg("the game did not answer remote calls");
        goto detach;
    }
    data_mem = alloc_in_game(pid, data_map, "script memory");
    code_mem = data_mem > 0 ? alloc_in_game(pid, code_map, "hook memory") : -1;
    if (data_mem <= 0 || code_mem <= 0) {
        logmsg("the game would not give us memory");
        goto detach;
    }

    const uint64_t tree_ptr = (uint64_t)data_mem;
    const uint64_t name_ptr = (uint64_t)data_mem + 0x20;
    const uint64_t buf_ptr = (uint64_t)data_mem + 0x80;
    const uint32_t len32 = (uint32_t)g_script_len;
    memcpy(data + 0x00, &name_ptr, 8);
    memcpy(data + 0x08, &len32, 4);
    memcpy(data + 0x10, &buf_ptr, 8);
    memcpy(data + 0x20, SCRIPT_NAME, sizeof(SCRIPT_NAME));
    memcpy(data + 0x80, g_script, g_script_len);

    const uint64_t ret_addr = (uint64_t)(target + PATCH_SIZE);
    memcpy(code, deadops_hook_begin, code_len);
    memcpy(code + (deadops_hook_name_imm - deadops_hook_begin), &name_ptr, 8);
    memcpy(code + (deadops_hook_tree_imm - deadops_hook_begin), &tree_ptr, 8);
    memcpy(code + (deadops_hook_ret_imm - deadops_hook_begin), &ret_addr, 8);

    if (!fill_own_memory(pid, data_mem, data, data_len, "script") ||
        !fill_own_memory(pid, code_mem, code, code_len, "hook")) {
        logmsg("could not write hook into BO2");
        goto detach;
    }
    if (kernel_mprotect(pid, code_mem, code_map, PROT_READ | PROT_EXEC) != 0) {
        logmsg("could not make hook memory executable");
        goto detach;
    }
    if (!hook_can_run(pid, code_mem)) {
        logmsg("the PS5 won't run our hook: game not changed");
        goto detach;
    }

    /* movabs rax, hook; jmp rax: the target address is an immediate, so the
       patched (execute-only) game code is never read as data. */
    uint8_t patch[PATCH_SIZE];
    memset(patch, 0x90, sizeof(patch));
    const uint64_t hook_addr = (uint64_t)code_mem;
    patch[0] = 0x48;
    patch[1] = 0xB8;
    memcpy(patch + 2, &hook_addr, 8);
    patch[10] = 0xFF;
    patch[11] = 0xE0;

    result = patch_code(pid, target, patch, debug_read, debug_write, "debugger");
    if (result == PATCH_UNTOUCHED)
        result = patch_code_opened(pid, target, patch, debug_read, debug_write, "debugger, opened");
    if (result == PATCH_UNTOUCHED) {
        /* mdbg refuses while a debugger is attached: detach and pause instead. */
        sys_ptrace(PT_DETACH, pid, (caddr_t)1, 0);
        attached = false;
        if (kill(pid, SIGSTOP) != 0) {
            logmsg("could not pause BO2 (errno %d)", errno);
            goto detach;
        }
        usleep(100000);
        result = patch_code(pid, target, patch, game_read, game_write, "paused");
        if (result == PATCH_UNTOUCHED)
            result = patch_code_opened(pid, target, patch, game_read, game_write, "paused, opened");
        kill(pid, SIGCONT);
    }
    if (result != PATCH_DONE)
        goto detach;

    logmsg("pid %d: hook code 0x%lx, script %zu bytes at 0x%lx, DB_FindXAssetHeader 0x%lx",
           pid, code_mem, g_script_len, (long)buf_ptr, (long)target);

detach:
    if (attached)
        sys_ptrace(PT_DETACH, pid, (caddr_t)1, 0);
    free(code);
    free(data);
    return result;
}

/* ---- process scan ----------------------------------------------------------- */

typedef enum { PROC_OTHER, PROC_LAUNCHER, PROC_UNNAMED, PROC_OURS } proc_kind;

typedef struct {
    pid_t     pid;
    proc_kind kind;
} proc_t;

/* The launcher and both modes have the same title ID, but are separate programs. */
static proc_kind kind_of(const struct kinfo_proc *info)
{
    const char *names[] = { info->ki_comm, info->ki_tdname };
    for (int i = 0; i < 2; i++) {
        if (strncmp(names[i], "codzm", 5) == 0)
            return PROC_OURS;
        if (strncmp(names[i], "codmp", 5) == 0)
            return PROC_OTHER;
        if (strncmp(names[i], "eboot", 5) == 0)
            return PROC_LAUNCHER;
    }
    return PROC_UNNAMED;
}

static int list_processes(proc_t *out, int max)
{
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t size = 0;
    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0)
        return 0;
    uint8_t *buf = malloc(size);
    if (!buf || sysctl(mib, 4, buf, &size, NULL, 0) != 0) {
        free(buf);
        return 0;
    }
    int count = 0;
    for (size_t at = 0; at + 0x4C <= size && count < max;) {
        struct kinfo_proc info;
        memset(&info, 0, sizeof(info));
        int len;
        memcpy(&len, buf + at, sizeof(len));    /* ki_structsize */
        if (len < 0x4C || (size_t)len > size - at)
            break;
        memcpy(&info, buf + at, (size_t)len < sizeof(info) ? (size_t)len : sizeof(info));
        if (info.ki_pid > 1)
            out[count++] = (proc_t){ info.ki_pid, kind_of(&info) };
        at += (size_t)len;
    }
    free(buf);
    return count;
}

static bool is_title(pid_t pid)
{
    app_info_t info;
    memset(&info, 0, sizeof(info));
    return sceKernelGetAppInfo(pid, &info) == 0 && strcmp(info.title_id, TITLE_ID) == 0;
}

static bool acquire_lock(void)
{
    int fd = open(LOCK_PATH, O_RDWR | O_CREAT, 0666);
    if (fd < 0)
        return true;
    char buf[16] = {0};
    if (read(fd, buf, sizeof(buf) - 1) > 0) {
        pid_t other = (pid_t)atoi(buf);
        if (other > 1 && other != getpid() && kill(other, 0) == 0) {
            close(fd);
            return false;
        }
    }
    ftruncate(fd, 0);
    lseek(fd, 0, SEEK_SET);
    int n = snprintf(buf, sizeof(buf), "%d\n", getpid());
    (void)write(fd, buf, (size_t)n);
    close(fd);
    return true;
}

/* ---- the game ---------------------------------------------------------------- */

static pid_t g_handled[MAX_SEEN];
static int g_handled_count;

static bool is_handled(pid_t pid)
{
    for (int i = 0; i < g_handled_count; i++)
        if (g_handled[i] == pid)
            return true;
    return false;
}

static void set_handled(pid_t pid)
{
    g_handled[g_handled_count++ % MAX_SEEN] = pid;
    if (g_handled_count > MAX_SEEN)
        g_handled_count = MAX_SEEN;
}

static void tell_result(patch_result result)
{
    if (result == PATCH_DONE)
        notify("XyraLScripts loaded. In a match, hold L2 and press R3.");
    else if (result == PATCH_UNTOUCHED)
        notify("The menu could not be loaded. The game was not changed. See " LOG_PATH);
    else if (result == PATCH_UNSURE)
        notify("The game could not be changed and may be damaged now. Close it.");
}

/* Returns true when this process is done with, loaded or not. */
static bool load_menu(const proc_t *game, long *start)
{
    static pid_t seen, asked, told;
    static long since;
    if (seen != game->pid) {
        seen = game->pid;
        since = now_ms();
        logmsg("pid %d: %s has started, waiting", game->pid, game->kind == PROC_OURS ? "the game" :
               game->kind == PROC_LAUNCHER ? "the launcher" : "a program without a name");
    }
    if (now_ms() - since < (game->kind == PROC_LAUNCHER ? WAIT_LAUNCHER_MS : WAIT_FOR_START_MS))
        return false;
    if (swap.pid != game->pid) {
        if (game->kind == PROC_LAUNCHER && told == game->pid)
            return false;
        if (told != game->pid && asked != game->pid) {
            asked = game->pid;
            logmsg("pid %d: reading its version", game->pid);
        }
        const intptr_t base = kernel_dynlib_mapbase_addr(game->pid, 0);
        if (!base)
            return false;
        const game_version version = read_version(game->pid, base);
        if (version == VERSION_UNREADABLE && now_ms() - since < WAIT_FOR_TEXT_MS)
            return false;
        if (told != game->pid) {
            told = game->pid;
            logmsg("pid %d: %s", game->pid, version == VERSION_KNOWN ? "01.010.000" : version == VERSION_OTHER ?
                   "not 01.010.000, or not this mode" : "can't read the game's text");
        }
        if (version == VERSION_KNOWN) {
            const patch_result result = patch_game(game->pid, base);
            if (result != PATCH_UNTOUCHED) {
                tell_result(result);
                return true;
            }
        }
        if (game->kind == PROC_LAUNCHER && version != VERSION_KNOWN)
            return false;
        swap_start(game->pid, base);
        *start = now_ms();
        notify("Zombies found. Wait for the next message before you start a match.");
    }
    switch (swap_step()) {
    case SWAP_LOADED: tell_result(PATCH_DONE);      return true;
    case SWAP_FAILED: tell_result(PATCH_UNTOUCHED); return true;
    case SWAP_UNSURE: tell_result(PATCH_UNSURE);    return true;
    default:          return false;
    }
}

int main(void)
{
    escalate_self();
    mkdir("/data/DeadOps", 0777);
    rename(LOG_PATH, OLD_LOG_PATH);

    if (!acquire_lock()) {
        notify("Already running");
        return 0;
    }
    logmsg("XyraLScripts BO2 Zombies loader " LOADER_VERSION " started (pid %d, firmware 0x%x)", getpid(), kernel_get_fw_version());

    if (!load_script()) {
        unlink(LOCK_PATH);
        return 1;
    }
    notify("XyraLScripts BO2 " LOADER_VERSION " ready (%zu bytes). Start Zombies now.", g_script_len);

    long start = now_ms();
    long last_seen = 0;
    bool is_loaded = false;

    for (;;) {
        static proc_t list[1024];
        const int n = list_processes(list, 1024);
        const proc_t *game = NULL;
        bool is_running = false, has_ours = false;
        for (int i = 0; i < n; i++) {
            if (!is_title(list[i].pid))
                continue;
            is_running = true;
            has_ours |= list[i].pid == swap.pid;
            if (list[i].kind != PROC_OTHER && !is_handled(list[i].pid) && (!game || list[i].kind > game->kind))
                game = &list[i];
        }
        if (game && load_menu(game, &start)) {
            set_handled(game->pid);
            is_loaded = true;
        }

        const long now = now_ms();
        if (is_running)
            last_seen = now;
        if (!is_loaded && now - start > WAIT_FOR_GAME_MS) {
            if (swap.pid != 0)
                log_missing();
            notify(swap.pid != 0 ? "The menu's scripts are not in this game version. Please send us "
                                   LOG_PATH : "Timed out waiting for BO2 Zombies");
            break;
        }
        if (is_loaded && !is_running && now - last_seen > LINGER_AFTER_MS)
            break;
        for (int i = 0, parts = has_ours && is_busy() ? 2 : 1; i < parts; i++) {
            if (has_ours)
                swap_watch();
            usleep((useconds_t)(500000 / parts));
        }
    }

    unlink(LOCK_PATH);
    logmsg("DeadOps-PS5 exiting");
    return 0;
}
