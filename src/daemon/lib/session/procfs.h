// ProcFs over a real /proc (the daemon's PID namespace).
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "session/registry.h"

namespace agenttrace::session {

// Field 22 (starttime) of a /proc/<pid>/stat line; nullopt if malformed.
// The command name (field 2) may contain spaces and parentheses, so fields
// are counted after the last ')'.
[[nodiscard]] std::optional<std::uint64_t> parse_stat_start_time(std::string_view stat);

// Real UID (first value of the "Uid:" line) of a /proc/<pid>/status text.
[[nodiscard]] std::optional<std::uint32_t> parse_status_real_uid(std::string_view status);

class SystemProcFs final : public ProcFs {
 public:
  explicit SystemProcFs(std::string root = "/proc") : root_(std::move(root)) {}
  [[nodiscard]] std::optional<Process> process(std::uint32_t pid) override;
  [[nodiscard]] std::string cwd(std::uint32_t pid) override;
  [[nodiscard]] std::string home(std::uint32_t uid) override;
  [[nodiscard]] std::string fd_path(std::uint32_t pid, std::int32_t fd) override;

 private:
  std::string root_;
};

}  // namespace agenttrace::session
