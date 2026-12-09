// Error type shared by every daemon library. Failures are returned as values
// (see expected.h); the daemon does not use exceptions for error handling.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace agenttrace {

enum class ErrorCategory : std::uint8_t {
  io,
  invalid_argument,
  bpf,
  internal,
};

[[nodiscard]] std::string_view to_string(ErrorCategory category) noexcept;

class Error {
 public:
  // errno_value is a positive errno, or 0 when the error has no errno.
  Error(ErrorCategory category, std::string context, int errno_value = 0);

  // Builds an error from an errno value. A negative value (the libbpf
  // convention, -errno) is normalized to its positive errno.
  [[nodiscard]] static Error from_errno(int errno_value, std::string context,
                                        ErrorCategory category = ErrorCategory::io);

  [[nodiscard]] ErrorCategory category() const noexcept { return category_; }
  [[nodiscard]] int errno_value() const noexcept { return errno_value_; }
  [[nodiscard]] const std::string& context() const noexcept { return context_; }

  // "<context>: <strerror(errno)>" when errno_value() != 0, else "<context>".
  [[nodiscard]] std::string to_string() const;

 private:
  ErrorCategory category_;
  std::string context_;
  int errno_value_;
};

}  // namespace agenttrace
