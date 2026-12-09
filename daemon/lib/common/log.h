// Logging: one "agent-traced: <level>: <message>" line per call, on stderr.
// Never pass unmasked argv or other secrets to these functions.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace agenttrace {

enum class LogLevel : std::uint8_t {
  info,
  warn,
  error,
};

// Returns the full line, including the trailing newline.
[[nodiscard]] std::string format_log_line(LogLevel level, std::string_view message);

void log_info(std::string_view message);
void log_warn(std::string_view message);
void log_error(std::string_view message);

}  // namespace agenttrace
