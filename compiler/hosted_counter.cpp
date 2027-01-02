#include "atto/sharded_counter_v1.hpp"
#include <bit>
#include <cstdint>
#include <new>

namespace {
using namespace atto::sharded_counter_v1;

// One immutable type per allocation. The register ABI passes floating-point
// words as bits, including signed zero. All ownership stays outside the guest.
struct Storage {
    virtual ~Storage() = default;
    virtual void add(std::size_t, std::int64_t) noexcept = 0;
    virtual bool read(std::size_t, std::int64_t*) noexcept = 0;
    virtual std::size_t retained() noexcept = 0;
    virtual bool resize(std::int64_t) noexcept = 0;
};

template<class T> struct Typed final : Storage {
    Counter<T, 4096> cells;
    void add(std::size_t slot, std::int64_t bits) noexcept override {
        cells.add(slot, std::bit_cast<T>(bits));
    }
    bool read(std::size_t i, std::int64_t* out) noexcept override {
        auto result = cells.load_shard(i);
        if (!result) return false;
        *out = std::bit_cast<std::int64_t>(*result);
        return true;
    }
    std::size_t retained() noexcept override { return cells.retained_shards(); }
    bool resize(std::int64_t n) noexcept override { return cells.set_parallelism(n); }
};
} // namespace

extern "C" {
Storage* forge_counter_create(bool floating) noexcept {
    if (floating) return new (std::nothrow) Typed<double>;
    return new (std::nothrow) Typed<std::int64_t>;
}
void forge_counter_free(Storage* p) noexcept { delete p; }
void forge_counter_add(Storage* p, std::size_t slot, std::int64_t x) noexcept { p->add(slot, x); }
bool forge_counter_read(Storage* p, std::size_t i, std::int64_t* out) noexcept { return p->read(i, out); }
std::size_t forge_counter_width(Storage* p) noexcept { return p->retained(); }
bool forge_counter_resize(Storage* p, std::int64_t n) noexcept { return p->resize(n); }
}
