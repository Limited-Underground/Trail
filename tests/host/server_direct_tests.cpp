// The rules of direct messages between a server's board and one member
// (SERVER_DIRECT_MESSAGES_V1.md), two boards against each other: every kind of
// lost confirmation, power gone before and after every save, damaged and old
// records, and each way a chat ends. No radio and no keys here; the messenger
// around it is in group_member_messages_tests.

#include "opentrail/server_direct.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace opentrail;
using companion::ServerDirect;
namespace wire = delivery::server_direct;
using KvError = persistence::PersistentKvBackendError;
using Standing = ServerDirect::Standing;
using Status = ServerDirect::Status;
using Reason = ServerDirect::Reason;
using AnswerState = ServerDirect::AnswerState;
using TextState = delivery::ServerDirectText::State;

namespace {

#define EXPECT(condition)                                                                    \
    do {                                                                                     \
        if (!(condition)) {                                                                  \
            std::fprintf(stderr, "FAILED line %d %s [%s]\n", __LINE__, #condition, g_case.c_str()); \
            std::exit(1);                                                                    \
        }                                                                                    \
    } while (false)
std::string g_case;

const std::uint8_t* hi() {
    static const std::uint8_t text[] = {'h', 'i'};
    return text;
}

constexpr std::uint64_t kMinute = 60000, kHour = 60 * kMinute;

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
    Error commit(const char*, const char*) override {
        if (dead) return Error::io_failure;
        ++commits;
        const bool cut = cut_at != 0 && --cut_at == 0;
        if (!cut || cut_after) {
            if (erasing) flash.erase(name);
            else flash[name] = staged;
        }
        dead = cut;
        return cut ? Error::io_failure : Error::none;
    }
    std::map<std::string, std::vector<std::uint8_t>> flash;
    std::string name;
    std::vector<std::uint8_t> staged;
    bool erasing{false}, dead{false}, cut_after{false};
    unsigned cut_at{0}, commits{0};
};

struct Side {
    explicit Side(bool g) : gateway(g) {
        place.used = true;
        place.administrator = g;
        place.standing = Standing::present;
        place.chat.group = 7;
        place.chat.peer.fill(g ? 0x4d : 0x47);
        place.chat.join.fill(1);
    }
    static bool random(void* context, std::uint8_t* out, std::size_t size) {
        auto& self = *static_cast<Side*>(context);
        for (std::size_t i = 0; i < size; ++i) out[i] = static_cast<std::uint8_t>(++self.seed * 37);
        return !self.no_random;
    }
    void start(std::uint64_t now) {
        kv.dead = false;
        kv.cut_at = 0;
        d = std::make_unique<ServerDirect>(kv, kv, kv, gateway, &Side::random, this);
        place.heard_at = 0;
        sync(now);
    }
    void sync(std::uint64_t now) {
        ServerDirect::Places places{};
        places[3] = place;
        d->sync(places, now);
    }
    const delivery::ServerDirectState& state() const { return d->store().state(3); }
    bool has_state() const { return d->store().state_slot(3) == delivery::ServerDirectStore::Slot::kept; }
    // Texts read and collected, as the app or the server does.
    void collect() {
        if (kv.dead) return;
        std::uint32_t last = 0;
        while (const auto* t = d->next_received(last)) {
            last = t->serial;
            const Seen seen{t->tag, t->number, t->skipped, {t->text.begin(), t->text.begin() + t->size}};
            // A read whose collection was cut is read again: the reader knows
            // it by its tag and number.
            const bool again = std::any_of(shown.begin(), shown.end(), [&](const Seen& s) {
                return s.serial == t->serial && s.tag == seen.tag && s.number == seen.number && s.text == seen.text;
            });
            if (!again) {
                shown.push_back(seen);
                shown.back().serial = t->serial;
            }
        }
        if (last != 0) (void)d->collect(last);
    }
    struct Seen {
        std::uint32_t tag{0}, number{0};
        unsigned skipped{0};
        std::string text;
        std::uint32_t serial{0};
    };
    unsigned times(const std::string& text) const {
        return static_cast<unsigned>(
            std::count_if(shown.begin(), shown.end(), [&](const Seen& s) { return s.text == text; }));
    }
    ServerDirect::Sent say(const std::string& text, std::uint64_t now) {
        return d->send(place.chat, 0, reinterpret_cast<const std::uint8_t*>(text.data()), text.size(), now);
    }
    const ServerDirect::Text* text(const ServerDirect::Sent& s) const { return d->sent(place.chat, s.tag, s.number); }
    bool gateway;
    Kv kv;
    std::unique_ptr<ServerDirect> d;
    ServerDirect::Place place{};
    std::vector<Seen> shown;
    std::uint32_t seed{0};
    bool no_random{false};
};

enum class Air { through, frame_lost, answer_lost };

struct World {
    Side g{true}, m{false};
    std::uint64_t now{1000};
    unsigned rounds{0};
    std::vector<std::uint8_t> kinds;          // of every round, with the member's plus 100
    std::map<unsigned, Air> faults;           // by round number, from 1
    bool apart{false};                        // nothing is heard
    bool old_member{false};                   // a board without the feature
    bool collecting{true};
    World() {
        g.start(now);
        m.start(now);
        EXPECT(g.d->set_server(true) && m.d->set_app(true));
        sync();
    }
    void sync() {
        g.sync(now);
        m.sync(now);
    }
    void revive() {
        for (auto* s : {&g, &m})
            if (s->kv.dead) s->start(now);
    }
    bool crossing{false};                     // the other side's round falls between the tries
    // One round from one side, with its four tries, as the pair's link does: a
    // frame that is not confirmed is sent again, byte for byte.
    bool round(Side& from, Side& to, bool between = false) {
        const auto out = from.d->next(3, from.place, now);
        if (from.kv.dead) revive();
        if (!out) return false;
        from.d->started(3);
        ++rounds;
        kinds.push_back(static_cast<std::uint8_t>(out->kind + (from.gateway ? 0 : 100)));
        const auto fault = faults.find(rounds);
        const auto air = apart ? Air::frame_lost : fault == faults.end() ? Air::through : fault->second;
        bool confirmed = false;
        if (air != Air::frame_lost) {
            to.place.heard_at = now;
            for (int copy = 1; copy <= 4 && !confirmed; ++copy) {
                if (copy > 1) {
                    now += 5000;
                    if (crossing && !between && copy == 3) round(to, from, true);
                }
                if (from.kv.dead) break;
                if (to.kv.dead) to.start(now);
                confirmed = !(old_member && !to.gateway) &&
                            to.d->admit(3, to.place, out->plain.data(), out->size, now) && !to.kv.dead &&
                            air == Air::through;
            }
            if (confirmed) from.place.heard_at = now;
        }
        now += confirmed ? 1000 : air == Air::frame_lost ? 20000 : 5000;
        const auto heard = from.place.heard_at;
        from.d->finished(3, heard, confirmed, now);
        revive();
        return true;
    }
    void step(std::uint64_t ms = 1000) {
        now += ms;
        sync();
        revive();
        round(g, m);
        round(m, g);
        if (collecting) {
            g.collect();
            m.collect();
        }
        revive();
    }
    void run(std::uint64_t ms, std::uint64_t each = 5000) {
        for (const auto end = now + ms; now < end;) step(each);
    }
    void open() {
        run(kMinute);
        EXPECT(g.state().answer == AnswerState::ready && m.state().notice_on && g.state().tag == m.state().tag);
    }
};

// Both boards agree again and a text goes each way.
void works(World& w, std::uint64_t within, const std::string& name) {
    w.run(within, 10000);
    EXPECT(w.g.has_state() && w.m.has_state() && w.g.state().tag == w.m.state().tag);
    const auto a = w.g.say("to member " + name, w.now), b = w.m.say("to server " + name, w.now);
    EXPECT(a.status == Status::ok && b.status == Status::ok);
    w.run(2 * kMinute);
    EXPECT(w.m.times("to member " + name) == 1 && w.g.times("to server " + name) == 1);
    EXPECT(w.g.text(a)->state == TextState::delivered && w.m.text(b)->state == TextState::delivered);
}

void first_use() {
    g_case = "first use";
    World w;
    EXPECT(w.m.say("early", w.now).status == Status::missing);
    EXPECT(w.g.say("early", w.now).status == Status::refused);  // no answer yet
    EXPECT(!w.m.d->info(w.m.place.chat));
    w.open();
    EXPECT(w.kinds == (std::vector<std::uint8_t>{11, 112}));  // one notice, one answer, then quiet
    const auto tag = w.g.state().tag;
    std::vector<ServerDirect::Sent> sent;
    for (int i = 1; i <= 4; ++i) sent.push_back(w.g.say("s" + std::to_string(i), w.now));
    for (std::uint32_t i = 0; i < 4; ++i)
        EXPECT(sent[i].status == Status::ok && sent[i].number == i + 1 && sent[i].tag == tag);
    EXPECT(w.g.say("s5", w.now).status == Status::full);
    const auto m1 = w.m.say("m1", w.now);
    EXPECT(m1.status == Status::ok && m1.number == 1);  // its own numbers
    EXPECT(w.g.d->info(w.g.place.chat)->waiting == 4 && w.g.d->info(w.g.place.chat)->last_sent == 4);
    w.run(kMinute);
    EXPECT(w.m.shown.size() == 4 && w.g.shown.size() == 1 && w.g.times("m1") == 1);
    for (std::uint32_t i = 0; i < 4; ++i)
        EXPECT(w.m.shown[i].number == i + 1 && w.m.shown[i].skipped == 0 && w.m.shown[i].text == "s" + std::to_string(i + 1));
    EXPECT(w.g.text(sent[3])->state == TextState::delivered);
    // Bad sends.
    const std::uint8_t bad[] = {0xff};
    EXPECT(w.g.d->send(w.g.place.chat, 0, bad, 1, w.now).status == Status::refused);
    EXPECT(w.g.say(std::string(81, 'x'), w.now).status == Status::refused && w.g.say("", w.now).status == Status::refused);
    EXPECT(w.g.d->send(w.g.place.chat, tag + 1, hi(), 2, w.now).status == Status::refused);
    EXPECT(w.g.say(std::string(80, 'x'), w.now).status == Status::ok);
    // Quiet again, and once a day the present notice.
    w.run(kMinute);
    const auto rounds = w.rounds;
    w.run(20 * kHour, kMinute);
    EXPECT(w.rounds == rounds);
    w.run(5 * kHour, kMinute);
    EXPECT(w.rounds == rounds + 2 && w.g.d->counters().new_tags == 1);
}

// Each confirmation lost, and each frame: nothing twice, nothing missing.
void every_loss() {
    for (unsigned lost = 1; lost <= 8; ++lost)
        for (const auto air : {Air::frame_lost, Air::answer_lost})
            for (const unsigned again : {0U, 1U, 3U}) {
                g_case = "loss " + std::to_string(lost) + (air == Air::frame_lost ? " frame " : " answer ") +
                         std::to_string(again);
                World w;
                w.faults[lost] = air;
                if (again) w.faults[lost + again] = air;
                std::vector<ServerDirect::Sent> a, b;
                for (int i = 0; i < 3; ++i) {
                    w.run(40 * kMinute, 5000);
                    a.push_back(w.g.say("a" + std::to_string(i), w.now));
                    b.push_back(w.m.say("b" + std::to_string(i), w.now));
                    EXPECT(a.back().status == Status::ok && b.back().status == Status::ok);
                }
                w.run(kHour, 5000);
                for (int i = 0; i < 3; ++i) {
                    EXPECT(w.m.times("a" + std::to_string(i)) == 1 && w.g.times("b" + std::to_string(i)) == 1);
                    EXPECT(w.g.text(a[i])->state == TextState::delivered && w.m.text(b[i])->state == TextState::delivered);
                }
                EXPECT(w.g.d->counters().new_tags == 1 && w.m.d->counters().misfits == 0);
            }
}

struct Said {
    std::string text;
    ServerDirect::Sent sent;
};

// The same day of use for every fault: opening, texts both ways, the server
// off and on, reading in between.
void script(World& w, std::vector<Said>& a, std::vector<Said>& b) {
    const auto say = [&](Side& s, std::vector<Said>& list, const std::string& text) {
        list.push_back({text, s.say(text, w.now)});
        w.revive();
    };
    w.run(5 * kMinute);
    say(w.g, a, "a0");
    say(w.g, a, "a1");
    say(w.m, b, "b0");
    w.run(5 * kMinute);
    say(w.m, b, "b1");
    say(w.m, b, "b2");
    say(w.g, a, "a2");
    w.run(5 * kMinute);
    (void)w.g.d->set_server(false);
    w.revive();
    w.run(5 * kMinute);
    if (w.g.d->store().board().server_on) (void)w.g.d->set_server(false);
    (void)w.g.d->set_server(true);
    w.revive();
    if (!w.g.d->store().board().server_on) EXPECT(w.g.d->set_server(true));
    if (!w.m.d->store().board().app_can) EXPECT(w.m.d->set_app(true));
    w.run(2 * kHour, 10000);
}

void check_script(World& w, const std::vector<Said>& a, const std::vector<Said>& b) {
    const auto check = [&](Side& from, Side& to, const std::vector<Said>& list) {
        for (const auto& s : list) {
            EXPECT(to.times(s.text) <= 1);
            if (s.sent.status != Status::ok) continue;
            const auto* text = from.text(s.sent);
            EXPECT(text != nullptr && text->state == TextState::delivered && to.times(s.text) == 1);
        }
        std::uint32_t tag = 0, last = 0;
        for (const auto& seen : to.shown) {
            EXPECT(seen.tag != tag || seen.number > last);
            tag = seen.tag;
            last = seen.number;
        }
    };
    check(w.g, w.m, a);
    check(w.m, w.g, b);
    EXPECT(w.g.state().tag == w.m.state().tag && w.g.d->counters().misfits == 0 && w.m.d->counters().misfits == 0);
}

// Power gone before and after every save of either board; alone, and with one
// lost confirmation near it. A text the sender said "ok" to always arrives
// once, and "delivered" is never said of one that did not.
void every_cut() {
    unsigned commits[2]{};
    {
        g_case = "no cut";
        World w;
        const auto g0 = w.g.kv.commits, m0 = w.m.kv.commits;
        std::vector<Said> a, b;
        script(w, a, b);
        check_script(w, a, b);
        commits[0] = w.g.kv.commits - g0;
        commits[1] = w.m.kv.commits - m0;
        EXPECT(commits[0] > 20 && commits[1] > 20);
    }
    for (int side = 0; side < 2; ++side)
        for (unsigned cut = 1; cut <= commits[side]; ++cut)
            for (const bool after : {false, true})
                for (unsigned lost = 0; lost <= 12; ++lost) {
                    g_case = "cut side " + std::to_string(side) + " at " + std::to_string(cut) +
                             (after ? " after" : " before") + " lost " + std::to_string(lost);
                    World w;
                    if (lost) w.faults[lost] = Air::answer_lost;
                    auto& kv = (side == 0 ? w.g : w.m).kv;
                    kv.cut_at = cut;
                    kv.cut_after = after;
                    std::vector<Said> a, b;
                    script(w, a, b);
                    // A lost confirmation can leave fewer saves than the cut waits for.
                    EXPECT(kv.cut_at == 0 || lost != 0);
                    kv.cut_at = 0;
                    check_script(w, a, b);
                    works(w, kMinute, "later");
                }
}

// A record damaged, lost, or put back to an earlier one, at either board: the
// boards agree again on their own, with few new tags, and nothing is reported
// delivered that was not shown.
void records_that_disagree() {
    enum { damaged, lost, older, all_older, texts_lost, kWays };
    for (int side = 0; side < 2; ++side)
        for (int way = 0; way < kWays; ++way)
            for (const bool waiting : {false, true}) {
                g_case = "record side " + std::to_string(side) + " way " + std::to_string(way) +
                         (waiting ? " waiting" : "");
                World w;
                auto& s = side == 0 ? w.g : w.m;
                w.open();
                const auto a0 = w.g.say("a0", w.now), b0 = w.m.say("b0", w.now);
                w.run(kMinute);
                const auto before = s.kv.flash;
                const auto a1 = w.g.say("a1", w.now), b1 = w.m.say("b1", w.now);
                w.run(kMinute);
                EXPECT(w.m.shown.size() == 2 && w.g.shown.size() == 2 && a0.number + 1 == a1.number &&
                       b0.number + 1 == b1.number);
                std::vector<Said> a, b;
                if (waiting) {
                    a.push_back({"a2", w.g.say("a2", w.now)});
                    b.push_back({"b2", w.m.say("b2", w.now)});
                }
                const std::string key = "ot_group_dst/s03";
                if (way == damaged) s.kv.flash.at(key)[20] ^= 1;
                if (way == lost) s.kv.flash.erase(key);
                if (way == older) s.kv.flash.at(key) = before.at(key);
                if (way == all_older) s.kv.flash = before;
                if (way == texts_lost)
                    for (auto it = s.kv.flash.begin(); it != s.kv.flash.end();)
                        it = it->first.find("dst") == std::string::npos ? s.kv.flash.erase(it) : std::next(it);
                const auto tags = w.g.d->counters().new_tags;
                const auto earlier = side == 0 ? tags : 0;
                s.start(w.now);
                w.run(25 * kHour, 20000);
                for (const auto* list : {&a, &b})
                    for (const auto& said : *list) {
                        auto& from = list == &a ? w.g : w.m;
                        auto& to = list == &a ? w.m : w.g;
                        const auto* text = from.text(said.sent);
                        EXPECT(to.times(said.text) <= 1);
                        if (text && text->state == TextState::delivered) EXPECT(to.times(said.text) == 1);
                        EXPECT(!text || text->state != TextState::waiting);
                    }
                // A board put back to an earlier record finds out with the next
                // text, which may fail for it, but is never wrongly delivered.
                const auto a3 = w.g.say("a3", w.now), b3 = w.m.say("b3", w.now);
                w.run(20 * kMinute);
                for (auto* from : {&w.g, &w.m}) {
                    const bool g = from == &w.g;
                    const auto* text = from->text(g ? a3 : b3);
                    const auto shown = (g ? w.m : w.g).times(g ? "a3" : "b3");
                    EXPECT(text && shown <= 1 && text->state != TextState::waiting);
                    EXPECT(text->state == TextState::delivered ? shown == 1 : text->reason == Reason::restarted);
                }
                works(w, kMinute, "after");
                works(w, kMinute, "and again");
                EXPECT(w.g.d->counters().new_tags + earlier - tags <= 2);
                const auto settled = w.g.d->counters().new_tags;
                w.run(30 * kHour, kMinute);
                EXPECT(w.g.d->counters().new_tags == settled);
            }
}

// The gateway's storage is put back, so a number it used comes again with other
// words. The link sends that frame four times, and the member's answer can fall
// between two of them: a text that was refused once is never taken after it.
void a_refused_text_comes_again() {
    for (const bool first : {false, true})  // put back to before the first text under the tag
        for (const bool crossing : {false, true})
            for (unsigned lost = 0; lost <= 6; ++lost)
                for (const auto air : {Air::frame_lost, Air::answer_lost}) {
                    g_case = std::string("refused again") + (first ? " first" : "") + (crossing ? " crossing" : "") +
                             " lost " + std::to_string(lost) + (air == Air::frame_lost ? " frame" : " answer");
                    World w;
                    w.crossing = crossing;
                    w.open();
                    if (!first) {
                        (void)w.g.say("a0", w.now);
                        w.run(kMinute);
                    }
                    const auto before = w.g.kv.flash;
                    (void)w.g.say("a1", w.now);
                    (void)w.g.say("a2", w.now);
                    w.run(kMinute);
                    EXPECT(w.m.times("a1") == 1 && w.m.times("a2") == 1);
                    w.g.kv.flash = before;
                    w.g.start(w.now);
                    if (lost) w.faults[w.rounds + lost] = air;
                    const auto again = w.g.say("other words", w.now);
                    EXPECT(again.status == Status::ok);
                    w.run(kHour, 5000);
                    const auto* text = w.g.text(again);
                    EXPECT(text && text->state == TextState::failed && text->reason == Reason::restarted);
                    EXPECT(w.m.times("other words") == 0 && w.g.d->counters().new_tags == 1);
                    // Sent again it is seen once.
                    works(w, kMinute, "after");
                    const auto once_more = w.g.say("other words", w.now);
                    w.run(5 * kMinute);
                    EXPECT(w.g.text(once_more)->state == TextState::delivered && w.m.times("other words") == 1);
                }
}

// "Does not fit", frame by frame.
void what_does_not_fit() {
    const auto text = [](std::uint32_t tag, std::uint32_t number, const std::string& words) {
        std::vector<std::uint8_t> out(wire::kMostPlaintext);
        out.resize(wire::encode(wire::Text{tag, number, reinterpret_cast<const std::uint8_t*>(words.data()), words.size()},
                                out.data(), out.size()));
        return out;
    };
    const auto give = [](World& w, Side& s, const std::vector<std::uint8_t>& frame) {
        return s.d->admit(3, s.place, frame.data(), frame.size(), w.now);
    };
    for (const bool gateway : {true, false}) {
        g_case = gateway ? "fit at the gateway" : "fit at the member";
        World w;
        w.open();
        w.collecting = false;
        auto& s = gateway ? w.g : w.m;
        const auto tag = s.state().tag;
        EXPECT(give(w, s, text(tag, 3, "three")) && s.state().last_in == 3);
        EXPECT(s.d->next_received(0)->skipped == 2);
        const auto kept = s.kv.flash;
        EXPECT(give(w, s, text(tag, 3, "three")) && s.d->counters().repeated == 1);  // confirmed, not kept twice
        EXPECT(s.kv.flash == kept);
        // Another tag changes nothing but what is due.
        EXPECT(!give(w, s, text(tag ^ 1, 4, "four")) && s.kv.flash == kept && s.state().tag == tag);
        w.now += 2 * kMinute;
        EXPECT(s.d->next(3, s.place, w.now)->kind == (gateway ? wire::kNotice : wire::kAnswer));
        for (const bool lower : {true, false}) {
            World x;
            x.open();
            x.collecting = false;
            auto& t = gateway ? x.g : x.m;
            const auto first = t.state().tag;
            EXPECT(give(x, t, text(first, 3, "three")));
            EXPECT(!give(x, t, lower ? text(first, 2, "two") : text(first, 3, "THREE")));
            EXPECT(t.d->counters().misfits == 1 && t.d->store().waiting_from(t.place.chat) == 1);
            if (gateway) {
                EXPECT(t.state().tag != first && t.state().last_in == 0 && t.state().answer == AnswerState::unknown);
            } else {
                EXPECT(t.state().tag == first && t.state().misfit);
                EXPECT(t.d->next(3, t.place, x.now));  // said at once
                // Said until confirmed, through a restart.
                t.start(x.now);
                EXPECT(t.state().misfit);
                const auto out = t.d->next(3, t.place, x.now);
                wire::Answer answer{};
                EXPECT(out && wire::decode(out->plain.data(), out->size, answer) && answer.misfit &&
                       !answer.new_record && answer.tag == first);
                // Nothing more under this tag, confirmed or not; a text asks
                // for the word again, and the same notice changes nothing.
                t.d->started(3);
                t.d->finished(3, x.now, true, x.now);
                EXPECT(!give(x, t, text(first, 9, "nine")) && !give(x, t, text(first, 3, "three")));
                x.now += 2 * kMinute;
                EXPECT(t.d->next(3, t.place, x.now));
                std::vector<std::uint8_t> same(wire::kNoticePlaintext);
                EXPECT(wire::encode(wire::Notice{true, true, false, first}, same.data(), same.size()) == same.size());
                EXPECT(give(x, t, same) && t.state().misfit && !give(x, t, text(first, 9, "nine")));
                EXPECT(t.d->store().waiting_from(t.place.chat) == 1);
            }
            x.collecting = true;
            works(x, 10 * kMinute, "fits again");
        }
    }
    // "Did not fit" makes a new tag also when this board knows of no text under
    // the present one; said again about the old tag it changes nothing.
    {
        g_case = "misfit answer";
        World w;
        w.open();
        std::vector<std::uint8_t> frame(wire::kAnswerPlaintext);
        const auto tag = w.g.state().tag;
        EXPECT(wire::encode(wire::Answer{AnswerState::ready, false, tag, true}, frame.data(), frame.size()) == frame.size());
        EXPECT(!w.g.state().used && give(w, w.g, frame) && w.g.state().tag != tag);
        const auto next = w.g.state().tag;
        EXPECT(!give(w, w.g, frame) && w.g.state().tag == next && w.g.d->counters().new_tags == 2);
    }
    // "My record is new" makes a new tag only after a text went under this one.
    g_case = "new record";
    World w;
    w.open();
    std::vector<std::uint8_t> frame(wire::kAnswerPlaintext);
    const auto answer = [&](std::uint32_t tag) {
        EXPECT(wire::encode(wire::Answer{AnswerState::ready, true, tag}, frame.data(), frame.size()) == frame.size());
        return give(w, w.g, frame);
    };
    const auto tag = w.g.state().tag;
    EXPECT(answer(tag) && w.g.state().tag == tag);
    EXPECT(!answer(0) && !answer(tag ^ 1) && w.g.state().tag == tag && w.g.state().answer == AnswerState::ready);
    // A text on its way is not one that went.
    const auto sent = w.g.say("one", w.now);
    EXPECT(answer(tag) && w.g.state().tag == tag && w.g.text(sent)->state == TextState::waiting);
    w.run(2 * kMinute);
    EXPECT(w.g.text(sent)->state == TextState::delivered);
    const auto two = w.g.say("two", w.now);
    EXPECT(answer(tag) && w.g.state().tag != tag);
    EXPECT(w.g.text(two)->state == TextState::failed && w.g.text(two)->reason == Reason::restarted);
}

// A reason that comes up while a notice or an answer is on its way is not
// settled by that one's confirmation.
void said_again_when_it_changed() {
    g_case = "answer overtaken";
    const auto text = [](std::uint32_t tag, std::uint32_t number) {
        std::vector<std::uint8_t> out(wire::kMostPlaintext);
        out.resize(wire::encode(wire::Text{tag, number, hi(), 2}, out.data(), out.size()));
        return out;
    };
    World w;
    w.open();
    const auto tag = w.m.state().tag;
    const auto take = [&](Side& s, const std::vector<std::uint8_t>& f) {
        return s.d->admit(3, s.place, f.data(), f.size(), w.now);
    };
    w.now += 2 * kMinute;
    EXPECT(take(w.m, text(tag, 5)) && !take(w.m, text(tag ^ 1, 6)));  // asked: an ordinary answer is due
    auto out = w.m.d->next(3, w.m.place, w.now);
    wire::Answer answer{};
    EXPECT(out && wire::decode(out->plain.data(), out->size, answer) && !answer.misfit);
    w.m.d->started(3);
    EXPECT(!take(w.m, text(tag, 4)) && w.m.state().misfit);
    w.m.d->finished(3, w.now, true, w.now);
    out = w.m.d->next(3, w.m.place, w.now);
    EXPECT(out && wire::decode(out->plain.data(), out->size, answer) && answer.misfit);

    g_case = "notice overtaken";
    World x;
    x.open();
    x.now += 2 * kMinute;
    EXPECT(!take(x.g, text(x.g.state().tag ^ 1, 1)));
    out = x.g.d->next(3, x.g.place, x.now);
    EXPECT(out && out->kind == wire::kNotice);
    x.g.d->started(3);
    EXPECT(!take(x.g, text(x.g.state().tag ^ 1, 1)));
    x.g.d->finished(3, x.now, true, x.now);
    x.now += 2 * kMinute;
    out = x.g.d->next(3, x.g.place, x.now);
    EXPECT(out && out->kind == wire::kNotice);
}

void each_end() {
    struct End {
        Standing standing;
        bool used;
        std::uint8_t join;
        Reason reason;
    };
    for (const auto& end : {End{Standing::removed, true, 1, Reason::removed}, End{Standing::ended, true, 1, Reason::ended},
                            End{Standing::present, false, 1, Reason::removed},
                            End{Standing::present, true, 2, Reason::removed}})
        for (const bool gateway : {true, false}) {
            g_case = "end " + std::to_string(static_cast<int>(end.reason)) + (gateway ? " gateway" : " member") +
                     " used " + std::to_string(end.used) + " join " + std::to_string(end.join);
            World w;
            w.open();
            auto& s = gateway ? w.g : w.m;
            auto& other = gateway ? w.m : w.g;
            const auto old_chat = s.place.chat;
            const auto tag = s.state().tag;
            const auto waiting = s.say("last words", w.now);
            (void)other.say("from the other", w.now);
            const auto theirs = other.d->next(3, other.place, w.now);
            EXPECT(waiting.status == Status::ok && theirs);
            s.place.standing = end.standing;
            s.place.used = end.used;
            s.place.chat.join.fill(end.join);
            // At once, before the records follow.
            EXPECT(!s.d->next(3, s.place, w.now));
            EXPECT(!s.d->admit(3, s.place, theirs->plain.data(), theirs->size, w.now));
            s.sync(w.now);
            const auto* text = s.d->sent(old_chat, tag, waiting.number);
            EXPECT(text && text->state == TextState::failed && text->reason == end.reason && text->size == 0);
            for (const auto& record : s.kv.flash) {
                const std::string bytes(record.second.begin(), record.second.end());
                EXPECT(bytes.find("last words") == std::string::npos);
            }
            EXPECT(!s.d->admit(3, s.place, theirs->plain.data(), theirs->size, w.now) && s.shown.empty());
            if (end.join == 2) {
                // Joined again: a new, empty chat with a new tag.
                other.place.chat.join.fill(2);
                works(w, 5 * kMinute, "joined again");
                EXPECT(w.g.state().tag != tag && w.m.times("last words") == 0 && w.g.times("last words") == 0);
                EXPECT(w.m.shown.back().number == 1 && w.g.shown.back().number == 1);
            } else {
                EXPECT(!s.has_state() && s.say("more", w.now).status == Status::missing);
                s.start(w.now);  // and stays so
                EXPECT(!s.has_state() && !s.d->next(3, s.place, w.now + kHour));
            }
        }
    // No roster (trust stopped): nothing in or out, nothing ended.
    g_case = "no roster";
    World w;
    w.open();
    const auto waiting = w.m.say("held", w.now);
    w.m.place.standing = Standing::unknown;
    w.sync();
    EXPECT(!w.m.d->next(3, w.m.place, w.now) && w.m.text(waiting)->state == TextState::waiting);
    EXPECT(w.m.say("no", w.now).status == Status::missing);
    // Cleared.
    EXPECT(w.g.say("uncollected", w.now).status == Status::ok);
    EXPECT(w.m.d->forget(7) && w.m.kv.flash.size() == 1);  // the board's own record
    EXPECT(!w.m.d->holds_received(7));
}

// The person turns private texts off and on again on their own board.
void turned_off() {
    g_case = "turned off";
    World w;
    w.open();
    const auto tag = w.m.state().tag;
    EXPECT(w.m.d->info(w.m.place.chat)->can_send && !w.m.d->info(w.m.place.chat)->off);
    const auto theirs = w.g.say("not wanted", w.now), mine = w.m.say("never mind", w.now);
    const auto on_its_way = w.g.d->next(3, w.g.place, w.now);
    EXPECT(w.m.d->turn(w.m.place.chat, true) == Status::ok);
    // At once, before the server knows.
    EXPECT(w.m.text(mine)->state == TextState::failed && w.m.text(mine)->reason == Reason::off);
    EXPECT(!w.m.d->admit(3, w.m.place, on_its_way->plain.data(), on_its_way->size, w.now));
    EXPECT(w.m.say("x", w.now).status == Status::refused && w.m.d->info(w.m.place.chat)->off &&
           !w.m.d->info(w.m.place.chat)->can_send);
    // It is said through lost confirmations and a restart.
    w.apart = true;
    w.run(kMinute);
    w.m.start(w.now);
    EXPECT(w.m.state().turned_off && w.g.state().answer == AnswerState::ready);
    w.apart = false;
    w.g.place.heard_at = w.m.place.heard_at = w.now;
    w.run(15 * kMinute);
    EXPECT(w.g.state().answer == AnswerState::off && w.g.text(theirs)->reason == Reason::off);
    EXPECT(w.g.say("x", w.now).status == Status::refused && w.m.shown.empty() && w.g.shown.empty());
    EXPECT(w.g.d->info(w.g.place.chat)->answer == AnswerState::off);
    // Quiet then, and kept over the day's notice and a new chat tag.
    const auto rounds = w.rounds;
    w.run(20 * kHour, kMinute);
    EXPECT(w.rounds == rounds);
    w.g.kv.flash.erase("ot_group_dst/s03");
    w.g.start(w.now);
    w.run(kHour, kMinute);
    EXPECT(w.g.state().tag != tag && w.m.state().tag == w.g.state().tag && w.m.state().turned_off &&
           w.g.state().answer == AnswerState::off);
    // A failed save changes nothing.
    w.m.kv.cut_at = 1;
    EXPECT(w.m.d->turn(w.m.place.chat, false) == Status::uncertain);
    w.m.start(w.now);
    EXPECT(w.m.state().turned_off);
    EXPECT(w.m.d->turn(w.m.place.chat, false) == Status::ok && w.m.d->turn(w.m.place.chat, false) == Status::ok);
    works(w, 5 * kMinute, "on again");
    // Changed back while the first word was on its way: the last one counts.
    EXPECT(w.m.d->turn(w.m.place.chat, true) == Status::ok);
    const auto word = w.m.d->next(3, w.m.place, w.now);
    w.m.d->started(3);
    EXPECT(word && w.m.d->turn(w.m.place.chat, false) == Status::ok);
    EXPECT(w.g.d->admit(3, w.g.place, word->plain.data(), word->size, w.now));
    w.m.d->finished(3, w.now, true, w.now);
    works(w, 5 * kMinute, "back at once");
    // Said unheard for a while, then changed: at once, not after the next wait.
    w.apart = true;
    EXPECT(w.m.d->turn(w.m.place.chat, true) == Status::ok);
    w.run(3 * kMinute);
    EXPECT(!w.m.d->next(3, w.m.place, w.now));
    EXPECT(w.m.d->turn(w.m.place.chat, false) == Status::ok && w.m.d->next(3, w.m.place, w.now));
    w.apart = false;
    works(w, 5 * kMinute, "heard again");
    // Only while the board holds a roster that names the server.
    w.m.place.standing = Standing::unknown;
    w.sync();
    EXPECT(w.m.d->turn(w.m.place.chat, true) == Status::missing && !w.m.state().turned_off);
    w.m.place.standing = Standing::present;
    w.sync();
    // Only the member's own board, and only while there is a chat.
    EXPECT(w.g.d->turn(w.g.place.chat, true) == Status::refused);
    w.m.place.standing = Standing::removed;
    w.sync();
    EXPECT(w.m.d->turn(w.m.place.chat, true) == Status::missing);
}

void the_server_goes_away() {
    g_case = "server off";
    World w;
    w.open();
    EXPECT(w.g.d->set_server(false));
    const auto waiting = w.m.say("for later", w.now);
    // Not confirmed while it is off; the member hears so.
    const auto out = w.m.d->next(3, w.m.place, w.now);
    EXPECT(out && out->kind == wire::kText && !w.g.d->admit(3, w.g.place, out->plain.data(), out->size, w.now));
    w.run(5 * kMinute);
    EXPECT(!w.m.state().notice_on && w.m.say("now", w.now).status == Status::refused);
    EXPECT(w.m.text(waiting)->state == TextState::waiting && w.g.shown.empty());
    EXPECT(w.g.say("now", w.now).status == Status::refused);
    w.g.start(w.now);  // kept through a restart
    const auto rounds = w.rounds;
    w.run(26 * kHour, kMinute);
    EXPECT(w.rounds == rounds && !w.g.d->store().board().server_on);  // and nothing more is said
    EXPECT(w.m.text(waiting)->reason == Reason::expired);
    const auto again = w.g.d->set_server(true);
    EXPECT(again);
    works(w, 5 * kMinute, "on again");
    // Whoever may have been told "on" is told "off", also when that was not confirmed.
    World x;
    x.faults[1] = Air::answer_lost;
    x.step();
    EXPECT(x.m.state().notice_on && !x.g.state().notice_known && x.g.state().maybe_on);
    x.g.start(x.now);
    EXPECT(x.g.d->set_server(false));
    x.run(5 * kMinute);
    EXPECT(!x.m.state().notice_on);
    // A gateway's board that now runs a phone build: its records are still
    // there, but it is nobody's server.
    World y;
    y.open();
    EXPECT(y.m.say("to the old server", y.now).status == Status::ok);
    const auto late = y.m.d->next(3, y.m.place, y.now);
    y.g.gateway = false;
    y.g.start(y.now);
    EXPECT(late && y.g.has_state() && y.g.d->store().board().server_on);
    EXPECT(!y.g.d->admit(3, y.g.place, late->plain.data(), late->size, y.now) && !y.g.d->next_received(0));
    EXPECT(y.g.say("no", y.now).status == Status::refused && !y.g.d->next(3, y.g.place, y.now + 25 * kHour));
    // A member of a group without a server never says a word.
    Side member{false};
    member.start(1000);
    EXPECT(!member.d->next(3, member.place, 1000) && !member.d->next(3, member.place, 25 * kHour));
    // Never on: nobody hears anything, and nothing is made.
    Side quiet{true};
    quiet.start(1000);
    EXPECT(!quiet.has_state() && quiet.kv.commits == 0 && !quiet.d->next(3, quiet.place, 1000));
    // A board that is no gateway neither tells nor takes.
    Side phone{true};
    phone.gateway = false;
    phone.start(1000);
    phone.place.administrator = true;
    phone.sync(1000);
    EXPECT(!phone.d->set_server(true) && !phone.has_state());
    const auto text = w.m.say("to a phone", w.now);
    const auto frame = w.m.d->next(3, w.m.place, w.now);
    EXPECT(text.status == Status::ok && frame && !phone.d->admit(3, phone.place, frame->plain.data(), frame->size, 1000));
}

void older_boards_and_apps() {
    g_case = "older board";
    World w;
    w.old_member = true;
    w.g.place.heard_at = w.now;
    const auto start = w.now;
    std::vector<std::uint64_t> at;
    while (w.now < start + 50 * kHour) {
        const auto before = w.rounds;
        const auto begins = w.now;
        w.step(5000);
        w.g.place.heard_at = w.now;  // near, and sending positions
        if (w.rounds != before) at.push_back((begins - start) / kMinute);
    }
    // At once, after 1, 2 and 5 minutes, then once a day.
    EXPECT(at.size() == 6 && at[1] >= 1 && at[1] <= 2 && at[2] - at[1] >= 2 && at[2] - at[1] <= 3 &&
           at[3] - at[2] >= 5 && at[3] - at[2] <= 6 && at[4] - at[3] >= 24 * 60 && at[4] - at[3] <= 24 * 60 + 2);
    EXPECT(w.g.d->info(w.g.place.chat)->answer == AnswerState::unknown);
    EXPECT(w.g.say("x", w.now).status == Status::refused);
    // Asked again after an update of that board.
    w.old_member = false;
    EXPECT(w.g.d->check(w.g.place.chat, w.now) == Status::ok && w.g.d->check(w.g.place.chat, w.now) == Status::busy);
    w.run(kMinute);
    EXPECT(w.g.state().answer == AnswerState::ready);

    g_case = "older app";
    EXPECT(w.m.d->set_app(false));
    w.run(kMinute);
    EXPECT(w.g.state().answer == AnswerState::app_cannot && w.g.say("x", w.now).status == Status::refused);
    w.m.start(w.now);  // what the last app could do is kept
    EXPECT(!w.m.d->store().board().app_can);
    EXPECT(w.m.d->set_app(true));
    works(w, kMinute, "newer app");

    // Back to older firmware: heard, but three rounds go unanswered.
    g_case = "went back";
    const auto lost = w.g.say("into the void", w.now);
    w.old_member = true;
    const auto begin = w.now;
    std::size_t texts = w.kinds.size();
    while (w.g.state().answer == AnswerState::ready && w.now < begin + 2 * kHour) {
        w.g.place.heard_at = w.now;
        w.step(5000);
    }
    texts = w.kinds.size() - texts;
    EXPECT(texts == 3 && w.g.state().answer == AnswerState::unknown);
    w.run(kHour);
    EXPECT(w.kinds.back() == wire::kNotice && w.g.text(lost)->state == TextState::waiting);
    w.old_member = false;
    w.g.place.heard_at = w.now;
    w.run(kHour);
    EXPECT(w.m.times("into the void") == 1);
    // Out of range is not "went back": no round is counted while unheard.
    g_case = "out of range";
    const auto far = w.g.say("far", w.now);
    w.apart = true;
    w.run(6 * kHour, 20000);
    EXPECT(w.g.state().answer == AnswerState::ready && w.g.text(far)->state == TextState::waiting);
    w.apart = false;
    w.g.place.heard_at = w.now;
    w.run(kMinute);
    EXPECT(w.m.times("far") == 1);
}

// Found by the review of the rules as code.
void a_member_that_was_away() {
    g_case = "away at first";
    World w;
    w.apart = true;
    w.run(3 * kHour, 10000);
    w.apart = false;
    w.g.place.heard_at = w.now;
    works(w, 2 * kMinute, "back");
    // Back, but its first round after that is lost too.
    World again;
    again.apart = true;
    again.run(3 * kHour, 10000);
    again.g.place.heard_at = again.now;
    again.run(kMinute);
    again.apart = false;
    again.run(15 * kMinute);
    EXPECT(again.g.state().answer == AnswerState::ready);

    g_case = "damaged while away";
    World d;
    d.open();
    d.apart = true;
    d.m.kv.flash.at("ot_group_dst/s03")[20] ^= 1;
    d.m.start(d.now);
    d.run(3 * kHour, 10000);
    d.apart = false;
    d.m.place.heard_at = d.g.place.heard_at = d.now;
    works(d, 5 * kMinute, "repaired");
}

// A value that changes and changes back, while the word of the first change
// arrived without its confirmation.
void changed_and_back() {
    for (const bool restart : {false, true})
        for (const bool server : {true, false}) {
            g_case = std::string("changed back ") + (server ? "server" : "app") + (restart ? " restart" : "");
            World w;
            w.open();
            const auto set = [&](bool on) { return server ? w.g.d->set_server(on) : w.m.d->set_app(on); };
            EXPECT(set(false));
            w.faults[w.rounds + 1] = Air::answer_lost;
            w.step();
            EXPECT(server ? !w.m.state().notice_on : w.g.state().answer == AnswerState::app_cannot);
            if (restart) (server ? w.g : w.m).start(w.now);
            EXPECT(set(true));
            works(w, 5 * kMinute, "and back");
        }
}

// One member confirms nothing and answers all the time; 19 others wait.
void a_greedy_member() {
    g_case = "greedy";
    Side g{true};
    EXPECT(g.d == nullptr);
    std::uint64_t now = 1000;
    g.d = std::make_unique<ServerDirect>(g.kv, g.kv, g.kv, true, &Side::random, &g);
    ServerDirect::Places places{};
    for (std::size_t i = 0; i < places.size(); ++i) {
        places[i] = g.place;
        places[i].chat.peer.fill(static_cast<std::uint8_t>(i + 1));
    }
    g.d->sync(places, now);
    EXPECT(g.d->set_server(true));
    std::vector<unsigned> asked(places.size());
    std::uint64_t answered = 0;
    const auto commits = g.kv.commits;
    while (now < 24 * kHour) {
        now += 1000;
        g.d->sync(places, now);
        if (now - answered >= 20000) {
            answered = now;
            places[0].heard_at = now;
            std::array<std::uint8_t, 16> plain{};
            const auto size = wire::encode(wire::Answer{AnswerState::ready, false, g.d->store().state(0).tag},
                                           plain.data(), plain.size());
            EXPECT(size != 0);
            (void)g.d->admit(0, places[0], plain.data(), size, now);
        }
        for (std::size_t i = 0; i < places.size(); ++i) {
            const auto out = g.d->next(i, places[i], now);
            if (!out) continue;
            g.d->started(i);
            ++asked[i];
            now += i == 0 ? 20000 : 1000;
            if (i != 0) places[i].heard_at = now;
            g.d->finished(i, places[i].heard_at, i != 0, now);
        }
    }
    for (std::size_t i = 1; i < places.size(); ++i) EXPECT(asked[i] >= 1);
    EXPECT(asked[0] <= 24 * 6 * 2 + 4);
    EXPECT(g.kv.commits - commits <= 200);
}

// Whoever waits for the one extra round goes before a member that had it.
void turns_for_a_round() {
    g_case = "turns";
    Side g{true};
    g.d = std::make_unique<ServerDirect>(g.kv, g.kv, g.kv, true, &Side::random, &g);
    ServerDirect::Places places{};
    for (std::size_t i = 0; i < 2; ++i) {
        places[i] = g.place;
        places[i].chat.peer.fill(static_cast<std::uint8_t>(i + 1));
    }
    std::uint64_t now = 1000;
    g.d->sync(places, now);
    EXPECT(g.d->set_server(true));
    g.d->sync(places, now);
    EXPECT(g.d->next(0, places[0], now));
    g.d->started(0);
    EXPECT(!g.d->next(1, places[1], now));  // one at a time
    now += 20000;
    g.d->finished(0, now, false, now);
    now += 20000;
    EXPECT(!g.d->next(1, places[1], now));  // the gap
    now += 41000;
    EXPECT(!g.d->next(0, places[0], now) && g.d->next(1, places[1], now));
    // One that stopped asking holds nobody up.
    g.d->started(1);
    g.d->finished(1, now, false, now);
    EXPECT(!g.d->next(0, places[0], now));
    now += 5 * kMinute;
    EXPECT(g.d->next(1, places[1], now));
}

void cleared_after_a_failure() {
    for (const bool sender : {true, false}) {
        g_case = sender ? "cleared, sender" : "cleared, receiver";
        World w;
        w.open();
        auto& s = sender ? w.g : w.m;
        // The text is kept; the record of its number is not.
        const auto first = w.g.d->send(w.g.place.chat, 0, hi(), 2, w.now);
        EXPECT(first.status == Status::ok);
        if (sender) {
            w.run(kMinute);
            s.kv.cut_at = 2;
            EXPECT(w.g.say("one", w.now).status == Status::uncertain);
        } else {
            const auto out = w.g.d->next(3, w.g.place, w.now);
            s.kv.cut_at = 2;
            EXPECT(out && !w.m.d->admit(3, w.m.place, out->plain.data(), out->size, w.now));
        }
        s.kv.dead = false;
        s.kv.cut_at = 0;
        EXPECT(s.d->forget(99));  // another group
        if (sender) {
            const auto two = w.g.say("two", w.now);
            EXPECT(two.status == Status::ok && two.number == 3);
        }
        w.run(5 * kMinute);
        EXPECT(w.m.times("hi") == 1 && (!sender || (w.m.times("one") == 1 && w.m.times("two") == 1)));
    }
    // At once, though the last try to read the records failed just now.
    g_case = "cleared, unreadable";
    World u;
    u.open();
    u.m.kv.dead = true;
    u.m.d = std::make_unique<ServerDirect>(u.m.kv, u.m.kv, u.m.kv, false, &Side::random, &u.m);
    u.m.sync(u.now);
    EXPECT(!u.m.d->forget(7));
    u.m.kv.dead = false;
    EXPECT(u.m.d->forget(7) && !u.m.has_state());
    // The serials go on, also when the received texts are gone.
    g_case = "serials";
    World w;
    w.collecting = false;
    w.open();
    for (int i = 0; i < 3; ++i) EXPECT(w.g.say("t" + std::to_string(i), w.now).status == Status::ok);
    w.run(kMinute);
    auto state = w.m.state();
    state.from_serial = 9;
    delivery::ServerDirectStore store(w.m.kv, w.m.kv, w.m.kv);
    EXPECT(store.load() && store.save_state(3, state) == delivery::ServerDirectStore::Result::ok);
    delivery::ServerDirectStore after(w.m.kv, w.m.kv, w.m.kv);
    EXPECT(after.load() && after.next_serial() == 9);
}

// Losses, restarts, cuts, a server and an app that come and go, in any order.
// Afterwards the boards agree within half an hour, and every text went once
// or is said to have failed.
void any_order() {
    for (std::uint32_t seed = 1; seed <= 300; ++seed) {
        g_case = "seed " + std::to_string(seed);
        std::uint32_t state = seed * 2654435761U;
        const auto draw = [&](std::uint32_t below) {
            state ^= state << 13U;
            state ^= state >> 17U;
            state ^= state << 5U;
            return state % below;
        };
        World w;
        w.crossing = seed % 2 == 0;
        const auto loss = draw(60);
        std::vector<Said> a, b;
        for (int i = 0; i < 120; ++i) {
            for (unsigned n = 1; n <= 4; ++n)
                if (draw(100) < loss) w.faults[w.rounds + n] = draw(2) ? Air::frame_lost : Air::answer_lost;
            auto& side = draw(2) ? w.g : w.m;
            switch (draw(13)) {
            case 0: (void)w.g.d->set_server(!w.g.d->store().board().server_on); break;
            case 1: (void)w.m.d->set_app(!w.m.d->store().board().app_can); break;
            case 2: side.start(w.now); break;
            case 3:
                side.kv.cut_at = 1 + draw(3);
                side.kv.cut_after = draw(2) != 0;
                break;
            case 4: w.apart = !w.apart; break;
            case 5:
            case 6:
            case 7: {
                auto& list = side.gateway ? a : b;
                const auto text = (side.gateway ? "a" : "b") + std::to_string(i);
                const auto sent = side.say(text, w.now);
                if (sent.status == Status::ok) list.push_back({text, sent});
                break;
            }
            case 8: (void)w.m.d->turn(w.m.place.chat, draw(2) != 0); break;
            default: break;
            }
            w.revive();
            w.run((1 + draw(8)) * 30000, 10000);
        }
        w.faults.clear();
        w.apart = false;
        w.g.kv.cut_at = w.m.kv.cut_at = 0;
        EXPECT(w.g.d->set_server(true) && w.m.d->set_app(true));
        w.sync();
        (void)w.m.d->turn(w.m.place.chat, false);
        w.g.place.heard_at = w.m.place.heard_at = w.now;
        w.run(30 * kMinute, 10000);
        works(w, 5 * kMinute, "at last");
        for (const auto* list : {&a, &b}) {
            auto& from = list == &a ? w.g : w.m;
            auto& to = list == &a ? w.m : w.g;
            for (const auto& said : *list) {
                const auto* text = from.text(said.sent);
                EXPECT(to.times(said.text) <= 1);
                // A finished one may have made room; a waiting one never does.
                EXPECT(!text || text->state != TextState::waiting);
                EXPECT(!text || text->state != TextState::delivered || to.times(said.text) == 1);
            }
        }
    }
}

void waits() {
    g_case = "waits";
    World w;
    w.open();
    w.apart = true;
    (void)w.g.say("far", w.now);
    std::vector<std::uint64_t> at;
    const auto start = w.now;
    const auto until = [&](std::uint64_t end, bool heard) {
        while (w.now < start + end) {
            const auto before = w.rounds;
            const auto begins = w.now;
            if (heard) w.g.place.heard_at = w.now;
            w.now += 5000;
            w.g.sync(w.now);
            w.round(w.g, w.m);
            if (w.rounds != before) at.push_back((begins - start) / 1000);
        }
    };
    until(3 * kHour, false);
    // 1, 2, 5 minutes, then 30 because it is silent (a round lasts 20 s).
    EXPECT(at.size() >= 6);
    const auto gap = [&](std::size_t i) { return at[i] - at[i - 1]; };
    EXPECT(gap(1) >= 80 && gap(1) <= 95 && gap(2) >= 140 && gap(2) <= 155 && gap(3) >= 320 && gap(3) <= 335);
    EXPECT(gap(5) >= 1820 && gap(5) <= 1835);
    // Heard all the time, but never answering: at most one try brought forward
    // in 10 minutes. (Its notice is due after three; that counts the same.)
    at.clear();
    until(6 * kHour, true);
    for (std::size_t i = 1; i < at.size(); ++i) EXPECT(gap(i) >= 60);
    EXPECT(at.size() <= 3 * 6 * 2);
}

void no_room() {
    for (const bool gateway : {true, false}) {
        g_case = gateway ? "gateway full" : "member full";
        World w;
        w.open();
        auto& full = gateway ? w.g : w.m;
        auto& sender = gateway ? w.m : w.g;
        w.collecting = false;
        std::vector<ServerDirect::Sent> sent;
        for (int i = 0; i < 4; ++i) sent.push_back(sender.say("t" + std::to_string(i), w.now));
        w.run(kMinute);
        for (int i = 4; i < 7; ++i) sent.push_back(sender.say("t" + std::to_string(i), w.now));
        w.run(10 * kMinute);
        EXPECT(full.d->store().waiting_from(full.place.chat) == 4 && sender.text(sent[4])->state == TextState::waiting);
        EXPECT(gateway ? sender.state().notice_no_room : sender.state().answer == AnswerState::no_room);
        // The other direction goes on.
        const auto back = full.say("back", w.now);
        w.run(kMinute);
        EXPECT(back.status == Status::ok && full.text(back)->state == TextState::delivered);
        // No tries meanwhile, except one after half an hour.
        auto rounds = w.rounds;
        w.run(15 * kMinute);
        EXPECT(w.rounds == rounds);
        w.run(45 * kMinute);
        EXPECT(w.rounds - rounds >= 1 && w.rounds - rounds <= 2);
        // Room again: said, and all come in order.
        w.collecting = true;
        sender.collect();
        w.run(10 * kMinute);
        EXPECT(full.shown.size() == 7);
        for (int i = 0; i < 7; ++i) EXPECT(full.shown[i].text == "t" + std::to_string(i) && full.shown[i].skipped == 0);
        // The word lost for good (put back as if never heard): one try finds out.
        w.run(5 * kMinute);
        auto& flash = sender.kv.flash;
        delivery::ServerDirectStore store{sender.kv, sender.kv, sender.kv};
        EXPECT(store.load());
        auto state = store.state(3);
        (gateway ? state.notice_no_room : state.maybe_on) = true;
        if (!gateway) state.answer = AnswerState::no_room;
        EXPECT(store.save_state(3, state) == delivery::ServerDirectStore::Result::ok && !flash.empty());
        sender.start(w.now);
        const auto late = sender.say("late", w.now);
        EXPECT(late.status == Status::ok);
        w.run(35 * kMinute);
        EXPECT(sender.text(late)->state == TextState::delivered);
    }
}

void many_members() {
    g_case = "many members";
    // One gateway, 20 old boards: one notice round at a time, 30 s apart.
    Side g{true};
    std::uint64_t now = 1000;
    ServerDirect::Places places{};
    for (std::size_t i = 0; i < places.size(); ++i) {
        places[i] = g.place;
        places[i].chat.group = 1 + i / 5;
        places[i].chat.peer.fill(static_cast<std::uint8_t>(i + 1));
    }
    g.start(now);
    g.d->sync(places, now);
    EXPECT(g.d->set_server(true));
    std::array<unsigned, 20> asked{};
    std::uint64_t free_at = 0;
    for (; now < 6 * kHour; now += 1000) {
        g.d->sync(places, now);
        for (std::size_t i = 0; i < places.size(); ++i) {
            const auto out = g.d->next(i, places[i], now);
            if (!out) continue;
            EXPECT(out->kind == wire::kNotice && out->extra && now >= free_at);
            g.d->started(i);
            for (std::size_t j = 0; j < places.size(); ++j) EXPECT(!g.d->next(j, places[j], now));
            now += 20000;
            g.d->finished(i, now, false, now);
            free_at = now + ServerDirect::kRoundGapMs;
            ++asked[i];
        }
    }
    for (const auto n : asked) EXPECT(n == 4);  // each got its turns
    std::map<std::uint32_t, int> tags;
    for (std::size_t i = 0; i < places.size(); ++i) ++tags[g.d->store().state(i).tag];
    EXPECT(tags.size() == 20 && tags.count(0) == 0);

    // 16 places for all: a waiting text is never pushed out.
    g_case = "places";
    delivery::ServerDirectStore store{g.kv, g.kv, g.kv};
    EXPECT(store.load());
    for (std::size_t i = 0; i < 20; ++i) {
        auto s = store.state(i);
        s.answer = AnswerState::ready;
        s.notice_known = s.notice_on = s.notice_server = s.ever_answered = true;
        EXPECT(store.save_state(i, s) == delivery::ServerDirectStore::Result::ok);
    }
    g.d = std::make_unique<ServerDirect>(g.kv, g.kv, g.kv, true, &Side::random, &g);
    g.d->sync(places, now);
    const auto say = [&](std::size_t i) { return g.d->send(places[i].chat, 0, hi(), 2, now); };
    for (std::size_t i = 0; i < 16; ++i) EXPECT(say(i / 4).status == Status::ok);
    EXPECT(say(0).status == Status::full && say(5).status == Status::full);
    const auto tag = g.d->store().state(1).tag;
    EXPECT(g.d->cancel(places[1].chat, tag, 2) == Status::ok);
    EXPECT(g.d->sent(places[1].chat, tag, 2)->reason == Reason::cancelled);
    EXPECT(say(5).status == Status::full);  // its result was not taken yet
    EXPECT(!g.d->reported(places[1].chat, tag, 1) && g.d->reported(places[1].chat, tag, 2));
    EXPECT(say(5).status == Status::ok && g.d->sent(places[1].chat, tag, 2) == nullptr);
    EXPECT(g.d->sent(places[0].chat, g.d->store().state(0).tag, 1)->state == TextState::waiting);
    // Received ones: four from one member, then the others still have room.
    for (std::uint32_t n = 1; n <= 5; ++n) {
        std::array<std::uint8_t, wire::kMostPlaintext> plain{};
        const auto size = wire::encode(wire::Text{tag, n, hi(), 2}, plain.data(), plain.size());
        EXPECT(g.d->admit(1, places[1], plain.data(), size, now) == (n <= 4));
    }
    std::array<std::uint8_t, wire::kMostPlaintext> plain{};
    const auto size = wire::encode(wire::Text{g.d->store().state(2).tag, 1, hi(), 2}, plain.data(), plain.size());
    EXPECT(g.d->admit(2, places[2], plain.data(), size, now) && g.d->holds_received(1) && !g.d->holds_received(4));
}

void a_day_through_restarts() {
    g_case = "a day";
    World w;
    w.open();
    const auto sent = w.g.say("old", w.now);
    w.apart = true;
    const auto start = w.now;
    // Restarted every five hours: its age goes on, less the last hours each time.
    unsigned restarts = 0;
    while (w.g.text(sent)->state == TextState::waiting && w.now < start + 60 * kHour) {
        w.run(5 * kHour, kMinute);
        w.g.start(w.now);
        ++restarts;
    }
    EXPECT(w.g.text(sent)->reason == Reason::expired && restarts <= 7 && w.now - start >= 24 * kHour);
    EXPECT(w.g.d->cancel(w.g.place.chat, sent.tag, sent.number) == Status::ok);
    EXPECT(w.g.text(sent)->reason == Reason::expired);  // stays as it is
    // Cancelled while on its way, and then confirmed: the number was used.
    g_case = "cancelled on its way";
    World x;
    x.open();
    const auto going = x.g.say("going", x.now);
    const auto out = x.g.d->next(3, x.g.place, x.now);
    EXPECT(out && out->kind == wire::kText);
    x.g.d->started(3);
    EXPECT(x.g.d->cancel(x.g.place.chat, going.tag, going.number) == Status::ok);
    EXPECT(x.m.d->admit(3, x.m.place, out->plain.data(), out->size, x.now));
    x.g.d->finished(3, x.now, true, x.now);
    EXPECT(x.g.text(going)->state == TextState::failed && x.g.state().used);
    works(x, kMinute, "next");
    // No random numbers: no chat, rather than a guessable tag.
    Side g{true};
    g.no_random = true;
    g.start(1000);
    EXPECT(g.d->set_server(true));
    g.sync(2000);
    EXPECT(!g.has_state() && !g.d->next(3, g.place, 2000));
}

}  // namespace

int main() {
    first_use();
    every_loss();
    every_cut();
    records_that_disagree();
    a_refused_text_comes_again();
    what_does_not_fit();
    said_again_when_it_changed();
    each_end();
    turned_off();
    the_server_goes_away();
    a_member_that_was_away();
    changed_and_back();
    a_greedy_member();
    turns_for_a_round();
    cleared_after_a_failure();
    any_order();
    older_boards_and_apps();
    waits();
    no_room();
    many_members();
    a_day_through_restarts();
    std::puts("PASS 21 direct message rule groups");
}
