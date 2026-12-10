#pragma once
#include <memory>

namespace oresforge::runtime {
// A retained identity survives the originating thread's exit without
// admitting a replacement that happens to reuse its OS thread identifier.
// This is host lifetime identity, not a guest or cross-process capability.
class CarrierLifetimeIdentity final {
    struct Token {};
    static std::shared_ptr<const Token>& local() noexcept {
        static thread_local std::shared_ptr<const Token> token;
        return token;
    }
    static std::shared_ptr<const Token> bind() {
        auto& token=local();
        if(!token) token=std::make_shared<const Token>();
        return token;
    }
    const std::shared_ptr<const Token> owner_=bind();
public:
    CarrierLifetimeIdentity()=default;
    CarrierLifetimeIdentity(const CarrierLifetimeIdentity&)=delete;
    CarrierLifetimeIdentity& operator=(const CarrierLifetimeIdentity&)=delete;
    bool matches_current() const noexcept { return local().get()==owner_.get(); }
};
} // namespace oresforge::runtime
