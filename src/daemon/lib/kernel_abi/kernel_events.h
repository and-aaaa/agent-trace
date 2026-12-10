/* Kernel ABI shared by the BPF programs in src/bpf and the user-space decoder (C, no C++).
 * Internal to the daemon: changing it needs matching BPF and decoder changes,
 * not a contract change.
 *
 * PIDs are in agent-traced's PID namespace (DECISION.md DEC-005).
 * Times are CLOCK_BOOTTIME nanoseconds; process_start_time_ns is the thread
 * group leader's start_boottime, from which user space derives the API's
 * start_time_ticks (/proc/<pid>/stat field 22).
 */
#ifndef AGENTTRACE_KERNEL_ABI_KERNEL_EVENTS_H
#define AGENTTRACE_KERNEL_ABI_KERNEL_EVENTS_H

#ifdef __BPF__
/* vmlinux.h provides the fixed-width kernel types. */
#else
#include <linux/types.h>
#endif

#define AT_PATH_MAX 1024
#define AT_ARGV_MAX 2048

enum at_event_type {
  AT_EVENT_PROCESS_CREATED = 1,
  AT_EVENT_PROCESS_EXEC = 2,
  AT_EVENT_PROCESS_EXIT = 3,
  AT_EVENT_FILE_OPEN = 4,
  AT_EVENT_FILE_CLOSE = 5,
  AT_EVENT_FILE_CHANGE = 6,
  AT_EVENT_CWD = 7,      /* working directory of the thread's next failed open */
  AT_EVENT_FD_CLOSE = 8, /* close() of the descriptor a handle was opened as */
};

struct at_event_header {
  __u32 type;       /* enum at_event_type */
  __u32 session_id; /* kernel session index; user space maps it to the UUID */
  __u32 tgid;
  __u32 tid;
  __u64 process_start_time_ns;
  __u64 time_ns;
};

struct at_process_created {
  struct at_event_header header; /* tgid/tid/start time: the new process */
  __u32 parent_tgid;
  __u32 pad;
  __u64 parent_start_time_ns;
};

struct at_process_exec {
  struct at_event_header header;
  __u32 path_len;      /* bytes in path including the final NUL, 0 if unread */
  __u32 argv_len;      /* bytes in argv (NUL-separated arguments) */
  __u8 path_truncated; /* 1 if the path did not fit */
  __u8 argv_truncated; /* 1 if the arguments did not fit */
  __u8 pad[6];
  char path[AT_PATH_MAX];
  char argv[AT_ARGV_MAX];
};

struct at_process_exit {
  struct at_event_header header;
  __u32 exit_status; /* task->exit_code: wait(2) status encoding */
  __u32 pad;
};

/* An open syscall (open, openat, creat, openat2) of a session member. */
struct at_file_open {
  struct at_event_header header;
  __s32 result;          /* fd (>= 0) or -errno */
  __u32 flags;           /* open(2) flags */
  __u32 path_len;        /* bytes in path including the final NUL, 0 if unread */
  __u8 path_truncated;   /* 1 if the path did not fit */
  __u8 path_best_effort; /* 1: path is the syscall argument (may be relative) */
  __u8 is_regular;       /* 1 if the opened file is a regular file */
  __u8 created;          /* 1 if this open created the file (FMODE_CREATED) */
  __u64 file;            /* struct file address: handle identity until close */
  char path[AT_PATH_MAX];
};

struct at_io_counters {
  __u64 calls;
  __u64 requested_bytes;
  __u64 actual_bytes;
  __u64 errors;
};

/* Value of the open_files map, keyed by struct file address. The kernel
 * side adds an entry for every successful open of a session member and
 * removes it at the last close (__fput) or when user space takes it. */
struct at_open_file {
  __u32 session_id;
  __u32 tgid;
  __u64 process_start_time_ns;
  __s32 fd;
  __u32 is_regular;
  struct at_io_counters read;
  struct at_io_counters write;
};

/* Last close of a handle opened by a session member (__fput). */
struct at_file_close {
  struct at_event_header header; /* tgid/start time: the process that opened it */
  __u64 file;
  struct at_open_file state;
};

/* close(fd) by the process that opened the handle as fd (REQ-FILE-4). The
 * handle may stay open after this (a memory mapping keeps it); its last close
 * is AT_EVENT_FILE_CLOSE. */
struct at_fd_close {
  struct at_event_header header;
  __u64 file;
  __s32 fd;
  __u32 pad;
};

/* File changes (REQ-FILE-3). op values match the contract's FileChange.Op. */
enum at_change_op {
  AT_CHANGE_CREATE = 1, /* mkdir (open with O_CREAT is reported by AT_EVENT_FILE_OPEN) */
  AT_CHANGE_UNLINK = 2, /* unlink, rmdir */
  AT_CHANGE_RENAME = 3,
  AT_CHANGE_TRUNCATE = 4, /* truncate, ftruncate */
};

#define AT_FDCWD_VALUE (-100)

/* How reading the working directory ended (diagnostics). */
enum at_cwd_status {
  AT_CWD_NOT_READ = 0, /* the paths needed no working directory */
  AT_CWD_OK = 1,
  AT_CWD_NO_SCRATCH = 2, /* per-CPU map lookup failed */
  AT_CWD_NOT_DONE = 3,   /* the root was not reached within the step limit */
  AT_CWD_WRITE_FAILED = 4,
  AT_CWD_TOO_LONG = 5,
};
#define AT_CWD_NAME_MAX 256 /* NAME_MAX + 1: slack after cwd for the last name */

struct at_file_change {
  struct at_event_header header;
  __s32 result;   /* 0 or -errno */
  __u32 op;       /* enum at_change_op */
  __s32 fd;       /* ftruncate: the file descriptor; else -1 */
  __s32 dfd;      /* directory fd the path is relative to (AT_FDCWD_VALUE: cwd) */
  __s32 new_dfd;  /* rename: same for new_path */
  __u32 path_len; /* bytes in path including the final NUL, 0 if unread */
  __u32 new_path_len;
  __u8 is_directory; /* mkdir, rmdir */
  __u8 path_truncated;
  __u8 new_path_truncated;
  __u8 cwd_truncated; /* 1 if cwd is incomplete (too long or too deep) */
  __u32 cwd_len;      /* bytes in cwd without NUL, 0 if not read */
  __u16 cwd_status;   /* enum at_cwd_status (diagnostics) */
  __u16 cwd_depth;    /* path components collected */
  __u64 file; /* ftruncate: struct file address of fd (matches at_file_open.file), 0 if unknown */
  char path[AT_PATH_MAX];     /* as passed to the syscall (may be relative) */
  char new_path[AT_PATH_MAX]; /* rename only */
  /* Working directory at the call, read when a path is relative to it: the
   * process may have exited before user space could read /proc/<pid>/cwd. */
  char cwd[AT_PATH_MAX + AT_CWD_NAME_MAX];
};

/* Sent just before an AT_EVENT_FILE_OPEN that failed with a path relative to
 * the working directory, from the same thread: the directory at the call. */
struct at_cwd {
  struct at_event_header header;
  __u32 len;    /* bytes in cwd without NUL, 0 if not read */
  __u16 status; /* enum at_cwd_status */
  __u16 depth;  /* path components collected */
  char cwd[AT_PATH_MAX + AT_CWD_NAME_MAX];
};

#endif /* AGENTTRACE_KERNEL_ABI_KERNEL_EVENTS_H */
