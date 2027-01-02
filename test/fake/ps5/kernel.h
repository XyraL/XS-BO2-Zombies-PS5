#pragma once
#include <stdint.h>
#include <sys/types.h>
intptr_t kernel_get_root_vnode(void);
int kernel_set_proc_rootdir(pid_t, intptr_t);
int kernel_set_proc_jaildir(pid_t, intptr_t);
int kernel_set_ucred_uid(pid_t, uid_t);
int kernel_set_ucred_ruid(pid_t, uid_t);
int kernel_set_ucred_svuid(pid_t, uid_t);
int kernel_set_ucred_rgid(pid_t, gid_t);
int kernel_set_ucred_svgid(pid_t, gid_t);
uint64_t kernel_get_ucred_authid(pid_t);
uint32_t kernel_get_fw_version(void);
int kernel_set_ucred_authid(pid_t, uint64_t);
intptr_t kernel_dynlib_resolve(pid_t, uint32_t, const char *);
intptr_t kernel_dynlib_mapbase_addr(pid_t, uint32_t);
int kernel_get_vmem_protection(pid_t, intptr_t, size_t);
int kernel_mprotect(pid_t, intptr_t, size_t, int);
