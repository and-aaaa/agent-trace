#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "common/expected.h"

namespace agenttrace::store {

// REQ-STORE-2: sessions that ended more than retention_days ago are deleted;
// 0 keeps everything. Read from the daemon config file (TOML).
inline constexpr std::int64_t kDefaultRetentionDays = 30;

// The retention_days value of a config file's text. A missing key gives the
// default; any other key is ignored (not used by this build). A value that is
// not a non-negative integer is an error with source:line.
[[nodiscard]] Expected<std::int64_t> parse_retention_days(std::string_view text,
                                                          std::string_view source);

// The config file at path; a missing file gives the default.
[[nodiscard]] Expected<std::int64_t> load_retention_days(const std::string& path);

// Sessions that ended before this time are deleted (now - days).
[[nodiscard]] constexpr std::int64_t retention_cutoff(std::int64_t now_unix_ns,
                                                      std::int64_t days) noexcept {
  return now_unix_ns - days * 86'400LL * 1'000'000'000LL;
}

}  // namespace agenttrace::store
