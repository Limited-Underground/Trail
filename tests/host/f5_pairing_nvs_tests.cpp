// Actual target storage; only ESP/NVS calls are faked. No hardware execution.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "direct_nvs_storage.hpp"
#include "opentrail/direct_conversation_owner.hpp"
#include "opentrail/server_direct_areas.hpp"
#include "pairing_nvs_storage.hpp"
#include "opentrail/group_message_numbers.hpp"
#include "opentrail/group_qr_pair_lanes.hpp"
#include "opentrail/group_receive_state.hpp"
#include "nvs_flash.h"
#include "opentrail/durable_group_roster.hpp"

#define CHECK(x) do { if(!(x)) { std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); std::exit(1); } } while(0)
namespace target=opentrail::target::heltec_v4_bench;
using Storage=target::PairingNvsStorage;
using Store=Storage::Store;
using Domain=opentrail::persistence::StorageDomain;
using Error=opentrail::persistence::StorageError;
using Port=opentrail::persistence::PersistentStorage;
using Bytes=std::array<std::uint8_t,64>;
using PacketOwner=Storage::PacketOwner;
using PacketView=Storage::PacketView;
constexpr std::array<Store,4> kLanes{Store::packet_data_tx,Store::packet_ack_tx,
                                     Store::packet_data_rx,Store::packet_ack_rx};

PacketOwner owner(std::uint8_t id) {
 PacketOwner result{};
 result[0]=id;
 return result;
}
using GroupStore=target::GroupNvsStorage;
using GroupError=GroupStore::Error;
using RosterBytes=std::array<std::uint8_t,opentrail::identity::roster::DurableGroupRoster::kStorageRecordBytes>;
using CatalogBytes=std::array<std::uint8_t,opentrail::persistence::GroupPairIndex::kMaximumSerializedBytes>;
constexpr const char* kPartition="ot_state";
constexpr const char* kRoster="ot_group_rost";
constexpr const char* kCatalog="ot_group_idx";
constexpr const char* kSeal="f0000000017d0s0";
constexpr auto kLaneDomain=Domain::outbound_counter_state;
constexpr unsigned kLaneDomainNumber=static_cast<unsigned>(kLaneDomain);
constexpr std::size_t kNativeLimit=16128;
namespace fake {
struct Entry { std::vector<std::uint8_t> value; int type=NVS_TYPE_BLOB; bool operator==(const Entry& o) const { return type==o.type && value==o.value; } };
using Key=std::pair<std::string,std::string>;
struct Handle { std::string space; int mode; };
std::map<Key,Entry> media;
struct Mutation { Key key; std::optional<Entry> prior; };
std::map<nvs_handle_t,Mutation> mutations;
std::set<std::string> namespaces;
std::map<nvs_handle_t,Handle> handles;
nvs_handle_t next_handle=0;
std::size_t partition_extra_entries=0, namespace_creations=0;
std::size_t sets=0, erases=0, commits=0, mounts=0, deinits=0;
std::size_t gets=0, stats=0, scans=0;  // I-255: per-call storage work
// I-418: runs inside the next nvs_set_blob, after its write (another writer
// slipping into the middle of a pairing write), then clears itself.
std::function<void()> during_set;
std::optional<std::size_t> available_entries;
esp_partition_t partition{0xf00000,0x100000,"ot_state",false,false};
std::uint64_t time=0;
bool mounted=false, fail_commit=false, corrupt_next_read=false, fail_deinit=false;
bool discard_failed_commit=false;
bool fail_seal_set=false, persist_failed_seal_set=false, persist_failed_namespace=false;
std::string fail_namespace;
bool fail_seal_readback=false, corrupt_seal_readback=false;
std::size_t fail_at_commit=0, fail_at_erase=0;

void snapshot(nvs_handle_t handle,const Key& key) {
 const auto found=media.find(key);
 mutations.insert_or_assign(handle,Mutation{key,found==media.end()?std::nullopt:std::optional{found->second}});
}
std::size_t entries(const std::string& space="ot_pair") {
 std::size_t count=0;
 for(const auto& e:media)
  if(e.first.first==space) count+=space=="ot_pair"?4:3+(e.second.value.size()+31)/32;
 return count;
}
std::size_t native_entries() {
 std::size_t count=namespaces.size()+partition_extra_entries;
 for(const auto& space:namespaces) count+=entries(space);
 return count;
}
std::size_t changes() { return sets+erases+commits; }
std::vector<std::uint8_t> seal_bytes() {
 std::vector<std::uint8_t> result(64);
 std::memcpy(result.data(),"OTS1",4);
 return result;
}
bool has_seal() {
 const auto at=media.find({"ot_pair",kSeal});
 return at!=media.end() && at->second.type==NVS_TYPE_BLOB && at->second.value==seal_bytes();
}
void reset() {
 CHECK(!mounted && handles.empty() && mutations.empty());
 media.clear();
 namespaces.clear();
 next_handle=0;
 partition_extra_entries=namespace_creations=sets=erases=commits=mounts=deinits=0;
 available_entries.reset();
 partition={0xf00000,0x100000,"ot_state",false,false};
 fail_commit=corrupt_next_read=fail_deinit=discard_failed_commit=false;
 fail_seal_set=persist_failed_seal_set=fail_seal_readback=corrupt_seal_readback=false;
 persist_failed_namespace=false;
 fail_namespace.clear();
 fail_at_commit=fail_at_erase=0;
}
void seed(const std::string& key,std::size_t bytes=64,const std::string& space="ot_pair",int type=NVS_TYPE_BLOB) {
 namespaces.insert(space);
 media[{space,key}]={std::vector<std::uint8_t>(bytes,0xff),type};
}
void put(Port& p,std::uint8_t value,Domain d=Domain::protocol_state,std::size_t slot=0) {
 const std::array<std::uint8_t,4> data{value,value,value,value};
 CHECK(p.write_slot(d,slot,0,{data.data(),data.size()})==Error::none);
 CHECK(p.sync_slot(d,slot)==Error::none);
}
Bytes read(Port& p,Domain d=Domain::protocol_state,std::size_t slot=0) {
 Bytes out{}; const auto r=p.read_slot(d,slot,{out.data(),out.size()}); CHECK(r.read() && r.bytes_read==64); return out;
}
void put_packet(Port& p,std::uint8_t value,std::size_t slot=0) {
 put(p,value,kLaneDomain,slot);
}
Bytes read_packet(Port& p,std::size_t slot=0) {
 return read(p,kLaneDomain,slot);
}
void refused(const std::string& key,std::size_t bytes=64,const std::string& space="ot_pair",int type=NVS_TYPE_BLOB) {
 reset(); seed(key,bytes,space,type); const auto before=media;
 { Storage s; CHECK(!s.ready()); CHECK(changes()==0); CHECK(media==before); }
 CHECK(media==before && changes()==0);
}
}
struct Iterator { std::vector<fake::Key> keys; std::size_t position=0; };
const esp_partition_t* esp_partition_find_first(esp_partition_type_t type,esp_partition_subtype_t sub,const char* label) {
 return type==0x40 && sub==0 && std::strcmp(label,"ot_state")==0 ? &fake::partition : nullptr;
}
esp_err_t nvs_flash_init_partition_ptr(const esp_partition_t*) {
 CHECK(!fake::mounted && fake::handles.empty());
 fake::mounted=true;
 ++fake::mounts;
 return ESP_OK;
}
esp_err_t nvs_flash_deinit_partition(const char* partition) {
 CHECK(std::strcmp(partition,"ot_state")==0 && fake::handles.empty());
 if(fake::fail_deinit) return ESP_FAIL;
 if(!fake::mounted) return ESP_ERR_NVS_NOT_INITIALIZED;
 fake::mounted=false;
 ++fake::deinits;
 return ESP_OK;
}
esp_err_t nvs_open_from_partition(const char* partition,const char* space,int mode,nvs_handle_t* out) {
 if(std::strcmp(partition,"ot_state") || !fake::mounted) return ESP_FAIL;
 if(mode==NVS_READONLY && !fake::namespaces.count(space)) return ESP_ERR_NVS_NOT_FOUND;
 if(mode==NVS_READWRITE) {
  const bool fail=fake::fail_namespace==space && !fake::namespaces.count(space);
  if((!fail || fake::persist_failed_namespace) && fake::namespaces.insert(space).second)
   ++fake::namespace_creations;
  if(fail) return ESP_FAIL;
 }
 *out=++fake::next_handle;
 fake::handles.emplace(*out,fake::Handle{space,mode});
 return ESP_OK;
}
void nvs_close(nvs_handle_t handle) {
 CHECK(fake::handles.erase(handle)==1);
 fake::mutations.erase(handle);
}
esp_err_t nvs_get_blob(nvs_handle_t handle,const char* key,void* data,std::size_t* count) {
 ++fake::gets;
 const auto& space=fake::handles.at(handle).space;
 const auto found=fake::media.find({space,key}); if(found==fake::media.end()) return ESP_ERR_NVS_NOT_FOUND;
 if(found->second.type!=NVS_TYPE_BLOB) return ESP_FAIL;
 const auto n=found->second.value.size(); if(!data) { *count=n; return ESP_OK; }
 if(*count<n) { *count=n; return ESP_ERR_NVS_INVALID_LENGTH; }
 std::memcpy(data,found->second.value.data(),n);
 if(space=="ot_pair" && std::strcmp(key,kSeal)==0) {
  if(fake::fail_seal_readback) return ESP_FAIL;
  if(fake::corrupt_seal_readback && n) static_cast<std::uint8_t*>(data)[n-1]^=1;
 }
 if(fake::corrupt_next_read && n) { static_cast<std::uint8_t*>(data)[0]^=1; fake::corrupt_next_read=false; }
 *count=n; return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle,const char* key,const void* data,std::size_t count) {
 const auto& opened=fake::handles.at(handle);
 CHECK(opened.mode==NVS_READWRITE);
 ++fake::sets; const auto* bytes=static_cast<const std::uint8_t*>(data);
 const fake::Key location{opened.space,key};
 const bool failed=fake::fail_seal_set && location==fake::Key{"ot_pair",kSeal};
 if(!failed || fake::persist_failed_seal_set) {
  fake::snapshot(handle,location);
  fake::media[location]={std::vector<std::uint8_t>(bytes,bytes+count),NVS_TYPE_BLOB};
 }
 if(fake::during_set) { const auto hook=fake::during_set; fake::during_set=nullptr; hook(); }
 return failed?ESP_FAIL:ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t handle,const char* key) {
 const auto& opened=fake::handles.at(handle);
 CHECK(opened.mode==NVS_READWRITE);
 ++fake::erases;
 if(fake::fail_at_erase==fake::erases) return ESP_FAIL;
 const fake::Key location{opened.space,key};
 fake::snapshot(handle,location);
 return fake::media.erase(location)?ESP_OK:ESP_ERR_NVS_NOT_FOUND;
}
esp_err_t nvs_commit(nvs_handle_t handle) {
 CHECK(fake::handles.at(handle).mode==NVS_READWRITE);
 ++fake::commits;
 const bool failed=fake::fail_commit || fake::fail_at_commit==fake::commits;
 const auto mutation=fake::mutations.find(handle);
 if(mutation!=fake::mutations.end()) {
  if(failed && fake::discard_failed_commit) {
   const auto& write=mutation->second;
   if(write.prior) fake::media[write.key]=*write.prior;
   else fake::media.erase(write.key);
  }
  fake::mutations.erase(mutation);
 }
 return failed?ESP_FAIL:ESP_OK;
}
esp_err_t nvs_get_used_entry_count(nvs_handle_t handle,std::size_t* out) {
 ++fake::scans;
 *out=fake::entries(fake::handles.at(handle).space);
 return ESP_OK;
}
esp_err_t nvs_get_stats(const char* partition,nvs_stats_t* out) {
 ++fake::stats;
 CHECK(std::strcmp(partition,"ot_state")==0 && fake::mounted);
 const auto used=fake::native_entries();
 constexpr auto total=Storage::kTotalEntries;
 CHECK(used<=total);
 const auto free=total-used;
 out->used_entries=used;
 out->free_entries=free;
 constexpr std::size_t gc_reserve=126;
 const auto available=free>gc_reserve?free-gc_reserve:0;
 out->available_entries=std::min(fake::available_entries.value_or(available),available);
 out->total_entries=total;
 out->namespace_count=fake::namespaces.size();
 return ESP_OK;
}
esp_err_t nvs_entry_find(const char* partition,const char* space,nvs_type_t type,nvs_iterator_t* out) {
 CHECK(std::strcmp(partition,"ot_state")==0 && fake::mounted);
 auto* i=new Iterator;
 for(const auto& e:fake::media)
  if((!space || e.first.first==space) && (type==NVS_TYPE_ANY || e.second.type==type)) i->keys.push_back(e.first);
 if(i->keys.empty()) { delete i; *out=nullptr; return ESP_ERR_NVS_NOT_FOUND; }
 *out=i;
 return ESP_OK;
}
esp_err_t nvs_entry_info(nvs_iterator_t i,nvs_entry_info_t* out) {
 if(!i || i->position>=i->keys.size()) return ESP_FAIL;
 const auto& key=i->keys[i->position]; std::snprintf(out->namespace_name,16,"%s",key.first.c_str());
 std::snprintf(out->key,16,"%s",key.second.c_str()); out->type=fake::media.at(key).type; return ESP_OK;
}
esp_err_t nvs_entry_next(nvs_iterator_t* i) {
 if(!*i || ++(*i)->position>=(*i)->keys.size()) { delete *i; *i=nullptr; return ESP_ERR_NVS_NOT_FOUND; }
 return ESP_OK;
}
void nvs_release_iterator(nvs_iterator_t i) { delete i; }
std::int64_t esp_timer_get_time() { return static_cast<std::int64_t>(++fake::time); }

void check_blank(Port& lane) {
 Bytes erased{};
 erased.fill(0xff);
 for(unsigned slot=0;slot<target::pairing_key::kSlots;++slot)
  CHECK(fake::read_packet(lane,slot)==erased);
 const auto changes=fake::changes();
 for(unsigned d=0;d<target::pairing_key::kDomains;++d) {
  if(d==kLaneDomainNumber) continue;
  const auto wrong=static_cast<Domain>(d);
  Bytes output{};
  const std::uint8_t byte=0;
  CHECK(!lane.read_slot(wrong,0,{output.data(),output.size()}).read());
  CHECK(lane.erase_slot(wrong,0)!=Error::none);
  CHECK(lane.write_slot(wrong,0,0,{&byte,1})!=Error::none);
  CHECK(lane.sync_slot(wrong,0)!=Error::none);
 }
 CHECK(fake::changes()==changes);
}

void check_inaccessible(Port& lane) {
 Bytes out{};
 out.fill(0xa5);
 const auto expected=out;
 const auto before=fake::changes();
 const std::uint8_t byte=0;
 CHECK(!lane.read_slot(kLaneDomain,0,{out.data(),out.size()}).read());
 CHECK(out==expected);
 CHECK(lane.erase_slot(kLaneDomain,0)!=Error::none);
 CHECK(lane.write_slot(kLaneDomain,0,0,{&byte,1})!=Error::none);
 CHECK(lane.sync_slot(kLaneDomain,0)!=Error::none);
 CHECK(fake::changes()==before);
}

std::string f5_tuple_key(unsigned physical_slot,unsigned name,unsigned domain,unsigned bank) {
 char key[16]{};
 CHECK(std::snprintf(key,sizeof key,"f%08x%02xd%xs%x",physical_slot,name,domain,bank)==15);
 return key;
}

void fill_legacy_slot(unsigned physical_slot) {
 for(unsigned n=13;n<=16;++n)
  for(unsigned bank=0;bank<target::pairing_key::kSlots;++bank) {
   const auto key=f5_tuple_key(physical_slot,n,kLaneDomainNumber,bank);
   fake::seed(key);
   fake::media.at({"ot_pair",key}).value[0]=0x4f;
  }
}

namespace direct_fixture {
namespace companion = opentrail::companion;
namespace persistence = opentrail::persistence;

using Binding = companion::DirectBinding;
using DirectOwner = companion::DirectConversationOwner;
using Identity = companion::DirectIdentity;
using Ticket = companion::SelectedEnrollmentRequest;
using Result = companion::DirectResult;
using KvError = persistence::PersistentKvBackendError;

class Catalog final : public persistence::PersistentKvBackend {
public:
    KvError read_blob(const char* partition, const char* space, const char* key,
                      std::uint8_t* out, std::size_t capacity, std::size_t& size) override {
        check_key(partition, space, key);
        size = committed_ ? committed_->size() : 0;
        if (!committed_) return KvError::not_found;
        CHECK(capacity == size);
        std::memcpy(out, committed_->data(), size);
        return KvError::none;
    }

    KvError write_blob(const char* partition, const char* space, const char* key,
                       const std::uint8_t* data, std::size_t size) override {
        check_key(partition, space, key);
        CHECK(!staged_ && size == DirectOwner::kCatalogBytes);
        staged_.emplace();
        std::memcpy(staged_->data(), data, size);
        return KvError::none;
    }

    KvError erase_key(const char*, const char*, const char*) override {
        return KvError::invalid_argument;
    }

    KvError commit(const char* partition, const char* space) override {
        CHECK(std::strcmp(partition, persistence::kPersistentKvPartitionLabel) == 0);
        CHECK(std::strcmp(space, DirectOwner::kNamespace) == 0);
        CHECK(staged_);
        committed_ = staged_;
        staged_.reset();
        return KvError::none;
    }

private:
    static void check_key(const char* partition, const char* space, const char* key) {
        CHECK(std::strcmp(partition, persistence::kPersistentKvPartitionLabel) == 0);
        CHECK(std::strcmp(space, DirectOwner::kNamespace) == 0);
        CHECK(std::strcmp(key, DirectOwner::kCatalogKey) == 0);
    }

    using CatalogBytes = std::array<std::uint8_t, DirectOwner::kCatalogBytes>;
    std::optional<CatalogBytes> committed_, staged_;
};

// This fixture supplies already-verified pairing evidence to the direct catalog
// owner. Packet claims and lane validity below use the actual target adapter.
class PairingEvidence final : public companion::DirectPairingPort {
public:
    explicit PairingEvidence(target::DirectNvsStorage* scopes = nullptr) : scopes_(scopes) {}
    Binding candidate{};

    bool retire_scope(std::size_t slot, const Binding&) override {
        return scopes_ == nullptr || scopes_->clear_scope(slot);
    }

    bool begin(const Ticket& ticket, std::size_t slot) override {
        CHECK(!pending_ && ticket.product_pairing() && slot < 8);
        pending_ = ticket;
        return true;
    }

    std::optional<Binding> reviewed(const Ticket& ticket) override {
        CHECK(matches(ticket));
        return candidate;
    }

    bool commit_local_vote(const Ticket& ticket, const Binding& binding) override {
        CHECK(matches(ticket) && binding == candidate);
        voted_ = true;
        return true;
    }

    bool failed(const Ticket&) override { return false; }
    bool peer_committed(const Ticket& ticket, const Binding& binding) override {
        CHECK(matches(ticket) && voted_ && binding == candidate);
        pending_.reset();
        voted_ = false;
        return true;
    }

    void cancel(const Ticket& ticket) override {
        CHECK(matches(ticket));
        pending_.reset();
        voted_ = false;
    }

    std::uint64_t ready_session(const Binding& binding) const override {
        const auto entry = sessions_.find(binding.scope);
        if (entry == sessions_.end() || entry->second.first != binding.peer) return 0;
        return entry->second.second;
    }

    void ready(const Binding& binding, std::uint64_t session) {
        sessions_[binding.scope] = {binding.peer, session};
    }

private:
    bool matches(const Ticket& ticket) const {
        return pending_ && ticket.delivery_token == pending_->delivery_token &&
            ticket.exchange_id == pending_->exchange_id &&
            ticket.connection_handle == pending_->connection_handle;
    }

    target::DirectNvsStorage* scopes_;
    std::optional<Ticket> pending_;
    bool voted_{false};
    std::map<Identity, std::pair<Identity, std::uint64_t>> sessions_;
};

class PacketClaims final : public companion::DirectPacketPort {
public:
    explicit PacketClaims(Storage& storage) : storage_(storage) {}

    bool claim(const Identity& scope, std::uint64_t generation) override {
        CHECK(claims.count(scope) == 0);
        const auto claim = storage_.claim_packets(scope, generation);
        if (!claim) return false;
        claims.emplace(scope, *claim);
        return true;
    }

    bool quiesce_and_retire(const Identity& scope, std::uint64_t generation) override {
        if (queued && queued->first == scope && queued->second == generation) queued.reset();
        claims.erase(scope);
        return storage_.retire_packets(scope, generation);
    }

    std::map<Identity, Storage::PacketClaim> claims;
    std::optional<std::pair<Identity, std::uint64_t>> queued;

private:
    Storage& storage_;
};

void admit(DirectOwner& direct, PairingEvidence& pairing, const Binding& binding,
           std::uint32_t exchange, Result expected = Result::ok) {
    const companion::DeviceNameAuthority authority{
        companion::DeviceNamePhase::connected, {1,2,3,4,5,6,7}, exchange};
    pairing.candidate = binding;
    const auto begun = direct.begin(authority, 8, exchange, exchange,
                                    companion::CompanionEnrollmentRole::responder, 123456);
    // A full board refuses at the code step, before the pairing starts.
    if (expected == Result::full) {
        CHECK(begun == Result::full && !direct.request().exchange_id);
        return;
    }
    CHECK(begun == Result::ok);
    const auto ticket = direct.request();
    CHECK(direct.accept(authority, ticket) == expected);
    if (expected == Result::ok) {
        CHECK(direct.send_generation(binding) == 0);
        CHECK(direct.finish(authority, ticket) == Result::ok);
    }
}

Binding contact(unsigned index) {
    return {owner(static_cast<std::uint8_t>(index)), owner(static_cast<std::uint8_t>(64 + index))};
}

void reuse_claims_across_rekeys_and_restart() {
    fake::reset();
    std::array<std::optional<Storage::PacketClaim>, Storage::kCapacity - DirectOwner::kConversations>
        foreign_claims{};
    std::array<std::uint64_t, DirectOwner::kConversations> generations{};
    {
        Storage storage;
        CHECK(storage.ready());
        fake::put(storage.external(Store::f5_state), 0x2f);
        for (unsigned i = 0; i < foreign_claims.size(); ++i) {
            foreign_claims[i] = storage.claim_packets(owner(static_cast<std::uint8_t>(128 + i)), 1);
            CHECK(foreign_claims[i]);
            PacketView lane(storage, Store::packet_data_tx, *foreign_claims[i]);
            fake::put_packet(lane, 0x5f);
        }
        target::DirectNvsStorage catalog;
        PairingEvidence pairing(&catalog);
        PacketClaims packets(storage);
        DirectOwner direct(catalog, pairing, packets);
        CHECK(direct.load());
        for (unsigned i = 0; i < generations.size(); ++i) {
            const auto binding = contact(i + 1);
            admit(direct, pairing, binding, i + 1);
            const auto slot = direct.scope_slot(binding);
            CHECK(slot && *slot == i);
            fake::put(catalog.scope(*slot)->external(Store::f5_state_tail), static_cast<std::uint8_t>(i + 1));
            pairing.ready(binding, 1);
            CHECK(direct.activate(binding) == Result::ok);
            generations[i] = direct.send_generation(binding);
            CHECK(generations[i] != 0);
            PacketView lane(storage, Store::packet_data_tx, packets.claims.at(binding.scope));
            fake::put_packet(lane, 0x3f);
        }
        admit(direct, pairing, contact(9), 9, Result::full);
        CHECK(packets.claims.size() == DirectOwner::kConversations);
        for (std::uint64_t session = 2; session <= 6; ++session) {
            for (unsigned i = 0; i < generations.size(); ++i) {
                const auto binding = contact(i + 1);
                const auto previous = generations[i];
                const auto old_claim = packets.claims.at(binding.scope);
                packets.queued = std::make_pair(binding.scope, previous);
                pairing.ready(binding, session);
                CHECK(direct.send_generation(binding) == 0);
                CHECK(direct.activate(binding) == Result::ok);
                generations[i] = direct.send_generation(binding);
                CHECK(generations[i] > previous && !packets.queued);
                PacketView stale(storage, Store::packet_data_tx, old_claim);
                check_inaccessible(stale);
                for (const auto store : kLanes) {
                    PacketView lane(storage, store, packets.claims.at(binding.scope));
                    check_blank(lane);
                    fake::put_packet(lane, 0x1f);
                }
            }
        }
        CHECK(fake::entries(target::DirectNvsStorage::kNamespace) ==
              target::board_storage_budget::blob_entries(DirectOwner::kCatalogBytes) +
                  DirectOwner::kConversations * target::board_storage_budget::blob_entries(64));
    }
    {
        Storage storage;
        target::DirectNvsStorage catalog;
        PairingEvidence pairing(&catalog);
        PacketClaims packets(storage);
        DirectOwner direct(catalog, pairing, packets);
        CHECK(storage.ready() && direct.load());
        for (unsigned i = 0; i < generations.size(); ++i) {
            const auto binding = contact(i + 1);
            const auto slot = direct.scope_slot(binding);
            CHECK(slot && *slot == i);
            CHECK(fake::read(catalog.scope(*slot)->external(Store::f5_state_tail))[0] == i + 1);
            pairing.ready(binding, 6);
            CHECK(direct.send_generation(binding) == 0);
            CHECK(direct.activate(binding) == Result::stale);
            pairing.ready(binding, 7);
            CHECK(direct.activate(binding) == Result::ok);
            CHECK(direct.send_generation(binding) > generations[i]);
        }
        const auto ended = contact(1);
        const auto old_claim = packets.claims.at(ended.scope);
        packets.queued = std::make_pair(ended.scope, direct.send_generation(ended));
        CHECK(direct.end(ended) == Result::ok && !packets.queued);
        CHECK(direct.send_generation(ended) == 0);
        const auto replacement = contact(9);
        admit(direct, pairing, replacement, 10);
        const auto slot = direct.scope_slot(replacement);
        CHECK(slot && *slot == 0);
        CHECK(fake::read(catalog.scope(*slot)->external(Store::f5_state_tail))[0] == 0xff);
        pairing.ready(replacement, 1);
        CHECK(direct.activate(replacement) == Result::ok);
        PacketView new_lane(storage, Store::packet_data_tx, packets.claims.at(replacement.scope));
        check_blank(new_lane);
        PacketView stale(storage, Store::packet_data_tx, old_claim);
        check_inaccessible(stale);
        for (const auto& claim : foreign_claims) {
            PacketView lane(storage, Store::packet_data_tx, *claim);
            CHECK(fake::read_packet(lane)[0] == 0x5f);
        }
        CHECK(fake::read(storage.external(Store::f5_state))[0] == 0x2f);
    }
}

void recover_interrupted_block() {
    const auto binding = contact(1);
    for (const bool discard : {false, true}) {
        fake::reset();
        Catalog catalog;
        {
            Storage storage;
            PairingEvidence pairing;
            PacketClaims packets(storage);
            DirectOwner direct(catalog, pairing, packets);
            CHECK(storage.ready() && direct.load());
            admit(direct, pairing, binding, 1);
            pairing.ready(binding, 1);
            CHECK(direct.activate(binding) == Result::ok);
            const auto generation = direct.send_generation(binding);
            CHECK(generation != 0);
            packets.queued = std::make_pair(binding.scope, generation);
            fake::fail_commit = true;
            fake::discard_failed_commit = discard;
            CHECK(direct.block(binding) == Result::unavailable);
            CHECK(!packets.queued && direct.send_generation(binding) == 0);
        }
        fake::fail_commit = false;
        {
            Storage storage;
            PairingEvidence pairing;
            PacketClaims packets(storage);
            DirectOwner direct(catalog, pairing, packets);
            CHECK(storage.ready() && direct.load());
            CHECK(direct.blocked(binding.peer) && direct.send_generation(binding) == 0);
            const Binding fresh{binding.peer, owner(100)};
            admit(direct, pairing, fresh, 2, Result::blocked);
            CHECK(direct.unblock(binding.peer) == Result::ok);
            admit(direct, pairing, fresh, 3);
            pairing.ready(fresh, 1);
            CHECK(direct.activate(fresh) == Result::ok);
            CHECK(direct.send_generation(fresh) != 0 && direct.send_generation(binding) == 0);
        }
    }
}

void recover_interrupted_scope_clear() {
    fake::reset();
    const auto blocked = contact(1);
    const auto other = contact(2);
    {
        Storage storage;
        target::DirectNvsStorage catalog;
        PairingEvidence pairing(&catalog);
        PacketClaims packets(storage);
        DirectOwner direct(catalog, pairing, packets);
        CHECK(storage.ready() && direct.load());
        admit(direct, pairing, blocked, 1);
        admit(direct, pairing, other, 2);
        const auto slot = direct.scope_slot(blocked);
        const auto other_slot = direct.scope_slot(other);
        CHECK(slot && *slot == 0 && other_slot && *other_slot == 1);
        fake::put(catalog.scope(*slot)->external(Store::binding), 0x5f);
        fake::put(catalog.scope(*slot)->external(Store::f5_state), 0x3f);
        fake::put(catalog.scope(*other_slot)->external(Store::f5_state), 0x7f);
        fake::fail_at_erase = fake::erases + 2;
        CHECK(direct.block(blocked) == Result::unavailable);
        CHECK(direct.send_generation(blocked) == 0);
    }
    {
        Storage storage;
        target::DirectNvsStorage catalog;
        PairingEvidence pairing(&catalog);
        PacketClaims packets(storage);
        DirectOwner direct(catalog, pairing, packets);
        CHECK(storage.ready() && direct.load() && direct.blocked(blocked.peer));
        CHECK(!direct.scope_slot(blocked) && direct.send_generation(blocked) == 0);
        CHECK(fake::read(catalog.scope(0)->external(Store::binding))[0] == 0xff);
        CHECK(fake::read(catalog.scope(0)->external(Store::f5_state))[0] == 0xff);
        CHECK(fake::read(catalog.scope(1)->external(Store::f5_state))[0] == 0x7f);
        const auto replacement = contact(3);
        admit(direct, pairing, replacement, 3);
        const auto slot = direct.scope_slot(replacement);
        CHECK(slot && *slot == 0);
    }
}

}  // namespace direct_fixture

void repeated_rekey_and_full_pool() {
 fake::reset();
 Storage s;
 CHECK(s.ready());
 std::array<std::optional<Storage::PacketClaim>,32> live{};
 for(unsigned i=0;i<live.size();++i) {
  live[i]=s.claim_packets(owner(static_cast<std::uint8_t>(i+1)),1);
  CHECK(live[i]);
  PacketView lane(s,Store::packet_data_tx,*live[i]);
  fake::put_packet(lane,0x7f);
 }
 const auto available=fake::media;
 const auto available_changes=fake::changes();
 CHECK(!s.claim_packets(owner(33),1));
 CHECK(!s.claim_packets(owner(33),33,32));
 CHECK(fake::media==available && fake::changes()==available_changes && s.ready());

 // Eight direct owners rotate 48 times while other owners keep their live lanes.
 for(unsigned round=2;round<=49;++round) {
  for(unsigned id=1;id<=8;++id) {
   const auto peer=owner(static_cast<std::uint8_t>(id));
   PacketView stale(s,Store::packet_data_tx,*live[id-1]);
   const auto next=s.claim_packets(peer,round);
   CHECK(next);
   check_inaccessible(stale);
   CHECK(!s.retire_packets(*live[id-1]));
   for(const auto store:kLanes) {
    PacketView lane(s,store,*next);
    check_blank(lane);
    fake::put_packet(lane,static_cast<std::uint8_t>(round));
   }
   live[id-1]=next;
   const auto changes=fake::changes();
   CHECK(!s.claim_packets(peer,round) && !s.claim_packets(peer,round-1));
   CHECK(fake::changes()==changes && s.ready());
  }
  for(unsigned i=8;i<live.size();++i) {
   PacketView other(s,Store::packet_data_tx,*live[i]);
   CHECK(fake::read_packet(other)[0]==0x7f);
  }
  CHECK(fake::media.size()==1+32+24+8*4);
 }
 PacketView retired(s,Store::packet_data_tx,*live[31]);
 CHECK(s.retire_packets(*live[31]));
 check_inaccessible(retired);
 const auto replacement=s.claim_packets(owner(33),1);
 CHECK(replacement);
 PacketView replacement_lane(s,Store::packet_data_tx,*replacement);
 check_blank(replacement_lane);
 check_inaccessible(retired);
}

void retained_legacy_with_mixed_owners() {
 fake::reset();
 for(unsigned slot=1;slot<=32;++slot) fill_legacy_slot(slot);
 const auto last_legacy=fake::media.at({"ot_pair",f5_tuple_key(32,13,kLaneDomainNumber,0)});
 std::optional<Storage::PacketClaim> first;
 {
  Storage s;
  CHECK(s.ready() && !s.f5_packet_footprint_absent());
  const auto before=fake::media;
  CHECK(!s.claim_packets(owner(2),1));
  CHECK(fake::media==before && fake::changes()==0);
  first=s.claim_packets(owner(1),33,2);
  CHECK(first);
  CHECK(!fake::media.count({"ot_pair",f5_tuple_key(1,13,kLaneDomainNumber,0)}));
  CHECK(fake::media.count({"ot_pair",f5_tuple_key(2,13,kLaneDomainNumber,0)})==1);
  PacketView lane(s,Store::packet_data_tx,*first);
  check_blank(lane);
  fake::put_packet(lane,0x5f);
 }
 {
  Storage s;
  CHECK(s.ready());
  // Prefer the explicitly released slot. The replacement must preserve the
  // certified legacy floor even when the certifying owner no longer has a slot.
  CHECK(s.retire_packets(*first));
  const auto second=s.claim_packets(owner(2),1);
  CHECK(second);
  PacketView lane(s,Store::packet_data_tx,*second);
  check_blank(lane);
  fake::put_packet(lane,0x3f);
  CHECK(fake::media.count({"ot_pair",f5_tuple_key(2,13,kLaneDomainNumber,0)})==1);
 }
 {
  Storage s;
  CHECK(s.ready());
  const auto third=s.claim_packets(owner(3),1);
  CHECK(third);
  PacketView lane(s,Store::packet_data_tx,*third);
  check_blank(lane);
  fake::put_packet(lane,0x1f);
  CHECK(!fake::media.count({"ot_pair",f5_tuple_key(2,13,kLaneDomainNumber,0)}));
  CHECK(fake::media.at({"ot_pair","f0000000113d3s0"}).value[0]==0x3f);
  CHECK(fake::media.at({"ot_pair",f5_tuple_key(32,13,kLaneDomainNumber,0)})==last_legacy);
  const auto before=fake::media;
  const auto changes=fake::changes();
  CHECK(!s.claim_packets(owner(4),1));
  CHECK(s.ready() && fake::media==before && fake::changes()==changes);
 }
}

void interrupted_reclaim(bool legacy) {
 fake::reset();
 const auto generation=legacy?std::uint64_t{33}:std::uint64_t{2};
 const auto legacy_floor=legacy?std::uint64_t{1}:std::uint64_t{0};
 if(legacy) fill_legacy_slot(1);
 std::optional<Storage::PacketClaim> original;
 {
  Storage s;
  CHECK(s.ready());
  fake::put(s.external(Store::completion),0x7f);
  fake::put(s.external(Store::f5_state),0x3f);
  fake::put(s.external(Store::f5_state_tail),0x1f);
  if(!legacy) {
   original=s.claim_packets(owner(1),1);
   CHECK(original);
   for(const auto store:kLanes) {
    PacketView lane(s,store,*original);
    for(unsigned slot=0;slot<target::pairing_key::kSlots;++slot)
     fake::put_packet(lane,0x4f,slot);
   }
  }
  for(unsigned id=2;id<=32;++id) {
   const auto foreign=s.claim_packets(owner(static_cast<std::uint8_t>(id)),1);
   CHECK(foreign);
   PacketView lane(s,Store::packet_ack_rx,*foreign);
   fake::put_packet(lane,0x5f);
  }
 }
 const auto initial=fake::media;
 const auto initial_namespaces=fake::namespaces;
 const auto protected_entry=[](const fake::Key& key) {
  return key.second.compare(0,9,"f00000001")!=0;
 };
 auto check_preserved=[&] {
  for(const auto& entry:initial)
   if(protected_entry(entry.first)) CHECK(fake::media.at(entry.first)==entry.second);
 };
 const auto run=[&](std::size_t at,bool erase_failure,bool discard) {
  fake::reset();
  fake::media=initial;
  fake::namespaces=initial_namespaces;
  {
   Storage s;
   CHECK(s.ready());
   fake::fail_at_erase=erase_failure?at:0;
   fake::fail_at_commit=erase_failure?0:at;
   fake::discard_failed_commit=discard;
   const auto result=s.claim_packets(owner(1),generation,legacy_floor);
   CHECK(!result && !s.ready());
   CHECK(!s.claim_packets(owner(1),generation+1,legacy_floor));
   if(original) {
    PacketView stale(s,Store::packet_data_tx,*original);
    check_inaccessible(stale);
   }
   check_preserved();
  }
  fake::fail_at_commit=fake::fail_at_erase=0;
  {
   Storage s;
   CHECK(s.ready() && !s.f5_packet_footprint_absent());
   const auto unchanged=fake::media;
   const auto changes=fake::changes();
   CHECK(!s.claim_packets(owner(33),1));
   CHECK(fake::media==unchanged && fake::changes()==changes);
   const auto recovered=s.claim_packets(owner(1),generation+1,legacy_floor);
   CHECK(recovered);
   for(const auto store:kLanes) {
    PacketView lane(s,store,*recovered);
    check_blank(lane);
    fake::put_packet(lane,0x6f);
   }
   if(original) {
    PacketView stale(s,Store::packet_data_tx,*original);
    check_inaccessible(stale);
   }
   CHECK(!s.claim_packets(owner(1),generation,legacy_floor));
   check_preserved();
  }
 };
 // Cut every commit before and after the last NVS update took effect.
 constexpr auto tuples=kLanes.size()*target::pairing_key::kSlots;
 for(std::size_t commit=1;commit<=tuples+2;++commit)
  for(const bool discard:{false,true}) run(commit,false,discard);
 for(std::size_t erase=1;erase<=tuples;++erase) run(erase,true,false);
}

// I-288: a chat renewal's packet claim, one durable write per call. Same end
// state as the one-call claim; a restart, or another owner's claim, between
// any two steps leaves nothing usable and the owner's next generation
// recovers (retire, then claim) with blank lanes.
void stepped_claim_one_write_per_call() {
 using Step=Storage::PacketClaimStep;
 constexpr auto tuples=kLanes.size()*target::pairing_key::kSlots;
 // Generation 1 used every lane slot, then was retired: renewal must erase them all.
 fake::reset();
 {
  Storage s; CHECK(s.ready());
  const auto first=s.claim_packets(owner(1),1); CHECK(first);
  for(const auto store:kLanes) {
   PacketView lane(s,store,*first);
   for(unsigned slot=0;slot<target::pairing_key::kSlots;++slot) fake::put_packet(lane,0x4f,slot);
  }
  CHECK(s.retire_packets(*first));
 }
 const auto initial=fake::media;
 const auto initial_namespaces=fake::namespaces;
 const auto from_initial=[&] {
  fake::reset(); fake::media=initial; fake::namespaces=initial_namespaces;
 };
 // The one-call claim's end state, for comparison.
 from_initial();
 std::map<fake::Key,fake::Entry> one_call;
 { Storage s; CHECK(s.ready()); CHECK(s.claim_packets(owner(1),2)); one_call=fake::media; }
 // Stepped: at most one set or erase, and one commit, per call.
 from_initial();
 std::size_t steps=0;
 {
  Storage s; CHECK(s.ready());
  std::optional<Storage::PacketClaim> claimed;
  Step step=Step::pending;
  while(step==Step::pending) {
   const auto sets=fake::sets, erases=fake::erases, commits=fake::commits;
   step=s.claim_packets_step(owner(1),2,0,claimed);
   CHECK(fake::sets+fake::erases-sets-erases<=1 && fake::commits-commits<=1);
   if(step==Step::done) CHECK(fake::sets==sets && fake::erases==erases && fake::commits==commits && claimed);
   else CHECK(!claimed);
   ++steps;
   CHECK(steps<=tuples+3);
  }
  CHECK(step==Step::done && steps==tuples+3);  // preparing, each erase, ready, done
  for(const auto store:kLanes) { PacketView lane(s,store,*claimed); check_blank(lane); }
  CHECK(fake::media==one_call);
  // A done claim is not handed out twice: the same generation is refused.
  CHECK(s.claim_packets_step(owner(1),2,0,claimed)==Step::failed && !claimed);
 }
 // Stop after each step: restart, or another owner's claim (the conversation
 // left the radio). Nothing usable; the next generation recovers.
 for(std::size_t cut=1;cut<steps;++cut) {
  for(const bool restart:{true,false}) {
   from_initial();
   std::optional<Storage::PacketClaim> claimed;
   std::optional<Storage> s; s.emplace(); CHECK(s->ready());
   for(std::size_t i=0;i<cut;++i) CHECK(s->claim_packets_step(owner(1),2,0,claimed)==Step::pending);
   if(restart) { s.reset(); s.emplace(); CHECK(s->ready()); }
   else {
    const auto other=s->claim_packets(owner(2),1); CHECK(other);
    PacketView lane(*s,Store::packet_ack_rx,*other); check_blank(lane);
   }
   // The half-made generation is never continued or handed out.
   const auto changes=fake::changes();
   CHECK(s->claim_packets_step(owner(1),2,0,claimed)==Step::failed && !claimed);
   CHECK(fake::changes()==changes);
   // The owner's next activation: retire it, then claim a newer generation.
   CHECK(s->retire_packets(owner(1),2));
   Step step=Step::pending;
   while(step==Step::pending) {
    const auto sets=fake::sets, erases=fake::erases, commits=fake::commits;
    step=s->claim_packets_step(owner(1),3,0,claimed);
    CHECK(fake::sets+fake::erases-sets-erases<=1 && fake::commits-commits<=1);
   }
   CHECK(step==Step::done && claimed);
   for(const auto store:kLanes) { PacketView lane(*s,store,*claimed); check_blank(lane); }
   s.reset();
  }
 }
}

void seed_pairing_history() {
 constexpr std::size_t pairing_tuples=47+17*32;
 unsigned written=0;
 for(unsigned generation=0;written<pairing_tuples && generation<=Storage::kCapacity;++generation) {
  for(unsigned name=0;written<pairing_tuples && name<=11;++name) {
   for(unsigned domain=0;written<pairing_tuples && domain<target::pairing_key::kDomains;++domain) {
    for(unsigned bank=0;written<pairing_tuples && bank<target::pairing_key::kSlots;++bank) {
     target::pairing_key::Key key{};
     if(!target::pairing_key::format(generation,name,domain,bank,Storage::kCapacity,key)) continue;
     fake::seed(key);
     ++written;
    }
   }
  }
 }
 CHECK(written==pairing_tuples);
 for(const auto name:{12U,17U})
  for(unsigned domain=0;domain<target::pairing_key::kDomains;++domain)
   for(unsigned bank=0;bank<target::pairing_key::kSlots;++bank)
    fake::seed(f5_tuple_key(0,name,domain,bank));
}

void combined_partition_budget() {
 constexpr std::array<const char*,4> roster_keys{"g0","g1","g2","g3"};
 static_assert(roster_keys.size()==opentrail::persistence::GroupPairIndex::kMaximumGroups);
 constexpr auto blob_entries=[](std::size_t bytes) { return 3+(bytes+31)/32; };
 constexpr auto roster_entries=roster_keys.size()*blob_entries(RosterBytes{}.size());
 constexpr auto catalog_entries=blob_entries(CatalogBytes{}.size());
 constexpr std::size_t pairing_tuples=899;
 static_assert(roster_entries==156 && catalog_entries==48);  // I-158 roster format 2
 static_assert(Storage::kPairingEntries==5*pairing_tuples);
 constexpr auto expected_used_entries=4*(pairing_tuples+1)+roster_entries+catalog_entries+3;

 fake::reset();
 seed_pairing_history();
 std::array<std::optional<Storage::PacketClaim>,32> claims{};
 RosterBytes roster_blob{};
 CatalogBytes catalog_blob{};
 catalog_blob.fill(0x37);
 {
  Storage pairing; CHECK(pairing.ready());
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready());
  for(std::size_t id=0;id<claims.size();++id) {
   claims[id]=pairing.claim_packets(owner(static_cast<std::uint8_t>(id+1)),1);
   CHECK(claims[id]);
   for(const auto store:kLanes) {
    PacketView lane(pairing,store,*claims[id]);
    for(unsigned bank=0;bank<target::pairing_key::kSlots;++bank)
     fake::put_packet(lane,static_cast<std::uint8_t>(id+1),bank);
   }
  }
  for(std::size_t i=0;i<roster_keys.size();++i) {
   roster_blob.fill(static_cast<std::uint8_t>(0x40+i));
   CHECK(roster.write_blob(kPartition,kRoster,roster_keys[i],roster_blob.data(),roster_blob.size())==GroupError::none);
   CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  }
  CHECK(catalog.write_blob(kPartition,kCatalog,"catalog",catalog_blob.data(),catalog_blob.size())==GroupError::none);
  CHECK(catalog.commit(kPartition,kCatalog)==GroupError::none);
  const auto before=fake::media;
  const auto changes=fake::changes();
  auto* extra=pairing.archive_storage(32);
  CHECK(extra);
  const std::uint8_t byte=0x1f;
  CHECK(extra->write_slot(Domain::protocol_state,1,0,{&byte,1})!=Error::none);
  CHECK(fake::media==before && fake::changes()==changes);
  CHECK(fake::has_seal() && fake::entries("ot_pair")==4*(pairing_tuples+1));
  CHECK(fake::entries(kRoster)==roster_entries && fake::entries(kCatalog)==catalog_entries);
  nvs_stats_t stats{};
  CHECK(nvs_get_stats(kPartition,&stats)==ESP_OK &&
        stats.used_entries==expected_used_entries);
  CHECK(stats.total_entries==Storage::kTotalEntries && stats.namespace_count==3);
  CHECK(fake::mounts==1 && fake::deinits==0);
 }
 CHECK(fake::deinits==1 && !fake::mounted);
 const auto before=fake::media;
 {
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready());
  Storage pairing; CHECK(pairing.ready());
  CHECK(fake::mounts==2);
  const auto measured=target::pairing_nvs_entry_usage();
  CHECK(measured && measured->used_entries==expected_used_entries &&
        measured->total_entries==Storage::kTotalEntries &&
        measured->free_entries==Storage::kTotalEntries-expected_used_entries);
  PacketView stale(pairing,Store::packet_data_tx,*claims.front());
  PacketView foreign(pairing,Store::packet_ack_rx,*claims.back());
  CHECK(fake::read_packet(stale)[0]==1 && fake::read_packet(foreign)[0]==32);
  const auto renewed=pairing.claim_packets(owner(1),2);
  CHECK(renewed);
  PacketView current(pairing,Store::packet_data_tx,*renewed);
  check_inaccessible(stale);
  check_blank(current);
  for(const auto store:kLanes) {
   PacketView lane(pairing,store,*renewed);
   for(unsigned bank=0;bank<target::pairing_key::kSlots;++bank) fake::put_packet(lane,0x1f,bank);
  }
  CHECK(fake::read_packet(foreign)[0]==32);
  CHECK(fake::entries("ot_pair")==4*(pairing_tuples+1));
  for(const auto& entry:before)
   if(entry.first.first!=Storage::kNamespace) CHECK(fake::media.at(entry.first)==entry.second);
  for(std::size_t i=0;i<roster_keys.size();++i) {
   RosterBytes readback{};
   std::size_t size=0;
   roster_blob.fill(static_cast<std::uint8_t>(0x40+i));
   CHECK(roster.read_blob(kPartition,kRoster,roster_keys[i],readback.data(),readback.size(),size)==GroupError::none);
   CHECK(size==roster_blob.size() && readback==roster_blob);
  }
  CatalogBytes readback{};
  std::size_t size=0;
  CHECK(catalog.read_blob(kPartition,kCatalog,"catalog",readback.data(),readback.size(),size)==GroupError::none);
  CHECK(size==catalog_blob.size() && readback==catalog_blob);
 }
 CHECK(fake::deinits==2 && !fake::mounted);

 // A pairing scope overrun is refused even with room under the aggregate limit.
 fake::seed("g00000020nbd2s1");
 const auto retained=fake::media;
 const auto changes=fake::changes();
 {
  GroupStore roster(GroupStore::Store::roster);
  CHECK(!roster.ready());
  Storage pairing;
  CHECK(!pairing.ready());
  CHECK(fake::media==retained && fake::changes()==changes);
 }
 CHECK(!fake::mounted && fake::handles.empty());
}

void native_budget_boundary() {
 fake::reset();
 fake::seed(kSeal);
 fake::media.at({"ot_pair",kSeal}).value=fake::seal_bytes();
 RosterBytes journal{};
 fake::seed("g0",journal.size(),kRoster);
 fake::partition_extra_entries=kNativeLimit-1-fake::native_entries();
 const auto before=fake::media;
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(fake::native_entries()==kNativeLimit-1);
  Storage pairing; CHECK(pairing.ready());
  const auto measured=target::pairing_nvs_entry_usage();
  CHECK(measured && measured->used_entries==kNativeLimit-1 &&
        measured->total_entries==Storage::kTotalEntries &&
        measured->free_entries==Storage::kTotalEntries-kNativeLimit+1);
  CHECK(roster.write_blob(kPartition,kRoster,"g1",journal.data(),journal.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)!=GroupError::none);
  CHECK(fake::media==before && fake::changes()==0 && fake::namespace_creations==0);
 }
 ++fake::partition_extra_entries;
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(!roster.ready());
  Storage pairing; CHECK(!pairing.ready());
  CHECK(fake::native_entries()==kNativeLimit);
  CHECK(fake::media==before && fake::changes()==0 && fake::namespace_creations==0);
 }
 fake::partition_extra_entries=0;
 fake::available_entries=3;
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(roster.write_blob(kPartition,kRoster,"g0",journal.data(),journal.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)!=GroupError::none);
  CHECK(fake::media==before && fake::changes()==0 && fake::namespace_creations==0);
 }
}

void growth_includes_seal_and_namespace() {
 fake::reset();
 fake::seed("g00000000nbd0s0");
 const auto old=fake::media;
 constexpr std::size_t modeled_tuple_entries=5;
 fake::partition_extra_entries=kNativeLimit-2*modeled_tuple_entries-fake::native_entries();
 {
  Storage s; CHECK(s.ready());
  const std::uint8_t byte=0;
  CHECK(s.external(Store::f5_state).write_slot(Domain::protocol_state,0,0,{&byte,1})!=Error::none);
  CHECK(fake::media==old && fake::changes()==0 && fake::namespace_creations==0);
 }
 --fake::partition_extra_entries;
 {
  Storage s; CHECK(s.ready());
  fake::put(s.external(Store::f5_state),0x4f);
  CHECK(fake::has_seal() && fake::native_entries()<kNativeLimit);
  for(const auto& entry:old) CHECK(fake::media.at(entry.first)==entry.second);
 }
 fake::reset();
 fake::seed(kSeal);
 fake::media.at({"ot_pair",kSeal}).value=fake::seal_bytes();
 RosterBytes blob{};
 const auto charge=3+(blob.size()+31)/32;
 fake::partition_extra_entries=kNativeLimit-charge-1-fake::native_entries();
 const auto sealed=fake::media;
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)!=GroupError::none);
  CHECK(fake::media==sealed && fake::changes()==0 && fake::namespace_creations==0);
 }
 --fake::partition_extra_entries;
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(fake::namespace_creations==1 && fake::native_entries()==kNativeLimit-1);
 }
}

void seed_claim(unsigned physical_slot,std::uint8_t peer,std::uint8_t state=2) {
 const auto key=f5_tuple_key(physical_slot,18,0,0);
 fake::seed(key);
 auto& bytes=fake::media.at({"ot_pair",key}).value;
 std::fill(bytes.begin(),bytes.end(),0);
 std::memcpy(bytes.data(),"OTP1",4);
 bytes[4]=state;
 bytes[5]=static_cast<std::uint8_t>(physical_slot);
 bytes[15]=1; // logical generation
 bytes[16]=peer;
}
enum class SealCut { none, rejected_set, applied_set, rejected_commit, applied_commit, readback_error, readback_mismatch };

void seal_legacy_partition(SealCut cut) {
 fake::reset();
 CHECK(fake::media.empty());
 fill_legacy_slot(1);
 fill_legacy_slot(2);
 std::optional<Storage::PacketClaim> claim;
 {
  Storage s; CHECK(s.ready());
  auto* archived=s.archive_storage(32); CHECK(archived);
  fake::put(*archived,0x4f);
  fake::put(s.external(Store::completion),0x6f);
  fake::put(s.external(Store::f5_state),0x3f);
  fake::put(s.external(Store::f5_state_tail),0x1f);
  claim=s.claim_packets(owner(1),34,1); CHECK(claim);
  PacketView lane(s,Store::packet_data_tx,*claim);
  fake::put_packet(lane,0x37);
  const auto retired=s.claim_packets(owner(2),1);
  CHECK(retired && s.retire_packets(*retired));
 }
 // Historical media had the identical rows without the schema seal.
 CHECK(fake::has_seal());
 CHECK(fake::media.erase({"ot_pair",kSeal})==1);
 seed_claim(4,3,1); // interrupted preparing claim
 fake::seed("g0",RosterBytes{}.size(),kRoster);
 fake::media.at({kRoster,"g0"}).value[0]=0x42;
 const auto legacy=fake::media;
 const auto before=fake::changes();
 RosterBytes blob{};
 blob.fill(0x24);
 {
  // First access is a group owner. No pairing mount is required to audit and
  // seal existing pairing claims and epoch journals before the group write.
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready());
  CHECK(fake::media==legacy && fake::changes()==before);
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::none);
  CHECK(fake::media==legacy && fake::changes()==before);
  fake::fail_seal_set=cut==SealCut::rejected_set || cut==SealCut::applied_set;
  fake::persist_failed_seal_set=cut==SealCut::applied_set;
  if(cut==SealCut::rejected_commit || cut==SealCut::applied_commit) fake::fail_at_commit=fake::commits+1;
  fake::discard_failed_commit=cut==SealCut::rejected_commit;
  fake::fail_seal_readback=cut==SealCut::readback_error;
  fake::corrupt_seal_readback=cut==SealCut::readback_mismatch;
  CHECK((roster.commit(kPartition,kRoster)==GroupError::none)==(cut==SealCut::none));
  if(cut!=SealCut::none) {
   // A second owner cannot proceed while the shared seal is uncertain.
   const auto changes=fake::changes();
   CatalogBytes foreign{};
   if(catalog.write_blob(kPartition,kCatalog,"catalog",foreign.data(),foreign.size())==GroupError::none)
    CHECK(catalog.commit(kPartition,kCatalog)!=GroupError::none);
   CHECK(fake::changes()==changes && !fake::media.count({kCatalog,"catalog"}));
  }
  for(const auto& entry:legacy) CHECK(fake::media.at(entry.first)==entry.second);
  CHECK(fake::media.count({kRoster,"g1"})==(cut==SealCut::none?1U:0U));
  const bool persisted=cut!=SealCut::rejected_set && cut!=SealCut::rejected_commit;
  CHECK(fake::has_seal()==persisted);
 }
 fake::fail_seal_set=fake::fail_seal_readback=fake::corrupt_seal_readback=false;
 fake::fail_at_commit=0;
 const auto retained=fake::media;
 const auto changes=fake::changes();
 {
  Storage s; CHECK(s.ready());
  CHECK(fake::media==retained && fake::changes()==changes);
  CHECK(!s.f5_packet_footprint_absent());
  CHECK(!s.claim_packets(owner(1),34));
  PacketView lane(s,Store::packet_data_tx,*claim);
  CHECK(fake::read_packet(lane)[0]==0x37);
  CHECK(fake::read(s.external(Store::f5_state))[0]==0x3f);
  CHECK(fake::read(s.external(Store::f5_state_tail))[0]==0x1f);
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none && fake::has_seal());
  for(const auto& entry:legacy) CHECK(fake::media.at(entry.first)==entry.second);
 }
}

void interrupted_namespace_creation(const char* space,bool persisted) {
 fake::reset();
 RosterBytes blob{};
 {
  GroupStore roster(GroupStore::Store::roster);
  CHECK(roster.ready() && fake::namespaces.empty() && fake::changes()==0);
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  fake::fail_namespace=space;
  fake::persist_failed_namespace=persisted;
  CHECK(roster.commit(kPartition,kRoster)!=GroupError::none);
  CHECK(fake::namespaces.count(space)==(persisted?1U:0U));
  CHECK(!fake::media.count({kRoster,"g0"}));
  CHECK(fake::has_seal()==(std::strcmp(space,kRoster)==0));
 }
 fake::fail_namespace.clear();
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(fake::has_seal() && fake::media.size()==2);
 }
}

void verify_inventory_refused() {
 const auto before=fake::media;
 const auto changes=fake::changes();
 const auto namespaces=fake::namespaces;
 GroupStore roster(GroupStore::Store::roster); CHECK(!roster.ready());
 Storage pairing; CHECK(!pairing.ready());
 CHECK(fake::media==before && fake::changes()==changes && fake::namespaces==namespaces);
}


void refuse_unknown_seal_or_legacy_extra() {
 fake::refused(kSeal);
 fake::refused(kSeal,63);
 for(const auto lane:{13U,19U}) {
  for(const auto domain:{0U,1U,2U,4U}) {
   fake::reset();
   // Current schema permits the retained F5 journal on these domains, but
   // every packet-lane bank outside d3 must trigger read-only refusal.
   fake::seed("f000000000cd2s0");
   fake::seed(f5_tuple_key(1,lane,domain,0));
   verify_inventory_refused();
  }
 }
 fake::reset();
 fake::seed(kSeal);
 auto& corrupted=fake::media.at({"ot_pair",kSeal}).value;
 corrupted=fake::seal_bytes();
 corrupted.back()=1;
 verify_inventory_refused();

 fake::reset();
 fake::seed(f5_tuple_key(1,19,kLaneDomainNumber,0)); // no claim
 verify_inventory_refused();

 fake::reset();
 seed_claim(1,42);
 seed_claim(2,42); // same owner cannot hold two slots
 verify_inventory_refused();

 fake::reset();
 seed_claim(1,42);
 fake::seed(f5_tuple_key(1,13,kLaneDomainNumber,0)); // legacy incompatible with ready
 verify_inventory_refused();

 fake::reset();
 fake::seed(kSeal);
 fake::media.at({"ot_pair",kSeal}).value=fake::seal_bytes();
 Storage clean; CHECK(clean.ready() && clean.f5_packet_footprint_absent());
 CHECK(fake::media.size()==1 && fake::changes()==0);
}


// I-158: a roster record written before roster format 2 (OTR1, smaller) still
// opens and reads, so the roster owner can expand it; the next write uses the
// current size, and any other size is still refused.
void legacy_roster_record_admitted() {
 using Durable=opentrail::identity::roster::DurableGroupRoster;
 fake::reset();
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  RosterBytes blob{};
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none && fake::has_seal());
 }
 fake::media.at({kRoster,"g0"}).value.assign(Durable::kLegacyStorageRecordBytes,0x5a);
 {
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  Storage pairing; CHECK(pairing.ready());
  RosterBytes readback{};
  std::size_t size=0;
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::none);
  CHECK(size==Durable::kLegacyStorageRecordBytes && readback[0]==0x5a && readback[size-1]==0x5a);
  RosterBytes current{};
  current.fill(0x21);
  CHECK(roster.write_blob(kPartition,kRoster,"g0",current.data(),current.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(fake::media.at({kRoster,"g0"}).value.size()==current.size());
 }
 fake::media.at({kRoster,"g0"}).value.assign(Durable::kLegacyStorageRecordBytes+1,0x5a);
 verify_inventory_refused();
}

// I-160 (bench 2026-12-16): Clear freed no message records on either board
// ("group records freed histories=0 number=0"): the board's group store
// refused every erase but a roster record. Here the board's own stores hold a
// sender-number record and a receive history, made as the messenger makes
// them, and Clear's two forgets free both; the other group stores still
// refuse erase.
void clear_frees_message_records_in_the_board_stores() {
 namespace d=opentrail::delivery;
 fake::reset();
 GroupStore numbers(GroupStore::Store::numbers), receive(GroupStore::Store::receive);
 CHECK(numbers.ready() && receive.ready());
 opentrail::identity::roster::GroupName group{};
 group.group_id=0x1122334455667788ULL;
 group.admin.fill(0x31);
 opentrail::identity::roster::Fingerprint local{};
 local.fill(0x41);
 d::GroupMemberId sender{};
 sender.fill(0x51);
 {
  d::GroupMessageNumbers own(numbers,group,local);
  CHECK(own.initialize()==d::GroupMessageNumberError::none);
  d::GroupReceiveState history(receive,group,local,sender);
  CHECK(history.initialize()==d::GroupReceiveStateError::none);
 }
 const opentrail::identity::roster::GroupName live[]={group};
 std::size_t free_numbers=0,missing=0,free_histories=0,needed=0;
 CHECK(d::GroupMessageNumbers::census(numbers,local,live,1,free_numbers,missing)==d::GroupMessageNumberError::none);
 CHECK(d::GroupReceiveState::census(receive,local,live,1,free_histories,needed)==d::GroupReceiveStateError::none);
 CHECK(missing==0 && free_numbers+1==d::GroupMessageNumbers::kRecords);
 CHECK(free_histories+1==d::GroupReceiveState::kRetainedSenders);
 // Clear, as BoardGroupMessagesRuntime::forget_records calls them.
 CHECK(d::GroupReceiveState::forget(receive,local,group)==d::GroupReceiveStateError::none);
 CHECK(d::GroupMessageNumbers::forget(numbers,local,group)==d::GroupMessageNumberError::none);
 CHECK(d::GroupMessageNumbers::census(numbers,local,live,1,free_numbers,missing)==d::GroupMessageNumberError::none);
 CHECK(d::GroupReceiveState::census(receive,local,live,1,free_histories,needed)==d::GroupReceiveStateError::none);
 CHECK(missing==1 && free_numbers==d::GroupMessageNumbers::kRecords);
 CHECK(free_histories==d::GroupReceiveState::kRetainedSenders);
 // A repeat finds nothing and is not an error.
 CHECK(d::GroupReceiveState::forget(receive,local,group)==d::GroupReceiveStateError::none);
 CHECK(d::GroupMessageNumbers::forget(numbers,local,group)==d::GroupMessageNumberError::none);
 // The freed places take new records.
 {
  d::GroupMessageNumbers again(numbers,group,local);
  CHECK(again.initialize()==d::GroupMessageNumberError::none);
 }
 // Keys, lanes, the catalog and the pair stores still refuse erase.
 for(const auto store:{GroupStore::Store::catalog,GroupStore::Store::qr_pair_keys,GroupStore::Store::qr_lanes,
                       GroupStore::Store::join,GroupStore::Store::qr_receipts}) {
  GroupStore other(store); CHECK(other.ready());
  CHECK(other.erase_key(kPartition,"ot_group_idx","catalog")==GroupError::invalid_argument);
 }
}

// OT-0712: going back to a build without direct messages. Every area is filled
// as a build with them would; this build mounts it, its groups keep working,
// and a forgotten group takes its records along.
void going_back_with_direct_message_records() {
 namespace d=opentrail::delivery;
 constexpr std::array<GroupStore::Store,3> stores{GroupStore::Store::direct_inbox,GroupStore::Store::direct_outbox,
                                                  GroupStore::Store::direct_state};
 const auto fill=[&] {
  fake::reset();
  { Storage first; CHECK(first.ready()); fake::put(first.external(Store::journal),0x1f); }
  for(const auto* area:d::kServerDirectAreas)
   for(std::size_t i=0;i<area->records;++i) {
    d::ServerDirectKey key{};
    d::server_direct_key(*area,i,key);
    fake::seed(key,area->record_bytes,area->name);
    // Group 7 and group 8 in turn; the last state record is the board's own.
    const bool own=area==&d::kServerDirectState && i+1==area->records;
    d::server_direct_seal(*area,1,own ? 0 : 7+i%2,fake::media.at({area->name,key}).value.data());
   }
 };
 fill();
 {
  const auto before=fake::media;
  const auto changes=fake::changes();
  Storage pairing; CHECK(pairing.ready());
  CHECK(fake::media==before && fake::changes()==changes);
  // Groups and chats are written as before.
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  RosterBytes blob{};
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  target::DirectNvsStorage chats; CHECK(chats.ready());
  for(std::size_t i=0;i<stores.size();++i) {
   const auto& area=*d::kServerDirectAreas[i];
   GroupStore store(stores[i]); CHECK(store.ready());
   CHECK(d::forget_server_direct(store,area,7));
   std::size_t left=0;
   for(const auto& entry:fake::media) if(entry.first.first==area.name) ++left;
   CHECK(left==(area.records+1)/2);  // the board's own record stays
   for(std::size_t r=1;r<area.records;r+=2) {
    d::ServerDirectKey key{}; d::server_direct_key(area,r,key);
    CHECK(fake::media.at({area.name,key}).value==before.at({area.name,key}).value);
   }
  }
  d::ServerDirectKey own{}; d::server_direct_key(d::kServerDirectState,20,own);
  CHECK(fake::media.count({d::kServerDirectState.name,own})==1);
 }
 CHECK(fake::handles.empty());
 // And after a restart, back on either build.
 { Storage pairing; CHECK(pairing.ready()); }
 // Without such records nothing is made here.
 fake::reset();
 {
  Storage pairing; CHECK(pairing.ready());
  const auto spaces=fake::namespaces;
  for(std::size_t i=0;i<stores.size();++i) {
   GroupStore store(stores[i]); CHECK(store.ready());
   CHECK(d::forget_server_direct(store,*d::kServerDirectAreas[i],7));
  }
  CHECK(fake::namespaces==spaces && fake::media.empty());
 }
 // An erase that fails is reported and can be repeated after a restart.
 fill();
 {
  Storage pairing; CHECK(pairing.ready());
  GroupStore store(GroupStore::Store::direct_inbox); CHECK(store.ready());
  fake::fail_at_commit=fake::commits+3;
  CHECK(!d::forget_server_direct(store,d::kServerDirectInbox,7));
 }
 fake::fail_at_commit=0;
 {
  Storage pairing; CHECK(pairing.ready());
  GroupStore store(GroupStore::Store::direct_inbox); CHECK(store.ready());
  CHECK(d::forget_server_direct(store,d::kServerDirectInbox,7));
 }
 // Exact keys and sizes only.
 for(const auto* area:d::kServerDirectAreas) {
  d::ServerDirectKey key{}, past{};
  d::server_direct_key(*area,0,key);
  d::server_direct_key(*area,area->records,past);
  fake::refused(past,area->record_bytes,area->name);
  fake::refused(key,area->record_bytes+1,area->name);
  fake::refused(key,area->record_bytes-1,area->name);
  fake::refused("x00",area->record_bytes,area->name);
 }
}

void direct_scope_budget() {
    using Direct = target::DirectNvsStorage;
    namespace budget = target::board_storage_budget;
    using Namespace = Storage::Namespace;
    static_assert(Direct::kCatalogBytes == opentrail::companion::DirectConversationOwner::kCatalogBytes);
    static_assert(Direct::kScopeCount == opentrail::companion::DirectConversationOwner::kConversations);
    fake::reset();
    const std::uint8_t byte = 0x7e;
    const auto write = [&byte](Direct::Scope& scope, std::uint64_t generation, unsigned index) {
        const auto store = static_cast<Namespace>(index / 10);
        const auto domain = static_cast<Domain>(index % 10 / 2);
        const auto slot = index % 2;
        CHECK(scope.write(generation, store, domain, slot, 0, {&byte, 1}) == Error::none);
        return scope.sync(generation, store, domain, slot);
    };

    {
        Direct direct;
        CHECK(direct.ready() && direct.scope(8) == nullptr);
        for (unsigned i = 0; i < budget::kDirectConversations; ++i) {
            auto& scope = *direct.scope(i);
            for (unsigned fixed = 0; fixed < budget::kD112FixedTuples; ++fixed)
                CHECK(write(scope, 0, fixed) == Error::none);
            const auto before = fake::changes();
            CHECK(write(scope, 0, budget::kD112FixedTuples) == Error::io_failure && fake::changes() == before);
            for (const auto store : {Store::f5_state, Store::f5_state_tail})
                for (unsigned d = 0; d < 5; ++d)
                    for (unsigned slot = 0; slot < 2; ++slot)
                        fake::put(scope.external(store), static_cast<std::uint8_t>(i + 1),
                                  static_cast<Domain>(d), slot);

            CHECK(!scope.archive_storage(0) && !scope.archive_storage(33));
            CHECK(scope.external(Store::identity).erase_slot(Domain::configuration, 0) == Error::invalid_argument);
            CHECK(scope.external(Store::packet_data_tx).erase_slot(kLaneDomain, 0) == Error::invalid_argument);
        }
        for (unsigned physical = 0; physical < budget::kPairingAttemptSlots; ++physical) {
            auto& scope = *direct.scope(physical % budget::kDirectConversations);
            const auto generation = 1 + physical / budget::kDirectConversations;
            auto* archive = scope.archive_storage(generation);
            CHECK(archive);
            fake::put(*archive, 0x31);
            for (unsigned i = 0; i < budget::kD112TuplesPerAttempt - 1; ++i)
                CHECK(write(scope, generation, i) == Error::none);
            const auto before = fake::changes();
            CHECK(write(scope, generation, budget::kD112TuplesPerAttempt - 1) == Error::io_failure);
            CHECK(fake::changes() == before);
        }
        auto& scope = *direct.scope(0);
        const auto before = fake::changes();
        CHECK(scope.write(5, Namespace::boot, Domain::configuration, 0, 0, {&byte, 1}) == Error::io_failure);
        CHECK(fake::changes() == before);
        std::array<std::uint8_t, Direct::kCatalogBytes> catalog{};
        catalog[0] = byte;
        CHECK(direct.write_blob(kPartition, Direct::kNamespace, Direct::kCatalogKey,
                                catalog.data(), catalog.size()) == Direct::KvError::none);
        CHECK(direct.commit(kPartition, Direct::kNamespace) == Direct::KvError::none);
        CHECK(fake::entries(Direct::kNamespace) + 1 == budget::kDirectEntries);
    }
    {
        Direct direct;
        CHECK(direct.ready());
        for (unsigned slot = 0; slot < budget::kDirectConversations; ++slot) {
            auto& scope = *direct.scope(slot);
            CHECK(fake::read(scope.external(Store::f5_state_tail))[0] == slot + 1);
            CHECK(fake::read(*scope.archive_storage(1))[0] == 0x31);
        }
        CHECK(!direct.clear_scope(8));
        CHECK(direct.clear_scope(0) && direct.clear_scope(0));
        CHECK(fake::read(direct.scope(0)->external(Store::f5_state_tail))[0] == 0xff);
        CHECK(fake::read(direct.scope(1)->external(Store::f5_state_tail))[0] == 2);
        CHECK(fake::read(*direct.scope(0)->archive_storage(1))[0] == 0xff);
        CHECK(fake::read(*direct.scope(1)->archive_storage(1))[0] == 0x31);
        CHECK(write(*direct.scope(1), 5, 0) == Error::none);
    }
}

void reject_direct_media_and_mutation_growth() {
    using Direct = target::DirectNvsStorage;
    const auto space = Direct::kNamespace;
    fake::refused("d800000000", 64, space);
    fake::refused("d000000000", 65, space);
    fake::refused("catalog", Direct::kCatalogBytes - 1, space);
    for (const char* conflict : {"d101010001", "d002010001"}) {
        fake::reset();
        fake::seed("d001010000", 64, space);
        fake::seed(conflict, 64, space);
        const auto before = fake::media;
        Direct direct;
        CHECK(!direct.ready() && fake::media == before && fake::changes() == 0);
    }
    fake::reset();
    {
        Storage legacy;
        Direct direct;
        CHECK(legacy.ready() && direct.ready());
        auto& retained = direct.scope(7)->external(Store::f5_state);
        const std::uint8_t value = 0x3f;
        fake::put(retained, 0x7f);
        const auto media = fake::media;
        const auto before = fake::changes();
        fake::partition_extra_entries = kNativeLimit - fake::native_entries() - 5;
        CHECK(retained.write_slot(Domain::protocol_state, 1, 0, {&value, 1}) == Error::none);
        CHECK(retained.sync_slot(Domain::protocol_state, 1) == Error::io_failure);
        CHECK(fake::media == media && fake::changes() == before);
        fake::available_entries = 4;
        CHECK(retained.write_slot(Domain::protocol_state, 0, 0, {&value, 1}) == Error::none);
        CHECK(retained.sync_slot(Domain::protocol_state, 0) == Error::io_failure);
        CHECK(fake::media == media && fake::changes() == before);
        fake::available_entries.reset();
        CHECK(retained.write_slot(Domain::protocol_state, 0, 0, {&value, 1}) == Error::none);
        CHECK(retained.sync_slot(Domain::protocol_state, 0) == Error::none);
        CHECK(fake::read(retained)[0] == value);
    }
}

// I-321 (bench 2026-12-11): the board pair's own questions. Chats (F9) claim
// packet lanes in the same inventory under their own owners; those claims,
// live or retired, are not board-pair history and never refuse another
// owner's first seed. The board pair's F5 state, a legacy lane or a record of
// its own owner do. The global question still counts every record.
// I-418 (bench 2026-12-17 PM): each pairing attempt made about 200 budget
// checks, each a full scan of the pairing namespace (about 11.7 ms). The
// namespace's count is now kept in RAM: one scan sets it, every own mutation
// (seal, slot write, slot erase, packet record, lane erase) moves it by the
// partition's change around that call. Each attempt's end compares it with a
// fresh scan; a difference closes the storage. After a restart it scans again.
void pairing_entries_are_kept_in_ram() {
 fake::reset();
 {
  Storage s; CHECK(s.ready());
  const auto start=fake::scans;
  unsigned audits=0;
  // After each kind of mutation the kept count matches a fresh scan.
  const auto audit=[&] { ++audits; CHECK(s.audit_entries()); };
  // The seal and a slot write (set), then a slot erase.
  CHECK(!fake::has_seal());
  fake::put(s.external(Store::f5_state),0x3f);
  CHECK(fake::has_seal());
  audit();
  fake::put(s.external(Store::completion),0x2f,Domain::protocol_state,1);
  audit();
  CHECK(s.external(Store::completion).erase_slot(Domain::protocol_state,1)==Error::none);
  CHECK(s.external(Store::completion).sync_slot(Domain::protocol_state,1)==Error::none);
  audit();
  // Packet records, a lane write, a retirement, and a newer claim of the same
  // owner, which erases the leftover lane key (lane erase).
  const auto claim=s.claim_packets(owner(7),1);
  CHECK(claim);
  audit();
  PacketView lane(s,Store::packet_data_tx,*claim);
  fake::put_packet(lane,0x5f);
  CHECK(s.retire_packets(*claim));
  audit();
  const auto erases_before=fake::erases;
  const auto again=s.claim_packets(owner(7),2);
  CHECK(again && fake::erases>erases_before);
  audit();
  PacketView fresh(s,Store::packet_data_tx,*again);
  check_blank(fresh);
  for(unsigned i=0;i<6;++i) fake::put(s.external(Store::f5_state),static_cast<std::uint8_t>(0x1f>>(i/2)),
                                       Domain::protocol_state,i%2);
  audit();
  // Besides the audits, one scan set the count for all of it (each write used
  // to scan two to four times).
  CHECK(fake::scans-start-audits<=1);
  CHECK(Storage::entry_scans()>0);
  // The kept count matches a fresh scan, and goes on matching.
  const auto before_audit=fake::scans;
  CHECK(s.audit_entries() && fake::scans==before_audit+1);
  fake::put(s.external(Store::f5_state_tail),0x0f);
  CHECK(s.audit_entries());
  // Another namespace written in the middle of a pairing write (no writer
  // can do that under the storage lock; simulated here): the kept count
  // drifts, the audit says so, drops it and the next check scans again. The
  // storage stays open and the pairing data is untouched.
  using Direct=target::DirectNvsStorage;
  Direct direct; CHECK(direct.ready());
  std::array<std::uint8_t,Direct::kCatalogBytes> catalog{};
  CHECK(direct.write_blob(kPartition,Direct::kNamespace,Direct::kCatalogKey,catalog.data(),catalog.size())==
        Direct::KvError::none);
  CHECK(direct.commit(kPartition,Direct::kNamespace)==Direct::KvError::none);
  CHECK(s.audit_entries());
  fake::during_set=[] { fake::seed("zz",64,Direct::kNamespace); };
  fake::put(s.external(Store::f5_state_tail),0x07);
  CHECK(!fake::during_set);
  CHECK(!s.audit_entries() && s.ready());
  const auto rescans=fake::scans;
  fake::put(s.external(Store::f5_state_tail),0x03);
  CHECK(fake::scans==rescans+1 && s.audit_entries());
  CHECK(fake::read(s.external(Store::f5_state_tail))[0]==0x03);
 }
 // After a restart nothing is kept: the first check scans again.
 fake::reset();
 {
  Storage s; CHECK(s.ready());
  fake::put(s.external(Store::f5_state),0x3f);
  CHECK(s.audit_entries());
 }
 {
  const auto start=fake::scans;
  Storage s; CHECK(s.ready());
  fake::put(s.external(Store::f5_state),0x1f);
  CHECK(fake::scans-start>=1 && s.audit_entries());
 }
}

void board_pair_questions_ignore_chat_claims() {
 fake::reset();
 const auto pair=owner(0x7a);
 {
  Storage s; CHECK(s.ready());
  CHECK(s.board_pair_history_absent() && s.board_pair_seed_allowed(pair));
  const auto chat=s.claim_packets(owner(1),1); CHECK(chat);
  PacketView lane(s,Store::packet_data_tx,*chat); fake::put_packet(lane,0x21);
  const auto other=s.claim_packets(owner(2),3); CHECK(other);
  CHECK(s.retire_packets(*other));
  CHECK(!s.f5_packet_footprint_absent());
  CHECK(s.board_pair_history_absent());
  CHECK(s.board_pair_seed_allowed(pair));
  CHECK(!s.board_pair_seed_allowed(owner(1)) && !s.board_pair_seed_allowed(owner(2)));
  CHECK(!s.board_pair_seed_allowed(PacketOwner{}));
 }
 {
  // After a restart the inventory is read back: the same answers.
  Storage s; CHECK(s.ready());
  CHECK(!s.f5_packet_footprint_absent() && s.board_pair_history_absent() && s.board_pair_seed_allowed(pair));
  // The board pair's own record refuses its seed (no rewind of its allocation).
  const auto own=s.claim_packets(pair,2); CHECK(own);
  CHECK(!s.board_pair_seed_allowed(pair) && s.board_pair_history_absent());
  CHECK(s.retire_packets(*own) && !s.board_pair_seed_allowed(pair));
 }
 {
  // Board-pair F5 state (or its tail) is history.
  fake::reset();
  Storage s; CHECK(s.ready());
  fake::put(s.external(Store::f5_state),0x3f);
  CHECK(!s.board_pair_history_absent() && s.board_pair_seed_allowed(pair));
 }
 {
  fake::reset();
  Storage s; CHECK(s.ready());
  fake::put(s.external(Store::f5_state_tail),0x1f);
  CHECK(!s.board_pair_history_absent());
 }
 {
  // A legacy lane (written before packet claims) is board-pair history and
  // refuses every first seed.
  fake::reset();
  fill_legacy_slot(1);
  Storage s; CHECK(s.ready());
  CHECK(!s.board_pair_history_absent() && !s.board_pair_seed_allowed(pair));
 }
}

#if defined(OPENTRAIL_HOST_F5_NVS_FIXTURE)
#define main opentrail_host_f5_nvs_fixture_main
#endif
int main(int argc,char** argv) {
 if(argc==2 && std::strcmp(argv[1],"--reset-before-register")==0) {
  fake::reset();
  Storage pairing; CHECK(pairing.ready());
  GroupStore catalog(GroupStore::Store::catalog); CHECK(catalog.ready());
  fake::fail_deinit=true;
  target::DirectNvsStorage direct;
  CHECK(direct.ready());
  CHECK(!target::retire_pairing_storage_for_reset());
  CHECK(!direct.ready());
  CHECK(fake::handles.empty() && !pairing.ready() && !catalog.ready());
  Storage refused; CHECK(!refused.ready() && fake::mounts==1);
  std::puts("PASS unresolved deinit after reset before pairing registration");
  return 0;
 }
 CHECK(argc==1);
 unsigned groups=0;
 // Fixed F5 journal and D-112 tuple names survive format sealing.
 CHECK(static_cast<unsigned>(Store::completion)==11);
 CHECK(static_cast<unsigned>(Store::f5_state)==12 && static_cast<unsigned>(Store::f5_state_tail)==17);
 ++groups;
 // Telemetry uses a validated measurement from the existing storage budget
 // check. Partition stats include the ot_pair namespace entry. Re-reading
 // does not mount NVS or refresh the source timestamp.
 {
  CHECK(!target::pairing_nvs_entry_usage());
  fake::reset(); fake::partition_extra_entries=12; fake::time=2'345'000;
  Storage s; CHECK(s.ready());
  const auto measured=target::pairing_nvs_entry_usage();
  CHECK(measured && measured->used_entries==13 && measured->total_entries==Storage::kTotalEntries);
  CHECK(measured->free_entries==Storage::kTotalEntries-13 && measured->observed_at_ms==2345);
  fake::partition_extra_entries=16; fake::time=2'350'000;
  const auto cached=target::pairing_nvs_entry_usage();
  CHECK(cached && cached->used_entries==13 && cached->observed_at_ms==2345 && fake::time==2'350'000);
  CHECK(s.budget_ok());
  const auto refreshed=target::pairing_nvs_entry_usage();
  CHECK(refreshed && refreshed->used_entries==17 && refreshed->observed_at_ms==2350);
  ++groups;
 }
 {
  fake::reset(); Storage s; CHECK(s.ready()); CHECK(s.f5_packet_footprint_absent());
  fake::put(s.external(Store::completion),0x7f);
  fake::put(s.external(Store::f5_state),0x3f);
  fake::put(s.external(Store::f5_state_tail),0x1f);
  auto* archive=s.archive_storage(32); CHECK(archive); fake::put(*archive,0x0f);
  const auto fixed=fake::media;
  const auto a=s.claim_packets(owner(1),1); const auto b=s.claim_packets(owner(2),1);
  CHECK(a && b);
  for(unsigned n=0;n<kLanes.size();++n) {
   PacketView a_lane(s,kLanes[n],*a), b_lane(s,kLanes[n],*b);
   fake::put_packet(a_lane,static_cast<std::uint8_t>(0x70+n));
   fake::put_packet(b_lane,static_cast<std::uint8_t>(0x30+n));
   CHECK(fake::read_packet(a_lane)[0]==0x70+n && fake::read_packet(b_lane)[0]==0x30+n);
  }
  CHECK(!s.f5_packet_footprint_absent());
  for(const auto& e:fixed) CHECK(fake::media.at(e.first)==e.second);
  CHECK(fake::media.count({"ot_pair","g00000000nbd2s0"})==1);
  CHECK(fake::media.count({"ot_pair","g00000020nbd2s0"})==1);
  CHECK(fake::media.count({"ot_pair","f000000000cd2s0"})==1);
  CHECK(fake::media.count({"ot_pair","f0000000011d2s0"})==1);
  CHECK(fake::media.count({"ot_pair","f0000000116d3s0"})==1);
  CHECK(fake::read(s.external(Store::f5_state))[0]==0x3f);
  CHECK(fake::read(s.external(Store::f5_state_tail))[0]==0x1f);
  ++groups;
 }
 // Invalid generation/owner selection cannot alias a current journal/archive lane.
 {
  fake::reset(); Storage s; CHECK(s.ready()); const auto before=fake::changes();
  CHECK(!s.claim_packets(owner(1),0)); CHECK(!s.claim_packets(owner(0),1));
  CHECK(!s.claim_packets(owner(1),std::uint64_t{1}<<32));
  CHECK(!s.claim_packets(owner(1),32,32)); CHECK(!s.claim_packets(owner(1),34,33));
  CHECK(!s.archive_storage(0) && !s.archive_storage(33));
  const std::uint8_t byte=0;
  auto& denied=s.external(Store::packet_data_tx);
  CHECK(denied.write_slot(Domain::protocol_state,0,0,{&byte,1})!=Error::none);
  CHECK(fake::changes()==before && fake::media.empty());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  const auto claimed=fake::media;
  for(const auto store:{Store::completion,Store::f5_state,Store::f5_state_tail,static_cast<Store>(18)}) {
   PacketView bad(s,store,*claim);
   CHECK(bad.write_slot(Domain::protocol_state,0,0,{&byte,1})!=Error::none);
  }
  CHECK(fake::media==claimed); ++groups;
 }
 // Exact legacy completion/archive and new F5 inventory survives reconstruction unchanged.
 {
  fake::reset(); fake::seed("g00000000nbd0s0"); fake::seed("g00000020nbd4s1");
  fake::seed("f000000000cd0s0"); fake::seed("f0000000011d4s1"); fake::seed("f0000002010d3s1");
  const auto before=fake::media;
  { Storage s; CHECK(s.ready()); CHECK(!s.f5_packet_footprint_absent()); CHECK(fake::media==before && fake::changes()==0); }
  CHECK(fake::media==before && fake::changes()==0); ++groups;
 }
 // D-124: unknown future, noncanonical markers and malformed entries are read-only refusals.
 for(const auto& key:{"f0000000117d0s0","f0000000113d0s0","f0000000112d0s0",
                      "f0000000112d1s0","f0000000112d0s1","g00000000ncd0s0",
                      "f000000000Cd0s0","f000000000bd0s0"}) fake::refused(key);
 fake::refused("g00000000nbd0s0",63); fake::refused("g00000000nbd0s0",64,"future_space");
 fake::refused("g00000000nbd0s0",64,"ot_pair",7); ++groups;
 // Group pair records still belong to a future target slice. Their separate
 // namespace is not admitted alongside the roster and catalog.
 {
  fake::reset(); fake::seed("g00000000nbd0s0");
  fake::seed("p00",606,"ot_group_pair");
  fake::media.at({"ot_group_pair","p00"}).value[0]=0x4f;
  const auto before=fake::media;
  { Storage s; CHECK(!s.ready()); CHECK(fake::media==before && fake::changes()==0); }
  CHECK(fake::media==before && fake::changes()==0);
  fake::refused("p00",606,"group_future");
  ++groups;
 }
 // No implicit erase on an attempted 0-to-1 update; a valid earlier tuple survives.
 {
  fake::reset(); Storage s; CHECK(s.ready());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  PacketView p(s,Store::packet_data_tx,*claim);
  fake::put_packet(p,0x7f); const auto before=fake::media; const auto changes=fake::changes();
  const std::uint8_t byte=0xff;
  CHECK(p.write_slot(kLaneDomain,0,0,{&byte,1})==Error::write_requires_erase);
  CHECK(s.ready() && fake::media==before && fake::changes()==changes && fake::read_packet(p)[0]==0x7f); ++groups;
 }
 // Applied commit failure is uncertain: preserve bytes, poison the owner and forbid later mutation.
 {
  fake::reset(); Storage s; CHECK(s.ready());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  PacketView p(s,Store::packet_data_tx,*claim);
  const std::uint8_t byte=0x7f;
  CHECK(p.write_slot(kLaneDomain,0,0,{&byte,1})==Error::none);
  const auto before=fake::media; fake::fail_commit=true;
  CHECK(p.sync_slot(kLaneDomain,0)==Error::io_failure && !s.ready());
  const auto changes=fake::changes(); CHECK(fake::media==before);
  CHECK(p.erase_slot(kLaneDomain,0)!=Error::none);
  CHECK(fake::changes()==changes && fake::media==before); ++groups;
 }
 // Failed exact readback likewise keeps the applied bytes and admits no authority.
 {
  fake::reset(); Storage s; CHECK(s.ready());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  PacketView p(s,Store::packet_ack_tx,*claim);
  const std::uint8_t byte=0x7f;
  CHECK(p.write_slot(kLaneDomain,0,0,{&byte,1})==Error::none);
  const auto before=fake::media; fake::corrupt_next_read=true;
  CHECK(p.sync_slot(kLaneDomain,0)==Error::io_failure && !s.ready());
  CHECK(fake::media==before); const auto changes=fake::changes();
  CHECK(p.write_slot(kLaneDomain,0,0,{&byte,1})!=Error::none);
  CHECK(fake::changes()==changes && fake::media==before); ++groups;
 }
 // A second tuple cannot steal the first tuple's outstanding commit transaction.
 {
  fake::reset(); Storage s; CHECK(s.ready());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  PacketView a(s,Store::packet_data_tx,*claim), b(s,Store::packet_ack_tx,*claim);
  const std::uint8_t byte=0x7f;
  CHECK(a.write_slot(kLaneDomain,0,0,{&byte,1})==Error::none);
  const auto before=fake::media; const auto changes=fake::changes();
  CHECK(b.write_slot(kLaneDomain,0,0,{&byte,1})==Error::io_failure && !s.ready());
  CHECK(fake::media==before && fake::changes()==changes); ++groups;
 }
 // Ordinary owner retirement invalidates all earlier immutable views without deleting evidence.
 {
  fake::reset(); Storage s; CHECK(s.ready());
  const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
  PacketView view(s,Store::packet_data_rx,*claim);
  auto* p=&view;
  fake::put_packet(*p,0x7f); const auto before=fake::media; const auto changes=fake::changes(); s.retire();
  Bytes out; out.fill(0xa5); const auto expected=out;
  CHECK(!p->read_slot(kLaneDomain,0,{out.data(),out.size()}).read() && out==expected);
  const std::uint8_t byte=0; CHECK(p->write_slot(kLaneDomain,0,0,{&byte,1})!=Error::none);
  CHECK(fake::media==before && fake::changes()==changes); ++groups;
 }
 direct_fixture::reuse_claims_across_rekeys_and_restart(); ++groups;
 direct_fixture::recover_interrupted_block(); ++groups;
 direct_fixture::recover_interrupted_scope_clear(); ++groups;
 repeated_rekey_and_full_pool(); ++groups;
 retained_legacy_with_mixed_owners(); ++groups;
 interrupted_reclaim(false); ++groups;
 interrupted_reclaim(true); ++groups;
 stepped_claim_one_write_per_call(); ++groups;
 board_pair_questions_ignore_chat_claims(); ++groups;
 pairing_entries_are_kept_in_ram(); ++groups;
 // Corrupt inventories may contain records from different versions with the
 // same physical coordinate, but must never hand out a lane or erase one.
 {
  fake::reset();
  {
   Storage s; CHECK(s.ready());
   const auto claim=s.claim_packets(owner(1),1); CHECK(claim);
   CHECK(!s.f5_packet_footprint_absent());  // the durable claim alone blocks reseeding
   PacketView lane(s,Store::packet_data_tx,*claim); fake::put_packet(lane,0x7f);
  }
  fake::seed(f5_tuple_key(1,13,kLaneDomainNumber,0));
  const auto before=fake::media;
  const auto changes=fake::changes();
  { Storage s; CHECK(!s.ready()); CHECK(!s.claim_packets(owner(1),2,1)); }
  CHECK(fake::media==before && fake::changes()==changes);
  ++groups;
 }
 // Discover can admit blank media without creating a namespace or staging a write.
 // Pairing and both group namespaces share the exact mount, with independent handles.
 {
  fake::reset();
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  GroupStore duplicate(GroupStore::Store::roster);
  CHECK(fake::mounts==0 && fake::namespaces.empty());
  CHECK(roster.ready() && catalog.ready() && !duplicate.ready());
  CHECK(fake::mounts==1 && fake::namespaces.empty() && fake::changes()==0);
  RosterBytes roster_blob{};
  RosterBytes readback{};
  roster_blob.fill(0x43);
  std::size_t size=1;
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::not_found && size==0);
  CHECK(roster.write_blob(kPartition,kCatalog,"catalog",roster_blob.data(),roster_blob.size())==GroupError::invalid_argument);
  CHECK(roster.write_blob(kPartition,kRoster,"g4",roster_blob.data(),roster_blob.size())==GroupError::invalid_argument);
  CHECK(roster.write_blob(kPartition,kRoster,"g0",roster_blob.data(),roster_blob.size()-1)==GroupError::invalid_argument);
  CHECK(roster.write_blob(kPartition,kRoster,"g0",roster_blob.data(),roster_blob.size())==GroupError::none);
  CHECK(fake::media.empty() && fake::namespaces.empty() && fake::changes()==0);
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::not_found && size==0);
  CHECK(roster.commit(kPartition,kCatalog)==GroupError::invalid_argument && fake::changes()==0);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::none &&
        size==roster_blob.size() && readback==roster_blob);
  // I-199: only a roster record key is ever erased by a group store.
  CHECK(roster.erase_key(kPartition,kRoster,"g4")==GroupError::invalid_argument);
  CHECK(catalog.erase_key(kPartition,kCatalog,"catalog")==GroupError::invalid_argument);
  CatalogBytes catalog_blob{};
  catalog_blob.fill(0x37);
  CHECK(catalog.write_blob(kPartition,kCatalog,"catalog",catalog_blob.data(),catalog_blob.size())==GroupError::none);
  CHECK(catalog.commit(kPartition,kCatalog)==GroupError::none);
  {
   Storage s; CHECK(s.ready() && target::register_pairing_storage(&s));
   CHECK(!target::register_pairing_storage(&s));
   Storage second; CHECK(!second.ready() && !target::register_pairing_storage(&second));
   CHECK(s.ready() && fake::mounts==1);
   auto& retained=s.external(Store::completion);
   fake::put(retained,0x7f);
   CHECK(fake::read(retained)[0]==0x7f);
  }
  CHECK(fake::mounted && fake::deinits==0);
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::none && readback==roster_blob);
 }
 {
  const auto before=fake::media;
  const auto changes=fake::changes();
  CHECK(!fake::mounted && fake::deinits==1);
  Storage reopened; CHECK(reopened.ready());
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready() && fake::mounts==2);
  CHECK(fake::read(reopened.external(Store::completion))[0]==0x7f);
  CHECK(fake::media==before && fake::changes()==changes);
  ++groups;
 }
 // A key that disappears during a live mount must never look like blank space.
 {
  fake::reset();
  fake::seed("g0",RosterBytes{}.size(),kRoster);
  Storage pairing; CHECK(pairing.ready());
  GroupStore roster(GroupStore::Store::roster); CHECK(roster.ready());
  RosterBytes readback{};
  std::size_t size=0;
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::none);
  fake::media.erase({kRoster,"g0"});
  CHECK(roster.read_blob(kPartition,kRoster,"g0",readback.data(),readback.size(),size)==GroupError::io_failure);
  CHECK(!roster.ready() && pairing.ready() && fake::changes()==0);
  ++groups;
 }
 // I-199 (D-307): Forget erases one roster record (g0 to g3), committed and read
 // back absent. I-160: Clear may erase a sender-number or receive-history record
 // (clear_frees_message_records_in_the_board_stores); no other store erases.
 {
  fake::reset();
  Storage pairing; CHECK(pairing.ready());
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog),
             numbers(GroupStore::Store::numbers), receive(GroupStore::Store::receive);
  CHECK(roster.ready() && catalog.ready() && numbers.ready() && receive.ready());
  RosterBytes blob{};
  blob.fill(0x44);
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(catalog.erase_key(kPartition,kCatalog,"catalog")==GroupError::invalid_argument);
  CHECK(numbers.erase_key(kPartition,"ot_group_rx","g0")==GroupError::invalid_argument);   // another store's place
  CHECK(numbers.erase_key(kPartition,"ot_group_num","g9")==GroupError::invalid_argument);  // not a number key
  CHECK(receive.erase_key(kPartition,"ot_group_rx","g0")==GroupError::invalid_argument);   // not a history key
  CHECK(roster.erase_key(kPartition,kRoster,"g4")==GroupError::invalid_argument);
  CHECK(roster.erase_key(kPartition,kCatalog,"g1")==GroupError::invalid_argument);
  const auto erases=fake::erases;
  CHECK(roster.erase_key(kPartition,kRoster,"g1")==GroupError::none && fake::erases==erases);  // staged only
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none && fake::erases==erases+1);
  CHECK(!fake::media.count({kRoster,"g1"}));
  RosterBytes readback{};
  std::size_t size=1;
  CHECK(roster.read_blob(kPartition,kRoster,"g1",readback.data(),readback.size(),size)==GroupError::not_found);
  // The freed key takes a new record, and the store stays open.
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(roster.read_blob(kPartition,kRoster,"g1",readback.data(),readback.size(),size)==GroupError::none &&
        readback==blob);
  // A key with no record has nothing to forget: the owner closes.
  CHECK(roster.erase_key(kPartition,kRoster,"g2")==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::io_failure && !roster.ready());
  CHECK(fake::media.count({kRoster,"g1"}) && catalog.ready() && pairing.ready());
  ++groups;
 }
 // Reject foreign empty namespaces and malformed records before creating
 // or mutating any namespace, regardless of which owner requests the mount.
 {
  fake::reset();
  fake::namespaces.insert("future_empty");
  GroupStore roster(GroupStore::Store::roster);
  CHECK(!roster.ready() && fake::changes()==0 && fake::media.empty());
  Storage pairing; CHECK(!pairing.ready() && fake::changes()==0);
  fake::refused("g4",RosterBytes{}.size(),kRoster);
  fake::refused("g0",RosterBytes{}.size()+1,kRoster);
  fake::refused("other",CatalogBytes{}.size(),kCatalog);
  fake::refused("catalog",CatalogBytes{}.size(),kCatalog,7);
  ++groups;
 }
 // A possibly applied write closes only its group owner to future authority.
 // Already admitted F5 and the other group namespace remain independent.
 {
  fake::reset();
  Storage pairing; CHECK(pairing.ready());
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready());
  RosterBytes blob{};
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  // Fail the group payload commit after the lazily created seal succeeds.
  fake::fail_at_commit=fake::commits+2;
  CHECK(roster.commit(kPartition,kRoster)==GroupError::io_failure);
  CHECK(!roster.ready() && catalog.ready() && pairing.ready());
  const auto before=fake::media;
  const auto mutations=fake::changes();
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::io_failure);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::io_failure);
  CHECK(fake::changes()==mutations && fake::media==before);
  ++groups;
 }
 combined_partition_budget(); ++groups;
 native_budget_boundary(); ++groups;
 growth_includes_seal_and_namespace(); ++groups;
 for(const auto cut:{SealCut::none,SealCut::rejected_set,SealCut::applied_set,
                     SealCut::rejected_commit,SealCut::applied_commit,SealCut::readback_error,
                     SealCut::readback_mismatch}) {
  seal_legacy_partition(cut);
  ++groups;
 }
 for(const auto space:{Storage::kNamespace,kRoster}) {
  for(const bool persisted:{false,true}) interrupted_namespace_creation(space,persisted);
  ++groups;
 }
 refuse_unknown_seal_or_legacy_extra(); ++groups;
 legacy_roster_record_admitted(); ++groups;
 clear_frees_message_records_in_the_board_stores(); ++groups;
 going_back_with_direct_message_records(); ++groups;
 direct_scope_budget(); ++groups;
 reject_direct_media_and_mutation_growth(); ++groups;
 // F8 member messages: the QR pair lanes, sender numbers and receive
 // histories are admitted at their exact sizes and keys, and written by
 // their own owners.
 {
  constexpr std::size_t lane_bytes=opentrail::persistence::GroupQrPairLanes::kRecordBytes;
  constexpr std::size_t number_bytes=opentrail::delivery::GroupMessageNumbers::kRecordBytes;
  constexpr std::size_t receive_bytes=opentrail::delivery::GroupReceiveState::kStorageRecordBytes;
  fake::reset();
  fake::seed("q000",lane_bytes,"ot_group_lane"); fake::seed("q343",lane_bytes,"ot_group_lane");
  fake::seed("g3",number_bytes,"ot_group_num"); fake::seed("r19",receive_bytes,"ot_group_rx");
  const auto before=fake::media;
  { Storage s; CHECK(s.ready()); CHECK(fake::media==before && fake::changes()==0); }
  fake::refused("q400",lane_bytes,"ot_group_lane");
  fake::refused("q050",lane_bytes,"ot_group_lane");
  fake::refused("q004",lane_bytes,"ot_group_lane");
  fake::refused("q00",lane_bytes,"ot_group_lane");
  fake::refused("q000",lane_bytes+1,"ot_group_lane");
  fake::refused("g8",number_bytes,"ot_group_num");
  fake::refused("g0",number_bytes-1,"ot_group_num");
  fake::refused("r40",receive_bytes,"ot_group_rx");
  fake::refused("r0",receive_bytes,"ot_group_rx");
  fake::refused("r00",receive_bytes,"ot_group_rx",7);
  ++groups;

  fake::reset();
  Storage pairing; CHECK(pairing.ready());
  GroupStore lanes(GroupStore::Store::qr_lanes), numbers(GroupStore::Store::numbers),
             receive(GroupStore::Store::receive);
  CHECK(lanes.ready() && numbers.ready() && receive.ready());
  GroupStore second(GroupStore::Store::qr_lanes); CHECK(!second.ready());
  std::vector<std::uint8_t> lane(lane_bytes,0x11), number(number_bytes,0x22), history(receive_bytes,0x33);
  CHECK(lanes.write_blob(kPartition,"ot_group_lane","q121",lane.data(),lane.size())==GroupError::none);
  CHECK(lanes.commit(kPartition,"ot_group_lane")==GroupError::none);
  CHECK(numbers.write_blob(kPartition,"ot_group_num","g1",number.data(),number.size())==GroupError::none);
  CHECK(numbers.commit(kPartition,"ot_group_num")==GroupError::none);
  CHECK(receive.write_blob(kPartition,"ot_group_rx","r07",history.data(),history.size())==GroupError::none);
  CHECK(receive.commit(kPartition,"ot_group_rx")==GroupError::none);
  std::vector<std::uint8_t> back(lane_bytes); std::size_t got=0;
  CHECK(lanes.read_blob(kPartition,"ot_group_lane","q121",back.data(),back.size(),got)==GroupError::none &&
        got==lane_bytes && back==lane);
  // Wrong key, wrong size, or another owner's namespace: refused.
  CHECK(lanes.write_blob(kPartition,"ot_group_lane","q999",lane.data(),lane.size())!=GroupError::none ||
        lanes.commit(kPartition,"ot_group_lane")!=GroupError::none);
  GroupStore lanes2(GroupStore::Store::qr_lanes);
  CHECK(!lanes2.ready());
  CHECK(numbers.write_blob(kPartition,"ot_group_lane","q000",lane.data(),lane.size())!=GroupError::none);
  ++groups;

 }
 {
  Storage again; CHECK(again.ready());
  ++groups;
 }
 // Terminal reset latch: fake flash is deliberately preserved here to detect post-latch mutations.
 {
  fake::reset(); Storage s; CHECK(s.ready() && target::register_pairing_storage(&s));
  const auto claim=s.claim_packets(owner(1),32); CHECK(claim);
  PacketView lane(s,Store::packet_ack_rx,*claim);
  std::array<Port*,4> ports{&s.external(Store::completion),&s.external(Store::f5_state),
   &s.external(Store::f5_state_tail),&lane};
  for(std::size_t i=0;i<ports.size();++i)
   fake::put(*ports[i],0x7f,i==ports.size()-1?kLaneDomain:Domain::protocol_state);
  GroupStore roster(GroupStore::Store::roster), catalog(GroupStore::Store::catalog);
  CHECK(roster.ready() && catalog.ready());
  RosterBytes blob{};
  CHECK(roster.write_blob(kPartition,kRoster,"g0",blob.data(),blob.size())==GroupError::none);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::none);
  CHECK(roster.write_blob(kPartition,kRoster,"g1",blob.data(),blob.size())==GroupError::none);
  const auto before=fake::media; const auto changes=fake::changes(); const auto mounts=fake::mounts;
  target::DirectNvsStorage direct;
  CHECK(direct.ready());
  CHECK(target::retire_pairing_storage_for_reset() && !s.ready() && !direct.ready());
  CHECK(!direct.clear_scope(0));
  CHECK(!roster.ready() && !catalog.ready());
  CHECK(fake::handles.empty() && !fake::mounted && fake::deinits==1);
  CHECK(roster.commit(kPartition,kRoster)==GroupError::io_failure);
  CHECK(!s.claim_packets(owner(1),33) && !s.retire_packets(*claim));
  CHECK(!target::pairing_nvs_entry_usage());
  const std::uint8_t byte=0;
  for(std::size_t i=0;i<ports.size();++i) {
   const auto domain=i==ports.size()-1?kLaneDomain:Domain::protocol_state;
   Bytes out; out.fill(0xa5); const auto expected=out;
   CHECK(!ports[i]->read_slot(domain,0,{out.data(),out.size()}).read() && out==expected);
   CHECK(ports[i]->write_slot(domain,0,0,{&byte,1})!=Error::none);
  }
  Storage after; CHECK(!after.ready() && fake::mounts==mounts);
  CHECK(fake::media==before && fake::changes()==changes && fake::has_seal());
  // The actual reset owner erases all of ot_state after the latch. Model that
  // raw erase here, then ensure retired handles cannot recreate metadata.
  fake::media.clear();
  fake::namespaces.clear();
  CHECK(!s.ready() && !roster.ready() && !catalog.ready());
  CHECK(!fake::has_seal() && fake::changes()==changes && fake::handles.empty());
  ++groups;
 }
 std::printf("PASS %u actual F5 pairing NVS host groups\n",groups);
 return 0;
}
#if defined(OPENTRAIL_HOST_F5_NVS_FIXTURE)
#undef main
#endif
