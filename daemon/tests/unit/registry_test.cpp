#include "session/registry.h"

#include <gtest/gtest.h>

#include <string>
#include <variant>
#include <vector>

#include "test_support.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;
using session::Reason;
using session::Registry;
using testing::created_record;
using testing::exec_record;
using testing::exit_record;
using testing::kNsPerTick;

constexpr std::uint32_t kUid = 1000;
constexpr std::uint32_t kRootPid = 4000;
constexpr std::uint64_t kRootStartNs = 123 * kNsPerTick;

class RegistryTest : public ::testing::Test {
 protected:
  RegistryTest()
      : registry_(kernel_, procfs_, testing::test_clock(),
                  [this](store::WriteItem item) { writes_.push_back(std::move(item)); }) {
    procfs_.processes[kRootPid] = {.real_uid = kUid, .start_time_ticks = 123};
  }

  v1::StartSessionRequest run_request() const {
    v1::StartSessionRequest r;
    r.set_kind(v1::SESSION_KIND_RUN);
    r.set_pid(kRootPid);
    r.set_expected_start_time_ticks(123);
    r.set_command_line("deploy --token=fake-token-123");
    return r;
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
  Registry registry_;
};

TEST_F(RegistryTest, StartSessionValidatesRequest) {
  v1::StartSessionRequest r = run_request();
  r.set_kind(v1::SESSION_KIND_UNSPECIFIED);
  EXPECT_EQ(registry_.start_session(kUid, r).error().reason, Reason::invalid_argument);
  r = run_request();
  r.set_pid(0);
  EXPECT_EQ(registry_.start_session(kUid, r).error().reason, Reason::invalid_argument);
  r = run_request();
  r.set_kind(v1::SESSION_KIND_WATCH);
  EXPECT_EQ(registry_.start_session(kUid, r).error().reason, Reason::unimplemented);
  r = run_request();
  r.set_pid(kRootPid + 1);
  EXPECT_EQ(registry_.start_session(kUid, r).error().reason, Reason::process_not_found);
  EXPECT_EQ(registry_.start_session(kUid + 1, run_request()).error().reason, Reason::not_owner);
  r = run_request();
  r.set_expected_start_time_ticks(124);  // reused PID
  EXPECT_EQ(registry_.start_session(kUid, r).error().reason, Reason::process_identity_mismatch);
  EXPECT_TRUE(kernel_.members.empty());
  EXPECT_TRUE(writes_.empty());
}

TEST_F(RegistryTest, StartSessionRegistersAndMasks) {
  auto s = registry_.start_session(kUid, run_request());
  ASSERT_TRUE(s.has_value());
  EXPECT_TRUE(session::is_valid_session_id(s->id()));
  EXPECT_EQ(s->status(), v1::SESSION_STATUS_ACTIVE);
  EXPECT_EQ(s->owner_uid(), kUid);
  EXPECT_EQ(s->root().pid(), kRootPid);
  EXPECT_EQ(s->root().start_time_ticks(), 123U);
  EXPECT_EQ(s->command_line(), "deploy '--token=***'");
  EXPECT_EQ(s->live_process_count(), 1U);
  EXPECT_EQ(kernel_.members.at(kRootPid), 1U);
  EXPECT_FALSE(s->joined_existing());
  // Root may start sessions for any user's process.
  procfs_.processes[kRootPid + 1] = {.real_uid = kUid, .start_time_ticks = 9};
  v1::StartSessionRequest other = run_request();
  other.set_pid(kRootPid + 1);
  other.set_expected_start_time_ticks(9);
  EXPECT_TRUE(registry_.start_session(0, other).has_value());
}

TEST_F(RegistryTest, RunInsideTracedTreeJoinsOuterSession) {
  auto outer = registry_.start_session(kUid, run_request());
  ASSERT_TRUE(outer.has_value());
  procfs_.processes[5000] = {.real_uid = kUid, .start_time_ticks = 200};
  kernel_.members[5000] = 1;  // a descendant registered by the fork hook
  v1::StartSessionRequest inner = run_request();
  inner.set_pid(5000);
  inner.set_expected_start_time_ticks(200);
  auto joined = registry_.start_session(kUid, inner);
  ASSERT_TRUE(joined.has_value());
  EXPECT_TRUE(joined->joined_existing());
  EXPECT_EQ(joined->id(), outer->id());
  EXPECT_EQ(registry_.active_count(), 1U);
}

TEST_F(RegistryTest, ProcessLifecycleEndsSession) {
  auto s = registry_.start_session(kUid, run_request());
  ASSERT_TRUE(s.has_value());
  constexpr std::uint64_t kChildStart = 130 * kNsPerTick;
  registry_.on_exec(exec_record(1, kRootPid, kRootStartNs, 1000, "/bin/sh",
                                std::string("sh\0-c\0echo --password hunter2\0", 30)));
  registry_.on_created(created_record(1, 4001, kChildStart, kRootPid, kRootStartNs, 2000));
  registry_.on_created(created_record(1, 4001, kChildStart, kRootPid, kRootStartNs, 2001));
  registry_.on_exec(exec_record(1, 4001, kChildStart, 3000, "/usr/bin/echo",
                                std::string("echo\0--password\0hunter2\0", 24)));
  registry_.on_exit(exit_record(1, 4001, kChildStart, 4000, 0));
  EXPECT_TRUE(registry_.is_active(s->id()));
  registry_.on_exit(exit_record(1, kRootPid, kRootStartNs, 5000, 3 << 8));

  const std::vector<v1::Event> e = events();
  ASSERT_EQ(e.size(), 5U);  // the duplicate ProcessCreated is dropped
  for (std::size_t i = 0; i < e.size(); ++i) {
    EXPECT_EQ(e[i].seq(), i + 1);
    EXPECT_EQ(e[i].session_id(), s->id());
  }
  ASSERT_TRUE(e[0].has_process_exec());  // the command's exec comes first
  EXPECT_EQ(e[0].process_exec().path(), "/bin/sh");
  EXPECT_EQ(e[0].process_exec().cwd(), "/home/demo/project");
  EXPECT_EQ(e[0].time_unix_ns(), 1'700'000'000'000'001'000);
  ASSERT_TRUE(e[1].has_process_created());
  EXPECT_EQ(e[1].process().pid(), 4001U);
  EXPECT_EQ(e[1].process().start_time_ticks(), 130U);
  EXPECT_EQ(e[1].process_created().parent().pid(), kRootPid);
  EXPECT_EQ(e[1].process_created().parent().start_time_ticks(), 123U);
  ASSERT_TRUE(e[2].has_process_exec());
  ASSERT_EQ(e[2].process_exec().argv_size(), 3);
  EXPECT_EQ(e[2].process_exec().argv(2), "***");
  EXPECT_EQ(e[3].process_exit().exit_code(), 0);
  EXPECT_EQ(e[4].process_exit().exit_code(), 3);

  const v1::Session final_state = last_state();
  EXPECT_EQ(final_state.status(), v1::SESSION_STATUS_ENDED);
  EXPECT_EQ(final_state.event_count(), 5U);
  EXPECT_EQ(final_state.live_process_count(), 0U);
  EXPECT_EQ(final_state.ended_at_unix_ns(), 1'700'000'000'000'005'000);
  EXPECT_FALSE(final_state.incomplete());
  EXPECT_FALSE(registry_.is_active(s->id()));
  EXPECT_TRUE(kernel_.removed.contains(1U));
  registry_.on_exec(exec_record(1, kRootPid, kRootStartNs, 6000, "/bin/late", ""));
  EXPECT_EQ(events().size(), 5U);  // nothing after the end
}

TEST_F(RegistryTest, SignalExit) {
  ASSERT_TRUE(registry_.start_session(kUid, run_request()).has_value());
  registry_.on_exit(exit_record(1, kRootPid, kRootStartNs, 1000, 9));
  const auto e = events();
  ASSERT_EQ(e.size(), 1U);
  EXPECT_EQ(e[0].process_exit().signal(), 9);
  EXPECT_EQ(e[0].process_exit().status_case(), v1::ProcessExit::kSignal);
}

TEST_F(RegistryTest, LossIsRecordedAndMarksIncomplete) {
  ASSERT_TRUE(registry_.start_session(kUid, run_request()).has_value());
  kernel_.drops[1] = 3;
  registry_.check_losses();
  registry_.check_losses();  // no new drops: no second Loss event
  kernel_.drops[1] = 5;
  registry_.on_exit(exit_record(1, kRootPid, kRootStartNs, 1000, 0));
  const auto e = events();
  ASSERT_EQ(e.size(), 3U);
  EXPECT_EQ(e[0].loss().dropped(), 3U);
  EXPECT_TRUE(e[1].has_process_exit());
  EXPECT_EQ(e[2].loss().dropped(), 2U);  // recorded before the session ends
  const v1::Session s = last_state();
  EXPECT_EQ(s.lost_event_count(), 5U);
  EXPECT_TRUE(s.incomplete());
  EXPECT_EQ(s.status(), v1::SESSION_STATUS_ENDED);
}

TEST_F(RegistryTest, StopFreezesAndIgnoresLaterEvents) {
  auto s = registry_.start_session(kUid, run_request());
  ASSERT_TRUE(s.has_value());
  auto stopped = registry_.stop_session(s->id());
  ASSERT_TRUE(stopped.has_value());
  EXPECT_EQ(stopped->status(), v1::SESSION_STATUS_STOPPED);
  EXPECT_EQ(stopped->live_process_count(), 1U);
  EXPECT_NE(stopped->ended_at_unix_ns(), 0);
  EXPECT_TRUE(kernel_.members.empty());
  registry_.on_exec(exec_record(1, kRootPid, kRootStartNs, 1000, "/bin/true", ""));
  EXPECT_TRUE(events().empty());
  EXPECT_FALSE(registry_.stop_session(s->id()).has_value());  // no longer active
}

TEST_F(RegistryTest, InterruptAllRefusesNewSessions) {
  ASSERT_TRUE(registry_.start_session(kUid, run_request()).has_value());
  registry_.interrupt_all();
  const v1::Session s = last_state();
  EXPECT_EQ(s.status(), v1::SESSION_STATUS_INTERRUPTED);
  EXPECT_TRUE(s.incomplete());
  EXPECT_EQ(registry_.start_session(kUid, run_request()).error().reason,
            Reason::tracing_unavailable);
}

TEST(SessionId, Uuid7Format) {
  const std::string id = session::new_session_id(1'700'000'000'000);
  EXPECT_TRUE(session::is_valid_session_id(id)) << id;
  EXPECT_EQ(id[14], '7');
  EXPECT_NE(id, session::new_session_id(1'700'000'000'000));
  EXPECT_FALSE(session::is_valid_session_id("not-a-session"));
  EXPECT_FALSE(session::is_valid_session_id("0189000000007000800000000000000000001"));
}

}  // namespace
}  // namespace agenttrace
