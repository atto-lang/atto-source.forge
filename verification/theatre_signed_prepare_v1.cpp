// Compose existing C++ structural witness with shared OpenSSL crypto.
#define main structural_reference_main
#include "theatre_transaction_binding_v1.cpp"
#undef main
#include "signed_prepare_crypto.h"
struct Signed { Receipt evidence; std::array<unsigned char,64> sig; };
struct Enrollment { Id id; uint64_t epoch; Digest key; };
static bool admit(const Plan& p,const std::vector<Signed>& rs,const std::array<Enrollment,3>& keys){
 if(p.participants.size()!=keys.size())return false;
 for(const auto& part:p.participants){
  if(std::count_if(keys.begin(),keys.end(),[&](const Enrollment& k){return k.id==part.id&&k.epoch==part.epoch;})!=1)return false;
 }
 for(size_t i=0;i<keys.size();i++)for(size_t j=0;j<i;j++)if(keys[i].key==keys[j].key)return false;
 std::vector<Receipt> evidence;for(auto& r:rs)evidence.push_back(r.evidence);
 if(!complete(p,evidence))return false;
 for(auto& r:rs){
  auto pos=std::find_if(keys.begin(),keys.end(),[&](const Enrollment& x){return x.id==r.evidence.part.id&&x.epoch==r.evidence.part.epoch;});
  if(pos==keys.end())return false;
  const auto& v=r.evidence.part;unsigned char m[128];auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());
  if(!verify_receipt(pos->key.data(),m,n,r.sig.data()))return false;
 }return true;
}
int main(){
 check(structural_reference_main()==0);
 auto p=*make(fill<16>(1),fill<16>(2),fill<16>(3),parts(3));std::array<Enrollment,3> keys{};std::vector<Signed> rs;
 unsigned char m[128];
 for(unsigned i=0;i<3;i++){
  const auto& v=p.participants[i];Signed r{{p.digest,v},{}};auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());
  keys[i].id=v.id;keys[i].epoch=v.epoch;
  check(sign_receipt(static_cast<unsigned char>(i+1),m,n,r.sig.data(),keys[i].key.data())&&golden(r.sig.data(),i));rs.push_back(r);
 }
 for(unsigned mask=0;mask<8;mask++){std::vector<Signed> s;for(unsigned i=0;i<3;i++)if(mask&(1u<<i))s.push_back(rs[i]);check(admit(p,s,keys)==(mask==7));}
 auto rev=rs;std::reverse(rev.begin(),rev.end());check(admit(p,rev,keys));
 for(unsigned bit=0;bit<512;bit++){auto bad=rs;bad[1].sig[bit/8]^=static_cast<unsigned char>(1u<<(bit%8));check(!admit(p,bad,keys));}
 auto bad=rs;bad[1]=bad[0];check(!admit(p,bad,keys));
 auto foreign=*make(fill<16>(1),fill<16>(2),fill<16>(4),parts(3));bad=rs;for(auto& r:bad)r.evidence.plan=foreign.digest;check(!admit(foreign,bad,keys));
 bad=rs;const auto& v=p.participants[1];auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());Digest unused{};check(sign_receipt(1,m,n,bad[1].sig.data(),unused.data()));check(!admit(p,bad,keys));
 auto wrong=keys;wrong[1].epoch++;check(!admit(p,rs,wrong));
 wrong=keys;wrong[1].key=wrong[0].key;check(!admit(p,bad,wrong));
 wrong=keys;std::reverse(wrong.begin(),wrong.end());check(admit(p,rs,wrong));
 wrong=keys;wrong[1]=wrong[0];check(!admit(p,rs,wrong));
 std::cout<<"FORGE_EXACT_ENROLLMENT_PASS epoch=1 alias=1 order=1 duplicate=1 guest_atto=0\n";
 std::cout<<"FORGE_SIGNED_PREPARE_PASS goldens=3 subsets=8 bitflips=512 guest_atto=0\n";return 0;
}
