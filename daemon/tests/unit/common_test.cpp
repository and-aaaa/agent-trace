#include <gtest/gtest.h>

#include <cerrno>
#include <string>
#include <utility>

#include "common/error.h"
#include "common/expected.h"
#include "common/log.h"

namespace agenttrace {
namespace {

TEST(ErrorTest, ConstructionKeepsCategoryContextAndErrno) {
  const Error error(ErrorCategory::invalid_argument, "bad pid", 0);
  EXPECT_EQ(error.category(), ErrorCategory::invalid_argument);
  EXPECT_EQ(error.context(), "bad pid");
  EXPECT_EQ(error.errno_value(), 0);
}

TEST(ErrorTest, ToStringWithoutErrnoIsTheContext) {
  const Error error(ErrorCategory::internal, "queue closed");
  EXPECT_EQ(error.to_string(), "queue closed");
}

TEST(ErrorTest, ToStringWithErrnoAppendsStrerrorText) {
  const Error error = Error::from_errno(ENOENT, "open /etc/agent-trace/rules.toml");
  EXPECT_EQ(error.category(), ErrorCategory::io);
  EXPECT_EQ(error.errno_value(), ENOENT);
  EXPECT_EQ(error.to_string(), "open /etc/agent-trace/rules.toml: No such file or directory");
}

TEST(ErrorTest, FromErrnoNormalizesNegativeLibbpfStyleValues) {
  const Error error = Error::from_errno(-EPERM, "load", ErrorCategory::bpf);
  EXPECT_EQ(error.category(), ErrorCategory::bpf);
  EXPECT_EQ(error.errno_value(), EPERM);
  EXPECT_EQ(error.to_string(), "load: Operation not permitted");
}

TEST(ErrorTest, CategoryNames) {
  EXPECT_EQ(to_string(ErrorCategory::io), "io");
  EXPECT_EQ(to_string(ErrorCategory::invalid_argument), "invalid_argument");
  EXPECT_EQ(to_string(ErrorCategory::bpf), "bpf");
  EXPECT_EQ(to_string(ErrorCategory::internal), "internal");
}

Expected<int> parse_positive(int value) {
  if (value <= 0) {
    return Unexpected(Error(ErrorCategory::invalid_argument, "value must be positive"));
  }
  return value;
}

TEST(ExpectedTest, SuccessPathHoldsTheValue) {
  const Expected<int> result = parse_positive(7);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(*result, 7);
}

TEST(ExpectedTest, ErrorPathHoldsTheError) {
  const Expected<int> result = parse_positive(0);
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().category(), ErrorCategory::invalid_argument);
  EXPECT_EQ(result.error().to_string(), "value must be positive");
}

TEST(ExpectedTest, ErrorPropagatesThroughAndThen) {
  const Expected<int> result =
      parse_positive(-1).and_then([](int value) -> Expected<int> { return value * 2; });
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error().context(), "value must be positive");
}

TEST(LogTest, FormatsPrefixLevelAndMessage) {
  EXPECT_EQ(format_log_line(LogLevel::info, "probes attached"),
            "agent-traced: info: probes attached\n");
  EXPECT_EQ(format_log_line(LogLevel::warn, "slow"), "agent-traced: warn: slow\n");
  EXPECT_EQ(format_log_line(LogLevel::error, "boom"), "agent-traced: error: boom\n");
}

}  // namespace
}  // namespace agenttrace
