#pragma once

#include <cstddef>
#include <memory_resource>
#include <vector>

namespace opt {

// Scoped arena allocator context for a single optimization run.
// Owns a pre-allocated buffer backed by std::pmr::monotonic_buffer_resource so
// Memo and Cascades task-stack allocations are O(1) bump-allocated and freed
// together on Reset() or destruction.
class OptimizationContext {
public:
    static constexpr size_t kDefaultInitialBytes = 2 * 1024 * 1024;  // 2 MB

    explicit OptimizationContext(size_t initial_bytes = kDefaultInitialBytes)
        : buffer_(initial_bytes),
          resource_(buffer_.data(), buffer_.size(), std::pmr::new_delete_resource()) {}

    OptimizationContext(const OptimizationContext&) = delete;
    OptimizationContext& operator=(const OptimizationContext&) = delete;
    OptimizationContext(OptimizationContext&&) = delete;
    OptimizationContext& operator=(OptimizationContext&&) = delete;

    std::pmr::memory_resource* Resource() noexcept { return &resource_; }

    // Releases any upstream heap blocks and resets the bump pointer to the start
    // of the pre-allocated initial buffer. Callers must destroy any objects
    // allocated from this context before calling Reset().
    void Reset() noexcept { resource_.release(); }

    size_t InitialBufferBytes() const noexcept { return buffer_.size(); }

private:
    std::vector<std::byte> buffer_;
    std::pmr::monotonic_buffer_resource resource_;
};

}  // namespace opt
