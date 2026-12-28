// Direct messages between a server's board and one member: the content kinds
// and the kept records. Every write can be cut before or after it reached
// flash; what a restart then finds must be the old or the new record.

#include "opentrail/server_direct_store.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace opentrail;
using namespace opentrail::delivery;
namespace wire = opentrail::delivery::server_direct;
using KvError = persistence::PersistentKvBackendError;
using Store = ServerDirectStore;
using Result = Store::Result;
using TextState = ServerDirectText::State;

namespace {

#define EXPECT(condition)                                                    \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::fprintf(stderr, "FAILED %s:%d %s\n", __FILE__, __LINE__, #condition); \
            std::exit(1);                                                    \
        }                                                                    \
    } while (false)

class Kv final : public persistence::PersistentKvBackend {
public:
    using Error = KvError;
    Error read_blob(const char*, const char* space, const char* key, std::uint8_t* data, std::size_t capacity,
                    std::size_t& size) override {
        size = 0;
        if (dead) return Error::io_failure;
        const auto found = flash.find(std::string(space) + "/" + key);
        if (found == flash.end()) return Error::not_found;
        EXPECT(capacity >= found->second.size());
        size = found->second.size();
        std::copy(found->second.begin(), found->second.end(), data);
        return Error::none;
    }
    Error write_blob(const char*, const char* space, const char* key, const std::uint8_t* data,
                     std::size_t size) override {
        if (dead) return Error::io_failure;
        name = std::string(space) + "/" + key;
        staged.assign(data, data + size);
        erasing = false;
        return Error::none;
    }
    Error erase_key(const char*, const char* space, const char* key) override {
        if (dead) return Error::io_failure;
        name = std::string(space) + "/" + key;
        erasing = true;
        return Error::none;
    }
    // Power goes at commit `cut_at` (1 is the next): before it reached flash,
    // or right after.
    Error commit(const char*, const char*) override {
        if (dead) return Error::io_failure;
        ++commits;
        const bool cut = cut_at != 0 && --cut_at == 0;
        if (!cut || cut_after) {
            if (erasing) flash.erase(name);
            else flash[name] = staged;
        }
        if (cut) {
            dead = true;
            return Error::io_failure;
        }
        return Error::none;
    }
    void power_on() {
        dead = false;
        cut_at = 0;
    }
    std::map<std::string, std::vector<std::uint8_t>> flash;
    std::string name;
    std::vector<std::uint8_t> staged;
    bool erasing{false}, dead{false}, cut_after{false};
    unsigned cut_at{0}, commits{0};
};

ServerDirectChat chat_of(std::uint64_t group, std::uint8_t seed) {
    ServerDirectChat c{};
    c.group = group;
    c.peer.fill(seed);
    c.join.fill(static_cast<std::uint8_t>(seed + 1));
    return c;
}

ServerDirectText text_of(const ServerDirectChat& chat, std::uint32_t number, const std::string& words) {
    ServerDirectText t{};
    t.state = TextState::waiting;
    t.chat = chat;
    t.tag = 0x01020304;
    t.number = number;
    t.size = static_cast<std::uint8_t>(words.size());
    std::copy(words.begin(), words.end(), t.text.begin());
    return t;
}

std::string words_of(const ServerDirectText& t) { return {t.text.begin(), t.text.begin() + t.size}; }

ServerDirectState state_of(const ServerDirectChat& chat) {
    ServerDirectState s{};
    s.chat = chat;
    s.tag = 0x0a0b0c0d;
    s.next_out = 7;
    s.last_in = 5;
    s.from_serial = 0x01020304;
    s.last_digest = {1, 2, 3, 4, 5, 6, 7, 8};
    s.notice_known = s.notice_on = s.ever_answered = s.new_record = true;
    s.answer = wire::AnswerState::no_room;
    return s;
}

bool same(const ServerDirectState& a, const ServerDirectState& b) {
    return a.chat == b.chat && a.tag == b.tag && a.next_out == b.next_out && a.last_in == b.last_in &&
           a.last_digest == b.last_digest && a.from_serial == b.from_serial && a.administrator == b.administrator && a.notice_known == b.notice_known &&
           a.notice_server == b.notice_server && a.notice_on == b.notice_on && a.notice_no_room == b.notice_no_room &&
           a.maybe_on == b.maybe_on && a.answer == b.answer && a.ever_answered == b.ever_answered &&
           a.used == b.used && a.turned_off == b.turned_off && a.new_record == b.new_record &&
           a.misfit == b.misfit;
}

// ---- The kinds ----

template <class Value>
void refuses_other_lengths(const std::vector<std::uint8_t>& good) {
    Value out{};
    EXPECT(wire::decode(good.data(), good.size(), out));
    for (std::size_t n = 0; n < good.size(); ++n) EXPECT(!wire::decode(good.data(), n, out));
    auto longer = good;
    longer.push_back(0);
    EXPECT(!wire::decode(longer.data(), longer.size(), out) && !wire::decode(nullptr, good.size(), out));
    for (const std::size_t at : {0U, 1U}) {  // kind, version
        auto other = good;
        ++other[at];
        EXPECT(!wire::decode(other.data(), other.size(), out));
    }
}

void kinds() {
    std::array<std::uint8_t, wire::kMostPlaintext> plain{};
    // The exact bytes (shared with the app's and the gateway's documents).
    EXPECT(wire::encode(wire::Notice{true, true, false, 0x11223344}, plain.data(), plain.size()) == 7);
    const std::vector<std::uint8_t> notice{11, 1, 3, 0x11, 0x22, 0x33, 0x44};
    EXPECT(std::equal(notice.begin(), notice.end(), plain.begin()));
    EXPECT(wire::encode(wire::Answer{wire::AnswerState::no_room, true, 0x11223344}, plain.data(), plain.size()) == 8);
    const std::vector<std::uint8_t> answer{12, 1, 4, 1, 0x11, 0x22, 0x33, 0x44};
    EXPECT(std::equal(answer.begin(), answer.end(), plain.begin()));
    EXPECT(wire::encode(wire::Answer{wire::AnswerState::ready, false, 0x11223344, true}, plain.data(), plain.size()) == 8);
    EXPECT(plain[3] == 2);
    const std::uint8_t hi[] = {'h', 'i'};
    EXPECT(wire::encode(wire::Text{0x11223344, 258, hi, 2}, plain.data(), plain.size()) == 13);
    const std::vector<std::uint8_t> text{13, 1, 0x11, 0x22, 0x33, 0x44, 0, 0, 1, 2, 2, 'h', 'i'};
    EXPECT(std::equal(text.begin(), text.end(), plain.begin()));
    refuses_other_lengths<wire::Notice>(notice);
    refuses_other_lengths<wire::Answer>(answer);
    refuses_other_lengths<wire::Text>(text);

    for (unsigned flags = 0; flags < 256; ++flags) {
        auto n = notice;
        n[2] = static_cast<std::uint8_t>(flags);
        wire::Notice out{};
        EXPECT(wire::decode(n.data(), n.size(), out) == (flags < 8));
        if (flags < 8)
            EXPECT(out.server == ((flags & 1) != 0) && out.on == ((flags & 2) != 0) && out.no_room == ((flags & 4) != 0));
        auto a = answer;
        a[2] = static_cast<std::uint8_t>(flags);
        wire::Answer state{};
        EXPECT(wire::decode(a.data(), a.size(), state) == (flags >= 1 && flags <= 4));
        a = answer;
        a[3] = static_cast<std::uint8_t>(flags);
        EXPECT(wire::decode(a.data(), a.size(), state) == (flags < 4));
        if (flags < 4) EXPECT(state.new_record == ((flags & 1) != 0) && state.misfit == ((flags & 2) != 0));
    }
    // Tag 0 only from a member whose record is damaged; number 0 never.
    wire::Notice no{};
    wire::Answer an{};
    wire::Text te{};
    const std::vector<std::uint8_t> no_tag{11, 1, 3, 0, 0, 0, 0}, damaged{12, 1, 1, 1, 0, 0, 0, 0},
        no_record{12, 1, 1, 0, 0, 0, 0, 0}, misfit_no_tag{12, 1, 1, 3, 0, 0, 0, 0}, text_no_tag{13, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 'a'},
        text_no_number{13, 1, 0, 0, 0, 1, 0, 0, 0, 0, 1, 'a'}, bad_utf8{13, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0xff},
        empty{13, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0}, short_size{13, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 'a', 'b'};
    EXPECT(!wire::decode(no_tag.data(), no_tag.size(), no) && wire::decode(damaged.data(), damaged.size(), an));
    EXPECT(!wire::decode(no_record.data(), no_record.size(), an));
    EXPECT(!wire::decode(misfit_no_tag.data(), misfit_no_tag.size(), an));
    for (const auto* bad : {&text_no_tag, &text_no_number, &bad_utf8, &empty, &short_size})
        EXPECT(!wire::decode(bad->data(), bad->size(), te));
    std::vector<std::uint8_t> most(81, 'x');
    EXPECT(wire::encode(wire::Text{1, 1, most.data(), 80}, plain.data(), plain.size()) == 91);
    EXPECT(wire::decode(plain.data(), 91, te) && te.size == 80);
    EXPECT(wire::encode(wire::Text{1, 1, most.data(), 81}, plain.data(), plain.size()) == 0);
    EXPECT(wire::encode(wire::Text{1, 1, most.data(), 80}, plain.data(), 90) == 0);
    EXPECT(wire::encode(wire::Notice{true, true, false, 0}, plain.data(), plain.size()) == 0);
    EXPECT(wire::encode(wire::Answer{}, plain.data(), plain.size()) == 0);
}

// ---- The records ----

void records_come_back() {
    Kv kv;
    const auto ana = chat_of(7, 0x20), ben = chat_of(8, 0x30);
    {
        Store s{kv, kv, kv};
        EXPECT(!s.ready() && s.save_board({true, false}) == Result::storage_failure);
        EXPECT(s.load() && s.ready() && kv.commits == 0 && s.next_order() == 1);  // nothing made at start
        EXPECT(s.save_board({true, false}) == Result::ok && s.save_state(3, state_of(ana)) == Result::ok);
        auto in = text_of(ana, 6, "hello");
        in.skipped = 2;
        EXPECT(s.keep(in) == Result::ok && in.serial == 1);
        auto second = text_of(ben, 1, "from ben");
        EXPECT(s.keep(second) == Result::ok && second.serial == 2);
        auto out = text_of(ana, 7, "answer");
        out.serial = s.next_order();
        out.age_ms = 1234;
        EXPECT(s.save_sent(15, out) == Result::ok && s.next_order() == 2);
        EXPECT(s.save_state(20, state_of(ana)) == Result::invalid && s.save_sent(16, out) == Result::invalid);
        out.reason = ServerDirectText::Reason::off;  // a reason only when failed
        EXPECT(s.save_sent(0, out) == Result::invalid);
        out.reason = ServerDirectText::Reason::none;
        out.tag = 0;
        EXPECT(s.save_sent(0, out) == Result::invalid && s.ready());
    }
    Store s{kv, kv, kv};
    EXPECT(s.load() && s.board().server_on && !s.board().app_can && s.dropped() == 0);
    EXPECT(s.state_slot(3) == Store::Slot::kept && same(s.state(3), state_of(ana)));
    EXPECT(s.state_slot(2) == Store::Slot::empty);
    EXPECT(s.waiting_from(ana) == 1 && s.waiting_from(ben) == 1 && s.waiting_from(chat_of(7, 0x30)) == 0);
    const auto* first = s.next(0);
    EXPECT(first && first->serial == 1 && words_of(*first) == "hello" && first->skipped == 2 && first->chat == ana);
    EXPECT(s.next(1) && words_of(*s.next(1)) == "from ben" && s.next_order() == 2);
    const auto& sent = s.sent(15);
    EXPECT(sent.state == TextState::waiting && words_of(sent) == "answer" && sent.age_ms == 1234 && sent.number == 7);
    // Finished: its bytes leave flash.
    auto done = sent;
    done.state = TextState::delivered;
    done.reported = true;
    EXPECT(s.save_sent(15, done) == Result::ok);
    const auto& raw = kv.flash.at("ot_group_dout/o15");
    const std::string all(raw.begin(), raw.end());
    EXPECT(all.find("answer") == std::string::npos && s.sent(15).size == 0 && s.sent(15).reported);
    EXPECT(s.erase_state(3) == Result::ok && s.state_slot(3) == Store::Slot::empty);
    EXPECT(s.erase_state(3) == Result::ok);
}

void every_flag_is_its_own() {
    Kv kv;
    constexpr std::array<bool ServerDirectState::*, 11> flags{
        &ServerDirectState::administrator, &ServerDirectState::notice_known,  &ServerDirectState::notice_server,
        &ServerDirectState::notice_on,     &ServerDirectState::notice_no_room, &ServerDirectState::maybe_on,
        &ServerDirectState::ever_answered, &ServerDirectState::used,          &ServerDirectState::turned_off,
        &ServerDirectState::new_record,    &ServerDirectState::misfit};
    for (const auto flag : flags) {
        Store s{kv, kv, kv};
        EXPECT(s.load());
        ServerDirectState one{};
        one.chat = chat_of(7, 1);
        one.tag = 1;
        one.*flag = true;
        EXPECT(s.save_state(0, one) == Result::ok);
        Store again{kv, kv, kv};
        EXPECT(again.load() && same(again.state(0), one));
    }
}

void serials_never_go_back() {
    Kv kv;
    const auto ana = chat_of(7, 0x20), ben = chat_of(8, 0x30);
    Store s{kv, kv, kv};
    EXPECT(s.load());
    for (std::uint32_t i = 1; i <= 16; ++i) {
        auto t = text_of(ana, i, "text");
        EXPECT(s.room() && s.keep(t) == Result::ok && t.serial == i);
    }
    auto more = text_of(ana, 17, "text");
    EXPECT(!s.room() && s.keep(more) == Result::full);
    EXPECT(s.collect(3) == Result::ok && s.next(0)->serial == 4 && s.room());
    EXPECT(s.collect(16) == Result::ok && s.next(0) == nullptr && kv.flash.size() == 1);
    Store later{kv, kv, kv};
    EXPECT(later.load() && later.keep(more) == Result::ok && more.serial == 17);
    // The marker went with the next text's collection, never before.
    auto b = text_of(ben, 1, "ben");
    EXPECT(later.keep(b) == Result::ok && b.serial == 18 && later.collect(17) == Result::ok);
    EXPECT(kv.flash.size() == 1 && later.next(17)->serial == 18);
    // A group that goes takes the highest serial's text, not the serial.
    EXPECT(later.forget_group(8) && later.next(0) == nullptr);
    Store after{kv, kv, kv};
    EXPECT(after.load() && after.keep(b) == Result::ok && b.serial == 19);
    // An older build erased everything of the groups. A reader that still asks
    // with its old serial gets the new texts, and none is erased unread.
    kv.flash.clear();
    Store reset{kv, kv, kv};
    EXPECT(reset.load() && reset.keep(b) == Result::ok && b.serial == 1);
    EXPECT(reset.collect(19) == Result::ok && reset.next(19) && reset.next(19)->serial == 1);
}

// One text goes at the server's word for it; the others stay, older ones too.
void collects_one() {
    Kv kv;
    const auto ana = chat_of(7, 0x20), ben = chat_of(7, 0x30);
    Store s{kv, kv, kv};
    EXPECT(s.load());
    for (std::uint32_t i = 1; i <= 3; ++i) {
        auto t = text_of(i == 2 ? ben : ana, i, "text");
        EXPECT(s.keep(t) == Result::ok && t.serial == i);
    }
    EXPECT(s.collect_one(2) == Result::ok && s.waiting_from(ana) == 2 && s.waiting_from(ben) == 0);
    EXPECT(s.collect_one(2) == Result::ok && s.collect_one(9) == Result::ok && s.waiting_from(ana) == 2);
    // The highest one leaves its serial, so no later text gets it again.
    EXPECT(s.collect_one(3) == Result::ok && s.next(0)->serial == 1 && s.next(1) == nullptr);
    Store again{kv, kv, kv};
    auto t = text_of(ben, 2, "later");
    EXPECT(again.load() && again.next(0)->serial == 1 && again.keep(t) == Result::ok && t.serial == 4);
}

void forgets_a_group() {
    const auto ana = chat_of(7, 0x20), ben = chat_of(8, 0x30);
    const auto fill = [&](Kv& kv) {
        Store s{kv, kv, kv};
        EXPECT(s.load() && s.save_board({true, true}) == Result::ok);
        EXPECT(s.save_state(0, state_of(ana)) == Result::ok && s.save_state(5, state_of(ben)) == Result::ok);
        auto b = text_of(ben, 1, "ben in");
        auto a = text_of(ana, 1, "ana in");
        EXPECT(s.keep(b) == Result::ok && s.keep(a) == Result::ok && a.serial == 2);
        auto out = text_of(ana, 2, "ana out");
        out.serial = 1;
        EXPECT(s.save_sent(0, out) == Result::ok);
        out = text_of(ben, 2, "ben out");
        out.serial = 2;
        EXPECT(s.save_sent(1, out) == Result::ok);
    };
    const auto check = [&](Kv& kv) {
        Store s{kv, kv, kv};
        EXPECT(s.load() && s.forget_group(7));
        for (const auto& record : kv.flash) {
            const std::string bytes(record.second.begin(), record.second.end());
            EXPECT(bytes.find("ana") == std::string::npos);
        }
        EXPECT(s.state_slot(0) == Store::Slot::empty && same(s.state(5), state_of(ben)));
        EXPECT(s.board().server_on && s.board().app_can);
        EXPECT(words_of(*s.next(0)) == "ben in" && s.next(1) == nullptr);
        EXPECT(s.sent(0).state == TextState::empty && words_of(s.sent(1)) == "ben out");
        auto next = text_of(ben, 2, "later");
        EXPECT(s.keep(next) == Result::ok && next.serial == state_of(ben).from_serial);  // never behind a kept record
        EXPECT(!s.forget_group(0));
    };
    Kv plain;
    fill(plain);
    check(plain);
    Kv whole;
    fill(whole);
    unsigned steps = 0;
    {
        Store s{whole, whole, whole};
        EXPECT(s.load());
        whole.commits = 0;
        EXPECT(s.forget_group(7));
        steps = whole.commits;
        EXPECT(steps >= 3);  // the marker, the sent text and the state
    }
    for (unsigned cut = 1; cut <= steps; ++cut)
        for (const bool after : {false, true}) {
            Kv kv;
            fill(kv);
            Store s{kv, kv, kv};
            EXPECT(s.load());
            kv.cut_at = cut;
            kv.cut_after = after;
            EXPECT(!s.forget_group(7) && !s.ready());
            kv.power_on();
            check(kv);
        }
}

// Power goes at each kind of save: a restart finds the old or the new record,
// and the store that saw the failure does nothing more.
void a_cut_at_each_save() {
    const auto ana = chat_of(7, 0x20);
    for (const bool after : {false, true}) {
        for (int kind = 0; kind < 6; ++kind) {
            Kv kv;
            Store s{kv, kv, kv};
            auto in = text_of(ana, 1, "first");
            auto out = text_of(ana, 1, "going");
            out.serial = 1;
            EXPECT(s.load() && s.save_state(0, state_of(ana)) == Result::ok && s.keep(in) == Result::ok &&
                   s.save_sent(0, out) == Result::ok && s.save_board({false, false}) == Result::ok);
            kv.cut_at = 1;
            kv.cut_after = after;
            auto next_state = state_of(ana);
            next_state.last_in = 6;
            auto second = text_of(ana, 2, "second");
            auto done = out;
            done.state = TextState::failed;
            done.reason = ServerDirectText::Reason::expired;
            const auto result = kind == 0   ? s.save_state(0, next_state)
                                : kind == 1 ? s.keep(second)
                                : kind == 2 ? s.save_sent(0, done)
                                : kind == 3 ? s.collect(1)
                                : kind == 4 ? s.save_board({true, true})
                                            : s.collect_one(1);
            EXPECT(result == Result::storage_failure && !s.ready());
            kv.power_on();
            EXPECT(s.save_state(0, next_state) == Result::storage_failure && s.next(0) == nullptr && !s.room());
            Store again{kv, kv, kv};
            EXPECT(again.load() && again.dropped() == 0 && again.state_slot(0) == Store::Slot::kept);
            EXPECT(again.state(0).last_in == (kind == 0 && after ? 6U : 5U));
            EXPECT(again.waiting_from(ana) == (kind == 1 && after ? 2U : (kind == 3 || kind == 5) && after ? 0U : 1U));
            EXPECT((again.sent(0).state == TextState::failed) == (kind == 2 && after));
            EXPECT((again.sent(0).reason == ServerDirectText::Reason::expired) == (kind == 2 && after));
            EXPECT(again.board().server_on == (kind == 4 && after));
        }
    }
}

void damaged_records() {
    const auto ana = chat_of(7, 0x20);
    Kv good;
    {
        Store s{good, good, good};
        auto in = text_of(ana, 1, "in");
        auto out = text_of(ana, 1, "out");
        out.serial = 1;
        EXPECT(s.load() && s.save_state(4, state_of(ana)) == Result::ok && s.keep(in) == Result::ok &&
               s.save_sent(0, out) == Result::ok && s.save_board({true, true}) == Result::ok);
    }
    // One bit wrong anywhere, or a later layout with a right checksum.
    for (const auto& record : good.flash)
        for (std::size_t at = 0; at <= record.second.size(); ++at) {
            Kv kv;
            kv.flash = good.flash;
            auto& bytes = kv.flash.at(record.first);
            if (at < bytes.size()) {
                bytes[at] ^= 0x04;
            } else {
                const auto& area = record.first.find("din") != std::string::npos    ? kServerDirectInbox
                                   : record.first.find("dout") != std::string::npos ? kServerDirectOutbox
                                                                                    : kServerDirectState;
                std::uint64_t group = 0;
                EXPECT(server_direct_check(area, bytes.data(), bytes.size(), group));
                server_direct_seal(area, 2, group, bytes.data());
            }
            for (int start = 0; start < 2; ++start) {
                Store s{kv, kv, kv};
                EXPECT(s.load() && s.ready());
                const bool state = record.first == "ot_group_dst/s04", board = record.first == "ot_group_dst/s20";
                const bool in = record.first == "ot_group_din/i00", out = record.first == "ot_group_dout/o00";
                EXPECT(s.state_slot(4) == (state ? Store::Slot::damaged : Store::Slot::kept));  // both starts
                EXPECT(s.board().server_on == !board && s.waiting_from(ana) == (in ? 0U : 1U));
                EXPECT((s.sent(0).state == TextState::empty) == out);
                EXPECT(s.dropped() == ((in || out) && start == 0 ? 1U : 0U));
                if (state && start == 1) {
                    EXPECT(s.save_state(4, state_of(ana)) == Result::ok);
                    Store repaired{kv, kv, kv};
                    EXPECT(repaired.load() && repaired.state_slot(4) == Store::Slot::kept);
                }
            }
        }
    // Values no build writes are damage too, with a right checksum.
    Kv kv;
    kv.flash = good.flash;
    auto& bytes = kv.flash.at("ot_group_dst/s04");
    for (std::size_t i = 0; i < 4; ++i) bytes[12 + 40 + i] = 0;  // tag 0
    server_direct_seal(kServerDirectState, 1, 7, bytes.data());
    Store s{kv, kv, kv};
    EXPECT(s.load() && s.state_slot(4) == Store::Slot::damaged);
    kv.dead = true;
    EXPECT(!s.load() && !s.ready());
}

}  // namespace

int main() {
    kinds();
    records_come_back();
    every_flag_is_its_own();
    serials_never_go_back();
    collects_one();
    forgets_a_group();
    a_cut_at_each_save();
    damaged_records();
    std::puts("PASS 8 direct message kind and record groups");
}
