// Session registry (daemon.md "User space components: session"): session
// lifecycle (ACTIVE -> ENDED | STOPPED | INTERRUPTED), the process table keyed
// by (pid, start time), live-process counts for session end, per-session seq,
// and per-session loss. Kernel records come in decoded; every resulting event
// and session state goes to the sink (the writer queue) in order.
#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "agenttrace/v1/daemon.pb.h"
#include "common/expected.h"
#include "kernel_abi/kernel_events.h"
#include "rules/rules.h"
#include "store/store.h"

namespace agenttrace::session {

namespace v1 = ::agenttrace::v1;

// Contract error reasons (CON-daemon-api "Error contract"), plus two values
// without a contract reason: unimplemented (a request this build does not
// support yet) and internal.
enum class Reason : std::uint8_t {
  not_owner,
  process_not_found,
  process_identity_mismatch,
  process_in_session,
  session_not_found,
  tracing_unavailable,
  slow_consumer,
  invalid_argument,
  unimplemented,
  internal,
};

struct ApiError {
  Reason reason;
  std::string message;
  std::vector<std::pair<std::string, std::string>> metadata;
};

template <typename T>
using ApiResult = std::expected<T, ApiError>;

// Kernel side of membership and loss (the process probe; a fake in tests).
class Kernel {
 public:
  virtual ~Kernel() = default;
  [[nodiscard]] virtual Expected<void> add_member(std::uint32_t tgid,
                                                  std::uint32_t session_index) = 0;
  [[nodiscard]] virtual std::optional<std::uint32_t> member_session(std::uint32_t tgid) = 0;
  virtual void remove_session(std::uint32_t session_index) = 0;
  [[nodiscard]] virtual std::uint64_t dropped(std::uint32_t session_index) = 0;
  // Open handles tracked by the kernel (struct file address -> state), for
  // periodic I/O summaries.
  [[nodiscard]] virtual std::vector<std::pair<std::uint64_t, at_open_file>> open_files() {
    return {};
  }
  // Removes a handle from the kernel's table and returns its last state.
  [[nodiscard]] virtual std::optional<at_open_file> take_open_file(std::uint64_t /*file*/) {
    return std::nullopt;
  }
};

// /proc reads in the daemon's PID namespace (a fake in tests).
class ProcFs {
 public:
  struct Process {
    std::uint32_t real_uid = 0;
    std::uint64_t start_time_ticks = 0;
  };
  virtual ~ProcFs() = default;
  [[nodiscard]] virtual std::optional<Process> process(std::uint32_t pid) = 0;
  // Working directory as raw bytes; empty if it cannot be read.
  [[nodiscard]] virtual std::string cwd(std::uint32_t pid) = 0;
  // Home directory of a user (passwd), empty if unknown. For rule globs `~`.
  [[nodiscard]] virtual std::string home(std::uint32_t /*uid*/) { return {}; }
  // Target of /proc/<pid>/fd/<fd>, empty if unknown.
  [[nodiscard]] virtual std::string fd_path(std::uint32_t /*pid*/, std::int32_t /*fd*/) {
    return {};
  }
};

struct Clock {
  std::int64_t boot_to_unix_ns = 0;        // CLOCK_REALTIME - CLOCK_BOOTTIME
  std::uint64_t ns_per_tick = 10'000'000;  // 1e9 / sysconf(_SC_CLK_TCK)
  std::function<std::int64_t()> now_unix_ns;
};

// UUIDv7 (time-ordered) in the canonical 8-4-4-4-12 lowercase form.
[[nodiscard]] std::string new_session_id(std::int64_t unix_ms);
[[nodiscard]] bool is_valid_session_id(std::string_view id) noexcept;

class Registry {
 public:
  using Sink = std::function<void(store::WriteItem)>;

  // rules may be null (no rule file: alerts disabled).
  Registry(Kernel& kernel, ProcFs& procfs, Clock clock, Sink sink,
           const rules::RuleSet* rules = nullptr);

  // API side (gRPC threads). caller_uid comes from SO_PEERCRED.
  [[nodiscard]] ApiResult<v1::Session> start_session(std::uint32_t caller_uid,
                                                     const v1::StartSessionRequest& request);
  // nullopt if the session is not active here (ended, unknown): the caller
  // then answers from the store.
  [[nodiscard]] std::optional<v1::Session> stop_session(std::string_view id);

  // Kernel side (poll thread).
  void on_created(const at_process_created& record);
  void on_exec(const at_process_exec& record);
  void on_exit(const at_process_exit& record);
  void on_file_open(const at_file_open& record);
  void on_file_close(const at_file_close& record);
  void on_file_change(const at_file_change& record);
  // The working directory of the thread's next failed open (AT_EVENT_CWD).
  void on_cwd(const at_cwd& record);
  // The opener closed the handle's fd: no longer listed in Open Files, even if
  // a memory mapping keeps the handle open until its last close.
  void on_fd_close(const at_fd_close& record);
  // Emits a non-final FileIoSummary for each open regular-file handle whose
  // counters changed since the last summary (call at least every 2 s).
  void report_io();
  void check_losses();

  // Open files of an active session; nullopt if the session is not active.
  [[nodiscard]] std::optional<std::vector<v1::OpenFile>> list_open_files(std::string_view id) const;

  // Shutdown: refuse new sessions and mark the active ones INTERRUPTED.
  void interrupt_all();

  [[nodiscard]] bool is_active(std::string_view id) const;
  [[nodiscard]] std::size_t active_count() const;
  // ACTIVE sessions owned by uid (all for uid 0).
  [[nodiscard]] std::uint32_t active_count_for(std::uint32_t uid) const;
  [[nodiscard]] bool accepting() const;
  [[nodiscard]] const Clock& clock() const noexcept { return clock_; }

 private:
  struct ProcessKey {
    std::uint32_t pid;
    std::uint64_t ticks;
    auto operator<=>(const ProcessKey&) const = default;
  };
  struct ProcessContext {
    std::string executable;  // last exec path
    std::string argv;        // masked arguments of the last exec, joined with ' '
  };
  struct OpenHandle {
    ProcessKey process;
    std::uint32_t tid = 0;
    std::int32_t fd = -1;
    std::string path;
    std::uint32_t flags = 0;
    bool regular = false;
    bool fd_closed = false;  // listed in Open Files only while false
    at_io_counters read{};   // last reported totals
    at_io_counters write{};
  };
  struct Active {
    v1::Session session;
    std::uint32_t index = 0;
    std::uint64_t next_seq = 1;
    std::uint64_t reported_drops = 0;
    std::string owner_home;
    std::map<ProcessKey, bool> processes;  // value: exited
    std::map<ProcessKey, ProcessContext> contexts;
    std::map<std::uint64_t, OpenHandle> files;  // by struct file address
  };

  [[nodiscard]] std::uint64_t ticks(std::uint64_t boot_ns) const noexcept;
  [[nodiscard]] Active* find_by_index(std::uint32_t index);
  v1::Event& begin_event(Active& active, v1::Event& event, std::uint64_t time_boot_ns,
                         std::uint32_t pid, std::uint64_t start_ns, std::uint32_t tid);
  void emit(Active& active, v1::Event event);
  void emit_loss(Active& active);
  void finish(Active& active, v1::SessionStatus status, std::int64_t ended_at_unix_ns);
  void emit_io(Active& active, const OpenHandle& handle, const at_io_counters& read,
               const at_io_counters& write, bool final, std::int64_t time_unix_ns);
  void emit_close(Active& active, std::uint64_t file, const at_open_file* last,
                  std::int64_t time_unix_ns);
  void attach_alerts(Active& active, v1::Event& event);

  Kernel& kernel_;
  ProcFs& procfs_;
  Clock clock_;
  Sink sink_;
  const rules::RuleSet* rules_;
  mutable std::mutex mutex_;
  bool accepting_ = true;
  std::uint32_t next_index_ = 1;
  std::unordered_map<std::uint32_t, Active> active_;  // by kernel index
  // From on_cwd, consumed by the same thread's next file open: the
  // directory, empty if the probe could not read it.
  std::unordered_map<std::uint32_t, std::string> pending_cwd_;  // by tid
};

}  // namespace agenttrace::session
