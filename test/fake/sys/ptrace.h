#pragma once
#include <stddef.h>
enum { PT_ATTACH = 10, PT_DETACH, PT_STEP, PT_GETREGS, PT_SETREGS, PT_IO };
enum { PIOD_READ_D = 1, PIOD_WRITE_D };
struct ptrace_io_desc { int piod_op; void *piod_offs; void *piod_addr; size_t piod_len; };
