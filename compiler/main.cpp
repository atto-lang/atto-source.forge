#include "compiler/native_dependency_v1.hpp"
#include "compiler/ClosedMetadataScalarV1.hpp"
#include "compiler/typed_recovery_native_v1.hpp"
#include "compiler/frontend.hpp"
#include "compiler/checked_i32_native.hpp"
#include "compiler/checked_wide_source.hpp"
#include "compiler/readonly_native.hpp"
#include "compiler/sequence_native.hpp"
#include "compiler/growing_array_native.hpp"
#include "compiler/bounded_fp64.hpp"
#include "../shared/oreslang/backend/CountedReadyGuest.hpp"
#include "compiler/actor_subset.hpp"
#include "compiler/call_native.hpp"
#include "compiler/index_declarations_v1.hpp"
#include "compiler/index_cfg_v1.hpp"
#include "compiler/source_input.hpp"
#include "compiler/machine_cli_v1.hpp"
#include "compiler/machine_lower_v1.hpp"
#include "compiler/select_arms_v1.hpp"
#include "compiler/ir.hpp"
#include "compiler/optimization_cli.hpp"
#include "compiler/alloc_experiment.hpp"
#include "codegen/native.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <vector>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <sstream>
#ifdef ATTO_FORGE_HOSTED_COUNTER
extern "C" int forge_counter_command(const char*, std::size_t, std::uint8_t);
#endif
namespace {
std::string read_file(const char* path) {
  return read_regular_source(path, 1024u * 1024u,
                             "source exceeds 1 MiB bootstrap limit");
}
using atto::state_machine_v1::ProgramParser;
void check_source(const std::string& source) {
  if (ProgramParser::starts_machine(source))
    (void)oresforge::lower_machine_v1(source);
  else
    (void)oresforge::interpret(oresforge::parse_source(source));
}
std::vector<std::int64_t> call_arguments(int argc,char** argv) {
  std::vector<std::int64_t> args;
  for (int i=3;i<argc;++i) {
    const std::string_view text(argv[i]);
    std::int64_t value=0;
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
    if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size())
      throw std::runtime_error("invalid callable i64 argument");
    args.push_back(value);
  }
  return args;
}
}
int main(int argc,char** argv) {
  if (argc > 1 && (std::string_view(argv[1]) == "--native-dep-v1" ||
                   std::string_view(argv[1]) == "--native-session-v1"))
    return oresforge::native_dependency_v1::run(argc,argv);
  if(argc>1 && std::string_view(argv[1])=="machine-graph-v1")
    return oresforge::machine_graph_cli(argc,argv);
  if (argc>1 && std::string_view(argv[1])=="--permission-check=runtime") {
    if (argc!=4 || std::string_view(argv[2])!="--check" ||
        std::string_view(argv[3]).starts_with("-") ||
        !std::string_view(argv[3]).ends_with(".atto")) {
      std::cerr<<"E_ARGS: check transport requires exactly one .atto input\n";
      return 2;
    }
    try {
      check_source(read_file(argv[3]));
      return 0;
    } catch (const std::exception& e) {
      // Legacy errors do not distinguish unsupported from semantic rejection.
      std::cerr<<"oresforge: "<<e.what()<<'\n';
      return 2;
    }
  }
  if(argc>1 && std::string_view(argv[1])=="--typed-overflow-recovery-v1"){
    if(argc!=3){std::cerr<<"E_TYPED_OVERFLOW_V1: expected one source path\n";return 2;}
    try{
      const auto source=read_regular_source(argv[2],16384,"typed recovery source budget");
      const auto assembly=oresforge::typed_recovery_v1::compile(source);
      std::cout<<assembly;std::cout.flush();return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
  }
  if(argc>1 && std::string_view(argv[1])=="emit-metadata-scalar-asm-v1"){
    if(argc!=4 || std::string_view(argv[2])!="x86_64"){std::cerr<<"E_METADATA_CLOSED\n";return 2;}
    try{
      const auto source=read_regular_source(argv[3],4096,"metadata source exceeds limit");
      const auto ordinary=atto::metadata_scalar_v1::lower(source,true);
      const auto program=oresforge::calls::parse(ordinary);
      const auto assembly=oresforge::calls::emit_asm(program,oresforge::Arch::X86_64);
      std::cout.exceptions(std::ios::badbit|std::ios::failbit);
      std::cout<<assembly;std::cout.flush();return 0;
    }catch(const std::exception&){std::cerr<<"E_METADATA_CLOSED\n";return 1;}
  }

  try {
    // Report failed publication (e.g. read-only stdout) as compilation failure.
    std::cout.exceptions(std::ios::badbit | std::ios::failbit);
    for (int i=1;i<argc;++i) {
      if (std::string_view(argv[i])!="--venv-compiler-facts-v1") continue;
      if (argc!=2) throw std::runtime_error("--venv-compiler-facts-v1 must be used alone");
#if defined(__x86_64__) || defined(_M_X64)
      const char* arch="x86_64";
#elif defined(__aarch64__) || defined(_M_ARM64)
      const char* arch="aarch64";
#else
      const char* arch="unknown";
#endif
#if defined(__linux__)
      const char* os="linux";
#elif defined(__APPLE__)
      const char* os="macos";
#elif defined(_WIN32)
      const char* os="windows";
#else
      const char* os="unknown";
#endif
      std::cout<<"atto-compiler-facts-v1\nbackend=forge\nversion="
#ifdef ATTO_FORGE_BUILD_VERSION
               <<ATTO_FORGE_BUILD_VERSION
#else
               <<"unverified"
#endif
               <<"\ncompiler_host_arch="<<arch<<"\ncompiler_host_os="<<os
               <<"\noutput_family=native-assembly-subset\nsource_commit=unverified\nartifact_sha256=unverified\nruntime_abi=unverified\nmemory_abi=unverified\nmemory_enforcement=unverified\nguest_aot=unverified\nguest_zero_gc=unverified\ncompiler_execution=not-authorized\n";
      std::cout.flush();
      return 0;
    }
    auto optimization = oresforge::cli::parse_optimization_options(argc, argv);
    argc = static_cast<int>(optimization.positional.size());
    argv = optimization.positional.data();
    const bool alloc_asm = argc == 4 && std::string(argv[1]) == "emit-alloc-asm";
    oresforge::cli::enforce_optimization_support(optimization, alloc_asm);
    if(argc >= 2 && std::string_view(argv[1]) == "emit-checked-wide-c-v1") {
      if (argc != 3) throw std::runtime_error("E_CHECKED_WIDE_SOURCE: expected one source path");
      const auto source = read_regular_source(argv[2],4096,"E_CHECKED_WIDE_SOURCE: source too large");
      const auto code = oresforge::wide::Source(source).compile();
      std::cout << code;
      std::cout.flush();
      return 0;
    }
    if(argc==4 && (std::string_view(argv[1])=="emit-checked-i32-asm-v1" ||
                   std::string_view(argv[1])=="emit-static-checked-i32-asm-v1")) {
      if(oresforge::parse_arch(argv[2])!=oresforge::Arch::X86_64)
        throw std::runtime_error("E_CHECKED_I32_SOURCE: x86_64 only");
      const auto code=oresforge::checked_i32_native::compile(read_regular_source(argv[3],65536,"checked i32 source exceeds limit"),std::string_view(argv[1])=="emit-static-checked-i32-asm-v1");
      std::cout<<code;std::cout.flush();return 0;
    }
    if(argc==4 && std::string_view(argv[1])=="--index-cfg-v1") {
      if(!std::string_view(argv[2]).ends_with(".atto"))
        throw std::runtime_error("CFG requires .atto source");
      const auto receipt=oresforge::index_cfg::emit(read_file(argv[2]),argv[3]);
      std::cout<<receipt;
      std::cout.flush();
      return 0;
    }
    if(argc==4 && std::string_view(argv[1])=="--index-facts-v1") {
      const auto facts=oresforge::index_facts::emit(read_file(argv[2]),argv[3]);
      std::cout<<facts;
      std::cout.flush();
      return 0;
    }
    // Internal host-only projection. The companion host adapter binds the
    // source digest and logical unit to these compiler-issued declarations.
    if (argc==3 && std::string(argv[1])=="index-declaration-rows-v1") {
      const auto source=read_file(argv[2]);
      const auto program=oresforge::index_facts::checked_declarations(source);
      std::ostringstream rows;
      for(const auto& fn:program.functions) {
        rows<<"F\t"<<fn.name<<'\t'<<fn.parameters.size()<<'\t'
            <<(fn.returns_bool?"bool":"int")<<'\n';
        for(const auto& p:fn.parameters) {
          rows<<"P\t"<<p<<'\n';
        }
      }
      std::cout<<rows.str();
      std::cout.flush();
      return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "ir-alloc") {
      const auto model = oresforge::alloc_experiment::parse(read_file(argv[2]));
      std::cout << oresforge::alloc_experiment::dump_ir(model);
      std::cout.flush();
      return 0;
    }
    if (alloc_asm) {
      const auto arch = oresforge::parse_arch(argv[2]);
      if (arch != oresforge::Arch::X86_64)
        throw std::runtime_error("allocation native profile supports only x86_64");
      const auto model = oresforge::alloc_experiment::parse(read_file(argv[3]));
      std::cout << oresforge::alloc_experiment::emit_x86_64(
          model, optimization.escape == "safe");
      std::cout.flush();
      return 0;
    }
    // Check portable static select arms, then run or compile the lowered scalar
    // program with the callable profile.
    if (argc>=3 && std::string_view(argv[1])=="--select-arms-v1") {
      const bool run=argc==4 && std::string_view(argv[2])=="run";
      if (!run && !(argc==5 && std::string_view(argv[2])=="emit-asm"))
        throw std::runtime_error("usage: oresforge --select-arms-v1 run <file.atto> | --select-arms-v1 emit-asm <arch> <file.atto>");
      const auto program=oresforge::calls::parse(atto::select_arms_v1::lower(
        read_regular_source(argv[argc-1],65536,"select arms source exceeds limit")));
      if (run) std::cout<<oresforge::calls::interpret(program,{})<<'\n';
      else std::cout<<oresforge::calls::emit_asm(program,oresforge::parse_arch(argv[3]));
      std::cout.flush();
      return std::cout ? 0 : 1;
    }
    if (argc==3 && std::string(argv[1])=="--counted-ready-v1") {
      auto code=oreslang::counted_ready::compile(read_regular_source(argv[2],65536,"counted source exceeds limit"));
      std::cout<<code;
      std::cout.flush();
      return 0;
    }
#ifdef ATTO_FORGE_HOSTED_COUNTER
    if (argc>1 && std::string_view(argv[1])=="emit-counter-rust-v1") {
      if (argc!=3 || !std::string_view(argv[2]).ends_with(".atto"))
        throw std::runtime_error("usage: oresforge emit-counter-rust-v1 <file.atto>");
      const auto source=read_regular_source(argv[2],262144,"counter source exceeds limit");
      const int status=forge_counter_command(source.data(),source.size(),3);
      if (!status) throw std::runtime_error("expected a hosted counter program");
      return status==1 ? 0 : 1;
    }
#endif
    if ((argc>=3 && std::string_view(argv[1])=="run") ||
        (argc==3 && (std::string_view(argv[1])=="ir" || std::string_view(argv[1])=="check"))) {
      const auto source=read_file(argv[2]);
      const auto mode=std::string_view(argv[1]);
#ifdef ATTO_FORGE_HOSTED_COUNTER
      if (argc==3 && std::string_view(argv[2]).ends_with(".atto") &&
          (source.find("counter_math")!=std::string::npos || source.find("sharded_counter")!=std::string::npos)) {
        const int status=forge_counter_command(source.data(),source.size(),mode=="check" ? 0 : mode=="ir" ? 1 : 2);
        if (status!=0) return status==1 ? 0 : 1;
      }
#endif
      if (mode=="check") {
        check_source(source);
        return 0;
      }
      const bool run=mode=="run";
      if (run && ProgramParser::starts_machine(source)) {
        const auto module=oresforge::lower_machine_v1(source);
        std::cout<<oresforge::calls::interpret(module,call_arguments(argc,argv))<<'\n';
        return std::cout.flush() ? 0 : 2;
      }
      if (argc!=3) throw std::runtime_error("scalar main takes no arguments");
      auto program=oresforge::parse_source(source);
      if (run) std::cout<<oresforge::interpret(program)<<'\n';
      else {
        // Today all admitted source expressions are compile-time i64 values.
        // Structural IR verification alone misses overflow: do not publish
        // known-invalid scalar IR just because the dump path skips execution.
        // Replace with typed constant-fold validation before supporting
        // nonconstant programs, rather than evaluating runtime effects.
        (void)oresforge::interpret(program);
        std::cout<<oresforge::dump_ir(program);
      }
      std::cout.flush();
      return 0;
    }
    // Explicit source-compiled actor handler profile, not general spawn/async.
    if (argc==3 && std::string(argv[1])=="actor-ir") {
      const auto program=oresforge::actors::compile(read_file(argv[2]));
      std::cout<<oresforge::actors::dump_ir(program);
      std::cout.flush();
      return 0;
    }
    // Source-level actor spawn/send/reply bootstrap: bounded synchronous
    // program profile. Never interpret unsupported actor syntax.
    if (argc==3 && std::string(argv[1])=="run-actor-main") {
      const auto program=oresforge::actors::compile(read_file(argv[2]));
      const auto value=oresforge::actors::execute_main(program);
      std::cout<<value<<'\n';
      std::cout.flush();
      return 0;
    }
    if (argc>=4 && std::string(argv[1])=="run-actor") {
      const auto program=oresforge::actors::compile(read_file(argv[2]));
      if (program.has_main)
        throw std::invalid_argument("use run-actor-main for source-level actor main");
      std::vector<std::int64_t> messages;
      if (argc>1027) throw std::runtime_error("actor message budget exceeded");
      messages.reserve(static_cast<std::size_t>(argc-3));
      for (int i=3;i<argc;++i) {
        const std::string_view text(argv[i]);
        std::int64_t value=0;
        const auto parsed=std::from_chars(text.data(),text.data()+text.size(),value);
        if(parsed.ec!=std::errc{} || parsed.ptr!=text.data()+text.size())
          throw std::runtime_error("invalid actor i64 message");
        messages.push_back(value);
      }
      oresforge::actors::ActorExecutionContext actor(program,1);
      std::vector<std::int64_t> outputs;
      outputs.reserve(messages.size());
      for (const auto message: messages) outputs.push_back(actor.receive(message));
      actor.stop();
      // Do not publish any partial result after an actor turn fault.
      for (const auto value: outputs) std::cout<<value<<'\n';
      std::cout.flush();
      return 0;
    }
    // A separate stage-0 callable profile: true SysV native calls and lazy
    // runtime branches. Legacy scalar and runtime-entry modes remain intact.
    if (argc>=3 && (std::string(argv[1])=="run-machine-v1" || std::string(argv[1])=="run-calls" || std::string(argv[1])=="run-result-calls" || std::string(argv[1])=="run-option-calls" || std::string(argv[1])=="run-effect-calls")) {
      auto program=std::string_view(argv[1])=="run-machine-v1"
        ? oresforge::lower_machine_v1(read_file(argv[2]))
        : oresforge::calls::parse(read_file(argv[2]));
      const auto args=call_arguments(argc,argv);
      if(std::string(argv[1])=="run-effect-calls") {
        const auto result=oresforge::calls::interpret_effect(program,args);
        std::cout<<result.value<<' '<<result.tag<<' '<<static_cast<std::uint64_t>(result.effect)<<'\n';
      } else if(std::string(argv[1])=="run-result-calls") {
        const auto result=oresforge::calls::interpret_result(program,args);
        std::cout<<result.value<<' '<<static_cast<std::uint64_t>(result.status)<<'\n';
      } else if(std::string(argv[1])=="run-option-calls") {
        const auto result=oresforge::calls::interpret_option(program,args);
        std::cout<<result.value<<' '<<result.tag<<'\n';
      } else std::cout<<oresforge::calls::interpret(program,args)<<'\n';
      std::cout.flush();
      return 0;
    }
    if (argc == 4 && std::string_view(argv[1]) == "emit-bounded-fp64-asm-v1") {
      if (oresforge::parse_arch(argv[2]) != oresforge::Arch::X86_64)
        throw std::runtime_error("E_UNSUPPORTED: FP64 requires SysV x86_64");
      const auto code = oresforge::bounded_fp64::Parser::compile(
          read_regular_source(argv[3], 65536, "E_SOURCE_LIMIT: FP64 source"));
      std::cout << code;
      return 0;
    }
    if (argc==4 && (std::string(argv[1])=="emit-growing-array-asm-v1" || std::string(argv[1])=="emit-growing-array-host-backed-v1")) {
      if(!std::string_view(argv[3]).ends_with(".atto"))throw std::runtime_error("E_SEQUENCE_PROFILE: expected .atto");
      std::cout<<oresforge::growing_array_native::Parser::compile(read_file(argv[3]),oresforge::parse_arch(argv[2]),std::string(argv[1])=="emit-growing-array-host-backed-v1");
      std::cout.flush();return 0;
    }
    // Explicit bounded sequence guest lane; leave existing callable profile unchanged.
    if (argc==4 && (std::string(argv[1])=="emit-sequence-asm" || std::string(argv[1])=="emit-sequence-heap32-asm-v1")) {
      std::cout<<oresforge::sequence_native::Parser::compile(read_file(argv[3]),oresforge::parse_arch(argv[2]),std::string(argv[1])=="emit-sequence-heap32-asm-v1");
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-stack-guarded-call-asm-v1") {
      const auto arch=oresforge::parse_arch(argv[2]);
      const auto program=oresforge::calls::parse(read_file(argv[3]));
      const auto assembly=oresforge::calls::emit_stack_guarded_asm(program,arch);
      std::cout<<assembly;
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-identity-wrapper-asm-v1") {
      const auto arch=oresforge::parse_arch(argv[2]);
      auto program=oresforge::calls::parse(read_file(argv[3]));
      const auto count=oresforge::calls::elide_identity_wrappers(program);
      const auto assembly=oresforge::calls::emit_asm(program,arch);
      std::cout<<assembly;std::cout.flush();
      std::cerr<<"SCALAR_WRAPPER_ELISION_V1 count="<<count<<"\n";
      return 0;
    }
    if (argc==4 && std::string_view(argv[1])=="emit-machine-asm-v1") {
      const auto program=oresforge::lower_machine_v1(read_file(argv[3]));
      std::cout<<oresforge::calls::emit_asm(program,oresforge::parse_arch(argv[2]));
      return std::cout.flush() ? 0 : 2;
    }
    // Separate host ABI: callers must request an exact nonzero i64 arity.
    // The emitted symbol encodes that arity and never aliases oresforge_entry.
    if (argc==5 && std::string(argv[1])=="emit-call-asm-args") {
      const auto arch=oresforge::parse_arch(argv[2]);
      const std::string_view text(argv[4]);
      if(text.size()!=1 || text[0]<'1' || text[0]>'4')
        throw std::runtime_error("explicit callable entry arity must be 1..4");
      const auto arity=static_cast<std::size_t>(text[0]-'0');
      auto program=oresforge::calls::parse_direct(read_file(argv[3]),arity);
      std::cout<<oresforge::calls::emit_direct_asm(program,arch,arity);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-call-asm") {
      const auto arch=oresforge::parse_arch(argv[2]);
      auto program=oresforge::calls::parse(read_file(argv[3]));
      std::cout<<oresforge::calls::emit_asm(program,arch);
      std::cout.flush();
      return 0;
    }
    if (argc>=3 && std::string(argv[1])=="run-runtime") {
      auto program=oresforge::parse_runtime_source(read_file(argv[2]));
      std::vector<std::int64_t> args;
      for (int i=3;i<argc;++i) {
        std::int64_t value=0;
        const std::string_view arg(argv[i]);
        auto result=std::from_chars(arg.data(),arg.data()+arg.size(),value);
        if (result.ec!=std::errc{} || result.ptr!=arg.data()+arg.size())
          throw std::runtime_error("invalid runtime i64 argument");
        args.push_back(value);
      }
      std::cout<<oresforge::interpret(program,args)<<'\n';
      std::cout.flush();
      return 0;
    }
    if (argc==3 && std::string(argv[1])=="ir-runtime") {
      auto program=oresforge::parse_runtime_source(read_file(argv[2]));
      std::cout<<oresforge::dump_ir(program);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-readonly-asm") {
      const auto source=read_file(argv[3]);
      const auto assembly=oresforge::readonly_native::compile(source,oresforge::parse_arch(argv[2]));
      std::cout<<assembly;
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-actor-conditional-asm") {
      auto target=oresforge::parse_arch(argv[2]);
      auto program=oresforge::calls::parse(read_file(argv[3]));
      std::cout<<oresforge::calls::emit_actor_conditional_asm(program,target);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-actor-blocks-asm") {
      auto target=oresforge::parse_arch(argv[2]);
      auto program=oresforge::parse_runtime_source(read_file(argv[3]));
      std::cout<<oresforge::emit_actor_blocks_asm(program,target);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-actor-leaf-asm") {
      auto target=oresforge::parse_arch(argv[2]);
      auto program=oresforge::parse_runtime_source(read_file(argv[3]));
      std::cout<<oresforge::emit_actor_leaf_asm(program,target);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-runtime-asm") {
      auto target=oresforge::parse_arch(argv[2]);
      auto program=oresforge::parse_runtime_source(read_file(argv[3]));
      std::cout<<oresforge::emit_runtime_asm(program,target);
      std::cout.flush();
      return 0;
    }
    if (argc==4 && std::string(argv[1])=="emit-asm") {
      auto target=oresforge::parse_arch(argv[2]);
      const auto source=read_file(argv[3]);
      if (ProgramParser::starts_machine(source))
        std::cout<<oresforge::calls::emit_asm(oresforge::lower_machine_v1(source),target);
      else
        std::cout<<oresforge::emit_asm(oresforge::parse_source(source),target);
      std::cout.flush();
      return 0;
    }
    std::cerr<<"usage: oresforge emit-bounded-fp64-asm-v1 x86_64 <file.atto> | check <file.atto|file.ores> | run <file.atto|file.ores> [machine-i64-args...] | ir <file.atto|file.ores> | emit-asm <arch> <file.atto|file.ores> | run-runtime <file.atto|file.ores> [i64-args...] | ir-runtime <file.atto|file.ores> | emit-runtime-asm <arch> <file.atto|file.ores> | run-calls|run-result-calls|run-option-calls|run-effect-calls <file.atto|file.ores> [i64-args...] | emit-readonly-asm <arch> <file.atto> | emit-growing-array-asm-v1 x86_64 <file.atto> | emit-sequence-asm x86_64 <file.atto> | emit-sequence-heap32-asm-v1 x86_64 <file.atto> | emit-call-asm-args x86_64 <file.atto> <1..4> | emit-call-asm x86_64 <file.atto|file.ores> | emit-stack-guarded-call-asm-v1 x86_64 <file.atto|file.ores> | ir-alloc <file.atto|file.ores> | emit-alloc-asm x86_64 <file.atto|file.ores> | run-machine-v1 <file.atto> <i64>... | emit-machine-asm-v1 x86_64 <file.atto> | machine-graph-v1 <file.atto> | --select-arms-v1 run <file.atto> | --select-arms-v1 emit-asm <arch> <file.atto> | actor-ir <file.atto> | run-actor-main <file.atto> | run-actor <file.atto> <i64-message>...\n";
    return 2;
  } catch (const std::exception& e) {
    std::cerr<<"oresforge: "<<e.what()<<'\n';
    return 1;
  }
}
