#pragma once
#include "ConstructorDelegationRank.hpp"
#include <memory>
#include <utility>

namespace oresforge::constructor_resources {
using namespace oresforge::constructor_rank;

// Host owner for staged resources. A null result never publishes a partial
// receiver. Callbacks report ordinary failure with null or false. Unwinding
// also destroys the private owner when exceptions are enabled.
template<class T>
class Resources final {
    std::array<std::unique_ptr<T>, max_constructors> slots{};
    std::array<std::size_t, max_constructors> order{};
    std::size_t count = 0;
    Resources() = default;
public:
    Resources(const Resources&) = delete;
    Resources& operator=(const Resources&) = delete;
    ~Resources() noexcept {
        while (count != 0) slots[order[--count]].reset();
    }
    const T* get(std::size_t slot) const noexcept {
        return slot < slots.size() ? slots[slot].get() : nullptr;
    }

    template<class Acquire, class Complete>
    static std::unique_ptr<Resources> construct(
        std::span<const Edge> edges, const Certificate& proof, std::size_t entry,
        std::size_t width, std::span<const std::span<const std::size_t>> layout,
        Acquire&& acquire, Complete&& complete) {
        if (proof.count != edges.size() || proof.count > max_constructors ||
            entry >= edges.size() || layout.size() != edges.size() || width > max_constructors ||
            validate(edges, std::span(proof.ranks).first(proof.count)) != Error::none)
            return nullptr;

        // Snapshot the entire selected plan before invoking user code. Callbacks
        // may invalidate or modify the caller's graph and layout storage.
        std::array<std::size_t, max_constructors> path{}, ends{}, sequence{};
        std::array<bool, max_constructors> seen{};
        std::size_t frames = 0, total = 0;
        for (Edge next = entry; next; next = edges[*next]) {
            for (const auto slot : layout[*next]) {
                if (slot >= width || seen[slot]) return nullptr;
                seen[slot] = true;
                sequence[total++] = slot;
            }
            path[frames] = *next;
            ends[frames++] = total;
        }
        if (total != width) return nullptr;
        auto owner = std::unique_ptr<Resources>(new Resources);
        for (std::size_t i = 0; i < frames; ++i) {
            while (owner->count < ends[i]) {
                const auto slot = sequence[owner->count];
                auto value = acquire(path[i], slot);
                if (!value) return nullptr;
                owner->slots[slot] = std::move(value);
                owner->order[owner->count++] = slot;
            }
            if (!complete(path[i])) return nullptr;
        }
        return owner;
    }
};
}
