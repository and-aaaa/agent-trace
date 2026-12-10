// gRPC service of CON-daemon-api (the RPCs defined in the reconstructed
// proto) and the Unix-socket listener that identifies callers by
// SO_PEERCRED.
#pragma once

#include <grpcpp/grpcpp.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>

#include "agenttrace/v1/daemon.grpc.pb.h"
#include "common/expected.h"
#include "session/registry.h"
#include "store/store.h"
#include "store/writer.h"

namespace agenttrace::api {

namespace v1 = ::agenttrace::v1;

// Peer UID per accepted connection, keyed by gRPC's peer string ("fd:<n>").
class PeerTable {
 public:
  void set(int fd, std::uint32_t uid);
  [[nodiscard]] std::optional<std::uint32_t> uid(const std::string& peer) const;

 private:
  mutable std::mutex mutex_;
  std::unordered_map<std::string, std::uint32_t> uids_;
};

// Maps an ApiError to a gRPC status whose details hold a google.rpc.Status
// with one google.rpc.ErrorInfo (domain "agenttrace").
[[nodiscard]] grpc::Status to_grpc_status(const session::ApiError& error);

class DaemonService final : public v1::DaemonService::Service {
 public:
  DaemonService(session::Registry& registry, store::Store& store, store::Writer& writer,
                const PeerTable& peers, std::string version, std::int64_t started_at_unix_ns);

  grpc::Status GetDaemonStatus(grpc::ServerContext* context,
                               const v1::GetDaemonStatusRequest* request,
                               v1::DaemonStatus* response) override;

  grpc::Status StartSession(grpc::ServerContext* context, const v1::StartSessionRequest* request,
                            v1::Session* response) override;
  grpc::Status StopSession(grpc::ServerContext* context, const v1::StopSessionRequest* request,
                           v1::Session* response) override;
  grpc::Status ListSessions(grpc::ServerContext* context, const v1::ListSessionsRequest* request,
                            v1::ListSessionsResponse* response) override;
  grpc::Status GetSession(grpc::ServerContext* context, const v1::GetSessionRequest* request,
                          v1::Session* response) override;
  grpc::Status ListEvents(grpc::ServerContext* context, const v1::ListEventsRequest* request,
                          v1::ListEventsResponse* response) override;
  grpc::Status StreamEvents(grpc::ServerContext* context, const v1::StreamEventsRequest* request,
                            grpc::ServerWriter<v1::Event>* writer) override;
  grpc::Status ListOpenFiles(grpc::ServerContext* context, const v1::ListOpenFilesRequest* request,
                             v1::ListOpenFilesResponse* response) override;

  // Ends open streams (shutdown).
  void stop_streams() { stopping_ = true; }

 private:
  [[nodiscard]] std::optional<std::uint32_t> caller(grpc::ServerContext* context) const;
  // Session visible to the caller, or the error to return.
  [[nodiscard]] session::ApiResult<v1::Session> owned_session(std::uint32_t caller_uid,
                                                              const std::string& id);

  session::Registry& registry_;
  store::Store& store_;
  store::Writer& writer_;
  const PeerTable& peers_;
  std::string version_;
  std::int64_t started_at_unix_ns_;
  std::atomic<bool> stopping_{false};
};

// Listens on a Unix socket (mode 0666; access is checked per call), records
// each connection's peer UID, and hands the connection to the gRPC server.
class Listener {
 public:
  [[nodiscard]] static Expected<std::unique_ptr<Listener>> start(const std::string& socket_path,
                                                                 grpc::Server& server,
                                                                 PeerTable& peers);
  Listener(const Listener&) = delete;
  Listener& operator=(const Listener&) = delete;
  ~Listener();  // stop()

  // Stops accepting and removes the socket file.
  void stop();

 private:
  Listener(std::string path, int fd, grpc::Server& server, PeerTable& peers);
  void run();

  std::string path_;
  int fd_;
  grpc::Server& server_;
  PeerTable& peers_;
  std::atomic<bool> stopping_{false};
  std::thread thread_;
};

}  // namespace agenttrace::api
