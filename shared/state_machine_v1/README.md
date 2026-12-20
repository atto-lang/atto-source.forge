# State machine declaration analysis v1

Experimental reference for [atto-spec #946](https://github.com/atto-lang/atto-spec/pull/946).
The Order fixture comes from spec revision 8f02cb1d837e28c7b86128c850d9fae5438f0c11.
The C++20 header is usable by native frontends. Other implementations can consume the same declaration and black-box tests without linking C++.

Run `python3 shared/state_machine_v1/check.py /path/to/oresforge` against a compiler with the new command. The adapter invokes `machine-graph-v1 file.atto`. Success returns exit 0 and one JSON graph. A graph or syntax failure returns exit 1, empty stdout and a diagnostic of the form `E_SM_UNKNOWN_STATE at byte 17`. Offsets are zero-based UTF-8 byte offsets. Callers must validate source encoding before calling analyze.

The input is one declaration. The subset accepts ASCII identifiers, simple unresolved field type names, line comments, empty payloads, forward references, self edges and cycles. Limits are 64 KiB input, 128 bytes per identifier, 256 states, 64 fields per state and 1024 edges. These are implementation budgets for this profile. There is one initial state. The initial and terminal modifiers are mutually exclusive. Each nonterminal needs a successor. All states must be reachable. A reachable cycle need never terminate.

The JSON schema discriminator is atto.machine.graph.v1. It carries the machine name, ordered states (name, offset, kind and fields), and ordered edges (from, to, offset of the source name). Fields record name, offset of the field name and unresolved type spelling. The result establishes graph well-formedness only. Never use it to mint a live owner, authorize a transition, assume a field type exists, or mark an ownership, effect, payload, capability or liveness obligation as proven.

The checker exercises the proposed Order example, UTF-8 comment offsets, a forward self-loop, 16 diagnostic cases and all 512 directed graphs on a fixed three-state set. It uses transitive closure independently of the reference worklist. A pass qualifies only this analysis interface on the tested compiler revision.
