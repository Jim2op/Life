#pragma once

// Shared implementation of Array<T> (N == 0) and SmallVector<T, N> (N inline elements).
// Elements must be nothrow-move-constructible. Growth doubles capacity. No exceptions.

#include <kiln/core/allocator.h>
#include <kiln/core/assert.h>

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

namespace kiln::core::detail {

template <typename T, size_t N>
class VectorImpl {
  static_assert(std::is_nothrow_move_constructible_v<T>, "container elements must be nothrow-movable");

 public:
  static constexpr size_t npos = ~size_t{0};
  using value_type = T;
  using iterator = T*;
  using const_iterator = const T*;

  VectorImpl() : VectorImpl(default_allocator()) {}
  explicit VectorImpl(Allocator& allocator) : alloc_(&allocator), data_(inline_ptr()), capacity_(N) {}
  ~VectorImpl() {
    clear();
    release();
  }

  VectorImpl(const VectorImpl& other) : VectorImpl(*other.alloc_) { copy_from(other); }
  VectorImpl(VectorImpl&& other) noexcept : VectorImpl(*other.alloc_) { take(other); }

  VectorImpl& operator=(const VectorImpl& other) {
    if (this != &other) {
      clear();
      copy_from(other);
    }
    return *this;
  }
  VectorImpl& operator=(VectorImpl&& other) noexcept {
    if (this != &other) {
      clear();
      release();
      alloc_ = other.alloc_;
      take(other);
    }
    return *this;
  }

  // ---- access ----
  T& operator[](size_t i) {
    KILN_ASSERT_MSG(i < size_, "index %zu out of range (size %zu)", i, size_);
    return data_[i];
  }
  const T& operator[](size_t i) const {
    KILN_ASSERT_MSG(i < size_, "index %zu out of range (size %zu)", i, size_);
    return data_[i];
  }
  T& front() { return (*this)[0]; }
  T& back() { return (*this)[size_ - 1]; }
  const T& front() const { return (*this)[0]; }
  const T& back() const { return (*this)[size_ - 1]; }
  T* data() { return data_; }
  const T* data() const { return data_; }
  T* begin() { return data_; }
  T* end() { return data_ + size_; }
  const T* begin() const { return data_; }
  const T* end() const { return data_ + size_; }

  size_t size() const { return size_; }
  size_t capacity() const { return capacity_; }
  bool empty() const { return size_ == 0; }
  Allocator& allocator() const { return *alloc_; }

  // ---- modifiers ----
  void reserve(size_t new_capacity) {
    if (new_capacity > capacity_) reallocate(new_capacity);
  }

  template <typename... Args>
  T& emplace_back(Args&&... args) {
    if (size_ == capacity_) reallocate(grow(size_ + 1));
    T* slot = new (data_ + size_) T(std::forward<Args>(args)...);
    ++size_;
    return *slot;
  }
  void push_back(const T& value) {
    if (size_ == capacity_) {
      T copy(value);  // value may live inside this container
      emplace_back(std::move(copy));
    } else {
      emplace_back(value);
    }
  }
  void push_back(T&& value) { emplace_back(std::move(value)); }

  void pop_back() {
    KILN_ASSERT(size_ > 0);
    --size_;
    data_[size_].~T();
  }

  void insert(size_t index, T value) {
    KILN_ASSERT(index <= size_);
    if (index == size_) {
      emplace_back(std::move(value));
      return;
    }
    if (size_ == capacity_) reallocate(grow(size_ + 1));
    new (data_ + size_) T(std::move(data_[size_ - 1]));
    for (size_t i = size_ - 1; i > index; --i) data_[i] = std::move(data_[i - 1]);
    data_[index] = std::move(value);
    ++size_;
  }

  // Removes element `index`, keeping order. O(n).
  void erase(size_t index) {
    KILN_ASSERT(index < size_);
    for (size_t i = index; i + 1 < size_; ++i) data_[i] = std::move(data_[i + 1]);
    pop_back();
  }

  // Removes element `index` by moving the last element into it. O(1), does not keep order.
  void erase_swap(size_t index) {
    KILN_ASSERT(index < size_);
    if (index + 1 != size_) data_[index] = std::move(data_[size_ - 1]);
    pop_back();
  }

  void resize(size_t new_size) {
    if (new_size > size_) {
      reserve(new_size);
      for (size_t i = size_; i < new_size; ++i) new (data_ + i) T();
      size_ = new_size;
    } else {
      while (size_ > new_size) pop_back();
    }
  }

  void clear() {
    if constexpr (!std::is_trivially_destructible_v<T>) {
      for (size_t i = 0; i < size_; ++i) data_[i].~T();
    }
    size_ = 0;
  }

  // Releases unused heap capacity; a SmallVector moves back inline when it fits.
  void shrink_to_fit() {
    if (data_ == inline_ptr() || size_ == capacity_) return;
    if (size_ <= N) {
      T* old = data_;
      const size_t old_capacity = capacity_;
      data_ = inline_ptr();
      capacity_ = N;
      move_elements(old, data_, size_);
      alloc_->deallocate(old, old_capacity * sizeof(T));
    } else {
      reallocate(size_);
    }
  }

  size_t find(const T& value) const {
    for (size_t i = 0; i < size_; ++i) {
      if (data_[i] == value) return i;
    }
    return npos;
  }
  bool contains(const T& value) const { return find(value) != npos; }

  bool is_inline() const { return N > 0 && data_ == inline_ptr(); }

 private:
  T* inline_ptr() {
    if constexpr (N == 0) return nullptr;
    else return std::launder(reinterpret_cast<T*>(inline_storage_));
  }
  const T* inline_ptr() const { return const_cast<VectorImpl*>(this)->inline_ptr(); }

  size_t grow(size_t required) const {
    const size_t doubled = capacity_ < 4 ? 4 : capacity_ * 2;
    return doubled < required ? required : doubled;
  }

  static void move_elements(T* from, T* to, size_t count) {
    for (size_t i = 0; i < count; ++i) {
      new (to + i) T(std::move(from[i]));
      from[i].~T();
    }
  }

  void reallocate(size_t new_capacity) {
    T* fresh = static_cast<T*>(alloc_->allocate(new_capacity * sizeof(T), alignof(T)));
    KILN_ASSERT_MSG(fresh != nullptr, "container allocation of %zu elements failed", new_capacity);
    if (fresh == nullptr) return;
    move_elements(data_, fresh, size_);
    release();
    data_ = fresh;
    capacity_ = new_capacity;
  }

  void release() {
    if (data_ != inline_ptr()) alloc_->deallocate(data_, capacity_ * sizeof(T));
    data_ = inline_ptr();
    capacity_ = N;
  }

  void copy_from(const VectorImpl& other) {
    reserve(other.size_);
    for (size_t i = 0; i < other.size_; ++i) new (data_ + i) T(other.data_[i]);
    size_ = other.size_;
  }

  void take(VectorImpl& other) {
    if (other.data_ != other.inline_ptr()) {
      data_ = other.data_;
      capacity_ = other.capacity_;
      size_ = other.size_;
    } else {
      move_elements(other.data_, data_, other.size_);
      size_ = other.size_;
    }
    other.data_ = other.inline_ptr();
    other.capacity_ = N;
    other.size_ = 0;
  }

  Allocator* alloc_;
  T* data_;
  size_t size_ = 0;
  size_t capacity_;
  alignas(T) unsigned char inline_storage_[N == 0 ? 1 : N * sizeof(T)];
};

}  // namespace kiln::core::detail
