#pragma once

#include <kiln/core/detail/vector_impl.h>

namespace kiln::core {

// Array with room for N elements inline; spills to its Allocator only past N.
template <typename T, size_t N>
using SmallVector = detail::VectorImpl<T, N>;

}  // namespace kiln::core
