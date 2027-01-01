#pragma once
// File-local modules, with plain or dotted names (atto-spec
// import-selectors-v1, sections 2 and 4).
//
// `define module foo.bar.baz as ... end` and `define module foo.bar.baz { ... }`
// declare one flat logical name. It is not nested in `foo.bar`, and no prefix
// has to exist. The result is a table of source edits that turns every member
// into a plain function. A tokenizer applies them as it reaches each offset, so
// diagnostics keep their byte positions and no parser sees a module.
#include "include/atto/portable_unicode_identifier.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace oresforge::module_names {
struct Edit { std::size_t end; std::string name; };  // an empty name removes
using Edits = std::map<std::size_t, Edit>;           // keyed by first byte

namespace detail {
inline constexpr std::string_view kPrefix = "__atto_module_";
inline constexpr std::size_t kMaxComponents = 8, kMaxModules = 64;

struct Token { char kind; std::size_t begin, end; };  // 'w' for a word, else its byte
struct Member { std::string symbol; bool is_public; };
struct Module { std::map<std::string_view, Member> members; std::size_t begin = 0, end = 0; };

[[noreturn]] inline void fail(std::string_view what, std::size_t at) {
  throw std::runtime_error(std::string(what) + " at byte " + std::to_string(at));
}

class Flattener {
 public:
  explicit Flattener(std::string_view source) : source_(source) { scan(); }
  Edits run() {
    bool found = false;
    for (std::size_t i = 0; i < tokens_.size() && !found; ++i) found = header(i).has_value();
    if (!found) return {};
    for (std::size_t i = 0; i < tokens_.size(); ++i)
      if (word(i).starts_with(kPrefix)) fail("E_RESERVED: reserved module symbol", begin(i));
    declare();
    for (std::size_t i = 0; i < tokens_.size();) {
      const auto end = function(i) && !word(i + 1).empty() ? body_end(i + 1) : std::nullopt;
      if (!end) { ++i; continue; }
      resolve(i, *end);
      i = *end;
    }
    return std::move(edits_);
  }

 private:
  std::string_view source_;
  std::vector<Token> tokens_;
  std::map<std::string, Module> modules_;
  Edits edits_;

  void scan() {
    using atto::forge::scalar::unicode_at;
    using atto::forge::scalar::portable_name_part;
    using atto::forge::scalar::portable_name_start;
    for (std::size_t at = 0; at < source_.size();) {
      const char c = source_[at];
      const auto rest = source_.substr(at);
      if (rest.starts_with("//")) {
        at = std::min(source_.find_first_of("\r\n", at), source_.size());
      } else if (rest.starts_with("/*")) {
        std::size_t depth = 1;
        for (at += 2; at < source_.size() && depth;) {
          const auto pair = source_.substr(at, 2);
          if (pair == "/*") ++depth;
          if (pair == "*/") --depth;
          at += pair == "/*" || pair == "*/" ? 2 : 1;
        }
      } else if (c == '"' || c == '\'' || c == '`') {
        const auto begin = at++;
        while (at < source_.size() && source_[at] != c) at += source_[at] == '\\' ? 2 : 1;
        at = std::min(at + 1, source_.size());
        tokens_.push_back({'"', begin, at});
      } else if (const auto first = unicode_at(source_, at); first.width && portable_name_start(first.value)) {
        const auto begin = at;
        for (auto next = first; next.width && portable_name_part(next.value); next = unicode_at(source_, at))
          at += next.width;
        tokens_.push_back({'w', begin, at});
      } else {
        // Digits and other bytes only separate names here.
        if (std::string_view(" \t\r\n\v\f").find(c) == std::string_view::npos)
          tokens_.push_back({c, at, at + 1});
        ++at;
      }
    }
  }
  std::string_view word(std::size_t i) const {
    if (i >= tokens_.size() || tokens_[i].kind != 'w') return {};
    return source_.substr(tokens_[i].begin, tokens_[i].end - tokens_[i].begin);
  }
  bool is(std::size_t i, std::string_view text) const { return word(i) == text; }
  bool punct(std::size_t i, char c) const { return i < tokens_.size() && tokens_[i].kind == c; }
  std::size_t begin(std::size_t i) const { return i < tokens_.size() ? tokens_[i].begin : source_.size(); }
  void edit(std::size_t first, std::size_t last, std::string name = {}) {
    edits_.insert_or_assign(tokens_[first].begin, Edit{tokens_[last].end, std::move(name)});
  }
  /// The index of the name, when a module header starts at `i`.
  std::optional<std::size_t> header(std::size_t i) const {
    const auto module = i + 1 + (is(i + 1, "pub") ? 1 : 0);
    if (is(i, "define") && is(module, "module")) return module + 1;
    return std::nullopt;
  }
  std::size_t components(std::size_t i) const {
    if (word(i).empty()) return 0;
    std::size_t count = 1;
    while (punct(i + 2 * count - 1, '.') && !word(i + 2 * count).empty()) ++count;
    return count;
  }
  std::string path(std::size_t i, std::size_t count) const {
    std::string name(word(i));
    for (std::size_t k = 1; k < count; ++k) name.append(".").append(word(i + 2 * k));
    return name;
  }
  /// `routine` and `fnc` declare the same kind of function here.
  bool function(std::size_t i) const { return is(i, "fnc") || is(i, "routine"); }
  /// The index after the braced body of the function whose name is at `i`.
  std::optional<std::size_t> body_end(std::size_t i) const {
    while (i < tokens_.size() && !punct(i, '{') && !punct(i, '}')) ++i;
    if (!punct(i, '{')) return std::nullopt;
    for (std::size_t depth = 0; i < tokens_.size(); ++i) {
      if (punct(i, '{')) ++depth;
      if (punct(i, '}') && --depth == 0) return i + 1;
    }
    return std::nullopt;
  }
  static bool reserved(std::string_view name) {
    // The keyword table of atto-spec chapter 16, then words of this frontend.
    for (const std::string_view word : {
         "abstract", "actor", "arr", "as", "async", "await", "block", "break", "catch", "cb", "class",
         "conforms", "const", "continue", "contract", "cpu", "def", "default", "defer", "define", "do",
         "done", "elif", "else", "elseif", "end", "eq", "extends", "false", "fi", "finally", "fnc",
         "for", "from", "generator", "gpu", "if", "ifnot", "impl", "implements", "import", "interface",
         "is", "isoactor", "let", "loop", "match", "matches", "module", "mut", "namespace", "nb", "neq",
         "new", "nlex", "null", "obj", "of", "over", "panic", "private", "pub", "quantum", "raise",
         "readch", "recover", "return", "routine", "rt", "select", "self", "shared", "spawn", "static",
         "struct", "super", "suspends", "switch", "then", "throw", "trait", "trap", "true", "try",
         "type", "typeof", "types", "unless", "untrusted", "val", "void", "while", "writech", "yield",
         "set", "int", "bool", "enum", "use", "main"})
      if (name == word) return true;
    return false;
  }
  void declare() {
    std::size_t depth = 0;
    for (std::size_t i = 0; i < tokens_.size();) {
      const auto name_at = depth ? std::nullopt : header(i);
      if (!name_at) {
        if (punct(i, '{')) ++depth;
        if (punct(i, '}') && depth) --depth;
        ++i;
        continue;
      }
      const auto count = components(*name_at);
      if (!count) fail("E_SYNTAX: expected a module name", begin(*name_at));
      if (count > kMaxComponents) fail("E_SOURCE_LIMIT: module name exceeds eight components", begin(*name_at));
      if (modules_.size() == kMaxModules) fail("E_SOURCE_LIMIT: too many modules", begin(i));
      for (std::size_t k = 0; k < count; ++k)
        if (reserved(word(*name_at + 2 * k))) fail("E_RESERVED: reserved word in a module name", begin(*name_at + 2 * k));
      const auto name = path(*name_at, count);
      if (modules_.contains(name)) fail("E_DUPLICATE: duplicate module '" + name + "'", begin(*name_at));
      const auto open = *name_at + 2 * count - 1;
      const bool braced = punct(open, '{');
      if (!braced && !is(open, "as")) fail("E_SYNTAX: expected 'as' or '{' after a module name", begin(open));
      const auto prefix = std::string(kPrefix) + std::to_string(modules_.size()) + "_";
      Module module;
      module.begin = open + 1;
      edit(i, open);
      i = open + 1;
      while (!(braced ? punct(i, '}') : is(i, "end"))) {
        const bool is_public = is(i, "pub");
        if (is_public) { edit(i, i); ++i; }
        const auto end = function(i) && !word(i + 1).empty() && punct(i + 2, '(') ? body_end(i + 1) : std::nullopt;
        if (!end) fail("E_SYNTAX: expected a module function or the end of module '" + name + "'", begin(i));
        const auto symbol = prefix + std::to_string(module.members.size());
        if (!module.members.emplace(word(i + 1), Member{symbol, is_public}).second)
          fail("E_DUPLICATE: duplicate module member '" + name + "." + std::string(word(i + 1)) + "'", begin(i + 1));
        edit(i + 1, i + 1, symbol);
        i = *end;
      }
      module.end = i;
      edit(i, i);
      ++i;
      modules_.emplace(name, std::move(module));
    }
  }
  /// Rewrites the calls of the function between the two token indexes:
  /// `module.member` and, inside a module, the bare name of a sibling.
  void resolve(std::size_t first, std::size_t end) {
    struct Use { std::size_t at, count; const std::string* name; const Module* module; };
    std::vector<Use> uses;
    std::vector<std::size_t> bare;
    std::set<std::string_view> names;
    for (std::size_t i = first + 2; i < end; ++i) {
      if (word(i).empty() || punct(i - 1, '.')) continue;
      // The longest declared name that is followed by a member wins.
      std::size_t count = std::min(components(i), kMaxComponents);
      auto module = modules_.end();
      for (; count; --count)
        if (punct(i + 2 * count - 1, '.') && (module = modules_.find(path(i, count))) != modules_.end()) break;
      if (count) {
        uses.push_back({i, count, &module->first, &module->second});
        i += 2 * count;
      } else if (punct(i + 1, '(') || (punct(i + 1, ':') && punct(i + 2, ':'))) {
        bare.push_back(i);
      } else {
        names.insert(word(i));
      }
    }
    const Module* owner = nullptr;
    for (const auto& [name, module] : modules_) if (first >= module.begin && first < module.end) owner = &module;
    for (const auto& use : uses) {
      // Neither reading of `foo.f()` may win silently.
      if (names.contains(word(use.at)))
        fail("E_MODULE_PATH_AMBIGUOUS: '" + std::string(word(use.at)) +
             "' starts a module path and is also a name in this function", begin(use.at));
      const auto member = use.module->members.find(word(use.at + 2 * use.count));
      const auto shown = *use.name + "." + std::string(word(use.at + 2 * use.count));
      if (member == use.module->members.end()) fail("E_UNBOUND: unknown module member '" + shown + "'", begin(use.at));
      if (!member->second.is_public && owner != use.module)
        fail("E_PRIVATE: private module member '" + shown + "' is not externally accessible", begin(use.at));
      edit(use.at, use.at + 2 * use.count, member->second.symbol);
    }
    if (!owner) return;
    for (const auto i : bare) {
      const auto member = owner->members.find(word(i));
      if (member != owner->members.end() && !names.contains(word(i))) edit(i, i, member->second.symbol);
    }
  }
};
}  // namespace detail

inline Edits flatten(std::string_view source) {
  // Most sources have no module; their tokens stay exactly as they were.
  if (source.find("module") == std::string_view::npos) return {};
  return detail::Flattener(source).run();
}
}  // namespace oresforge::module_names
