#pragma once
#include "compiler/cache_envelope.hpp"
#include <filesystem>
#include "compiler/call_native.hpp"
namespace oresforge::cache {
// Restricted host-only standalone runtime assembly cache. The installation
// and input identities must be independently attested. Host supplies current
// external ledger pin and excludes noncooperating filesystem writers.
struct AssemblyBuild {Bytes bytes;bool reused;};
AssemblyBuild compile_cached_assembly(const std::filesystem::path& root,
 std::string_view source,std::string_view scope,std::string_view compiler,
 std::string_view toolchain,std::span<const std::uint8_t> record,
 const Secret& pin,const Secret& master,bool cold=false);
// Closed explicit provider inventory, not a general package manifest.
// Host independently approves both current pins and serializes epoch rotation.
struct ProviderInput {
 std::string_view path,name_space,symbol,source;
 std::size_t arity;
};
AssemblyBuild compile_cached_namespace_provider(const std::filesystem::path& root,
 std::span<const ProviderInput> inventory,std::string_view expected_manifest,std::string_view expected_sources,
 std::string_view name_space,std::string_view symbol,std::size_t arity,
 std::string_view scope,std::string_view compiler,std::string_view toolchain,
 std::span<const std::uint8_t> record,const Secret& pin,const Secret& master,bool cold=false);

// Trusted dedicated cache root; caller independently attests compiler and
// complete immutable assembler/toolchain/environment and current ledger pin.
// Only objects emitted by the trusted assembler may be signed. No hostile
// signer, guest object loader, package resolver or successful-link claim.
using LinkedAssembler=std::function<Bytes(std::string_view)>;
calls::ObjectGeneration compile_cached_linked_objects(const std::filesystem::path& root,
 std::string_view source,std::string_view scope,std::string_view unit,std::string_view compiler,
 std::string_view toolchain,std::span<const std::uint8_t> record,const Secret& pin,
 const Secret& master,const LinkedAssembler& assemble,bool cold=false);

// Link-qualified variant, separately domain-keyed. Trusted immutable host
// linker must return the bounded bytes of a successfully linked executable
// or throw, using every current object. It runs under the cache writer lock.
// No executable bytes are persisted; no guest execution or signer API.
// The caller attests the complete assembler/linker/runtime closure.
using LinkedLinker=std::function<Bytes(const std::vector<Bytes>&)>;
struct LinkedExecutableBuild {calls::ObjectGeneration generation;Bytes executable;};
LinkedExecutableBuild compile_cached_linked_executable(const std::filesystem::path& root,
 std::string_view source,std::string_view scope,std::string_view unit,std::string_view compiler,
 std::string_view toolchain,std::span<const std::uint8_t> record,const Secret& pin,
 const Secret& master,const LinkedAssembler& assemble,const LinkedLinker& link,bool cold=false);
}
