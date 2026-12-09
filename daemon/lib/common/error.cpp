#include "common/error.h"

#include <string>
#include <system_error>
#include <utility>

namespace agenttrace {

std::string_view to_string(ErrorCategory category) noexcept {
  switch (category) {
    case ErrorCategory::io:
      return "io";
    case ErrorCategory::invalid_argument:
      return "invalid_argument";
    case ErrorCategory::bpf:
      return "bpf";
    case ErrorCategory::internal:
      return "internal";
  }
  return "unknown";
}

Error::Error(ErrorCategory category, std::string context, int errno_value)
    : category_(category), context_(std::move(context)), errno_value_(errno_value) {}

Error Error::from_errno(int errno_value, std::string context, ErrorCategory category) {
  const int positive = errno_value < 0 ? -errno_value : errno_value;
  return {category, std::move(context), positive};
}

std::string Error::to_string() const {
  if (errno_value_ == 0) {
    return context_;
  }
  // std::generic_category().message() gives the strerror() text without the
  // thread-safety problems of calling strerror() directly.
  return context_ + ": " + std::generic_category().message(errno_value_);
}

}  // namespace agenttrace
