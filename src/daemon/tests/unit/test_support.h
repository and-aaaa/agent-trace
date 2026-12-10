// Fakes and helpers shared by the unprivileged tests.
#pragma once

#include <gtest/gtest.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "session/registry.h"

namespace agenttrace::testing {

class TempDir {
 public:
  TempDir() {
    std::string pattern = (std::filesystem::temp_directory_path() / "agent-trace-test-XXXXXX");
    const char* made = mkdtemp(pattern.data());
    EXPECT_NE(made, nullptr);
    path_ = pattern;
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  [[nodiscard]] const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

class FakeKernel final : public session::Kernel {
 public:
  Expected<void> add_member(std::uint32_t tgid, std::uint32_t session_index) override {
    members[tgid] = session_index;
    return {};
  }
  std::optional<std::uint32_t> member_session(std::uint32_t tgid) override {
    const auto it = members.find(tgid);
    if (it == members.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  void remove_session(std::uint32_t session_index) override {
    removed.insert(session_index);
    std::erase_if(members, [&](const auto& kv) { return kv.second == session_index; });
  }
  std::uint64_t dropped(std::uint32_t session_index) override { return drops[session_index]; }
  std::vector<std::pair<std::uint64_t, at_open_file>> open_files() override {
    return {open.begin(), open.end()};
  }
  std::optional<at_open_file> take_open_file(std::uint64_t file) override {
    const auto it = open.find(file);
    if (it == open.end()) {
      return std::nullopt;
    }
    const at_open_file state = it->second;
    open.erase(it);
    return state;
  }

  std::map<std::uint64_t, at_open_file> open;  // the kernel's open_files map
  std::map<std::uint32_t, std::uint32_t> members;
  std::set<std::uint32_t> removed;
  std::map<std::uint32_t, std::uint64_t> drops;
};

class FakeProcFs final : public session::ProcFs {
 public:
  std::optional<Process> process(std::uint32_t pid) override {
    const auto it = processes.find(pid);
    if (it == processes.end()) {
      return std::nullopt;
    }
    return it->second;
  }
  std::string cwd(std::uint32_t /*pid*/) override { return "/home/demo/project"; }
  std::string home(std::uint32_t /*uid*/) override { return "/home/demo"; }

  std::map<std::uint32_t, Process> processes;
};

inline constexpr std::uint64_t kNsPerTick = 10'000'000;

inline session::Clock test_clock() {
  return session::Clock{
      .boot_to_unix_ns = 1'700'000'000'000'000'000,
      .ns_per_tick = kNsPerTick,
      .now_unix_ns = [] { return std::int64_t{1'700'000'100'000'000'000}; },
  };
}

inline at_process_exec exec_record(std::uint32_t session_index, std::uint32_t tgid,
                                   std::uint64_t start_ns, std::uint64_t time_ns,
                                   const std::string& path, const std::string& argv_area) {
  at_process_exec r{};
  r.header.type = AT_EVENT_PROCESS_EXEC;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  path.copy(r.path, sizeof(r.path) - 1);
  r.path_len = static_cast<std::uint32_t>(path.size() + 1);
  argv_area.copy(r.argv, sizeof(r.argv));
  r.argv_len = static_cast<std::uint32_t>(argv_area.size());
  return r;
}

inline at_process_created created_record(std::uint32_t session_index, std::uint32_t tgid,
                                         std::uint64_t start_ns, std::uint32_t parent,
                                         std::uint64_t parent_start_ns, std::uint64_t time_ns) {
  at_process_created r{};
  r.header.type = AT_EVENT_PROCESS_CREATED;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  r.parent_tgid = parent;
  r.parent_start_time_ns = parent_start_ns;
  return r;
}

inline at_process_exit exit_record(std::uint32_t session_index, std::uint32_t tgid,
                                   std::uint64_t start_ns, std::uint64_t time_ns,
                                   std::uint32_t status) {
  at_process_exit r{};
  r.header.type = AT_EVENT_PROCESS_EXIT;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  r.exit_status = status;
  return r;
}

inline at_file_open file_open_record(std::uint32_t session_index, std::uint32_t tgid,
                                     std::uint64_t start_ns, std::uint64_t time_ns,
                                     const std::string& path, std::uint32_t flags,
                                     std::int32_t result, std::uint64_t file,
                                     bool best_effort = false) {
  at_file_open r{};
  r.header.type = AT_EVENT_FILE_OPEN;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  r.result = result;
  r.flags = flags;
  path.copy(r.path, sizeof(r.path) - 1);
  r.path_len = static_cast<std::uint32_t>(path.size() + 1);
  r.path_best_effort = best_effort ? 1 : 0;
  r.is_regular = 1;
  r.file = file;
  return r;
}

inline at_file_close file_close_record(std::uint32_t session_index, std::uint32_t tgid,
                                       std::uint64_t start_ns, std::uint64_t time_ns,
                                       std::uint64_t file, const at_open_file& state) {
  at_file_close r{};
  r.header.type = AT_EVENT_FILE_CLOSE;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  r.file = file;
  r.state = state;
  return r;
}

inline at_file_change file_change_record(std::uint32_t session_index, std::uint32_t tgid,
                                         std::uint64_t start_ns, std::uint64_t time_ns,
                                         std::uint32_t op, const std::string& path,
                                         const std::string& new_path, std::int32_t result,
                                         std::int32_t fd = -1, std::uint64_t file = 0) {
  at_file_change r{};
  r.header.type = AT_EVENT_FILE_CHANGE;
  r.header.session_id = session_index;
  r.header.tgid = tgid;
  r.header.tid = tgid;
  r.header.process_start_time_ns = start_ns;
  r.header.time_ns = time_ns;
  r.result = result;
  r.op = op;
  r.fd = fd;
  r.file = file;
  r.dfd = AT_FDCWD_VALUE;
  r.new_dfd = AT_FDCWD_VALUE;
  path.copy(r.path, sizeof(r.path) - 1);
  r.path_len = path.empty() ? 0 : static_cast<std::uint32_t>(path.size() + 1);
  new_path.copy(r.new_path, sizeof(r.new_path) - 1);
  r.new_path_len = new_path.empty() ? 0 : static_cast<std::uint32_t>(new_path.size() + 1);
  return r;
}

inline at_cwd cwd_record(std::uint32_t session_index, std::uint32_t tid, const std::string& cwd,
                         std::uint16_t status = AT_CWD_OK) {
  at_cwd r{};
  r.header.type = AT_EVENT_CWD;
  r.header.session_id = session_index;
  r.header.tgid = tid;
  r.header.tid = tid;
  r.status = status;
  cwd.copy(r.cwd, sizeof(r.cwd) - 1);
  r.len = static_cast<std::uint32_t>(cwd.size());
  return r;
}

}  // namespace agenttrace::testing
