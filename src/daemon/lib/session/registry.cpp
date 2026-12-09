#include "session/registry.h"

#include <sys/random.h>

#include <array>
#include <cstddef>
#include <string_view>

#include "enrich/strings.h"

namespace agenttrace::session {
namespace {

ApiError make_error(Reason reason, std::string message) {
  return ApiError{.reason = reason, .message = std::move(message), .metadata = {}};
}

std::string_view bounded(const char* data, std::uint32_t length, std::size_t capacity) {
  return {data, length < capacity ? length : capacity};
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

Registry::Registry(Kernel& kernel, ProcFs& procfs, Clock clock, Sink sink)
    : kernel_(kernel), procfs_(procfs), clock_(std::move(clock)), sink_(std::move(sink)) {}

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
  const std::uint32_t index = next_index_++;
  if (auto added = kernel_.add_member(pid, index); !added) {
    return std::unexpected(
        make_error(Reason::tracing_unavailable,
                   "cannot register the process in the kernel: " + added.error().to_string()));
  }
  Active active;
  active.index = index;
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

void Registry::emit(Active& active, v1::Event event) {
  event.set_seq(active.next_seq++);
  active.session.set_event_count(event.seq());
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
  emit(*active, std::move(event));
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
    // (REQ-SESS-4). Loss counted until now is recorded first.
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
