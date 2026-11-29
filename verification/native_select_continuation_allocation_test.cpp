// Host-only regression: counts ordinary replaceable C++ new/new[] calls.
// Does not measure malloc, aligned allocation, exception paths or guest code.
#include "oreslang/runtime/NativeSelectContinuationFence.hpp"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>

static std::atomic<std::size_t> allocations{0};
void* operator new(std::size_t size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
#if defined(__GNUC__)
__attribute__((noinline))
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }

static void check(bool ok) { if (!ok) std::abort(); }
int main() {
    using Fence = oreslang::runtime::NativeSelectContinuationFence<2>;
    constexpr std::uint64_t rounds = 1000000;
    auto count = [] { return allocations.load(std::memory_order_relaxed); };
    const auto initial = count();
    void* control = ::operator new(16);
    check(count() == initial + 1);
    ::operator delete(control);
    const auto before_setup = count();
    Fence fence;
    const auto after_setup = count();
    check(after_setup > before_setup);
    for (std::uint64_t generation = 1; generation <= rounds; ++generation) {
        auto first = fence.register_continuation(generation);
        auto second = fence.register_continuation(generation);
        check(fence.pending_tickets() == 2);
        auto execution = fence.try_claim(first);
        check(execution.valid() && execution.generation() == generation);
        check(fence.executing() == 1 && fence.pending_tickets() == 1);
        if (generation % 2 == 0) {
            auto other = fence.try_claim(second);
            check(other.valid() && fence.executing() == 2);
            check(other.close());
        } else {
            check(second.close());
        }
        check(execution.close());
        check(fence.pending_tickets() == 0 && fence.executing() == 0);
        check(fence.advance(generation));
    }
    const auto after_loop = count();
    check(after_loop == after_setup);
    check(fence.close() && fence.retirement_ready());
    check(count() == after_loop);
    std::cout << "HOST_ALLOCATION_PASS rounds=" << rounds
              << " setup_new_calls=" << after_setup - before_setup
              << " steady_new_calls=" << after_loop - after_setup << '\n';
}
