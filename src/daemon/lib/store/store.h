// SQLite storage (daemon.md "Storage schema"): sessions and events. The
// daemon is the only writer. Every method is safe to call from any thread;
// calls are serialized on one connection.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "agenttrace/v1/daemon.pb.h"
#include "common/expected.h"

struct sqlite3;

namespace agenttrace::store {

namespace v1 = ::agenttrace::v1;

// One write: an event to append, or the latest state of a session to store.
using WriteItem = std::variant<v1::Event, v1::Session>;

inline constexpr std::uint32_t kDefaultPageSize = 500;
inline constexpr std::uint32_t kMaxPageSize = 5000;

// Contract paging rule: 0 means 500; values above 5000 become 5000.
[[nodiscard]] std::uint32_t effective_page_size(std::uint32_t requested) noexcept;

struct SessionPage {
  std::vector<v1::Session> sessions;
  std::string next_page_token;  // empty: no more pages
};

struct EventPage {
  std::vector<v1::Event> events;
  bool has_more = false;
};

class Store {
 public:
  // Opens (creating if needed) the database and applies the schema.
  [[nodiscard]] static Expected<std::unique_ptr<Store>> open(const std::string& path);

  Store(const Store&) = delete;
  Store& operator=(const Store&) = delete;
  ~Store();

  // Marks sessions left ACTIVE (daemon stopped or crashed) as INTERRUPTED and
  // incomplete, ended at now. Returns how many were changed (REQ-SESS-8).
  [[nodiscard]] Expected<int> interrupt_active(std::int64_t now_unix_ns);

  // Retention (REQ-STORE-2): deletes sessions that ended before cutoff (any
  // status but ACTIVE), with their events and alerts, in one transaction.
  // Returns how many sessions were deleted.
  [[nodiscard]] Expected<int> delete_ended_before(std::int64_t cutoff_unix_ns);

  // Applies the writes in order in one transaction.
  [[nodiscard]] Expected<void> commit(std::span<const WriteItem> items);

  [[nodiscard]] Expected<std::optional<v1::Session>> get_session(std::string_view id);

  // Newest first. owner: only that user's sessions; nullopt: all (root).
  // A malformed page token gives ErrorCategory::invalid_argument.
  [[nodiscard]] Expected<SessionPage> list_sessions(std::optional<std::uint32_t> owner,
                                                    const v1::ListSessionsRequest& request);

  // Events with seq > after_seq that match the filter (Loss events always
  // match), in seq order, at most effective_page_size(page_size).
  [[nodiscard]] Expected<EventPage> list_events(std::string_view session_id,
                                                const v1::EventFilter& filter,
                                                std::uint64_t after_seq, std::uint32_t page_size);

 private:
  explicit Store(sqlite3* db) noexcept;
  [[nodiscard]] Expected<void> exec(const char* sql);

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace agenttrace::store
