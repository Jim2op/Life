#include <kiln/core/allocator.h>
#include <kiln/core/assert.h>

#include <cstdlib>
#include <tracy/Tracy.hpp>

namespace kiln::core {

// ---- HeapAllocator ----------------------------------------------------------------------------

void* HeapAllocator::allocate(size_t size, size_t align) {
  KILN_ASSERT(is_pow2(align));
  if (align < sizeof(void*)) align = sizeof(void*);
#if defined(_WIN32)
  void* p = _aligned_malloc(size == 0 ? 1 : size, align);
#else
  void* p = std::aligned_alloc(align, align_up(size == 0 ? 1 : size, align));
#endif
  if (p == nullptr) return nullptr;
  TracyAlloc(p, size);
  total_.fetch_add(1, std::memory_order_relaxed);
  live_count_.fetch_add(1, std::memory_order_relaxed);
  live_bytes_.fetch_add(size, std::memory_order_relaxed);
  return p;
}

void HeapAllocator::deallocate(void* ptr, size_t size) {
  if (ptr == nullptr) return;
  TracyFree(ptr);
  live_count_.fetch_sub(1, std::memory_order_relaxed);
  live_bytes_.fetch_sub(size, std::memory_order_relaxed);
#if defined(_WIN32)
  _aligned_free(ptr);
#else
  std::free(ptr);
#endif
}

HeapAllocator& default_allocator() {
  static HeapAllocator heap;
  return heap;
}

// ---- LinearAllocator --------------------------------------------------------------------------

LinearAllocator::LinearAllocator(void* buffer, size_t capacity)
    : buffer_(static_cast<unsigned char*>(buffer)), capacity_(capacity) {}

LinearAllocator::LinearAllocator(size_t capacity, Allocator& backing)
    : buffer_(static_cast<unsigned char*>(backing.allocate(capacity, 64))), capacity_(capacity), backing_(&backing) {
  KILN_ASSERT_MSG(buffer_ != nullptr, "LinearAllocator: backing allocation of %zu bytes failed", capacity);
  if (buffer_ == nullptr) capacity_ = 0;
}

LinearAllocator::~LinearAllocator() {
  if (backing_ != nullptr) backing_->deallocate(buffer_, capacity_);
}

void* LinearAllocator::allocate(size_t size, size_t align) {
  KILN_ASSERT(is_pow2(align));
  const uintptr_t base = reinterpret_cast<uintptr_t>(buffer_);
  const size_t start = align_up(base + offset_, align) - base;
  if (start > capacity_ || size > capacity_ - start) return nullptr;
  offset_ = start + size;
  return buffer_ + start;
}

void LinearAllocator::rewind(Marker m) {
  KILN_ASSERT_MSG(m <= offset_, "rewind to a marker ahead of the current offset");
  offset_ = m;
}

// ---- FrameArena -------------------------------------------------------------------------------

FrameArena::FrameArena(size_t capacity_per_frame, Allocator& backing)
    : a_(capacity_per_frame, backing), b_(capacity_per_frame, backing) {}

void FrameArena::begin_frame() {
  ++frame_;
  current().reset();
}

void* FrameArena::allocate(size_t size, size_t align) {
  void* p = current().allocate(size, align);
  if (current().used() > high_water_) high_water_ = current().used();
  return p;
}

// ---- PoolAllocator ----------------------------------------------------------------------------

PoolAllocator::PoolAllocator(size_t block_size, size_t block_align, size_t block_count, Allocator& backing)
    : backing_(backing) {
  KILN_ASSERT(is_pow2(block_align));
  block_align_ = block_align < alignof(FreeBlock) ? alignof(FreeBlock) : block_align;
  block_size_ = align_up(block_size < sizeof(FreeBlock) ? sizeof(FreeBlock) : block_size, block_align_);
  block_count_ = block_count;
  memory_ = static_cast<unsigned char*>(backing_.allocate(block_size_ * block_count_, block_align_));
  KILN_ASSERT_MSG(memory_ != nullptr, "PoolAllocator: backing allocation failed");
  if (memory_ == nullptr) block_count_ = 0;
  // Build the free list so the first allocation returns block 0.
  for (size_t i = block_count_; i-- > 0;) {
    auto* block = reinterpret_cast<FreeBlock*>(memory_ + i * block_size_);
    block->next = free_list_;
    free_list_ = block;
  }
  free_count_ = block_count_;
}

PoolAllocator::~PoolAllocator() {
  KILN_ASSERT_MSG(free_count_ == block_count_, "PoolAllocator destroyed with %zu blocks still allocated",
                  block_count_ - free_count_);
  backing_.deallocate(memory_, block_size_ * block_count_);
}

void* PoolAllocator::allocate(size_t size, size_t align) {
  KILN_ASSERT_MSG(size <= block_size_ && align <= block_align_, "PoolAllocator: request %zu/%zu exceeds block %zu/%zu",
                  size, align, block_size_, block_align_);
  (void)size;
  (void)align;
  if (free_list_ == nullptr) return nullptr;
  FreeBlock* block = free_list_;
  free_list_ = block->next;
  --free_count_;
  return block;
}

void PoolAllocator::deallocate(void* ptr, size_t /*size*/) {
  if (ptr == nullptr) return;
  KILN_ASSERT_MSG(owns(ptr), "PoolAllocator: freeing a pointer it does not own");
  auto* block = static_cast<FreeBlock*>(ptr);
  block->next = free_list_;
  free_list_ = block;
  ++free_count_;
}

bool PoolAllocator::owns(const void* ptr) const {
  const auto* p = static_cast<const unsigned char*>(ptr);
  if (p < memory_ || p >= memory_ + block_size_ * block_count_) return false;
  return static_cast<size_t>(p - memory_) % block_size_ == 0;
}

}  // namespace kiln::core
