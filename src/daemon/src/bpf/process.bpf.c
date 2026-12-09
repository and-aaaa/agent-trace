// Process events of traced sessions (FEAT-003 subset for the RUN flow):
// creation (fork/clone of a new process), exec, and exit, with session
// membership that follows lineage at creation time (REQ-SESS-3).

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
