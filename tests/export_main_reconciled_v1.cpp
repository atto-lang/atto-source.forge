#include "compiler/frontend.hpp"
#include "compiler/ir.hpp"
#include "codegen/native.hpp"
#include <cassert>
#include <stdexcept>
#include <string>

using namespace oresforge;

int main() {
  const std::string body="pub fnc main():int{return 42;}";
  auto bare=parse_source(body);
  auto tagged=parse_source("export pub fnc main; "+body);
  auto repeated=parse_source("export pub main; "+body+" export pub fnc main;");
  assert(bare.source_export_bindings.empty());
  assert(tagged.source_export_bindings.size()==1);
  const auto& b=tagged.source_export_bindings.front();
  assert(b.local_symbol_id=="$root::fnc::main");
  assert(b.external_name=="main");
  assert(b.scope==SourceExportScope::Public);
  assert(repeated.source_export_bindings==tagged.source_export_bindings);
  assert(interpret(tagged)==42);
  assert(dump_ir(bare)==dump_ir(tagged));
  assert(emit_asm(bare,Arch::X86_64)==emit_asm(tagged,Arch::X86_64));
  assert(emit_asm(bare,Arch::ARM64)==emit_asm(tagged,Arch::ARM64));
  auto ns=parse_source("use namespace sample; export pub main; "+body);
  assert(ns.source_export_bindings.empty()); // no false root identity
  bool denied=false;
  try { (void)parse_runtime_source("export pub main; "+body); }
  catch (const std::runtime_error&) {denied=true;}
  assert(denied);
  for (const auto& s : {"export pub[pkg] fnc main; ","export pub fnc helper; "}) {
    denied=false;
    try {(void)parse_source(std::string(s)+body);}
    catch (const std::runtime_error&) {denied=true;}
    assert(denied);
  }
  tagged.source_export_bindings.push_back(bare.source_export_bindings.empty()
      ? repeated.source_export_bindings.front() : bare.source_export_bindings.front());
  denied=false;
  try {verify(tagged);} catch (const std::runtime_error&) {denied=true;}
  assert(denied);
}
