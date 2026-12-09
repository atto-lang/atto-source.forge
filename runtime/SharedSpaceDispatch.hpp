#pragma once
#include "SharedSpaceGate.hpp"
#include <chrono>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace oreslang::runtime {
// Opt-in host dispatch adapter. No queue mutation before acquiring the gate.
// The root owner must quiesce every participant before sealing the root.
// This adapter neither discovers aliases nor owns the participant registry.
class SharedSpaceDispatch final {
    const std::optional<SharedSpaceGate> gate_;
public:
    explicit SharedSpaceDispatch(std::optional<SharedSpaceGate> gate={})
        :gate_(std::move(gate)) {
        run([]{}); // reject foreign, busy or sealed root at attachment
    }
    void validate_wait(std::chrono::milliseconds timeout) const {
        if(timeout.count()<0 || (gate_ && timeout.count()!=0))
            throw std::invalid_argument("shared space dispatch requires nonblocking polling");
    }
    template<class F> std::invoke_result_t<F> run(F&& f) const {
        using R=std::invoke_result_t<F>;
        if(!gate_) return std::forward<F>(f)();
        if constexpr(std::is_void_v<R>) {
            if(gate_->try_run(std::forward<F>(f))!=SharedSpaceGate::Result::ran)
                throw std::logic_error("shared space dispatch denied");
        } else {
            static_assert(!std::is_reference_v<R>, "no borrowed result escapes dispatch");
            std::optional<R> result;
            if(gate_->try_run([&]{result.emplace(std::forward<F>(f)());})!=SharedSpaceGate::Result::ran)
                throw std::logic_error("shared space dispatch denied");
            return std::move(*result);
        }
    }
};
} // namespace oreslang::runtime
