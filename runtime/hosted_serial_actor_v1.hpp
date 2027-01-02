#pragma once
#include "atto/checked_i64.hpp"
#include "runtime/scalar_actor.hpp"
#include <charconv>
#include <cstdio>

// Explicit host capability. The callee copies the record before returning.
extern "C" int atto_host_stdout_record(const unsigned char *, std::size_t);

namespace atto::forge::hosted_serial_actor {
using Actor = oresforge::runtime::ScalarActor;
enum class Failure { overflow = 70, runtime = 73, output = 74 };

// Called only inside an admitted ScalarActor turn. An overflow while computing
// a new field value must release the exclusive loan before run_one unwinds.
class StateGuard {
    OresActorI64Heap *heap_;
    OresActorTurn turn_;
    OresActorLoan loan_;

  public:
    StateGuard(OresActorI64Heap *heap, OresActorTurn turn, bool write)
        : heap_(heap), turn_(turn),
          loan_(write ? ores_actor_i64_heap_field_borrow_mut(heap, turn, 0)
                      : ores_actor_i64_heap_field_borrow(heap, turn, 0)) {}
    StateGuard(const StateGuard &) = delete;
    StateGuard &operator=(const StateGuard &) = delete;
    ~StateGuard() { ores_actor_i64_heap_release(heap_, loan_); }
    i64 read() const { return ores_actor_i64_heap_loan_read(heap_, turn_, loan_); }
    void write(i64 value) { ores_actor_i64_heap_loan_write(heap_, turn_, loan_, value); }
};

inline i64 checked(std::optional<i64> value) {
    if (!value)
        throw Failure::overflow;
    return *value;
}

inline void println(i64 value) {
    char bytes[22]; // signed decimal i64 plus newline
    auto result = std::to_chars(bytes, bytes + sizeof(bytes) - 1, value);
    if (result.ec != std::errc{})
        throw Failure::output;
    *result.ptr++ = '\n';
    if (atto_host_stdout_record(reinterpret_cast<const unsigned char *>(bytes),
                                static_cast<std::size_t>(result.ptr - bytes)) != 0)
        throw Failure::output;
}
} // namespace atto::forge::hosted_serial_actor
