#pragma once
// Opt-in AOT frontend for closed programs with a serial int actor. All
// identifiers resolve here. Only normalized integers and synthesized symbols
// reach the generated C++ translation unit.
#include "atto/decimal_i64.hpp"
#include "atto/scalar_lexer.hpp"
#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace atto::forge::hosted_serial_actor {
struct Rejection {
    const char *diagnostic;
    std::size_t offset;
};

namespace detail {
using Name = std::string_view;
using scalar::Kind;

class Parser {
    Name src;
    const std::vector<scalar::Token> &tokens;
    std::size_t at = 0;
    Name type, field, mail;
    bool can_read = false, can_write = false;
    std::vector<Name> locals;
    struct Instance {
        Name name;
        std::size_t capacity = 0;
    };
    std::vector<Instance> actors;
    struct Message {
        std::size_t actor;
        i64 value;
    };
    std::vector<Message> sends;

    [[noreturn]] void reject(const char *error = "E_SERIAL_ACTOR_PROFILE") const {
        throw Rejection{error, tokens[at].offset};
    }
    Name peek() const { return src.substr(tokens[at].offset, tokens[at].length); }
    bool take(Name value) {
        if (peek() != value)
            return false;
        ++at;
        return true;
    }
    void require(std::initializer_list<Name> values) {
        for (Name v : values)
            if (!take(v))
                reject();
    }
    Name identifier() {
        static constexpr Name reserved[] = {
            "define", "actor", "serial", "as",     "let",  "val",   "receive", "end",
            "pub",    "fnc",   "spawn",  "return", "self", "state", "using",   "stdio",
            "void",   "int",   "if",     "else",   "fi",   "do",    "done",    "while",
            "for",    "set",   "true",   "false",  "null", "await", "main",    "ActorMail",
            "class",  "trait", "struct", "import"};
        const Name word = peek();
        if (tokens[at].kind != Kind::name ||
            std::find(std::begin(reserved), std::end(reserved), word) != std::end(reserved))
            reject("E_SERIAL_ACTOR_NAME");
        ++at;
        return word;
    }
    i64 integer() {
        const bool neg = take("-");
        if (tokens[at].kind != Kind::integer)
            reject("E_SERIAL_ACTOR_INT");
        auto digits = source_decimal_digits(peek());
        if (!digits)
            reject("E_SERIAL_ACTOR_INT");
        const auto n = parse_decimal_i64(neg ? "-" + *digits : *digits);
        if (!n)
            reject("E_SERIAL_ACTOR_INT");
        ++at;
        return *n;
    }
    static std::string literal(i64 n) {
        if (n == std::numeric_limits<i64>::min())
            return "std::numeric_limits<i64>::min()";
        return "i64{" + std::to_string(n) + "}";
    }
    void effects() {
        require({"using"});
        do {
            require({"state", "."});
            if (peek() == "read" && !can_read)
                can_read = true;
            else if (peek() == "write" && !can_write)
                can_write = true;
            else
                reject("E_SERIAL_ACTOR_EFFECT");
            ++at;
        } while (take(","));
    }
    Name guard(bool write) {
        require({"self", ".", "handle_state", "(", "critical", "-", write ? "write" : "read", "|"});
        if (!(write ? can_write : can_read))
            reject("E_SERIAL_ACTOR_EFFECT");
        const Name binding = identifier();
        if (binding == mail || std::find(locals.begin(), locals.end(), binding) != locals.end())
            reject("E_SERIAL_ACTOR_NAME");
        require({"|", "->"});
        return binding;
    }
    std::string operand(Name binding) {
        if (take(binding)) {
            require({".", field});
            return "state.read()";
        }
        auto local = std::find(locals.begin(), locals.end(), peek());
        if (local != locals.end()) {
            ++at;
            return "local" + std::to_string(local - locals.begin());
        }
        return literal(integer());
    }
    std::string update() {
        const Name binding = guard(true);
        require({"{"});
        std::string code = "    {\n      StateGuard state(heap, turn, true);\n";
        do {
            require({binding, ".", field, "="});
            std::string expr = operand(binding);
            unsigned operations = 0;
            while (peek() == "+" || peek() == "-") {
                // Keep generated nested checked calls within portable C++ limits.
                if (++operations > 32)
                    reject("E_SERIAL_ACTOR_DEPTH");
                const std::string op = peek() == "+" ? "checked_add" : "checked_sub";
                ++at;
                expr = "checked(" + op + "(" + expr + "," + operand(binding) + "))";
            }
            require({";"});
            code += "      state.write(" + expr + ");\n";
        } while (peek() != "}");
        require({"}", ")", ";"});
        return code + "    }\n";
    }
    std::string handler() {
        require({"receive", "(", "ActorMail", "<", "int", ">"});
        mail = identifier();
        require({")", ":", "void"});
        effects();
        require({"{"});
        std::string code;
        while (peek() != "return") {
            if (take("val")) {
                require({"int"});
                Name local = identifier();
                if (local == mail || std::find(locals.begin(), locals.end(), local) != locals.end())
                    reject("E_SERIAL_ACTOR_NAME");
                require({"=", mail, ".", "value", ";"});
                code += "    [[maybe_unused]] const i64 local" + std::to_string(locals.size()) +
                        " = message;\n";
                locals.push_back(local);
            } else if (take("stdio")) {
                require({".", "println", "("});
                const Name binding = guard(false);
                require({binding, ".", field, ")", ")", ";"});
                // End the loan before handing a record to the host.
                code += "    {\n      const i64 snapshot = StateGuard(heap, turn, false).read();\n"
                        "      println(snapshot);\n    }\n";
            } else {
                code += update();
            }
        }
        require({"return", ";", "}", "end"});
        return code;
    }
    i64 entry() {
        require({"pub", "fnc", "main", "(", ")", ":", "int", "{"});
        while (peek() != "return") {
            const bool spawn = take("val");
            const Name target = identifier();
            const auto instance =
                std::find_if(actors.begin(), actors.end(),
                             [target](const Instance &a) { return a.name == target; });
            if (spawn) {
                if (instance != actors.end())
                    reject("E_SERIAL_ACTOR_NAME");
                require({"=", "spawn", type, "(", ")", ";"});
                actors.push_back({target});
            } else {
                if (instance == actors.end())
                    reject("E_SERIAL_ACTOR_DESTINATION");
                require({".", "send", "("});
                const i64 value = integer();
                require({")", ";"});
                ++instance->capacity;
                sends.push_back({static_cast<std::size_t>(instance - actors.begin()), value});
            }
        }
        require({"return"});
        const i64 status = integer();
        require({";", "}"});
        if (actors.empty() || status < 0 || status > 63 || tokens[at].kind != Kind::end)
            reject();
        return status;
    }

  public:
    Parser(Name source, const std::vector<scalar::Token> &input) : src(source), tokens(input) {}
    std::string compile() {
        require({"define", "serial", "actor"});
        type = identifier();
        require({"as", "state", "{", "let", "int"});
        field = identifier();
        require({"="});
        const i64 initial = integer();
        require({";", "}"});
        const auto receive = handler();
        const auto status = entry();

        std::string code = R"cpp(#include "runtime/hosted_serial_actor_v1.hpp"
using namespace atto::forge;
using namespace atto::forge::hosted_serial_actor;
static void init(OresActorI64Heap* heap, u64 domain, u64 epoch) {
    ores_actor_i64_heap_field_init_protected(heap, domain, epoch, 0, )cpp";
        code += literal(initial) + ");\n}\n";
        code += R"cpp(static i64 receive([[maybe_unused]] OresActorI64Heap* heap, u64 domain,
                   u64 epoch, [[maybe_unused]] i64 message) {
    [[maybe_unused]] const OresActorTurn turn{domain, epoch};
)cpp";
        code += receive + "    return 0;\n}\nint main() try {\n";
        // The closed entry has no branches, loops or dynamic destinations.
        // Its send count is an exact upper bound on each mailbox. Enqueue
        // first, then run one turn per accepted message in send order.
        for (std::size_t i = 0; i < actors.size(); ++i) {
            const std::string name = "actor" + std::to_string(i);
            code += "    Actor " + name + "(" + std::to_string(i + 1) + ",1," +
                    std::to_string(std::max<std::size_t>(1, actors[i].capacity)) +
                    ",init,receive);\n";
            code += "    if (" + name +
                    ".run_one().status != Actor::Turn::Initialized)"
                    " throw Failure::runtime;\n";
        }
        for (const auto &message : sends) {
            const std::string name = "actor" + std::to_string(message.actor);
            code += "    if (" + name + ".try_send(" + name + ".ref()," + literal(message.value) +
                    ") != Actor::Send::Accepted) throw Failure::runtime;\n";
        }
        for (const auto &message : sends) {
            code += "    if (actor" + std::to_string(message.actor) +
                    ".run_one().status != Actor::Turn::Executed) throw Failure::runtime;\n";
        }
        for (std::size_t i = 0; i < actors.size(); ++i) {
            const std::string name = "actor" + std::to_string(i);
            code +=
                "    " + name + ".stop();\n    if (!" + name + ".done()) throw Failure::runtime;\n";
        }
        code += "    return " + std::to_string(status) + ";\n";
        code += R"cpp(} catch (Failure failure) {
    if (failure == Failure::overflow) std::fputs("E_OVERFLOW\n", stderr);
    return static_cast<int>(failure);
} catch (...) {
    return static_cast<int>(Failure::runtime);
}
)cpp";
        return code;
    }
};
} // namespace detail

inline std::string compile(std::string_view source) {
    const auto lexed = scalar::tokenize(source);
    if (!lexed.ok())
        throw Rejection{"E_SERIAL_ACTOR_LEX", lexed.error_offset};
    return detail::Parser(source, lexed.tokens).compile();
}
} // namespace atto::forge::hosted_serial_actor
