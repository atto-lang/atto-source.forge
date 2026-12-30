#include "compiler/actor_source.hpp"
#include <charconv>
#include <algorithm>
#include <set>
#include <vector>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace oresforge::actor_source {
namespace {
constexpr std::size_t kMaxSourceBytes = 8192;
bool letter(char c) noexcept { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool digit(char c) noexcept { return c >= '0' && c <= '9'; }
bool white(char c) noexcept { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; }
class Parser final {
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
        } else if (digit(static_cast<char>(c))) {
            while (next_byte_ < source_.size() && digit(source_[next_byte_])) ++next_byte_;
        } else if (c == '-' && next_byte_ < source_.size() && source_[next_byte_] == '>') {
            ++next_byte_;
        } else if (c == ':' && next_byte_ < source_.size() && source_[next_byte_] == ':') {
            ++next_byte_;
        } else if (std::string_view(":(),;=+-{}|.<>").find(static_cast<char>(c)) == std::string_view::npos) {
            fail("unsupported actor syntax");
        }
        token_ = source_.substr(token_at_, next_byte_ - token_at_);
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
public:
    explicit Parser(std::string_view source, std::size_t limit = kMaxSourceBytes) : source_(source) {
        if (source.empty() || source.size() > limit)
            throw std::runtime_error("actor source: invalid bounded source length");
        advance();
    }
    // A counter owns a single actor across turns. The one-shot form may
    // instead issue a second request to an independent sibling. No spelling
    // from guest source is interpolated into C++.
    struct Lifecycle {
        std::int64_t increment, input;
        bool serial, siblings;
        std::vector<std::int64_t> turns;
    };
    Lifecycle supervised() {
        auto name = [&]() {
            auto n = ident();
            if (n[0] == '_' || n == "cpu" || n == "gpu" || n == "quantum" ||
                n == "task" || n == "main" || n == "ActorMail" || n == "stop" || n == "workers" || n == "serial" || n == "spawn" ||
                n == "with" || n == "under" || n == "val" || n == "stdio" || n == "supervisor")
                fail("reserved binding");
            return n;
        };
        expect("define");
        const bool serial = token_ == "serial";
        if (serial) advance();
        expect("actor"); const auto actor = name(); expect("as");
        const bool counter = token_ == "state";
        auto natural = [&]() {
            if (token_ == "-" || (token_.size() > 1 && token_.front() == '0'))
                fail("E_LITERAL");
            return literal();
        };
        std::string field;
        std::int64_t increment = 0;
        if (counter) {
            if (!serial) fail("E_SERIAL_REQUIRED");
            expect("state"); expect("{"); expect("let"); expect("int");
            field = name(); expect(":"); increment = natural(); expect(";"); expect("}");
        }
        expect("receive"); expect("("); expect("ActorMail"); expect("<"); expect("int"); expect(">");
        const auto mail = name();
        expect(")"); expect(":"); expect("void"); expect("{");
        if (counter) {
            expect("val"); const auto total = name(); expect("="); expect("handle_state"); expect("(");
            const auto start = token_at_;
            expect("critical");
            if (token_at_ != start + 8) fail("E_CRITICAL_MODE");
            expect("-");
            if (token_at_ != start + 9) fail("E_CRITICAL_MODE");
            expect("write"); expect("|"); const auto view = name(); expect("|");
            if (total == mail || view == mail || total == view) fail("E_NAME");
            expect("->"); expect("{");
            auto projection = [&]() { expect(view); expect("."); expect(field); };
            projection(); expect("="); projection(); expect("+"); expect(mail); expect(".");
            expect("value"); expect(";"); projection(); expect(";"); expect("}");
            expect(")"); expect(";");
            expect("self"); expect("."); expect("send"); expect("("); expect(total); expect(")"); expect(";");
        } else {
            expect("self"); expect("."); expect("send"); expect("("); expect(mail); expect(".");
            expect("value"); expect("+"); increment = literal(); expect(")"); expect(";");
            expect("self"); expect("."); expect("end"); expect("("); expect(")"); expect(";");
        }
        expect("return"); expect(";"); expect("}"); expect("end");
        expect("pub"); expect("async"); expect("routine"); expect("main");
        expect("("); expect(")"); expect(":"); expect("void"); expect("{");
        auto spawn = [&]() {
            expect("val"); const auto child = name(); expect("="); expect("spawn"); expect(actor);
            expect("("); expect(")");
            if (token_ == "under") {
                advance(); expect("workers");
            } else if (token_ == "with") {
                advance(); expect("{"); expect("supervisor"); expect("="); expect("workers");
                expect(";"); expect("}");
            } else fail("E_SUPERVISOR_REQUIRED");
            expect(";"); expect("await"); expect(child); expect("."); expect("get_ready");
            expect("("); expect(")"); expect(";");
            return child;
        };
        const auto first = spawn();
        const bool siblings = !counter && token_ == "val";
        const auto second = siblings ? spawn() : std::string{};
        if (first == second) fail("E_REPLY_BINDING");
        auto send = [&](const std::string& child) {
            expect(child); expect("."); expect("send"); expect("(");
        };
        std::string reply;
        std::set<std::string> bindings{first, second};
        auto receive = [&](const std::string& child) {
            expect(")"); expect(";"); expect("val");
            const auto result = name();
            if (!bindings.insert(result).second) fail("E_REPLY_BINDING");
            expect("="); expect("("); expect("await"); expect(child); expect("."); expect("outputs");
            expect("."); expect("next"); expect("("); expect(")"); expect(")"); expect(".");
            expect("value"); expect("."); expect("unwrap"); expect("("); expect(")"); expect(";");
            reply = result;
        };
        auto read_reply = [&]() {
            if (token_ != reply) fail("E_REPLY_BINDING");
            advance(); expect("."); expect("value");
        };
        auto write = [&]() {
            expect("stdio"); expect("."); expect("stdout"); expect("."); expect("write");
            expect("("); read_reply(); expect(")"); expect(";");
        };
        Lifecycle plan{increment, 0, serial, siblings, {}};
        if (counter) {
            auto sum = increment;
            do {
                if (plan.turns.size() >= 64) fail("E_TURN_LIMIT");
                send(first);
                const auto input = natural();
                if (input > std::numeric_limits<std::int64_t>::max() - sum) fail("E_OVERFLOW");
                sum += input;
                plan.turns.push_back(input);
                receive(first);
                write();
            } while (token_ == first);
            expect("stop"); expect(first); expect(";");
        } else {
            send(first); plan.input = literal(); receive(first);
            if (siblings) { send(second); read_reply(); receive(second); }
            write();
        }
        auto done = [&](const std::string& child) {
            expect("await"); expect(child); expect("."); expect("get_done");
            expect("("); expect(")"); expect(";");
        };
        done(first);
        if (siblings) done(second);
        expect("return"); expect(";"); expect("}");
        if (!token_.empty()) fail("trailing supervised source");
        return plan;
    }
    enum class Scope { legacy, read, write };
    struct Plan {
        std::int64_t initial;
        bool subtract;
        Scope scope;
        std::size_t inputs = 0;
        std::vector<std::pair<bool, std::size_t>> projections{};
    };
    Plan parse() {
        expect("define"); expect("actor");
        const auto actor = ident();
        expect("as");
        if (token_ == "init") {
            advance(); expect("{");
            std::vector<std::string> keys;
            while (token_ != "}") {
                expect("int");
                const auto key = ident();
                if (std::find(keys.begin(), keys.end(), key) != keys.end()) fail("E_INIT_DUPLICATE");
                if (keys.size() == 256) fail("E_INIT_LIMIT");
                keys.push_back(key); expect(";");
            }
            if (keys.empty()) fail("E_INIT_SCHEMA");
            advance(); expect("let"); expect("int"); const auto field = ident(); expect(";");
            expect("on_start"); expect("("); expect(")"); expect(":"); expect("void"); expect("{");
            if (token_ != "const" && token_ != "val") fail("E_INIT_TAKE");
            advance(); const auto data = ident();
            expect("="); expect("self"); expect("."); expect("take_init"); expect("("); expect(")"); expect(";");
            expect("self"); expect("."); expect(field); expect("=");
            Plan plan{0, false, Scope::legacy};
            plan.inputs = keys.size();
            bool minus = false;
            for (;;) {
                expect(data); expect(".");
                const auto key = ident();
                const auto it = std::find(keys.begin(), keys.end(), key);
                if (it == keys.end()) fail("E_INIT_UNKNOWN");
                if (plan.projections.size() == 64) fail("E_INIT_LIMIT");
                plan.projections.emplace_back(minus, static_cast<std::size_t>(it - keys.begin()));
                if (token_ == ";") break;
                minus = token_ == "-";
                if (!minus && token_ != "+") fail("E_INIT_TYPE");
                advance();
            }
            advance(); expect("return"); expect(";"); expect("}");
            expect("receive"); expect("("); expect("int"); const auto msg = ident();
            if (field == msg || msg == "_" || field == "_" || actor == "_") fail("invalid binding");
            expect(")"); expect("->"); expect("int"); expect("::");
            expect(field); expect("="); expect(field);
            plan.subtract = token_ == "-";
            if (plan.subtract) advance(); else expect("+");
            expect(msg); expect(";"); expect("return"); expect(field); expect(";");
            expect("end"); expect("end");
            if (!token_.empty()) fail("trailing actor source");
            return plan;
        }
        const bool sealed = token_ == "state";
        if (sealed) { advance(); expect("{"); }
        expect("let"); expect("int");
        const auto field = ident();
        expect(":");
        const auto initial = literal();
        if (sealed) { if (token_ == ";") advance(); expect("}"); }
        expect("receive"); expect("("); expect("int");
        const auto message = ident();
        if (field == "_" || message == "_" || actor == "_" || message == field)
            fail("invalid actor, field or message binding");
        expect(")"); expect("->"); expect("int"); expect("::");
        if (sealed) {
            expect("return");
            // Only the lexical self receiver can qualify a sealed intrinsic.
            if (token_ == "self") { advance(); expect("."); }
            bool read = false;
            if (token_ == "state_ro" || token_ == "handle_state_ro") {
                read = true; advance(); expect("(");
            } else if (token_ == "state_w" || token_ == "handle_state_w") {
                advance(); expect("(");
            } else {
                expect("handle_state"); expect("(");
                const auto critical_at = token_at_;
                expect("critical");
                if (token_ == "-") {
                    if (token_at_ != critical_at + 8) fail("critical mode must be adjacent");
                    advance();
                    if (token_at_ != critical_at + 9) fail("critical mode must be adjacent");
                    if (token_ == "read") { read = true; advance(); }
                    else expect("write");
                }
            }
            expect("|"); const auto binder = ident(); expect("|");
            if (binder == "_" || binder == actor || binder == field || binder == message)
                fail("state binder collides with nominal actor, field or message");
            expect("->");
            bool subtract = false;
            const auto projection = [&] { expect(binder); expect("."); expect(field); };
            if (read) { projection(); }
            else {
                expect("{"); projection(); expect("="); projection();
                subtract = token_ == "-"; if (subtract) advance(); else expect("+");
                expect(message); expect(";"); expect("return"); projection(); expect(";"); expect("}");
            }
            expect(")"); if (token_ == ";") advance();
            expect("end"); expect("end"); if (!token_.empty()) fail("trailing actor source");
            return {initial, subtract, read ? Scope::read : Scope::write};
        }
        expect(field); expect("="); expect(field);
        const bool subtract = token_ == "-";
        if (!subtract) expect("+"); else advance();
        expect(message);
        if (token_ == ";") advance();
        expect("return"); expect(field);
        if (token_ == ";") advance();
        expect("end"); expect("end");
        if (!token_.empty()) fail("trailing actor source");
        return {initial, subtract, Scope::legacy};
    }
};
} // namespace

static std::string emit_plan(Parser::Plan plan) {
    std::ostringstream output;
    output << "// Forge stage-0 verified .atto scalar actor; NOT general actor support.\n"
              "#include \"runtime/arena/ActorOwnedI64Heap.h\"\n"
              "#include \"runtime/actor_frames.hpp\"\n"
              "#include <array>\n#include <cstdint>\n#include <cstring>\n"
              "#include <limits>\n#include <stdexcept>\n"
              "#include <vector>\n"
              "extern \"C\" void oresforge_actor_init(OresActorI64Heap* h, std::uint64_t d, std::uint64_t e, oresforge::runtime::ActorFrameStack& frames";
    if (plan.inputs) output << ", const std::vector<std::int64_t>& inputs";
    output << ") {\n  frames.admit_bounded_callback(frames.current_turn());\n  ";
    if (plan.inputs) {
        output << "if (inputs.size() != " << plan.inputs << ") throw std::invalid_argument(\"E_INIT_MISSING\");\n"
               << "  auto initial = inputs[" << plan.projections.front().second << "];\n";
        for (std::size_t i = 1; i < plan.projections.size(); ++i) {
            const auto [minus, slot] = plan.projections[i];
            output << "  if (__builtin_" << (minus ? "sub" : "add") << "_overflow(initial, inputs["
                   << slot << "], &initial)) throw std::overflow_error(\"E_INIT_OVERFLOW\");\n";
        }
    }
    output << (plan.scope == Parser::Scope::legacy
        ? "ores_actor_i64_heap_field_init_mutable" : "ores_actor_i64_heap_field_init_protected")
           << "(h, d, e, 0, ";
    if (plan.inputs) output << "initial";
    else if (plan.initial == std::numeric_limits<std::int64_t>::min())
        output << "std::numeric_limits<std::int64_t>::min()";
    else output << plan.initial;
    output << ");\n}\n"
              "extern \"C\" std::int64_t oresforge_actor_handle(OresActorI64Heap* h, std::uint64_t d, std::uint64_t e, std::int64_t msg, oresforge::runtime::ActorFrameStack& frames) {\n"
              "  const auto token = frames.current_turn();\n"
              "  frames.admit_bounded_callback(token);\n"
              "  const auto frame = frames.push(token, 16);\n"
              "  try {\n"
              "    std::array<std::uint8_t, 8> bytes{};\n"
              "    std::memcpy(bytes.data(), &msg, sizeof(msg));\n"
              "    frames.write(token, frame, 0, bytes);\n"
              "    frames.read(token, frame, 0, bytes);\n"
              "    std::int64_t argument = 0;\n"
              "    std::memcpy(&argument, bytes.data(), sizeof(argument));\n"
              ;
    if (plan.scope != Parser::Scope::legacy) {
        // The scope guard drains the native heap loan on normal and exceptional
        // exit, before the frame is popped and before the actor result escapes.
        output << "    const auto result = [&]() -> std::int64_t {\n"
                  "      const OresActorTurn turn{d, e};\n"
                  "      struct Guard { OresActorI64Heap* heap; OresActorLoan loan;\n"
                  "        ~Guard() noexcept { ores_actor_i64_heap_release(heap, loan); } };\n"
                  "      const Guard guard{h, ";
        output << (plan.scope == Parser::Scope::read ? "ores_actor_i64_heap_field_borrow" : "ores_actor_i64_heap_field_borrow_mut");
        output << "(h, turn, 0)};\n"
                  "      const auto old = ores_actor_i64_heap_loan_read(h, turn, guard.loan);\n";
        if (plan.scope == Parser::Scope::read) {
            output << "      (void)argument; return old;\n";
        } else {
            output << "      const auto max = std::numeric_limits<std::int64_t>::max();\n"
                      "      const auto min = std::numeric_limits<std::int64_t>::min();\n";
            if (plan.subtract) {
                output << "      if ((argument < 0 && old > max + argument) || (argument > 0 && old < min + argument))\n"
                          "        throw std::overflow_error(\"actor-local protected subtract overflow\");\n"
                          "      const auto next = static_cast<std::int64_t>(old - argument);\n";
            } else {
                output << "      if ((argument > 0 && old > max - argument) || (argument < 0 && old < min - argument))\n"
                          "        throw std::overflow_error(\"actor-local protected add overflow\");\n"
                          "      const auto next = static_cast<std::int64_t>(old + argument);\n";
            }
            output << "      ores_actor_i64_heap_loan_write(h, turn, guard.loan, next);\n"
                      "      return next;\n";
        }
        output << "    }();\n"
                  "    frames.pop(token, frame);\n"
                  "    return result;\n"
                  "  } catch (...) {\n"
                  "    if (!frames.poisoned()) frames.pop(token, frame);\n"
                  "    throw;\n"
                  "  }\n}\n";
        return output.str();
    }
    output << "    const auto before = ores_actor_i64_heap_field_read(h, d, e, 0);\n"
              "    std::memcpy(bytes.data(), &before, sizeof(before));\n"
              "    frames.write(token, frame, 8, bytes);\n"
              "    frames.read(token, frame, 8, bytes);\n"
              "    std::int64_t old = 0;\n"
              "    std::memcpy(&old, bytes.data(), sizeof(old));\n"
              "    const auto max = std::numeric_limits<std::int64_t>::max();\n"
              "    const auto min = std::numeric_limits<std::int64_t>::min();\n";
    if (plan.subtract) {
        output << "    if ((argument < 0 && old > max + argument) || (argument > 0 && old < min + argument))\n"
                  "      throw std::overflow_error(\"actor-local i64 subtract overflow\");\n"
                  "    const auto next = static_cast<std::int64_t>(old - argument);\n";
    } else {
        output << "    if ((argument > 0 && old > max - argument) || (argument < 0 && old < min - argument))\n"
                  "      throw std::overflow_error(\"actor-local i64 add overflow\");\n"
                  "    const auto next = static_cast<std::int64_t>(old + argument);\n";
    }
    output << "    ores_actor_i64_heap_field_write(h, d, e, 0, next);\n"
              "    frames.pop(token, frame);\n"
              "    return next;\n"
              "  } catch (...) {\n"
              "    if (!frames.poisoned()) frames.pop(token, frame);\n"
              "    throw;\n"
              "  }\n}\n";
    return output.str();
}

std::string emit_cxx(std::string_view source) {
    return emit_plan(Parser(source).parse());
}

std::string emit_supervised_cxx(std::string_view source) {
    const auto plan = Parser(source, supervised_source_limit).supervised();
    // Both profiles share the same protected heap and checked addition.
    auto cpp = emit_plan({plan.increment, false, Parser::Scope::write});
    if (!plan.turns.empty()) {
        cpp += "#include \"runtime/supervised_scalar.hpp\"\nint main() { return "
               "oresforge::runtime::run_supervised_counter(oresforge_actor_init, "
               "oresforge_actor_handle, {";
        for (auto input : plan.turns) cpp += std::to_string(input) + ",";
        return cpp + "}); }\n";
    }
    cpp += "#include \"runtime/supervised_scalar.hpp\"\nint main() { return "
           "oresforge::runtime::run_supervised_scalar(oresforge_actor_init, "
           "oresforge_actor_handle, ";
    cpp += plan.input == std::numeric_limits<std::int64_t>::min()
        ? "std::numeric_limits<std::int64_t>::min()" : std::to_string(plan.input);
    cpp += plan.serial ? ", true" : ", false";
    cpp += plan.siblings ? ", 2); }\n" : ", 1); }\n";
    return cpp;
}
} // namespace oresforge::actor_source
