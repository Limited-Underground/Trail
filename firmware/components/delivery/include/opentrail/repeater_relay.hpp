#pragma once
// What a MeshTrail Repeater passes on (docs/protocol/REPEATER_RELAY_ENVELOPE_V1.md).
// It takes received frames, decides, and hands back the same bytes to send
// once, with only the passed-on bit set. It holds the public keys of the devices it serves and nothing
// secret. RAM only: a restart forgets everything and gets a new repeater ID,
// so frames captured before it are no longer passed on.
//
// Checks, cheapest first; the signature comes last and no refusal ever sends:
//   shape, not passed on already, this repeater, both devices on the list, not a copy just heard, not
//   passed on too often, room in the sender's and the total allowance and in
//   the queue, then the sender's signature. Only a valid signature spends an
//   allowance, so nobody can use up another device's.
//
// App task only; no radio here.
#include <array>
#include <cstddef>
#include <cstdint>

#include "opentrail/relay_envelope.hpp"

namespace opentrail::delivery {

class RepeaterRelay final {
public:
    // One frame comes again from its sender after 4 s at the earliest; the same
    // frame sooner is a copy, such as another device's echo of it.
    static constexpr std::uint64_t kCopyMs = 2000;
    // A sender sends one frame at most 3 times; one more for an answer asked again.
    static constexpr std::uint8_t kMaximumPasses = 4;
    // A key renewal frame goes again until its answer comes, for up to a minute.
    static constexpr std::uint8_t kMaximumRenewalPasses = 8;
    // A frame that could not leave by now is dropped: its sender tries again.
    static constexpr std::uint64_t kQueueAgeMs = 1500;
    static constexpr std::size_t kQueue = 4;
    static constexpr std::size_t kRemembered = 512;
    // Allowances: a burst, then one more per interval.
    static constexpr std::uint32_t kSenderBurst = 10, kSenderEveryMs = 2000;   // 30 a minute
    static constexpr std::uint32_t kTotalBurst = 20, kTotalEveryMs = 1000;     // 60 a minute
    static constexpr std::uint32_t kCheckBurst = 20, kCheckEveryMs = 200;      // 5 signature checks a second
    // Announcements: three soon after the start, then one a minute.
    static constexpr std::uint64_t kAnnounceSoonMs = 5000, kAnnounceMs = 60000;

    enum class Result : std::uint8_t {
        passed_on = 0,      // queued to be sent once
        not_relay,          // any other frame
        other_version,
        malformed,
        already_passed,     // a repeater's copy
        other_repeater,     // names another repeater, or is its announcement
        unknown_sender,
        unknown_recipient,
        copy,
        too_often,          // this frame was passed on as often as its kind may be
        sender_limit,
        total_limit,
        check_limit,
        queue_full,
        bad_signature,
        count
    };
    static constexpr std::size_t kResults = static_cast<std::size_t>(Result::count);
    [[nodiscard]] static const char* name(Result result);

    struct Counters {
        std::uint32_t heard{0};  // every frame given to on_frame
        std::array<std::uint32_t, kResults> by_result{};
        std::uint32_t sent{0}, expired{0}, not_sent{0};
        // Messages that left, each once however often its sender repeated it.
        // Confirmations and key renewals are not messages. Texts and locations
        // can't be told apart here: both are encrypted.
        std::uint32_t messages{0};
        std::uint32_t signature_checks{0}, check_last_us{0}, check_most_us{0};
    };
    using MicrosClock = std::int64_t (*)();

    // repeater_id: nonzero, new and random at every start.
    RepeaterRelay(std::uint32_t repeater_id, MicrosClock clock = nullptr) : id_(repeater_id), clock_(clock) {}
    RepeaterRelay(const RepeaterRelay&) = delete;
    RepeaterRelay& operator=(const RepeaterRelay&) = delete;

    // Adds a device it serves. False when full, not a usable key, or one whose
    // first four bytes another served device has.
    [[nodiscard]] bool serve(const relay::PublicKey& device);
    [[nodiscard]] std::size_t served() const { return served_count_; }
    [[nodiscard]] std::uint32_t id() const { return id_; }

    Result on_frame(radio::ByteView frame, std::uint64_t now_ms);

    // The next frame to send: one that was passed on, else an announcement that
    // is due. It stays the next one until sent() or not_sent(). Empty: nothing.
    [[nodiscard]] radio::ByteView next(std::uint64_t now_ms);
    void sent(std::uint64_t now_ms);
    void not_sent();  // the radio dropped it before it left

    [[nodiscard]] const Counters& counters() const { return counters_; }

private:
    // A burst allowance refilled over time, kept as milliseconds of credit.
    struct Allowance {
        std::uint64_t spent_until_ms{0};
        [[nodiscard]] bool room(std::uint64_t now, std::uint32_t burst, std::uint32_t every) const {
            return spent_until_ms <= now || spent_until_ms - now + every <= std::uint64_t{burst} * every;
        }
        void spend(std::uint64_t now, std::uint32_t every) {
            spent_until_ms = (spent_until_ms > now ? spent_until_ms : now) + every;
        }
    };
    struct Device {
        relay::PublicKey key{};
        Allowance allowance{};
    };
    struct Seen {
        std::uint64_t mark{0};  // the first 8 bytes of the signature
        std::uint64_t at_ms{0};
        std::uint8_t passes{0};
        bool counted{false};    // in Counters::messages
    };
    struct Queued {
        std::array<std::uint8_t, radio::kMaximumFrameBytes> bytes{};
        std::size_t size{0};
        std::uint64_t at_ms{0};
        std::uint64_t message{0};  // its mark when it is a message, else 0
    };
    Result decide(radio::ByteView frame, std::uint64_t now);
    Device* find(const relay::View& view, bool sender);
    void drop_front();

    const std::uint32_t id_;
    const MicrosClock clock_;
    std::array<Device, relay::kMaximumServed> served_{};
    std::size_t served_count_{0};
    std::array<Seen, kRemembered> seen_{};
    std::size_t next_seen_{0};
    std::array<Queued, kQueue> queue_{};
    std::size_t queued_{0};  // queue_[0] is the oldest
    Allowance total_{}, checks_{};
    Counters counters_{};
    std::uint64_t latest_ms_{0};
    std::uint32_t announced_{0};
    std::uint64_t next_announcement_ms_{0};
    std::array<std::uint8_t, relay::kAnnouncementMaximumBytes> announcement_{};
    enum class Offered : std::uint8_t { none, frame, announcement } offered_{Offered::none};
};

}  // namespace opentrail::delivery
