#include "common/log.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace agenttrace {
namespace {

std::string_view level_name(LogLevel level) noexcept {
  switch (level) {
    case LogLevel::info:
      return "info";
    case LogLevel::warn:
      return "warn";
    case LogLevel::error:
      return "error";
  }
  return "unknown";
}

void write_line(LogLevel level, std::string_view message) {
  const std::string line = format_log_line(level, message);
  // One fwrite per line so lines from different threads do not interleave.
  if (std::fwrite(line.data(), 1, line.size(), stderr) != line.size()) {
    return;  // Nothing useful can be done when stderr itself fails.
  }
}

}  // namespace

std::string format_log_line(LogLevel level, std::string_view message) {
  std::string line = "agent-traced: ";
  line += level_name(level);
  line += ": ";
  line += message;
  line += '\n';
  return line;
}

void log_info(std::string_view message) { write_line(LogLevel::info, message); }
void log_warn(std::string_view message) { write_line(LogLevel::warn, message); }
void log_error(std::string_view message) { write_line(LogLevel::error, message); }

}  // namespace agenttrace
