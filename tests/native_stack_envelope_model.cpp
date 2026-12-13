#include "native_stack_envelope.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
using namespace oresforge::calls::stack_envelope;
namespace {
void require(bool ok) { if (!ok) throw std::runtime_error("stack envelope mismatch"); }
// Independent path enumeration, including the attempted call at depth zero.
void visit(const std::vector<Frame>& graph, std::size_t id, unsigned depth,
           std::size_t accumulated, std::size_t& peak) {
    if (!depth) { peak = std::max(peak, accumulated + 8); return; }
    const auto& f = graph.at(id);
    const auto raw = (f.nodes + (f.args > 8 ? f.args : 8) + 1) * 8;
    const auto frame = raw + ((16 - raw % 16) % 16) + 16;
    accumulated += frame;
    peak = std::max(peak, accumulated);
    for (auto child : f.calls) {
        const auto a = graph.at(child).args;
        const auto words = a <= 4 ? 0 : a - 4;
        const auto outgoing = ((words + 1) / 2) * 16;
        visit(graph, child, depth - 1, accumulated + outgoing, peak);
    }
}
}
int main() {
    std::uint64_t cases = 0, graph_count = 0;
    for (unsigned edges = 0; edges < 512; ++edges)
        for (unsigned sizes = 0; sizes < 8; ++sizes)
            for (unsigned args = 0; args < 8; ++args) {
                std::vector<Frame> g;
                for (unsigned i = 0; i < 3; ++i) {
                    Frame f{(sizes & (1u << i)) ? 256u : 4u,
                            (args & (1u << i)) ? 16u : 0u, {}};
                    for (unsigned j = 0; j < 3; ++j)
                        if (edges & (1u << (i * 3 + j))) f.calls.push_back(j);
                    g.push_back(f);
                }
                ++graph_count;
                for (unsigned d = 1; d <= 4; ++d)
                    for (unsigned entry = 0; entry < 3; ++entry) {
                        std::size_t expected = 0;
                        visit(g, entry, d, 32, expected);
                        require(bound(g, entry, d) == expected);
                        ++cases;
                    }
            }
    require(graph_count == 32768 && cases == 393216);
    require(bound({Frame{256, 8, {0}}}, 0) == 278568);
    require(bound({Frame{256, 16, {0}}}, 0) == 294952);
    for (std::size_t argc = 0; argc <= 16; ++argc) {
        const std::vector<Frame> g{{1,0,{1}}, {256,argc,{}}};
        std::size_t expected = 0;
        visit(g, 0, 2, 32, expected);
        require(bound(g, 0, 2) == expected);
    }
    require(bound({Frame{1, 0, {}}}, 0) == 128);
    require(bound({Frame{4, 0, {0}}}, 0) == 16424);
    // Exercise the full supported function, node, argument and depth bounds.
    std::vector<Frame> chain(64, Frame{256, 8, {}});
    for (std::size_t i = 0; i + 1 < chain.size(); ++i)
        chain[i].calls.push_back(i + 1);
    require(bound(chain, 0, 128) == 139264);
    require(bound(chain, 0, 64) == 139264);
    require(bound(chain, 0, 63) == 137128);
    require(bound(chain, 63, 128) == 2176);
    chain.back().calls.push_back(0);
    require(bound(chain, 0, 128) == 278568);
    std::vector<Frame> dense(64, Frame{256, 8, {}});
    for (auto& f : dense)
        for (std::size_t i = 0; i < 256; ++i) f.calls.push_back(i % 64);
    require(bound(dense, 0, 128) == 278568);
    // An unreachable maximum-size recursive component must not charge a leaf.
    chain.front().calls.clear();
    require(bound(chain, 0, 128) == 2176);
    unsigned denials = 0;
    auto reject = [&](const std::vector<Frame>& g, std::size_t entry, std::size_t depth) {
        try { (void)bound(g, entry, depth); }
        catch (const std::invalid_argument&) { ++denials; return; }
        throw std::runtime_error("invalid graph accepted");
    };
    reject({}, 0, 1); reject({Frame{0,0,{}}},0,1);
    reject({Frame{257,0,{}}},0,1); reject({Frame{1,17,{}}},0,1);
    reject({Frame{1,0,{1}}},0,1); reject({Frame{1,0,{0,0}}},0,1);
    reject({Frame{1,0,{}}},1,1); reject({Frame{1,0,{}}},0,0);
    reject({Frame{1,0,{}}},0,129);
    reject(std::vector<Frame>(65, Frame{1,0,{}}),0,1);
    reject({Frame{1,0,{}},Frame{1,0,{2}}},0,1);
    auto oversized = dense;
    oversized[0].calls.push_back(0);
    reject(oversized,0,128);
    require(denials == 12);
    std::cout << "FRAME_ENVELOPE_MODEL graphs=" << graph_count << " cases=" << cases
              << " boundary_cases=7 denials=" << denials << " max=" << bound({Frame{256,8,{0}}},0) << '\n';
}
