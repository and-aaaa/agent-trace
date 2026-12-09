// Glob matching for event filters: `*` matches any run of characters except
// '/', `**` any run including '/', `?` one character except '/'; everything
// else matches itself. Matching is on the escaped API form of the string.
// (The leading `~` of rule globs is not part of filters.)
#pragma once

#include <string_view>

namespace agenttrace::store {

[[nodiscard]] bool glob_match(std::string_view pattern, std::string_view text);

}  // namespace agenttrace::store
