#include "probes/process_probe.h"

#include <bpf/bpf.h>
#include <bpf/libbpf.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include <cerrno>
#include <cstring>
#include <vector>

#include "process.skel.h"

namespace agenttrace::probes {
namespace {

// See exec_count_probe.cpp: the kernel-internal dev_t encoding of the
// daemon's PID namespace, as bpf_get_ns_current_pid_tgid() expects it.
Expected<std::pair<std::uint64_t, std::uint64_t>> own_pid_namespace() {
  struct stat ns_stat {};
  if (stat("/proc/self/ns/pid", &ns_stat) != 0) {
    return Unexpected(Error::from_errno(errno, "cannot stat /proc/self/ns/pid"));
  }
  constexpr unsigned kMinorBits = 20;
  const std::uint64_t dev =
      (static_cast<std::uint64_t>(major(ns_stat.st_dev)) << kMinorBits) | minor(ns_stat.st_dev);
  return std::pair<std::uint64_t, std::uint64_t>(dev, ns_stat.st_ino);
}

template <typename Record>
bool copy_record(const void* data, std::size_t size, Record& out) {
  if (size < sizeof(Record)) {
    return false;
  }
  std::memcpy(&out, data, sizeof(Record));
  return true;
}

}  // namespace

ProcessProbe::~ProcessProbe() {
  ring_buffer__free(ring_);
  process_bpf__destroy(skeleton_);
}

Expected<std::unique_ptr<ProcessProbe>> ProcessProbe::load_and_attach() {
  const auto ns = own_pid_namespace();
  if (!ns) {
    return Unexpected(ns.error());
  }
  std::unique_ptr<ProcessProbe> probe(new ProcessProbe());
  probe->skeleton_ = process_bpf__open();
  if (probe->skeleton_ == nullptr) {
    return Unexpected(
        Error::from_errno(errno, "cannot open the process BPF object", ErrorCategory::bpf));
  }
  probe->skeleton_->rodata->pidns_dev = ns->first;
  probe->skeleton_->rodata->pidns_ino = ns->second;
  if (const int err = process_bpf__load(probe->skeleton_); err != 0) {
    return Unexpected(Error::from_errno(
        err, "cannot load the BPF programs (agent-traced must run as root)", ErrorCategory::bpf));
  }
  if (const int err = process_bpf__attach(probe->skeleton_); err != 0) {
    return Unexpected(Error::from_errno(err, "cannot attach the BPF programs", ErrorCategory::bpf));
  }
  probe->ring_ =
      ring_buffer__new(bpf_map__fd(probe->skeleton_->maps.events), on_record, probe.get(), nullptr);
  if (probe->ring_ == nullptr) {
    return Unexpected(
        Error::from_errno(errno, "cannot open the BPF ring buffer", ErrorCategory::bpf));
  }
  return probe;
}

int ProcessProbe::on_record(void* context, void* data, std::size_t size) {
  auto* self = static_cast<ProcessProbe*>(context);
  if (self->handlers_ == nullptr || size < sizeof(at_event_header)) {
    return 0;
  }
  at_event_header header{};
  std::memcpy(&header, data, sizeof(header));
  switch (header.type) {
    case AT_EVENT_PROCESS_CREATED: {
      at_process_created record{};
      if (copy_record(data, size, record) && self->handlers_->created) {
        self->handlers_->created(record);
      }
      break;
    }
    case AT_EVENT_PROCESS_EXEC: {
      // Large record: decode from a heap copy, not the stack.
      auto record = std::make_unique<at_process_exec>();
      if (copy_record(data, size, *record) && self->handlers_->exec) {
        self->handlers_->exec(*record);
      }
      break;
    }
    case AT_EVENT_PROCESS_EXIT: {
      at_process_exit record{};
      if (copy_record(data, size, record) && self->handlers_->exit) {
        self->handlers_->exit(record);
      }
      break;
    }
    case AT_EVENT_FILE_OPEN: {
      auto record = std::make_unique<at_file_open>();
      if (copy_record(data, size, *record) && self->handlers_->file_open) {
        self->handlers_->file_open(*record);
      }
      break;
    }
    case AT_EVENT_FD_CLOSE: {
      at_fd_close record{};
      if (copy_record(data, size, record) && self->handlers_->fd_close) {
        self->handlers_->fd_close(record);
      }
      break;
    }
    case AT_EVENT_CWD: {
      auto record = std::make_unique<at_cwd>();
      if (copy_record(data, size, *record) && self->handlers_->cwd) {
        self->handlers_->cwd(*record);
      }
      break;
    }
    case AT_EVENT_FILE_CHANGE: {
      auto record = std::make_unique<at_file_change>();
      if (copy_record(data, size, *record) && self->handlers_->file_change) {
        self->handlers_->file_change(*record);
      }
      break;
    }
    case AT_EVENT_FILE_CLOSE: {
      at_file_close record{};
      if (copy_record(data, size, record) && self->handlers_->file_close) {
        self->handlers_->file_close(record);
      }
      break;
    }
    default:
      break;
  }
  return 0;
}

Expected<int> ProcessProbe::poll(const Handlers& handlers, int timeout_ms) {
  handlers_ = &handlers;
  const int n = ring_buffer__poll(ring_, timeout_ms);
  handlers_ = nullptr;
  if (n < 0 && n != -EINTR) {
    return Unexpected(Error::from_errno(n, "cannot poll the BPF ring buffer", ErrorCategory::bpf));
  }
  return n < 0 ? 0 : n;
}

Expected<void> ProcessProbe::add_member(std::uint32_t tgid, std::uint32_t session_index) {
  const int err = bpf_map__update_elem(skeleton_->maps.members, &tgid, sizeof(tgid), &session_index,
                                       sizeof(session_index), BPF_ANY);
  if (err != 0) {
    return Unexpected(
        Error::from_errno(err, "cannot update the members BPF map", ErrorCategory::bpf));
  }
  return {};
}

std::optional<std::uint32_t> ProcessProbe::member_session(std::uint32_t tgid) {
  std::uint32_t index = 0;
  if (bpf_map__lookup_elem(skeleton_->maps.members, &tgid, sizeof(tgid), &index, sizeof(index),
                           0) != 0) {
    return std::nullopt;
  }
  return index;
}

void ProcessProbe::remove_session(std::uint32_t session_index) {
  bpf_map* members = skeleton_->maps.members;
  std::vector<std::uint32_t> keys;
  std::uint32_t key = 0;
  std::uint32_t next = 0;
  const void* previous = nullptr;
  while (bpf_map__get_next_key(members, previous, &next, sizeof(next)) == 0) {
    std::uint32_t value = 0;
    if (bpf_map__lookup_elem(members, &next, sizeof(next), &value, sizeof(value), 0) == 0 &&
        value == session_index) {
      keys.push_back(next);
    }
    key = next;
    previous = &key;
  }
  for (const std::uint32_t tgid : keys) {
    bpf_map__delete_elem(members, &tgid, sizeof(tgid), 0);
  }
}

std::uint64_t ProcessProbe::dropped(std::uint32_t session_index) {
  const int cpus = libbpf_num_possible_cpus();
  if (cpus <= 0) {
    return 0;
  }
  std::vector<std::uint64_t> values(static_cast<std::size_t>(cpus), 0);
  if (bpf_map__lookup_elem(skeleton_->maps.drops, &session_index, sizeof(session_index),
                           values.data(), values.size() * sizeof(std::uint64_t), 0) != 0) {
    return 0;
  }
  std::uint64_t total = 0;
  for (const std::uint64_t v : values) {
    total += v;
  }
  return total;
}

std::vector<std::pair<std::uint64_t, at_open_file>> ProcessProbe::open_files() {
  std::vector<std::pair<std::uint64_t, at_open_file>> files;
  bpf_map* map = skeleton_->maps.open_files;
  std::uint64_t key = 0;
  std::uint64_t next = 0;
  const void* previous = nullptr;
  while (bpf_map__get_next_key(map, previous, &next, sizeof(next)) == 0) {
    at_open_file state{};
    if (bpf_map__lookup_elem(map, &next, sizeof(next), &state, sizeof(state), 0) == 0) {
      files.emplace_back(next, state);
    }
    key = next;
    previous = &key;
  }
  return files;
}

std::optional<at_open_file> ProcessProbe::take_open_file(std::uint64_t file) {
  at_open_file state{};
  if (bpf_map__lookup_and_delete_elem(skeleton_->maps.open_files, &file, sizeof(file), &state,
                                      sizeof(state), 0) != 0) {
    return std::nullopt;
  }
  return state;
}

}  // namespace agenttrace::probes
