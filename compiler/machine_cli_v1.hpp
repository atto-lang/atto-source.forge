#pragma once
#include "compiler/source_input.hpp"
#include "compiler/source_utf8.hpp"
#include "shared/state_machine_v1/analyze.hpp"
#include <exception>
#include <iostream>
#include <string_view>

namespace oresforge {
inline int machine_graph_cli(int argc, char** argv) {
  if (argc != 3 || !std::string_view(argv[2]).ends_with(".atto") ||
      std::string_view(argv[2]).starts_with("-")) {
    std::cerr << "E_SM_ARGS: machine-graph-v1 requires one .atto file\n";
    return 2;
  }
  try {
    const auto input = read_regular_source(argv[2],65536,"E_SM_LIMIT: source exceeds 64 KiB");
    source::validate_utf8(input);
    const auto graph = atto::state_machine_v1::analyze(input);
    std::cout << graph;
    return std::cout.flush() ? 0 : 2;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
}
