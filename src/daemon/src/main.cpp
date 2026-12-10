// agent-traced: loads the probes, records traced sessions in SQLite, and
// serves CON-daemon-api on a Unix socket until SIGINT or SIGTERM. Exit codes
// follow CON-daemon-api "Daemon process interface": 0 ok, 1 startup failure,
// 2 bad usage, 3 already running.
#include <grpcpp/grpcpp.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>

#include "agent_traced_version.h"
#include "api/service.h"
#include "common/log.h"
#include "probes/exec_count_probe.h"
#include "probes/process_probe.h"
#include "rules/rules.h"
#include "session/procfs.h"
#include "session/registry.h"
#include "store/retention.h"
#include "store/store.h"
#include "store/writer.h"

namespace {

constexpr int kExitOk = 0;
constexpr int kExitFailure = 1;
constexpr int kExitUsage = 2;
constexpr int kExitAlreadyRunning = 3;

constexpr std::string_view kDefaultSocket = "/run/agent-trace/agent-trace.sock";
constexpr std::string_view kDefaultDatabase = "/var/lib/agent-trace/agent-trace.db";
constexpr std::string_view kDefaultRules = "/etc/agent-trace/rules.toml";
constexpr std::string_view kDefaultConfig = "/etc/agent-trace/config.toml";
constexpr std::string_view kUsage =
    "usage: agent-traced [--version] [--socket <path>] [--db <path>] [--rules <path>] "
    "[--config <path>]";

struct Options {
  bool version = false;
  std::string socket_path{kDefaultSocket};
  std::string db_path{kDefaultDatabase};
  std::string rules_path{kDefaultRules};
  std::string config_path{kDefaultConfig};
};

std::optional<Options> parse_options(std::span<char*> args) {
  Options options;
  for (std::size_t i = 1; i < args.size(); ++i) {
    const std::string_view arg(args[i]);
    if (arg == "--version" && args.size() == 2) {
      options.version = true;
    } else if (arg == "--config" && i + 1 < args.size()) {
      options.config_path = args[++i];
    } else if ((arg == "--socket" || arg == "--db" || arg == "--rules") && i + 1 < args.size()) {
      (arg == "--socket" ? options.socket_path
                         : (arg == "--db" ? options.db_path : options.rules_path)) = args[++i];
    } else {
      agenttrace::log_error("unknown argument '" + std::string(arg) + "'; " + std::string(kUsage));
      return std::nullopt;
    }
  }
  return options;
}

int print_version() {
  std::string line = "agent-traced ";
  line += agenttrace::kVersion;
  line += '\n';
  return std::fputs(line.c_str(), stdout) < 0 ? kExitFailure : kExitOk;
}

std::int64_t clock_ns(clockid_t id) {
  timespec ts{};
  clock_gettime(id, &ts);
  return (static_cast<std::int64_t>(ts.tv_sec) * 1'000'000'000) + ts.tv_nsec;
}

// PID of a running agent-traced recorded in the PID file, if any.
std::optional<pid_t> running_daemon(const std::filesystem::path& pid_file) {
  std::ifstream in(pid_file);
  long pid = 0;
  if (!(in >> pid) || pid <= 0 || pid == getpid()) {
    return std::nullopt;
  }
  std::ifstream comm("/proc/" + std::to_string(pid) + "/comm");
  std::string name;
  if (comm >> name && name == "agent-traced") {
    return static_cast<pid_t>(pid);
  }
  return std::nullopt;
}

bool make_directory(const std::filesystem::path& dir, std::filesystem::perms perms) {
  std::error_code ec;
  if (!std::filesystem::exists(dir, ec)) {
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      agenttrace::log_error("cannot create " + dir.string() + ": " + ec.message());
      return false;
    }
    std::filesystem::permissions(dir, perms, ec);
  }
  return true;
}

int run_daemon(const Options& options) {
  // Block the stop signals first so only sigwait() below consumes them (also
  // in every thread started later).
  sigset_t stop_signals;
  if (sigemptyset(&stop_signals) != 0 || sigaddset(&stop_signals, SIGINT) != 0 ||
      sigaddset(&stop_signals, SIGTERM) != 0 ||
      pthread_sigmask(SIG_BLOCK, &stop_signals, nullptr) != 0) {
    agenttrace::log_error("cannot block SIGINT and SIGTERM");
    return kExitFailure;
  }
  umask(077);  // the database and its WAL files: 0600; the socket is set to 0666
  const std::int64_t started_at = clock_ns(CLOCK_REALTIME);

  const std::filesystem::path socket_path(options.socket_path);
  const std::filesystem::path run_dir = socket_path.parent_path();
  const std::filesystem::path pid_file = run_dir / "agent-traced.pid";
  if (const auto other = running_daemon(pid_file); other.has_value()) {
    agenttrace::log_error("already running (PID " + std::to_string(*other) + ")");
    return kExitAlreadyRunning;
  }

  // Rules (REQ-ALERT-1/2, DECISION.md DEC-031): an invalid file stops the
  // start with file, line, and reason; a missing file only disables alerts.
  std::optional<agenttrace::rules::RuleSet> rules;
  {
    std::error_code ec;
    if (std::filesystem::exists(options.rules_path, ec)) {
      auto loaded = agenttrace::rules::RuleSet::load(options.rules_path);
      if (!loaded) {
        agenttrace::log_error("invalid rules: " + loaded.error().to_string());
        return kExitFailure;
      }
      rules = std::move(*loaded);
      agenttrace::log_info(std::to_string(rules->rules().size()) + " rule(s) loaded from " +
                           options.rules_path);
    } else {
      agenttrace::log_warn("rules file " + options.rules_path +
                           " not found; risk alerts are disabled (events are still recorded)");
    }
  }

  // Retention (REQ-STORE-2, DECISION.md DEC-046): an invalid config stops the
  // start; a missing file means the default.
  const auto retention_days = agenttrace::store::load_retention_days(options.config_path);
  if (!retention_days) {
    agenttrace::log_error("invalid config: " + retention_days.error().to_string());
    return kExitFailure;
  }
  agenttrace::log_info(*retention_days == 0
                           ? "retention: keep all sessions"
                           : "retention: " + std::to_string(*retention_days) + " day(s)");

  agenttrace::probes::set_libbpf_logging(false);
  auto probe = agenttrace::probes::ProcessProbe::load_and_attach();
  if (!probe) {
    agenttrace::log_error(probe.error().to_string());
    return kExitFailure;
  }

  using std::filesystem::perms;
  const std::filesystem::path db_path(options.db_path);
  if (!make_directory(db_path.parent_path(), perms::owner_all) ||
      !make_directory(run_dir, perms::owner_all | perms::group_read | perms::group_exec |
                                   perms::others_read | perms::others_exec)) {
    return kExitFailure;
  }
  auto store = agenttrace::store::Store::open(options.db_path);
  if (!store) {
    agenttrace::log_error(store.error().to_string());
    return kExitFailure;
  }
  if (auto interrupted = (*store)->interrupt_active(clock_ns(CLOCK_REALTIME)); !interrupted) {
    agenttrace::log_error(interrupted.error().to_string());
    return kExitFailure;
  } else if (*interrupted > 0) {
    agenttrace::log_info(std::to_string(*interrupted) +
                         " session(s) left active by a previous run marked interrupted");
  }

  const auto apply_retention = [&] {
    if (*retention_days == 0) {
      return;
    }
    const auto deleted = (*store)->delete_ended_before(
        agenttrace::store::retention_cutoff(clock_ns(CLOCK_REALTIME), *retention_days));
    if (!deleted) {
      agenttrace::log_error("retention: " + deleted.error().to_string());
    } else {
      agenttrace::log_info("retention: deleted " + std::to_string(*deleted) +
                           " session(s) ended more than " + std::to_string(*retention_days) +
                           " day(s) ago");
    }
  };
  apply_retention();

  agenttrace::store::Writer writer(**store);
  agenttrace::session::SystemProcFs procfs;
  agenttrace::session::Clock clock{
      .boot_to_unix_ns = clock_ns(CLOCK_REALTIME) - clock_ns(CLOCK_BOOTTIME),
      .ns_per_tick = 1'000'000'000ULL / static_cast<std::uint64_t>(sysconf(_SC_CLK_TCK)),
      .now_unix_ns = [] { return clock_ns(CLOCK_REALTIME); },
  };
  agenttrace::session::Registry registry(
      **probe, procfs, clock,
      [&writer](agenttrace::store::WriteItem item) { writer.push(std::move(item)); },
      rules.has_value() ? &*rules : nullptr);

  std::atomic<bool> stop_polling{false};
  std::thread poller([&] {
    const agenttrace::probes::ProcessProbe::Handlers handlers{
        .created = [&](const at_process_created& r) { registry.on_created(r); },
        .exec = [&](const at_process_exec& r) { registry.on_exec(r); },
        .exit = [&](const at_process_exit& r) { registry.on_exit(r); },
        .file_open = [&](const at_file_open& r) { registry.on_file_open(r); },
        .file_close = [&](const at_file_close& r) { registry.on_file_close(r); },
        .file_change = [&](const at_file_change& r) { registry.on_file_change(r); },
        .cwd = [&](const at_cwd& r) { registry.on_cwd(r); },
        .fd_close = [&](const at_fd_close& r) { registry.on_fd_close(r); },
    };
    constexpr std::chrono::seconds kLossInterval(2);
    constexpr std::chrono::seconds kIoInterval(1);        // REQ-FILE-2: at least every 2 s
    constexpr std::chrono::hours kRetentionInterval(24);  // REQ-STORE-2: once a day
    auto next_retention = std::chrono::steady_clock::now() + kRetentionInterval;
    auto next_loss_check = std::chrono::steady_clock::now() + kLossInterval;
    auto next_io_report = std::chrono::steady_clock::now() + kIoInterval;
    while (!stop_polling) {
      if (auto polled = (*probe)->poll(handlers, 100); !polled) {
        agenttrace::log_error(polled.error().to_string());
      }
      if (std::chrono::steady_clock::now() >= next_loss_check) {
        registry.check_losses();
        next_loss_check += kLossInterval;
      }
      if (std::chrono::steady_clock::now() >= next_retention) {
        apply_retention();
        next_retention += kRetentionInterval;
      }
      if (std::chrono::steady_clock::now() >= next_io_report) {
        registry.report_io();
        next_io_report += kIoInterval;
      }
    }
  });

  agenttrace::api::PeerTable peers;
  agenttrace::api::DaemonService service(registry, **store, writer, peers,
                                         std::string(agenttrace::kVersion), started_at);
  grpc::ServerBuilder builder;
  builder.RegisterService(&service);
  std::unique_ptr<grpc::Server> server = builder.BuildAndStart();
  auto listener =
      server ? agenttrace::api::Listener::start(options.socket_path, *server, peers)
             : agenttrace::Expected<std::unique_ptr<agenttrace::api::Listener>>(
                   agenttrace::Unexpected(agenttrace::Error(agenttrace::ErrorCategory::internal,
                                                            "cannot start the gRPC server")));
  int exit_code = kExitOk;
  if (!listener) {
    agenttrace::log_error(listener.error().to_string());
    exit_code = kExitFailure;
  } else {
    std::ofstream(pid_file) << getpid() << '\n';
    agenttrace::log_info("probes attached; listening on " + options.socket_path);
    int signal_number = 0;
    if (sigwait(&stop_signals, &signal_number) != 0) {
      agenttrace::log_error("sigwait failed");
      exit_code = kExitFailure;
    } else {
      agenttrace::log_info(signal_number == SIGINT ? "SIGINT received, exiting"
                                                   : "SIGTERM received, exiting");
    }
    (*listener)->stop();  // removes the socket
  }

  // Shutdown: no new calls, end streams, mark active sessions INTERRUPTED,
  // flush, remove the PID file.
  service.stop_streams();
  if (server) {
    server->Shutdown(std::chrono::system_clock::now() + std::chrono::seconds(2));
  }
  registry.interrupt_all();
  stop_polling = true;
  poller.join();
  if (!writer.flush()) {
    exit_code = kExitFailure;
  }
  writer.stop();
  std::error_code ec;
  if (listener) {
    std::filesystem::remove(pid_file, ec);
  }
  return exit_code;  // ~ProcessProbe detaches the programs.
}

}  // namespace

int main(int argc, char** argv) {
  const std::span<char*> args(argv, static_cast<std::size_t>(argc));
  const auto options = parse_options(args);
  if (!options.has_value()) {
    return kExitUsage;
  }
  if (options->version) {
    return print_version();
  }
  return run_daemon(*options);
}
