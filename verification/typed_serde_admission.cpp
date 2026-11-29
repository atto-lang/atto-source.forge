// Real scalar frontend admission only; no typed codec ABI is claimed.
#include "compiler/frontend.hpp"
#include "compiler/ir.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

int main() {
    const std::vector<std::pair<std::string,std::string_view>> rejected{
        {"define class User as end pub fnc main(): int { return new User().to_json(); }","class/actor methods require typed native lowering"},
        {"define struct User as value: int; end with Serializable; pub fnc main(): int { return 0; }","expected fnc/routine or scalar return-first callable"},
        {"define interface JsonSerializable as to_json(): string; end pub fnc main(): int { return 0; }","expected fnc/routine or scalar return-first callable"},
        {"define trait JsonDeserializable as from_json(string input): string; end pub fnc main(): int { return 0; }","expected fnc/routine or scalar return-first callable"}
    };
    auto deny=[](auto parse,const std::string& source,std::string_view expected) {
        try { (void)parse(source); }
        catch (const std::exception& error) {
            const std::string_view diagnostic(error.what());
            if (diagnostic.find(expected)==std::string_view::npos ||
                diagnostic.find(" at byte ")==std::string_view::npos)
                throw std::runtime_error("wrong source rejection: " + std::string(diagnostic));
            return;
        }
        throw std::runtime_error("unlowered typed serialization admitted");
    };
    for (const auto& [source,diagnostic] : rejected) {
        deny(oresforge::parse_source,source,diagnostic);
        deny(oresforge::parse_runtime_source,source,diagnostic);
    }
    for (const std::string source : {
        "pub fnc main(): int { return deserialize(42); }",
        "fnc hidden():int{/* comment */return deserialize(42);} fnc main():int{return 7;}"
    }) {
        const auto expected="unknown function: deserialize at byte "+std::to_string(source.find("deserialize"));
        deny(oresforge::parse_source,source,expected);
        deny(oresforge::parse_runtime_source,source,expected);
    }
    for (const auto& source : {
        "pub fnc main(): int { /* Serializable to_json() */ return 40 + 2; }",
        "fnc deserialize(x:int):int{return x;} pub fnc main():int{return deserialize(42);}"
    }) {
        if (oresforge::interpret(oresforge::parse_source(source)) != 42)
            throw std::runtime_error("scalar control failed");
    }
    std::cout << "FORGE_TYPED_SERDE_ADMISSION_PASS NOT_CODEC_EXECUTION\n";
}
