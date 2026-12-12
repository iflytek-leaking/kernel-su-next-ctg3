/* SPDX-License-Identifier: GPL-2.0 */
#ifndef __KSU_H_ARM64_COMPAT
#define __KSU_H_ARM64_COMPAT

/*
 * ARM EABI numbers from arch/arm64/include/asm/unistd32.h.
 * Never compare raw AArch32 syscall numbers to native AArch64 numbers.
 * Keep these names separate; including unistd32.h would redefine __NR_*.
 */
#define KSU_COMPAT_NR_EXECVE       11
#define KSU_COMPAT_NR_REBOOT       88
#define KSU_COMPAT_NR_SETRESUID32  208
#define KSU_COMPAT_NR_FSTATAT64    327
#define KSU_COMPAT_NR_FACCESSAT    334
#define KSU_COMPAT_NR_EXECVEAT     387

#endif
