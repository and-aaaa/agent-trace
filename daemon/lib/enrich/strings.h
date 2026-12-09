// System strings for the API: UTF-8 escaping, argv splitting, argv masking.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace agenttrace::enrich {

// Contract string rule: each byte that is not part of valid UTF-8 becomes
// \xHH (uppercase hex) and a backslash becomes \\; everything else is kept.
[[nodiscard]] std::string escape_system_string(std::string_view bytes);

// Splits the NUL-separated argument area of a process. A missing final NUL
// (truncated area) still yields the last, partial argument.
[[nodiscard]] std::vector<std::string> split_nul_separated(std::string_view area);

// REQ-STORE-3 built-in patterns, replacing secret values with "***":
//   - the value after "Authorization:" inside an argument (any case),
//   - --password, --token, --api-key, --secret as "--opt=value" or
//     "--opt value" (the next argument),
//   - AWS access key IDs (AKIA/ASIA + 16 uppercase letters or digits).
void mask_argv(std::vector<std::string>& argv);

// Splits a shell-quoted command line (single quotes, double quotes with
// backslash escapes, backslash escapes outside quotes). Unbalanced quotes end
// the last word at the end of input.
[[nodiscard]] std::vector<std::string> shell_split(std::string_view line);

// Joins words, quoting with single quotes only those that need it.
[[nodiscard]] std::string shell_join(const std::vector<std::string>& words);

// Masks a shell-quoted command line: split, mask_argv, join.
[[nodiscard]] std::string mask_command_line(std::string_view line);

}  // namespace agenttrace::enrich
