// CON-daemon-api over a real Unix socket, with fake kernel and /proc. The
// caller's UID comes from SO_PEERCRED, as in the daemon.
#include <grpcpp/grpcpp.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "agenttrace/v1/daemon.grpc.pb.h"
#include "api/service.h"
#include "google/rpc/error_details.pb.h"
#include "google/rpc/status.pb.h"
#include "session/registry.h"
#include "store/store.h"
#include "store/writer.h"
#include "test_support.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;
using testing::exec_record;
using testing::exit_record;
using testing::kNsPerTick;

constexpr std::uint32_t kRootPid = 4000;

std::string error_reason(const grpc::Status& status) {
  google::rpc::Status details;
  if (!details.ParseFromString(status.error_details()) || details.details_size() != 1) {
    return "<no details>";
  }
  google::rpc::ErrorInfo info;
  if (!details.details(0).UnpackTo(&info) || info.domain() != "agenttrace") {
    return "<no ErrorInfo>";
  }
  return info.reason();
}

class ApiTest : public ::testing::Test {
 protected:
  void SetUp() override {
    uid_ = getuid();
    procfs_.processes[kRootPid] = {.real_uid = uid_, .start_time_ticks = 123};
    auto opened = store::Store::open((dir_.path() / "api.db").string());
    ASSERT_TRUE(opened.has_value());
    store_ = std::move(*opened);
    writer_ = std::make_unique<store::Writer>(*store_);
    registry_ = std::make_unique<session::Registry>(
        kernel_, procfs_, testing::test_clock(),
        [this](store::WriteItem item) { writer_->push(std::move(item)); });
    service_ = std::make_unique<api::DaemonService>(*registry_, *store_, *writer_, peers_,
                                                    "test-version", 42);
    grpc::ServerBuilder builder;
    builder.RegisterService(service_.get());
    server_ = builder.BuildAndStart();
    ASSERT_NE(server_, nullptr);
    socket_ = (dir_.path() / "agent-trace.sock").string();
    auto listener = api::Listener::start(socket_, *server_, peers_);
    ASSERT_TRUE(listener.has_value()) << listener.error().to_string();
    listener_ = std::move(*listener);
    stub_ = v1::DaemonService::NewStub(
        grpc::CreateChannel("unix:" + socket_, grpc::InsecureChannelCredentials()));
  }

  void TearDown() override {
    service_->stop_streams();
    listener_.reset();
    if (server_) {
      server_->Shutdown(std::chrono::system_clock::now() + std::chrono::seconds(1));
    }
    writer_->stop();
  }

  v1::Session start() {
    v1::StartSessionRequest request;
    request.set_kind(v1::SESSION_KIND_RUN);
    request.set_pid(kRootPid);
    request.set_expected_start_time_ticks(123);
    request.set_command_line("true");
    grpc::ClientContext context;
    v1::Session session;
    const grpc::Status status = stub_->StartSession(&context, request, &session);
    EXPECT_TRUE(status.ok()) << status.error_message();
    return session;
  }

  std::uint32_t uid_ = 0;
  testing::TempDir dir_;
  testing::FakeKernel kernel_;
  testing::FakeProcFs procfs_;
  std::unique_ptr<store::Store> store_;
  std::unique_ptr<store::Writer> writer_;
  std::unique_ptr<session::Registry> registry_;
  api::PeerTable peers_;
  std::unique_ptr<api::DaemonService> service_;
  std::unique_ptr<grpc::Server> server_;
  std::string socket_;
  std::unique_ptr<api::Listener> listener_;
  std::unique_ptr<v1::DaemonService::Stub> stub_;
};

TEST_F(ApiTest, StartGetListAndOwnership) {
  const v1::Session started = start();
  EXPECT_EQ(started.owner_uid(), uid_);  // from SO_PEERCRED

  grpc::ClientContext get_context;
  v1::GetSessionRequest get;
  get.set_session_id(started.id());
  v1::Session got;
  ASSERT_TRUE(stub_->GetSession(&get_context, get, &got).ok());
  EXPECT_EQ(got.status(), v1::SESSION_STATUS_ACTIVE);

  // A session of another user: invisible in lists, NOT_OWNER when named.
  if (uid_ != 0) {
    v1::Session foreign = started;
    foreign.set_id("01890000-0000-7000-8000-0000000000ff");
    foreign.set_owner_uid(uid_ + 1);
    std::vector<store::WriteItem> items{foreign};
    ASSERT_TRUE(store_->commit(items).has_value());
    grpc::ClientContext context;
    get.set_session_id(foreign.id());
    const grpc::Status denied = stub_->GetSession(&context, get, &got);
    EXPECT_EQ(denied.error_code(), grpc::StatusCode::PERMISSION_DENIED);
    EXPECT_EQ(error_reason(denied), "NOT_OWNER");
  }
  grpc::ClientContext list_context;
  v1::ListSessionsResponse list;
  ASSERT_TRUE(stub_->ListSessions(&list_context, v1::ListSessionsRequest(), &list).ok());
  ASSERT_EQ(list.sessions_size(), uid_ == 0 ? 2 : 1);

  grpc::ClientContext missing_context;
  get.set_session_id("01890000-0000-7000-8000-0000000000aa");
  const grpc::Status missing = stub_->GetSession(&missing_context, get, &got);
  EXPECT_EQ(missing.error_code(), grpc::StatusCode::NOT_FOUND);
  EXPECT_EQ(error_reason(missing), "SESSION_NOT_FOUND");

  grpc::ClientContext bad_context;
  get.set_session_id("bad");
  const grpc::Status bad = stub_->GetSession(&bad_context, get, &got);
  EXPECT_EQ(bad.error_code(), grpc::StatusCode::INVALID_ARGUMENT);
  EXPECT_EQ(error_reason(bad), "INVALID_ARGUMENT");
}

TEST_F(ApiTest, DaemonStatusCountsOwnActiveSessions) {
  start();
  grpc::ClientContext context;
  v1::DaemonStatus status;
  ASSERT_TRUE(stub_->GetDaemonStatus(&context, v1::GetDaemonStatusRequest(), &status).ok());
  EXPECT_EQ(status.version(), "test-version");
  EXPECT_EQ(status.api_version(), "v1");
  EXPECT_EQ(status.started_at_unix_ns(), 42);
  EXPECT_EQ(status.boot_time_unix_ns(), testing::test_clock().boot_to_unix_ns);
  EXPECT_EQ(status.active_session_count(), 1U);
  EXPECT_TRUE(status.tracing_available());
}

TEST_F(ApiTest, StartSessionErrorsCarryErrorInfo) {
  v1::StartSessionRequest request;
  request.set_kind(v1::SESSION_KIND_RUN);
  request.set_pid(kRootPid);
  request.set_expected_start_time_ticks(999);
  grpc::ClientContext context;
  v1::Session session;
  const grpc::Status status = stub_->StartSession(&context, request, &session);
  EXPECT_EQ(status.error_code(), grpc::StatusCode::FAILED_PRECONDITION);
  EXPECT_EQ(error_reason(status), "PROCESS_IDENTITY_MISMATCH");
}

TEST_F(ApiTest, EventsAreStoredListedAndStreamedUntilTheEnd) {
  const v1::Session s = start();
  // Stream from the start while events arrive.
  std::vector<std::uint64_t> streamed;
  grpc::Status stream_status;
  std::thread reader([&] {
    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(10));
    v1::StreamEventsRequest request;
    request.set_session_id(s.id());
    auto stream = stub_->StreamEvents(&context, request);
    v1::Event e;
    while (stream->Read(&e)) {
      streamed.push_back(e.seq());
    }
    stream_status = stream->Finish();
  });
  constexpr std::uint64_t kRootStartNs = 123 * kNsPerTick;
  registry_->on_exec(
      exec_record(1, kRootPid, kRootStartNs, 1000, "/usr/bin/true", std::string("true\0", 5)));
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  registry_->on_exit(exit_record(1, kRootPid, kRootStartNs, 2000, 0));
  reader.join();
  EXPECT_TRUE(stream_status.ok()) << stream_status.error_message();
  EXPECT_EQ(streamed, (std::vector<std::uint64_t>{1, 2}));

  // Reopened after the end: the full record is still there.
  grpc::ClientContext get_context;
  v1::GetSessionRequest get;
  get.set_session_id(s.id());
  v1::Session ended;
  ASSERT_TRUE(stub_->GetSession(&get_context, get, &ended).ok());
  EXPECT_EQ(ended.status(), v1::SESSION_STATUS_ENDED);
  EXPECT_EQ(ended.event_count(), 2U);

  grpc::ClientContext list_context;
  v1::ListEventsRequest list;
  list.set_session_id(s.id());
  list.set_after_seq(1);
  v1::ListEventsResponse events;
  ASSERT_TRUE(stub_->ListEvents(&list_context, list, &events).ok());
  ASSERT_EQ(events.events_size(), 1);
  EXPECT_TRUE(events.events(0).has_process_exit());
  EXPECT_FALSE(events.has_more());

  // StopSession on an ended session returns it unchanged.
  grpc::ClientContext stop_context;
  v1::StopSessionRequest stop;
  stop.set_session_id(s.id());
  v1::Session after_stop;
  ASSERT_TRUE(stub_->StopSession(&stop_context, stop, &after_stop).ok());
  EXPECT_EQ(after_stop.status(), v1::SESSION_STATUS_ENDED);
}

TEST_F(ApiTest, StopActiveSession) {
  const v1::Session s = start();
  grpc::ClientContext context;
  v1::StopSessionRequest stop;
  stop.set_session_id(s.id());
  v1::Session stopped;
  ASSERT_TRUE(stub_->StopSession(&context, stop, &stopped).ok());
  EXPECT_EQ(stopped.status(), v1::SESSION_STATUS_STOPPED);
  grpc::ClientContext get_context;
  v1::GetSessionRequest get;
  get.set_session_id(s.id());
  v1::Session got;
  ASSERT_TRUE(stub_->GetSession(&get_context, get, &got).ok());
  EXPECT_EQ(got.status(), v1::SESSION_STATUS_STOPPED);
}

}  // namespace
}  // namespace agenttrace
