#include "runtime/BatchedCooperation.hpp"
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
using oresforge::runtime::BatchedCooperation;

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct CallbackFailure {};
int main() {
    std::uint64_t cases = 0;
    for (std::uint32_t interval : {128u, 512u}) {
        for (std::uint32_t phase = 1; phase < interval; ++phase) {
            // Cross a boundary while retaining any nonzero post-charge phase.
            for (std::uint32_t tail = 0; tail <= phase; ++tail) {
                BatchedCooperation meter(interval);
                meter.commit_batch(phase, [](auto, auto) { require(false, "early poll"); });
                std::uint32_t calls = 0;
                bool threw = false;
                try {
                    meter.commit_batch(interval - phase + tail, [&](auto count, auto overdue) {
                        ++calls;
                        require(count == interval + tail, "charge must precede callback");
                        require(overdue == (count >= 512), "overdue snapshot");
                        require(meter.phase() == tail, "phase must precede callback");
                        bool denied_charge = false, denied_reset = false;
                        try { meter.commit_batch(1, [](auto, auto) {}); }
                        catch (const std::logic_error&) { denied_charge = true; }
                        try { meter.begin_dispatch(); }
                        catch (const std::logic_error&) { denied_reset = true; }
                        require(denied_charge && denied_reset, "reentrant operation accepted");
                        throw CallbackFailure{};
                    });
                } catch (const CallbackFailure&) { threw = true; }
                require(threw && calls == 1, "callback attempt identity");
                require(meter.phase() == tail && meter.completed() == interval + tail,
                        "exception rolled back accounting");
                meter.begin_dispatch();
                require(meter.phase() == tail && meter.completed() == 0, "redispatch phase lost");
                require(meter.commit_batch(interval - tail, [&](auto count, auto) {
                    ++calls;
                    require(count == interval - tail, "redispatch local charge");
                }), "next boundary lost");
                require(calls == 2 && meter.phase() == 0, "duplicate or omitted callback");
                ++cases;
            }
        }
    }
    require(cases == 139582, "incomplete phase census");
    std::cout << "CALLBACK_COMMIT_PASS cases=" << cases << '\n';
}
