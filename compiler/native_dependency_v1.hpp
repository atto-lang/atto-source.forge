#pragma once
#include "compiler/source_input.hpp"
#include "../native-deps/handle_plan.hpp"
#include <charconv>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <string>

namespace oresforge::native_dependency_v1 {
using View = std::string_view;
inline void require(bool ok) {
    if (!ok) throw std::invalid_argument("E_NATIVE_SOURCE");
}
inline bool identifier(View s) {
    return !s.empty() && s.size() <= 63 && !(s[0] >= '0' && s[0] <= '9') &&
        s.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") == View::npos;
}

// Closed, ASCII scalar import grammar. Tokens are never copied verbatim
// into instruction operands. Quoted package names do not accept escapes.
class Reader {
    View input;
    void skip() {
        while (!input.empty()) {
            if (input.starts_with("//")) {
                const auto line = input.substr(0,input.find_first_of("\r\n"));
                auto start = line.find_first_not_of(" \t\f\v",2);
                require(start == View::npos || !line.substr(start).starts_with("oreslang:checked-i64"));
                input.remove_prefix(line.size());
            } else if (input.starts_with("/*")) {
                input.remove_prefix(2);
                unsigned depth = 1;
                while (depth) {
                    require(!input.empty());
                    if (input.starts_with("/*")) {
                        require(++depth <= 64);
                        input.remove_prefix(2);
                    } else if (input.starts_with("*/")) {
                        --depth;
                        input.remove_prefix(2);
                    } else input.remove_prefix(1);
                }
            } else if (View(" \t\v\n\r\f").find(input.front()) != View::npos) {
                input.remove_prefix(1);
            } else break;
        }
    }
public:
    explicit Reader(View s): input(s) {
        require(input.size() <= 262144);
        for (unsigned char c : s) require(c && c < 127 && c != 27);
    }
    View token() {
        skip();
        require(!input.empty());
        auto n = input.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789");
        if (n == View::npos) n = input.size();
        if (input.front() == '"') {
            const auto end = input.find('"',1);
            require(end != View::npos);
            n = end+1;
        }
        if (!n) n=1;
        const View value = input.substr(0,n);
        input.remove_prefix(n);
        return value;
    }
    void take(View expected) { require(token() == expected); }
    View name() {
        const auto value = token();
        require(identifier(value));
        for (auto reserved : {"unsafe","mut","susp","suspends","main","int","pub","fnc",
                              "import","from","return","const","let","val"})
            require(value != reserved);
        return value;
    }
    int64_t integer() {
        View value = token();
        std::string digits;
        if (value == "-") { digits = "-"; value = token(); }
        require(value.size() <= 64 && value.front() != '_' && value.back() != '_' &&
                value.find("__") == View::npos);
        for (char c : value) {
            if (c == '_') continue;
            require(c >= '0' && c <= '9');
            digits += c;
        }
        int64_t result = 0;
        auto end = digits.data()+digits.size();
        auto parsed = std::from_chars(digits.data(),end,result);
        require(parsed.ec == std::errc{} && parsed.ptr == end);
        return result;
    }
    void finish() { skip(); require(input.empty()); }
};

#if defined(__linux__) && defined(__aarch64__) && !defined(ATTO_TENANT_ONLY)
// AAPCS64 preserves main's argc and argv in w0 and x1. The fixed launcher
// tail branch keeps the original link register and stack alignment.
inline void arm_entry(View package, View symbol, View hash, View plan = {}) {
    std::cout << ".section .rodata\n.Lpkg: .asciz \"" << package
              << "\"\n.Lsym: .asciz \"" << symbol << "\"\n.Lhash: .asciz \"" << hash << "\"\n";
    if (!plan.empty()) std::cout << ".Lplan: .asciz \"" << plan << "\"\n";
    std::cout << ".text\n.balign 4\n.globl main\n.type main,%function\nmain:\n"
                 " adrp x2, .Lpkg\n add x2, x2, :lo12:.Lpkg\n"
                 " adrp x3, .Lsym\n add x3, x3, :lo12:.Lsym\n"
                 " adrp x4, .Lhash\n add x4, x4, :lo12:.Lhash\n";
    if (!plan.empty()) std::cout << " adrp x5, .Lplan\n add x5, x5, :lo12:.Lplan\n";
}
inline int arm_finish() {
    std::cout << ".size main,.-main\n.ltorg\n"
                 ".section .note.GNU-stack,\"\",%progbits\n" << std::flush;
    return std::cout ? 0 : 1;
}
#endif

inline int run(int argc, char **argv) {
#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__)) && !defined(ATTO_TENANT_ONLY)
    const bool session = argc == 7 && View(argv[1]) == "--native-session-v1";
    const bool buffer = argc == 8 && View(argv[7]) == "bytes->bytes";
    if ((!buffer && argc != 7) || (!session && View(argv[1]) != "--native-dep-v1") || View(argv[2]) != "regular")
        return 1;
    try {
        View package(argv[3]), symbol(argv[4]), hash(argv[5]);
        require(identifier(package) && identifier(symbol) && symbol != "try_publish");
        require(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == View::npos);
        struct stat info{};
        require(View(argv[6]).ends_with(".atto") && !::lstat(argv[6],&info) && S_ISREG(info.st_mode));
        auto source = read_regular_source(argv[6],262144,"native source exceeds limit");
        Reader r(source);
        if (session) {
            std::string plan;
            require(package == "archive_store" && symbol == "session_blocking");
            require(atto_native::handle_plan(source,plan) && !plan.empty() && plan.size() <= 1024 &&
                    plan.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") == View::npos);
#if defined(__aarch64__)
            arm_entry(package, symbol, hash, plan);
            std::cout << " b atto_native_launch_session\n";
            return arm_finish();
#else
            // System V AMD64 leaves argc/argv in edi/rsi. Plan is argument six.
            std::cout << ".section .rodata\n.Lpkg: .asciz \"" << package
                      << "\"\n.Lsym: .asciz \"" << symbol << "\"\n.Lhash: .asciz \"" << hash
                      << "\"\n.Lplan: .asciz \"" << plan
                      << "\"\n.text\n.globl main\n.type main,@function\nmain:\n"
                         " leaq .Lpkg(%rip),%rdx\n leaq .Lsym(%rip),%rcx\n"
                         " leaq .Lhash(%rip),%r8\n leaq .Lplan(%rip),%r9\n"
                         " jmp atto_native_launch_session@PLT\n.size main,.-main\n"
                         ".section .note.GNU-stack,\"\",@progbits\n" << std::flush;
            return std::cout ? 0 : 1;
#endif
        }
        r.take("import");
        const auto alias = r.name();
        r.take("from");
        r.take("\"native:"+std::string(package)+"\"");
        for (auto word : {";","pub","fnc","main","("}) r.take(word);
        const auto type = r.token();
        const bool bytes = type == "Bytes";
        View parameter;
        if (bytes) {
            parameter = r.name();
            require(parameter != alias);
            r.take(")");
        } else require(type == ")");
        require(!buffer || bytes);
        r.take(":");
        r.take(buffer ? "Bytes" : "int");
        r.take("{");
        r.take("return");
        require(r.name() == alias);
        r.take(".");
        require(r.name() == symbol);
        r.take("(");
        int64_t a = 0, b = 0;
        if (bytes) {
            require(r.name() == parameter);
        } else {
            a = r.integer();
            r.take(",");
            b = r.integer();
        }
        for (auto word : {")",";","}"}) r.take(word);
        r.finish();

#if defined(__aarch64__)
        arm_entry(package, symbol, hash);
        if (bytes) {
            std::cout << (buffer ? " b atto_native_launch_buffer\n"
                                 : " b atto_native_launch_bytes\n");
        } else {
            // Only parsed i64 values enter the assembler's literal pool.
            std::cout << " ldr x5, =" << std::to_string(a)
                      << "\n ldr x6, =" << std::to_string(b)
                      << "\n b atto_native_launch\n";
        }
        return arm_finish();
#else
        // System V AMD64: argc/argv stay in edi/rsi. The five-argument
        // byte launcher uses a tail jump, preserving stack alignment.
        std::cout << ".section .rodata\n.Lpkg: .asciz \"" << package
                  << "\"\n.Lsym: .asciz \"" << symbol << "\"\n.Lhash: .asciz \"" << hash
                  << "\"\n.text\n.globl main\n.type main,@function\nmain:\n"
                     " leaq .Lpkg(%rip),%rdx\n leaq .Lsym(%rip),%rcx\n"
                     " leaq .Lhash(%rip),%r8\n";
        if (bytes) {
            std::cout << (buffer ? " jmp atto_native_launch_buffer@PLT\n"
                                 : " jmp atto_native_launch_bytes@PLT\n");
        } else {
            std::cout << " movabsq $" << std::to_string(a)
                      << ",%r9\n movabsq $" << std::to_string(b)
                      << ",%rax\n pushq %rax\n call atto_native_launch@PLT\n"
                         " addq $8,%rsp\n ret\n";
        }
        std::cout << ".size main,.-main\n"
                     ".section .note.GNU-stack,\"\",@progbits\n" << std::flush;
        return std::cout ? 0 : 1;
#endif
    } catch (const std::exception&) {
        std::cerr << "E_NATIVE_SOURCE\n";
        return 1;
    }
#else
    (void)argc; (void)argv;
    return 1;
#endif
}
} // namespace oresforge::native_dependency_v1
