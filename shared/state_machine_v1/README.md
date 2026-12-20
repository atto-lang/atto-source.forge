# State machine declaration analysis v1

Experimental reference for [atto-spec #946](https://github.com/atto-lang/atto-spec/pull/946).
The Order fixture comes from spec revision 8f02cb1d837e28c7b86128c850d9fae5438f0c11.
The C++20 header is usable by native frontends. Other implementations can consume the same declaration and black-box tests without linking C++.

Run `python3 shared/state_machine_v1/check.py /path/to/oresforge` against a compiler with the new command. The adapter invokes `machine-graph-v1 file.atto`. Success returns exit 0 and one JSON graph. A graph or syntax failure returns exit 1, empty stdout and a diagnostic of the form `E_SM_UNKNOWN_STATE at byte 17`. Offsets are zero-based UTF-8 byte offsets. Callers must validate source encoding before calling analyze.

The input is one declaration. The subset accepts ASCII identifiers, simple unresolved field type names, line comments, empty payloads, forward references, self edges and cycles. Limits are 64 KiB input, 128 bytes per identifier, 256 states, 64 fields per state and 1024 edges. These are implementation budgets for this profile. There is one initial state. The initial and terminal modifiers are mutually exclusive. Each nonterminal needs a successor. All states must be reachable. A reachable cycle need never terminate.

The JSON schema discriminator is atto.machine.graph.v1. It carries the machine name, ordered states (name, offset, kind and fields), and ordered edges (from, to, offset of the source name). Fields record name, offset of the field name and unresolved type spelling. The result establishes graph well-formedness only. Never use it to mint a live owner, authorize a transition, assume a field type exists, or mark an ownership, effect, payload, capability or liveness obligation as proven.

The checker exercises the proposed Order example, UTF-8 comment offsets, a forward self-loop, 16 diagnostic cases and all 512 directed graphs on a fixed three-state set. It uses transitive closure independently of the reference worklist. A pass qualifies only this analysis interface on the tested compiler revision.

## Executable scalar profile

The optional typed.hpp pass accepts one declaration followed by one straight-line main with one to four int parameters. See consume.atto. Each const binding is a new owner. Only the initial constructor starts a chain. Subsequent state constructors require an adjacent take! prefix followed by whitespace and the current owner. Old bindings are inaccessible. Matching int fields transfer by name. Other destination fields require int arguments in declaration order. Unretained scalar fields need no destructor. A terminal owner must supply the returned field. The compiler rejects unresolved field types, a live nonterminal at exit, a second owner chain, and reuse after transfer.

This profile has no effects, branching, external identities, fallible transitions, implicit grants or resource drops. Its typed IR records a predecessor index, state index, field-to-parameter mapping and retention bit per step. Once checked, the only observable result is a parameter projection. The target must never use this erasure for effectful or fallible transitions. Order.Paid(...) is pilot syntax, pending language review.

Run the Forge CLI with `run-machine-v1 consume.atto 17 42 99` or `emit-machine-asm-v1 x86_64 consume.atto`. Run the following commands from this directory on Linux x86-64.

~~~sh
python3 consume_test.py /path/to/oresforge
g++ -std=c++20 -Wall -Wextra -Werror portable.cpp -o /tmp/atto-machine-reference
python3 portable_test.py /tmp/atto-machine-reference
python3 check_actor.py
~~~

The independent target emitters share the typed frontend and take ASCII source on stdin. LLVM 19 MCJIT and Node WebAssembly execute the results. This is reference lowering only. The actor model uses libz3 and assumes an atomic serialized writer, authenticated inputs, and an authoritative freshness predicate. It checks one abstract step, independent of code generation. The returned source in the model is the caller's local obligation on rejection, never a renewed right to publish a stale revision. No actor runtime, durable delivery, authentication implementation or progress proof is implied.
