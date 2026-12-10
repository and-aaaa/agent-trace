#include "session/registry.h"

#include <fcntl.h>
#include <sys/random.h>

#include <array>
#include <cstddef>
#include <string_view>

#include "common/log.h"
#include "enrich/strings.h"

namespace agenttrace::session {
namespace {

ApiError make_error(Reason reason, std::string message) {
  return ApiError{.reason = reason, .message = std::move(message), .metadata = {}};
}

std::string_view bounded(const char* data, std::uint32_t length, std::size_t capacity) {
  return {data, length < capacity ? length : capacity};
}

// Absolute form of a syscall path argument. A path relative to the working
// directory is joined with cwd, the directory the probe read at the call;
// without it, or relative to another directory fd, the path stays relative
// rather than being joined with a guessed base (/proc/<pid>/cwd read later
// may be gone or another directory).
std::string absolute(std::string path, std::int32_t dfd, std::string_view cwd) {
  if (path.empty() || path.starts_with('/') || dfd != AT_FDCWD_VALUE || cwd.empty()) {
    return path;
  }
  return std::string(cwd) + (cwd.ends_with('/') ? "" : "/") + path;
}

}  // namespace

std::string new_session_id(std::int64_t unix_ms) {
  std::array<std::uint8_t, 16> bytes{};
  const auto ms = static_cast<std::uint64_t>(unix_ms);
  for (std::size_t i = 0; i < 6; ++i) {
    bytes[i] = static_cast<std::uint8_t>(ms >> (8U * (5 - i)));
  }
  std::array<std::uint8_t, 10> random{};
  std::size_t filled = 0;
  while (filled < random.size()) {
    const ssize_t got = getrandom(random.data() + filled, random.size() - filled, 0);
    if (got > 0) {
      filled += static_cast<std::size_t>(got);
    }
  }
  for (std::size_t i = 0; i < random.size(); ++i) {
    bytes[6 + i] = random[i];
  }
  bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0FU) | 0x70U);  // version 7
  bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3FU) | 0x80U);  // RFC 9562 variant
  static constexpr std::string_view kHex = "0123456789abcdef";
  std::string id;
  for (std::size_t i = 0; i < bytes.size(); ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) {
      id += '-';
    }
    id += kHex[bytes[i] >> 4U];
    id += kHex[bytes[i] & 0x0FU];
  }
  return id;
}

bool is_valid_session_id(std::string_view id) noexcept {
  if (id.size() != 36) {
    return false;
  }
  for (std::size_t i = 0; i < id.size(); ++i) {
    const char c = id[i];
    if (i == 8 || i == 13 || i == 18 || i == 23) {
      if (c != '-') {
        return false;
      }
    } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return false;
    }
  }
  return true;
}

Registry::Registry(Kernel& kernel, ProcFs& procfs, Clock clock, Sink sink,
                   const rules::RuleSet* rules)
    : kernel_(kernel),
      procfs_(procfs),
      clock_(std::move(clock)),
      sink_(std::move(sink)),
      rules_(rules) {}

std::uint64_t Registry::ticks(std::uint64_t boot_ns) const noexcept {
  return boot_ns / clock_.ns_per_tick;
}

Registry::Active* Registry::find_by_index(std::uint32_t index) {
  const auto it = active_.find(index);
  return it == active_.end() ? nullptr : &it->second;
}

ApiResult<v1::Session> Registry::start_session(std::uint32_t caller_uid,
                                               const v1::StartSessionRequest& request) {
  if (request.kind() != v1::SESSION_KIND_RUN && request.kind() != v1::SESSION_KIND_WATCH) {
    return std::unexpected(make_error(Reason::invalid_argument, "session kind is not set"));
  }
  if (request.pid() == 0) {
    return std::unexpected(make_error(Reason::invalid_argument, "PID 0 is not a process"));
  }
  if (request.kind() == v1::SESSION_KIND_WATCH) {
    return std::unexpected(
        make_error(Reason::unimplemented, "WATCH sessions are not implemented in this build"));
  }
  const std::uint32_t pid = request.pid();
  const std::scoped_lock lock(mutex_);
  if (!accepting_) {
    return std::unexpected(make_error(Reason::tracing_unavailable, "the daemon is shutting down"));
  }
  const auto process = procfs_.process(pid);
  if (!process.has_value()) {
    return std::unexpected(
        make_error(Reason::process_not_found, "no process with PID " + std::to_string(pid)));
  }
  if (caller_uid != 0 && process->real_uid != caller_uid) {
    return std::unexpected(make_error(
        Reason::not_owner, "process " + std::to_string(pid) + " belongs to another user"));
  }
  if (process->start_time_ticks != request.expected_start_time_ticks()) {
    return std::unexpected(
        make_error(Reason::process_identity_mismatch,
                   "PID " + std::to_string(pid) + " now belongs to a different process"));
  }
  if (const auto index = kernel_.member_session(pid); index.has_value()) {
    Active* outer = find_by_index(*index);
    if (outer != nullptr) {
      if (caller_uid != 0 && outer->session.owner_uid() != caller_uid) {
        return std::unexpected(make_error(
            Reason::not_owner, "session " + outer->session.id() + " belongs to another user"));
      }
      // RUN inside a traced tree belongs to the outer session (REQ-SESS-5).
      v1::Session joined = outer->session;
      joined.set_joined_existing(true);
      return joined;
    }
  }

  const std::int64_t now = clock_.now_unix_ns();
  const std::string owner_home = procfs_.home(caller_uid);
  const std::uint32_t index = next_index_++;
  if (auto added = kernel_.add_member(pid, index); !added) {
    return std::unexpected(
        make_error(Reason::tracing_unavailable,
                   "cannot register the process in the kernel: " + added.error().to_string()));
  }
  Active active;
  active.index = index;
  active.owner_home = owner_home;
  v1::Session& s = active.session;
  s.set_id(new_session_id(now / 1'000'000));
  s.set_kind(request.kind());
  s.set_status(v1::SESSION_STATUS_ACTIVE);
  s.set_owner_uid(caller_uid);
  s.mutable_root()->set_pid(pid);
  s.mutable_root()->set_start_time_ticks(process->start_time_ticks);
  s.set_command_line(enrich::mask_command_line(request.command_line()));
  s.set_started_at_unix_ns(now);
  s.set_live_process_count(1);
  active.processes[ProcessKey{.pid = pid, .ticks = process->start_time_ticks}] = false;
  sink_(s);
  v1::Session result = s;
  active_.emplace(index, std::move(active));
  return result;
}

std::optional<v1::Session> Registry::stop_session(std::string_view id) {
  const std::scoped_lock lock(mutex_);
  for (auto it = active_.begin(); it != active_.end(); ++it) {
    Active& active = it->second;
    if (active.session.id() != id) {
      continue;
    }
    // No further events: membership leaves the kernel first. Processes are
    // never signaled; live_process_count stays frozen at this value.
    kernel_.remove_session(it->first);
    emit_loss(active);
    finish(active, v1::SESSION_STATUS_STOPPED, clock_.now_unix_ns());
    v1::Session stopped = active.session;
    active_.erase(it);
    return stopped;
  }
  return std::nullopt;
}

v1::Event& Registry::begin_event(Active& active, v1::Event& event, std::uint64_t time_boot_ns,
                                 std::uint32_t pid, std::uint64_t start_ns, std::uint32_t tid) {
  event.set_session_id(active.session.id());
  event.set_time_unix_ns(static_cast<std::int64_t>(time_boot_ns) + clock_.boot_to_unix_ns);
  event.mutable_process()->set_pid(pid);
  event.mutable_process()->set_start_time_ticks(ticks(start_ns));
  event.set_tid(tid);
  return event;
}

void Registry::attach_alerts(Active& active, v1::Event& event) {
  if (rules_ == nullptr || event.has_loss()) {
    return;
  }
  const ProcessKey key{.pid = event.process().pid(), .ticks = event.process().start_time_ticks()};
  const auto context = active.contexts.find(key);
  const rules::Context ctx{
      .owner_home = active.owner_home,
      .executable = context == active.contexts.end() ? std::string_view()
                                                     : std::string_view(context->second.executable),
      .argv = context == active.contexts.end() ? std::string_view()
                                               : std::string_view(context->second.argv),
  };
  for (const rules::Rule* rule : rules_->match(event, ctx)) {
    v1::Alert* alert = event.add_alerts();
    alert->set_rule_id(rule->id);
    alert->set_description(rule->description);
    alert->set_severity(rule->severity);
    alert->set_session_id(event.session_id());
    alert->set_event_seq(event.seq());
    alert->set_time_unix_ns(event.time_unix_ns());
  }
  active.session.set_alert_count(active.session.alert_count() +
                                 static_cast<std::uint64_t>(event.alerts_size()));
}

void Registry::emit(Active& active, v1::Event event) {
  event.set_seq(active.next_seq++);
  active.session.set_event_count(event.seq());
  // Every event is evaluated before storage (REQ-ALERT-3).
  attach_alerts(active, event);
  sink_(std::move(event));
  sink_(active.session);
}

void Registry::emit_loss(Active& active) {
  const std::uint64_t total = kernel_.dropped(active.index);
  if (total <= active.reported_drops) {
    return;
  }
  const std::uint64_t delta = total - active.reported_drops;
  active.reported_drops = total;
  active.session.set_lost_event_count(active.session.lost_event_count() + delta);
  active.session.set_incomplete(true);
  v1::Event event;
  event.set_session_id(active.session.id());
  event.set_time_unix_ns(clock_.now_unix_ns());
  event.mutable_loss()->set_dropped(delta);
  emit(active, std::move(event));
}

void Registry::finish(Active& active, v1::SessionStatus status, std::int64_t ended_at_unix_ns) {
  active.session.set_status(status);
  active.session.set_ended_at_unix_ns(ended_at_unix_ns);
  if (status == v1::SESSION_STATUS_INTERRUPTED) {
    active.session.set_incomplete(true);
  }
  sink_(active.session);
}

void Registry::on_created(const at_process_created& record) {
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;  // session already ended or stopped
  }
  const ProcessKey key{.pid = record.header.tgid,
                       .ticks = ticks(record.header.process_start_time_ns)};
  if (!active->processes.emplace(key, false).second) {
    return;  // one ProcessCreated per process
  }
  active->session.set_live_process_count(active->session.live_process_count() + 1);
  v1::Event event;
  begin_event(*active, event, record.header.time_ns, record.header.tgid,
              record.header.process_start_time_ns, record.header.tid);
  v1::ProcessRef* parent = event.mutable_process_created()->mutable_parent();
  parent->set_pid(record.parent_tgid);
  parent->set_start_time_ticks(ticks(record.parent_start_time_ns));
  emit(*active, std::move(event));
}

void Registry::on_exec(const at_process_exec& record) {
  // /proc is read outside the lock; the process may already be gone.
  const std::string cwd = procfs_.cwd(record.header.tgid);
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  v1::Event event;
  begin_event(*active, event, record.header.time_ns, record.header.tgid,
              record.header.process_start_time_ns, record.header.tid);
  v1::ProcessExec* exec = event.mutable_process_exec();
  // path_len counts the final NUL.
  const std::uint32_t path_len = record.path_len > 0 ? record.path_len - 1 : 0;
  exec->set_path(enrich::escape_system_string(bounded(record.path, path_len, AT_PATH_MAX)));
  exec->set_path_truncated(record.path_truncated != 0);
  std::vector<std::string> argv =
      enrich::split_nul_separated(bounded(record.argv, record.argv_len, AT_ARGV_MAX));
  for (std::string& arg : argv) {
    arg = enrich::escape_system_string(arg);
  }
  enrich::mask_argv(argv);
  for (std::string& arg : argv) {
    exec->add_argv(std::move(arg));
  }
  exec->set_argv_truncated(record.argv_truncated != 0);
  exec->set_cwd(enrich::escape_system_string(cwd));
  ProcessContext& context = active->contexts[ProcessKey{
      .pid = record.header.tgid, .ticks = ticks(record.header.process_start_time_ns)}];
  context.executable = exec->path();
  context.argv.clear();
  for (const std::string& arg : exec->argv()) {
    if (!context.argv.empty()) {
      context.argv += ' ';
    }
    context.argv += arg;
  }
  emit(*active, std::move(event));
}

void Registry::on_file_open(const at_file_open& record) {
  // path_len counts the final NUL.
  const std::uint32_t path_len = record.path_len > 0 ? record.path_len - 1 : 0;
  std::string path(bounded(record.path, path_len, AT_PATH_MAX));
  const std::scoped_lock lock(mutex_);
  // The directory the probe read at a failed open's call, sent just before
  // this record by the same thread. Without it (unreadable, or relative to
  // another directory fd) the path stays relative: no guessed base (DEC-043).
  std::string cwd;
  if (auto it = pending_cwd_.find(record.header.tid); it != pending_cwd_.end()) {
    cwd = std::move(it->second);
    pending_cwd_.erase(it);
  }
  if (record.path_best_effort != 0 && !path.starts_with('/')) {
    path = absolute(std::move(path), AT_FDCWD_VALUE, cwd);
  }
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  v1::Event event;
  begin_event(*active, event, record.header.time_ns, record.header.tgid,
              record.header.process_start_time_ns, record.header.tid);
  v1::FileOpen* open = event.mutable_file_open();
  open->set_path(enrich::escape_system_string(path));
  open->set_flags(record.flags);
  open->set_result(record.result >= 0 ? 0 : record.result);
  open->set_fd(record.result >= 0 ? record.result : -1);
  open->set_path_truncated(record.path_truncated != 0);
  open->set_path_best_effort(record.path_best_effort != 0);
  if (record.result >= 0 && record.file != 0) {
    active->files[record.file] = OpenHandle{
        .process = ProcessKey{.pid = record.header.tgid,
                              .ticks = ticks(record.header.process_start_time_ns)},
        .tid = record.header.tid,
        .fd = record.result,
        .path = open->path(),
        .flags = record.flags,
        .regular = record.is_regular != 0,
        .read = {},
        .write = {},
    };
  }
  const std::string opened_path = open->path();
  emit(*active, std::move(event));
  // REQ-FILE-3 create: the open created the file, or an O_CREAT open failed.
  const bool created = record.result >= 0 && record.created != 0;
  const bool failed_create = record.result < 0 && (record.flags & O_CREAT) != 0;
  if (created || failed_create) {
    v1::Event change;
    begin_event(*active, change, record.header.time_ns, record.header.tgid,
                record.header.process_start_time_ns, record.header.tid);
    v1::FileChange* c = change.mutable_file_change();
    c->set_op(v1::FileChange::OP_CREATE);
    c->set_path(opened_path);
    c->set_result(created ? 0 : record.result);
    emit(*active, std::move(change));
  }
}

void Registry::on_cwd(const at_cwd& record) {
  std::string cwd;
  if (record.status == AT_CWD_OK) {
    cwd = std::string(bounded(record.cwd, record.len, sizeof(record.cwd)));
  } else {
    log_warn("file open: working directory not read (status " + std::to_string(record.status) +
             ", depth " + std::to_string(record.depth) + "); path kept relative");
  }
  const std::scoped_lock lock(mutex_);
  pending_cwd_[record.header.tid] = std::move(cwd);
}

void Registry::on_fd_close(const at_fd_close& record) {
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  const auto it = active->files.find(record.file);
  if (it != active->files.end() && it->second.fd == record.fd) {
    it->second.fd_closed = true;
  }
}

void Registry::on_file_change(const at_file_change& record) {
  const std::uint32_t pid = record.header.tgid;
  const std::uint32_t path_len = record.path_len > 0 ? record.path_len - 1 : 0;
  const std::uint32_t new_len = record.new_path_len > 0 ? record.new_path_len - 1 : 0;
  const std::string_view cwd = record.cwd_truncated != 0
                                   ? std::string_view()
                                   : bounded(record.cwd, record.cwd_len, sizeof(record.cwd));
  if (record.cwd_status > AT_CWD_OK) {
    log_warn("file change: working directory not read (status " +
             std::to_string(record.cwd_status) + ", depth " + std::to_string(record.cwd_depth) +
             "); path kept relative");
  }
  std::string path =
      absolute(std::string(bounded(record.path, path_len, AT_PATH_MAX)), record.dfd, cwd);
  std::string new_path = record.op == AT_CHANGE_RENAME
                             ? absolute(std::string(bounded(record.new_path, new_len, AT_PATH_MAX)),
                                        record.new_dfd, cwd)
                             : std::string();
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  if (record.fd >= 0) {
    // ftruncate: the path of the handle behind the descriptor, else from
    // /proc (best effort).
    if (auto it = active->files.find(record.file); record.file != 0 && it != active->files.end()) {
      path = it->second.path;
    }
    if (path.empty()) {
      path = procfs_.fd_path(pid, record.fd);
    }
  }
  v1::Event event;
  begin_event(*active, event, record.header.time_ns, pid, record.header.process_start_time_ns,
              record.header.tid);
  v1::FileChange* c = event.mutable_file_change();
  switch (record.op) {
    case AT_CHANGE_CREATE:
      c->set_op(v1::FileChange::OP_CREATE);
      break;
    case AT_CHANGE_UNLINK:
      c->set_op(v1::FileChange::OP_UNLINK);
      break;
    case AT_CHANGE_RENAME:
      c->set_op(v1::FileChange::OP_RENAME);
      break;
    case AT_CHANGE_TRUNCATE:
      c->set_op(v1::FileChange::OP_TRUNCATE);
      break;
    default:
      c->set_op(v1::FileChange::OP_UNSPECIFIED);
      break;
  }
  c->set_path(enrich::escape_system_string(path));
  c->set_new_path(enrich::escape_system_string(new_path));
  c->set_result(record.result);
  c->set_is_directory(record.is_directory != 0);
  emit(*active, std::move(event));
}

void Registry::emit_io(Active& active, const OpenHandle& handle, const at_io_counters& read,
                       const at_io_counters& write, bool final, std::int64_t time_unix_ns) {
  v1::Event event;
  event.set_session_id(active.session.id());
  event.set_time_unix_ns(time_unix_ns);
  event.mutable_process()->set_pid(handle.process.pid);
  event.mutable_process()->set_start_time_ticks(handle.process.ticks);
  event.set_tid(handle.tid);
  v1::FileIoSummary* io = event.mutable_file_io();
  io->set_path(handle.path);
  io->set_fd(handle.fd);
  for (const auto& [counters, out] :
       {std::pair{&read, io->mutable_read()}, std::pair{&write, io->mutable_write()}}) {
    out->set_calls(counters->calls);
    out->set_requested_bytes(counters->requested_bytes);
    out->set_actual_bytes(counters->actual_bytes);
    out->set_errors(counters->errors);
  }
  io->set_final(final);
  emit(active, std::move(event));
}

void Registry::emit_close(Active& active, std::uint64_t file, const at_open_file* last,
                          std::int64_t time_unix_ns) {
  const auto it = active.files.find(file);
  if (it == active.files.end()) {
    return;  // not opened in this session
  }
  const OpenHandle& handle = it->second;
  if (handle.regular) {
    // The summary at close (REQ-FILE-2): totals from the kernel if known,
    // otherwise the last reported ones.
    emit_io(active, handle, last != nullptr ? last->read : handle.read,
            last != nullptr ? last->write : handle.write, true, time_unix_ns);
  }
  v1::Event event;
  event.set_session_id(active.session.id());
  event.set_time_unix_ns(time_unix_ns);
  event.mutable_process()->set_pid(handle.process.pid);
  event.mutable_process()->set_start_time_ticks(handle.process.ticks);
  event.set_tid(handle.tid);
  event.mutable_file_close()->set_path(handle.path);
  event.mutable_file_close()->set_fd(handle.fd);
  active.files.erase(it);
  emit(active, std::move(event));
}

void Registry::on_file_close(const at_file_close& record) {
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  emit_close(*active, record.file, &record.state,
             static_cast<std::int64_t>(record.header.time_ns) + clock_.boot_to_unix_ns);
}

void Registry::report_io() {
  const auto kernel_files = kernel_.open_files();
  const std::scoped_lock lock(mutex_);
  const std::int64_t now = clock_.now_unix_ns();
  for (const auto& [file, state] : kernel_files) {
    Active* active = find_by_index(state.session_id);
    if (active == nullptr) {
      continue;
    }
    const auto it = active->files.find(file);
    if (it == active->files.end() || !it->second.regular) {
      continue;
    }
    OpenHandle& handle = it->second;
    if (state.read.calls == handle.read.calls && state.write.calls == handle.write.calls) {
      continue;
    }
    handle.read = state.read;
    handle.write = state.write;
    emit_io(*active, handle, state.read, state.write, false, now);
  }
}

std::optional<std::vector<v1::OpenFile>> Registry::list_open_files(std::string_view id) const {
  const std::scoped_lock lock(mutex_);
  for (const auto& [index, active] : active_) {
    if (active.session.id() != id) {
      continue;
    }
    std::vector<v1::OpenFile> files;
    for (const auto& [file, handle] : active.files) {
      if (handle.fd_closed) {
        continue;
      }
      v1::OpenFile& f = files.emplace_back();
      f.mutable_process()->set_pid(handle.process.pid);
      f.mutable_process()->set_start_time_ticks(handle.process.ticks);
      f.set_fd(handle.fd);
      f.set_path(handle.path);
      f.set_flags(handle.flags);
    }
    return files;
  }
  return std::nullopt;
}

void Registry::on_exit(const at_process_exit& record) {
  const std::scoped_lock lock(mutex_);
  Active* active = find_by_index(record.header.session_id);
  if (active == nullptr) {
    return;
  }
  v1::Event event;
  begin_event(*active, event, record.header.time_ns, record.header.tgid,
              record.header.process_start_time_ns, record.header.tid);
  // wait(2) status: low 7 bits = terminating signal, bits 8-15 = exit code.
  const std::uint32_t status = record.exit_status;
  const std::uint32_t signal = status & 0x7FU;
  if (signal != 0) {
    event.mutable_process_exit()->set_signal(static_cast<std::int32_t>(signal));
  } else {
    event.mutable_process_exit()->set_exit_code(static_cast<std::int32_t>((status >> 8U) & 0xFFU));
  }
  const ProcessKey key{.pid = record.header.tgid,
                       .ticks = ticks(record.header.process_start_time_ns)};
  const auto it = active->processes.find(key);
  if (it != active->processes.end() && !it->second) {
    it->second = true;
    active->session.set_live_process_count(active->session.live_process_count() - 1);
  }
  const std::int64_t ended_at = event.time_unix_ns();
  emit(*active, std::move(event));
  if (active->session.live_process_count() == 0) {
    // Ends when the root and every tracked descendant have exited
    // (REQ-SESS-4). Handles still open were closed by the exits; their last
    // close may still be in flight, so it is recorded now from the kernel's
    // table. Loss counted until now is recorded first.
    std::vector<std::uint64_t> open;
    for (const auto& [file, handle] : active->files) {
      open.push_back(file);
    }
    for (const std::uint64_t file : open) {
      const auto last = kernel_.take_open_file(file);
      emit_close(*active, file, last.has_value() ? &*last : nullptr, ended_at);
    }
    const std::uint32_t index = active->index;
    emit_loss(*active);
    kernel_.remove_session(index);
    finish(*active, v1::SESSION_STATUS_ENDED, ended_at);
    active_.erase(index);
  }
}

void Registry::check_losses() {
  const std::scoped_lock lock(mutex_);
  for (auto& [index, active] : active_) {
    emit_loss(active);
  }
}

void Registry::interrupt_all() {
  const std::scoped_lock lock(mutex_);
  accepting_ = false;
  const std::int64_t now = clock_.now_unix_ns();
  for (auto& [index, active] : active_) {
    kernel_.remove_session(index);
    emit_loss(active);
    finish(active, v1::SESSION_STATUS_INTERRUPTED, now);
  }
  active_.clear();
}

bool Registry::is_active(std::string_view id) const {
  const std::scoped_lock lock(mutex_);
  for (const auto& [index, active] : active_) {
    if (active.session.id() == id) {
      return true;
    }
  }
  return false;
}

std::uint32_t Registry::active_count_for(std::uint32_t uid) const {
  const std::scoped_lock lock(mutex_);
  std::uint32_t count = 0;
  for (const auto& [index, active] : active_) {
    if (uid == 0 || active.session.owner_uid() == uid) {
      ++count;
    }
  }
  return count;
}

bool Registry::accepting() const {
  const std::scoped_lock lock(mutex_);
  return accepting_;
}

std::size_t Registry::active_count() const {
  const std::scoped_lock lock(mutex_);
  return active_.size();
}

}  // namespace agenttrace::session
