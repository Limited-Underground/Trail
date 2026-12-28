#include "opentrail/server_direct_store.hpp"

#include <algorithm>

namespace opentrail::delivery {
namespace {

using KvError = persistence::PersistentKvBackendError;
using Text = ServerDirectText;
using State = ServerDirectState;
using Record = std::array<std::uint8_t, kServerDirectMostRecordBytes>;

constexpr auto& kPartition = persistence::kPersistentKvPartitionLabel;
constexpr std::uint8_t kLayout = 1;

// Both text areas: state, serial, peer, join, tag, number, age, skipped,
// flags, reason, size, text. The rest is 0.
constexpr std::size_t kTextFields = 1 + 4 + 32 + 8 + 4 + 4 + 4 + 1 + 1 + 1 + 1 + server_direct::kTextBytes;
static_assert(kServerDirectFieldsAt + kTextFields + kServerDirectCrcBytes == 157);
static_assert(157 <= kServerDirectInbox.record_bytes && 157 <= kServerDirectOutbox.record_bytes);
// State: peer, join, tag, next number, last number, digest, serial, flags (2),
// answer.
constexpr std::size_t kStateFields = 32 + 8 + 4 + 4 + 4 + 8 + 4 + 2 + 1;
static_assert(kServerDirectFieldsAt + kStateFields + kServerDirectCrcBytes == 83);
static_assert(83 <= kServerDirectState.record_bytes);
constexpr std::size_t kBoardIndex = ServerDirectStore::kStates;

class Writer {
public:
    explicit Writer(std::uint8_t* at) : at_(at) {}
    void number(std::uint32_t value, std::size_t size) {
        for (std::size_t i = size; i > 0; --i) {
            at_[i - 1] = static_cast<std::uint8_t>(value);
            value >>= 8U;
        }
        at_ += size;
    }
    template <std::size_t N>
    void bytes(const std::array<std::uint8_t, N>& value) {
        at_ = std::copy(value.begin(), value.end(), at_);
    }

private:
    std::uint8_t* at_;
};

class Reader {
public:
    explicit Reader(const std::uint8_t* at) : at_(at) {}
    std::uint32_t number(std::size_t size) {
        std::uint32_t value = 0;
        for (std::size_t i = 0; i < size; ++i) value = (value << 8U) | *at_++;
        return value;
    }
    template <std::size_t N>
    void bytes(std::array<std::uint8_t, N>& value) {
        std::copy_n(at_, N, value.begin());
        at_ += N;
    }

private:
    const std::uint8_t* at_;
};

void wipe(void* data, std::size_t size) {
    auto* bytes = static_cast<volatile std::uint8_t*>(data);
    for (std::size_t i = 0; i < size; ++i) bytes[i] = 0;
}

bool finished(Text::State s) { return s == Text::State::delivered || s == Text::State::failed; }

// Keeps the highest serial given out, without group or text.
Text marker(std::uint32_t serial) {
    Text t{};
    t.state = Text::State::collected;
    t.serial = serial;
    return t;
}

// Whether a text record makes sense in its area.
bool valid(const Text& t, bool in) {
    if (t.serial == 0 || t.reason > Text::Reason::restarted ||
        (t.reason != Text::Reason::none) != (t.state == Text::State::failed))
        return false;
    if (in && t.state == Text::State::collected) return t.size == 0 && t.chat.group == 0;
    if (t.chat.group == 0 || t.tag == 0 || t.number == 0) return false;
    if (t.state == Text::State::waiting) return t.size >= 1 && t.size <= t.text.size();
    return !in && finished(t.state) && t.size == 0;
}

void encode_text(const Text& t, std::uint8_t* fields) {
    Writer w{fields};
    w.number(static_cast<std::uint8_t>(t.state), 1);
    w.number(t.serial, 4);
    w.bytes(t.chat.peer);
    w.bytes(t.chat.join);
    w.number(t.tag, 4);
    w.number(t.number, 4);
    w.number(t.age_ms, 4);
    w.number(t.skipped, 1);
    w.number(t.reported ? 1 : 0, 1);
    w.number(static_cast<std::uint8_t>(t.reason), 1);
    w.number(t.size, 1);
    w.bytes(t.text);
}

void decode_text(const std::uint8_t* fields, Text& t) {
    Reader r{fields};
    t.state = static_cast<Text::State>(r.number(1));
    t.serial = r.number(4);
    r.bytes(t.chat.peer);
    r.bytes(t.chat.join);
    t.tag = r.number(4);
    t.number = r.number(4);
    t.age_ms = r.number(4);
    t.skipped = static_cast<std::uint8_t>(r.number(1));
    t.reported = r.number(1) != 0;
    t.reason = static_cast<Text::Reason>(r.number(1));
    t.size = static_cast<std::uint8_t>(r.number(1));
    r.bytes(t.text);
}

constexpr std::array<bool State::*, 11> kStateFlags{
    &State::administrator, &State::notice_known,  &State::notice_server, &State::notice_on, &State::notice_no_room,
    &State::maybe_on,      &State::ever_answered, &State::used,          &State::turned_off, &State::new_record,
    &State::misfit};

void encode_state(const State& s, std::uint8_t* fields) {
    Writer w{fields};
    w.bytes(s.chat.peer);
    w.bytes(s.chat.join);
    w.number(s.tag, 4);
    w.number(s.next_out, 4);
    w.number(s.last_in, 4);
    w.bytes(s.last_digest);
    w.number(s.from_serial, 4);
    std::uint32_t flags = 0;
    for (std::size_t i = 0; i < kStateFlags.size(); ++i)
        if (s.*kStateFlags[i]) flags |= 1U << i;
    w.number(flags, 2);
    w.number(static_cast<std::uint8_t>(s.answer), 1);
}

bool decode_state(const std::uint8_t* fields, State& s) {
    Reader r{fields};
    r.bytes(s.chat.peer);
    r.bytes(s.chat.join);
    s.tag = r.number(4);
    s.next_out = r.number(4);
    s.last_in = r.number(4);
    r.bytes(s.last_digest);
    s.from_serial = r.number(4);
    const auto flags = r.number(2);
    for (std::size_t i = 0; i < kStateFlags.size(); ++i) s.*kStateFlags[i] = (flags & (1U << i)) != 0;
    const auto answer = r.number(1);
    s.answer = static_cast<server_direct::AnswerState>(answer);
    return flags < (1U << kStateFlags.size()) && answer <= 4 && s.chat.group != 0 && s.tag != 0 && s.next_out != 0;
}

}  // namespace

ServerDirectStore::Result ServerDirectStore::write(Backend& backend, const ServerDirectArea& area, std::size_t index,
                                                   const std::uint8_t* record) {
    ServerDirectKey key{};
    server_direct_key(area, index, key);
    Record check{};
    std::size_t size = 0;
    const bool kept =
        backend.write_blob(kPartition, area.name, key, record, area.record_bytes) == KvError::none &&
        backend.commit(kPartition, area.name) == KvError::none &&
        backend.read_blob(kPartition, area.name, key, check.data(), check.size(), size) == KvError::none &&
        size == area.record_bytes && std::equal(check.begin(), check.begin() + static_cast<std::ptrdiff_t>(size), record);
    wipe(check.data(), check.size());
    if (kept) return Result::ok;
    faulted_ = true;
    return Result::storage_failure;
}

ServerDirectStore::Result ServerDirectStore::erase(Backend& backend, const ServerDirectArea& area, std::size_t index) {
    ServerDirectKey key{};
    server_direct_key(area, index, key);
    Record check{};
    std::size_t size = 0;
    if (backend.read_blob(kPartition, area.name, key, check.data(), check.size(), size) == KvError::not_found)
        return Result::ok;
    const bool gone = backend.erase_key(kPartition, area.name, key) == KvError::none &&
                      backend.commit(kPartition, area.name) == KvError::none &&
                      backend.read_blob(kPartition, area.name, key, check.data(), check.size(), size) ==
                          KvError::not_found;
    wipe(check.data(), check.size());
    if (gone) return Result::ok;
    faulted_ = true;
    return Result::storage_failure;
}

bool ServerDirectStore::load_texts(bool in) {
    const auto& area = in ? kServerDirectInbox : kServerDirectOutbox;
    auto& backend = in ? inbox_backend_ : outbox_backend_;
    auto& texts = in ? inbox_ : outbox_;
    for (std::size_t i = 0; i < kTexts; ++i) {
        ServerDirectKey key{};
        server_direct_key(area, i, key);
        Record record{};
        std::size_t size = 0;
        const auto read = backend.read_blob(kPartition, area.name, key, record.data(), record.size(), size);
        if (read == KvError::not_found) continue;
        if (read != KvError::none) return false;
        Text text{};
        std::uint64_t group = 0;
        bool good = server_direct_check(area, record.data(), size, group) && record[kServerDirectVersionAt] == kLayout;
        if (good) {
            decode_text(record.data() + kServerDirectFieldsAt, text);
            text.chat.group = group;
            good = valid(text, in);
        }
        wipe(record.data(), record.size());
        if (good) {
            texts[i] = text;
        } else {
            // Unreadable anyway; it must not hold a place.
            ++dropped_;
            if (erase(backend, area, i) != Result::ok) return false;
        }
        wipe(&text, sizeof text);
    }
    return true;
}

bool ServerDirectStore::load() {
    loaded_ = false;
    faulted_ = false;
    inbox_ = {};
    outbox_ = {};
    states_ = {};
    slots_ = {};
    board_ = {};
    if (!load_texts(true) || !load_texts(false)) {
        faulted_ = true;
        return false;
    }
    for (std::size_t i = 0; i <= kBoardIndex; ++i) {
        ServerDirectKey key{};
        server_direct_key(kServerDirectState, i, key);
        Record record{};
        std::size_t size = 0;
        const auto read = state_backend_.read_blob(kPartition, kServerDirectState.name, key, record.data(),
                                                   record.size(), size);
        if (read == KvError::not_found) continue;
        if (read != KvError::none) {
            faulted_ = true;
            return false;
        }
        std::uint64_t group = 0;
        const bool good = server_direct_check(kServerDirectState, record.data(), size, group) &&
                          record[kServerDirectVersionAt] == kLayout;
        const auto* fields = record.data() + kServerDirectFieldsAt;
        if (i == kBoardIndex) {
            // Damaged: both off, until a server and an app connect again.
            if (good && group == 0 && fields[0] < 4) board_ = {(fields[0] & 1U) != 0, (fields[0] & 2U) != 0};
            continue;
        }
        states_[i].chat.group = group;
        slots_[i] = good && decode_state(fields, states_[i]) ? Slot::kept : Slot::damaged;
        if (slots_[i] == Slot::damaged) states_[i] = {};
    }
    const auto highest = highest_serial();
    next_serial_ = highest == 0xFFFFFFFFU ? 1 : highest + 1;
    // Also when the received texts themselves were lost: a record started
    // anew only counts texts from its serial on.
    for (std::size_t i = 0; i < kStates; ++i)
        if (slots_[i] == Slot::kept) next_serial_ = std::max(next_serial_, states_[i].from_serial);
    std::uint32_t order = 0;
    for (const auto& t : outbox_)
        if (t.state != Text::State::empty) order = std::max(order, t.serial);
    next_order_ = order == 0xFFFFFFFFU ? 1 : order + 1;
    loaded_ = true;
    return true;
}

ServerDirectStore::Result ServerDirectStore::save_board(const ServerDirectBoard& board) {
    if (!ready()) return Result::storage_failure;
    Record record{};
    record[kServerDirectFieldsAt] = static_cast<std::uint8_t>((board.server_on ? 1 : 0) | (board.app_can ? 2 : 0));
    server_direct_seal(kServerDirectState, kLayout, 0, record.data());
    const auto result = write(state_backend_, kServerDirectState, kBoardIndex, record.data());
    if (result == Result::ok) board_ = board;
    return result;
}

ServerDirectStore::Result ServerDirectStore::save_state(std::size_t index, const State& state) {
    if (!ready()) return Result::storage_failure;
    if (index >= kStates || state.chat.group == 0 || state.tag == 0 || state.next_out == 0) return Result::invalid;
    Record record{};
    encode_state(state, record.data() + kServerDirectFieldsAt);
    server_direct_seal(kServerDirectState, kLayout, state.chat.group, record.data());
    const auto result = write(state_backend_, kServerDirectState, index, record.data());
    if (result == Result::ok) {
        states_[index] = state;
        slots_[index] = Slot::kept;
    }
    return result;
}

ServerDirectStore::Result ServerDirectStore::erase_state(std::size_t index) {
    if (!ready()) return Result::storage_failure;
    if (index >= kStates) return Result::invalid;
    const auto result = erase(state_backend_, kServerDirectState, index);
    if (result == Result::ok) {
        states_[index] = {};
        slots_[index] = Slot::empty;
    }
    return result;
}

ServerDirectStore::Result ServerDirectStore::write_text(bool in, std::size_t index, const Text& text) {
    const auto& area = in ? kServerDirectInbox : kServerDirectOutbox;
    Record record{};
    encode_text(text, record.data() + kServerDirectFieldsAt);
    server_direct_seal(area, kLayout, text.chat.group, record.data());
    const auto result = write(in ? inbox_backend_ : outbox_backend_, area, index, record.data());
    wipe(record.data(), record.size());
    if (result == Result::ok) (in ? inbox_ : outbox_)[index] = text;
    return result;
}

bool ServerDirectStore::room() const {
    return ready() && std::any_of(inbox_.begin(), inbox_.end(),
                                  [](const Text& t) { return t.state != Text::State::waiting; });
}

std::size_t ServerDirectStore::waiting_from(const ServerDirectChat& chat) const {
    return static_cast<std::size_t>(std::count_if(inbox_.begin(), inbox_.end(), [&](const Text& t) {
        return t.state == Text::State::waiting && t.chat == chat;
    }));
}

std::uint32_t ServerDirectStore::highest_serial() const {
    std::uint32_t highest = 0;
    for (const auto& t : inbox_)
        if (t.state != Text::State::empty) highest = std::max(highest, t.serial);
    return highest;
}

ServerDirectStore::Result ServerDirectStore::keep(Text& text) {
    if (!ready()) return Result::storage_failure;
    // An empty place first; otherwise the marker's (the new serial is higher).
    std::size_t index = kTexts;
    for (const auto wanted : {Text::State::empty, Text::State::collected})
        for (std::size_t i = 0; i < kTexts && index == kTexts; ++i)
            if (inbox_[i].state == wanted) index = i;
    if (index == kTexts) return Result::full;
    text.state = Text::State::waiting;
    text.serial = next_serial_;
    if (!valid(text, true)) return Result::invalid;
    const auto result = write_text(true, index, text);
    if (result == Result::ok) next_serial_ = next_serial_ == 0xFFFFFFFFU ? 1 : next_serial_ + 1;
    return result;
}

const ServerDirectText* ServerDirectStore::next(std::uint32_t after) const {
    if (!ready()) return nullptr;
    if (after >= next_serial_) after = 0;
    const Text* best = nullptr;
    for (const auto& t : inbox_)
        if (t.state == Text::State::waiting && t.serial > after && (!best || t.serial < best->serial)) best = &t;
    return best;
}

ServerDirectStore::Result ServerDirectStore::drop(std::uint32_t from, std::uint32_t to) {
    if (!ready()) return Result::storage_failure;
    if (to >= next_serial_) return Result::ok;  // never given out: it says nothing about these
    const auto highest = highest_serial();
    for (std::size_t i = 0; i < kTexts; ++i) {
        const auto& t = inbox_[i];
        const bool taken = t.state == Text::State::waiting && t.serial >= from && t.serial <= to;
        const bool old_marker = t.state == Text::State::collected && t.serial != highest;
        if (!taken && !old_marker) continue;
        // The highest serial ever given out stays, without group or text.
        if (taken && t.serial == highest) {
            if (write_text(true, i, marker(highest)) != Result::ok) return Result::storage_failure;
        } else {
            if (erase(inbox_backend_, kServerDirectInbox, i) != Result::ok) return Result::storage_failure;
            wipe(&inbox_[i], sizeof inbox_[i]);
            inbox_[i] = {};
        }
    }
    return Result::ok;
}

ServerDirectStore::Result ServerDirectStore::save_sent(std::size_t index, const Text& text) {
    if (!ready()) return Result::storage_failure;
    if (index >= kTexts) return Result::invalid;
    auto kept = text;
    if (finished(kept.state)) {
        kept.size = 0;
        kept.text.fill(0);
    }
    if (!valid(kept, false)) return Result::invalid;
    const auto result = write_text(false, index, kept);
    if (result == Result::ok && kept.serial >= next_order_)
        next_order_ = kept.serial == 0xFFFFFFFFU ? 1 : kept.serial + 1;
    return result;
}

bool ServerDirectStore::forget_group(std::uint64_t group) {
    if (!ready() || group == 0) return false;
    // The highest serial given out may be on a text that goes here: its place
    // takes the marker first, so that a power cut never sets serials back.
    const auto highest = highest_serial();
    for (std::size_t i = 0; i < kTexts; ++i) {
        const auto& t = inbox_[i];
        if (t.state != Text::State::waiting || t.chat.group != group || t.serial != highest) continue;
        if (write_text(true, i, marker(highest)) != Result::ok) return false;
        break;
    }
    if (!forget_server_direct(inbox_backend_, kServerDirectInbox, group) ||
        !forget_server_direct(outbox_backend_, kServerDirectOutbox, group) ||
        !forget_server_direct(state_backend_, kServerDirectState, group)) {
        faulted_ = true;
        return false;
    }
    for (auto* texts : {&inbox_, &outbox_})
        for (auto& t : *texts)
            if (t.state != Text::State::empty && t.chat.group == group) {
                wipe(&t, sizeof t);
                t = {};
            }
    for (std::size_t i = 0; i < kStates; ++i)
        if (slots_[i] == Slot::damaged || (slots_[i] == Slot::kept && states_[i].chat.group == group)) {
            states_[i] = {};
            slots_[i] = Slot::empty;
        }
    return true;
}

}  // namespace opentrail::delivery
