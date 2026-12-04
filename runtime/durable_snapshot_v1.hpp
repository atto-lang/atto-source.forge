#pragma once
// Trusted-host integrity checks, not authentication or proof of the reducer.
#include <openssl/evp.h>
#include <sqlite3.h>
#include <array>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>
namespace oresforge::runtime::durable {
using SnapshotDigestV1=std::array<std::uint8_t,32>;
inline constexpr std::size_t snapshot_max_bytes_v1=1048576;
inline constexpr std::uint64_t snapshot_max_events_v1=16384;
inline constexpr std::uint64_t snapshot_max_journal_bytes_v1=67108864;
class SnapshotHashV1 final {
  std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)> ctx_{EVP_MD_CTX_new(),EVP_MD_CTX_free};
 public:
  explicit SnapshotHashV1(std::string_view domain){
    if(!ctx_||EVP_DigestInit_ex(ctx_.get(),EVP_sha256(),nullptr)!=1)throw std::runtime_error("SNAPSHOT_HASH_FAILED");
    field(domain);
  }
  void bytes(const void* p,std::size_t n){if(n&&EVP_DigestUpdate(ctx_.get(),p,n)!=1)throw std::runtime_error("SNAPSHOT_HASH_FAILED");}
  void number(std::uint64_t n){std::array<std::uint8_t,8> a{};for(unsigned i=0;i<8;++i)a[7-i]=static_cast<std::uint8_t>(n>>(8*i));bytes(a.data(),a.size());}
  void field(std::string_view s){number(s.size());bytes(s.data(),s.size());}
  void field(const std::vector<std::uint8_t>& v){number(v.size());bytes(v.data(),v.size());}
  SnapshotDigestV1 finish(){SnapshotDigestV1 out{};unsigned n=0;if(EVP_DigestFinal_ex(ctx_.get(),out.data(),&n)!=1||n!=out.size())throw std::runtime_error("SNAPSHOT_HASH_FAILED");return out;}
};
inline bool snapshot_key_v1(std::string_view key){
  if(key.empty()||key.size()>128)return false;
  for(unsigned char c:key)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;
  return true;
}
// Compute a complete, contiguous prefix inside the caller's SQLite snapshot.
// The work cap intentionally fails closed for large existing histories.
inline SnapshotDigestV1 journal_anchor_v1(sqlite3* db,std::string_view tenant,std::string_view actor,std::string_view slot,std::string_view timeline,std::uint64_t through){
  if(!db||sqlite3_txn_state(db,"main")==SQLITE_TXN_NONE)throw std::logic_error("SNAPSHOT_REQUIRES_TRANSACTION");
  if(!snapshot_key_v1(tenant)||!snapshot_key_v1(actor)||!snapshot_key_v1(slot)||!snapshot_key_v1(timeline)||through==0||through>snapshot_max_events_v1)
    throw std::invalid_argument("INVALID_SNAPSHOT_ANCHOR");
  struct Stmt{sqlite3_stmt* p=nullptr;~Stmt(){if(p)sqlite3_finalize(p);}} st;
  auto check=[](int rc){if(rc!=SQLITE_OK)throw std::runtime_error("SNAPSHOT_SQLITE_ERROR");};
  check(sqlite3_prepare_v2(db,"SELECT version,schema,payload FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version<=? ORDER BY version LIMIT ?",-1,&st.p,nullptr));
  auto bind=[&](int i,std::string_view key){check(sqlite3_bind_text(st.p,i,key.data(),static_cast<int>(key.size()),SQLITE_TRANSIENT));};
  bind(1,tenant);bind(2,actor);bind(3,slot);check(sqlite3_bind_int64(st.p,4,static_cast<sqlite3_int64>(through)));check(sqlite3_bind_int64(st.p,5,static_cast<sqlite3_int64>(through+1)));
  SnapshotHashV1 hash("atto.durable.journal.v1");hash.field(tenant);hash.field(actor);hash.field(slot);hash.field(timeline);hash.number(through);
  std::uint64_t seen=0,total=0;int rc;
  while((rc=sqlite3_step(st.p))==SQLITE_ROW){
    if(sqlite3_column_type(st.p,0)!=SQLITE_INTEGER||sqlite3_column_type(st.p,1)!=SQLITE_INTEGER||sqlite3_column_type(st.p,2)!=SQLITE_BLOB)throw std::runtime_error("CORRUPT_SNAPSHOT_JOURNAL");
    const auto v=sqlite3_column_int64(st.p,0),schema=sqlite3_column_int64(st.p,1);
    const int size=sqlite3_column_bytes(st.p,2);
    if(v<=0||static_cast<std::uint64_t>(v)!=++seen||seen>through||schema<=0||static_cast<std::uint64_t>(schema)>UINT32_MAX||size<0||size>65536)throw std::runtime_error("CORRUPT_SNAPSHOT_JOURNAL");
    const auto n=static_cast<std::uint64_t>(size);if(n>snapshot_max_journal_bytes_v1-total)throw std::runtime_error("SNAPSHOT_JOURNAL_WORK_LIMIT");total+=n;
    const auto* p=sqlite3_column_blob(st.p,2);if(n&&!p)throw std::runtime_error("CORRUPT_SNAPSHOT_JOURNAL");
    hash.number(seen);hash.number(static_cast<std::uint64_t>(schema));hash.number(n);hash.bytes(p,static_cast<std::size_t>(n));
  }
  if(rc!=SQLITE_DONE||seen!=through)throw std::runtime_error("INCOMPLETE_SNAPSHOT_JOURNAL");
  return hash.finish();
}
inline SnapshotDigestV1 snapshot_digest_v1(std::string_view tenant,std::string_view actor,std::string_view slot,std::string_view timeline,std::uint64_t version,std::uint32_t schema,const SnapshotDigestV1& anchor,const std::vector<std::uint8_t>& state){
  if(!snapshot_key_v1(tenant)||!snapshot_key_v1(actor)||!snapshot_key_v1(slot)||!snapshot_key_v1(timeline)||!version||version>snapshot_max_events_v1||!schema||state.size()>snapshot_max_bytes_v1)throw std::invalid_argument("INVALID_SNAPSHOT");
  SnapshotHashV1 hash("atto.durable.snapshot.v1");hash.field(tenant);hash.field(actor);hash.field(slot);hash.field(timeline);hash.number(version);hash.number(schema);hash.bytes(anchor.data(),anchor.size());hash.field(state);return hash.finish();
}
} // namespace oresforge::runtime::durable
