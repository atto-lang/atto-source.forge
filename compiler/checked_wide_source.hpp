#pragma once
#include "codegen/checked_wide.hpp"
#include "include/atto/int_division.hpp"
#include <string_view>

namespace oresforge::wide {
// Experimental, closed scalar profile. Only two homogeneous parameters and
// one return expression. No user identifier is interpolated into emitted C.
class Source {
    using View = std::string_view;
    View input, token;
    Type type{};
    std::vector<Instruction> body;

    [[noreturn]] static void reject() {
        throw std::invalid_argument("E_CHECKED_WIDE_SOURCE: unsupported wide expression");
    }
    static bool letter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }
    void next() {
        const auto start = input.find_first_not_of(" \n\r\t");
        if (start == View::npos) { input = {}; token = {}; return; }
        input.remove_prefix(start);
        std::size_t n = 1;
        if (letter(input[0])) {
            while (n < input.size() && (letter(input[n]) ||
                   (input[n] >= '0' && input[n] <= '9'))) ++n;
        }
        token = input.substr(0, n);
        input.remove_prefix(n);
    }
    bool take(View text) {
        if (token != text) return false;
        next();
        return true;
    }
    void require(View text) { if (!take(text)) reject(); }
    Type width() {
        if (take("i128")) return Type::I128;
        if (take("u128")) return Type::U128;
        if (take("i256")) return Type::I256;
        if (take("u256")) return Type::U256;
        reject();
    }
    Value append(Op op, Value a, Value b) {
        if (body.size() >= 32) reject();
        body.push_back({op, a, b});
        return {type, static_cast<unsigned>(body.size() + 1)};
    }
    Value expression(unsigned depth, unsigned min_prec = 1) {
        if (depth > 32) reject();
        Value a{};
        if (take("(")) {
            a = expression(depth + 1);
            require(")");
        } else if (take("Integer")) {
            require(".");
            const Op op = take("div_trunc") ? Op::Div : Op::Rem;
            if (op == Op::Rem) require("rem");
            require("(");
            const auto x = expression(depth + 1);
            require(",");
            const auto y = expression(depth + 1);
            require(")");
            a = append(op, x, y);
        } else if (take("a")) a = {type, 0};
        else if (take("b")) a = {type, 1};
        else reject();
        for (;;) {
            if (token == "/") throw std::invalid_argument(atto::forge::int_division_error);
            const unsigned prec = token == "+" || token == "-" ? 1 :
                                  token == "*" ? 2 : 0;
            if (prec < min_prec) return a;
            const Op op = token == "+" ? Op::Add : token == "-" ? Op::Sub : Op::Mul;
            next();
            const auto b = expression(depth + 1, prec + 1);
            a = append(op, a, b);
        }
    }
public:
    explicit Source(View source) : input(source) {}
    std::string compile() {
        if (input.size() > 4096) reject();
        next();
        require("pub"); require("fnc"); require("main"); require("(");
        type = width();
        // Fixed names keep this narrow profile independent of keyword tables.
        require("a"); require(",");
        if (width() != type) reject();
        require("b"); require(")"); require(":");
        if (width() != type) reject();
        require("{"); require("return");
        const auto result = expression(0);
        require(";"); require("}");
        if (!token.empty() || body.empty() || result.slot != body.size() + 1) reject();
        return "#include \"atto/checked_wide.h\"\n" + emit_checked_c(type, body, 0) +
            "enum atto_wide_status atto_wide_eval(uint32_t *out, const uint32_t *a, "
            "const uint32_t *b) { return atto_wide_fn_0(out, a, b); }\n";
    }
};
} // namespace oresforge::wide
