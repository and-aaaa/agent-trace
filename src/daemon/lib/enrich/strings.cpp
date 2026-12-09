#include "enrich/strings.h"

#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>

namespace agenttrace::enrich {
namespace {

// Length of the valid UTF-8 sequence starting at bytes[i], or 0 if invalid.
std::size_t utf8_sequence_length(std::string_view bytes, std::size_t i) {
  const auto byte = [&](std::size_t k) { return static_cast<std::uint8_t>(bytes[k]); };
  const std::uint8_t b0 = byte(i);
  const std::size_t remaining = bytes.size() - i;
  const auto continuation = [&](std::size_t k) { return (byte(i + k) & 0xC0U) == 0x80U; };
  if (b0 < 0x80U) {
    return 1;
  }
  if (b0 >= 0xC2U && b0 <= 0xDFU) {
    return remaining >= 2 && continuation(1) ? 2 : 0;
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU) {
    if (remaining < 3 || !continuation(1) || !continuation(2)) {
      return 0;
    }
    const std::uint8_t b1 = byte(i + 1);
    if ((b0 == 0xE0U && b1 < 0xA0U) || (b0 == 0xEDU && b1 > 0x9FU)) {
      return 0;  // overlong or UTF-16 surrogate
    }
    return 3;
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U) {
    if (remaining < 4 || !continuation(1) || !continuation(2) || !continuation(3)) {
      return 0;
    }
    const std::uint8_t b1 = byte(i + 1);
    if ((b0 == 0xF0U && b1 < 0x90U) || (b0 == 0xF4U && b1 > 0x8FU)) {
      return 0;  // overlong or above U+10FFFF
    }
    return 4;
  }
  return 0;
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

constexpr std::string_view kMask = "***";
constexpr std::array<std::string_view, 4> kSecretOptions = {"--password", "--token", "--api-key",
                                                            "--secret"};

bool ends_shell_word(char c) {
  return std::string_view(" \t\n;|&'\"").find(c) != std::string_view::npos;
}

// Option forms inside one argument, e.g. the script of `sh -c '... --token x'`:
// "--opt=value" and "--opt value" after a word boundary. The value runs to the
// next blank, quote, or shell separator.
void mask_embedded_options(std::string& arg) {
  for (const std::string_view option : kSecretOptions) {
    std::size_t pos = arg.find(option);
    while (pos != std::string::npos) {
      const std::size_t after = pos + option.size();
      const bool starts_word = pos == 0 || ends_shell_word(arg[pos - 1]);
      std::size_t value = std::string::npos;
      if (starts_word && after < arg.size() && arg[after] == '=') {
        value = after + 1;
      } else if (starts_word && after < arg.size() && (arg[after] == ' ' || arg[after] == '\t')) {
        value = after;
        while (value < arg.size() && (arg[value] == ' ' || arg[value] == '\t')) {
          ++value;
        }
      }
      if (value != std::string::npos && value < arg.size() && !ends_shell_word(arg[value])) {
        std::size_t end = value;
        while (end < arg.size() && !ends_shell_word(arg[end])) {
          ++end;
        }
        arg.replace(value, end - value, kMask);
        pos = arg.find(option, value + kMask.size());
      } else {
        pos = arg.find(option, after);
      }
    }
  }
}

void mask_authorization(std::string& arg) {
  constexpr std::string_view kHeader = "authorization:";
  for (std::size_t i = 0; i + kHeader.size() <= arg.size(); ++i) {
    if (!equals_ignore_case(std::string_view(arg).substr(i, kHeader.size()), kHeader)) {
      continue;
    }
    std::size_t value = i + kHeader.size();
    while (value < arg.size() && (arg[value] == ' ' || arg[value] == '\t')) {
      ++value;
    }
    if (value < arg.size()) {
      arg.replace(value, std::string::npos, kMask);
    }
    return;
  }
}

bool is_key_char(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

void mask_aws_access_keys(std::string& arg) {
  constexpr std::size_t kKeyLength = 20;
  std::size_t i = 0;
  while (i + kKeyLength <= arg.size()) {
    const std::string_view prefix = std::string_view(arg).substr(i, 4);
    const bool at_boundary = i == 0 || !is_key_char(arg[i - 1]);
    bool match = at_boundary && (prefix == "AKIA" || prefix == "ASIA");
    for (std::size_t k = 4; match && k < kKeyLength; ++k) {
      match = is_key_char(arg[i + k]);
    }
    if (match && (i + kKeyLength == arg.size() || !is_key_char(arg[i + kKeyLength]))) {
      arg.replace(i, kKeyLength, kMask);
      i += kMask.size();
    } else {
      ++i;
    }
  }
}

bool is_safe_shell_char(char c) {
  return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
         std::string_view("@%+=:,./-_").find(c) != std::string_view::npos;
}

}  // namespace

std::string escape_system_string(std::string_view bytes) {
  static constexpr std::string_view kHex = "0123456789ABCDEF";
  std::string out;
  out.reserve(bytes.size());
  std::size_t i = 0;
  while (i < bytes.size()) {
    if (bytes[i] == '\\') {
      out += "\\\\";
      ++i;
      continue;
    }
    const std::size_t length = utf8_sequence_length(bytes, i);
    if (length == 0) {
      const auto b = static_cast<std::uint8_t>(bytes[i]);
      out += "\\x";
      out += kHex[b >> 4U];
      out += kHex[b & 0x0FU];
      ++i;
      continue;
    }
    out.append(bytes.substr(i, length));
    i += length;
  }
  return out;
}

std::vector<std::string> split_nul_separated(std::string_view area) {
  std::vector<std::string> args;
  std::size_t start = 0;
  while (start < area.size()) {
    std::size_t end = area.find('\0', start);
    if (end == std::string_view::npos) {
      end = area.size();
    }
    args.emplace_back(area.substr(start, end - start));
    start = end + 1;
  }
  return args;
}

void mask_argv(std::vector<std::string>& argv) {
  for (std::size_t i = 0; i < argv.size(); ++i) {
    std::string& arg = argv[i];
    for (const std::string_view option : kSecretOptions) {
      if (arg == option) {
        if (i + 1 < argv.size()) {
          argv[i + 1] = kMask;
          ++i;
        }
        break;
      }
      if (arg.size() > option.size() && arg.starts_with(option) && arg[option.size()] == '=') {
        arg.replace(option.size() + 1, std::string::npos, kMask);
        break;
      }
    }
    if (i < argv.size()) {
      mask_embedded_options(argv[i]);
      mask_authorization(argv[i]);
      mask_aws_access_keys(argv[i]);
    }
  }
}

std::vector<std::string> shell_split(std::string_view line) {
  std::vector<std::string> words;
  std::string word;
  bool in_word = false;
  std::size_t i = 0;
  while (i < line.size()) {
    const char c = line[i];
    if (c == ' ' || c == '\t' || c == '\n') {
      if (in_word) {
        words.push_back(word);
        word.clear();
        in_word = false;
      }
      ++i;
      continue;
    }
    in_word = true;
    if (c == '\'') {
      const std::size_t end = line.find('\'', i + 1);
      const std::size_t stop = end == std::string_view::npos ? line.size() : end;
      word.append(line.substr(i + 1, stop - i - 1));
      i = end == std::string_view::npos ? line.size() : end + 1;
    } else if (c == '"') {
      ++i;
      while (i < line.size() && line[i] != '"') {
        if (line[i] == '\\' && i + 1 < line.size() &&
            std::string_view("\"\\$`").find(line[i + 1]) != std::string_view::npos) {
          ++i;
        }
        word += line[i];
        ++i;
      }
      ++i;  // closing quote (or past the end)
    } else if (c == '\\' && i + 1 < line.size()) {
      word += line[i + 1];
      i += 2;
    } else {
      word += c;
      ++i;
    }
  }
  if (in_word) {
    words.push_back(word);
  }
  return words;
}

std::string shell_join(const std::vector<std::string>& words) {
  std::string out;
  for (const std::string& word : words) {
    if (!out.empty()) {
      out += ' ';
    }
    bool safe = !word.empty();
    for (const char c : word) {
      safe = safe && is_safe_shell_char(c);
    }
    if (safe) {
      out += word;
      continue;
    }
    out += '\'';
    for (const char c : word) {
      if (c == '\'') {
        out += "'\"'\"'";
      } else {
        out += c;
      }
    }
    out += '\'';
  }
  return out;
}

std::string mask_command_line(std::string_view line) {
  std::vector<std::string> words = shell_split(line);
  mask_argv(words);
  return shell_join(words);
}

}  // namespace agenttrace::enrich
