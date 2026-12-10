#include "store/store.h"

#include <sqlite3.h>

#include <charconv>
#include <cstddef>
#include <mutex>
#include <string>
#include <system_error>
#include <utility>

#include "store/glob.h"

namespace agenttrace::store {
namespace {

// 2: alerts.description (the rule's description when the alert was raised).
constexpr int kSchemaVersion = 2;

constexpr const char* kSchema = R"sql(
CREATE TABLE IF NOT EXISTS schema_version(version INTEGER NOT NULL);
CREATE TABLE IF NOT EXISTS sessions(
  id TEXT PRIMARY KEY,
  kind INTEGER NOT NULL,
  status INTEGER NOT NULL,
  owner_uid INTEGER NOT NULL,
  root_pid INTEGER NOT NULL,
  root_start_time INTEGER NOT NULL,
  command_line TEXT NOT NULL,
  started_at INTEGER NOT NULL,
  ended_at INTEGER NOT NULL,
  event_count INTEGER NOT NULL,
  alert_count INTEGER NOT NULL,
  critical_alert_count INTEGER NOT NULL DEFAULT 0,
  warn_alert_count INTEGER NOT NULL DEFAULT 0,
  lost_count INTEGER NOT NULL,
  incomplete INTEGER NOT NULL,
  live_process_count INTEGER NOT NULL);
CREATE INDEX IF NOT EXISTS sessions_by_start ON sessions(started_at, id);
CREATE TABLE IF NOT EXISTS events(
  session_id TEXT NOT NULL,
  seq INTEGER NOT NULL,
  time_ns INTEGER NOT NULL,
  pid INTEGER NOT NULL,
  start_time INTEGER NOT NULL,
  tid INTEGER NOT NULL,
  type INTEGER NOT NULL,
  path TEXT,
  domain TEXT,
  payload BLOB NOT NULL,
  PRIMARY KEY(session_id, seq)) WITHOUT ROWID;
CREATE INDEX IF NOT EXISTS events_by_type ON events(session_id, type);
CREATE TABLE IF NOT EXISTS alerts(
  session_id TEXT NOT NULL,
  event_seq INTEGER NOT NULL,
  rule_id TEXT NOT NULL,
  severity INTEGER NOT NULL,
  time_ns INTEGER NOT NULL,
  description TEXT NOT NULL DEFAULT '');
CREATE INDEX IF NOT EXISTS alerts_by_event ON alerts(session_id, event_seq);
)sql";

constexpr const char* kSessionColumns =
    "id, kind, status, owner_uid, root_pid, root_start_time, command_line, started_at, ended_at, "
    "event_count, alert_count, lost_count, incomplete, live_process_count";

class Statement {
 public:
  Statement() = default;
  Statement(const Statement&) = delete;
  Statement& operator=(const Statement&) = delete;
  ~Statement() { sqlite3_finalize(stmt_); }

  [[nodiscard]] int prepare(sqlite3* db, std::string_view sql) {
    return sqlite3_prepare_v2(db, sql.data(), static_cast<int>(sql.size()), &stmt_, nullptr);
  }
  [[nodiscard]] sqlite3_stmt* get() const noexcept { return stmt_; }

 private:
  sqlite3_stmt* stmt_ = nullptr;
};

void bind_text(sqlite3_stmt* stmt, int index, std::string_view text) {
  sqlite3_bind_text(stmt, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT);
}

std::string column_text(sqlite3_stmt* stmt, int column) {
  const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, column));
  return text == nullptr ? std::string() : std::string(text);
}

void glob_function(sqlite3_context* context, int argc, sqlite3_value** argv) {
  if (argc != 2 || sqlite3_value_type(argv[0]) == SQLITE_NULL ||
      sqlite3_value_type(argv[1]) == SQLITE_NULL) {
    sqlite3_result_int(context, 0);
    return;
  }
  const auto* pattern = reinterpret_cast<const char*>(sqlite3_value_text(argv[0]));
  const auto* text = reinterpret_cast<const char*>(sqlite3_value_text(argv[1]));
  const std::string_view p(pattern, static_cast<std::size_t>(sqlite3_value_bytes(argv[0])));
  const std::string_view t(text, static_cast<std::size_t>(sqlite3_value_bytes(argv[1])));
  sqlite3_result_int(context, glob_match(p, t) ? 1 : 0);
}

v1::Session read_session(sqlite3_stmt* stmt) {
  v1::Session s;
  s.set_id(column_text(stmt, 0));
  s.set_kind(static_cast<v1::SessionKind>(sqlite3_column_int(stmt, 1)));
  s.set_status(static_cast<v1::SessionStatus>(sqlite3_column_int(stmt, 2)));
  s.set_owner_uid(static_cast<std::uint32_t>(sqlite3_column_int64(stmt, 3)));
  s.mutable_root()->set_pid(static_cast<std::uint32_t>(sqlite3_column_int64(stmt, 4)));
  s.mutable_root()->set_start_time_ticks(static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 5)));
  s.set_command_line(column_text(stmt, 6));
  s.set_started_at_unix_ns(sqlite3_column_int64(stmt, 7));
  s.set_ended_at_unix_ns(sqlite3_column_int64(stmt, 8));
  s.set_event_count(static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 9)));
  s.set_alert_count(static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 10)));
  s.set_lost_event_count(static_cast<std::uint64_t>(sqlite3_column_int64(stmt, 11)));
  s.set_incomplete(sqlite3_column_int(stmt, 12) != 0);
  s.set_live_process_count(static_cast<std::uint32_t>(sqlite3_column_int64(stmt, 13)));
  return s;
}

v1::EventType event_type(const v1::Event& event) {
  switch (event.body_case()) {
    case v1::Event::kProcessCreated:
      return v1::EVENT_TYPE_PROCESS_CREATED;
    case v1::Event::kProcessExec:
      return v1::EVENT_TYPE_PROCESS_EXEC;
    case v1::Event::kProcessExit:
      return v1::EVENT_TYPE_PROCESS_EXIT;
    case v1::Event::kFileOpen:
      return v1::EVENT_TYPE_FILE_OPEN;
    case v1::Event::kFileClose:
      return v1::EVENT_TYPE_FILE_CLOSE;
    case v1::Event::kFileIo:
      return v1::EVENT_TYPE_FILE_IO;
    case v1::Event::kFileChange:
      return v1::EVENT_TYPE_FILE_CHANGE;
    case v1::Event::kLoss:
      return v1::EVENT_TYPE_LOSS;
    case v1::Event::BODY_NOT_SET:
      break;
  }
  return v1::EVENT_TYPE_UNSPECIFIED;
}

// Path of the events that have one (path_glob filter, REQ-DASH-3).
const std::string* event_path(const v1::Event& event) {
  switch (event.body_case()) {
    case v1::Event::kProcessExec:
      return &event.process_exec().path();
    case v1::Event::kFileOpen:
      return &event.file_open().path();
    case v1::Event::kFileClose:
      return &event.file_close().path();
    case v1::Event::kFileIo:
      return &event.file_io().path();
    case v1::Event::kFileChange:
      return &event.file_change().path();
    default:
      return nullptr;
  }
}

// Page token of ListSessions: "<started_at_unix_ns>.<id>" of the last session
// returned.
bool parse_session_token(std::string_view token, std::int64_t& started_at, std::string& id) {
  const std::size_t dot = token.find('.');
  if (dot == std::string_view::npos || dot == 0 || dot + 1 >= token.size()) {
    return false;
  }
  const auto [end, ec] = std::from_chars(token.data(), token.data() + dot, started_at);
  if (ec != std::errc() || end != token.data() + dot) {
    return false;
  }
  id = std::string(token.substr(dot + 1));
  return true;
}

}  // namespace

std::uint32_t effective_page_size(std::uint32_t requested) noexcept {
  if (requested == 0) {
    return kDefaultPageSize;
  }
  return requested > kMaxPageSize ? kMaxPageSize : requested;
}

struct Store::Impl {
  sqlite3* db = nullptr;
  std::mutex mutex;

  [[nodiscard]] Error sql_error(std::string_view what) const {
    return Error(ErrorCategory::io, std::string(what) + ": " + sqlite3_errmsg(db));
  }
};

Store::Store(sqlite3* db) noexcept : impl_(std::make_unique<Impl>()) { impl_->db = db; }

Store::~Store() {
  if (impl_) {
    sqlite3_close_v2(impl_->db);
  }
}

Expected<void> Store::exec(const char* sql) {
  char* message = nullptr;
  if (sqlite3_exec(impl_->db, sql, nullptr, nullptr, &message) != SQLITE_OK) {
    std::string text = message == nullptr ? "unknown error" : message;
    sqlite3_free(message);
    return Unexpected(Error(ErrorCategory::io, "database error: " + text));
  }
  return {};
}

Expected<std::unique_ptr<Store>> Store::open(const std::string& path) {
  sqlite3* db = nullptr;
  const int rc = sqlite3_open_v2(
      path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
  if (rc != SQLITE_OK) {
    std::string message = db == nullptr ? "out of memory" : sqlite3_errmsg(db);
    sqlite3_close_v2(db);
    return Unexpected(Error(ErrorCategory::io, "cannot open database " + path + ": " + message));
  }
  std::unique_ptr<Store> store(new Store(db));
  sqlite3_busy_timeout(db, 5000);
  if (sqlite3_create_function(db, "at_glob", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr,
                              glob_function, nullptr, nullptr) != SQLITE_OK) {
    return Unexpected(store->impl_->sql_error("cannot register at_glob"));
  }
  for (const char* sql : {"PRAGMA journal_mode=WAL;", "PRAGMA synchronous=NORMAL;", kSchema}) {
    if (auto result = store->exec(sql); !result) {
      return Unexpected(result.error());
    }
  }
  Statement version;
  if (version.prepare(db, "SELECT version FROM schema_version") != SQLITE_OK) {
    return Unexpected(store->impl_->sql_error("cannot read schema_version"));
  }
  if (sqlite3_step(version.get()) == SQLITE_ROW) {
    int found = sqlite3_column_int(version.get(), 0);
    if (found == 1) {
      // Migration 1 -> 2.
      if (auto result = store->exec("BEGIN IMMEDIATE; ALTER TABLE alerts ADD COLUMN description "
                                    "TEXT NOT NULL DEFAULT ''; "
                                    "UPDATE schema_version SET version = 2; COMMIT;");
          !result) {
        return Unexpected(result.error());
      }
      found = 2;
    }
    if (found != kSchemaVersion) {
      return Unexpected(Error(ErrorCategory::io, "unsupported database schema version " +
                                                     std::to_string(found) + " in " + path));
    }
  } else if (auto result = store->exec("INSERT INTO schema_version(version) VALUES (2);");
             !result) {
    return Unexpected(result.error());
  }
  return store;
}

Expected<int> Store::interrupt_active(std::int64_t now_unix_ns) {
  const std::scoped_lock lock(impl_->mutex);
  Statement stmt;
  if (stmt.prepare(impl_->db,
                   "UPDATE sessions SET status = ?1, incomplete = 1, ended_at = ?2 "
                   "WHERE status = ?3") != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare interrupt"));
  }
  sqlite3_bind_int(stmt.get(), 1, v1::SESSION_STATUS_INTERRUPTED);
  sqlite3_bind_int64(stmt.get(), 2, now_unix_ns);
  sqlite3_bind_int(stmt.get(), 3, v1::SESSION_STATUS_ACTIVE);
  if (sqlite3_step(stmt.get()) != SQLITE_DONE) {
    return Unexpected(impl_->sql_error("cannot mark sessions interrupted"));
  }
  return sqlite3_changes(impl_->db);
}

Expected<int> Store::delete_ended_before(std::int64_t cutoff_unix_ns) {
  const std::scoped_lock lock(impl_->mutex);
  const std::string old =
      "SELECT id FROM sessions WHERE status != " + std::to_string(v1::SESSION_STATUS_ACTIVE) +
      " AND ended_at > 0 AND ended_at < " + std::to_string(cutoff_unix_ns);
  if (auto begun = exec("BEGIN IMMEDIATE;"); !begun) {
    return Unexpected(begun.error());
  }
  const std::string sql = "DELETE FROM events WHERE session_id IN (" + old +
                          "); DELETE FROM alerts WHERE session_id IN (" + old +
                          "); DELETE FROM sessions WHERE id IN (" + old + ");";
  auto deleted = exec(sql.c_str());
  if (!deleted) {
    static_cast<void>(exec("ROLLBACK;"));
    return Unexpected(deleted.error());
  }
  const int sessions = sqlite3_changes(impl_->db);
  if (auto committed = exec("COMMIT;"); !committed) {
    return Unexpected(committed.error());
  }
  return sessions;
}

Expected<void> Store::commit(std::span<const WriteItem> items) {
  const std::scoped_lock lock(impl_->mutex);
  Statement insert_event;
  Statement insert_alert;
  Statement upsert_session;
  if (insert_alert.prepare(impl_->db,
                           "INSERT INTO alerts(session_id, event_seq, rule_id, severity, time_ns, "
                           "description) VALUES (?1,?2,?3,?4,?5,?6)") != SQLITE_OK ||
      insert_event.prepare(
          impl_->db,
          "INSERT INTO events(session_id, seq, time_ns, pid, start_time, tid, "
          "type, path, domain, payload) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,NULL,?9)") != SQLITE_OK ||
      upsert_session.prepare(
          impl_->db,
          "INSERT INTO sessions(id, kind, status, owner_uid, root_pid, root_start_time, "
          "command_line, started_at, ended_at, event_count, alert_count, lost_count, incomplete, "
          "live_process_count) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14) "
          "ON CONFLICT(id) DO UPDATE SET status=?3, ended_at=?9, event_count=?10, "
          "alert_count=?11, lost_count=?12, incomplete=?13, live_process_count=?14") != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare writes"));
  }
  if (auto result = exec("BEGIN IMMEDIATE;"); !result) {
    return result;
  }
  for (const WriteItem& item : items) {
    int rc = SQLITE_DONE;
    if (const auto* event = std::get_if<v1::Event>(&item)) {
      sqlite3_stmt* s = insert_event.get();
      sqlite3_reset(s);
      // The payload keeps the body only: header fields have columns and
      // alerts have their own table.
      v1::Event body_only = *event;
      body_only.clear_session_id();
      body_only.clear_seq();
      body_only.clear_time_unix_ns();
      body_only.clear_process();
      body_only.clear_tid();
      body_only.clear_alerts();
      const std::string payload = body_only.SerializeAsString();
      bind_text(s, 1, event->session_id());
      sqlite3_bind_int64(s, 2, static_cast<sqlite3_int64>(event->seq()));
      sqlite3_bind_int64(s, 3, event->time_unix_ns());
      sqlite3_bind_int64(s, 4, event->process().pid());
      sqlite3_bind_int64(s, 5, static_cast<sqlite3_int64>(event->process().start_time_ticks()));
      sqlite3_bind_int64(s, 6, event->tid());
      sqlite3_bind_int(s, 7, event_type(*event));
      if (const std::string* path = event_path(*event); path != nullptr) {
        bind_text(s, 8, *path);
      } else {
        sqlite3_bind_null(s, 8);
      }
      sqlite3_bind_blob(s, 9, payload.data(), static_cast<int>(payload.size()), SQLITE_TRANSIENT);
      rc = sqlite3_step(s);
      for (int i = 0; rc == SQLITE_DONE && i < event->alerts_size(); ++i) {
        const v1::Alert& alert = event->alerts(i);
        sqlite3_stmt* a = insert_alert.get();
        sqlite3_reset(a);
        bind_text(a, 1, event->session_id());
        sqlite3_bind_int64(a, 2, static_cast<sqlite3_int64>(event->seq()));
        bind_text(a, 3, alert.rule_id());
        sqlite3_bind_int(a, 4, alert.severity());
        sqlite3_bind_int64(a, 5, alert.time_unix_ns());
        bind_text(a, 6, alert.description());
        rc = sqlite3_step(a);
      }
    } else {
      const auto& session = std::get<v1::Session>(item);
      sqlite3_stmt* s = upsert_session.get();
      sqlite3_reset(s);
      bind_text(s, 1, session.id());
      sqlite3_bind_int(s, 2, session.kind());
      sqlite3_bind_int(s, 3, session.status());
      sqlite3_bind_int64(s, 4, session.owner_uid());
      sqlite3_bind_int64(s, 5, session.root().pid());
      sqlite3_bind_int64(s, 6, static_cast<sqlite3_int64>(session.root().start_time_ticks()));
      bind_text(s, 7, session.command_line());
      sqlite3_bind_int64(s, 8, session.started_at_unix_ns());
      sqlite3_bind_int64(s, 9, session.ended_at_unix_ns());
      sqlite3_bind_int64(s, 10, static_cast<sqlite3_int64>(session.event_count()));
      sqlite3_bind_int64(s, 11, static_cast<sqlite3_int64>(session.alert_count()));
      sqlite3_bind_int64(s, 12, static_cast<sqlite3_int64>(session.lost_event_count()));
      sqlite3_bind_int(s, 13, session.incomplete() ? 1 : 0);
      sqlite3_bind_int64(s, 14, session.live_process_count());
      rc = sqlite3_step(s);
    }
    if (rc != SQLITE_DONE) {
      Error error = impl_->sql_error("cannot write");
      static_cast<void>(exec("ROLLBACK;"));
      return Unexpected(std::move(error));
    }
  }
  return exec("COMMIT;");
}

Expected<std::optional<v1::Session>> Store::get_session(std::string_view id) {
  const std::scoped_lock lock(impl_->mutex);
  Statement stmt;
  const std::string sql = std::string("SELECT ") + kSessionColumns + " FROM sessions WHERE id = ?1";
  if (stmt.prepare(impl_->db, sql) != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare session query"));
  }
  bind_text(stmt.get(), 1, id);
  const int rc = sqlite3_step(stmt.get());
  if (rc == SQLITE_ROW) {
    return std::optional<v1::Session>(read_session(stmt.get()));
  }
  if (rc != SQLITE_DONE) {
    return Unexpected(impl_->sql_error("cannot read session"));
  }
  return std::optional<v1::Session>();
}

Expected<SessionPage> Store::list_sessions(std::optional<std::uint32_t> owner,
                                           const v1::ListSessionsRequest& request) {
  std::int64_t token_started_at = 0;
  std::string token_id;
  const bool has_token = !request.page_token().empty();
  if (has_token && !parse_session_token(request.page_token(), token_started_at, token_id)) {
    return Unexpected(Error(ErrorCategory::invalid_argument, "malformed page token"));
  }
  std::string sql = std::string("SELECT ") + kSessionColumns + " FROM sessions WHERE 1";
  if (owner.has_value()) {
    sql += " AND owner_uid = ?1";
  }
  if (request.started_after_unix_ns() != 0) {
    sql += " AND started_at > ?2";
  }
  if (request.started_before_unix_ns() != 0) {
    sql += " AND started_at < ?3";
  }
  if (has_token) {
    sql += " AND (started_at < ?4 OR (started_at = ?4 AND id < ?5))";
  }
  if (request.statuses_size() > 0) {
    sql += " AND status IN (";
    for (int i = 0; i < request.statuses_size(); ++i) {
      sql += (i == 0 ? "" : ",") + std::to_string(static_cast<int>(request.statuses(i)));
    }
    sql += ")";
  }
  sql += " ORDER BY started_at DESC, id DESC LIMIT ?6";
  const std::uint32_t page_size = effective_page_size(request.page_size());

  const std::scoped_lock lock(impl_->mutex);
  Statement stmt;
  if (stmt.prepare(impl_->db, sql) != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare session list"));
  }
  sqlite3_stmt* s = stmt.get();
  if (owner.has_value()) {
    sqlite3_bind_int64(s, 1, *owner);
  }
  sqlite3_bind_int64(s, 2, request.started_after_unix_ns());
  sqlite3_bind_int64(s, 3, request.started_before_unix_ns());
  sqlite3_bind_int64(s, 4, token_started_at);
  bind_text(s, 5, token_id);
  sqlite3_bind_int64(s, 6, static_cast<sqlite3_int64>(page_size) + 1);
  SessionPage page;
  int rc = SQLITE_ROW;
  while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
    page.sessions.push_back(read_session(s));
  }
  if (rc != SQLITE_DONE) {
    return Unexpected(impl_->sql_error("cannot list sessions"));
  }
  if (page.sessions.size() > page_size) {
    page.sessions.pop_back();
    const v1::Session& last = page.sessions.back();
    page.next_page_token = std::to_string(last.started_at_unix_ns()) + "." + last.id();
  }
  return page;
}

Expected<EventPage> Store::list_events(std::string_view session_id, const v1::EventFilter& filter,
                                       std::uint64_t after_seq, std::uint32_t page_size) {
  std::string sql =
      "SELECT seq, time_ns, pid, start_time, tid, payload FROM events e "
      "WHERE session_id = ?1 AND seq > ?2 AND (type = " +
      std::to_string(static_cast<int>(v1::EVENT_TYPE_LOSS)) + " OR (1";
  if (filter.types_size() > 0) {
    sql += " AND type IN (";
    for (int i = 0; i < filter.types_size(); ++i) {
      sql += (i == 0 ? "" : ",") + std::to_string(static_cast<int>(filter.types(i)));
    }
    sql += ")";
  }
  if (filter.has_process()) {
    sql += " AND pid = ?3 AND start_time = ?4";
  }
  if (!filter.path_glob().empty()) {
    sql += " AND path IS NOT NULL AND at_glob(?5, path)";
  }
  if (!filter.domain_glob().empty()) {
    sql += " AND domain IS NOT NULL AND at_glob(?6, domain)";
  }
  if (filter.alerts_only()) {
    sql +=
        " AND EXISTS (SELECT 1 FROM alerts a WHERE a.session_id = e.session_id "
        "AND a.event_seq = e.seq)";
  }
  sql += ")) ORDER BY seq LIMIT ?7";
  const std::uint32_t limit = effective_page_size(page_size);

  const std::scoped_lock lock(impl_->mutex);
  Statement stmt;
  if (stmt.prepare(impl_->db, sql) != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare event list"));
  }
  sqlite3_stmt* s = stmt.get();
  bind_text(s, 1, session_id);
  sqlite3_bind_int64(s, 2, static_cast<sqlite3_int64>(after_seq));
  sqlite3_bind_int64(s, 3, filter.process().pid());
  sqlite3_bind_int64(s, 4, static_cast<sqlite3_int64>(filter.process().start_time_ticks()));
  bind_text(s, 5, filter.path_glob());
  bind_text(s, 6, filter.domain_glob());
  sqlite3_bind_int64(s, 7, static_cast<sqlite3_int64>(limit) + 1);
  EventPage page;
  int rc = SQLITE_ROW;
  while ((rc = sqlite3_step(s)) == SQLITE_ROW) {
    v1::Event event;
    const void* payload = sqlite3_column_blob(s, 5);
    const int payload_size = sqlite3_column_bytes(s, 5);
    if (payload_size > 0 && !event.ParseFromArray(payload, payload_size)) {
      return Unexpected(Error(ErrorCategory::internal, "corrupt event payload"));
    }
    event.set_session_id(std::string(session_id));
    event.set_seq(static_cast<std::uint64_t>(sqlite3_column_int64(s, 0)));
    event.set_time_unix_ns(sqlite3_column_int64(s, 1));
    event.mutable_process()->set_pid(static_cast<std::uint32_t>(sqlite3_column_int64(s, 2)));
    event.mutable_process()->set_start_time_ticks(
        static_cast<std::uint64_t>(sqlite3_column_int64(s, 3)));
    event.set_tid(static_cast<std::uint32_t>(sqlite3_column_int64(s, 4)));
    page.events.push_back(std::move(event));
  }
  if (rc != SQLITE_DONE) {
    return Unexpected(impl_->sql_error("cannot list events"));
  }
  if (page.events.size() > limit) {
    page.events.pop_back();
    page.has_more = true;
  }
  if (page.events.empty()) {
    return page;
  }
  // Alerts linked to the returned events (REQ-ALERT-3), in insertion order.
  Statement alerts;
  if (alerts.prepare(impl_->db,
                     "SELECT event_seq, rule_id, severity, time_ns, description FROM alerts "
                     "WHERE session_id = ?1 AND event_seq BETWEEN ?2 AND ?3 "
                     "ORDER BY event_seq, rowid") != SQLITE_OK) {
    return Unexpected(impl_->sql_error("cannot prepare alert query"));
  }
  sqlite3_stmt* a = alerts.get();
  bind_text(a, 1, session_id);
  sqlite3_bind_int64(a, 2, static_cast<sqlite3_int64>(page.events.front().seq()));
  sqlite3_bind_int64(a, 3, static_cast<sqlite3_int64>(page.events.back().seq()));
  std::size_t next = 0;
  while ((rc = sqlite3_step(a)) == SQLITE_ROW) {
    const auto seq = static_cast<std::uint64_t>(sqlite3_column_int64(a, 0));
    while (next < page.events.size() && page.events[next].seq() < seq) {
      ++next;
    }
    if (next == page.events.size()) {
      break;
    }
    if (page.events[next].seq() != seq) {
      continue;  // event filtered out of this page
    }
    v1::Alert* alert = page.events[next].add_alerts();
    alert->set_rule_id(column_text(a, 1));
    alert->set_severity(static_cast<v1::Severity>(sqlite3_column_int(a, 2)));
    alert->set_time_unix_ns(sqlite3_column_int64(a, 3));
    alert->set_description(column_text(a, 4));
    alert->set_session_id(std::string(session_id));
    alert->set_event_seq(seq);
  }
  if (rc != SQLITE_DONE && rc != SQLITE_ROW) {
    return Unexpected(impl_->sql_error("cannot read alerts"));
  }
  return page;
}

}  // namespace agenttrace::store
