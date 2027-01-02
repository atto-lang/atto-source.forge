#include "compiler/actor_source.hpp"
#include "compiler/actor_source_tokens.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
#include <utility>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace oresforge::actor_source {
namespace {
constexpr std::size_t kMaxSourceBytes = 8192;
class Parser final : private detail::ActorSourceTokens {
public:
    explicit Parser(std::string_view source, std::size_t limit = kMaxSourceBytes)
        : ActorSourceTokens(source, limit) {}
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
                n == "task" || n == "main" || n == "ActorMail" || n == "workers" || n == "serial" || n == "spawn" ||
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
            expect("stop!"); expect(first); expect(";");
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
    enum class Scope { read, write };
    struct Plan {
        std::int64_t initial;
        bool subtract;
        Scope scope;
        std::size_t inputs = 0;
        std::string caller{};
        std::vector<std::pair<bool, std::size_t>> projections{};
    };

    // Startup and receive share the protected state syntax and binder checks.
    std::pair<bool, std::string> state_guard(const std::string& actor, const std::string& field,
                                             const std::string& local) {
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
        if (binder == "_" || binder == actor || binder == field || binder == local)
            fail("state binder collides with nominal actor, field or local");
        expect("->");
        return {read, binder};
    }

    // Bind a closed caller to generated slots. All checked expressions are
    // evaluated in source order before constructing the supervised child.
    std::string parse_caller(const std::string& actor, const std::vector<std::string>& keys) {
        expect("pub"); expect("async"); expect("routine"); expect("main");
        expect("("); expect(")"); expect(":"); expect("void"); expect("{");
        std::ostringstream out;
        out << "#include \"runtime/scalar_actor.hpp\"\n#include <iostream>\nint main(){\n";
        std::map<std::string,std::string> locals, children;
        auto operand = [&]() {
            const auto found = locals.find(std::string(token_));
            if (found != locals.end()) { advance(); return found->second; }
            const auto n = literal();
            return n == std::numeric_limits<std::int64_t>::min()
                ? std::string("std::numeric_limits<std::int64_t>::min()") : std::to_string(n) + "LL";
        };
        auto assign = [&](const std::string& target) {
            out << target << " = " << operand() << ";\n";
            while (token_ == "+" || token_ == "-") {
                const bool minus = token_ == "-";
                advance();
                out << "if (__builtin_" << (minus ? "sub" : "add") << "_overflow(" << target
                    << "," << operand() << ",&" << target << ")) throw std::overflow_error(\"E_INIT_OVERFLOW\");\n";
            }
            expect(";");
        };
        while (token_ != "return") {
            if (token_ == "let") {
                advance(); expect("int"); const auto name = ident(); expect("=");
                const auto slot = "v" + std::to_string(locals.size());
                if (children.count(name) || locals.count(name)) fail("E_DUPLICATE");
                out << "[[maybe_unused]] std::int64_t " << slot << ";\n";
                assign(slot);
                locals.emplace(name,slot);
            } else if (token_ == "set") {
                advance(); const auto name = ident(); expect("<"); expect("-");
                if (!locals.count(name)) fail("E_INIT_UNKNOWN");
                assign(locals.at(name));
            } else if (token_ == "val") {
                advance(); const auto name = ident(); expect("="); expect("spawn"); expect(actor);
                expect("("); expect(")"); expect("with"); expect("{");
                expect("supervisor"); expect("="); expect("workers"); expect(";");
                expect("init"); expect("{");
                const auto number = children.size()+1;
                if (number > 16) fail("E_INIT_LIMIT");
                const auto worker = "child"+std::to_string(number);
                if (locals.count(name) || !children.emplace(name,worker).second) fail("E_DUPLICATE");
                out << "std::vector<std::int64_t> inputs" << number << "(" << keys.size() << ");\n";
                std::set<std::string> seen;
                while (token_ != "}") {
                    const auto key = ident(); expect("=");
                    const auto it = std::find(keys.begin(),keys.end(),key);
                    if (it == keys.end()) fail("E_INIT_UNKNOWN");
                    if (!seen.insert(key).second) fail("E_SPAWN_OPTION_DUPLICATE");
                    assign("inputs"+std::to_string(number)+"["+std::to_string(it-keys.begin())+"]");
                }
                if (seen.size() != keys.size()) fail("E_INIT_MISSING");
                advance(); expect("}"); expect(";");
                expect("await"); expect(name); expect("."); expect("get_ready"); expect("("); expect(")"); expect(";");
                out << "oresforge::runtime::SupervisedScalar " << worker << "(" << number
                    << ",1,oresforge_actor_init,oresforge_actor_handle,inputs" << number << ",16);\n"
                    << "inputs" << number << ".clear();\n";
            } else {
                const auto name = ident();
                if (!children.count(name)) fail("E_ACTOR_REF");
                expect("."); expect("send"); expect("(");
                const auto value = operand();
                expect(")"); expect(";");
                out << "try { auto reply = " << children.at(name) << ".deliver(" << value
                    << "); std::cout << reply << '\\n'; } catch(const std::overflow_error&) { if (!"
                    << children.at(name) << ".ready()) throw; }\n";
            }
        }
        if (children.empty()) fail("E_INIT_MISSING");
        advance(); expect(";"); expect("}");
        return out.str()+"return 0;\n}\n";
    }

    Plan parse() {
        expect("define"); expect("actor");
        const auto actor = ident();
        expect("as");
        std::vector<std::string> keys;
        if (token_ == "init") {
            advance(); expect("{");
            while (token_ != "}") {
                expect("int");
                const auto key = ident();
                if (key == "_") fail("E_INIT_SCHEMA");
                if (std::find(keys.begin(), keys.end(), key) != keys.end()) fail("E_INIT_DUPLICATE");
                if (keys.size() == 256) fail("E_INIT_LIMIT");
                keys.push_back(key); expect(";");
            }
            if (keys.empty()) fail("E_INIT_SCHEMA");
            advance();
        }
        if (token_ == "let" || token_ == "val" || token_ == "var")
            fail("E_ACTOR_FIELD: an actor keeps its fields in a state block: state { let int count = 0; }");
        expect("state"); expect("{"); expect("let"); expect("int");
        const auto field = ident();
        Plan plan{0, false, Scope::write};
        if (keys.empty()) {
            if (token_ == "=") advance(); else expect(":");
            plan.initial = literal();
        }
        if (token_ == ";") advance();
        expect("}");
        if (!keys.empty()) {
            plan.inputs = keys.size();
            expect("on_start"); expect("("); expect(")"); expect(":"); expect("void"); expect("{");
            if (token_ != "const" && token_ != "val") fail("E_INIT_TAKE");
            advance(); const auto data = ident();
            if (data == "_" || data == actor || data == field) fail("E_INIT_TAKE");
            expect("="); expect("self"); expect("."); expect("take_init"); expect("("); expect(")"); expect(";");
            const auto [read, binder] = state_guard(actor, field, data);
            if (read) fail("E_INIT_STATE: initialization requires a write guard");
            expect("{"); expect(binder); expect("."); expect(field); expect("=");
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
            advance(); expect("}"); expect(")"); expect(";");
            expect("return"); expect(";"); expect("}");
        }
        expect("receive"); expect("(");
        if (token_ != "ActorMail") fail("receive parameter must be ActorMail<T>");
        advance(); expect("<"); expect("int"); expect(">");
        const auto message = ident();
        if (field == "_" || message == "_" || actor == "_" || message == field)
            fail("invalid actor, field or message binding");
        expect(")"); expect("->"); expect("int"); expect("::");
        expect("return");
        const auto [read, binder] = state_guard(actor, field, message);
        bool subtract = false;
        const auto projection = [&] { expect(binder); expect("."); expect(field); };
        if (read) { projection(); }
        else {
            expect("{"); projection(); expect("="); projection();
            subtract = token_ == "-"; if (subtract) advance(); else expect("+");
            expect(message); expect("."); expect("value"); expect(";"); expect("return"); projection(); expect(";"); expect("}");
        }
        expect(")"); if (token_ == ";") advance();
        expect("end"); expect("end");
        if (!keys.empty() && token_ == "pub") plan.caller = parse_caller(actor,keys);
        if (!token_.empty()) fail("trailing actor source");
        plan.subtract = subtract;
        plan.scope = read ? Scope::read : Scope::write;
        return plan;
    }
};
} // namespace

static std::string emit_plan(Parser::Plan plan) {
    std::ostringstream output;
    output << "// Forge stage-0 verified .atto scalar actor; NOT general actor support.\n"
              "#include \"runtime/arena/ActorOwnedI64Heap.h\"\n"
              "#include \"runtime/actor_frames.hpp\"\n"
              "#include <array>\n#include <cstdint>\n#include <cstring>\n"
              "#include <limits>\n#include <stdexcept>\n";
    if (plan.inputs) output << "#include <vector>\n";
    output << "extern \"C\" void oresforge_actor_init(OresActorI64Heap* h, std::uint64_t d, std::uint64_t e, oresforge::runtime::ActorFrameStack& frames";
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
    output << "ores_actor_i64_heap_field_init_protected"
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
    return output.str()+plan.caller;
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
