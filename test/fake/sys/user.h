#pragma once
#include <stdint.h>
#include <sys/types.h>
/* The parts of FreeBSD's structures that the loader reads, at the same places. */
struct kinfo_proc {
    int ki_structsize; char ki_pad1[0x44]; pid_t ki_pid; char ki_pad2[0x173];
    char ki_tdname[17]; char ki_pad3[30]; char ki_comm[20]; char ki_pad4[0x200];
};
enum { KVME_PROT_READ = 1, KVME_PROT_WRITE = 2, KVME_PROT_EXEC = 4 };
struct kinfo_vmentry {
    int kve_structsize, kve_type; uint64_t kve_start, kve_end, kve_offset, kve_vn_fileid; uint32_t kve_vn_fsid;
    int kve_flags, kve_resident, kve_private_resident, kve_protection; char kve_rest[0x440];
};
