// Process and file events of traced sessions: process creation (fork/clone
// of a new process), exec, and exit, with session membership that follows
// lineage at creation time (REQ-SESS-3); file open with result, per-handle
// read/write aggregation, and last close (REQ-FILE-1, REQ-FILE-2).

// clang-format off
#include "vmlinux.h"
#include <bpf/bpf_core_read.h>
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
// clang-format on

#include "kernel_abi/kernel_events.h"

// Provisional value: the project license is still an open owner decision
// (DECISION.md DEC-012).
char LICENSE[] SEC("license") = "Dual BSD/GPL";

// PID namespace whose PIDs the daemon reports (DECISION.md DEC-005).
const volatile __u64 pidns_dev = 0;
const volatile __u64 pidns_ino = 0;

struct {
  __uint(type, BPF_MAP_TYPE_HASH);
  __uint(max_entries, 65536);
  __type(key, __u32);    // TGID in the daemon's PID namespace
  __type(value, __u32);  // kernel session index
} members SEC(".maps");

struct {
  __uint(type, BPF_MAP_TYPE_PERCPU_HASH);
  __uint(max_entries, 4096);
  __type(key, __u32);    // kernel session index
  __type(value, __u64);  // events lost since the session started
} drops SEC(".maps");

struct {
  __uint(type, BPF_MAP_TYPE_RINGBUF);
  __uint(max_entries, 16 * 1024 * 1024);
} events SEC(".maps");

static __always_inline void count_drop(__u32 session_id) {
  __u64 *count = bpf_map_lookup_elem(&drops, &session_id);
  if (count) {
    *count += 1;  // per-CPU value: no atomic needed
    return;
  }
  __u64 one = 1;
  bpf_map_update_elem(&drops, &session_id, &one, BPF_NOEXIST);
}

static __always_inline __u64 leader_start_time(struct task_struct *task) {
  return BPF_CORE_READ(task, group_leader, start_boottime);
}

static __always_inline void fill_header(struct at_event_header *h, __u32 type, __u32 session_id,
                                        __u32 tgid, __u32 tid, __u64 start_time_ns) {
  h->type = type;
  h->session_id = session_id;
  h->tgid = tgid;
  h->tid = tid;
  h->process_start_time_ns = start_time_ns;
  h->time_ns = bpf_ktime_get_boot_ns();
}

// Runs in the parent. New threads (same thread group) are not processes.
SEC("tp_btf/sched_process_fork")
int BPF_PROG(on_fork, struct task_struct *parent, struct task_struct *child) {
  if (BPF_CORE_READ(child, pid) != BPF_CORE_READ(child, tgid)) {
    return 0;
  }
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    return 0;
  }
  __u32 parent_tgid = ns.tgid;
  __u32 *session = bpf_map_lookup_elem(&members, &parent_tgid);
  if (!session) {
    return 0;
  }
  __u32 session_id = *session;

  // The child's PID in its innermost namespace; it must be the daemon's.
  struct pid *child_pid = BPF_CORE_READ(child, thread_pid);
  unsigned int level = BPF_CORE_READ(child_pid, level);
  struct upid upid = {};
  if (bpf_core_read(&upid, sizeof(upid), &child_pid->numbers[level]) != 0) {
    return 0;
  }
  if (BPF_CORE_READ(upid.ns, ns.inum) != pidns_ino) {
    return 0;
  }
  __u32 child_tgid = (__u32)upid.nr;
  bpf_map_update_elem(&members, &child_tgid, &session_id, BPF_ANY);

  struct at_process_created *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_PROCESS_CREATED, session_id, child_tgid, child_tgid,
              BPF_CORE_READ(child, start_boottime));
  e->parent_tgid = parent_tgid;
  e->pad = 0;
  e->parent_start_time_ns = leader_start_time(parent);
  bpf_ringbuf_submit(e, 0);
  return 0;
}

SEC("tp_btf/sched_process_exec")
int BPF_PROG(on_exec, struct task_struct *task, pid_t old_pid, struct linux_binprm *bprm) {
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    return 0;
  }
  __u32 tgid = ns.tgid;
  __u32 *session = bpf_map_lookup_elem(&members, &tgid);
  if (!session) {
    return 0;
  }
  __u32 session_id = *session;

  struct at_process_exec *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_PROCESS_EXEC, session_id, tgid, ns.pid, leader_start_time(task));

  const char *filename = BPF_CORE_READ(bprm, filename);
  long path_len = bpf_probe_read_kernel_str(e->path, sizeof(e->path), filename);
  e->path_len = path_len > 0 ? (__u32)path_len : 0;
  e->path_truncated = path_len == sizeof(e->path) ? 1 : 0;

  unsigned long arg_start = BPF_CORE_READ(task, mm, arg_start);
  unsigned long arg_end = BPF_CORE_READ(task, mm, arg_end);
  __u64 argv_len = arg_end > arg_start ? arg_end - arg_start : 0;
  e->argv_truncated = 0;
  if (argv_len > AT_ARGV_MAX) {
    argv_len = AT_ARGV_MAX;
    e->argv_truncated = 1;
  }
  if (bpf_probe_read_user(e->argv, argv_len, (const void *)arg_start) != 0) {
    argv_len = 0;
  }
  e->argv_len = (__u32)argv_len;
  bpf_ringbuf_submit(e, 0);
  return 0;
}

// Runs in the exiting thread. Reported once per process, when its last thread
// exits (signal->live has already been decremented at this point).
SEC("tp_btf/sched_process_exit")
int BPF_PROG(on_exit, struct task_struct *task) {
  if (BPF_CORE_READ(task, signal, live.counter) != 0) {
    return 0;
  }
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    return 0;
  }
  __u32 tgid = ns.tgid;
  __u32 *session = bpf_map_lookup_elem(&members, &tgid);
  if (!session) {
    return 0;
  }
  __u32 session_id = *session;
  bpf_map_delete_elem(&members, &tgid);

  struct at_process_exit *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_PROCESS_EXIT, session_id, tgid, ns.pid, leader_start_time(task));
  e->exit_status = (__u32)BPF_CORE_READ(task, exit_code);
  e->pad = 0;
  bpf_ringbuf_submit(e, 0);
  return 0;
}

// --- files ------------------------------------------------------------------

#define AT_S_IFMT 0170000
#define AT_S_IFREG 0100000
#define AT_ENAMETOOLONG 36
#define AT_IOV_MAX_SUMMED 8
#define AT_FMODE_CREATED 0x100000  // include/linux/fs.h FMODE_CREATED (1 << 20)
#define AT_MAX_ERRNO 4095

// One open syscall in flight per thread: started at do_sys_openat2 entry,
// completed by security_file_open (the struct file and its absolute path)
// and finished at do_sys_openat2 exit (the result).
struct pending_open {
  __u64 filename;  // user pointer of the syscall's path argument
  __u64 file;      // struct file address, 0 until security_file_open
  __u32 session_id;
  __u32 flags;
  __u32 path_len;
  __u8 have_file;
  __u8 path_truncated;
  __u8 is_regular;
  __u8 created;
  char path[AT_PATH_MAX];
};

struct {
  __uint(type, BPF_MAP_TYPE_HASH);
  __uint(max_entries, 4096);
  __type(key, __u64);  // bpf_get_current_pid_tgid()
  __type(value, struct pending_open);
} pending_opens SEC(".maps");

// A zeroed value to create pending_opens entries from (never written).
struct {
  __uint(type, BPF_MAP_TYPE_ARRAY);
  __uint(max_entries, 1);
  __type(key, __u32);
  __type(value, struct pending_open);
} zero_pending SEC(".maps");

struct {
  __uint(type, BPF_MAP_TYPE_HASH);
  __uint(max_entries, 65536);
  __type(key, __u64);  // struct file address
  __type(value, struct at_open_file);
} open_files SEC(".maps");

static __always_inline __u32 *current_member(struct bpf_pidns_info *ns) {
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, ns, sizeof(*ns)) != 0) {
    return 0;
  }
  __u32 tgid = ns->tgid;
  return bpf_map_lookup_elem(&members, &tgid);
}

SEC("fentry/do_sys_openat2")
int BPF_PROG(on_open_enter, int dfd, const char *filename, struct open_how *how) {
  struct bpf_pidns_info ns = {};
  __u32 *session = current_member(&ns);
  if (!session) {
    return 0;
  }
  __u32 zero = 0;
  struct pending_open *init = bpf_map_lookup_elem(&zero_pending, &zero);
  if (!init) {
    return 0;
  }
  __u64 id = bpf_get_current_pid_tgid();
  if (bpf_map_update_elem(&pending_opens, &id, init, BPF_ANY) != 0) {
    return 0;
  }
  struct pending_open *p = bpf_map_lookup_elem(&pending_opens, &id);
  if (!p) {
    return 0;
  }
  p->filename = (__u64)filename;
  p->session_id = *session;
  p->flags = (__u32)BPF_CORE_READ(how, flags);
  return 0;
}

SEC("fentry/security_file_open")
int BPF_PROG(on_file_open, struct file *file) {
  __u64 id = bpf_get_current_pid_tgid();
  struct pending_open *p = bpf_map_lookup_elem(&pending_opens, &id);
  if (!p || p->have_file) {
    return 0;
  }
  long n = bpf_d_path(&file->f_path, p->path, sizeof(p->path));
  p->path_len = n > 0 ? (__u32)n : 0;
  p->path_truncated = n == -AT_ENAMETOOLONG ? 1 : 0;
  p->have_file = 1;
  p->file = (__u64)file;
  p->flags = BPF_CORE_READ(file, f_flags);
  __u16 mode = BPF_CORE_READ(file, f_inode, i_mode);
  p->is_regular = (mode & AT_S_IFMT) == AT_S_IFREG ? 1 : 0;
  p->created = (BPF_CORE_READ(file, f_mode) & AT_FMODE_CREATED) != 0 ? 1 : 0;
  return 0;
}

static __always_inline void emit_open_cwd(__u32 session_id, struct bpf_pidns_info *ns,
                                          __u64 start_ns);

// do_sys_openat2 returns int (kernel 6.18 BTF): read as long, a negative
// result has zero upper bits and looks positive.
SEC("fexit/do_sys_openat2")
int BPF_PROG(on_open_exit, int dfd, const char *filename, struct open_how *how, int ret) {
  __u64 id = bpf_get_current_pid_tgid();
  struct pending_open *p = bpf_map_lookup_elem(&pending_opens, &id);
  if (!p) {
    return 0;
  }
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    bpf_map_delete_elem(&pending_opens, &id);
    return 0;
  }
  struct task_struct *task = bpf_get_current_task_btf();
  __u64 start_ns = leader_start_time(task);
  __u32 session_id = p->session_id;

  // A failed open resolved against the working directory: send the
  // directory at the call first (records from one thread stay in order);
  // user space uses it only when the path argument is relative.
  if (ret < 0 && !p->have_file && dfd == AT_FDCWD_VALUE) {
    emit_open_cwd(session_id, &ns, start_ns);
  }

  struct at_file_open *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    bpf_map_delete_elem(&pending_opens, &id);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_FILE_OPEN, session_id, ns.tgid, ns.pid, start_ns);
  e->result = (__s32)ret;
  e->flags = p->flags;
  e->is_regular = p->is_regular;
  e->created = p->created;
  e->file = 0;
  if (p->have_file) {
    bpf_probe_read_kernel(e->path, sizeof(e->path), p->path);
    e->path_len = p->path_len;
    e->path_truncated = p->path_truncated;
    e->path_best_effort = 0;
  } else {
    long n = bpf_probe_read_user_str(e->path, sizeof(e->path), (const void *)p->filename);
    e->path_len = n > 0 ? (__u32)n : 0;
    e->path_truncated = n == sizeof(e->path) ? 1 : 0;
    e->path_best_effort = 1;
  }
  if (ret >= 0 && p->have_file) {
    __u64 file = p->file;
    struct at_open_file state = {};
    state.session_id = session_id;
    state.tgid = ns.tgid;
    state.process_start_time_ns = start_ns;
    state.fd = (__s32)ret;
    state.is_regular = p->is_regular;
    bpf_map_update_elem(&open_files, &file, &state, BPF_ANY);
    e->file = file;
  }
  bpf_ringbuf_submit(e, 0);
  bpf_map_delete_elem(&pending_opens, &id);
  return 0;
}

// The last reference of a handle is dropped: the handle is closed for every
// process that shared it.
SEC("fentry/__fput")
int BPF_PROG(on_fput, struct file *file) {
  __u64 key = (__u64)file;
  struct at_open_file *state = bpf_map_lookup_elem(&open_files, &key);
  if (!state) {
    return 0;
  }
  struct at_file_close *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(state->session_id);
    bpf_map_delete_elem(&open_files, &key);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_FILE_CLOSE, state->session_id, state->tgid, state->tgid,
              state->process_start_time_ns);
  e->file = key;
  e->state = *state;
  bpf_ringbuf_submit(e, 0);
  bpf_map_delete_elem(&open_files, &key);
  return 0;
}

// The struct file behind fd in the current task's descriptor table, or 0.
static __always_inline __u64 fd_file(__s32 fd) {
  struct task_struct *task = bpf_get_current_task_btf();
  struct fdtable *fdt = BPF_CORE_READ(task, files, fdt);
  unsigned int max_fds = BPF_CORE_READ(fdt, max_fds);
  if (fd < 0 || (unsigned int)fd >= max_fds) {
    return 0;
  }
  struct file **fds = BPF_CORE_READ(fdt, fd);
  struct file *file = 0;
  bpf_probe_read_kernel(&file, sizeof(file), &fds[fd]);
  return (__u64)file;
}

// close(fd): the descriptor goes away even if the handle stays open through a
// memory mapping, so Open Files must drop it here and not wait for __fput
// (REQ-FILE-4). Only the opener's own fd number is reported.
SEC("fentry/__x64_sys_close")
int BPF_PROG(on_close_enter, const struct pt_regs *regs) {
  struct bpf_pidns_info ns = {};
  if (!current_member(&ns)) {
    return 0;
  }
  __s32 fd = (__s32)BPF_CORE_READ(regs, di);
  __u64 key = fd_file(fd);
  if (key == 0) {
    return 0;
  }
  struct at_open_file *state = bpf_map_lookup_elem(&open_files, &key);
  if (!state || state->tgid != ns.tgid || state->fd != fd) {
    return 0;
  }
  struct at_fd_close *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(state->session_id);
    return 0;
  }
  fill_header(&e->header, AT_EVENT_FD_CLOSE, state->session_id, ns.tgid, ns.pid,
              state->process_start_time_ns);
  e->file = key;
  e->fd = fd;
  e->pad = 0;
  bpf_ringbuf_submit(e, 0);
  return 0;
}

static __always_inline void count_io(struct at_io_counters *c, __u64 requested, long ret) {
  __sync_fetch_and_add(&c->calls, 1);
  __sync_fetch_and_add(&c->requested_bytes, requested);
  if (ret >= 0) {
    __sync_fetch_and_add(&c->actual_bytes, (__u64)ret);
  } else {
    __sync_fetch_and_add(&c->errors, 1);
  }
}

static __always_inline struct at_open_file *regular_handle(struct file *file) {
  __u64 key = (__u64)file;
  struct at_open_file *state = bpf_map_lookup_elem(&open_files, &key);
  return state && state->is_regular ? state : 0;
}

static __always_inline __u64 iov_bytes(const struct iovec *vec, unsigned long vlen) {
  __u64 total = 0;
  for (int i = 0; i < AT_IOV_MAX_SUMMED; i++) {
    if (i >= vlen) {
      break;
    }
    struct iovec iov = {};
    if (bpf_probe_read_user(&iov, sizeof(iov), &vec[i]) != 0) {
      break;
    }
    total += iov.iov_len;
  }
  return total;
}

// read, pread64 (REQ-FILE-5).
SEC("fexit/vfs_read")
int BPF_PROG(on_read, struct file *file, char *buf, size_t count, loff_t *pos, long ret) {
  struct at_open_file *state = regular_handle(file);
  if (state) {
    count_io(&state->read, count, ret);
  }
  return 0;
}

// write, pwrite64.
SEC("fexit/vfs_write")
int BPF_PROG(on_write, struct file *file, const char *buf, size_t count, loff_t *pos, long ret) {
  struct at_open_file *state = regular_handle(file);
  if (state) {
    count_io(&state->write, count, ret);
  }
  return 0;
}

// readv, preadv: requested bytes summed over the first 8 iovecs.
SEC("fexit/vfs_readv")
int BPF_PROG(on_readv, struct file *file, const struct iovec *vec, unsigned long vlen, loff_t *pos,
             int flags, long ret) {
  struct at_open_file *state = regular_handle(file);
  if (state) {
    count_io(&state->read, iov_bytes(vec, vlen), ret);
  }
  return 0;
}

// writev, pwritev.
SEC("fexit/vfs_writev")
int BPF_PROG(on_writev, struct file *file, const struct iovec *vec, unsigned long vlen, loff_t *pos,
             int flags, long ret) {
  struct at_open_file *state = regular_handle(file);
  if (state) {
    count_io(&state->write, iov_bytes(vec, vlen), ret);
  }
  return 0;
}

// --- File changes (REQ-FILE-3) ------------------------------------------
// The path arguments (struct filename) are freed before these functions
// return, so they are copied at entry and sent with the result at exit.

struct {
  __uint(type, BPF_MAP_TYPE_HASH);
  __uint(max_entries, 4096);
  __type(key, __u64);  // bpf_get_current_pid_tgid()
  __type(value, struct at_file_change);
} pending_changes SEC(".maps");

struct {
  __uint(type, BPF_MAP_TYPE_ARRAY);
  __uint(max_entries, 1);
  __type(key, __u32);
  __type(value, struct at_file_change);
} zero_change SEC(".maps");

static __always_inline struct at_file_change *change_begin(__u32 op, __u8 is_directory, int dfd) {
  struct bpf_pidns_info ns = {};
  __u32 *session = current_member(&ns);
  if (!session) {
    return 0;
  }
  __u32 zero = 0;
  struct at_file_change *init = bpf_map_lookup_elem(&zero_change, &zero);
  if (!init) {
    return 0;
  }
  __u64 id = bpf_get_current_pid_tgid();
  if (bpf_map_update_elem(&pending_changes, &id, init, BPF_ANY) != 0) {
    return 0;
  }
  struct at_file_change *p = bpf_map_lookup_elem(&pending_changes, &id);
  if (!p) {
    return 0;
  }
  p->header.session_id = *session;
  p->op = op;
  p->is_directory = is_directory;
  p->fd = -1;
  p->dfd = dfd;
  p->new_dfd = AT_FDCWD_VALUE;
  return p;
}

static __always_inline int is_err_ptr(const void *ptr) {
  return (unsigned long)ptr >= (unsigned long)-AT_MAX_ERRNO;
}

// Copies struct filename's string into buf; returns the length with NUL.
static __always_inline __u32 read_filename(char *buf, __u32 size, struct filename *name,
                                           __u8 *truncated) {
  if (!name || is_err_ptr(name)) {
    return 0;
  }
  const char *text = BPF_CORE_READ(name, name);
  long n = bpf_probe_read_kernel_str(buf, size, text);
  *truncated = n == size ? 1 : 0;
  return n > 0 ? (__u32)n : 0;
}

#define AT_CWD_DEPTH 64  // a power of two: indexes are masked for the verifier

// Working-directory walk. All walk state lives in this per-CPU map value,
// not on the stack: values loaded from a map are unknown to the verifier,
// so each bpf_loop callback is verified once instead of once per distinct
// stack state (open-coded and stack-state walks were rejected with E2BIG).
struct cwd_walk {
  __u64 dentries[AT_CWD_DEPTH];
  __u64 dentry;       // current dentry
  __u64 mount;        // current struct mount
  __u64 root_dentry;  // the process's root (fs->root), where d_path stops
  __u64 root_mount;
  __u32 n;       // dentries collected
  __u32 off;     // bytes written to cwd
  __u32 done;    // 1: reached the root
  __u32 failed;  // 1: incomplete
  char cwd[AT_PATH_MAX + AT_CWD_NAME_MAX];
};

struct {
  __uint(type, BPF_MAP_TYPE_PERCPU_ARRAY);
  __uint(max_entries, 1);
  __type(key, __u32);
  __type(value, struct cwd_walk);
} cwd_walks SEC(".maps");

static long cwd_collect(__u64 index, void *ctx) {
  __u32 zero = 0;
  struct cwd_walk *w = bpf_map_lookup_elem(&cwd_walks, &zero);
  if (!w) {
    return 1;
  }
  struct dentry *d = (struct dentry *)w->dentry;
  struct mount *m = (struct mount *)w->mount;
  if (w->dentry == w->root_dentry && w->mount == w->root_mount) {
    w->done = 1;  // the process's root, as d_path
    return 1;
  }
  struct dentry *root = BPF_CORE_READ(m, mnt.mnt_root);
  if (d == root) {
    struct mount *parent_mount = BPF_CORE_READ(m, mnt_parent);
    if (!parent_mount || parent_mount == m) {
      w->done = 1;
      return 1;
    }
    w->dentry = (__u64)BPF_CORE_READ(m, mnt_mountpoint);
    w->mount = (__u64)parent_mount;
    return 0;
  }
  struct dentry *parent = BPF_CORE_READ(d, d_parent);
  if (parent == d) {
    w->done = 1;
    return 1;
  }
  __u32 n = w->n;
  if (n >= AT_CWD_DEPTH) {
    return 1;  // too deep: done stays 0
  }
  w->dentries[n & (AT_CWD_DEPTH - 1)] = (__u64)d;
  w->n = n + 1;
  w->dentry = (__u64)parent;
  return 0;
}

static long cwd_write(__u64 index, void *ctx) {
  __u32 zero = 0;
  struct cwd_walk *w = bpf_map_lookup_elem(&cwd_walks, &zero);
  if (!w) {
    return 1;
  }
  __u32 n = w->n;
  __u32 off = w->off;
  if (index >= n) {
    return 1;  // every component written
  }
  if (off >= AT_PATH_MAX - 1) {
    w->failed = 1;
    return 1;
  }
  __u32 idx = (n - 1 - (__u32)index) & (AT_CWD_DEPTH - 1);
  struct dentry *cur = (struct dentry *)w->dentries[idx];
  w->cwd[off & (AT_PATH_MAX - 1)] = '/';
  off = (off + 1) & (AT_PATH_MAX - 1);
  const unsigned char *name = BPF_CORE_READ(cur, d_name.name);
  long r = bpf_probe_read_kernel_str(&w->cwd[off], AT_CWD_NAME_MAX, name);
  if (r <= 0) {
    w->failed = 1;
    return 1;
  }
  w->off = off + (__u32)r - 1;
  return 0;
}

// Writes the current working directory into p->cwd (sets cwd_truncated if
// it could not be read completely). Called only when a path argument is
// relative to the working directory.
// Walks the current working directory into the per-CPU walk buffer; returns
// it (cwd in w->cwd, length w->off) or 0, with the status and depth.
static __always_inline struct cwd_walk *walk_cwd(__u16 *status, __u16 *depth) {
  __u32 zero = 0;
  struct cwd_walk *w = bpf_map_lookup_elem(&cwd_walks, &zero);
  *depth = 0;
  if (!w) {
    *status = AT_CWD_NO_SCRATCH;
    return 0;
  }
  struct task_struct *task = bpf_get_current_task_btf();
  struct vfsmount *vm = BPF_CORE_READ(task, fs, pwd.mnt);
  struct vfsmount *root_vm = BPF_CORE_READ(task, fs, root.mnt);
  const __u64 mnt_offset = bpf_core_field_offset(struct mount, mnt);
  w->dentry = (__u64)BPF_CORE_READ(task, fs, pwd.dentry);
  w->mount = (__u64)vm - mnt_offset;
  w->root_dentry = (__u64)BPF_CORE_READ(task, fs, root.dentry);
  w->root_mount = (__u64)root_vm - mnt_offset;
  w->n = 0;
  w->off = 0;
  w->done = 0;
  w->failed = 0;
  bpf_loop(AT_CWD_DEPTH * 2, cwd_collect, 0, 0);
  *depth = (__u16)w->n;
  if (!w->done) {
    *status = AT_CWD_NOT_DONE;
    return 0;
  }
  if (w->n == 0) {
    w->cwd[0] = '/';
    w->off = 1;
  } else {
    bpf_loop(AT_CWD_DEPTH, cwd_write, 0, 0);
  }
  __u32 off = w->off;
  if (w->failed || off == 0 || off >= AT_PATH_MAX) {
    *status = w->failed ? AT_CWD_WRITE_FAILED : AT_CWD_TOO_LONG;
    return 0;
  }
  w->cwd[off & (AT_PATH_MAX - 1)] = 0;
  *status = AT_CWD_OK;
  return w;
}

// Writes the current working directory into p->cwd (sets cwd_truncated if
// it could not be read completely). Called only when a path argument is
// relative to the working directory.
static __always_inline void read_cwd(struct at_file_change *p) {
  __u16 status = 0;
  __u16 depth = 0;
  struct cwd_walk *w = walk_cwd(&status, &depth);
  p->cwd_status = status;
  p->cwd_depth = depth;
  if (!w) {
    p->cwd_truncated = 1;
    return;
  }
  bpf_probe_read_kernel(p->cwd, AT_PATH_MAX, w->cwd);
  p->cwd_len = w->off;
}

// Sends the working directory ahead of a failed open with a relative path
// (the open record itself stays small).
static __always_inline void emit_open_cwd(__u32 session_id, struct bpf_pidns_info *ns,
                                          __u64 start_ns) {
  struct at_cwd *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    return;
  }
  fill_header(&e->header, AT_EVENT_CWD, session_id, ns->tgid, ns->pid, start_ns);
  __u16 status = 0;
  __u16 depth = 0;
  struct cwd_walk *w = walk_cwd(&status, &depth);
  e->status = status;
  e->depth = depth;
  e->len = 0;
  e->cwd[0] = 0;
  if (w) {
    bpf_probe_read_kernel(e->cwd, AT_PATH_MAX, w->cwd);
    e->len = w->off;
  }
  bpf_ringbuf_submit(e, 0);
}

static __always_inline int needs_cwd(const char *path, __u32 len, int dfd) {
  return dfd == AT_FDCWD_VALUE && len > 1 && path[0] != '/';
}

static __always_inline int change_end(long ret) {
  __u64 id = bpf_get_current_pid_tgid();
  struct at_file_change *p = bpf_map_lookup_elem(&pending_changes, &id);
  if (!p) {
    return 0;
  }
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    bpf_map_delete_elem(&pending_changes, &id);
    return 0;
  }
  __u32 session_id = p->header.session_id;
  struct at_file_change *e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
  if (!e) {
    count_drop(session_id);
    bpf_map_delete_elem(&pending_changes, &id);
    return 0;
  }
  bpf_probe_read_kernel(e, sizeof(*e), p);
  fill_header(&e->header, AT_EVENT_FILE_CHANGE, session_id, ns.tgid, ns.pid,
              leader_start_time(bpf_get_current_task_btf()));
  e->result = (__s32)ret;
  bpf_ringbuf_submit(e, 0);
  bpf_map_delete_elem(&pending_changes, &id);
  return 0;
}

SEC("fentry/do_unlinkat")
int BPF_PROG(on_unlink_enter, int dfd, struct filename *name) {
  struct at_file_change *p = change_begin(AT_CHANGE_UNLINK, 0, dfd);
  if (p) {
    p->path_len = read_filename(p->path, sizeof(p->path), name, &p->path_truncated);
    if (needs_cwd(p->path, p->path_len, dfd)) {
      read_cwd(p);
    }
  }
  return 0;
}

SEC("fexit/do_unlinkat")
int BPF_PROG(on_unlink_exit, int dfd, struct filename *name, int ret) { return change_end(ret); }

SEC("fentry/do_rmdir")
int BPF_PROG(on_rmdir_enter, int dfd, struct filename *name) {
  struct at_file_change *p = change_begin(AT_CHANGE_UNLINK, 1, dfd);
  if (p) {
    p->path_len = read_filename(p->path, sizeof(p->path), name, &p->path_truncated);
    if (needs_cwd(p->path, p->path_len, dfd)) {
      read_cwd(p);
    }
  }
  return 0;
}

SEC("fexit/do_rmdir")
int BPF_PROG(on_rmdir_exit, int dfd, struct filename *name, int ret) { return change_end(ret); }

SEC("fentry/do_mkdirat")
int BPF_PROG(on_mkdir_enter, int dfd, struct filename *name, umode_t mode) {
  struct at_file_change *p = change_begin(AT_CHANGE_CREATE, 1, dfd);
  if (p) {
    p->path_len = read_filename(p->path, sizeof(p->path), name, &p->path_truncated);
    if (needs_cwd(p->path, p->path_len, dfd)) {
      read_cwd(p);
    }
  }
  return 0;
}

SEC("fexit/do_mkdirat")
int BPF_PROG(on_mkdir_exit, int dfd, struct filename *name, umode_t mode, int ret) {
  return change_end(ret);
}

SEC("fentry/do_renameat2")
int BPF_PROG(on_rename_enter, int olddfd, struct filename *from, int newdfd, struct filename *to,
             unsigned int flags) {
  struct at_file_change *p = change_begin(AT_CHANGE_RENAME, 0, olddfd);
  if (p) {
    p->path_len = read_filename(p->path, sizeof(p->path), from, &p->path_truncated);
    p->new_path_len = read_filename(p->new_path, sizeof(p->new_path), to, &p->new_path_truncated);
    p->new_dfd = newdfd;
    if (needs_cwd(p->path, p->path_len, olddfd) ||
        needs_cwd(p->new_path, p->new_path_len, newdfd)) {
      read_cwd(p);
    }
  }
  return 0;
}

SEC("fexit/do_renameat2")
int BPF_PROG(on_rename_exit, int olddfd, struct filename *from, int newdfd, struct filename *to,
             unsigned int flags, int ret) {
  return change_end(ret);
}

// truncate(2) and ftruncate(2) are hooked at their x86_64 syscall entry
// points: do_sys_truncate and do_sys_ftruncate exist in BTF but are inlined
// into one of their syscall paths on kernel 6.18, so a hook there misses
// calls (DEV_LOG 2026-12-10).
SEC("fentry/__x64_sys_truncate")
int BPF_PROG(on_truncate_enter, const struct pt_regs *regs) {
  struct at_file_change *p = change_begin(AT_CHANGE_TRUNCATE, 0, AT_FDCWD_VALUE);
  if (p) {
    const char *pathname = (const char *)BPF_CORE_READ(regs, di);
    long n = bpf_probe_read_user_str(p->path, sizeof(p->path), pathname);
    p->path_len = n > 0 ? (__u32)n : 0;
    p->path_truncated = n == sizeof(p->path) ? 1 : 0;
    if (needs_cwd(p->path, p->path_len, AT_FDCWD_VALUE)) {
      read_cwd(p);
    }
  }
  return 0;
}

SEC("fexit/__x64_sys_truncate")
int BPF_PROG(on_truncate_exit, const struct pt_regs *regs, long ret) { return change_end(ret); }

SEC("fentry/__x64_sys_ftruncate")
int BPF_PROG(on_ftruncate_enter, const struct pt_regs *regs) {
  struct at_file_change *p = change_begin(AT_CHANGE_TRUNCATE, 0, AT_FDCWD_VALUE);
  if (p) {
    __s32 fd = (__s32)BPF_CORE_READ(regs, di);
    p->fd = fd;
    // The struct file behind fd: the fd number alone is ambiguous once a
    // handle outlives its descriptor (a mapped file closed by fd stays open).
    p->file = fd_file(fd);
  }
  return 0;
}

SEC("fexit/__x64_sys_ftruncate")
int BPF_PROG(on_ftruncate_exit, const struct pt_regs *regs, long ret) { return change_end(ret); }
