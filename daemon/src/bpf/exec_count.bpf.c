// FEAT-001 minimal probe: counts sched_process_exec events per TGID.
// It proves that the build, CO-RE loading, and attach path work; real event
// capture starts in FEAT-003.

// clang-format off
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
// clang-format on

// A GPL-compatible license string is needed for GPL-only BPF helpers.
// Provisional value: the project license is still an open owner decision.
char LICENSE[] SEC("license") = "Dual BSD/GPL";

// PID namespace whose PIDs the daemon reports (DECISION.md DEC-005): the one
// agent-traced runs in. Set by user space before load from
// /proc/self/ns/pid (kernel dev_t encoding and inode number).
const volatile __u64 pidns_dev = 0;
const volatile __u64 pidns_ino = 0;

struct {
  __uint(type, BPF_MAP_TYPE_HASH);
  __uint(max_entries, 10240);
  __type(key, __u32);    // TGID in the daemon's PID namespace
  __type(value, __u64);  // number of execs observed
} exec_counts SEC(".maps");

// BTF-enabled tracepoint (tp_btf): attached through the kernel's BTF type
// information, so it does not depend on tracefs being mounted.
SEC("tp_btf/sched_process_exec")
int BPF_PROG(count_exec, struct task_struct *task, pid_t old_pid, struct linux_binprm *bprm) {
  // bpf_get_current_pid_tgid() would give the initial PID namespace's TGID,
  // which differs from /proc PIDs when the daemon runs in a child namespace
  // (WSL 2). Tasks outside the daemon's namespace are not counted.
  struct bpf_pidns_info ns = {};
  if (bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, &ns, sizeof(ns)) != 0) {
    return 0;
  }
  __u32 tgid = ns.tgid;
  __u64 *count = bpf_map_lookup_elem(&exec_counts, &tgid);
  if (count) {
    __sync_fetch_and_add(count, 1);
    return 0;
  }
  __u64 one = 1;
  bpf_map_update_elem(&exec_counts, &tgid, &one, BPF_NOEXIST);
  return 0;
}
