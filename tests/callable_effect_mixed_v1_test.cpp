#include "oreslang/types/CallableEffectSpellingV1.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <vector>
using namespace oreslang::effect_spelling_v1;

// Finite-domain enumeration of every absence/spelling choice, plus reversal.
// Not a source parser, effect authority, or proof of arbitrary guest execution.
static constexpr std::array<std::string_view,12> lower{"throws","raises","panics","suspends",
    "blocking","allocates","locks","spawns","sends","receives","nondeterministic","unsafe"};
static constexpr std::array<std::string_view,12> upper{"Throws","Raises","Panics","Suspends",
    "Blocking","Allocates","Locks","Spawns","Sends","Receives","Nondeterministic","Unsafe"};
static constexpr std::array<Spelling,7> suspend_forms{{
    {Form::Trailing,"suspends"},{Form::Trailing,"susp"},{Form::Annotation,"Suspends"},
    {Form::Prefix,"susp"},{Form::Prefix,"suspends"},{Form::Prefix,"⧖"},{Form::Prefix,"∂"}}};
static void check(bool ok) { if (!ok) throw std::runtime_error("mixed effect row mismatch"); }
static void visit(unsigned i, Row expected, std::vector<Spelling>& entries, std::uint64_t& worlds) {
    if (i == lower.size()) {
        check(normalize(entries) == expected);
        std::reverse(entries.begin(), entries.end());
        check(normalize(entries) == expected);
        std::reverse(entries.begin(), entries.end());
        ++worlds;
        return;
    }
    visit(i+1,expected,entries,worlds);
    const auto next = static_cast<Row>(expected | (1u << i));
    if (i == 3) {
        for (auto e : suspend_forms) {
            entries.push_back(e); visit(i+1,next,entries,worlds); entries.pop_back();
        }
    } else {
        entries.push_back({Form::Trailing,lower[i]});
        visit(i+1,next,entries,worlds);
        entries.back() = {Form::Annotation,upper[i]};
        visit(i+1,next,entries,worlds);
        entries.pop_back();
    }
}
int main() {
    std::vector<Spelling> entries; entries.reserve(12);
    std::uint64_t worlds=0;
    visit(0,0,entries,worlds);
    check(worlds == 1417176u && entries.empty());
    std::cout << "HOST_ONLY mixed_worlds=" << worlds << " comparisons=" << 2*worlds << '\n';
}
