#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "enrich/strings.h"
#include "session/procfs.h"
#include "store/glob.h"

namespace agenttrace {
namespace {

using enrich::escape_system_string;
using enrich::mask_argv;
using enrich::mask_command_line;

TEST(EscapeSystemString, KeepsValidUtf8AndEscapesTheRest) {
  EXPECT_EQ(escape_system_string("plain /tmp/a"), "plain /tmp/a");
  EXPECT_EQ(escape_system_string("caf\xC3\xA9"), "caf\xC3\xA9");
  EXPECT_EQ(escape_system_string(std::string("a\xFF"
                                             "b",
                                             3)),
            "a\\xFFb");
  EXPECT_EQ(escape_system_string("back\\slash"), "back\\\\slash");
  EXPECT_EQ(escape_system_string(std::string("\xC3", 1)), "\\xC3");    // truncated sequence
  EXPECT_EQ(escape_system_string("\xED\xA0\x80"), "\\xED\\xA0\\x80");  // surrogate
}

TEST(SplitNulSeparated, HandlesTruncatedLastArgument) {
  const std::string area("ls\0-l\0/tmp\0", 11);
  EXPECT_EQ(enrich::split_nul_separated(area), (std::vector<std::string>{"ls", "-l", "/tmp"}));
  EXPECT_EQ(enrich::split_nul_separated(std::string("echo\0hel", 8)),
            (std::vector<std::string>{"echo", "hel"}));
}

// REQ-STORE-3 acceptance example (fake values only).
TEST(MaskArgv, RequirementExample) {
  std::vector<std::string> argv{"curl", "-H", "Authorization: Bearer abc", "--token=xyz"};
  mask_argv(argv);
  EXPECT_EQ(argv, (std::vector<std::string>{"curl", "-H", "Authorization: ***", "--token=***"}));
}

TEST(MaskArgv, OptionFormsAndAwsKeys) {
  std::vector<std::string> argv{"tool",
                                "--password",
                                "fake-pass",
                                "--api-key=FAKEKEY",
                                "--secret",
                                "s3",
                                "--tokens=keep",
                                "AKIAFAKEFAKEFAKEFAKE",
                                "ZAKIAFAKEFAKEFAKEFAKE"};
  mask_argv(argv);
  EXPECT_EQ(argv,
            (std::vector<std::string>{"tool", "--password", "***", "--api-key=***", "--secret",
                                      "***", "--tokens=keep", "***", "ZAKIAFAKEFAKEFAKEFAKE"}));
}

TEST(MaskCommandLine, MasksShellQuotedLine) {
  EXPECT_EQ(mask_command_line("curl -H 'Authorization: Bearer abc' --token=xyz"),
            "curl -H 'Authorization: ***' '--token=***'");
  EXPECT_EQ(mask_command_line("echo hi"), "echo hi");
}

TEST(MaskArgv, OptionsInsideOneArgument) {
  std::vector<std::string> argv{
      "sh", "-c", "deploy --token=fake1 --secret fake2;--password=fake3 x --api-keyring=keep"};
  mask_argv(argv);
  EXPECT_EQ(argv[2], "deploy --token=*** --secret ***;--password=*** x --api-keyring=keep");
}

TEST(GlobMatch, StarDoubleStarQuestion) {
  using store::glob_match;
  EXPECT_TRUE(glob_match("/usr/bin/*", "/usr/bin/ls"));
  EXPECT_FALSE(glob_match("/usr/*", "/usr/bin/ls"));
  EXPECT_TRUE(glob_match("/usr/**", "/usr/bin/ls"));
  EXPECT_TRUE(glob_match("**/.env", "/home/demo/app/.env"));
  EXPECT_TRUE(glob_match("/bin/?s", "/bin/ls"));
  EXPECT_FALSE(glob_match("/bin/?", "/bin/ls"));
  EXPECT_TRUE(glob_match("", ""));
  EXPECT_FALSE(glob_match("", "x"));
}

TEST(ProcFsParsers, StatStartTimeAndStatusUid) {
  const std::string stat =
      "4242 (weird) name) S 1 4242 4242 0 -1 4194560 100 0 0 0 1 2 0 0 20 0 1 0 98765 1000 200";
  EXPECT_EQ(session::parse_stat_start_time(stat), 98765U);
  EXPECT_FALSE(session::parse_stat_start_time("no paren").has_value());
  EXPECT_EQ(session::parse_status_real_uid("Name:\tx\nUid:\t1000\t1000\t1000\t1000\n"), 1000U);
  EXPECT_FALSE(session::parse_status_real_uid("Name:\tx\n").has_value());
}

}  // namespace
}  // namespace agenttrace
