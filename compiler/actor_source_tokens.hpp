#pragma once
#include "include/atto/primitive_spelling.hpp"
#include <charconv>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>

namespace oresforge::actor_source::detail {
inline bool letter(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
inline bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
inline bool white(char c) noexcept { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }
class ActorSourceTokens {
protected:
    bool api_;
    std::string_view source_;
    std::size_t next_byte_ = 0, token_at_ = 0;
    std::string_view token_;
    void advance() {
        while (next_byte_ < source_.size()) {
            const auto c = source_[next_byte_];
            if (white(c)) { ++next_byte_; continue; }
            if (c == '/' && next_byte_ + 1 < source_.size() && source_[next_byte_+1] == '/') {
                next_byte_ += 2;
                while (next_byte_ < source_.size() && source_[next_byte_] != '\n' && source_[next_byte_] != '\r') {
                    const auto b = static_cast<unsigned char>(source_[next_byte_++]);
                    if ((b < 32 && b != 9 && b != 13) || b > 126)
                            fail("non-ASCII source byte");
                }
                continue;
            }
            break;
        }
        token_at_ = next_byte_;
        if (next_byte_ == source_.size()) { token_ = {}; return; }
        const auto c = static_cast<unsigned char>(source_[next_byte_]);
        if (c < 33 || c > 126) fail("non-ASCII source byte");
        ++next_byte_;
        if (letter(static_cast<char>(c))) {
            while (next_byte_ < source_.size() &&
                   (letter(source_[next_byte_]) || digit(source_[next_byte_]))) ++next_byte_;
            if (source_.substr(token_at_, next_byte_ - token_at_) == "stop" &&
                next_byte_ < source_.size() && source_[next_byte_] == '!') {
                ++next_byte_;
                if (next_byte_ == source_.size() || !white(source_[next_byte_]))
                    fail("expected whitespace after stop!");
            }
        } else if (digit(static_cast<char>(c))) {
            while (next_byte_ < source_.size() && digit(source_[next_byte_])) ++next_byte_;
        } else if (c == '-' && next_byte_ < source_.size() && source_[next_byte_] == '>') {
            ++next_byte_;
        } else if (c == ':' && next_byte_ < source_.size() && source_[next_byte_] == ':') {
            ++next_byte_;
        } else if (api_ && c == '!' && next_byte_ < source_.size() && source_[next_byte_] == '=') {
            ++next_byte_;
        } else if (!(api_ && (c == '#' || c == '!')) &&
                   std::string_view(":(),;=+-{}|.<>").find(static_cast<char>(c)) == std::string_view::npos) {
            fail("unsupported actor syntax");
        }
        token_ = atto::forge::resolve_type_word(
            source_.substr(token_at_, next_byte_ - token_at_), token_ == ".");
    }
    [[noreturn]] void fail(const char* reason) const {
        throw std::runtime_error(std::string("actor source: ") + reason + " at byte " + std::to_string(token_at_));
    }
    void expect(std::string_view value) {
        if (token_ != value) fail("unexpected token");
        advance();
    }
    std::string ident() {
        if (token_.empty() || !letter(token_[0])) fail("expected identifier");
        const std::string name(token_);
        advance();
        // Fail closed on language keywords, not merely the words in the
        // stage-0 grammar. A keyword admitted as a field or message could
        // acquire different meaning when this profile grows.
        static constexpr std::string_view reserved[] = {
            "actor", "and", "as", "async", "await", "borrow", "break",
            "case", "catch", "class", "const", "continue", "copy",
            "critical", "define", "defer", "dyn", "else", "end",
            "enum", "false", "fnc", "for", "guard", "if", "import",
            "in", "int", "let", "match", "mut", "null", "or", "pub",
            "receive", "recover", "return", "routine", "rt", "select",
            "self", "share", "state", "state_ro", "state_w", "handle_state",
            "handle_state_ro", "handle_state_w", "struct", "suspends", "take",
            "then", "trait", "true", "type", "void", "while", "xor",
            "panic", "raise", "throw", "trap"
        };
        if (atto::forge::primitive_name(name)) fail("reserved actor identifier");
        for (const auto keyword : reserved)
            if (name == keyword) fail("reserved actor identifier");
        return name;
    }
    std::int64_t literal() {
        const bool negative = token_ == "-";
        if (negative) advance();
        if (token_.empty() || !digit(token_[0])) fail("expected scalar initializer");
        std::uint64_t value = 0;
        const auto parsed = std::from_chars(token_.data(), token_.data()+token_.size(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != token_.data()+token_.size()) fail("invalid scalar initializer");
        const auto limit = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
        if (value > limit + (negative ? 1u : 0u)) fail("scalar initializer overflow");
        advance();
        if (negative && value == limit + 1u) return std::numeric_limits<std::int64_t>::min();
        const auto signed_value = static_cast<std::int64_t>(value);
        return negative ? -signed_value : signed_value;
    }
    explicit ActorSourceTokens(std::string_view source, std::size_t limit, bool api = false)
        : api_(api), source_(source) {
        if (source.empty() || source.size() > limit)
            throw std::runtime_error("actor source: invalid bounded source length");
        advance();
    }
};
} // namespace oresforge::actor_source::detail
