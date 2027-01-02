#pragma once
// `--pthreads=N`: how many threads the compiler itself may use, 1 to 256, with
// 4 as the default. The output is the same for every N. This compiler does all
// its work on one thread, so it is within every limit. It still refuses a bad
// count, so a command line means the same for every Atto compiler.
#include <charconv>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace oresforge::cli {
struct Pthreads {
  unsigned threads = 4;
  // The other arguments and a final null pointer, as in `argv`.
  std::vector<char*> arguments;
};

// An option after `--` belongs to someone else.
inline Pthreads take_pthreads(int argc, char** argv) {
  constexpr std::string_view option = "--pthreads";
  Pthreads result;
  bool seen = false, open = true;
  for (int i = 0; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (i > 0 && arg == "--") open = false;
    if (i == 0 || !open || !arg.starts_with(option) ||
        (arg.size() > option.size() && arg[option.size()] != '=')) {
      result.arguments.push_back(argv[i]);
      continue;
    }
    if (seen) throw std::runtime_error("E_PTHREADS: --pthreads was given more than once");
    seen = true;
    // Plain decimal digits only: no sign, space or leading zero.
    const auto text = arg.size() > option.size() ? arg.substr(option.size() + 1) : std::string_view();
    const auto end = text.data() + text.size();
    const auto [stop, error] = std::from_chars(text.data(), end, result.threads);
    if (text.empty() || text.front() == '0' || error != std::errc() || stop != end || result.threads > 256)
      throw std::runtime_error("E_PTHREADS: expected --pthreads=N with N from 1 to 256");
  }
  result.arguments.push_back(nullptr);
  return result;
}
}  // namespace oresforge::cli
