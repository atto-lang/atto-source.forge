// File-local modules with plain and dotted names, through both frontends.
// Authority: atto-spec import-selectors-v1, sections 2 and 4.
#include "compiler/call_native.hpp"
#include "compiler/frontend.hpp"
#include "compiler/module_names.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void require(bool ok, const std::string& why) {
  if (!ok) throw std::runtime_error(why);
}
std::int64_t inlined(std::string_view source) { return oresforge::interpret(oresforge::parse_source(source)); }
std::int64_t called(std::string_view source) {
  return oresforge::calls::interpret(oresforge::calls::parse(source), {});
}
void runs(const std::string& source, std::int64_t expected) {
  require(inlined(source) == expected, "inlined result differs: " + source);
  require(called(source) == expected, "call result differs: " + source);
}
/// Both frontends reject with `code` at the byte where `at` starts.
void rejects(const std::string& source, std::string_view code, std::string_view at) {
  const auto offset = source.rfind(at);
  require(offset != std::string::npos, "bad test marker: " + source);
  for (const auto run : {inlined, called}) {
    std::string message;
    try {
      (void)run(source);
    } catch (const std::runtime_error& error) {
      message = error.what();
    }
    require(message.starts_with(code), "expected " + std::string(code) + ", got '" + message + "': " + source);
    require(message.ends_with(" at byte " + std::to_string(offset)), "wrong position '" + message + "': " + source);
  }
}
const std::string kMain = "pub fnc main(): int { return ";
std::string main_returns(const std::string& value) { return kMain + value + "; }"; }

void accepted() {
  for (const std::string name : {"foo", "foo.bar.baz", "a.b.c.d.e.f.g.h"}) {
    const auto body = " pub fnc one(): int { return 41; } ";
    runs("define module " + name + " as" + body + "end " + main_returns(name + ".one() + 1"), 42);
    runs("define module " + name + " {" + body + "} " + main_returns(name + ".one() + 1"), 42);
    runs("define pub module " + name + " {" + body + "} " + main_returns(name + ".one() + 1"), 42);
    runs(main_returns(name + ".one() + 1") + " define module " + name + " as" + body + "end", 42);
  }
  // One flat name: no prefix has to exist, and prefixes stay separate modules.
  const std::string flat =
      "define module foo { pub fnc bar(): int { return 1; } pub fnc f(): int { return 10; } } "
      "define module foo.bar as pub fnc f(): int { return 100; } end "
      "define module foo.bar.baz { pub fnc f(): int { return 1000; } } ";
  runs(flat + main_returns("foo.bar() + foo.f() + foo.bar.f() + foo.bar.baz.f()"), 1111);
  // A member calls its private sibling by its bare name.
  runs("define module foo.bar { fnc twice(int n): int { return n * 2; } "
       "pub fnc run(int n): int { return twice(n) + 2; } } " + main_returns("foo.bar.run(20)"), 42);
  // The same member name in two modules and at file level stays separate.
  runs("fnc f(): int { return 1; } define module a.b { pub fnc f(): int { return 10; } } "
       "define module a.c { pub fnc f(): int { return 100; } } " + main_returns("f() + a.b.f() + a.c.f()"), 111);
  // Comments may separate the parts of a name.
  runs("define module foo /* x */ . bar { pub fnc one(): int { return 42; } } " +
       main_returns("foo. /* y */ bar.one()"), 42);
  // Only a function that uses the path is limited in its local names.
  runs("define module foo.bar { pub fnc one(): int { return 40; } } "
       "fnc other(int foo): int { return foo; } " + main_returns("foo.bar.one() + other(2)"), 42);
}

void rejected() {
  const std::string foo = "define module foo.bar { fnc hidden(): int { return 1; } pub fnc one(): int { return 1; } } ";
  rejects(foo + main_returns("foo.bar.hidden()"), "E_PRIVATE", "foo.bar.hidden");
  rejects(foo + main_returns("foo.bar.missing()"), "E_UNBOUND", "foo.bar.missing");
  rejects(foo + kMain + "0; } fnc other(int foo): int { return foo.bar.one() + foo; }",
          "E_MODULE_PATH_AMBIGUOUS", "foo.bar.one");
  rejects(foo + "define module foo.bar { } " + main_returns("1"), "E_DUPLICATE", "foo.bar { } ");
  rejects("define module foo { pub fnc a(): int { return 1; } pub fnc a(): int { return 2; } } " + main_returns("1"),
          "E_DUPLICATE", "a(): int { return 2");
  rejects("define module a.b.c.d.e.f.g.h.i { } " + main_returns("1"), "E_SOURCE_LIMIT", "a.b.c");
  rejects("define module foo.end { } " + main_returns("1"), "E_RESERVED", "end {");
  for (const std::string name : {"abstract", "trait.foo", "foo.unless"})
    rejects("define module " + name + " { } " + main_returns("1"), "E_RESERVED",
            name == "trait.foo" ? "trait" : name == "foo.unless" ? "unless" : "abstract");
  // The closer has to match the opener.
  rejects("define module foo { pub fnc a(): int { return 1; } end " + main_returns("1"), "E_SYNTAX", "end ");
  rejects("define module foo as pub fnc a(): int { return 1; } } " + main_returns("1"), "E_SYNTAX", "} pub fnc main");
}

void unchanged() {
  // `module` in a string, a comment or a name is not a module.
  for (const std::string_view source : {"// define module foo as\npub fnc main(): int { return 1; }",
                                        "pub fnc main(): int { val module: int = 1; return module; }", ""})
    require(oresforge::module_names::flatten(source).empty(), "unexpected edits: " + std::string(source));
}
}  // namespace

int main() {
  try {
    accepted();
    rejected();
    unchanged();
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
