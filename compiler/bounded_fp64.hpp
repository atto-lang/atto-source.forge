#pragma once
// Closed Array<float> guest, SysV x86-64. The private probe ABI matches
// the LLVM checks: i64 (i64 index, i64* status), with a writable status.
// The 256 cells, saved guard and 32 expression spills occupy disjoint
// portions of a single frame. No instruction or label contains a user name.
#include "compiler/source_utf8.hpp"
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace oresforge::bounded_fp64 {
class Parser {
  using View = std::string_view;
  std::vector<View> tokens;
  std::size_t pos = 0;
  int length = 0, nodes = 0;
  View owner, selector;
  std::ostringstream out;

  [[noreturn]] static void bad(const char* code = "E_LAYOUT_SYNTAX") {
    throw std::runtime_error(std::string(code) + ": bounded FP64 source");
  }
  static bool digit(char c) { return c >= '0' && c <= '9'; }
  static bool letter(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  }
  void lex(View s) {
    if (s.size() > 65536) bad("E_SOURCE_LIMIT");
    source::validate_utf8(s);
    for (std::size_t i = 0; i < s.size();) {
      auto c = s[i];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++i; continue; }
      if (s.substr(i,2) == "//") {
        while (i < s.size() && s[i] != '\n' && s[i] != '\r') ++i;
        continue;
      }
      const auto start = i++;
      if (letter(c)) {
        while (i < s.size() && (letter(s[i]) || digit(s[i]))) ++i;
      } else if (digit(c)) {
        while (i < s.size() && digit(s[i])) ++i;
        if (i + 1 < s.size() && s[i] == '.' && digit(s[i+1])) {
          ++i;
          while (i < s.size() && digit(s[i])) ++i;
        }
      } else if (s.substr(start,2) == "==" || s.substr(start,2) == "!=" ||
                 s.substr(start,2) == "->") {
        ++i;
      } else if (View("(){}[]:;,.=+-*<>").find(c) == View::npos) bad();
      tokens.push_back(s.substr(start,i-start));
    }
  }
  View peek() const { return pos < tokens.size() ? tokens[pos] : View{}; }
  bool eat(View token) {
    if (peek() != token) return false;
    ++pos;
    return true;
  }
  void need(View token) { if (!eat(token)) bad(); }
  View name() {
    auto t = peek();
    if (t.empty() || !letter(t.front()) || t.size() > 64) bad();
    for (auto word : {"_", "int", "float", "bool", "void", "eq", "neq", "val",
                      "pub", "fnc", "let", "const", "mut", "return", "true", "false",
                      "if", "else", "then", "do", "fi", "for", "while", "actor", "set",
                      "borrow", "take", "copy", "define", "import", "await", "task"})
      if (t == word) bad("E_RESERVED");
    ++pos;
    return t;
  }
  std::int64_t integer() {
    const bool neg = eat("-");
    auto t = peek();
    if (t.empty() || !digit(t.front()) || t.size() > 19) bad("E_LAYOUT_TYPE");
    auto text = std::string(neg ? "-" : "") + std::string(t);
    std::int64_t value{};
    auto end = text.data() + text.size();
    auto result = std::from_chars(text.data(),end,value);
    if (result.ec != std::errc{} || result.ptr != end) bad("E_LAYOUT_TYPE");
    ++pos;
    return value;
  }
  void literal() {
    static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559);
    bool neg = eat("-");
    auto t = peek();
    if (t.empty() || !digit(t.front()) || t.find('.') == View::npos) bad("E_LAYOUT_TYPE");
    double value{};
    auto end = t.data() + t.size();
    auto r = std::from_chars(t.data(),end,value,std::chars_format::fixed);
    if (r.ec != std::errc{} || r.ptr != end || !std::isfinite(value)) bad("E_LAYOUT_TYPE");
    ++pos;
    out << "  movabsq $" << std::bit_cast<std::int64_t>(neg ? -value : value)
        << ",%rax\n  movq %rax,%xmm0\n";
  }
  std::string cell(bool read) {
    need(owner);
    const bool get = read && eat(".");
    if (get) { need("get"); need("("); } else need("[");
    std::string address;
    if (!selector.empty() && eat(selector)) {
      // Reject negative and overlarge indices as unsigned i64 values
      // before the address calculation. Do this only on the taken path.
      out << "  cmpq $" << length << ",%rdi\n  jae .Lbounds\n";
      address = "(%rsp,%rdi,8)";
    } else {
      auto index = integer();
      if (index < 0 || index >= length) bad("E_LAYOUT_BOUNDS");
      address = std::to_string(index*8) + "(%rsp)";
    }
    need(get ? ")" : "]");
    return address;
  }
  void spend() { if (++nodes > 128) bad("E_SOURCE_LIMIT"); }
  void expr(int depth = 0, int minimum = 0) {
    if (depth >= 32) bad("E_SOURCE_LIMIT");
    spend();
    if (eat("-")) {
      expr(depth+1,3);
      out << "  movabsq $-9223372036854775808,%rax\n  movq %rax,%xmm1\n  xorpd %xmm1,%xmm0\n";
    } else if (eat("(")) {
      expr(depth+1); need(")");
    } else if (peek() == owner) {
      const auto src = cell(true);
      out << "  movsd " << src << ",%xmm0\n";
    } else literal();
    for (;;) {
      auto op = peek();
      int prec = op == "*" ? 2 : (op == "+" || op == "-") ? 1 : 0;
      if (prec == 0 || prec < minimum) break;
      spend(); ++pos;
      const int spill = 2056 + 8*depth;
      out << "  movsd %xmm0," << spill << "(%rsp)\n";
      expr(depth+1,prec+1);
      out << "  movsd " << spill << "(%rsp),%xmm1\n  "
          << (op == "+" ? "addsd" : op == "-" ? "subsd" : "mulsd")
          << " %xmm0,%xmm1\n  movapd %xmm1,%xmm0\n";
    }
  }
  void result() {
    need("return");
    const auto value = integer();
    need(";");
    out << "  movabsq $" << value << ",%rax\n  jmp .Ldone\n";
  }
  void guard(bool prefix, int step) {
    need("if");
    expr();
    const bool equal = eat("eq") || eat("==");
    if (!equal && !eat("neq") && !eat("!=")) bad();
    out << "  movsd %xmm0,2048(%rsp)\n";
    expr();
    const bool brace = !prefix && eat("{");
    if (!brace) need(prefix ? "then" : "do");
    // Unordered is unequal. Do not silently classify NaN as equal.
    out << "  ucomisd 2048(%rsp),%xmm0\n";
    if (equal) out << "  jp .Lnext" << step << "\n  jne .Lnext" << step << "\n";
    else out << "  jp .Lhit" << step << "\n  je .Lnext" << step << "\n.Lhit" << step << ":\n";
    result();
    need(brace ? "}" : "fi");
    out << ".Lnext" << step << ":\n";
  }

public:
  static std::string compile(View s) {
    Parser p;
    p.lex(s);
    return p.emit();
  }
private:
  std::string emit() {
    out.imbue(std::locale::classic());
    eat("pub"); need("fnc");
    const bool probe = eat("probe");
    if (!probe) need("main");
    need("(");
    if (probe) { need("int"); selector = name(); }
    need(")");
    if (!eat(":")) need("->");
    for (auto word : {"int","{","val","Array","<","float",">"}) need(word);
    owner = name();
    if (owner == selector) bad("E_RESERVED");
    need("="); need("[");
    const char* symbol = probe ? "atto_fp64_probe" : "atto_fp64_main";
    out << ".text\n.globl " << symbol << "\n.type " << symbol << ",@function\n"
        << symbol << ":\n  subq $2312,%rsp\n";
    if (probe) out << "  movq $0,(%rsi)\n";
    while (!eat("]")) {
      if (length == 256) bad("E_SOURCE_LIMIT");
      literal();
      out << "  movsd %xmm0," << 8*length << "(%rsp)\n";
      ++length;
      if (!eat(",")) { need("]"); break; }
    }
    need(";");
    int steps = 0;
    while (peek() != "return") {
      if (++steps > 1024) bad("E_SOURCE_LIMIT");
      nodes = 0;
      bool prefix = eat("do");
      if (prefix || peek() == "if") guard(prefix,steps);
      else {
        auto dst = cell(false);
        need("="); expr(); need(";");
        out << "  movsd %xmm0," << dst << "\n";
      }
    }
    result(); need("}");
    if (pos != tokens.size()) bad();
    if (probe) out << ".Lbounds:\n  movq $1,(%rsi)\n  xorl %eax,%eax\n";
    out << ".Ldone:\n  addq $2312,%rsp\n  ret\n.size " << symbol << ",.-" << symbol
        << "\n.section .note.GNU-stack,\"\",@progbits\n";
    return out.str();
  }
};
} // namespace oresforge::bounded_fp64
