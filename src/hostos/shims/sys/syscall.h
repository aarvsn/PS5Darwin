// SPDX-License-Identifier: GPL-3.0-or-later
// PS5Darwin hostos: <sys/syscall.h> with the Linux x86_64 syscall numbers the Darwin
// kernel (from iDroid) was written against, on hosts whose native numbering differs
// (the PS5's Orbis kernel is FreeBSD-numbered: read is 3, mmap 477, ...).
//
// On Linux the native header already carries these numbers; include_next picks it up
// unchanged. On Orbis/FreeBSD the native header is included first (its constants serve
// the C library glue), then every number the kernel uses is #undef'd and redefined to
// the LINUX value: hostos::syscall() — where the kernel's raw syscall() calls land in
// the PS5 build — interprets THESE numbers (see hostos/orbis_surface.cpp). The Linux
// numbers are the wire format of the seam; they are never issued to the host kernel
// directly there.
#pragma once

#include_next <sys/syscall.h>   // native constants (identical on Linux; FreeBSD on Orbis)

#ifndef __linux__
#ifndef PS5DARWIN_NO_LINUX_NUMBERS
// Linux x86_64 numbers used by the kernel sources (grep SYS_ kernel/*.cpp).
#undef SYS_read
#undef SYS_write
#undef SYS_open
#undef SYS_close
#undef SYS_stat
#undef SYS_fstat
#undef SYS_lseek
#undef SYS_mmap
#undef SYS_mprotect
#undef SYS_munmap
#undef SYS_brk
#undef SYS_ioctl
#undef SYS_pread64
#undef SYS_pwrite64
#undef SYS_access
#undef SYS_pipe
#undef SYS_sched_yield
#undef SYS_madvise
#undef SYS_dup
#undef SYS_dup2
#undef SYS_nanosleep
#undef SYS_getpid
#undef SYS_socket
#undef SYS_connect
#undef SYS_accept
#undef SYS_sendto
#undef SYS_recvfrom
#undef SYS_sendmsg
#undef SYS_recvmsg
#undef SYS_shutdown
#undef SYS_bind
#undef SYS_listen
#undef SYS_getsockname
#undef SYS_getpeername
#undef SYS_socketpair
#undef SYS_setsockopt
#undef SYS_getsockopt
#undef SYS_clone
#undef SYS_fork
#undef SYS_execve
#undef SYS_exit
#undef SYS_wait4
#undef SYS_kill
#undef SYS_uname
#undef SYS_fcntl
#undef SYS_flock
#undef SYS_msync
#undef SYS_mincore
#undef SYS_getppid
#undef SYS_getuid
#undef SYS_getgid
#undef SYS_geteuid
#undef SYS_getegid
#undef SYS_gettid
#undef SYS_readlink
#undef SYS_getrlimit
#undef SYS_getrusage
#undef SYS_getcwd
#undef SYS_sigaltstack
#undef SYS_personality
#undef SYS_getdents64
#undef SYS_getdents
#undef SYS_poll
#undef SYS_ppoll
#undef SYS_prlimit64
#undef SYS_getrandom
#undef SYS_sched_getaffinity
#undef SYS_sched_setaffinity
#undef SYS_setpriority
#undef SYS_getpriority
#undef SYS_prctl
#undef SYS_arch_prctl
#undef SYS_gettimeofday
#undef SYS_waitid
#undef SYS_futex
#undef SYS_memfd_create
#undef SYS_seccomp
#undef SYS_pidfd_open
#undef SYS_pidfd_getfd
#undef SYS_pidfd_send_signal
#undef SYS_process_vm_readv
#undef SYS_process_vm_writev
#undef SYS_kcmp
#undef SYS_copy_file_range
#undef SYS_statx
#undef SYS_openat
#undef SYS_newfstatat
#undef SYS_renameat2
#undef SYS_getentropy

#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_stat 4
#define SYS_fstat 5
#define SYS_lseek 9
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_munmap 11
#define SYS_brk 12
#define SYS_ioctl 16
#define SYS_pread64 17
#define SYS_pwrite64 18
#define SYS_access 21
#define SYS_pipe 22
#define SYS_sched_yield 24
#define SYS_madvise 28
#define SYS_dup 32
#define SYS_dup2 33
#define SYS_nanosleep 35
#define SYS_getpid 39
#define SYS_socket 41
#define SYS_connect 42
#define SYS_accept 43
#define SYS_sendto 44
#define SYS_recvfrom 45
#define SYS_sendmsg 46
#define SYS_recvmsg 47
#define SYS_shutdown 48
#define SYS_bind 49
#define SYS_listen 50
#define SYS_getsockname 51
#define SYS_getpeername 52
#define SYS_socketpair 53
#define SYS_setsockopt 54
#define SYS_getsockopt 55
#define SYS_clone 56
#define SYS_fork 57
#define SYS_execve 59
#define SYS_exit 60
#define SYS_wait4 61
#define SYS_kill 62
#define SYS_uname 63
#define SYS_fcntl 72
#define SYS_flock 73
#define SYS_msync 26
#define SYS_mincore 27
#define SYS_getppid 110
#define SYS_getuid 102
#define SYS_getgid 104
#define SYS_geteuid 107
#define SYS_getegid 108
#define SYS_gettid 186
#define SYS_readlink 89
#define SYS_getrlimit 97
#define SYS_getrusage 98
#define SYS_getcwd 79
#define SYS_sigaltstack 131
#define SYS_personality 135
#define SYS_getdents64 217
#define SYS_getdents 78
#define SYS_poll 7
#define SYS_ppoll 271
#define SYS_prlimit64 302
#define SYS_getrandom 318
#define SYS_sched_getaffinity 203
#define SYS_sched_setaffinity 204
#define SYS_setpriority 141
#define SYS_getpriority 140
#define SYS_prctl 157
#define SYS_arch_prctl 158
#define SYS_gettimeofday 96
#define SYS_waitid 247
#define SYS_futex 202
#define SYS_memfd_create 319
#define SYS_seccomp 317
#define SYS_pidfd_open 434
#define SYS_pidfd_getfd 438
#define SYS_pidfd_send_signal 424
#define SYS_process_vm_readv 310
#define SYS_process_vm_writev 311
#define SYS_kcmp 312
#define SYS_copy_file_range 324
#define SYS_statx 332
#define SYS_openat 257
#define SYS_newfstatat 262
#define SYS_renameat2 316
#define SYS_getentropy 335
#endif  // PS5DARWIN_NO_LINUX_NUMBERS
#endif  // !__linux__
