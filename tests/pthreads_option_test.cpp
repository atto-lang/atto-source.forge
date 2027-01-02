// The `--pthreads=N` option: which counts are read, and which are refused.
#include "../compiler/pthreads_option.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {
struct Taken {
  unsigned threads = 0;
  std::vector<std::string> arguments;
  std::string error;
};

Taken take(std::vector<std::string> words) {
  words.insert(words.begin(), "oresforge");
  std::vector<char*> argv;
  for (auto& word : words) argv.push_back(word.data());
  Taken taken;
  try {
    const auto read = oresforge::cli::take_pthreads(static_cast<int>(argv.size()), argv.data());
    taken.threads = read.threads;
    for (const char* word : read.arguments)
      if (word) taken.arguments.emplace_back(word);
  } catch (const std::runtime_error& error) {
    taken.error = error.what();
  }
  return taken;
}

void check(bool holds, const std::string& what) {
  if (holds) return;
  std::fprintf(stderr, "FAIL %s\n", what.c_str());
  std::exit(1);
}
}  // namespace

int main() {
  const std::vector<std::string> plain{"oresforge", "check", "a.atto"};
  check(take({"check", "a.atto"}).threads == 4, "the default is 4");
  for (const unsigned threads : {1U, 2U, 5U, 256U}) {
    const auto option = "--pthreads=" + std::to_string(threads);
    for (const auto& taken : {take({option, "check", "a.atto"}), take({"check", option, "a.atto"}),
                              take({"check", "a.atto", option})})
      check(taken.threads == threads && taken.arguments == plain, option);
  }
  for (const std::string option : {"--pthreads", "--pthreads=", "--pthreads=0", "--pthreads=257",
                                   "--pthreads=-1", "--pthreads=+5", "--pthreads=05", "--pthreads= 5",
                                   "--pthreads=5.0", "--pthreads=four", "--pthreads=99999999999999999999"})
    check(take({option, "check"}).error == "E_PTHREADS: expected --pthreads=N with N from 1 to 256",
          option);
  check(take({"--pthreads=2", "--pthreads=2"}).error == "E_PTHREADS: --pthreads was given more than once",
        "a second option");
  check(take({"--", "--pthreads=x"}).arguments.size() == 3, "after --");
  check(take({"--pthreadsx"}).arguments.size() == 2, "another option");
  std::puts("PASS pthreads option");
}
