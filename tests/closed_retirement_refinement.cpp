// Compare the actual closed fence with a separate debt/handle oracle.
#include "oreslang/runtime/NativeSelectContinuationFence.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <utility>
using F = oreslang::runtime::NativeSelectContinuationFence<4>;
static void require(bool yes) { if (!yes) std::abort(); }
int main() {
    unsigned words = 0, steps = 0, zero = 0;
    for (unsigned initial = 0; initial <= 3; ++initial) {
        for (unsigned word = 0; word < 10000; ++word) {
            F fence;
            std::array<F::Execution, 3> handles;
            std::array<bool, 3> live{};
            for (unsigned i = 0; i < initial; ++i) {
                handles[i] = i % 2 == 0
                    ? fence.try_claim(fence.register_continuation(1))
                    : fence.try_retain_external(1);
                require(handles[i].valid());
                live[i] = true;
            }
            auto pending = fence.register_continuation(1);
            require(fence.close());
            unsigned debt = initial, code = word;
            auto check = [&] {
                require(fence.closed() && fence.generation() == 1);
                require(fence.pending_tickets() == 0 && !pending.active());
                require(fence.executing() == debt);
                require(fence.retirement_ready() == (debt == 0));
                for (unsigned i = 0; i < 3; ++i)
                    require(handles[i].valid() == live[i]);
            };
            check();
            for (unsigned k = 0; k < 4; ++k) {
                unsigned op = code % 10;
                code /= 10;
                if (op < 3) {
                    require(handles[op].close() == live[op]);
                    if (live[op]) { live[op] = false; --debt; }
                } else if (op == 3) {
                    require(!fence.try_retain_external(1).valid());
                } else if (op == 4) {
                    require(!fence.try_retain_external(2).valid());
                } else if (op == 5) {
                    require(fence.try_register_continuation(1).status == F::AdmissionStatus::closed);
                } else if (op == 6) {
                    require(!fence.try_claim(pending).valid());
                } else if (op == 7) {
                    require(!pending.close());
                } else if (op == 8) {
                    require(fence.try_advance(1) == F::AdvanceStatus::closed);
                } else {
                    require(!fence.close());
                }
                check();
                ++steps;
                if (debt == 0) ++zero;
            }
            ++words;
        }
    }
    // Separate physical lease handles may settle concurrently after closure.
    for (unsigned round = 0; round < 64; ++round) {
        F fence;
        auto a = fence.try_retain_external(1);
        auto b = fence.try_claim(fence.register_continuation(1));
        require(a.valid() && b.valid() && fence.close());
        std::thread first([&] { require(a.close()); });
        std::thread second([&] { require(b.close()); });
        first.join();
        second.join();
        require(fence.retirement_ready() && fence.executing() == 0);
    }
    std::cout << "CLOSED_RETIREMENT_PASS words=" << words << " steps=" << steps
              << " zero=" << zero << " concurrent_rounds=64\n";
}
