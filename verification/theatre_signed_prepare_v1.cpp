// Compose existing C++ structural witness with shared OpenSSL crypto.
#define main structural_reference_main
#include "theatre_transaction_binding_v1.cpp"
#undef main
#include "signed_prepare_crypto.h"
struct Signed { Receipt evidence; std::array<unsigned char,64> sig; };
static bool admit(const Plan& p,const std::vector<Signed>& rs,const std::array<Digest,3>& keys){
 std::vector<Receipt> evidence;for(auto& r:rs)evidence.push_back(r.evidence);
 if(!complete(p,evidence))return false;
 for(auto& r:rs){
  auto pos=std::find_if(p.participants.begin(),p.participants.end(),[&](const Part& x){return x.id==r.evidence.part.id;});
  if(pos==p.participants.end())return false;
  const auto j=static_cast<std::size_t>(pos-p.participants.begin());if(j>=keys.size())return false;
  const auto& v=r.evidence.part;unsigned char m[128];auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());
  if(!verify_receipt(keys[j].data(),m,n,r.sig.data()))return false;
 }return true;
}
int main(){
 check(structural_reference_main()==0);
 auto p=*make(fill<16>(1),fill<16>(2),fill<16>(3),parts(3));std::array<Digest,3> keys{};std::vector<Signed> rs;
 unsigned char m[128];
 for(unsigned i=0;i<3;i++){
  const auto& v=p.participants[i];Signed r{{p.digest,v},{}};auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());
  check(sign_receipt(static_cast<unsigned char>(i+1),m,n,r.sig.data(),keys[i].data())&&golden(r.sig.data(),i));rs.push_back(r);
 }
 for(unsigned mask=0;mask<8;mask++){std::vector<Signed> s;for(unsigned i=0;i<3;i++)if(mask&(1u<<i))s.push_back(rs[i]);check(admit(p,s,keys)==(mask==7));}
 auto rev=rs;std::reverse(rev.begin(),rev.end());check(admit(p,rev,keys));
 for(unsigned bit=0;bit<512;bit++){auto bad=rs;bad[1].sig[bit/8]^=static_cast<unsigned char>(1u<<(bit%8));check(!admit(p,bad,keys));}
 auto bad=rs;bad[1]=bad[0];check(!admit(p,bad,keys));
 auto foreign=*make(fill<16>(1),fill<16>(2),fill<16>(4),parts(3));bad=rs;for(auto& r:bad)r.evidence.plan=foreign.digest;check(!admit(foreign,bad,keys));
 bad=rs;const auto& v=p.participants[1];auto n=receipt_msg(m,p.digest.data(),v.id.data(),v.epoch,v.intent.data());Digest unused{};check(sign_receipt(1,m,n,bad[1].sig.data(),unused.data()));check(!admit(p,bad,keys));
 std::cout<<"FORGE_SIGNED_PREPARE_PASS goldens=3 subsets=8 bitflips=512 guest_atto=0\n";return 0;
}
