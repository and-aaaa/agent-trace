#include "api/service.h"

#include <grpcpp/server_posix.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <utility>

#include "common/log.h"
#include "google/rpc/error_details.pb.h"
#include "google/rpc/status.pb.h"

namespace agenttrace::api {
namespace {

using session::ApiError;
using session::Reason;

constexpr int kStreamPageSize = 500;
constexpr std::chrono::milliseconds kStreamWait(1000);

ApiError error(Reason reason, std::string message) {
  return ApiError{.reason = reason, .message = std::move(message), .metadata = {}};
}

struct ReasonInfo {
  const char* name;  // nullptr: no ErrorInfo
  grpc::StatusCode code;
};

ReasonInfo reason_info(Reason reason) {
  switch (reason) {
    case Reason::not_owner:
      return {"NOT_OWNER", grpc::StatusCode::PERMISSION_DENIED};
    case Reason::process_not_found:
      return {"PROCESS_NOT_FOUND", grpc::StatusCode::NOT_FOUND};
    case Reason::process_identity_mismatch:
      return {"PROCESS_IDENTITY_MISMATCH", grpc::StatusCode::FAILED_PRECONDITION};
    case Reason::process_in_session:
      return {"PROCESS_IN_SESSION", grpc::StatusCode::ALREADY_EXISTS};
    case Reason::session_not_found:
      return {"SESSION_NOT_FOUND", grpc::StatusCode::NOT_FOUND};
    case Reason::tracing_unavailable:
      return {"TRACING_UNAVAILABLE", grpc::StatusCode::UNAVAILABLE};
    case Reason::slow_consumer:
      return {"SLOW_CONSUMER", grpc::StatusCode::RESOURCE_EXHAUSTED};
    case Reason::invalid_argument:
      return {"INVALID_ARGUMENT", grpc::StatusCode::INVALID_ARGUMENT};
    case Reason::unimplemented:
      return {nullptr, grpc::StatusCode::UNIMPLEMENTED};
    case Reason::internal:
      break;
  }
  return {nullptr, grpc::StatusCode::INTERNAL};
}

ApiError internal(const Error& e) { return error(Reason::internal, e.to_string()); }

}  // namespace

void PeerTable::set(int fd, std::uint32_t uid) {
  const std::scoped_lock lock(mutex_);
  uids_["fd:" + std::to_string(fd)] = uid;
}

std::optional<std::uint32_t> PeerTable::uid(const std::string& peer) const {
  const std::scoped_lock lock(mutex_);
  const auto it = uids_.find(peer);
  if (it == uids_.end()) {
    return std::nullopt;
  }
  return it->second;
}

grpc::Status to_grpc_status(const ApiError& e) {
  const ReasonInfo info = reason_info(e.reason);
  if (info.name == nullptr) {
    return {info.code, e.message};
  }
  google::rpc::ErrorInfo error_info;
  error_info.set_domain("agenttrace");
  error_info.set_reason(info.name);
  for (const auto& [key, value] : e.metadata) {
    (*error_info.mutable_metadata())[key] = value;
  }
  google::rpc::Status status;
  status.set_code(static_cast<int>(info.code));
  status.set_message(e.message);
  status.add_details()->PackFrom(error_info);
  return {info.code, e.message, status.SerializeAsString()};
}

DaemonService::DaemonService(session::Registry& registry, store::Store& store,
                             store::Writer& writer, const PeerTable& peers, std::string version,
                             std::int64_t started_at_unix_ns)
    : registry_(registry),
      store_(store),
      writer_(writer),
      peers_(peers),
      version_(std::move(version)),
      started_at_unix_ns_(started_at_unix_ns) {}

std::optional<std::uint32_t> DaemonService::caller(grpc::ServerContext* context) const {
  return peers_.uid(context->peer());
}

session::ApiResult<v1::Session> DaemonService::owned_session(std::uint32_t caller_uid,
                                                             const std::string& id) {
  if (!session::is_valid_session_id(id)) {
    return std::unexpected(error(Reason::invalid_argument, "malformed session ID"));
  }
  auto found = store_.get_session(id);
  if (!found) {
    return std::unexpected(internal(found.error()));
  }
  // A session of another user is reported as not owned: it exists, but no
  // data of it is returned (CON-daemon-api "Visibility").
  if (!found->has_value()) {
    return std::unexpected(error(Reason::session_not_found, "no session " + id));
  }
  if (caller_uid != 0 && (*found)->owner_uid() != caller_uid) {
    return std::unexpected(error(Reason::not_owner, "session " + id + " belongs to another user"));
  }
  return **found;
}

#define AT_CALLER_OR_RETURN(var, context)                                                       \
  const auto var##_opt = caller(context);                                                       \
  if (!var##_opt.has_value()) {                                                                 \
    return grpc::Status(grpc::StatusCode::PERMISSION_DENIED, "caller credentials unavailable"); \
  }                                                                                             \
  const std::uint32_t var = *var##_opt

grpc::Status DaemonService::GetDaemonStatus(grpc::ServerContext* context,
                                            const v1::GetDaemonStatusRequest* /*request*/,
                                            v1::DaemonStatus* response) {
  AT_CALLER_OR_RETURN(uid, context);
  response->set_version(version_);
  response->set_api_version("v1");
  response->set_started_at_unix_ns(started_at_unix_ns_);
  response->set_boot_time_unix_ns(registry_.clock().boot_to_unix_ns);
  response->set_active_session_count(registry_.active_count_for(uid));
  response->set_tracing_available(registry_.accepting() && !stopping_);
  return grpc::Status::OK;
}

grpc::Status DaemonService::StartSession(grpc::ServerContext* context,
                                         const v1::StartSessionRequest* request,
                                         v1::Session* response) {
  AT_CALLER_OR_RETURN(uid, context);
  auto result = registry_.start_session(uid, *request);
  if (!result) {
    return to_grpc_status(result.error());
  }
  if (!result->joined_existing()) {
    writer_.flush();  // readable through GetSession once this returns
  }
  *response = std::move(*result);
  return grpc::Status::OK;
}

grpc::Status DaemonService::StopSession(grpc::ServerContext* context,
                                        const v1::StopSessionRequest* request,
                                        v1::Session* response) {
  AT_CALLER_OR_RETURN(uid, context);
  auto stored = owned_session(uid, request->session_id());
  if (!stored) {
    return to_grpc_status(stored.error());
  }
  if (auto stopped = registry_.stop_session(request->session_id()); stopped.has_value()) {
    writer_.flush();
    *response = std::move(*stopped);
    return grpc::Status::OK;
  }
  *response = std::move(*stored);  // already ended: unchanged
  return grpc::Status::OK;
}

grpc::Status DaemonService::ListSessions(grpc::ServerContext* context,
                                         const v1::ListSessionsRequest* request,
                                         v1::ListSessionsResponse* response) {
  AT_CALLER_OR_RETURN(uid, context);
  const std::optional<std::uint32_t> owner =
      uid == 0 ? std::nullopt : std::optional<std::uint32_t>(uid);
  auto page = store_.list_sessions(owner, *request);
  if (!page) {
    if (page.error().category() == ErrorCategory::invalid_argument) {
      return to_grpc_status(error(Reason::invalid_argument, page.error().context()));
    }
    return to_grpc_status(internal(page.error()));
  }
  for (v1::Session& s : page->sessions) {
    *response->add_sessions() = std::move(s);
  }
  response->set_next_page_token(page->next_page_token);
  return grpc::Status::OK;
}

grpc::Status DaemonService::GetSession(grpc::ServerContext* context,
                                       const v1::GetSessionRequest* request,
                                       v1::Session* response) {
  AT_CALLER_OR_RETURN(uid, context);
  auto found = owned_session(uid, request->session_id());
  if (!found) {
    return to_grpc_status(found.error());
  }
  *response = std::move(*found);
  return grpc::Status::OK;
}

grpc::Status DaemonService::ListEvents(grpc::ServerContext* context,
                                       const v1::ListEventsRequest* request,
                                       v1::ListEventsResponse* response) {
  AT_CALLER_OR_RETURN(uid, context);
  if (auto found = owned_session(uid, request->session_id()); !found) {
    return to_grpc_status(found.error());
  }
  auto page = store_.list_events(request->session_id(), request->filter(), request->after_seq(),
                                 request->page_size());
  if (!page) {
    return to_grpc_status(internal(page.error()));
  }
  for (v1::Event& e : page->events) {
    *response->add_events() = std::move(e);
  }
  response->set_has_more(page->has_more);
  return grpc::Status::OK;
}

// Open Files of a live session (REQ-FILE-4, DEC-034); empty once it ended.
grpc::Status DaemonService::ListOpenFiles(grpc::ServerContext* context,
                                          const v1::ListOpenFilesRequest* request,
                                          v1::ListOpenFilesResponse* response) {
  AT_CALLER_OR_RETURN(uid, context);
  if (auto found = owned_session(uid, request->session_id()); !found) {
    return to_grpc_status(found.error());
  }
  if (auto files = registry_.list_open_files(request->session_id()); files.has_value()) {
    for (v1::OpenFile& f : *files) {
      *response->add_files() = std::move(f);
    }
  }
  return grpc::Status::OK;
}

grpc::Status DaemonService::StreamEvents(grpc::ServerContext* context,
                                         const v1::StreamEventsRequest* request,
                                         grpc::ServerWriter<v1::Event>* writer) {
  AT_CALLER_OR_RETURN(uid, context);
  if (auto found = owned_session(uid, request->session_id()); !found) {
    return to_grpc_status(found.error());
  }
  std::uint64_t after = request->after_seq();
  // Sends what is committed, then waits for the next commit. The session's
  // final state is committed after its last event, so once it is no longer
  // ACTIVE one more read returns everything that is left.
  bool final_read = false;
  while (!context->IsCancelled() && !stopping_) {
    const std::uint64_t seen = writer_.commits();
    auto page =
        store_.list_events(request->session_id(), request->filter(), after, kStreamPageSize);
    if (!page) {
      return to_grpc_status(internal(page.error()));
    }
    for (const v1::Event& e : page->events) {
      if (!writer->Write(e)) {
        return grpc::Status::CANCELLED;
      }
      after = e.seq();
    }
    if (page->has_more) {
      continue;
    }
    if (final_read) {
      return grpc::Status::OK;
    }
    auto current = store_.get_session(request->session_id());
    if (!current) {
      return to_grpc_status(internal(current.error()));
    }
    if (current->has_value() && (*current)->status() != v1::SESSION_STATUS_ACTIVE) {
      final_read = true;
      continue;
    }
    writer_.wait_for_commit(seen, kStreamWait);
  }
  return grpc::Status::CANCELLED;
}

// --- Listener --------------------------------------------------------------

Listener::Listener(std::string path, int fd, grpc::Server& server, PeerTable& peers)
    : path_(std::move(path)), fd_(fd), server_(server), peers_(peers) {}

Listener::~Listener() { stop(); }

Expected<std::unique_ptr<Listener>> Listener::start(const std::string& socket_path,
                                                    grpc::Server& server, PeerTable& peers) {
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  if (socket_path.size() >= sizeof(address.sun_path)) {
    return Unexpected(
        Error(ErrorCategory::invalid_argument, "socket path is too long: " + socket_path));
  }
  std::memcpy(address.sun_path, socket_path.c_str(), socket_path.size() + 1);
  const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return Unexpected(Error::from_errno(errno, "cannot create the API socket"));
  }
  unlink(socket_path.c_str());  // left by a dead daemon
  if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    const int err = errno;
    close(fd);
    return Unexpected(Error::from_errno(err, "cannot bind " + socket_path));
  }
  // Every user may connect; each call is checked against the peer UID.
  if (chmod(socket_path.c_str(), 0666) != 0 || listen(fd, SOMAXCONN) != 0) {
    const int err = errno;
    close(fd);
    unlink(socket_path.c_str());
    return Unexpected(Error::from_errno(err, "cannot listen on " + socket_path));
  }
  std::unique_ptr<Listener> listener(new Listener(socket_path, fd, server, peers));
  listener->thread_ = std::thread([l = listener.get()] { l->run(); });
  return listener;
}

void Listener::run() {
  constexpr int kPollMs = 200;
  while (!stopping_) {
    pollfd pfd{.fd = fd_, .events = POLLIN, .revents = 0};
    if (::poll(&pfd, 1, kPollMs) <= 0) {
      continue;
    }
    const int client = accept4(fd_, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (client < 0) {
      continue;
    }
    ucred credentials{};
    socklen_t length = sizeof(credentials);
    if (getsockopt(client, SOL_SOCKET, SO_PEERCRED, &credentials, &length) != 0) {
      close(client);
      continue;
    }
    peers_.set(client, credentials.uid);
    grpc::AddInsecureChannelFromFd(&server_, client);  // takes ownership of client
  }
}

void Listener::stop() {
  if (stopping_.exchange(true)) {
    return;
  }
  if (thread_.joinable()) {
    thread_.join();
  }
  close(fd_);
  unlink(path_.c_str());
}

}  // namespace agenttrace::api
