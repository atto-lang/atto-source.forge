#include "compiler/actor_source_tokens.hpp"
#include "compiler/source_input.hpp"
#include <iostream>
#include <map>
#include <sstream>

// Closed, straight-line hosted entry point. Like the supervised scalar
// profile, it emits native C++ callbacks and never embeds guest spellings.
namespace oresforge::actor_source {
namespace {
class ActorApiParser final : private detail::ActorSourceTokens {
    enum class Kind { integer, pending, consumed, result };
    struct Binding { Kind kind; std::string cpp; };
    std::map<std::string, Binding> locals_;
    std::string request_type_, field_, actor_, mail_, handle_;
    bool stopped_ = false;
    std::size_t operations_ = 0;
    std::int64_t capacity_ = 64;

    bool take(std::string_view token) {
        if (token_ != token) return false;
        advance();
        return true;
    }
    std::string name() {
        const auto value = ident();
        for (auto reserved : {"ActorMail", "UnaryRequest", "main", "new", "val", "serial",
                              "spawn", "susp", "receives", "sends", "do", "fi", "mailbox"})
            if (value == reserved) fail("reserved binding");
        return value;
    }
    Binding& binding() {
        const auto it = locals_.find(ident());
        if (it == locals_.end()) fail("unbound local");
        return it->second;
    }
    void empty_args() { expect("("); expect(")"); }

    void mailbox() {
        expect("{");
        bool capacity = false, overflow = false;
        do {
            if (take("capacity")) {
                if (capacity) fail("E_MAILBOX duplicate capacity");
                capacity = true;
                expect(":");
                if (token_.empty() || !detail::digit(token_[0]) || token_.size() > 4 ||
                    token_[0] == '0') fail("E_MAILBOX capacity literal must be 1..1024");
                capacity_ = literal();
                if (capacity_ > 1024) fail("E_MAILBOX capacity literal must be 1..1024");
            } else if (take("overflow")) {
                if (overflow) fail("E_MAILBOX duplicate overflow");
                overflow = true;
                expect(":");
                expect("#");
                if (!take("reject")) fail("E_MAILBOX overflow requires #reject");
            } else fail("E_MAILBOX invalid option");
        } while (take(","));
        if (!capacity || !overflow) fail("E_MAILBOX requires capacity and overflow");
        expect("}");
    }

    std::string integer(bool handler = false) {
        if (token_ == "true" || token_ == "false") fail("expected int, got bool");
        if (token_ == "-" || (!token_.empty() && detail::digit(token_[0]))) {
            const auto n = literal();
            return n == INT64_MIN ? "INT64_MIN" : "std::int64_t{" + std::to_string(n) + "}";
        }
        if (handler) {
            expect(mail_); expect("."); expect("value"); expect("."); expect(field_);
            return "payload";
        }
        const auto& local = binding();
        if (local.kind == Kind::integer) return local.cpp;
        if (local.kind != Kind::result) fail("request must be awaited");
        expect("."); expect("unwrap"); empty_args();
        return local.cpp + ".unwrap()";
    }
    std::string expression(bool handler = false) {
        auto cpp = integer(handler);
        for (unsigned terms = 1; token_ == "+" || token_ == "-"; ++terms) {
            if (terms >= 16) fail("integer expression limit");
            const std::string op = token_ == "+" ? "Api::add(" : "Api::subtract(";
            advance();
            cpp = op + cpp + ", " + integer(handler) + ")";
        }
        return cpp;
    }

    std::string declaration() {
        expect("define");
        if (take("class")) {
            request_type_ = name();
            expect("implements"); expect("UnaryRequest"); expect("<"); expect("int"); expect(">");
            expect("as"); expect("pub"); expect("val"); expect("int");
            field_ = name(); expect(";"); expect("end"); expect("define");
        }
        expect("serial"); expect("actor"); actor_ = name();
        if (!request_type_.empty()) {
            if (actor_ == request_type_) fail("duplicate type");
            expect("receives"); expect(request_type_); expect("sends"); expect("int");
        }
        expect("as");
        if (take("mailbox")) mailbox();
        expect("receive"); expect("(");
        if (!take("ActorMail")) fail("handler requires ActorMail envelope");
        expect("<"); expect(request_type_.empty() ? "int" : request_type_); expect(">");
        mail_ = name();
        expect(")"); expect("->"); expect("void"); expect("{");
        std::string reply = "0";
        if (!request_type_.empty()) {
            expect(mail_); expect("."); expect("reply"); expect("(");
            reply = expression(true);
            expect(")"); expect("."); expect("unwrap"); empty_args(); expect(";");
            if (take("return")) expect(";");
        } else {
            expect("return"); expect(";");
        }
        expect("}"); expect("end");
        return reply;
    }

    Binding initializer() {
        const bool wait = take("await");
        if (!take(handle_)) {
            if (!wait) return {Kind::integer, expression()};
            auto& task = binding();
            if (task.kind != Kind::pending) fail("await requires an outstanding request");
            task.kind = Kind::consumed;
            return {Kind::result, "actor.wait(" + task.cpp + ")"};
        }
        expect(".");
        if (++operations_ > 256) fail("actor operation limit");
        if (take("try_send_result")) {
            if (wait || !request_type_.empty()) fail("expected synchronous int mail");
            expect("(");
            const auto value = expression();
            expect(")");
            return {Kind::result, "actor.try_send_result(" + value + ")"};
        }
        if (request_type_.empty() || (!take("ask") && !take("request")))
            fail("expected typed ask or request");
        expect("(");
        if (!take("new") || !take(request_type_)) fail("request does not match declared message type");
        expect("(");
        auto args = expression();
        expect(")");
        if (take(",")) {
            if (!take("timeout_ms")) fail("expected named timeout_ms");
            expect(":");
            args += ", " + expression();
        }
        expect(")");
        const auto call = "actor.ask(" + args + ")";
        if (wait) return {Kind::result, "actor.wait(" + call + ")"};
        return {Kind::pending, call};
    }

    std::string condition() {
        const bool negate = take("!");
        const auto& local = binding();
        if (local.kind != Kind::result) fail("condition requires result");
        expect(".");
        std::string cpp = local.cpp;
        if (take("unwrap")) {
            if (negate) fail("expected bool predicate");
            empty_args(); expect("!=");
            cpp += ".unwrap() != " + expression();
        } else {
            if (take("is_err")) cpp += ".is_err()";
            else { expect("is_ok"); cpp += ".is_ok()"; }
            empty_args();
        }
        return negate ? "!(" + cpp + ")" : cpp;
    }

    void statement(std::ostream& out) {
        if (take("val")) {
            const auto id = name();
            if (id == handle_ || locals_.count(id)) fail("duplicate binding");
            expect("=");
            const auto value = initializer();
            const auto cpp = "v" + std::to_string(locals_.size());
            locals_.emplace(id, Binding{value.kind, cpp});
            out << "    [[maybe_unused]] const auto " << cpp << " = " << value.cpp << ";\n";
        } else if (take("stop!")) {
            expect(handle_);
            stopped_ = true;
            out << "    actor.stop();\n";
        } else if (take("await")) {
            expect(handle_); expect("."); expect("get_done"); empty_args();
            if (!stopped_) fail("get_done requires prior stop!");
            out << "    actor.get_done();\n";
        } else if (take("if")) {
            const auto test = condition();
            expect("do"); expect("return");
            out << "    if (" << test << ") return " << expression() << ";\n";
            expect(";"); expect("fi");
            return;
        } else fail("expected statement or return");
        expect(";");
    }
public:
    explicit ActorApiParser(std::string_view source) : ActorSourceTokens(source, 16384, true) {}
    std::string emit() {
        const auto reply = declaration();
        expect("pub"); expect("susp"); expect("fnc"); expect("main"); empty_args();
        expect("->"); expect("int"); expect("{");
        expect("val"); handle_ = name(); expect("="); expect("await"); expect("spawn");
        expect(actor_); empty_args(); expect(";");
        std::ostringstream out;
        out << R"(#include "runtime/actor_api_v1.hpp"
#include <iostream>
using Api = oresforge::runtime::ActorApiV1;
static std::int64_t receive(OresActorI64Heap*, std::uint64_t, std::uint64_t,
                            [[maybe_unused]] std::int64_t payload,
                            oresforge::runtime::ActorFrameStack& frames) {
    frames.admit_bounded_callback(frames.current_turn());
    return )" << reply << R"(;
}
static std::int64_t guest([[maybe_unused]] Api& actor) {
)";
        while (!take("return")) statement(out);
        out << "    return " << expression() << ";\n}\n";
        expect(";"); expect("}");
        if (!token_.empty()) fail("trailing source");
        out << "int main() {\n    try {\n        const auto value = Api::execute(" << capacity_
            << R"(, receive, guest);
        std::cout << value << '\n' << std::flush;
        return std::cout ? static_cast<int>(static_cast<unsigned char>(value)) : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
)";
        return out.str();
    }
};
} // namespace
} // namespace oresforge::actor_source

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::string source;
    try {
        source = read_regular_source(argv[1], 16384, "E_SOURCE_LIMIT");
    } catch (const std::exception& error) {
        std::cerr << "E_ACTOR_INPUT " << error.what() << '\n';
        return 2;
    }
    try {
        std::cout << oresforge::actor_source::ActorApiParser(source).emit() << std::flush;
        return std::cout ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << "E_NOMINAL_SOURCE " << error.what() << '\n';
        return 1;
    }
}
