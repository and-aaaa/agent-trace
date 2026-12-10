#include "store/store.h"

#include <gtest/gtest.h>
#include <sqlite3.h>

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "store/glob.h"
#include "store/retention.h"
#include "test_support.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;
using store::Store;
using store::WriteItem;

constexpr const char* kSession = "01890000-0000-7000-8000-000000000001";

v1::Session session_row(const std::string& id, std::uint32_t owner, std::int64_t started_at) {
  v1::Session s;
  s.set_id(id);
  s.set_kind(v1::SESSION_KIND_RUN);
  s.set_status(v1::SESSION_STATUS_ACTIVE);
  s.set_owner_uid(owner);
  s.mutable_root()->set_pid(100);
  s.mutable_root()->set_start_time_ticks(5);
  s.set_command_line("echo hi");
  s.set_started_at_unix_ns(started_at);
  return s;
}

// Event seq 1..23 of mixed kinds: exec of /usr/bin/<n> (n % 3 == 0) or
// /bin/<n> (n % 3 == 1), exit (n % 3 == 2), and a Loss event at seq 10.
v1::Event make_event(std::uint64_t seq) {
  v1::Event e;
  e.set_session_id(kSession);
  e.set_seq(seq);
  e.set_time_unix_ns(static_cast<std::int64_t>(1000 + seq));
  e.mutable_process()->set_pid(static_cast<std::uint32_t>(100 + (seq % 2)));
  e.mutable_process()->set_start_time_ticks(5);
  e.set_tid(100);
  if (seq == 10) {
    e.mutable_loss()->set_dropped(2);
  } else if (seq % 3 == 0) {
    e.mutable_process_exec()->set_path("/usr/bin/tool" + std::to_string(seq));
  } else if (seq % 3 == 1) {
    e.mutable_process_exec()->set_path("/bin/tool" + std::to_string(seq));
  } else {
    e.mutable_process_exit()->set_exit_code(0);
  }
  return e;
}

class StoreTest : public ::testing::Test {
 protected:
  void SetUp() override {
    auto opened = Store::open((dir_.path() / "test.db").string());
    ASSERT_TRUE(opened.has_value()) << opened.error().to_string();
    store_ = std::move(*opened);
    std::vector<WriteItem> items;
    items.emplace_back(session_row(kSession, 1000, 1));
    for (std::uint64_t seq = 1; seq <= kEvents; ++seq) {
      items.emplace_back(make_event(seq));
    }
    ASSERT_TRUE(store_->commit(items).has_value());
  }

  // Reads every page as a client does: after_seq = last seq, while has_more.
  std::vector<std::uint64_t> read_all(const v1::EventFilter& filter, std::uint32_t page_size,
                                      int* pages = nullptr) {
    std::vector<std::uint64_t> seqs;
    std::uint64_t after = 0;
    int count = 0;
    while (true) {
      auto page = store_->list_events(kSession, filter, after, page_size);
      EXPECT_TRUE(page.has_value());
      if (!page) {
        break;
      }
      ++count;
      for (const v1::Event& e : page->events) {
        EXPECT_GT(e.seq(), after);  // only seq > after_seq
        seqs.push_back(e.seq());
      }
      if (!page->has_more) {
        break;
      }
      EXPECT_FALSE(page->events.empty());
      after = page->events.back().seq();
    }
    if (pages != nullptr) {
      *pages = count;
    }
    return seqs;
  }

  static constexpr std::uint64_t kEvents = 23;
  testing::TempDir dir_;
  std::unique_ptr<Store> store_;
};

TEST_F(StoreTest, ListEventsReturnsOnlyEventsAfterAfterSeq) {
  auto page = store_->list_events(kSession, {}, 5, 100);
  ASSERT_TRUE(page.has_value());
  ASSERT_EQ(page->events.size(), kEvents - 5);
  EXPECT_EQ(page->events.front().seq(), 6U);
  EXPECT_FALSE(page->has_more);
  auto none = store_->list_events(kSession, {}, kEvents, 100);
  ASSERT_TRUE(none.has_value());
  EXPECT_TRUE(none->events.empty());
  EXPECT_FALSE(none->has_more);
}

TEST_F(StoreTest, StoredEventRoundTrips) {
  auto page = store_->list_events(kSession, {}, 2, 1);
  ASSERT_TRUE(page.has_value());
  ASSERT_EQ(page->events.size(), 1U);
  const v1::Event expected = make_event(3);
  EXPECT_EQ(page->events[0].SerializeAsString(), expected.SerializeAsString());
}

TEST_F(StoreTest, UnfilteredPagingHasNoGapOrDuplicate) {
  for (const std::uint32_t page_size : {1U, 4U, 5U, 23U, 100U}) {
    std::vector<std::uint64_t> expected;
    for (std::uint64_t seq = 1; seq <= kEvents; ++seq) {
      expected.push_back(seq);
    }
    EXPECT_EQ(read_all({}, page_size), expected) << "page_size " << page_size;
  }
}

TEST_F(StoreTest, FilteredPagingHasNoGapOrDuplicate) {
  v1::EventFilter filter;
  filter.add_types(v1::EVENT_TYPE_PROCESS_EXEC);
  filter.set_path_glob("/usr/bin/*");
  // Matching: exec under /usr/bin (seq % 3 == 0, not 10), plus Loss (seq 10)
  // which every filter lets through.
  std::vector<std::uint64_t> expected;
  for (std::uint64_t seq = 1; seq <= kEvents; ++seq) {
    if (seq == 10 || seq % 3 == 0) {
      expected.push_back(seq);
    }
  }
  for (const std::uint32_t page_size : {1U, 2U, 3U, 8U, 100U}) {
    const std::vector<std::uint64_t> got = read_all(filter, page_size);
    EXPECT_EQ(got, expected) << "page_size " << page_size;
    EXPECT_EQ(std::set<std::uint64_t>(got.begin(), got.end()).size(), got.size());
  }
}

TEST_F(StoreTest, LastFullPageReportsNoMore) {
  v1::EventFilter filter;
  filter.add_types(v1::EVENT_TYPE_PROCESS_EXIT);  // seq % 3 == 2: 8 events, + Loss = 9
  int pages = 0;
  EXPECT_EQ(read_all(filter, 3, &pages).size(), 9U);
  EXPECT_EQ(pages, 3);  // no empty fourth page
}

TEST_F(StoreTest, ProcessFilterAndLossAlwaysIncluded) {
  v1::EventFilter filter;
  filter.mutable_process()->set_pid(101);
  filter.mutable_process()->set_start_time_ticks(5);
  for (const std::uint64_t seq : read_all(filter, 3)) {
    EXPECT_TRUE(seq % 2 == 1 || seq == 10) << seq;
  }
  v1::EventFilter alerts;
  alerts.set_alerts_only(true);  // no alerts stored: only the Loss event
  EXPECT_EQ(read_all(alerts, 10), std::vector<std::uint64_t>{10});
}

TEST(StorePageSize, ContractDefaults) {
  EXPECT_EQ(store::effective_page_size(0), 500U);
  EXPECT_EQ(store::effective_page_size(7), 7U);
  EXPECT_EQ(store::effective_page_size(9999), 5000U);
}

TEST_F(StoreTest, ListSessionsNewestFirstPerOwnerWithPaging) {
  std::vector<WriteItem> items;
  items.emplace_back(session_row("01890000-0000-7000-8000-000000000002", 1000, 2));
  items.emplace_back(session_row("01890000-0000-7000-8000-000000000003", 2000, 3));
  items.emplace_back(session_row("01890000-0000-7000-8000-000000000004", 1000, 4));
  ASSERT_TRUE(store_->commit(items).has_value());

  v1::ListSessionsRequest request;
  request.set_page_size(2);
  auto first = store_->list_sessions(1000U, request);
  ASSERT_TRUE(first.has_value());
  ASSERT_EQ(first->sessions.size(), 2U);
  EXPECT_EQ(first->sessions[0].started_at_unix_ns(), 4);
  EXPECT_EQ(first->sessions[1].started_at_unix_ns(), 2);
  ASSERT_FALSE(first->next_page_token.empty());
  request.set_page_token(first->next_page_token);
  auto second = store_->list_sessions(1000U, request);
  ASSERT_TRUE(second.has_value());
  ASSERT_EQ(second->sessions.size(), 1U);
  EXPECT_EQ(second->sessions[0].id(), kSession);
  EXPECT_TRUE(second->next_page_token.empty());

  auto all = store_->list_sessions(std::nullopt, v1::ListSessionsRequest());
  ASSERT_TRUE(all.has_value());
  EXPECT_EQ(all->sessions.size(), 4U);

  request.set_page_token("garbage");
  auto bad = store_->list_sessions(1000U, request);
  ASSERT_FALSE(bad.has_value());
  EXPECT_EQ(bad.error().category(), ErrorCategory::invalid_argument);
}

TEST_F(StoreTest, InterruptActiveAndReopen) {
  auto changed = store_->interrupt_active(99);
  ASSERT_TRUE(changed.has_value());
  EXPECT_EQ(*changed, 1);
  store_.reset();
  auto reopened = Store::open((dir_.path() / "test.db").string());
  ASSERT_TRUE(reopened.has_value());
  auto s = (*reopened)->get_session(kSession);
  ASSERT_TRUE(s.has_value() && s->has_value());
  EXPECT_EQ((*s)->status(), v1::SESSION_STATUS_INTERRUPTED);
  EXPECT_TRUE((*s)->incomplete());
  EXPECT_EQ((*s)->ended_at_unix_ns(), 99);
  auto events = (*reopened)->list_events(kSession, {}, 0, 0);
  ASSERT_TRUE(events.has_value());
  EXPECT_EQ(events->events.size(), kEvents);  // REQ-STORE-1: survives a restart
}

// REQ-ALERT-3: alerts are stored linked to their event and come back with it;
// the file body and its path survive the round trip.
// REQ-STORE-2: only sessions that ended before the cutoff go, with their
// events and alerts; recent and active sessions stay.
TEST_F(StoreTest, RetentionDeletesOnlySessionsEndedBeforeTheCutoff) {
  const auto ended = [](const std::string& id, v1::SessionStatus status, std::int64_t at) {
    v1::Session s = session_row(id, 1000, at - 10);
    s.set_status(status);
    s.set_ended_at_unix_ns(at);
    return s;
  };
  const std::string old_ended = "01890000-0000-7000-8000-0000000000a1";
  const std::string old_stopped = "01890000-0000-7000-8000-0000000000a2";
  const std::string recent = "01890000-0000-7000-8000-0000000000a3";
  std::vector<WriteItem> items;
  items.emplace_back(ended(old_ended, v1::SESSION_STATUS_ENDED, 100));
  items.emplace_back(ended(old_stopped, v1::SESSION_STATUS_STOPPED, 200));
  items.emplace_back(ended(recent, v1::SESSION_STATUS_ENDED, 9000));
  for (const std::string& id : {old_ended, recent}) {
    v1::Event e = make_event(1);
    e.set_session_id(id);
    v1::Alert* alert = e.add_alerts();
    alert->set_rule_id("secret-dotenv");
    alert->set_severity(v1::SEVERITY_CRITICAL);
    alert->set_session_id(id);
    alert->set_event_seq(1);
    items.emplace_back(e);
  }
  ASSERT_TRUE(store_->commit(items).has_value());

  auto deleted = store_->delete_ended_before(5000);
  ASSERT_TRUE(deleted.has_value()) << deleted.error().to_string();
  EXPECT_EQ(*deleted, 2);
  EXPECT_FALSE(store_->get_session(old_ended)->has_value());
  EXPECT_FALSE(store_->get_session(old_stopped)->has_value());
  ASSERT_TRUE(store_->get_session(recent)->has_value());
  EXPECT_TRUE(store_->get_session(kSession)->has_value());  // active (never ended)
  EXPECT_TRUE(store_->list_events(old_ended, {}, 0, 0)->events.empty());
  const auto kept = store_->list_events(recent, {}, 0, 0);
  ASSERT_EQ(kept->events.size(), 1U);
  EXPECT_EQ(kept->events[0].alerts_size(), 1);
  EXPECT_EQ(read_all({}, 0).size(), kEvents);
  EXPECT_EQ(*store_->delete_ended_before(5000), 0);
}

TEST(StoreRetention, ConfigValues) {
  EXPECT_EQ(*store::parse_retention_days("", "c.toml"), 30);
  EXPECT_EQ(*store::parse_retention_days("retention_days = 1\n", "c.toml"), 1);
  EXPECT_EQ(*store::parse_retention_days("retention_days = 0\nother = 'x'\n", "c.toml"), 0);
  const auto negative = store::parse_retention_days("\nretention_days = -1\n", "c.toml");
  ASSERT_FALSE(negative.has_value());
  EXPECT_NE(negative.error().to_string().find("c.toml:2"), std::string::npos);
  EXPECT_FALSE(store::parse_retention_days("retention_days = '7'\n", "c.toml").has_value());
  EXPECT_FALSE(store::parse_retention_days("retention_days = [", "c.toml").has_value());
  EXPECT_EQ(store::retention_cutoff(3 * 86'400'000'000'000LL, 1), 2 * 86'400'000'000'000LL);
}

TEST_F(StoreTest, AlertsRoundTripWithTheirEvent) {
  v1::Event e;
  e.set_session_id(kSession);
  e.set_seq(kEvents + 1);
  e.set_time_unix_ns(5000);
  e.mutable_process()->set_pid(100);
  e.mutable_process()->set_start_time_ticks(5);
  e.mutable_file_open()->set_path("/srv/app/.env");
  e.mutable_file_open()->set_flags(0);
  e.mutable_file_open()->set_fd(3);
  for (const char* id : {"secret-dotenv", "any-env"}) {
    v1::Alert* a = e.add_alerts();
    a->set_rule_id(id);
    a->set_description(std::string("desc ") + id);
    a->set_severity(v1::SEVERITY_CRITICAL);
    a->set_session_id(kSession);
    a->set_event_seq(e.seq());
    a->set_time_unix_ns(5000);
  }
  std::vector<WriteItem> items;
  items.emplace_back(e);
  ASSERT_TRUE(store_->commit(items).has_value());

  auto page = store_->list_events(kSession, {}, kEvents, 0);
  ASSERT_TRUE(page.has_value());
  ASSERT_EQ(page->events.size(), 1U);
  const v1::Event& got = page->events[0];
  ASSERT_TRUE(got.has_file_open());
  EXPECT_EQ(got.file_open().path(), "/srv/app/.env");
  EXPECT_EQ(got.file_open().fd(), 3);
  ASSERT_EQ(got.alerts_size(), 2);
  EXPECT_EQ(got.alerts(0).rule_id(), "secret-dotenv");
  EXPECT_EQ(got.alerts(0).description(), "desc secret-dotenv");
  EXPECT_EQ(got.alerts(0).severity(), v1::SEVERITY_CRITICAL);
  EXPECT_EQ(got.alerts(0).session_id(), kSession);
  EXPECT_EQ(got.alerts(0).event_seq(), kEvents + 1);
  EXPECT_EQ(got.alerts(1).rule_id(), "any-env");

  // Events without alerts have none attached; the alerts-only filter finds it.
  auto earlier = store_->list_events(kSession, {}, 0, 0);
  ASSERT_TRUE(earlier.has_value());
  for (const v1::Event& other : earlier->events) {
    if (other.seq() != kEvents + 1) {
      EXPECT_EQ(other.alerts_size(), 0);
    }
  }
  v1::EventFilter alerts_only;
  alerts_only.set_alerts_only(true);
  auto only = store_->list_events(kSession, alerts_only, 0, 0);
  ASSERT_TRUE(only.has_value());
  // Loss events are always included (ProcessFilterAndLossAlwaysIncluded).
  ASSERT_EQ(only->events.size(), 2U);
  EXPECT_TRUE(only->events[0].has_loss());
  EXPECT_EQ(only->events[1].seq(), kEvents + 1);

  // The path column is filled for file events (path filter).
  v1::EventFilter by_path;
  by_path.set_path_glob("**/.env");
  auto by = store_->list_events(kSession, by_path, 0, 0);
  ASSERT_TRUE(by.has_value());
  ASSERT_EQ(by->events.size(), 2U);
  EXPECT_TRUE(by->events[0].has_loss());
  EXPECT_EQ(by->events[1].seq(), kEvents + 1);
}

// A schema 1 database (no alerts.description) is migrated on open.
TEST(StoreMigration, Version1To2) {
  testing::TempDir dir;
  const std::string path = (dir.path() / "v1.db").string();
  sqlite3* db = nullptr;
  ASSERT_EQ(sqlite3_open(path.c_str(), &db), SQLITE_OK);
  ASSERT_EQ(sqlite3_exec(db,
                         "CREATE TABLE schema_version(version INTEGER NOT NULL);"
                         "INSERT INTO schema_version VALUES (1);"
                         "CREATE TABLE alerts(session_id TEXT NOT NULL, event_seq INTEGER NOT "
                         "NULL, rule_id TEXT NOT NULL, severity INTEGER NOT NULL, time_ns INTEGER "
                         "NOT NULL);"
                         "INSERT INTO alerts VALUES ('s', 1, 'old', 3, 7);",
                         nullptr, nullptr, nullptr),
            SQLITE_OK);
  sqlite3_close(db);
  auto opened = Store::open(path);
  ASSERT_TRUE(opened.has_value()) << opened.error().to_string();
  opened->reset();
  ASSERT_EQ(sqlite3_open(path.c_str(), &db), SQLITE_OK);
  sqlite3_stmt* stmt = nullptr;
  ASSERT_EQ(sqlite3_prepare_v2(db,
                               "SELECT (SELECT version FROM schema_version), description, rule_id "
                               "FROM alerts",
                               -1, &stmt, nullptr),
            SQLITE_OK);
  ASSERT_EQ(sqlite3_step(stmt), SQLITE_ROW);
  EXPECT_EQ(sqlite3_column_int(stmt, 0), 2);
  EXPECT_STREQ(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)), "");
  EXPECT_STREQ(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)), "old");
  sqlite3_finalize(stmt);
  sqlite3_close(db);
}

}  // namespace
}  // namespace agenttrace
