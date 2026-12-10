#include "store/retention.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <toml++/toml.hpp>

#include "common/error.h"

namespace agenttrace::store {

Expected<std::int64_t> parse_retention_days(std::string_view text, std::string_view source) {
  const std::string name(source);
  toml::table root;
  try {
    root = toml::parse(text, name);
  } catch (const toml::parse_error& error) {
    return Unexpected(Error(ErrorCategory::invalid_argument,
                            name + ":" + std::to_string(error.source().begin.line) + ": " +
                                std::string(error.description())));
  }
  const toml::node* node = root.get("retention_days");
  if (node == nullptr) {
    return kDefaultRetentionDays;
  }
  const std::optional<std::int64_t> days = node->value_exact<std::int64_t>();
  if (!days.has_value() || *days < 0) {
    return Unexpected(Error(ErrorCategory::invalid_argument,
                            name + ":" + std::to_string(node->source().begin.line) +
                                ": retention_days must be a whole number of days, 0 or more"));
  }
  return *days;
}

Expected<std::int64_t> load_retention_days(const std::string& path) {
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) {
    return kDefaultRetentionDays;
  }
  std::ifstream in(path);
  if (!in) {
    return Unexpected(Error(ErrorCategory::io, "cannot read " + path));
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  return parse_retention_days(buffer.str(), path);
}

}  // namespace agenttrace::store
