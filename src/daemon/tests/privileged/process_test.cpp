// Real kernel events through the process probe and the session registry
// (root only; run with `sudo make test-privileged` after `make build-tests`).
// A paused child is registered as a RUN session, released, and runs
// `sh -c '/bin/true --token=fake-secret-value; exit 3'`.
#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <array>
#include <chrono>
#include <string>
#include <variant>
#include <vector>

#include "probes/exec_count_probe.h"
#include "probes/process_probe.h"
#include "session/procfs.h"
#include "session/registry.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;

TEST(ProcessProbeTest, RunSessionRecordsTheProcessTree) {
  ASSERT_EQ(geteuid(), 0U) << "run with sudo";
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
  session::Registry registry(**probe, procfs, clock,
                             [&](store::WriteItem item) { writes.push_back(std::move(item)); });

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
    execl("/bin/sh", "sh", "-c", "/bin/true --token=fake-secret-value; exit 3", nullptr);
    _exit(127);
  }
  close(go[0]);
  const auto info = procfs.process(static_cast<std::uint32_t>(child));
  ASSERT_TRUE(info.has_value());
  v1::StartSessionRequest request;
  request.set_kind(v1::SESSION_KIND_RUN);
  request.set_pid(static_cast<std::uint32_t>(child));
  request.set_expected_start_time_ticks(info->start_time_ticks);
  request.set_command_line("sh -c '/bin/true --token=fake-secret-value; exit 3'");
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
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (registry.is_active(session->id()) && std::chrono::steady_clock::now() < deadline) {
    ASSERT_TRUE((*probe)->poll(handlers, 100).has_value());
  }
  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  EXPECT_EQ(WEXITSTATUS(status), 3);
  ASSERT_FALSE(registry.is_active(session->id())) << "session did not end";

  std::vector<v1::Event> events;
  v1::Session final_state;
  for (const auto& w : writes) {
    if (const auto* e = std::get_if<v1::Event>(&w)) {
      // File events (the dynamic loader's opens, ...) are covered by
      // file_test.cpp; this test checks the process events.
      if (e->has_process_created() || e->has_process_exec() || e->has_process_exit()) {
        events.push_back(*e);
      }
    } else {
      final_state = std::get<v1::Session>(w);
    }
  }
  ASSERT_EQ(events.size(), 5U);
  EXPECT_EQ(events[0].seq(), 1U);  // nothing before the command's exec
  for (std::size_t i = 1; i < events.size(); ++i) {
    EXPECT_GT(events[i].seq(), events[i - 1].seq());
  }
  const auto root_pid = static_cast<std::uint32_t>(child);
  // 1: the command's exec is the session's first process event (REQ-SESS-1).
  ASSERT_TRUE(events[0].has_process_exec());
  EXPECT_EQ(events[0].process().pid(), root_pid);
  EXPECT_EQ(events[0].process().start_time_ticks(), info->start_time_ticks);
  EXPECT_EQ(events[0].process_exec().path(), "/bin/sh");
  // 2: the shell forks a child for /bin/true.
  ASSERT_TRUE(events[1].has_process_created());
  EXPECT_EQ(events[1].process_created().parent().pid(), root_pid);
  const std::uint32_t true_pid = events[1].process().pid();
  EXPECT_NE(true_pid, root_pid);
  // 3: its exec, argv masked before storage (REQ-STORE-3).
  ASSERT_TRUE(events[2].has_process_exec());
  EXPECT_EQ(events[2].process().pid(), true_pid);
  EXPECT_EQ(events[2].process_exec().path(), "/bin/true");
  ASSERT_EQ(events[2].process_exec().argv_size(), 2);
  EXPECT_EQ(events[2].process_exec().argv(1), "--token=***");
  // 4, 5: exits with their codes.
  ASSERT_TRUE(events[3].has_process_exit());
  EXPECT_EQ(events[3].process().pid(), true_pid);
  EXPECT_EQ(events[3].process_exit().exit_code(), 0);
  ASSERT_TRUE(events[4].has_process_exit());
  EXPECT_EQ(events[4].process().pid(), root_pid);
  EXPECT_EQ(events[4].process_exit().exit_code(), 3);

  EXPECT_EQ(final_state.status(), v1::SESSION_STATUS_ENDED);
  EXPECT_GE(final_state.event_count(), 5U);
  EXPECT_EQ(final_state.lost_event_count(), 0U);
  EXPECT_FALSE(final_state.incomplete());
  EXPECT_EQ(final_state.command_line(), "sh -c '/bin/true --token=***; exit 3'");
  // The root's argv holds the script as one argument; it is masked as well.
  ASSERT_EQ(events[0].process_exec().argv_size(), 3);
  EXPECT_EQ(events[0].process_exec().argv(2), "/bin/true --token=***; exit 3");
}

}  // namespace
}  // namespace agenttrace
