#pragma once

#include <kiln/core/detail/vector_impl.h>

namespace kiln::core {

// Growable array that allocates only from the Allocator it was given (default_allocator() if none).
template <typename T>
using Array = detail::VectorImpl<T, 0>;

}  // namespace kiln::core
