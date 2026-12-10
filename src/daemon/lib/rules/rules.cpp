#include "rules/rules.h"

#include <fcntl.h>

#include <array>
#include <fstream>
#include <set>
#include <sstream>
#include <toml++/toml.hpp>
#include <utility>

#include "store/glob.h"

namespace agenttrace::rules {
namespace {

struct EventName {
  std::string_view name;
  v1::EventType type;
};

constexpr std::array<EventName, 11> kEvents{{
    {"process_created", v1::EVENT_TYPE_PROCESS_CREATED},
    {"process_exec", v1::EVENT_TYPE_PROCESS_EXEC},
    {"process_exit", v1::EVENT_TYPE_PROCESS_EXIT},
    {"file_open", v1::EVENT_TYPE_FILE_OPEN},
    {"file_close", v1::EVENT_TYPE_FILE_CLOSE},
    {"file_io", v1::EVENT_TYPE_FILE_IO},
    {"file_change", v1::EVENT_TYPE_FILE_CHANGE},
    {"tcp", v1::EVENT_TYPE_TCP},
    {"udp", v1::EVENT_TYPE_UDP},
    {"dns", v1::EVENT_TYPE_DNS},
    {"unix_connect", v1::EVENT_TYPE_UNIX_CONNECT},
}};

std::string_view event_name(v1::EventType type) {
  for (const EventName& e : kEvents) {
    if (e.type == type) {
      return e.name;
    }
  }
  return "?";
}

bool is_file_event(v1::EventType t) {
  return t == v1::EVENT_TYPE_FILE_OPEN || t == v1::EVENT_TYPE_FILE_CLOSE ||
         t == v1::EVENT_TYPE_FILE_IO || t == v1::EVENT_TYPE_FILE_CHANGE;
}

// Event types a match field can apply to.
bool field_applies(std::string_view field, v1::EventType t) {
  if (field == "executable" || field == "argv") {
    return true;
  }
  if (field == "path") {
    return is_file_event(t) || t == v1::EVENT_TYPE_PROCESS_EXEC;
  }
  if (field == "access") {
    return t == v1::EVENT_TYPE_FILE_OPEN;
  }
  if (field == "domain") {
    return t == v1::EVENT_TYPE_TCP || t == v1::EVENT_TYPE_UDP || t == v1::EVENT_TYPE_DNS;
  }
  if (field == "address" || field == "port") {
    return t == v1::EVENT_TYPE_TCP || t == v1::EVENT_TYPE_UDP;
  }
  if (field == "socket_path") {
    return t == v1::EVENT_TYPE_UNIX_CONNECT;
  }
  return false;
}

class Errors {
 public:
  explicit Errors(std::string_view source) : source_(source) {}
  [[nodiscard]] Error at(int line, std::string_view reason) const {
    return Error(ErrorCategory::invalid_argument,
                 std::string(source_) + ":" + std::to_string(line) + ": " + std::string(reason));
  }

 private:
  std::string_view source_;
};

int line_of(const toml::node& node) { return static_cast<int>(node.source().begin.line); }

Expected<Rule> parse_rule(const toml::table& table, const Errors& errors) {
  Rule rule;
  rule.line = line_of(table);
  std::vector<std::pair<std::string, int>> fields;  // match fields seen, for applicability
  for (auto&& [key, value] : table) {
    const std::string k(key.str());
    const int line = line_of(value);
    auto string_value = [&]() -> Expected<std::string> {
      const auto* s = value.as_string();
      if (s == nullptr) {
        return Unexpected(errors.at(line, "'" + k + "' must be a string"));
      }
      if (s->get().empty()) {
        return Unexpected(errors.at(line, "'" + k + "' must not be empty"));
      }
      return s->get();
    };
    if (k == "id" || k == "description" || k == "severity" || k == "event" || k == "path" ||
        k == "executable" || k == "argv" || k == "domain" || k == "address" || k == "access" ||
        k == "socket_path") {
      auto text = string_value();
      if (!text) {
        return Unexpected(text.error());
      }
      if (k == "id") {
        rule.id = *text;
      } else if (k == "description") {
        rule.description = *text;
      } else if (k == "severity") {
        if (*text == "info") {
          rule.severity = v1::SEVERITY_INFO;
        } else if (*text == "warn") {
          rule.severity = v1::SEVERITY_WARN;
        } else if (*text == "critical") {
          rule.severity = v1::SEVERITY_CRITICAL;
        } else {
          return Unexpected(errors.at(line, "severity must be info, warn, or critical"));
        }
      } else if (k == "event") {
        for (const EventName& e : kEvents) {
          if (e.name == *text) {
            rule.event = e.type;
          }
        }
        if (rule.event == v1::EVENT_TYPE_UNSPECIFIED) {
          return Unexpected(errors.at(line, "unknown event type '" + *text + "'"));
        }
      } else {
        fields.emplace_back(k, line);
        if (k == "path") {
          rule.path = *text;
        } else if (k == "executable") {
          rule.executable = *text;
        } else if (k == "argv") {
          rule.argv = *text;
        } else if (k == "domain") {
          rule.domain = *text;
        } else if (k == "address") {
          rule.address = *text;
        } else if (k == "socket_path") {
          rule.socket_path = *text;
        } else if (*text == "read") {
          rule.access = Access::read;
        } else if (*text == "write") {
          rule.access = Access::write;
        } else if (*text == "read_write") {
          rule.access = Access::read_write;
        } else {
          return Unexpected(errors.at(line, "access must be read, write, or read_write"));
        }
      }
    } else if (k == "port") {
      const auto* n = value.as_integer();
      if (n == nullptr || n->get() < 1 || n->get() > 65535) {
        return Unexpected(errors.at(line, "port must be an integer from 1 to 65535"));
      }
      rule.port = static_cast<std::uint16_t>(n->get());
      fields.emplace_back(k, line);
    } else {
      return Unexpected(errors.at(line, "unknown key '" + k + "'"));
    }
  }
  for (const auto& [name, missing] : {std::pair<std::string_view, bool>{"id", rule.id.empty()},
                                      {"description", rule.description.empty()},
                                      {"severity", rule.severity == v1::SEVERITY_UNSPECIFIED},
                                      {"event", rule.event == v1::EVENT_TYPE_UNSPECIFIED}}) {
    if (missing) {
      return Unexpected(errors.at(rule.line, "rule is missing '" + std::string(name) + "'"));
    }
  }
  for (const auto& [name, line] : fields) {
    if (!field_applies(name, rule.event)) {
      return Unexpected(errors.at(line, "'" + name + "' does not apply to event '" +
                                            std::string(event_name(rule.event)) + "'"));
    }
  }
  return rule;
}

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

bool access_matches(Access access, std::uint32_t flags) {
  const std::uint32_t mode = flags & O_ACCMODE;
  switch (access) {
    case Access::any:
      return true;
    case Access::read:
      return mode == O_RDONLY || mode == O_RDWR;
    case Access::write:
      return mode == O_WRONLY || mode == O_RDWR;
    case Access::read_write:
      return mode == O_RDWR;
  }
  return false;
}

bool rule_matches(const Rule& rule, const v1::Event& event, const Context& context) {
  if (event_type(event) != rule.event) {
    return false;
  }
  // A file_open rule is about files that were opened: failed opens do not
  // match (DECISION.md DEC-037).
  if (event.has_file_open() && event.file_open().result() != 0) {
    return false;
  }
  if (rule.path.has_value()) {
    const std::string* path = event_path(event);
    if (path == nullptr || !home_glob_match(*rule.path, *path, context.owner_home)) {
      return false;
    }
  }
  if (rule.executable.has_value() &&
      !home_glob_match(*rule.executable, context.executable, context.owner_home)) {
    return false;
  }
  if (rule.argv.has_value() && !home_glob_match(*rule.argv, context.argv, context.owner_home)) {
    return false;
  }
  if (rule.access != Access::any &&
      !(event.has_file_open() && access_matches(rule.access, event.file_open().flags()))) {
    return false;
  }
  // Network and Unix-socket bodies are not produced by this build: rules with
  // these fields load but cannot match yet.
  return !(rule.domain.has_value() || rule.address.has_value() || rule.port.has_value() ||
           rule.socket_path.has_value());
}

}  // namespace

v1::EventType event_type(const v1::Event& event) noexcept {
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

bool home_glob_match(std::string_view pattern, std::string_view text, std::string_view home) {
  if (pattern.starts_with('~')) {
    const std::string_view rest = pattern.substr(1);
    if (home.empty() || !(rest.empty() || rest.starts_with('/'))) {
      return false;
    }
    std::string expanded(home);
    if (expanded.ends_with('/') && rest.starts_with('/')) {
      expanded.pop_back();
    }
    expanded += rest;
    return store::glob_match(expanded, text);
  }
  return store::glob_match(pattern, text);
}

Expected<RuleSet> RuleSet::parse(std::string_view text, std::string_view source_name) {
  const Errors errors(source_name);
  toml::table root;
  try {
    root = toml::parse(text, source_name);
  } catch (const toml::parse_error& e) {
    return Unexpected(errors.at(static_cast<int>(e.source().begin.line), e.description()));
  }
  RuleSet set;
  std::set<std::string> ids;
  for (auto&& [key, value] : root) {
    if (key.str() != "rule") {
      return Unexpected(errors.at(line_of(value), "unknown key '" + std::string(key.str()) +
                                                      "' (rules are [[rule]] tables)"));
    }
    const toml::array* array = value.as_array();
    if (array == nullptr) {
      return Unexpected(errors.at(line_of(value), "'rule' must be an array of tables ([[rule]])"));
    }
    for (const toml::node& element : *array) {
      const toml::table* table = element.as_table();
      if (table == nullptr) {
        return Unexpected(errors.at(line_of(element), "each rule must be a table"));
      }
      auto rule = parse_rule(*table, errors);
      if (!rule) {
        return Unexpected(rule.error());
      }
      if (!ids.insert(rule->id).second) {
        return Unexpected(errors.at(rule->line, "duplicate rule id '" + rule->id + "'"));
      }
      set.rules_.push_back(std::move(*rule));
    }
  }
  return set;
}

Expected<RuleSet> RuleSet::load(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return Unexpected(Error::from_errno(errno, "cannot read " + path));
  }
  std::ostringstream text;
  text << in.rdbuf();
  return parse(text.str(), path);
}

std::vector<const Rule*> RuleSet::match(const v1::Event& event, const Context& context) const {
  std::vector<const Rule*> matched;
  for (const Rule& rule : rules_) {
    if (rule_matches(rule, event, context)) {
      matched.push_back(&rule);
    }
  }
  return matched;
}

}  // namespace agenttrace::rules
