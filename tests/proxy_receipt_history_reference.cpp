#include "atto/proxy_receipt_gate_v1.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace atto::ipc;

// Sequential host refinement against Java #2420/#2429 candidate reference.
// No concurrency, authentication, durable-provider, transport or guest claim.
struct state {
    int stage = 0, outcome = 0;
    bool inbox = false, result = false;
    bool operator==(const state&) const = default;
};
struct edge { bool accepted; state next; };
constexpr std::array<std::string_view, 4> admit{
    "10000101", "11010011", "11110011", "11111000"
};
static void require(bool good, const char* what) {
    if (!good) throw std::runtime_error(what);
}
static state snapshot(const proxy_receipt_gate& g) {
    return {static_cast<int>(g.stage()), static_cast<int>(g.outcome()),
            g.durable_inbox(), g.durable_result()};
}
static edge reference(state s, int e, bool matching) {
    if (!matching || s.outcome || e < 0 || e >= 8 ||
        admit.at(static_cast<std::size_t>(s.stage)).at(static_cast<std::size_t>(e)) != '1')
        return {false, s};
    if (e < 3) s.stage = std::max(s.stage, e + 1);
    if (e >= 5) s.outcome = e - 4;
    s.inbox = s.inbox || e == 3;
    s.result = s.result || e == 4;
    return {true, s};
}
static void change_field(receipt_identity& id, int field, bool zero) {
    switch (field) {
    case 0: id.protocol_major = zero ? 0u : id.protocol_major + 1u; break;
    case 1: id.tenant = zero ? 0u : id.tenant + 1u; break;
    case 2: id.caller_incarnation = zero ? 0u : id.caller_incarnation + 1u; break;
    case 3: id.target_actor = zero ? 0u : id.target_actor + 1u; break;
    case 4: id.target_incarnation = zero ? 0u : id.target_incarnation + 1u; break;
    case 5: id.association_generation = zero ? 0u : id.association_generation + 1u; break;
    case 6: id.placement_epoch = zero ? 0u : id.placement_epoch + 1u; break;
    case 7: id.message_id = zero ? 0u : id.message_id + 1u; break;
    case 8: id.attempt = zero ? 0u : id.attempt + 1u; break;
    default: throw std::runtime_error("unknown field");
    }
}
static edge check(proxy_receipt_gate& g, state s, int event,
                  const receipt_identity& id, bool matching) {
    const auto expected = reference(s, event, matching);
    const bool accepted = g.apply_verified(id, static_cast<receipt_event>(event));
    require(accepted == expected.accepted, "admission mismatch");
    require(snapshot(g) == expected.next, "snapshot mismatch");
    require(g.destination_admitted() == (expected.next.stage >= 1), "destination mismatch");
    return expected;
}
struct node { state s; proxy_receipt_gate gate; };
int main() {
    const receipt_identity id{1, 11, 12, 13, 14, 15, 16, 17, 18};
    std::array<receipt_identity, 12> variants{};
    variants.fill(id);
    for (int i = 0; i < 9; ++i)
        change_field(variants.at(static_cast<std::size_t>(i + 1)), i, false);
    // C++ references cannot represent null: use two malformed identity values.
    variants[10].tenant = 0;
    variants[11].attempt = 0;
    std::vector<node> nodes{{state{}, proxy_receipt_gate{id}}};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto current = nodes.at(i);
        for (int e = 0; e < 8; ++e) {
            auto gate = current.gate;
            const auto next = check(gate, current.s, e, id, true).next;
            if (std::none_of(nodes.begin(), nodes.end(), [&](const node& n) { return n.s == next; }))
                nodes.push_back({next, gate});
        }
    }
    std::uint64_t edges = 0, accepted = 0, denied = 0;
    for (const auto& n : nodes)
        for (int e = 0; e < 9; ++e)
            for (const auto& incoming : variants) {
                auto gate = n.gate;
                const auto a = check(gate, n.s, e, incoming, incoming == id);
                ++edges;
                if (a.accepted) ++accepted;
                if (!(incoming == id)) ++denied;
            }
    constexpr std::array<std::array<int, 3>, 6> permutations{{
        {{0,1,2}}, {{0,2,1}}, {{1,0,2}}, {{1,2,0}}, {{2,0,1}}, {{2,1,0}}
    }};
    std::uint64_t triples = 0, serializations = 0, transitions = 0;
    for (const auto& n : nodes)
        for (int a = 0; a < 18; ++a)
            for (int b = 0; b < 18; ++b)
                for (int c = 0; c < 18; ++c) {
                    const std::array<int, 3> ops{a,b,c};
                    ++triples;
                    for (const auto& order : permutations) {
                        auto g = n.gate;
                        auto s = n.s;
                        for (const auto j : order) {
                            const int op = ops.at(static_cast<std::size_t>(j));
                            s = check(g, s, op % 9, op < 9 ? id : variants[1], op < 9).next;
                            ++transitions;
                        }
                        ++serializations;
                    }
                }
    int invalid_expected = 0;
    for (int field = 0; field < 9; ++field) {
        auto bad = id;
        change_field(bad, field, true);
        for (int e = 0; e < 9; ++e) {
            proxy_receipt_gate gate{bad};
            require(!gate.apply_verified(bad, static_cast<receipt_event>(e)), "invalid expected accepted");
            require(snapshot(gate) == state{}, "invalid expected changed state");
            ++invalid_expected;
        }
    }
    const auto max = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    const receipt_identity boundary{1,max,max,max,max,max,max,max,max};
    proxy_receipt_gate boundary_gate{boundary};
    require(boundary_gate.apply_verified(boundary, receipt_event::admitted), "common signed64 boundary");
    require(nodes.size() == 19 && edges == 2052 && accepted == 45 && denied == 1881 &&
            triples == 110808 && serializations == 664848 && transitions == 1994544 &&
            invalid_expected == 81, "coverage mismatch");
    std::cout << "FORGE_PROXY_RECEIPT_HOST_REFERENCE_PASS states=" << nodes.size()
              << " edges=" << edges << " accepted=" << accepted << " identity_denied=" << denied
              << " triples=" << triples << " serializations=" << serializations
              << " transitions=" << transitions << " invalid_expected=" << invalid_expected << '\n';
}
