// Real kernel file events, rule evaluation, and Open Files through the probe
// and the registry (root only; `sudo make test-privileged` after
// `make build-tests`). Only fake values are written to the test files.
#include <fcntl.h>
#include <grp.h>
#include <gtest/gtest.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <variant>
#include <vector>

#include "probes/exec_count_probe.h"
#include "probes/process_probe.h"
#include "rules/rules.h"
#include "session/procfs.h"
#include "session/registry.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;

constexpr std::string_view kRules = R"toml(
[[rule]]
id = "read-dotenv"
description = "Read of a .env file"
severity = "critical"
event = "file_open"
path = "**/.env"
access = "read"
)toml";

// The child body that runs `sh -c script`.
std::function<int()> shell(const std::string& script) {
  return [script] {
    execl("/bin/sh", "sh", "-c", script.c_str(), nullptr);
    return 127;
  };
}

constexpr std::string_view kFakeEnv = "API_KEY=fake-value-for-agent-trace-tests\n";

class TempDir {
 public:
  TempDir() {
    std::string pattern = "/tmp/agent-trace-file-test.XXXXXX";
    path_ = mkdtemp(pattern.data()) != nullptr ? pattern : "";
  }
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  ~TempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  [[nodiscard]] const std::string& path() const { return path_; }

 private:
  std::string path_;
};

void write_file(const std::string& path, std::string_view text) {
  std::filesystem::create_directories(std::filesystem::path(path).parent_path());
  std::ofstream(path) << text;
}

struct Recording {
  std::vector<v1::Event> events;
  v1::Session final_state;
  int exit_code = -1;
};

// Runs body() in a forked child registered as a RUN session; the child exits
// with its return value. on_poll is called after each poll while the session
// is active (for Open Files checks).
void run_session(
    const std::function<int()>& body, const rules::RuleSet& rules, Recording& out,
    const std::function<void(session::Registry&, const std::string&)>& on_poll = nullptr) {
  probes::set_libbpf_logging(true);
  auto probe = probes::ProcessProbe::load_and_attach();
  ASSERT_TRUE(probe.has_value()) << probe.error().to_string();
  std::vector<store::WriteItem> writes;
  session::SystemProcFs procfs;
  session::Clock clock{
      .boot_to_unix_ns = 0,
      .ns_per_tick = 1'000'000'000ULL / static_cast<std::uint64_t>(sysconf(_SC_CLK_TCK)),
      .now_unix_ns = [] { return std::int64_t{1}; },
  };
  session::Registry registry(
      **probe, procfs, clock, [&](store::WriteItem item) { writes.push_back(std::move(item)); },
      &rules);

  std::array<int, 2> go{};
  ASSERT_EQ(pipe(go.data()), 0);
  const pid_t child = fork();
  ASSERT_GE(child, 0);
  if (child == 0) {
    close(go[1]);
    char byte = 0;
    if (read(go[0], &byte, 1) != 1) {
      _exit(125);
    }
    _exit(body());
  }
  close(go[0]);
  const auto info = procfs.process(static_cast<std::uint32_t>(child));
  ASSERT_TRUE(info.has_value());
  v1::StartSessionRequest request;
  request.set_kind(v1::SESSION_KIND_RUN);
  request.set_pid(static_cast<std::uint32_t>(child));
  request.set_expected_start_time_ticks(info->start_time_ticks);
  request.set_command_line("file-test");
  auto session = registry.start_session(0, request);
  ASSERT_TRUE(session.has_value()) << session.error().message;
  ASSERT_EQ(write(go[1], "g", 1), 1);
  close(go[1]);

  const probes::ProcessProbe::Handlers handlers{
      .created = [&](const at_process_created& r) { registry.on_created(r); },
      .exec = [&](const at_process_exec& r) { registry.on_exec(r); },
      .exit = [&](const at_process_exit& r) { registry.on_exit(r); },
      .file_open = [&](const at_file_open& r) { registry.on_file_open(r); },
      .file_close = [&](const at_file_close& r) { registry.on_file_close(r); },
      .file_change = [&](const at_file_change& r) { registry.on_file_change(r); },
      .cwd = [&](const at_cwd& r) { registry.on_cwd(r); },
      .fd_close = [&](const at_fd_close& r) { registry.on_fd_close(r); },
  };
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (registry.is_active(session->id()) && std::chrono::steady_clock::now() < deadline) {
    ASSERT_TRUE((*probe)->poll(handlers, 50).has_value());
    registry.report_io();
    if (on_poll) {
      on_poll(registry, session->id());
    }
  }
  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  out.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
  ASSERT_FALSE(registry.is_active(session->id())) << "session did not end";
  for (const auto& w : writes) {
    if (const auto* e = std::get_if<v1::Event>(&w)) {
      out.events.push_back(*e);
    } else {
      out.final_state = std::get<v1::Session>(w);
    }
  }
}

const v1::Event* find_open(const Recording& run, const std::string& path) {
  for (const v1::Event& e : run.events) {
    if (e.has_file_open() && e.file_open().path() == path) {
      return &e;
    }
  }
  return nullptr;
}

// Final summary of the handle opened by `open` (same process and fd, after it).
const v1::FileIoSummary* final_summary(const Recording& run, const v1::Event& open) {
  for (const v1::Event& e : run.events) {
    if (e.seq() > open.seq() && e.has_file_io() && e.file_io().final() &&
        e.process().pid() == open.process().pid() && e.file_io().fd() == open.file_open().fd() &&
        e.file_io().path() == open.file_open().path()) {
      return &e.file_io();
    }
  }
  return nullptr;
}

bool has_close(const Recording& run, const v1::Event& open) {
  for (const v1::Event& e : run.events) {
    if (e.seq() > open.seq() && e.has_file_close() &&
        e.file_close().path() == open.file_open().path() &&
        e.file_close().fd() == open.file_open().fd()) {
      return true;
    }
  }
  return false;
}

TEST(FileProbeTest, OpenOnlyAndReadAreRecordedAndAlerted) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  const std::string opened = dir.path() + "/opened/.env";
  const std::string read = dir.path() + "/read/.env";
  const std::string missing = dir.path() + "/missing/.env";
  write_file(opened, kFakeEnv);
  write_file(read, kFakeEnv);
  auto rules = rules::RuleSet::parse(kRules, "test-rules.toml");
  ASSERT_TRUE(rules.has_value()) << rules.error().to_string();

  // fd 3 of the shell opens .env without reading it; cat reads the other one;
  // the third open fails (ENOENT).
  const std::string script = "exec 3< '" + opened + "'; cat '" + read + "' > /dev/null; cat '" +
                             missing + "' 2> /dev/null; exit 0";
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(shell(script), *rules, run));
  EXPECT_EQ(run.exit_code, 0);

  // Open without read: recorded, alerted, no bytes read (REQ-FILE-1, REQ-ALERT-3).
  const v1::Event* open_only = find_open(run, opened);
  ASSERT_NE(open_only, nullptr) << "no FileOpen for " << opened;
  EXPECT_EQ(open_only->file_open().result(), 0);
  EXPECT_EQ(open_only->file_open().fd(), 3);
  EXPECT_FALSE(open_only->file_open().path_best_effort());
  ASSERT_EQ(open_only->alerts_size(), 1);
  EXPECT_EQ(open_only->alerts(0).rule_id(), "read-dotenv");
  EXPECT_EQ(open_only->alerts(0).severity(), v1::SEVERITY_CRITICAL);
  const v1::FileIoSummary* open_only_io = final_summary(run, *open_only);
  ASSERT_NE(open_only_io, nullptr) << "no final summary for the open-only handle";
  EXPECT_EQ(open_only_io->read().actual_bytes(), 0U);
  EXPECT_TRUE(has_close(run, *open_only));

  // Open and read: alerted, and the final summary shows the bytes read (REQ-FILE-2).
  const v1::Event* read_open = find_open(run, read);
  ASSERT_NE(read_open, nullptr) << "no FileOpen for " << read;
  EXPECT_EQ(read_open->file_open().result(), 0);
  ASSERT_EQ(read_open->alerts_size(), 1);
  const v1::FileIoSummary* read_io = final_summary(run, *read_open);
  ASSERT_NE(read_io, nullptr) << "no final summary for the read handle";
  EXPECT_GE(read_io->read().calls(), 1U);
  EXPECT_EQ(read_io->read().actual_bytes(), kFakeEnv.size());
  EXPECT_EQ(read_io->read().errors(), 0U);
  EXPECT_TRUE(has_close(run, *read_open));

  // Failed open: recorded with -ENOENT, best-effort path, no alert (DEC-037).
  const v1::Event* failed = find_open(run, missing);
  ASSERT_NE(failed, nullptr) << "no FileOpen for " << missing;
  EXPECT_EQ(failed->file_open().result(), -ENOENT);
  EXPECT_EQ(failed->file_open().fd(), -1);
  EXPECT_TRUE(failed->file_open().path_best_effort());
  EXPECT_EQ(failed->alerts_size(), 0);

  EXPECT_EQ(run.final_state.status(), v1::SESSION_STATUS_ENDED);
  EXPECT_EQ(run.final_state.alert_count(), 2U);
}

// REQ-FILE-2 acceptance: 10 reads of 4096 bytes from a 30 000-byte file
// report 10 calls, 40 960 requested, 30 000 actual.
TEST(FileProbeTest, ReadsAreAggregatedPerHandle) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  const std::string path = dir.path() + "/data.bin";
  write_file(path, std::string(30'000, 'x'));
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());
  const auto reader = [path] {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
      return 1;
    }
    std::array<char, 4096> buffer{};
    for (int i = 0; i < 10; ++i) {
      if (read(fd, buffer.data(), buffer.size()) < 0) {
        return 2;
      }
    }
    close(fd);
    return 0;
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(reader, *rules, run));
  EXPECT_EQ(run.exit_code, 0);
  const v1::Event* opened = find_open(run, path);
  ASSERT_NE(opened, nullptr);
  const v1::FileIoSummary* io = final_summary(run, *opened);
  ASSERT_NE(io, nullptr);
  EXPECT_EQ(io->read().calls(), 10U);
  EXPECT_EQ(io->read().requested_bytes(), 40'960U);
  EXPECT_EQ(io->read().actual_bytes(), 30'000U);
  EXPECT_EQ(io->read().errors(), 0U);
  EXPECT_EQ(io->write().calls(), 0U);
  EXPECT_TRUE(has_close(run, *opened));
}

// REQ-FILE-3: create, delete, rename and truncate, successful and failing,
// each recorded once with absolute paths (relative arguments resolved
// against the working directory). Both the plain and the *at syscalls are
// used, since a hooked kernel function can be inlined into one syscall path.
TEST(FileProbeTest, ChangesAreRecordedOnce) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  write_file(dir.path() + "/existing.txt", "fake\n");
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());
  const std::string d = dir.path();
  const auto body = [d] {
    if (chdir(d.c_str()) != 0) {
      return 1;
    }
    int fd = open("new.txt", O_CREAT | O_WRONLY | O_CLOEXEC, 0600);  // create
    close(fd);
    fd = open("existing.txt", O_CREAT | O_WRONLY | O_CLOEXEC, 0600);  // not a create
    close(fd);
    mkdir("sub", 0700);                         // create (directory)
    rename("new.txt", "sub/renamed.txt");       // rename
    if (truncate("sub/renamed.txt", 0) != 0) {  // truncate (path)
      return 4;
    }
    // A mapped file keeps its handle open after close(), so its fd number is
    // reused by the next open while both handles are open.
    const int mapped_fd = open("existing.txt", O_RDONLY | O_CLOEXEC);
    void* map = mmap(nullptr, 1, PROT_READ, MAP_PRIVATE, mapped_fd, 0);
    close(mapped_fd);
    fd = open("sub/renamed.txt", O_WRONLY | O_CLOEXEC);
    if (fd != mapped_fd || map == MAP_FAILED) {
      return 5;
    }
    if (ftruncate(fd, 1) != 0) {  // truncate (fd)
      return 2;
    }
    close(fd);
    munmap(map, 1);
    unlink("sub/renamed.txt");                                 // unlink
    unlinkat(AT_FDCWD, "sub", AT_REMOVEDIR);                   // unlink (directory), via unlinkat
    unlinkat(AT_FDCWD, "missing.txt", 0);                      // fails: ENOENT, via unlinkat
    renameat(AT_FDCWD, "missing.txt", AT_FDCWD, "other.txt");  // fails: ENOENT, via renameat
    mkdirat(AT_FDCWD, "existing.txt", 0700);                   // fails: EEXIST, via mkdirat
    fd = open("nodir/x.txt", O_CREAT | O_WRONLY | O_CLOEXEC, 0600);  // fails: ENOENT
    return fd < 0 ? 0 : 3;
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(body, *rules, run));
  EXPECT_EQ(run.exit_code, 0);

  struct Seen {
    v1::FileChange::Op op;
    std::string path;
    std::string new_path;
    std::int32_t result;
    bool is_directory;
  };
  std::vector<Seen> seen;
  for (const v1::Event& e : run.events) {
    if (e.has_file_change()) {
      const auto& c = e.file_change();
      seen.push_back({c.op(), c.path(), c.new_path(), c.result(), c.is_directory()});
    }
  }
  const std::vector<Seen> expected = {
      {v1::FileChange::OP_CREATE, d + "/new.txt", "", 0, false},
      {v1::FileChange::OP_CREATE, d + "/sub", "", 0, true},
      {v1::FileChange::OP_RENAME, d + "/new.txt", d + "/sub/renamed.txt", 0, false},
      {v1::FileChange::OP_TRUNCATE, d + "/sub/renamed.txt", "", 0, false},
      {v1::FileChange::OP_TRUNCATE, d + "/sub/renamed.txt", "", 0, false},
      {v1::FileChange::OP_UNLINK, d + "/sub/renamed.txt", "", 0, false},
      {v1::FileChange::OP_UNLINK, d + "/sub", "", 0, true},
      {v1::FileChange::OP_UNLINK, d + "/missing.txt", "", -ENOENT, false},
      {v1::FileChange::OP_RENAME, d + "/missing.txt", d + "/other.txt", -ENOENT, false},
      {v1::FileChange::OP_CREATE, d + "/existing.txt", "", -EEXIST, true},
      {v1::FileChange::OP_CREATE, d + "/nodir/x.txt", "", -ENOENT, false},
  };
  // Lists both sides so a mismatch shows which operation differs.
  const auto show = [&](const std::vector<Seen>& list) {
    std::string text;
    for (const Seen& s : list) {
      text += "  " + v1::FileChange::Op_Name(s.op) + " " + s.path +
              (s.new_path.empty() ? "" : " -> " + s.new_path) +
              " result=" + std::to_string(s.result) + (s.is_directory ? " dir" : "") + "\n";
    }
    return text;
  };
  ASSERT_EQ(seen.size(), expected.size()) << "seen:\n"
                                          << show(seen) << "expected:\n"
                                          << show(expected);
  for (std::size_t i = 0; i < expected.size(); ++i) {
    SCOPED_TRACE(i);
    EXPECT_EQ(seen[i].op, expected[i].op);
    EXPECT_EQ(seen[i].path, expected[i].path);
    EXPECT_EQ(seen[i].new_path, expected[i].new_path);
    EXPECT_EQ(seen[i].result, expected[i].result);
    EXPECT_EQ(seen[i].is_directory, expected[i].is_directory);
  }
}

// The same relative path deleted in two working directories names two
// different files: each change carries the directory at the call, even
// though the process has moved on (to "/") before the records are handled.
TEST(FileProbeTest, SameRelativeDeleteInTwoDirectoriesIsDistinguished) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  const std::string a = dir.path() + "/project-a";
  const std::string b = dir.path() + "/project-b";
  ASSERT_EQ(mkdir(a.c_str(), 0700), 0);
  ASSERT_EQ(mkdir(b.c_str(), 0700), 0);
  write_file(a + "/target.txt", "fake a");
  write_file(b + "/target.txt", "fake b");
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());
  const auto body = [a, b] {
    if (chdir(a.c_str()) != 0 || unlink("target.txt") != 0) {
      return 1;
    }
    if (chdir(b.c_str()) != 0 || unlink("target.txt") != 0) {
      return 2;
    }
    return chdir("/") == 0 ? 0 : 3;
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(body, *rules, run));
  EXPECT_EQ(run.exit_code, 0);
  std::vector<std::string> deleted;
  for (const v1::Event& e : run.events) {
    if (e.has_file_change() && e.file_change().op() == v1::FileChange::OP_UNLINK) {
      deleted.push_back(e.file_change().path());
    }
  }
  const std::vector<std::string> expected = {a + "/target.txt", b + "/target.txt"};
  EXPECT_EQ(deleted, expected);
}

// REQ-FILE-1/3: failed opens and creates with the same relative path in two
// working directories, as an unprivileged user: a missing file (ENOENT), a
// file without permission (EACCES) and a file in a missing directory
// (ENOENT, a failed create). Each is recorded with its directory at the call
// and its own result, even though the process moves to "/" afterwards.
TEST(FileProbeTest, FailedOpensInTwoDirectoriesAreDistinguished) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  ASSERT_EQ(chmod(dir.path().c_str(), 0755), 0);
  const std::string a = dir.path() + "/project-a";
  const std::string b = dir.path() + "/project-b";
  for (const std::string& d : {a, b}) {
    ASSERT_EQ(mkdir(d.c_str(), 0755), 0);
    write_file(d + "/locked.txt", "fake");
    ASSERT_EQ(chmod((d + "/locked.txt").c_str(), 0), 0);
  }
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());
  const auto body = [a, b] {
    constexpr gid_t kNobody = 65534;
    if (setgroups(0, nullptr) != 0 || setgid(kNobody) != 0 || setuid(kNobody) != 0) {
      return 1;
    }
    for (const std::string& d : {a, b}) {
      if (chdir(d.c_str()) != 0) {
        return 2;
      }
      if (open("missing.txt", O_RDONLY | O_CLOEXEC) >= 0 ||
          open("locked.txt", O_RDONLY | O_CLOEXEC) >= 0 ||
          open("nodir/new.txt", O_CREAT | O_WRONLY | O_CLOEXEC, 0600) >= 0) {
        return 3;
      }
    }
    return chdir("/") == 0 ? 0 : 4;
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(body, *rules, run));
  EXPECT_EQ(run.exit_code, 0);
  std::vector<std::string> opens;
  std::vector<std::string> creates;
  for (const v1::Event& e : run.events) {
    if (e.has_file_open() && e.file_open().result() < 0) {
      opens.push_back(e.file_open().path() + " " + std::to_string(e.file_open().result()));
    }
    if (e.has_file_change() && e.file_change().op() == v1::FileChange::OP_CREATE) {
      creates.push_back(e.file_change().path() + " " + std::to_string(e.file_change().result()));
    }
  }
  const auto ok = [](const std::string& d, const char* name, int result) {
    return d + "/" + name + " " + std::to_string(result);
  };
  const std::vector<std::string> expected_opens = {
      ok(a, "missing.txt", -ENOENT), ok(a, "locked.txt", -EACCES), ok(a, "nodir/new.txt", -ENOENT),
      ok(b, "missing.txt", -ENOENT), ok(b, "locked.txt", -EACCES), ok(b, "nodir/new.txt", -ENOENT),
  };
  const std::vector<std::string> expected_creates = {ok(a, "nodir/new.txt", -ENOENT),
                                                     ok(b, "nodir/new.txt", -ENOENT)};
  EXPECT_EQ(opens, expected_opens);
  EXPECT_EQ(creates, expected_creates);
}

TEST(FileProbeTest, OpenFilesListsAFileOnlyWhileItIsOpen) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  const std::string path = dir.path() + "/held.txt";
  write_file(path, "fake\n");
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());

  // Open as fd 3, hold it, close it, then keep the session alive.
  const std::string script = "exec 3< '" + path + "'; sleep 1; exec 3<&-; sleep 1; exit 0";
  bool seen_open = false;
  bool seen_closed_after_open = false;
  const auto listed = [&](session::Registry& registry, const std::string& id) {
    const auto files = registry.list_open_files(id);
    if (!files.has_value()) {
      return;
    }
    bool present = false;
    for (const v1::OpenFile& f : *files) {
      if (f.path() == path && f.fd() == 3) {
        present = true;
      }
    }
    if (present) {
      seen_open = true;
    } else if (seen_open) {
      seen_closed_after_open = true;
    }
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(shell(script), *rules, run, listed));
  EXPECT_TRUE(seen_open) << "the open file was never listed";
  EXPECT_TRUE(seen_closed_after_open) << "the file stayed listed after close";
}

// REQ-FILE-4: a file mapped and then closed by fd is no longer listed while
// the mapping keeps it open (libraries and locale files do this).
TEST(FileProbeTest, MappedFileLeavesOpenFilesWhenItsFdCloses) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
  const TempDir dir;
  ASSERT_FALSE(dir.path().empty());
  const std::string path = dir.path() + "/mapped.txt";
  const std::string closed_mark = dir.path() + "/fd-closed";
  const std::string unmap_mark = dir.path() + "/unmapping";
  write_file(path, "fake mapped content\n");
  auto rules = rules::RuleSet::parse("", "empty.toml");
  ASSERT_TRUE(rules.has_value());

  const auto body = [&]() -> int {
    const int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
      return 10;
    }
    void* map = mmap(nullptr, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) {
      return 11;
    }
    usleep(1'000'000);
    close(fd);
    write_file(closed_mark, "");
    usleep(1'500'000);
    write_file(unmap_mark, "");
    munmap(map, 4096);
    usleep(500'000);
    return 0;
  };
  bool seen_open = false;
  bool gone_while_mapped = false;
  bool listed_while_mapped = false;
  const auto listed = [&](session::Registry& registry, const std::string& id) {
    const auto files = registry.list_open_files(id);
    if (!files.has_value()) {
      return;
    }
    bool present = false;
    for (const v1::OpenFile& f : *files) {
      if (f.path() == path) {
        present = true;
      }
    }
    const bool fd_closed = access(closed_mark.c_str(), F_OK) == 0;
    const bool unmapping = access(unmap_mark.c_str(), F_OK) == 0;
    if (present && !fd_closed) {
      seen_open = true;
    }
    if (fd_closed && !unmapping) {
      (present ? listed_while_mapped : gone_while_mapped) = true;
    }
  };
  Recording run;
  ASSERT_NO_FATAL_FAILURE(run_session(body, *rules, run, listed));
  EXPECT_EQ(run.exit_code, 0);
  EXPECT_TRUE(seen_open) << "the mapped file was never listed while its fd was open";
  EXPECT_TRUE(gone_while_mapped) << "never checked between close(fd) and munmap";
  EXPECT_FALSE(listed_while_mapped) << "still listed after close(fd) while only mapped";
  bool closed = false;
  for (const v1::Event& e : run.events) {
    closed = closed || (e.has_file_close() && e.file_close().path() == path);
  }
  EXPECT_TRUE(closed) << "the handle's last close (munmap) was not recorded";
}

}  // namespace
}  // namespace agenttrace
