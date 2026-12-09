#include "store/glob.h"

#include <cstddef>
#include <vector>

namespace agenttrace::store {

// Dynamic programming over (pattern position, text position): O(p * t),
// no recursion, so hostile patterns cannot blow the stack or take
// exponential time.
bool glob_match(std::string_view pattern, std::string_view text) {
  const std::size_t n = text.size();
  // reachable[j]: pattern prefix processed so far matches text[0, j).
  std::vector<char> reachable(n + 1, 0);
  reachable[0] = 1;
  std::size_t p = 0;
  while (p < pattern.size()) {
    std::vector<char> next(n + 1, 0);
    if (pattern[p] == '*') {
      const bool double_star = p + 1 < pattern.size() && pattern[p + 1] == '*';
      for (std::size_t j = 0; j <= n; ++j) {
        if (reachable[j] == 0) {
          continue;
        }
        next[j] = 1;
        for (std::size_t k = j; k < n; ++k) {
          if (!double_star && text[k] == '/') {
            break;
          }
          next[k + 1] = 1;
        }
      }
      p += double_star ? 2 : 1;
      while (double_star && p < pattern.size() && pattern[p] == '*') {
        ++p;  // "***" behaves like "**"
      }
    } else {
      for (std::size_t j = 0; j < n; ++j) {
        if (reachable[j] != 0 && (pattern[p] == '?' ? text[j] != '/' : pattern[p] == text[j])) {
          next[j + 1] = 1;
        }
      }
      ++p;
    }
    reachable.swap(next);
  }
  return reachable[n] != 0;
}

}  // namespace agenttrace::store
