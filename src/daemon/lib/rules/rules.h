// Alert rules (daemon.md "rules", REQ-ALERT-1..3, DECISION.md DEC-030):
// a TOML file of [[rule]] tables, validated at load with "file:line: reason"
// errors, and evaluated against every event before storage.
//
// [[rule]]
// id = "read-dotenv"
// description = "Read of a .env file"
// severity = "critical"            # info | warn | critical
// event = "file_open"              # contract EventType name
// path = "**/.env"                 # optional match fields, combined with AND
// access = "read"                  # file_open: read | write | read_write
//
// Match fields: path, executable, argv, domain, address, port, access,
// socket_path. Globs (`*`, `**`, `?`) follow store::glob_match; a leading
// `~` is the session owner's home directory.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "agenttrace/v1/daemon.pb.h"
#include "common/expected.h"

namespace agenttrace::rules {

namespace v1 = ::agenttrace::v1;

// file_open access mode. `read` matches opens that allow reading (O_RDONLY
// or O_RDWR): the file was opened readable, not necessarily read.
enum class Access : std::uint8_t { any, read, write, read_write };

struct Rule {
  std::string id;
  std::string description;
  v1::Severity severity = v1::SEVERITY_UNSPECIFIED;
  v1::EventType event = v1::EVENT_TYPE_UNSPECIFIED;
  std::optional<std::string> path;
  std::optional<std::string> executable;
  std::optional<std::string> argv;
  std::optional<std::string> domain;
  std::optional<std::string> address;
  std::optional<std::uint16_t> port;
  Access access = Access::any;
  std::optional<std::string> socket_path;
  int line = 0;
};

// What a rule sees besides the event: the session owner's home (for `~`) and
// the acting process's executable and masked argv (from its last exec).
struct Context {
  std::string_view owner_home;
  std::string_view executable;
  std::string_view argv;  // masked arguments joined with ' '
};

// Contract EventType of an event body.
[[nodiscard]] v1::EventType event_type(const v1::Event& event) noexcept;

// Glob with a leading `~` replaced by home (never matches if home is empty).
[[nodiscard]] bool home_glob_match(std::string_view pattern, std::string_view text,
                                   std::string_view home);

class RuleSet {
 public:
  // source_name is used in error messages ("<source_name>:<line>: <reason>").
  [[nodiscard]] static Expected<RuleSet> parse(std::string_view text, std::string_view source_name);
  [[nodiscard]] static Expected<RuleSet> load(const std::string& path);

  // Rules matching the event, in file order.
  [[nodiscard]] std::vector<const Rule*> match(const v1::Event& event,
                                               const Context& context) const;

  [[nodiscard]] const std::vector<Rule>& rules() const noexcept { return rules_; }

 private:
  std::vector<Rule> rules_;
};

}  // namespace agenttrace::rules
