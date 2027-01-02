#ifndef _ABIBITS_IPC_H
#define _ABIBITS_IPC_H

#include <abi-bits/uid_t.h>
#include <abi-bits/gid_t.h>
#include <abi-bits/mode_t.h>

#ifdef __cplusplus
extern "C" {
#endif

#define IPC_CREAT 01000
#define IPC_EXCL 02000
#define IPC_NOWAIT 04000

#define IPC_RMID 0
#define IPC_SET 1
#define IPC_STAT 2
#define IPC_INFO 3

#define IPC_PRIVATE ((key_t) 0)

#if defined(__i386__) || defined(__m68k__) || (defined(__powerpc__) && !defined(__powerpc64__))
#define IPC_64 0x100
#elif defined(__x86_64__) || (defined(__riscv) && __riscv_xlen == 64) || defined(__loongarch64) || defined(__aarch64__)
#define IPC_64 0
#else
#error "Unsupported arch!"
#endif

typedef int key_t;

#if defined(__powerpc__) && !defined(__powerpc64__)
/* Matches the kernel's PowerPC32 ipc64_perm, which is 48 bytes long. */
struct ipc_perm {
	key_t __ipc_perm_key;
	uid_t uid;
	gid_t gid;
	uid_t cuid;
	gid_t cgid;
	mode_t mode;
	unsigned int __ipc_perm_seq;
	unsigned int __pad1;
	unsigned long long __unused[2];
};
#else
struct ipc_perm {
	key_t __ipc_perm_key;
	uid_t uid;
	gid_t gid;
	uid_t cuid;
	gid_t cgid;
	mode_t mode;
	int __ipc_perm_seq;
	long __unused[2];
};
#endif

#define ipc64_perm ipc_perm

#ifdef __cplusplus
}
#endif

#endif
