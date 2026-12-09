// Privileged test (run by the owner with sudo, never by an agent):
// loads the exec_count skeleton through src/probes, runs /bin/true as a child,
// and asserts that exactly one exec was recorded for the child's TGID.
#include <gtest/gtest.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>

#include "probes/exec_count_probe.h"

namespace agenttrace::probes {
namespace {

TEST(ExecCountProbeTest, RecordsExactlyOneExecForTrueChild) {
  ASSERT_EQ(geteuid(), 0U) << "this test loads BPF programs; run it with "
                              "'sudo make test-privileged'";

  set_libbpf_logging(true);
  auto probe = ExecCountProbe::load_and_attach();
  ASSERT_TRUE(probe.has_value()) << probe.error().to_string();

  const pid_t child = fork();
  ASSERT_GE(child, 0) << "fork failed";
  if (child == 0) {
    execl("/bin/true", "true", static_cast<char*>(nullptr));
    _exit(127);
  }

  int status = 0;
  ASSERT_EQ(waitpid(child, &status, 0), child);
  ASSERT_TRUE(WIFEXITED(status)) << "child did not exit normally";
  ASSERT_EQ(WEXITSTATUS(status), 0) << "/bin/true failed to run";

  const auto child_count = probe->exec_count(child);
  ASSERT_TRUE(child_count.has_value()) << child_count.error().to_string();
  EXPECT_EQ(*child_count, std::uint64_t{1});

  // Control: this test process did not exec after the attach.
  const auto self_count = probe->exec_count(getpid());
  ASSERT_TRUE(self_count.has_value()) << self_count.error().to_string();
  EXPECT_EQ(*self_count, std::uint64_t{0});
}

}  // namespace
}  // namespace agenttrace::probes
