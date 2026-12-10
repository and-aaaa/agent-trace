#include "rules/rules.h"

#include <fcntl.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "test_support.h"

namespace agenttrace {
namespace {

namespace v1 = ::agenttrace::v1;
using rules::Context;
using rules::RuleSet;

constexpr std::string_view kHome = "/home/demo";

v1::Event file_open(const std::string& path, std::uint32_t flags, std::int32_t result = 0) {
  v1::Event e;
  e.mutable_file_open()->set_path(path);
  e.mutable_file_open()->set_flags(flags);
  e.mutable_file_open()->set_result(result);
  e.mutable_file_open()->set_fd(result == 0 ? 3 : -1);
  return e;
}

std::vector<std::string> ids(const RuleSet& set, const v1::Event& event,
                             const Context& context = {
                                 .owner_home = kHome, .executable = {}, .argv = {}}) {
  std::vector<std::string> out;
  for (const rules::Rule* rule : set.match(event, context)) {
    out.push_back(rule->id);
  }
  return out;
}

RuleSet parse_ok(std::string_view text) {
  auto set = RuleSet::parse(text, "rules.toml");
  EXPECT_TRUE(set.has_value()) << set.error().to_string();
  return set.has_value() ? std::move(*set) : RuleSet{};
}

std::string parse_error(std::string_view text) {
  auto set = RuleSet::parse(text, "rules.toml");
  EXPECT_FALSE(set.has_value());
  return set.has_value() ? std::string() : set.error().to_string();
}

TEST(RulesParse, ReadsAllFields) {
  const RuleSet set = parse_ok(R"toml(
[[rule]]
id = "ssh"
description = "Read of an SSH key"
severity = "critical"
event = "file_open"
path = "~/.ssh/**"
access = "read"
executable = "/usr/bin/*"
argv = "*"
)toml");
  ASSERT_EQ(set.rules().size(), 1U);
  const rules::Rule& r = set.rules()[0];
  EXPECT_EQ(r.id, "ssh");
  EXPECT_EQ(r.description, "Read of an SSH key");
  EXPECT_EQ(r.severity, v1::SEVERITY_CRITICAL);
  EXPECT_EQ(r.event, v1::EVENT_TYPE_FILE_OPEN);
  EXPECT_EQ(r.path, "~/.ssh/**");
  EXPECT_EQ(r.access, rules::Access::read);
  EXPECT_EQ(r.line, 2);
}

TEST(RulesParse, EmptyFileHasNoRules) { EXPECT_TRUE(parse_ok("").rules().empty()); }

// REQ-ALERT-2: an invalid file reports the file, line, and reason.
TEST(RulesParse, ErrorsNameFileAndLine) {
  EXPECT_EQ(parse_error("[[rule]]\nid = \"x\"\nid = 2\n").substr(0, 12), "rules.toml:3");
  EXPECT_EQ(parse_error(R"toml([[rule]]
id = "a"
description = "d"
severity = "fatal"
event = "file_open"
)toml"),
            "rules.toml:4: severity must be info, warn, or critical");
  EXPECT_NE(parse_error(R"toml([[rule]]
id = "a"
description = "d"
severity = "warn"
event = "file_open"
colour = "red"
)toml")
                .find("rules.toml:6: unknown key 'colour'"),
            std::string::npos);
  EXPECT_NE(parse_error("[[rule]]\nid = \"a\"\nseverity = \"warn\"\nevent = \"file_open\"\n")
                .find("description"),
            std::string::npos);
  EXPECT_NE(parse_error(R"toml([[rule]]
id = "a"
description = "d"
severity = "warn"
event = "process_exit"
path = "/x"
)toml")
                .find("'path' does not apply to event 'process_exit'"),
            std::string::npos);
  EXPECT_NE(parse_error(R"toml([[rule]]
id = "a"
description = "d"
severity = "warn"
event = "file_open"

[[rule]]
id = "a"
description = "d"
severity = "warn"
event = "file_open"
)toml")
                .find("rules.toml:7: duplicate rule id 'a'"),
            std::string::npos);
  EXPECT_NE(parse_error(R"toml([[rule]]
id = "a"
description = "d"
severity = "warn"
event = "file_open"
access = "execute"
)toml")
                .find("rules.toml:6:"),
            std::string::npos);
}

TEST(RulesParse, LoadMissingFileFails) {
  EXPECT_FALSE(RuleSet::load("/nonexistent/agent-trace/rules.toml").has_value());
}

TEST(RulesMatch, HomeGlob) {
  EXPECT_TRUE(rules::home_glob_match("~/.ssh/**", "/home/demo/.ssh/id_ed25519", kHome));
  EXPECT_TRUE(rules::home_glob_match("~/.aws/credentials", "/home/demo/.aws/credentials", kHome));
  EXPECT_FALSE(rules::home_glob_match("~/.ssh/**", "/home/other/.ssh/id_ed25519", kHome));
  EXPECT_FALSE(rules::home_glob_match("~/.ssh/**", "/home/demo/.ssh/id", ""));
  EXPECT_TRUE(rules::home_glob_match("**/.env", "/srv/app/.env", kHome));
  EXPECT_TRUE(rules::home_glob_match("**/.env", "/.env", kHome));
  EXPECT_FALSE(rules::home_glob_match("**/.env", "/srv/app/.env.example", kHome));
}

TEST(RulesMatch, AccessModes) {
  const RuleSet set = parse_ok(R"toml(
[[rule]]
id = "r"
description = "d"
severity = "critical"
event = "file_open"
path = "**/.env"
access = "read"

[[rule]]
id = "w"
description = "d"
severity = "warn"
event = "file_open"
path = "**/.env"
access = "write"

[[rule]]
id = "rw"
description = "d"
severity = "info"
event = "file_open"
path = "**/.env"
access = "read_write"

[[rule]]
id = "any"
description = "d"
severity = "info"
event = "file_open"
path = "**/.env"
)toml");
  using V = std::vector<std::string>;
  EXPECT_EQ(ids(set, file_open("/p/.env", O_RDONLY)), (V{"r", "any"}));
  EXPECT_EQ(ids(set, file_open("/p/.env", O_WRONLY | O_TRUNC)), (V{"w", "any"}));
  EXPECT_EQ(ids(set, file_open("/p/.env", O_RDWR)), (V{"r", "w", "rw", "any"}));
  EXPECT_EQ(ids(set, file_open("/p/other", O_RDONLY)), V{});
  // DEC-037: only successful opens match file_open rules.
  EXPECT_EQ(ids(set, file_open("/p/.env", O_RDONLY, -ENOENT)), V{});
}

TEST(RulesMatch, EventTypeAndProcessFields) {
  const RuleSet set = parse_ok(R"toml(
[[rule]]
id = "curl-env"
description = "d"
severity = "warn"
event = "file_open"
path = "**/.env"
executable = "/usr/bin/curl"

[[rule]]
id = "exec-nc"
description = "d"
severity = "warn"
event = "process_exec"
path = "/usr/bin/nc*"
argv = "*-e*"
)toml");
  using V = std::vector<std::string>;
  const Context curl{.owner_home = kHome, .executable = "/usr/bin/curl", .argv = "curl -d @.env"};
  const Context cat{.owner_home = kHome, .executable = "/usr/bin/cat", .argv = "cat .env"};
  EXPECT_EQ(ids(set, file_open("/p/.env", O_RDONLY), curl), V{"curl-env"});
  EXPECT_EQ(ids(set, file_open("/p/.env", O_RDONLY), cat), V{});
  v1::Event exec;
  exec.mutable_process_exec()->set_path("/usr/bin/ncat");
  EXPECT_EQ(
      ids(set, exec, {.owner_home = kHome, .executable = "/usr/bin/ncat", .argv = "nc -e sh"}),
      V{"exec-nc"});
  EXPECT_EQ(ids(set, exec, {.owner_home = kHome, .executable = "/usr/bin/ncat", .argv = "nc -l"}),
            V{});
  // An event of another type never matches.
  v1::Event exit;
  exit.mutable_process_exit()->set_exit_code(0);
  EXPECT_EQ(ids(set, exit, curl), V{});
}

TEST(RulesMatch, EventTypeOfBodies) {
  v1::Event e;
  EXPECT_EQ(rules::event_type(e), v1::EVENT_TYPE_UNSPECIFIED);
  e.mutable_file_open();
  EXPECT_EQ(rules::event_type(e), v1::EVENT_TYPE_FILE_OPEN);
  e.mutable_file_io();
  EXPECT_EQ(rules::event_type(e), v1::EVENT_TYPE_FILE_IO);
  e.mutable_file_close();
  EXPECT_EQ(rules::event_type(e), v1::EVENT_TYPE_FILE_CLOSE);
}

// REQ-ALERT-4: the shipped default rules parse.
TEST(RulesDefault, PackagedRulesParse) {
  const std::filesystem::path file =
      std::filesystem::path(AGENT_TRACE_SOURCE_DIR) / "../packaging/rules.toml";
  auto set = RuleSet::load(file.string());
  ASSERT_TRUE(set.has_value()) << set.error().to_string();
  const Context ctx{.owner_home = kHome, .executable = {}, .argv = {}};
  using V = std::vector<std::string>;
  EXPECT_EQ(ids(*set, file_open("/home/demo/.ssh/id_ed25519", O_RDONLY), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.gnupg/private-keys-v1.d/k.key", O_RDONLY), ctx).size(),
            1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.aws/credentials", O_RDONLY), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.config/gcloud/credentials.db", O_RDONLY), ctx).size(),
            1U);
  EXPECT_EQ(ids(*set, file_open("/srv/app/.env", O_RDONLY), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.bashrc", O_WRONLY | O_APPEND), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.zshrc", O_RDWR), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.profile", O_WRONLY), ctx).size(), 1U);
  EXPECT_EQ(ids(*set, file_open("/home/demo/.bashrc", O_RDONLY), ctx), V{});
  bool docker = false;
  for (const rules::Rule& r : set->rules()) {
    docker =
        docker || (r.event == v1::EVENT_TYPE_UNIX_CONNECT &&
                   r.socket_path == "/var/run/docker.sock" && r.severity == v1::SEVERITY_CRITICAL);
  }
  EXPECT_TRUE(docker);
}

}  // namespace
}  // namespace agenttrace
