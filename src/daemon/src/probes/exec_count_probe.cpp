#include "probes/exec_count_probe.h"

#include <bpf/libbpf.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <utility>

#include "exec_count.skel.h"

namespace agenttrace::probes {
namespace {

int print_libbpf_to_stderr(libbpf_print_level level, const char* format, va_list args) {
  if (level == LIBBPF_DEBUG) {
    return 0;
  }
  return std::vfprintf(stderr, format, args);
}

int drop_libbpf_output(libbpf_print_level /*level*/, const char* /*format*/, va_list /*args*/) {
  return 0;
}

struct PidNamespaceId {
  std::uint64_t dev;
  std::uint64_t ino;
};

// Identifies the caller's PID namespace as bpf_get_ns_current_pid_tgid()
// expects it: the inode of /proc/self/ns/pid and its device in the kernel's
// internal dev_t encoding (major << 20 | minor), not the stat() encoding.
Expected<PidNamespaceId> own_pid_namespace() {
  struct stat ns_stat {};
  if (stat("/proc/self/ns/pid", &ns_stat) != 0) {
    return Unexpected(Error::from_errno(errno, "cannot stat /proc/self/ns/pid"));
  }
  constexpr unsigned kMinorBits = 20;
  const std::uint64_t kernel_dev =
      (static_cast<std::uint64_t>(major(ns_stat.st_dev)) << kMinorBits) | minor(ns_stat.st_dev);
  return PidNamespaceId{.dev = kernel_dev, .ino = ns_stat.st_ino};
}

}  // namespace

void set_libbpf_logging(bool enabled) {
  libbpf_set_print(enabled ? print_libbpf_to_stderr : drop_libbpf_output);
}

void ExecCountProbe::SkeletonDeleter::operator()(exec_count_bpf* skeleton) const noexcept {
  exec_count_bpf__destroy(skeleton);
}

ExecCountProbe::ExecCountProbe(SkeletonPtr skeleton) noexcept : skeleton_(std::move(skeleton)) {}

Expected<ExecCountProbe> ExecCountProbe::load_and_attach() {
  const auto pid_namespace = own_pid_namespace();
  if (!pid_namespace.has_value()) {
    return Unexpected(pid_namespace.error());
  }
  SkeletonPtr skeleton(exec_count_bpf__open());
  if (!skeleton) {
    return Unexpected(
        Error::from_errno(errno, "cannot open the exec_count BPF object", ErrorCategory::bpf));
  }
  skeleton->rodata->pidns_dev = pid_namespace->dev;
  skeleton->rodata->pidns_ino = pid_namespace->ino;
  if (const int err = exec_count_bpf__load(skeleton.get()); err != 0) {
    return Unexpected(Error::from_errno(
        err, "cannot load the BPF programs (agent-traced must run as root)", ErrorCategory::bpf));
  }
  if (const int err = exec_count_bpf__attach(skeleton.get()); err != 0) {
    return Unexpected(Error::from_errno(err, "cannot attach the BPF programs", ErrorCategory::bpf));
  }
  return ExecCountProbe(std::move(skeleton));
}

Expected<std::uint64_t> ExecCountProbe::exec_count(pid_t tgid) const {
  const auto key = static_cast<std::uint32_t>(tgid);
  std::uint64_t value = 0;
  const int err = bpf_map__lookup_elem(skeleton_->maps.exec_counts, &key, sizeof(key), &value,
                                       sizeof(value), 0);
  if (err == -ENOENT) {
    return 0;
  }
  if (err != 0) {
    return Unexpected(
        Error::from_errno(err, "cannot read the exec_counts BPF map", ErrorCategory::bpf));
  }
  return value;
}

}  // namespace agenttrace::probes
