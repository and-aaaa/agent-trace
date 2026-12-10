#include "session/procfs.h"

#include <pwd.h>
#include <unistd.h>

#include <array>
#include <charconv>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace agenttrace::session {
namespace {

std::optional<std::string> read_file(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return std::nullopt;
  }
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

template <typename T>
std::optional<T> parse_number(std::string_view text) {
  T value{};
  const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), value);
  if (ec != std::errc() || end == text.data()) {
    return std::nullopt;
  }
  return value;
}

}  // namespace

std::optional<std::uint64_t> parse_stat_start_time(std::string_view stat) {
  const std::size_t close = stat.rfind(')');
  if (close == std::string_view::npos) {
    return std::nullopt;
  }
  // After ") " comes field 3 (state); field 22 is the 20th field from there.
  std::size_t pos = close + 1;
  constexpr int kFieldsToSkip = 19;
  for (int field = 0; field < kFieldsToSkip; ++field) {
    pos = stat.find(' ', pos + 1);
    if (pos == std::string_view::npos) {
      return std::nullopt;
    }
  }
  const std::size_t start = pos + 1;
  const std::size_t end = stat.find(' ', start);
  return parse_number<std::uint64_t>(
      stat.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
}

std::optional<std::uint32_t> parse_status_real_uid(std::string_view status) {
  constexpr std::string_view kKey = "\nUid:";
  std::size_t pos = status.starts_with("Uid:") ? 0 : status.find(kKey);
  if (pos == std::string_view::npos) {
    return std::nullopt;
  }
  pos = status.find(':', pos) + 1;
  while (pos < status.size() && (status[pos] == '\t' || status[pos] == ' ')) {
    ++pos;
  }
  std::size_t end = pos;
  while (end < status.size() && status[end] >= '0' && status[end] <= '9') {
    ++end;
  }
  return parse_number<std::uint32_t>(status.substr(pos, end - pos));
}

std::optional<ProcFs::Process> SystemProcFs::process(std::uint32_t pid) {
  const std::string dir = root_ + "/" + std::to_string(pid);
  const auto stat = read_file(dir + "/stat");
  const auto status = read_file(dir + "/status");
  if (!stat || !status) {
    return std::nullopt;
  }
  const auto start = parse_stat_start_time(*stat);
  const auto uid = parse_status_real_uid(*status);
  if (!start || !uid) {
    return std::nullopt;
  }
  return Process{.real_uid = *uid, .start_time_ticks = *start};
}

std::string SystemProcFs::fd_path(std::uint32_t pid, std::int32_t fd) {
  std::error_code ec;
  auto target = std::filesystem::read_symlink(
      root_ + "/" + std::to_string(pid) + "/fd/" + std::to_string(fd), ec);
  return ec ? std::string() : target.string();
}

std::string SystemProcFs::home(std::uint32_t uid) {
  passwd entry{};
  passwd* found = nullptr;
  std::array<char, 4096> buffer{};
  if (getpwuid_r(uid, &entry, buffer.data(), buffer.size(), &found) != 0 || found == nullptr ||
      found->pw_dir == nullptr) {
    return {};
  }
  return found->pw_dir;
}

std::string SystemProcFs::cwd(std::uint32_t pid) {
  const std::string link = root_ + "/" + std::to_string(pid) + "/cwd";
  std::array<char, 4096> buffer{};
  const ssize_t length = readlink(link.c_str(), buffer.data(), buffer.size());
  if (length <= 0) {
    return {};
  }
  return {buffer.data(), static_cast<std::size_t>(length)};
}

}  // namespace agenttrace::session
