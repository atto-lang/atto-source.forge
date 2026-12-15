#include "compiler/index_cfg_v1.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
namespace cfg = oresforge::index_cfg;
namespace budget = oresforge::index_cfg_budget_v1;
static void require(bool p) { if (!p) throw std::runtime_error("CFG receipt regression"); }
int main() {
    const std::string source = "fnc identity(int input): int { return input; }\nfnc main(): int { return identity(42); }\n";
    const auto fixed = cfg::emit(source,"x").size()-1;
    require(fixed>0 && fixed<budget::limit);
    const auto payload = budget::limit-fixed;
    const auto deny = [&](const std::string& key) {
        try { (void)cfg::emit(source,key); }
        catch(const std::runtime_error& e) {
            require(std::string_view(e.what())=="CFG output budget");
            return;
        }
        throw std::runtime_error("oversized CFG receipt admitted");
    };
    for (const auto& key : {std::string(payload,'x'), std::string(payload/2,'"')+std::string(payload%2,'x')}) {
        require(oresforge::index_unit_v1::logical_unit(key));
        const auto out=cfg::emit(source,key);
        require(out.size()==budget::limit && out.back()=='\n');
        require(out.find("\"unit\":"+oresforge::index_unit_v1::json_unit(key))!=std::string::npos);
        require(cfg::emit(source,key)==out);
        deny(key+"x");
    }
    deny(std::string(budget::limit+1,'x'));
    deny(std::string(budget::limit/2,'"'));
    require(cfg::emit(source,"src/日本😀") == cfg::emit(source,"src/日本😀"));
    std::cout<<"FORGE_CFG_RECEIPT_BOUNDARY_PASS exact=2 one_over=2 preflight=2\n";
}
