// File events, rule evaluation, and Open Files in the session registry, with
// fake kernel records (no eBPF; see tests/privileged/file_test.cpp for the
// real kernel).
#include <fcntl.h>
#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

#include "rules/rules.h"
#include "session/registry.h"
#include "test_support.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;
using session::Registry;
using testing::cwd_record;
using testing::exec_record;
using testing::exit_record;
using testing::file_change_record;
using testing::file_close_record;
using testing::file_open_record;
using testing::kNsPerTick;

constexpr std::uint32_t kUid = 1000;
constexpr std::uint32_t kRootPid = 4000;
constexpr std::uint64_t kRootStartNs = 123 * kNsPerTick;
constexpr std::uint64_t kFile = 0xffff888012345600;

constexpr std::string_view kRules = R"toml(
[[rule]]
id = "secret-dotenv"
description = "Sensitive file: environment secrets (.env)"
severity = "critical"
event = "file_open"
path = "**/.env"
access = "read"

[[rule]]
id = "any-env"
description = "Any .env open"
severity = "info"
event = "file_open"
path = "**/.env"

[[rule]]
id = "ssh"
description = "SSH"
severity = "critical"
event = "file_open"
path = "~/.ssh/**"
access = "read"

[[rule]]
id = "cat-run"
description = "cat started"
severity = "info"
event = "process_exec"
executable = "/usr/bin/cat"
)toml";

rules::RuleSet load_rules() {
  auto set = rules::RuleSet::parse(kRules, "test.toml");
  EXPECT_TRUE(set.has_value()) << set.error().to_string();
  return set.has_value() ? std::move(*set) : rules::RuleSet{};
}

class RegistryFileTest : public ::testing::Test {
 protected:
  RegistryFileTest()
      : rules_(load_rules()),
        registry_(
            kernel_, procfs_, testing::test_clock(),
            [this](store::WriteItem item) { writes_.push_back(std::move(item)); }, &rules_) {
    procfs_.processes[kRootPid] = {.real_uid = kUid, .start_time_ticks = 123};
  }

  std::string start() {
    v1::StartSessionRequest r;
    r.set_kind(v1::SESSION_KIND_RUN);
    r.set_pid(kRootPid);
    r.set_expected_start_time_ticks(123);
    r.set_command_line("cat .env");
    auto s = registry_.start_session(kUid, r);
    EXPECT_TRUE(s.has_value());
    registry_.on_exec(exec_record(1, kRootPid, kRootStartNs, 1000, "/usr/bin/cat",
                                  std::string("cat\0.env\0", 9)));
    return s.has_value() ? s->id() : std::string();
  }

  std::vector<v1::Event> events() const {
    std::vector<v1::Event> out;
    for (const auto& w : writes_) {
      if (const auto* e = std::get_if<v1::Event>(&w)) {
        out.push_back(*e);
      }
    }
    return out;
  }

  v1::Session last_state() const {
    v1::Session s;
    for (const auto& w : writes_) {
      if (const auto* state = std::get_if<v1::Session>(&w)) {
        s = *state;
      }
    }
    return s;
  }

  testing::FakeKernel kernel_;
  testing::FakeProcFs procfs_;
  std::vector<store::WriteItem> writes_;
  rules::RuleSet rules_;
  Registry registry_;
};

at_open_file state(std::uint64_t read_calls, std::uint64_t read_bytes) {
  at_open_file s{};
  s.session_id = 1;
  s.tgid = kRootPid;
  s.process_start_time_ns = kRootStartNs;
  s.fd = 3;
  s.is_regular = 1;
  s.read.calls = read_calls;
  s.read.requested_bytes = read_calls * 4096;
  s.read.actual_bytes = read_bytes;
  return s;
}

// REQ-ALERT-3: an event matching two rules carries two alerts, linked to it,
// before it is stored; process context (executable) is matched as well.
TEST_F(RegistryFileTest, OpenIsRecordedWithAlerts) {
  const std::string id = start();
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "/home/demo/app/.env", O_RDONLY, 3, kFile));
  const auto e = events();
  ASSERT_EQ(e.size(), 2U);
  ASSERT_EQ(e[0].alerts_size(), 1);  // the exec matched cat-run
  EXPECT_EQ(e[0].alerts(0).rule_id(), "cat-run");
  ASSERT_TRUE(e[1].has_file_open());
  EXPECT_EQ(e[1].file_open().path(), "/home/demo/app/.env");
  EXPECT_EQ(e[1].file_open().result(), 0);
  EXPECT_EQ(e[1].file_open().fd(), 3);
  EXPECT_EQ(e[1].file_open().flags(), static_cast<std::uint32_t>(O_RDONLY));
  ASSERT_EQ(e[1].alerts_size(), 2);
  EXPECT_EQ(e[1].alerts(0).rule_id(), "secret-dotenv");
  EXPECT_EQ(e[1].alerts(0).severity(), v1::SEVERITY_CRITICAL);
  EXPECT_EQ(e[1].alerts(0).description(), "Sensitive file: environment secrets (.env)");
  EXPECT_EQ(e[1].alerts(0).session_id(), id);
  EXPECT_EQ(e[1].alerts(0).event_seq(), e[1].seq());
  EXPECT_EQ(e[1].alerts(0).time_unix_ns(), e[1].time_unix_ns());
  EXPECT_EQ(e[1].alerts(1).rule_id(), "any-env");
  EXPECT_EQ(last_state().alert_count(), 3U);
}

TEST_F(RegistryFileTest, HomeGlobUsesTheSessionOwnersHome) {
  start();
  registry_.on_file_open(file_open_record(1, kRootPid, kRootStartNs, 2000,
                                          "/home/demo/.ssh/id_ed25519", O_RDONLY, 3, kFile));
  registry_.on_file_open(file_open_record(1, kRootPid, kRootStartNs, 2001,
                                          "/home/other/.ssh/id_ed25519", O_RDONLY, 4, kFile + 8));
  const auto e = events();
  ASSERT_EQ(e.size(), 3U);
  ASSERT_EQ(e[1].alerts_size(), 1);
  EXPECT_EQ(e[1].alerts(0).rule_id(), "ssh");
  EXPECT_EQ(e[2].alerts_size(), 0);
}

// A failed open: -errno, no fd, a relative best-effort path resolved against
// the working directory the probe read at the call; no alert (DEC-037),
// nothing in Open Files.
TEST_F(RegistryFileTest, FailedOpen) {
  const std::string id = start();
  registry_.on_cwd(cwd_record(1, kRootPid, "/srv/at-call"));
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, ".env", O_RDONLY, -ENOENT, 0, true));
  const auto e = events();
  ASSERT_EQ(e.size(), 2U);
  EXPECT_EQ(e[1].file_open().path(), "/srv/at-call/.env");
  EXPECT_EQ(e[1].file_open().result(), -ENOENT);
  EXPECT_EQ(e[1].file_open().fd(), -1);
  EXPECT_TRUE(e[1].file_open().path_best_effort());
  EXPECT_EQ(e[1].alerts_size(), 0);
  EXPECT_TRUE(registry_.list_open_files(id)->empty());
}

// REQ-FILE-2, REQ-FILE-4: periodic summaries while there is new activity, a
// final one at close, and the Open Files entry from open to close.
TEST_F(RegistryFileTest, SummariesAndOpenFiles) {
  const std::string id = start();
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "/srv/data.bin", O_RDONLY, 3, kFile));
  auto open = registry_.list_open_files(id);
  ASSERT_TRUE(open.has_value());
  ASSERT_EQ(open->size(), 1U);
  EXPECT_EQ((*open)[0].path(), "/srv/data.bin");
  EXPECT_EQ((*open)[0].fd(), 3);
  EXPECT_EQ((*open)[0].process().pid(), kRootPid);
  EXPECT_EQ((*open)[0].process().start_time_ticks(), 123U);

  registry_.report_io();  // no activity yet: no summary
  kernel_.open[kFile] = state(2, 8192);
  registry_.report_io();
  registry_.report_io();  // unchanged: no second summary
  kernel_.open[kFile] = state(10, 30'000);
  registry_.on_file_close(
      file_close_record(1, kRootPid, kRootStartNs, 3000, kFile, kernel_.open[kFile]));
  kernel_.open.erase(kFile);

  const auto e = events();
  ASSERT_EQ(e.size(), 5U);  // exec, open, summary, final summary, close
  ASSERT_TRUE(e[2].has_file_io());
  EXPECT_FALSE(e[2].file_io().final());
  EXPECT_EQ(e[2].file_io().read().calls(), 2U);
  EXPECT_EQ(e[2].file_io().read().actual_bytes(), 8192U);
  ASSERT_TRUE(e[3].has_file_io());
  EXPECT_TRUE(e[3].file_io().final());
  EXPECT_EQ(e[3].file_io().path(), "/srv/data.bin");
  EXPECT_EQ(e[3].file_io().fd(), 3);
  EXPECT_EQ(e[3].file_io().read().calls(), 10U);
  EXPECT_EQ(e[3].file_io().read().requested_bytes(), 40'960U);
  EXPECT_EQ(e[3].file_io().read().actual_bytes(), 30'000U);
  ASSERT_TRUE(e[4].has_file_close());
  EXPECT_EQ(e[4].file_close().path(), "/srv/data.bin");
  EXPECT_EQ(e[4].file_close().fd(), 3);
  EXPECT_TRUE(registry_.list_open_files(id)->empty());
  EXPECT_FALSE(registry_.list_open_files("01890000-0000-7000-8000-00000000ffff").has_value());
}

// Handles still open when the last process exits are closed from the
// kernel's table before the session ends.
// REQ-FILE-4: close(fd) removes the entry even while a memory mapping keeps
// the handle open; the close summary still comes at the handle's last close.
TEST_F(RegistryFileTest, ClosedFdLeavesOpenFilesBeforeTheHandleCloses) {
  const std::string id = start();
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "/srv/lib.so", O_RDONLY, 4, kFile));
  at_fd_close other{};
  other.header.session_id = 1;
  other.file = kFile;
  other.fd = 5;  // a dup of the handle, not the fd it was opened as
  registry_.on_fd_close(other);
  ASSERT_EQ(registry_.list_open_files(id)->size(), 1U);

  at_fd_close closed = other;
  closed.fd = 4;
  registry_.on_fd_close(closed);
  EXPECT_TRUE(registry_.list_open_files(id)->empty());
  EXPECT_EQ(events().size(), 2U);  // exec, open: no close event yet

  registry_.on_file_close(file_close_record(1, kRootPid, kRootStartNs, 3000, kFile, state(0, 0)));
  const auto e = events();
  ASSERT_TRUE(e.back().has_file_close());
  EXPECT_EQ(e.back().file_close().path(), "/srv/lib.so");
}

TEST_F(RegistryFileTest, OpenHandlesAreClosedAtSessionEnd) {
  start();
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "/srv/held.txt", O_RDONLY, 3, kFile));
  kernel_.open[kFile] = state(1, 5);
  registry_.on_exit(exit_record(1, kRootPid, kRootStartNs, 4000, 0));
  const auto e = events();
  ASSERT_EQ(e.size(), 5U);  // exec, open, exit, final summary, close
  EXPECT_TRUE(e[2].has_process_exit());
  ASSERT_TRUE(e[3].has_file_io());
  EXPECT_TRUE(e[3].file_io().final());
  EXPECT_EQ(e[3].file_io().read().actual_bytes(), 5U);
  EXPECT_TRUE(e[4].has_file_close());
  EXPECT_TRUE(kernel_.open.empty());
  EXPECT_EQ(last_state().status(), v1::SESSION_STATUS_ENDED);
  EXPECT_EQ(last_state().event_count(), 5U);
}

// A close of a handle the session never saw opened is ignored.
TEST_F(RegistryFileTest, UnknownCloseIsIgnored) {
  start();
  registry_.on_file_close(file_close_record(1, kRootPid, kRootStartNs, 3000, kFile, state(0, 0)));
  EXPECT_EQ(events().size(), 1U);
}

// REQ-FILE-3: creates through open, failed O_CREAT opens, and change records
// with relative paths, a rename, and an ftruncate on a known handle.
TEST_F(RegistryFileTest, FileChanges) {
  start();
  auto created = file_open_record(1, kRootPid, kRootStartNs, 2000, "/srv/new.txt",
                                  O_CREAT | O_WRONLY, 3, kFile);
  created.created = 1;
  registry_.on_file_open(created);
  registry_.on_file_open(file_open_record(1, kRootPid, kRootStartNs, 2001, "/srv/old.txt",
                                          O_CREAT | O_WRONLY, 4, kFile + 8));  // existed
  registry_.on_cwd(cwd_record(1, kRootPid, "/home/demo/project"));
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2002, "nodir/x", O_CREAT, -ENOENT, 0, true));
  registry_.on_file_change(file_change_record(1, kRootPid, kRootStartNs, 3000, AT_CHANGE_RENAME,
                                              "a.txt", "/tmp/b.txt", 0));
  registry_.on_file_change(file_change_record(1, kRootPid, kRootStartNs, 3001, AT_CHANGE_UNLINK,
                                              "gone.txt", "", -ENOENT));
  // ftruncate(3) finds the handle by its struct file, not by the fd number:
  // another handle (kFile + 16) still holds fd 3 after being mapped and closed.
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2003, "/srv/mapped.so", O_RDONLY, 3, kFile + 16));
  registry_.on_file_change(
      file_change_record(1, kRootPid, kRootStartNs, 3002, AT_CHANGE_TRUNCATE, "", "", 0, 3, kFile));
  std::vector<v1::FileChange> changes;
  for (const v1::Event& e : events()) {
    if (e.has_file_change()) {
      changes.push_back(e.file_change());
    }
  }
  ASSERT_EQ(changes.size(), 5U);
  EXPECT_EQ(changes[0].op(), v1::FileChange::OP_CREATE);
  EXPECT_EQ(changes[0].path(), "/srv/new.txt");
  EXPECT_EQ(changes[0].result(), 0);
  EXPECT_EQ(changes[1].op(), v1::FileChange::OP_CREATE);  // the failed O_CREAT open
  EXPECT_EQ(changes[1].path(), "/home/demo/project/nodir/x");
  EXPECT_EQ(changes[1].result(), -ENOENT);
  EXPECT_EQ(changes[2].op(), v1::FileChange::OP_RENAME);
  EXPECT_EQ(changes[2].path(), "a.txt");  // no cwd from the probe: stays relative
  EXPECT_EQ(changes[2].new_path(), "/tmp/b.txt");
  EXPECT_EQ(changes[3].op(), v1::FileChange::OP_UNLINK);
  EXPECT_EQ(changes[3].result(), -ENOENT);
  EXPECT_EQ(changes[4].op(), v1::FileChange::OP_TRUNCATE);
  EXPECT_EQ(changes[4].path(), "/srv/new.txt");  // fd 3 of this process
}

// A failed open joins only with the directory read by the probe for that
// thread's open; without it (or when it was unreadable) the path stays
// relative rather than taking /proc's cwd (/home/demo/project here).
TEST_F(RegistryFileTest, FailedOpenWithoutProbeDirectoryStaysRelative) {
  start();
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "a.txt", O_RDONLY, -ENOENT, 0, true));
  registry_.on_cwd(cwd_record(1, kRootPid, "", AT_CWD_NOT_DONE));
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2001, "b.txt", O_RDONLY, -EACCES, 0, true));
  registry_.on_cwd(cwd_record(1, kRootPid, "/srv/one"));
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2002, "c.txt", O_RDONLY, -ENOENT, 0, true));
  // The directory is used once: the next open does not reuse it.
  registry_.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2003, "d.txt", O_RDONLY, -ENOENT, 0, true));
  std::vector<std::string> paths;
  for (const v1::Event& e : events()) {
    if (e.has_file_open()) {
      paths.push_back(e.file_open().path());
    }
  }
  const std::vector<std::string> expected = {"a.txt", "b.txt", "/srv/one/c.txt", "d.txt"};
  EXPECT_EQ(paths, expected);
}

// Paths are joined only with the working directory read by the probe at the
// call; /proc (here /home/demo/project) is never used as a guessed base.
TEST_F(RegistryFileTest, FileChangeUsesTheProbeWorkingDirectory) {
  start();
  auto record =
      file_change_record(1, kRootPid, kRootStartNs, 3000, AT_CHANGE_UNLINK, "a.txt", "", 0);
  const std::string cwd = "/probe/dir";
  cwd.copy(record.cwd, sizeof(record.cwd) - 1);
  record.cwd_len = static_cast<std::uint32_t>(cwd.size());
  registry_.on_file_change(record);
  auto truncated = record;
  truncated.cwd_truncated = 1;  // incomplete: relative, not joined with /proc's cwd
  registry_.on_file_change(truncated);
  std::vector<std::string> paths;
  for (const v1::Event& e : events()) {
    if (e.has_file_change()) {
      paths.push_back(e.file_change().path());
    }
  }
  ASSERT_EQ(paths.size(), 2U);
  EXPECT_EQ(paths[0], "/probe/dir/a.txt");
  EXPECT_EQ(paths[1], "a.txt");
}

// Without a rule file no alerts are attached (alerts disabled).
TEST(RegistryNoRules, NoAlerts) {
  testing::FakeKernel kernel;
  testing::FakeProcFs procfs;
  procfs.processes[kRootPid] = {.real_uid = kUid, .start_time_ticks = 123};
  std::vector<store::WriteItem> writes;
  Registry registry(kernel, procfs, testing::test_clock(),
                    [&](store::WriteItem item) { writes.push_back(std::move(item)); });
  v1::StartSessionRequest r;
  r.set_kind(v1::SESSION_KIND_RUN);
  r.set_pid(kRootPid);
  r.set_expected_start_time_ticks(123);
  r.set_command_line("cat .env");
  ASSERT_TRUE(registry.start_session(kUid, r).has_value());
  registry.on_file_open(
      file_open_record(1, kRootPid, kRootStartNs, 2000, "/srv/.env", O_RDONLY, 3, kFile));
  const auto* e = std::get_if<v1::Event>(&writes[writes.size() - 2]);
  ASSERT_NE(e, nullptr);
  EXPECT_TRUE(e->has_file_open());
  EXPECT_EQ(e->alerts_size(), 0);
}

}  // namespace
}  // namespace agenttrace
