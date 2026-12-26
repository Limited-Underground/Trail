// OTDC v1 direct conversation configuration codec (F9/A6), against the shared
// vector file the Android protocol tests also read.
#include "opentrail/companion_direct_configuration.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace opentrail::companion;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", what.c_str()); }
}

std::vector<std::uint8_t> hex(const std::string& text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2)
        out.push_back(static_cast<std::uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    return out;
}

struct Row { std::string name, type; bool accepted; std::vector<std::uint8_t> bytes; };

std::vector<Row> load(const char* path) {
    std::ifstream in(path);
    std::vector<Row> rows;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream fields(line);
        Row row;
        std::string accepted, bytes;
        std::getline(fields, row.name, '\t');
        std::getline(fields, row.type, '\t');
        std::getline(fields, accepted, '\t');
        std::getline(fields, bytes, '\t');
        row.accepted = accepted == "1";
        row.bytes = hex(bytes);
        rows.push_back(row);
    }
    return rows;
}

template<class Decode, class Encode>
void round_trip(const Row& row, Decode decode, Encode encode) {
    const auto decoded = decode(row.bytes.data(), row.bytes.size());
    check(decoded.decoded() == row.accepted, row.name + " acceptance");
    if (!decoded.decoded()) return;
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    const auto encoded = encode(decoded.value, out.data(), out.size());
    check(encoded.encoded() && encoded.encoded_bytes == row.bytes.size() &&
          std::equal(row.bytes.begin(), row.bytes.end(), out.begin()), row.name + " round trip");
    // A short output buffer leaves the output untouched.
    std::array<std::uint8_t, kConfigurationPayloadBytes> small{};
    const auto refused = encode(decoded.value, small.data(), row.bytes.size() - 1);
    check(refused.error == ConfigurationCodecError::output_too_small, row.name + " short output");
    // Header damage is always refused.
    for (std::size_t i = 0; i < kDirectConfigurationHeaderBytes; ++i) {
        if (i == 5 || i == 6) continue;  // operation and status are covered by named rows
        auto damaged = row.bytes;
        damaged[i] ^= 0x20;
        check(!decode(damaged.data(), damaged.size()).decoded(), row.name + " header byte " + std::to_string(i));
    }
}

// D-271 (ops 16 to 18): the board's approval slots.
void approval_fields() {
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    DirectConfigurationApproval slot{};
    for (std::size_t i = 0; i < slot.attempt.size(); ++i) slot.attempt[i] = static_cast<std::uint8_t>(0xa1 + i);
    slot.kind = 7;
    slot.peer.fill(0x42);
    slot.value.fill(0x83);

    DirectConfigurationCommand ask{DirectConfigurationOperation::approval};
    const auto asked = encode_direct_configuration_command(ask, out.data(), out.size());
    check(asked.encoded() && asked.encoded_bytes == 8 && out[5] == 16, "approval poll is a header");

    DirectConfigurationCommand approve{DirectConfigurationOperation::approve};
    approve.approval = slot;
    const auto sent = encode_direct_configuration_command(approve, out.data(), out.size());
    check(sent.encoded() && sent.encoded_bytes == 92 && out[5] == 17 && out[8] == 0xa1 && out[24] == 7 &&
          out[25] == 0 && out[26] == 0 && out[27] == 0 && out[28] == 0x42 && out[60] == 0x83, "approve layout");
    const auto back = decode_direct_configuration_command(out.data(), sent.encoded_bytes);
    check(back.decoded() && back.value.approval.attempt == slot.attempt && back.value.approval.kind == 7 &&
          back.value.approval.peer == slot.peer && back.value.approval.value == slot.value &&
          back.value.approval.remaining_ms == 0 && back.value.approval.local == DirectConfigurationApproval{}.local,
          "approve fields");
    approve.approval.value = {};
    check(encode_direct_configuration_command(approve, out.data(), out.size()).encoded_bytes == 92, "approve value 0");
    for (unsigned field = 0; field < 6; ++field) {
        approve.approval = slot;
        if (field == 0) approve.approval.attempt = {};
        if (field == 1) approve.approval.kind = 0;
        if (field == 2) approve.approval.kind = 9;
        if (field == 3) approve.approval.peer = {};
        if (field == 4) approve.approval.local[0] = 1;  // the phone never names the board's own key
        if (field == 5) approve.approval.remaining_ms = 1;
        check(!encode_direct_configuration_command(approve, out.data(), out.size()).encoded(),
              "approve field refused " + std::to_string(field));
    }

    DirectConfigurationCommand reject{DirectConfigurationOperation::reject};
    reject.approval.attempt = slot.attempt;
    const auto rejected = encode_direct_configuration_command(reject, out.data(), out.size());
    check(rejected.encoded() && rejected.encoded_bytes == 24 && out[5] == 18 && out[8] == 0xa1, "reject layout");
    const auto reject_back = decode_direct_configuration_command(out.data(), rejected.encoded_bytes);
    check(reject_back.decoded() && reject_back.value.approval.attempt == slot.attempt &&
          reject_back.value.approval.kind == 0, "reject fields");
    for (unsigned field = 0; field < 4; ++field) {
        reject.approval = {};
        reject.approval.attempt = field == 0 ? decltype(slot.attempt){} : slot.attempt;
        if (field == 1) reject.approval.kind = 7;
        if (field == 2) reject.approval.peer = slot.peer;
        if (field == 3) reject.approval.value = slot.value;
        check(!encode_direct_configuration_command(reject, out.data(), out.size()).encoded(),
              "reject names the attempt only " + std::to_string(field));
    }

    DirectConfigurationResult view{DirectConfigurationOperation::approval, DirectConfigurationStatus::ok};
    view.approval = slot;
    view.approval.local.fill(0x01);
    view.approval.remaining_ms = 120000;
    const auto shown = encode_direct_configuration_result(view, out.data(), out.size());
    check(shown.encoded() && shown.encoded_bytes == kConfigurationPayloadBytes && out[24] == 7 && out[28] == 0xc0 &&
          out[29] == 0xd4 && out[30] == 0x01 && out[31] == 0 && out[32] == 0x01 && out[64] == 0x42 && out[96] == 0x83,
          "approval result layout");
    const auto view_back = decode_direct_configuration_result(out.data(), shown.encoded_bytes);
    check(view_back.decoded() && view_back.value.approval.attempt == slot.attempt &&
          view_back.value.approval.kind == 7 && view_back.value.approval.remaining_ms == 120000 &&
          view_back.value.approval.local == view.approval.local && view_back.value.approval.peer == slot.peer &&
          view_back.value.approval.value == slot.value, "approval result fields");
    view.approval.value = {};
    check(encode_direct_configuration_result(view, out.data(), out.size()).encoded(), "approval value 0");
    for (unsigned field = 0; field < 7; ++field) {
        view.approval = slot;
        view.approval.local.fill(0x01);
        view.approval.remaining_ms = 120000;
        if (field == 0) view.approval.attempt = {};
        if (field == 1) view.approval.kind = 0;
        if (field == 2) view.approval.local = {};
        if (field == 3) view.approval.peer = {};
        if (field == 4) view.approval.peer = view.approval.local;
        if (field == 5) view.approval.remaining_ms = 0;
        if (field == 6) view.approval.remaining_ms = kDirectConfigurationApprovalWindowMs + 1;
        check(!encode_direct_configuration_result(view, out.data(), out.size()).encoded(),
              "approval result refused " + std::to_string(field));
    }
    view.approval.remaining_ms = kDirectConfigurationApprovalWindowMs;
    view.approval.peer = slot.peer;
    check(encode_direct_configuration_result(view, out.data(), out.size()).encoded(), "approval result 300 s");
    // Every other answer, and approval busy (no open slot), is a bare header.
    for (const auto op : {DirectConfigurationOperation::approve, DirectConfigurationOperation::reject}) {
        for (const auto status : {DirectConfigurationStatus::ok, DirectConfigurationStatus::stale,
                                  DirectConfigurationStatus::refused, DirectConfigurationStatus::expired,
                                  DirectConfigurationStatus::unavailable}) {
            DirectConfigurationResult answer{op, status};
            answer.approval = view.approval;
            check(encode_direct_configuration_result(answer, out.data(), out.size()).encoded_bytes == 8,
                  "approve and reject answers are headers");
        }
    }
    DirectConfigurationResult none{DirectConfigurationOperation::approval, DirectConfigurationStatus::busy};
    none.approval = view.approval;
    check(encode_direct_configuration_result(none, out.data(), out.size()).encoded_bytes == 8, "approval busy");
}

void fields() {
    DirectConfigurationCommand send{DirectConfigurationOperation::send};
    send.text.slot = 3;
    send.text.generation = 0x0807060504030201ULL;
    send.text.message_id = 0x0a0b0c0dU;
    const std::string body = "Meet at the ridge";
    send.text.size = static_cast<std::uint8_t>(body.size());
    std::copy(body.begin(), body.end(), send.text.bytes.begin());
    std::array<std::uint8_t, kConfigurationPayloadBytes> out{};
    const auto encoded = encode_direct_configuration_command(send, out.data(), out.size());
    check(encoded.encoded() && encoded.encoded_bytes == 24 + body.size(), "send size");
    const auto back = decode_direct_configuration_command(out.data(), encoded.encoded_bytes);
    check(back.decoded() && back.value.text.slot == 3 && back.value.text.message_id == 0x0a0b0c0dU &&
          back.value.text.generation == 0x0807060504030201ULL, "send fields");

    // The phone's polls carry no text; a received poll with text is refused.
    DirectConfigurationCommand event{DirectConfigurationOperation::received};
    event.text = send.text;
    check(!encode_direct_configuration_command(event, out.data(), out.size()).encoded(), "received with text refused");
    DirectConfigurationCommand poll{DirectConfigurationOperation::delivery};
    poll.text.slot = 3;
    poll.text.generation = 0x0807060504030201ULL;
    poll.text.message_id = 7;
    const auto polled = encode_direct_configuration_command(poll, out.data(), out.size());
    check(polled.encoded() && polled.encoded_bytes == 24, "delivery poll size");
    const auto poll_back = decode_direct_configuration_command(out.data(), polled.encoded_bytes);
    check(poll_back.decoded() && poll_back.value.text.message_id == 7 && poll_back.value.text.size == 0,
          "delivery poll fields");
    poll.text.message_id = 0;
    check(!encode_direct_configuration_command(poll, out.data(), out.size()).encoded(), "delivery poll id 0 refused");
    DirectConfigurationResult nothing{DirectConfigurationOperation::received, DirectConfigurationStatus::busy};
    const auto none = encode_direct_configuration_result(nothing, out.data(), out.size());
    check(none.encoded() && none.encoded_bytes == 8, "received busy is a header");

    // Unblock carries the peer only.
    DirectConfigurationCommand unblock{DirectConfigurationOperation::unblock};
    unblock.binding.peer[0] = 1;
    unblock.binding.scope[0] = 1;
    check(!encode_direct_configuration_command(unblock, out.data(), out.size()).encoded(), "unblock with scope refused");

    // A conversation that is not Ready never exposes a traffic generation.
    DirectConfigurationResult read{DirectConfigurationOperation::read, DirectConfigurationStatus::ok};
    read.state = DirectConfigurationState::accepted;
    read.binding.peer[0] = 1;
    read.binding.scope[0] = 2;
    read.generation = 9;
    check(!encode_direct_configuration_result(read, out.data(), out.size()).encoded(), "accepted generation refused");
    read.state = DirectConfigurationState::ready;
    check(encode_direct_configuration_result(read, out.data(), out.size()).encoded_bytes == 84, "ready read size");

    // D-287: the other device's own name follows the binding: size in byte 10, name from byte 84.
    read.peer_name.size = 3;
    read.peer_name.bytes[0] = 'A';
    read.peer_name.bytes[1] = 'n';
    read.peer_name.bytes[2] = 'a';
    const auto named = encode_direct_configuration_result(read, out.data(), out.size());
    check(named.encoded() && named.encoded_bytes == 87 && out[10] == 3 && out[11] == 0 && out[84] == 'A' &&
          out[86] == 'a', "read name layout");
    const auto named_back = decode_direct_configuration_result(out.data(), named.encoded_bytes);
    check(named_back.decoded() && named_back.value.peer_name.size == 3 &&
          named_back.value.peer_name.bytes[1] == 'n' && named_back.value.peer_name.bytes[3] == 0 &&
          named_back.value.generation == 9, "read name fields");
    read.peer_name.bytes[5] = 'x';  // not zero padded
    check(!encode_direct_configuration_result(read, out.data(), out.size()).encoded(), "read name padding refused");
    read.peer_name.bytes[5] = 0;
    read.peer_name.size = 45;
    check(!encode_direct_configuration_result(read, out.data(), out.size()).encoded(), "read name 45 refused");
    read.peer_name.size = 44;
    std::fill(read.peer_name.bytes.begin(), read.peer_name.bytes.end(), static_cast<std::uint8_t>('x'));
    const auto longest = encode_direct_configuration_result(read, out.data(), out.size());
    check(longest.encoded() && longest.encoded_bytes == kConfigurationPayloadBytes, "read name 44 fills the payload");
    read.state = DirectConfigurationState::waiting_for_peer;
    read.generation = 0;
    check(!encode_direct_configuration_result(read, out.data(), out.size()).encoded(), "waiting read name refused");
    read.peer_name = {};
    check(encode_direct_configuration_result(read, out.data(), out.size()).encoded_bytes == 84, "waiting read size");

    // Requirement 7 (op 14): the poll has message id 0; the result is 32 bytes.
    DirectConfigurationCommand where{DirectConfigurationOperation::location};
    where.text.slot = 5;
    where.text.generation = 0x0807060504030201ULL;
    const auto asked = encode_direct_configuration_command(where, out.data(), out.size());
    check(asked.encoded() && asked.encoded_bytes == 24, "location poll size");
    where.text.message_id = 1;
    check(!encode_direct_configuration_command(where, out.data(), out.size()).encoded(), "location poll id refused");
    DirectConfigurationResult pin{DirectConfigurationOperation::location, DirectConfigurationStatus::ok};
    pin.location = {5, 0x0807060504030201ULL, false, 900, -337000, 1512000};
    const auto sent = encode_direct_configuration_result(pin, out.data(), out.size());
    check(sent.encoded() && sent.encoded_bytes == 32 && out[9] == 2 && out[20] == 0x84 && out[21] == 0x03,
          "location result layout");
    const auto pin_back = decode_direct_configuration_result(out.data(), sent.encoded_bytes);
    check(pin_back.decoded() && !pin_back.value.location.current && pin_back.value.location.age_seconds == 900 &&
          pin_back.value.location.latitude_e4 == -337000 && pin_back.value.location.longitude_e4 == 1512000 &&
          pin_back.value.location.generation == 0x0807060504030201ULL && pin_back.value.location.slot == 5,
          "location result fields");
    pin.location.current = true;  // a 900 s old position is never current (D-288: stale from 750 s)
    check(!encode_direct_configuration_result(pin, out.data(), out.size()).encoded(), "location state follows age");
    pin.location = {5, 1, true, 0, 900001, 0};
    check(!encode_direct_configuration_result(pin, out.data(), out.size()).encoded(), "location latitude range");
    DirectConfigurationResult none_held{DirectConfigurationOperation::location, DirectConfigurationStatus::busy};
    check(encode_direct_configuration_result(none_held, out.data(), out.size()).encoded_bytes == 8,
          "location busy is a header");

    // I-213: received names the sender's message id before the text.
    DirectConfigurationResult got{DirectConfigurationOperation::received, DirectConfigurationStatus::ok};
    got.text = send.text;
    got.text.message_id = 2;
    got.text.sender_id = 0x0a0b0c0dU;
    const auto delivered = encode_direct_configuration_result(got, out.data(), out.size());
    check(delivered.encoded() && delivered.encoded_bytes == 28 + body.size() && out[20] == 2 && out[24] == 0x0d &&
          out[27] == 0x0a && out[28] == 'M', "received layout");
    const auto got_back = decode_direct_configuration_result(out.data(), delivered.encoded_bytes);
    check(got_back.decoded() && got_back.value.text.message_id == 2 && got_back.value.text.sender_id == 0x0a0b0c0dU &&
          got_back.value.text.size == body.size() && got_back.value.text.bytes[0] == 'M', "received fields");
    got.text.sender_id = 0;
    check(!encode_direct_configuration_result(got, out.data(), out.size()).encoded(), "received sender 0 refused");
    got.text.sender_id = kDirectConfigurationTextIdLimit;
    check(!encode_direct_configuration_result(got, out.data(), out.size()).encoded(), "received board id refused");
    got.text.sender_id = 1;
    got.text.size = kDirectConfigurationMaxTextBytes;
    check(encode_direct_configuration_result(got, out.data(), out.size()).encoded_bytes == 118, "received 90 fits");

    // I-213 (op 15): collected is a poll naming a phone text id; the answer is plain.
    DirectConfigurationCommand stored{DirectConfigurationOperation::collected};
    stored.text.slot = 5;
    stored.text.generation = 0x0807060504030201ULL;
    stored.text.message_id = 0x7fffffffU;
    const auto said = encode_direct_configuration_command(stored, out.data(), out.size());
    check(said.encoded() && said.encoded_bytes == 24 && out[5] == 15, "collected size");
    const auto said_back = decode_direct_configuration_command(out.data(), said.encoded_bytes);
    check(said_back.decoded() && said_back.value.operation == DirectConfigurationOperation::collected &&
          said_back.value.text.message_id == 0x7fffffffU && said_back.value.text.slot == 5, "collected fields");
    for (const std::uint32_t id : {0U, 0x80000001U, 0xc0000001U}) {
        stored.text.message_id = id;
        check(!encode_direct_configuration_command(stored, out.data(), out.size()).encoded(),
              "collected id refused " + std::to_string(id));
    }
    DirectConfigurationResult held{DirectConfigurationOperation::collected, DirectConfigurationStatus::ok};
    held.text = got.text;  // a plain answer whatever the fields hold
    check(encode_direct_configuration_result(held, out.data(), out.size()).encoded_bytes == 8, "collected ok is a header");
    DirectConfigurationResult phase{DirectConfigurationOperation::delivery, DirectConfigurationStatus::ok};
    phase.text.slot = 5;
    phase.text.generation = 1;
    phase.text.message_id = 9;
    phase.phase = DirectConfigurationDelivery::collected;
    const auto phased = encode_direct_configuration_result(phase, out.data(), out.size());
    check(phased.encoded() && out[9] == 5 &&
          decode_direct_configuration_result(out.data(), phased.encoded_bytes).value.phase ==
              DirectConfigurationDelivery::collected, "delivery collected");

    approval_fields();

    check(!decode_direct_configuration_command(nullptr, 8).decoded(), "null input");
    std::vector<std::uint8_t> long_payload(kConfigurationPayloadBytes + 1, 0);
    check(!decode_direct_configuration_result(long_payload.data(), long_payload.size()).decoded(), "oversize");
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: %s vectors.tsv [more.tsv]\n", argv[0]); return 2; }
    auto rows = load(argv[1]);
    for (int i = 2; i < argc; ++i) {
        const auto more = load(argv[i]);
        check(!more.empty(), "vector file");
        rows.insert(rows.end(), more.begin(), more.end());
    }
    check(rows.size() >= 155, "vector count");
    std::size_t commands = 0, results = 0;
    for (const auto& row : rows) {
        if (row.type == "command") {
            ++commands;
            round_trip(row, decode_direct_configuration_command, encode_direct_configuration_command);
        } else if (row.type == "result") {
            ++results;
            round_trip(row, decode_direct_configuration_result, encode_direct_configuration_result);
        } else {
            check(false, row.name + " type");
        }
    }
    fields();
    if (failures) return 1;
    std::printf("PASS %zu direct configuration vectors (%zu command, %zu result) and field groups\n",
                rows.size(), commands, results);
    return 0;
}
