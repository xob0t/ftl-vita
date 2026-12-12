// The Vita newlib heap takes a kernel mutex on every malloc and free. Reuse
// a bounded number of small C++ allocations for strings and temporary vectors.
// All pointers remain ordinary malloc blocks, including on contention.
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace {
constexpr std::size_t step = 8;
constexpr std::size_t limit = 512;
constexpr std::size_t capacity = 64;

struct Bin {
    std::atomic_flag busy = ATOMIC_FLAG_INIT;
    std::size_t count = 0;
    void* blocks[capacity];
};
constinit Bin bins[limit / step];

// At most 1,064,960 bytes of payload can be cached. Return idle blocks
// to newlib before invoking the application's allocation failure handler.
void trim() noexcept {
    for (auto& bin : bins) {
        if (!bin.busy.test_and_set(std::memory_order_acquire)) {
            while (bin.count) {
                std::free(bin.blocks[--bin.count]);
            }
            bin.busy.clear(std::memory_order_release);
        }
    }
}
} // namespace

void* operator new(std::size_t bytes) {
    if (bytes <= limit) {
        const auto index = bytes ? (bytes - 1) / step : 0;
        auto& bin = bins[index];
        if (!bin.busy.test_and_set(std::memory_order_acquire)) {
            void* cached = bin.count ? bin.blocks[--bin.count] : nullptr;
            bin.busy.clear(std::memory_order_release);
            if (cached) {
                return cached;
            }
        }
        bytes = (index + 1) * step;
    }
    if (void* block = std::malloc(bytes)) {
        return block;
    }
    trim();
    for (;;) {
        if (void* block = std::malloc(bytes)) {
            return block;
        }
        if (auto handler = std::get_new_handler()) {
            handler();
        } else {
            throw std::bad_alloc();
        }
    }
}

void operator delete(void* block, std::size_t bytes) noexcept {
    if (block && bytes && bytes <= limit) {
        auto& bin = bins[(bytes - 1) / step];
        if (!bin.busy.test_and_set(std::memory_order_acquire)) {
            if (bin.count < capacity) {
                bin.blocks[bin.count++] = block;
                block = nullptr;
            }
            bin.busy.clear(std::memory_order_release);
        }
    }
    if (block) {
        std::free(block);
    }
}

void operator delete(void* block) noexcept {
    std::free(block);
}
