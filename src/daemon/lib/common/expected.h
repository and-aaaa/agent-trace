// Result type for fallible daemon operations: a value or an Error.
#pragma once

#include <expected>

#include "common/error.h"

namespace agenttrace {

template <typename T>
using Expected = std::expected<T, Error>;

using Unexpected = std::unexpected<Error>;

}  // namespace agenttrace
