#include "opentrail/server_direct.hpp"

#include <algorithm>

#include "sodium/crypto_hash_sha256.h"
#include "sodium/utils.h"

namespace opentrail::companion {
namespace {

namespace wire = delivery::server_direct;
using TextState = delivery::ServerDirectText::State;
using Slot = delivery::ServerDirectStore::Slot;
using Result = delivery::ServerDirectStore::Result;
using Digest = std::array<std::uint8_t, 8>;

constexpr std::size_t kNone = static_cast<std::size_t>(-1);

Digest digest_of(const std::uint8_t* text, std::size_t size) {
    std::array<std::uint8_t, crypto_hash_sha256_BYTES> whole{};
    crypto_hash_sha256(whole.data(), text, size);
    Digest out{};
    std::copy_n(whole.begin(), out.size(), out.begin());
    return out;
}

std::uint64_t since(std::uint64_t now_ms, std::uint64_t at) { return now_ms >= at ? now_ms - at : 0; }

}  // namespace

// ---- Records ----

bool ServerDirect::load(std::uint64_t now_ms) {
    if (store_.ready()) return true;
    if (load_at_ != 0 && now_ms < load_at_) return false;
    load_at_ = now_ms + kLoadRetryMs;
    if (!store_.load()) {
        ++counters_.storage_errors;
        return false;
    }
    load_at_ = 0;
    age_from_.fill(now_ms);
    // A power cut can fall between a text and the number that belongs to it:
    // the texts themselves say how far the numbers went.
    for (std::size_t i = 0; i < kPlaces; ++i) {
        if (store_.state_slot(i) != Slot::kept) continue;
        auto state = store_.state(i);
        const auto before = state;
        raise_numbers(state);
        if ((state.next_out != before.next_out || state.last_in != before.last_in || state.used != before.used) &&
            !save(i, state))
            return false;
    }
    return true;
}

void ServerDirect::raise_numbers(State& state) const {
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& out = store_.sent(i);
        if (out.state != TextState::empty && out.chat == state.chat && out.tag == state.tag) {
            if (out.number >= state.next_out) state.next_out = out.number + 1;
            if (out.state == TextState::delivered) state.used = true;
        }
        const auto& in = store_.received(i);
        if (in.state == TextState::waiting && in.chat == state.chat && in.tag == state.tag &&
            in.serial >= state.from_serial && in.number > state.last_in) {
            state.last_in = in.number;
            state.last_digest = digest_of(in.text.data(), in.size);
            state.used = true;
            state.new_record = false;
        }
    }
}

bool ServerDirect::save(std::size_t index, const State& state) {
    if (store_.save_state(index, state) == Result::ok) return true;
    ++counters_.storage_errors;
    return false;
}

bool ServerDirect::kept(std::size_t index, const Chat& chat) const {
    return store_.state_slot(index) == Slot::kept && store_.state(index).chat == chat;
}

bool ServerDirect::used(const State& state) const { return state.used || state.last_in != 0; }

bool ServerDirect::has_room(const Chat& chat) const {
    return store_.room() && store_.waiting_from(chat) < kPerMember;
}

std::uint32_t ServerDirect::age(std::size_t i, std::uint64_t now_ms) const {
    return static_cast<std::uint32_t>(
        std::min<std::uint64_t>(store_.sent(i).age_ms + since(now_ms, age_from_[i]), kLifetimeMs));
}

void ServerDirect::fail(std::size_t i, Reason reason) {
    auto text = store_.sent(i);
    if (text.state != TextState::waiting) return;
    text.state = TextState::failed;
    text.reason = reason;
    text.age_ms = 0;
    if (store_.save_sent(i, text) != Result::ok) {
        ++counters_.storage_errors;
        return;
    }
    age_from_[i] = now_ms_;
    ++counters_.failed;
}

// The texts waiting for that member that can no longer go.
void ServerDirect::settle_chat(std::size_t index) {
    if (store_.state_slot(index) != Slot::kept) return;
    const auto& state = store_.state(index);
    for (std::size_t i = 0; i < Store::kTexts && store_.ready(); ++i) {
        const auto& text = store_.sent(i);
        if (text.state != TextState::waiting || text.chat != state.chat) continue;
        if (text.tag != state.tag) fail(i, Reason::restarted);
        else if (state.administrator ? state.answer == AnswerState::off : state.turned_off) fail(i, Reason::off);
    }
}

void ServerDirect::settle(const Places& places) {
    for (std::size_t i = 0; i < Store::kTexts && store_.ready(); ++i) {
        const auto& text = store_.sent(i);
        if (text.state != TextState::waiting) continue;
        const auto place = std::find_if(places.begin(), places.end(),
                                        [&](const Place& p) { return p.used && p.chat == text.chat; });
        if (place == places.end() || place->standing == Standing::removed) fail(i, Reason::removed);
        else if (place->standing == Standing::ended) fail(i, Reason::ended);
    }
    for (std::size_t i = 0; i < kPlaces && store_.ready(); ++i) settle_chat(i);
}

void ServerDirect::expire(std::uint64_t now_ms) {
    for (std::size_t i = 0; i < Store::kTexts && store_.ready(); ++i) {
        const auto& text = store_.sent(i);
        if (text.state == TextState::empty || (text.state != TextState::waiting && text.reported)) continue;
        const auto now_age = age(i, now_ms);
        if (text.state == TextState::waiting && now_age >= kLifetimeMs) {
            fail(i, Reason::expired);
        } else if (text.age_ms < kLifetimeMs && now_age - text.age_ms >= kAgeSaveMs) {
            auto older = text;
            older.age_ms = now_age;
            if (store_.save_sent(i, older) != Result::ok) ++counters_.storage_errors;
            age_from_[i] = now_ms;
        }
    }
}

// A new chat with that member: a new tag, both directions from 1. The record
// goes first; a cut before the texts are ended is seen at the next start.
bool ServerDirect::new_chat(std::size_t index, const Chat& chat, bool maybe_on) {
    State next{};
    next.chat = chat;
    next.administrator = true;
    next.maybe_on = maybe_on;
    std::uint32_t before = 0;
    if (kept(index, chat)) {
        const auto& old = store_.state(index);
        before = old.tag;
        next.maybe_on = next.maybe_on || old.maybe_on;
        next.ever_answered = old.ever_answered;
    }
    std::array<std::uint8_t, 4> bytes{};
    for (int i = 0; i < 4 && (next.tag == 0 || next.tag == before); ++i) {
        if (!random_(random_context_, bytes.data(), bytes.size())) return false;
        next.tag = 0;
        for (const auto b : bytes) next.tag = (next.tag << 8U) | b;
    }
    if (next.tag == 0 || next.tag == before) return false;
    next.from_serial = store_.next_serial();
    if (!save(index, next)) return false;
    ++counters_.new_tags;
    auto& work = work_[index];
    work.misses = 0;
    work.room_try_at = 0;
    ask(index);
    settle_chat(index);
    return store_.ready();
}

// The present notice or answer is due, whatever was confirmed.
void ServerDirect::ask(std::size_t index) {
    work_[index].word_due = true;
    ++work_[index].word;
}

void ServerDirect::sync(const Places& places, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    present_ = {};
    if (!load(now_ms)) return;
    expire(now_ms);
    settle(places);
    for (std::size_t i = 0; i < kPlaces && store_.ready(); ++i) {
        const auto& place = places[i];
        auto& work = work_[i];
        if (!place.used || work.chat != place.chat) {
            if (round_ == i) end_round(i, false, work.flight.kind, now_ms);
            work = {};
            if (place.used) {
                work.chat = place.chat;
                // Asked, or answered, after a join and after a start: the last
                // round before it may have arrived unconfirmed. A member without
                // a record has nobody to answer.
                work.word_due = place.administrator || kept(i, place.chat);
            }
        }
        const bool over = !place.used || place.standing == Standing::removed || place.standing == Standing::ended;
        const auto slot = store_.state_slot(i);
        // Who administers counts only with a roster to compare it with.
        const bool other = slot == Slot::kept && (store_.state(i).chat != place.chat ||
                                                  (place.standing == Standing::present &&
                                                   store_.state(i).administrator != place.administrator));
        if (slot != Slot::empty && (over || other) && store_.erase_state(i) != Result::ok) {
            ++counters_.storage_errors;
            return;
        }
        if (over || place.standing != Standing::present) continue;
        present_[i] = true;
        if (!gateway_ || !place.administrator || store_.state_slot(i) == Slot::kept) continue;
        // A damaged record may have been told "on".
        const bool damaged = store_.state_slot(i) == Slot::damaged;
        if ((damaged || store_.board().server_on) && !new_chat(i, place.chat, damaged)) return;
    }
}

bool ServerDirect::forget(std::uint64_t group) {
    load_at_ = 0;  // not after the wait of an earlier failure
    if (!load(now_ms_)) return false;
    if (store_.forget_group(group)) return true;
    ++counters_.storage_errors;
    return false;
}

// ---- What is due ----

ServerDirect::Notice ServerDirect::wanted_notice(std::size_t index) const {
    const auto& state = store_.state(index);
    Notice notice{};
    notice.server = true;
    notice.on = store_.board().server_on;
    // Said only to a member whose text was refused for it, until there is room.
    notice.no_room = notice.on && (work_[index].refused_room || state.notice_no_room) && !has_room(state.chat);
    notice.tag = state.tag;
    return notice;
}

ServerDirect::AnswerState ServerDirect::wanted_answer(std::size_t index) const {
    if (store_.state_slot(index) != Slot::kept)
        return store_.board().app_can ? AnswerState::ready : AnswerState::app_cannot;
    const auto& state = store_.state(index);
    if (state.turned_off) return AnswerState::off;
    if (!store_.board().app_can) return AnswerState::app_cannot;
    if ((work_[index].refused_room || state.answer == AnswerState::no_room) && !has_room(state.chat))
        return AnswerState::no_room;
    return AnswerState::ready;
}

bool ServerDirect::asked_now(const Work& work, std::uint64_t now_ms) const {
    return work.word_due && (work.word_at == 0 || since(now_ms, work.word_at) >= kAskedAgainMs);
}

bool ServerDirect::notice_due(std::size_t index, std::uint64_t now_ms) const {
    if (store_.state_slot(index) != Slot::kept) return false;
    const auto& state = store_.state(index);
    const auto want = wanted_notice(index);
    if (!want.on && !state.maybe_on) return false;  // nobody was told "on"
    const auto& work = work_[index];
    return !state.notice_known || state.notice_on != want.on || state.notice_no_room != want.no_room ||
           asked_now(work, now_ms) || (want.on && since(now_ms, work.word_at) >= kNoticeAgainMs);
}

bool ServerDirect::answer_due(std::size_t index, std::uint64_t now_ms) const {
    const auto& work = work_[index];
    switch (store_.state_slot(index)) {
    case Slot::damaged: return true;                    // until a notice replaces it
    case Slot::empty: return asked_now(work, now_ms);  // a text came, but no record is here
    case Slot::kept: break;
    }
    const auto& state = store_.state(index);
    return state.notice_on && (state.answer != wanted_answer(index) || state.new_record || asked_now(work, now_ms));
}

std::size_t ServerDirect::text_due(std::size_t index, std::uint64_t now_ms) {
    if (store_.state_slot(index) != Slot::kept) return kNone;
    const auto& state = store_.state(index);
    bool full = false;
    if (state.administrator) {
        if (!store_.board().server_on || !state.notice_known || !state.notice_on ||
            (state.answer != AnswerState::ready && state.answer != AnswerState::no_room))
            return kNone;
        full = state.answer == AnswerState::no_room;
    } else {
        // Its own "no room" is about texts to it, not from it.
        if (!state.notice_server || !state.notice_on || state.turned_off ||
            (state.answer != AnswerState::ready && state.answer != AnswerState::no_room))
            return kNone;
        full = state.notice_no_room;
    }
    std::size_t first = kNone;
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& text = store_.sent(i);
        if (text.state == TextState::waiting && text.chat == state.chat && text.tag == state.tag &&
            (first == kNone || text.number < store_.sent(first).number))
            first = i;
    }
    auto& work = work_[index];
    if (first == kNone || !full) {
        work.room_try_at = 0;
        return first;
    }
    // No room there: the word that there is can be lost, so one try after a while.
    if (work.room_try_at == 0) work.room_try_at = now_ms + kNoRoomMs;
    return now_ms >= work.room_try_at ? first : kNone;
}

// Probably a board without the feature. Never said of the gateway: only a
// board with it sends a notice.
bool ServerDirect::never_answered(std::size_t index) const {
    return store_.state_slot(index) == Slot::kept && store_.state(index).administrator &&
           !store_.state(index).ever_answered;
}

// One extra round at a time on the whole board, and the one that waited the
// longest first: a member that keeps asking for more goes behind the others.
bool ServerDirect::extra_turn(std::size_t index, std::uint64_t now_ms) {
    auto& mine = work_[index];
    mine.extra_seen = now_ms;
    if (mine.extra_since == 0) mine.extra_since = now_ms == 0 ? 1 : now_ms;
    if (round_ || now_ms < round_free_at_) return false;
    for (const auto& other : work_)
        if (other.extra_since != 0 && other.extra_since < mine.extra_since &&
            since(now_ms, other.extra_seen) <= kExtraSeenMs)
            return false;
    mine.extra_since = 0;
    return true;
}

std::optional<ServerDirect::Out> ServerDirect::next(std::size_t index, const Place& place, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (index >= kPlaces || !store_.ready() || !place.used || place.standing != Standing::present) return std::nullopt;
    auto& work = work_[index];
    if (work.chat != place.chat || work.flight.kind != 0 || (place.administrator && !gateway_)) return std::nullopt;
    const bool have = store_.state_slot(index) == Slot::kept;
    if (have && !kept(index, place.chat)) return std::nullopt;
    if (work.held) {
        if (now_ms < work.next_at && place.heard_at > work.failed_at && (work.silent || !never_answered(index)) &&
            (work.forwarded_at == 0 || since(now_ms, work.forwarded_at) >= kForwardMs)) {
            work.forwarded_at = now_ms;
            work.next_at = now_ms;
        }
        if (now_ms < work.next_at) return std::nullopt;
    }
    Out out{};
    Flight flight{};
    flight.chat = place.chat;
    flight.word = work.word;
    if (place.administrator && notice_due(index, now_ms)) {
        flight.kind = wire::kNotice;
        flight.notice = wanted_notice(index);
        flight.tag = flight.notice.tag;
        // Kept before it goes: whoever may have been told "on" is told "off".
        if (flight.notice.on && !store_.state(index).maybe_on) {
            auto told = store_.state(index);
            told.maybe_on = true;
            if (!save(index, told)) return std::nullopt;
        }
        out.size = wire::encode(flight.notice, out.plain.data(), out.plain.size());
    } else if (!place.administrator && answer_due(index, now_ms)) {
        flight.kind = wire::kAnswer;
        flight.answer = {wanted_answer(index), !have || store_.state(index).new_record,
                         have ? store_.state(index).tag : 0, have && store_.state(index).misfit};
        flight.tag = flight.answer.tag;
        out.size = wire::encode(flight.answer, out.plain.data(), out.plain.size());
    } else if (const auto i = text_due(index, now_ms); i != kNone) {
        const auto& text = store_.sent(i);
        flight.kind = wire::kText;
        flight.tag = text.tag;
        flight.number = text.number;
        out.size = wire::encode(wire::Text{text.tag, text.number, text.text.data(), text.size}, out.plain.data(),
                                out.plain.size());
    }
    if (out.size == 0) return std::nullopt;
    out.kind = flight.kind;
    out.extra = flight.kind == wire::kNotice || work.held;
    if (out.extra && !extra_turn(index, now_ms)) return std::nullopt;
    pending_ = flight;
    pending_extra_ = out.extra;
    return out;
}

void ServerDirect::started(std::size_t index) {
    if (index >= kPlaces || pending_.kind == 0) return;
    work_[index].flight = pending_;
    if (pending_extra_) round_ = index;
    ++(pending_.kind == wire::kText ? counters_.sent : counters_.words);
    pending_ = {};
}

void ServerDirect::end_round(std::size_t index, bool confirmed, std::uint8_t kind, std::uint64_t now_ms) {
    if (round_ != index) return;
    round_.reset();
    if (!confirmed || kind == wire::kNotice) round_free_at_ = now_ms + kRoundGapMs;
}

void ServerDirect::finished(std::size_t index, std::uint64_t heard_at, bool confirmed, std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (index >= kPlaces) return;
    auto& work = work_[index];
    const auto flight = work.flight;
    if (flight.kind == 0) return;
    work.flight = {};
    end_round(index, confirmed, flight.kind, now_ms);
    if (!store_.ready()) return;  // read again first; what went out goes again
    const bool same = kept(index, flight.chat) && store_.state(index).tag == flight.tag;
    if (!confirmed) {
        work.silent = heard_at == 0 || since(now_ms, heard_at) >= kSilentAfterMs;
        // Near, and no word to every one of the first tries.
        if (!work.silent && work.ignored <= kFirstWaitsMs.size()) ++work.ignored;
        const bool never = never_answered(index) && work.ignored > kFirstWaitsMs.size();
        const auto wait = work.tries < kFirstWaitsMs.size() ? kFirstWaitsMs[work.tries]
                          : never                           ? kNeverMs
                          : work.silent                     ? kSilentMs
                                                            : kLaterMs;
        if (work.tries < kFirstWaitsMs.size()) ++work.tries;
        work.held = true;
        work.failed_at = now_ms;
        work.next_at = now_ms + wait;
        if (flight.kind != wire::kText) {
            // It may have arrived. What was confirmed before no longer says
            // what the other board believes, also when that is wanted again.
            if (same) ask(index);
            return;
        }
        if (!same) return;
        if (work.room_try_at != 0) work.room_try_at = now_ms + kNoRoomMs;
        // Heard, yet texts stay unanswered: its last word may no longer hold.
        if (store_.state(index).administrator && heard_at != 0 && heard_at > work.missed_at) {
            work.missed_at = now_ms;
            if (++work.misses >= kMissesUntilUnknown) {
                work.misses = 0;
                auto state = store_.state(index);
                state.answer = AnswerState::unknown;
                if (save(index, state)) ask(index);
            }
        }
        return;
    }
    work.held = false;
    work.tries = 0;
    work.ignored = 0;
    if (flight.kind == wire::kText) {
        const auto i = find_sent(flight.chat, flight.tag, flight.number);
        if (i != kNone && store_.sent(i).state == TextState::waiting) {
            auto text = store_.sent(i);
            text.state = TextState::delivered;
            text.age_ms = 0;
            if (store_.save_sent(i, text) != Result::ok) {
                ++counters_.storage_errors;
                return;
            }
            age_from_[i] = now_ms;
            ++counters_.delivered;
        }
        if (!same) return;
        work.misses = 0;
        work.room_try_at = 0;
        auto state = store_.state(index);
        const bool was_full = state.administrator ? state.answer == AnswerState::no_room : state.notice_no_room;
        if (state.used && !was_full) return;
        state.used = true;
        if (was_full && state.administrator) state.answer = AnswerState::ready;
        if (was_full && !state.administrator) state.notice_no_room = false;
        (void)save(index, state);
        return;
    }
    if (!same) return;
    // A reason that came up while this was on its way is not settled by it.
    const bool present = work.word == flight.word;
    auto state = store_.state(index);
    if (flight.kind == wire::kNotice) {
        state.notice_known = true;
        state.notice_server = flight.notice.server;
        state.notice_on = flight.notice.on;
        state.notice_no_room = flight.notice.no_room;
        state.maybe_on = flight.notice.on;
    } else {
        if (!present) return;
        state.answer = flight.answer.state;
        if (flight.answer.new_record) state.new_record = false;
    }
    if (!save(index, state)) return;
    work.word_at = now_ms == 0 ? 1 : now_ms;
    if (present) work.word_due = false;
    if (flight.kind == wire::kNotice ? !flight.notice.no_room : flight.answer.state != AnswerState::no_room)
        work.refused_room = false;
}

// ---- Taking ----

bool ServerDirect::admit(std::size_t index, const Place& place, const std::uint8_t* plain, std::size_t size,
                         std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (index >= kPlaces || plain == nullptr || size == 0 || !place.used || place.standing != Standing::present ||
        work_[index].chat != place.chat || !store_.ready() || (place.administrator && !gateway_)) {
        ++counters_.refused;
        return false;
    }
    bool taken = false;
    if (plain[0] == wire::kNotice) {
        Notice notice{};
        taken = !place.administrator && wire::decode(plain, size, notice) && take_notice(index, place, notice);
    } else if (plain[0] == wire::kAnswer) {
        Answer answer{};
        taken = place.administrator && wire::decode(plain, size, answer) && take_answer(index, place, answer);
    } else if (plain[0] == wire::kText) {
        wire::Text text{};
        taken = wire::decode(plain, size, text) && take_text(index, place, text);
    }
    if (!taken) ++counters_.refused;
    return taken;
}

bool ServerDirect::take_notice(std::size_t index, const Place& place, const Notice& notice) {
    State next{};
    const bool have = kept(index, place.chat);
    if (have) next = store_.state(index);
    if (!have || next.tag != notice.tag) {
        const bool turned_off = have && next.turned_off;
        next = {};
        next.chat = place.chat;
        next.tag = notice.tag;
        next.turned_off = turned_off;
        next.new_record = true;
        next.from_serial = store_.next_serial();
        // Texts of this tag that outlived a lost record keep their numbers.
        raise_numbers(next);
    }
    next.notice_known = true;
    next.notice_server = notice.server;
    next.notice_on = notice.on;
    next.notice_no_room = notice.no_room;
    next.answer = AnswerState::unknown;  // a notice is answered
    if (!save(index, next)) return false;
    auto& work = work_[index];
    ++work.word;
    work.word_due = false;
    work.held = false;
    work.tries = 0;
    settle_chat(index);
    return store_.ready();
}

bool ServerDirect::take_answer(std::size_t index, const Place& place, const Answer& answer) {
    if (!kept(index, place.chat)) return false;
    auto state = store_.state(index);
    if (!state.maybe_on && !state.notice_known) return false;  // it was never asked
    if (answer.tag != state.tag) {
        ask(index);
        return false;
    }
    // After a text that did not fit, always: this record may not know that the
    // tag was used, and the member takes nothing more under it.
    if (answer.misfit || (answer.new_record && used(state))) return new_chat(index, place.chat, true);
    // The wait of an unconfirmed round stays: it is brought forward like after
    // any other word from that member, so answers alone cannot order rounds.
    work_[index].misses = 0;
    if (state.answer == answer.state && state.ever_answered) return true;
    state.answer = answer.state;
    state.ever_answered = true;
    if (!save(index, state)) return false;
    settle_chat(index);
    return store_.ready();
}

bool ServerDirect::take_text(std::size_t index, const Place& place, const wire::Text& text) {
    auto& work = work_[index];
    if (!kept(index, place.chat)) {
        // Someone told it that this is on; it has to hear how things are.
        if (!place.administrator) ask(index);
        else if (store_.state_slot(index) == Slot::empty) (void)new_chat(index, place.chat, true);
        return false;
    }
    auto state = store_.state(index);
    if (text.tag != state.tag) {
        ask(index);
        return false;
    }
    if (place.administrator) {
        if (!store_.board().server_on || (!state.maybe_on && !state.notice_known)) return false;
    } else {
        const auto now = wanted_answer(index);
        if (!state.notice_server || !state.notice_on || now == AnswerState::off || now == AnswerState::app_cannot) {
            ask(index);
            return false;
        }
    }
    if (state.misfit) {
        ask(index);
        return false;
    }
    const auto digest = digest_of(text.text, text.size);
    if (text.number == state.last_in && digest == state.last_digest) {
        ++counters_.repeated;
        return true;
    }
    if (text.number <= state.last_in) {
        // Never confirmed: that would report a text as delivered nobody saw.
        ++counters_.misfits;
        if (place.administrator) {
            (void)new_chat(index, place.chat, true);
            return false;
        }
        // The link sends the same frame again, and the answer may arrive before
        // or after that: so nothing under this tag, until a notice brings another.
        state.misfit = true;
        state.answer = AnswerState::unknown;
        if (save(index, state)) ++work.word;
        return false;
    }
    if (!has_room(place.chat)) {
        work.refused_room = true;
        return false;
    }
    Text entry{};
    entry.chat = place.chat;
    entry.tag = text.tag;
    entry.number = text.number;
    entry.skipped = static_cast<std::uint8_t>(std::min<std::uint32_t>(text.number - state.last_in - 1, 0xff));
    entry.size = static_cast<std::uint8_t>(text.size);
    std::copy_n(text.text, text.size, entry.text.begin());
    // The text, then its number, then the confirmation.
    const auto result = store_.keep(entry);
    sodium_memzero(entry.text.data(), entry.text.size());
    if (result != Result::ok) {
        ++counters_.storage_errors;
        return false;
    }
    state.last_in = text.number;
    state.last_digest = digest;
    state.used = true;
    state.new_record = false;
    if (!save(index, state)) return false;
    ++counters_.received;
    return true;
}

// ---- The server or the phone ----

bool ServerDirect::set_server(bool on) {
    if (!gateway_ || !store_.ready()) return false;
    auto board = store_.board();
    if (board.server_on == on) return true;
    board.server_on = on;
    if (store_.save_board(board) == Result::ok) return true;
    ++counters_.storage_errors;
    return false;
}

bool ServerDirect::set_app(bool can) {
    if (!store_.ready()) return false;
    auto board = store_.board();
    if (board.app_can == can) return true;
    board.app_can = can;
    if (store_.save_board(board) == Result::ok) return true;
    ++counters_.storage_errors;
    return false;
}

std::size_t ServerDirect::find_state(const Chat& chat) const {
    for (std::size_t i = 0; i < kPlaces; ++i)
        if (kept(i, chat)) return i;
    return kNone;
}

std::size_t ServerDirect::find_sent(const Chat& chat, std::uint32_t tag, std::uint32_t number) const {
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& text = store_.sent(i);
        if (text.state != TextState::empty && text.chat == chat && text.tag == tag && text.number == number) return i;
    }
    return kNone;
}

std::size_t ServerDirect::waiting_to(const Chat& chat) const {
    std::size_t n = 0;
    for (std::size_t i = 0; i < Store::kTexts; ++i)
        if (store_.sent(i).state == TextState::waiting && store_.sent(i).chat == chat) ++n;
    return n;
}

bool ServerDirect::open(const State& state) const {
    const bool on = state.administrator ? gateway_ && store_.board().server_on
                                        : state.notice_server && state.notice_on && !state.turned_off;
    // Not while the answer is still to come: it may end the chat.
    return on && state.next_out != 0 && (state.answer == AnswerState::ready || state.answer == AnswerState::no_room);
}

ServerDirect::Sent ServerDirect::send(const Chat& chat, std::uint32_t tag, const std::uint8_t* text, std::size_t size,
                                      std::uint64_t now_ms) {
    now_ms_ = now_ms;
    if (!store_.ready()) return {Status::unavailable};
    if (text == nullptr || size == 0 || size > wire::kTextBytes || !delivery::strict_utf8(text, size))
        return {Status::refused};
    const auto index = find_state(chat);
    if (index == kNone || !present_[index]) return {Status::missing};
    auto state = store_.state(index);
    if ((tag != 0 && tag != state.tag) || !open(state)) return {Status::refused};
    if (waiting_to(chat) >= kPerMember) return {Status::full};
    // A waiting text is never pushed out. The oldest finished one makes room
    // once its result was read, or on a member's board after a day.
    std::size_t place = kNone;
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& old = store_.sent(i);
        if (old.state == TextState::empty) {
            place = i;
            break;
        }
        if (old.state == TextState::waiting || !(old.reported || (!gateway_ && age(i, now_ms) >= kLifetimeMs)))
            continue;
        if (place == kNone || old.serial < store_.sent(place).serial) place = i;
    }
    if (place == kNone) return {Status::full};
    Text entry{};
    entry.state = TextState::waiting;
    entry.serial = store_.next_order();
    entry.chat = chat;
    entry.tag = state.tag;
    entry.number = state.next_out;
    entry.size = static_cast<std::uint8_t>(size);
    std::copy_n(text, size, entry.text.begin());
    // The text with its number, then the next number, then the first frame.
    const auto result = store_.save_sent(place, entry);
    sodium_memzero(entry.text.data(), entry.text.size());
    if (result != Result::ok) {
        ++counters_.storage_errors;
        return {Status::uncertain};
    }
    age_from_[place] = now_ms;
    ++state.next_out;
    if (!save(index, state)) return {Status::uncertain};
    return {Status::ok, entry.tag, entry.number};
}

const ServerDirect::Text* ServerDirect::sent(const Chat& chat, std::uint32_t tag, std::uint32_t number) const {
    if (!store_.ready()) return nullptr;
    const auto i = find_sent(chat, tag, number);
    return i == kNone ? nullptr : &store_.sent(i);
}

const ServerDirect::Text* ServerDirect::sent_in(std::uint64_t group, std::uint32_t tag, std::uint32_t number) const {
    if (!store_.ready() || gateway_) return nullptr;
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& text = store_.sent(i);
        if (text.state != TextState::empty && text.chat.group == group && text.tag == tag && text.number == number)
            return &text;
    }
    return nullptr;
}

const ServerDirect::Text* ServerDirect::sent_to(std::uint64_t group, const std::array<std::uint8_t, 32>& member,
                                                std::uint32_t tag, std::uint32_t number) const {
    if (!store_.ready() || !gateway_) return nullptr;
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& text = store_.sent(i);
        if (text.state != TextState::empty && text.chat.group == group && text.chat.peer == member && text.tag == tag &&
            text.number == number)
            return &text;
    }
    return nullptr;
}

ServerDirect::Status ServerDirect::turn(const Chat& chat, bool off) {
    if (!store_.ready()) return Status::unavailable;
    const auto index = find_state(chat);
    if (index == kNone || !present_[index]) return Status::missing;
    auto state = store_.state(index);
    if (state.administrator) return Status::refused;
    if (state.turned_off != off) {
        state.turned_off = off;
        if (!save(index, state)) return Status::uncertain;
        // Said at once, not after the waits of an earlier unanswered round.
        work_[index].held = false;
        work_[index].tries = 0;
    }
    settle_chat(index);
    return store_.ready() ? Status::ok : Status::uncertain;
}

bool ServerDirect::reported(const Chat& chat, std::uint32_t tag, std::uint32_t number) {
    if (!store_.ready()) return false;
    const auto i = find_sent(chat, tag, number);
    if (i == kNone || store_.sent(i).state == TextState::waiting) return false;
    if (store_.sent(i).reported) return true;
    auto text = store_.sent(i);
    text.reported = true;
    if (store_.save_sent(i, text) == Result::ok) return true;
    ++counters_.storage_errors;
    return false;
}

ServerDirect::Status ServerDirect::cancel(const Chat& chat, std::uint32_t tag, std::uint32_t number) {
    if (!store_.ready()) return Status::unavailable;
    const auto i = find_sent(chat, tag, number);
    if (i == kNone) return Status::missing;
    fail(i, Reason::cancelled);  // a finished one stays as it is
    return store_.ready() ? Status::ok : Status::uncertain;
}

ServerDirect::Status ServerDirect::check(const Chat& chat, std::uint64_t now_ms) {
    if (!store_.ready()) return Status::unavailable;
    const auto index = find_state(chat);
    if (index == kNone || !present_[index] || !store_.state(index).administrator) return Status::missing;
    if (!store_.board().server_on) return Status::refused;
    auto& work = work_[index];
    if (work.checked_at != 0 && since(now_ms, work.checked_at) < kCheckAgainMs) return Status::busy;
    work.checked_at = now_ms == 0 ? 1 : now_ms;
    work.held = false;
    work.tries = 0;
    work.ignored = 0;
    ask(index);
    return Status::ok;
}

std::optional<ServerDirect::Info> ServerDirect::info(const Chat& chat) const {
    if (!store_.ready()) return std::nullopt;
    const auto index = find_state(chat);
    if (index == kNone) return std::nullopt;
    const auto& state = store_.state(index);
    Info out{};
    out.tag = state.tag;
    out.server = state.administrator ? gateway_ : state.notice_server;
    out.on = state.administrator ? store_.board().server_on : state.notice_on;
    out.answer = state.administrator ? state.answer : wanted_answer(index);
    out.off = !state.administrator && state.turned_off;
    out.can_send = present_[index] && open(state);
    out.last_sent = state.next_out - 1;
    out.waiting = static_cast<std::uint8_t>(waiting_to(chat));
    return out;
}

bool ServerDirect::taken(const Chat& chat, std::uint32_t serial, std::uint32_t tag, std::uint32_t number) {
    if (!store_.ready()) return false;
    for (std::size_t i = 0; i < Store::kTexts; ++i) {
        const auto& text = store_.received(i);
        if (text.state != TextState::waiting || text.serial != serial || text.chat != chat || text.tag != tag ||
            text.number != number)
            continue;
        if (store_.collect_one(serial) == Result::ok) return true;
        ++counters_.storage_errors;
        return false;
    }
    return true;
}

bool ServerDirect::holds_received(std::uint64_t group) const {
    for (std::size_t i = 0; i < Store::kTexts; ++i)
        if (store_.received(i).state == TextState::waiting && store_.received(i).chat.group == group) return true;
    return false;
}

}  // namespace opentrail::companion
