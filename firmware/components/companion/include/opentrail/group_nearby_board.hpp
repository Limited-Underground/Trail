#pragma once
// The board's groups nearby and request to join
// (docs/security/GROUPS_NEARBY_V1.md): one owner of the search, the request
// this board's phone makes, the answers to others' searches and the admin's
// request desk. It takes the received frames, hands out one frame at a time to
// transmit, answers the phone commands and keeps the Discoverable choice. App
// task only; the target supplies the ports.
//
// Phone session: a search and a request belong to the owner's phone. They
// survive a Bluetooth drop of up to kPhoneGraceMs (the person may be calling
// the admin); after that, or when another owner takes the board, they are
// cancelled. If the approval arrives during the drop, the join goes on: the
// person asked for it. Requests waiting for this board's admin stay until
// their 5 minutes end, except for another owner.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "opentrail/companion_group_configuration.hpp"
#include "opentrail/companion_group_nearby_configuration.hpp"
#include "opentrail/group_nearby.hpp"
#include "opentrail/group_nearby_removed.hpp"

namespace opentrail::companion::discovery {

// The kept Discoverable choice: 'O' 'T' 'G' 'N', version 1, count, two zero
// bytes, four group IDs, CRC-32 over the rest.
inline constexpr std::size_t kDiscoverableRecordBytes = 4 + 1 + 1 + 2 + 4 * 8 + 4;
using DiscoverableRecord = std::array<std::uint8_t, kDiscoverableRecordBytes>;

class GroupNearbyPorts : public RemovedDevicesStore {
public:
    enum class GroupState : std::uint8_t { active, not_ours, unavailable };
    struct Group {
        std::uint8_t rule{0};
        GroupConfigurationLabel name{};
        bool has_room{false};
    };

    // A group this board administers; not_ours also for an ended one.
    [[nodiscard]] virtual GroupState group(GroupId, Group& out) = 0;
    // The name under which that device is listed in the group now.
    [[nodiscard]] virtual bool member_name(GroupId, const qr::ApprovedJoiner&, GroupNearbyName& out) = 0;
    // Admin: the invite for one device, which joins under `name`.
    [[nodiscard]] virtual ApproveStatus approve(GroupId, const qr::ApprovedJoiner&, std::string_view name,
                                                qr::DescriptorBytes& out) = 0;
    virtual void withdraw(GroupId) = 0;
    // A join runs on this board (either side), and the group this board lets a
    // device into now (0: none).
    [[nodiscard]] virtual bool join_running() = 0;
    [[nodiscard]] virtual GroupId admin_join() = 0;
    // Joiner: a free place among this board's groups, and the way in.
    [[nodiscard]] virtual bool place_free() = 0;
    [[nodiscard]] virtual GroupConfigurationStatus join(const qr::DescriptorBytes&) = 0;
    // This board's public name, cut to what a request carries. Empty: none.
    [[nodiscard]] virtual wire::Name<wire::kRequestNameMaxBytes> own_name() = 0;
    [[nodiscard]] virtual Load load(DiscoverableRecord& out) = 0;
    [[nodiscard]] virtual bool save(const DiscoverableRecord&) = 0;
};

struct GroupNearbyTiming {
    std::uint64_t slot_ms{40};           // as people nearby
    std::uint64_t probe_every_ms{2000};
    std::uint64_t search_ms{10000};
    std::uint64_t check_after_ms{400};   // the asker's radio is back on receive (I-391)
    std::uint64_t phone_grace_ms{120000};
    std::uint64_t retry_ms{5000};        // storage or identity not readable
    std::uint64_t blocked_check_ms{2000};
    std::uint64_t late_ms{5000};         // a queued answer this late no longer goes; the other side asks again
};

class GroupNearbyBoard final : public ConfigurationGroupNearbyBackend, private JoinInviteIssuer {
public:
    GroupNearbyBoard(security::SecureRandomSource& random, const IdentityKey& identity, NearbyPolicy& policy,
                     const identity::roster::RosterCrypto& crypto, GroupNearbyPorts& ports, GroupNearbyTiming timing = {});
    ~GroupNearbyBoard() override;
    GroupNearbyBoard(const GroupNearbyBoard&) = delete;
    GroupNearbyBoard& operator=(const GroupNearbyBoard&) = delete;

    // Once per main-loop pass, whatever the radio does.
    void service(const DeviceNameAuthority& phone);
    // A received frame; true when it is only for this owner. A probe that also
    // asks for people is not.
    bool on_frame(const std::uint8_t* data, std::size_t size, std::uint64_t now_ms);
    // The next frame to send now. Ask only when the radio can take one.
    bool next_frame(std::uint64_t now_ms, wire::AnswerBuffer& out, std::size_t& size);
    // Just before the frame last given goes on the air: false once what it was
    // for has ended (Discoverable off, cancelled, taken back).
    [[nodiscard]] bool launch_allowed() const { return handed_ == epoch_; }
    // A roster changed on this board (room, name, rule, ended, forgotten).
    void groups_changed() { refresh_at_ms_ = 0; refresh_ = true; }
    // This board's admin removed that member. Never for a member's own Leave.
    void removed_by_admin(GroupId group, const IdentityKey& member) { removed_.remember(group, member); }

    [[nodiscard]] GroupNearbyResult execute(const DeviceNameContext&, const GroupNearbyCommand&) noexcept override;

    // A gateway's server in the phone's place: only discoverable, read_request,
    // approve and deny, also with no phone connected. For the gateway link
    // alone, which takes them over a secure link only; a phone goes through
    // execute().
    [[nodiscard]] GroupNearbyResult serve(const GroupNearbyCommand&);
    // Without reading storage: whether the group is chosen (nothing while the
    // choices are unread), and the waiting requests, oldest first (0: no more).
    [[nodiscard]] std::optional<bool> discoverable_now(GroupId group) const;
    [[nodiscard]] JoinRequestId waiting_request(std::size_t index);
    enum class JoinState : std::uint8_t { open, joined, denied, expired, replaced, failed };
    // `open` until it is over. An approved one is over when its join is.
    [[nodiscard]] JoinState join_state(JoinRequestId request);

    // For the log: counts only.
    struct Counters {
        std::uint32_t probes{0}, answered{0}, requests{0}, checks{0}, cards{0}, approved{0}, denied{0};
        bool operator==(const Counters& o) const {
            return probes == o.probes && answered == o.answered && requests == o.requests && checks == o.checks &&
                   cards == o.cards && approved == o.approved && denied == o.denied;
        }
    };
    [[nodiscard]] const Counters& counters() const { return counters_; }

private:
    struct Out {
        std::uint8_t size{0};
        std::array<std::uint8_t, wire::kMaxFrameBytes> bytes{};
        std::uint64_t due_ms{0};
    };
    struct Choice {
        GroupId id{0};
        GroupNearbyShown shown{GroupNearbyShown::no};
    };
    // The board's own policy, and who was removed from the group before.
    class Policy final : public NearbyPolicy {
    public:
        Policy(NearbyPolicy& board, const RemovedDevices& removed) : board_(board), removed_(removed) {}
        bool blocked(const wire::ProbeId& p, const wire::Salt& s, const wire::Token& t) override {
            return board_.blocked(p, s, t);
        }
        bool blocked_key(const IdentityKey& key) override { return board_.blocked_key(key); }
        bool removed_before(GroupId g, const wire::ProbeId& p, const wire::Salt& s, const wire::Token& t) override {
            return board_.removed_before(g, p, s, t) || removed_.contains(g, p, s, t);
        }
    private:
        NearbyPolicy& board_;
        const RemovedDevices& removed_;
    };
    ApproveStatus issue(GroupId, const qr::ApprovedJoiner&, std::uint64_t now_ms, qr::DescriptorBytes& out) override;
    void withdraw(GroupId) override;

    std::uint64_t seen(std::uint64_t now_ms);
    void observe_phone(const DeviceNameAuthority& phone);
    void forget_phone();
    // What was handed out or waits is for something that has ended.
    void drop_queued();
    template <class T> void queue(const T& frame, std::uint64_t due_ms);
    [[nodiscard]] bool load();
    [[nodiscard]] bool save(const std::array<Choice, kNearbyGroups>& choices);
    void refresh();
    // not_ours: the group is gone from the choices' point of view.
    GroupNearbyPorts::GroupState apply(Choice& choice);
    void take_approval();
    [[nodiscard]] bool searching() const { return search_until_ms_ > latest_ms_; }

    GroupNearbyResult discoverable(const GroupNearbyCommand&);
    GroupNearbyResult search(const GroupNearbyCommand&);
    GroupNearbyResult read_found(const GroupNearbyCommand&);
    GroupNearbyResult ask(const GroupNearbyCommand&);
    GroupNearbyResult ask_status();
    GroupNearbyResult read_request(const GroupNearbyCommand&);
    GroupNearbyResult approve(const GroupNearbyCommand&);
    GroupNearbyResult deny(const GroupNearbyCommand&);

    security::SecureRandomSource& random_;
    const IdentityKey identity_;
    RemovedDevices removed_;
    Policy policy_;
    const identity::roster::RosterCrypto& crypto_;
    GroupNearbyPorts& ports_;
    const GroupNearbyTiming timing_;
    GroupResponder responder_;
    GroupJoinDesk desk_;
    DiscoveryProber prober_;
    GroupSearch search_;
    GroupJoinAsker asker_;

    std::array<Choice, kNearbyGroups> choices_{};
    bool loaded_{false}, refresh_{true};
    bool unread_{false};   // a chosen group could not be read at the last look
    bool unsaved_{false};  // the last write failed
    bool removed_read_{false};
    std::uint64_t load_at_ms_{0}, refresh_at_ms_{0}, blocked_at_ms_{0};
    std::array<Out, 8> outbox_{};
    std::uint32_t epoch_{1}, handed_{0};
    std::uint64_t latest_ms_{0}, search_until_ms_{0}, next_probe_ms_{0};

    // This board's request, as the phone reads it.
    struct Ask {
        GroupAskState ended{GroupAskState::none};  // set once the asker is done
        wire::Token token{};
        std::uint8_t rule{0};
        GroupId group{0};
        IdentityKey admin{};
        std::uint64_t until_ms{0};
    };
    Ask ask_{};
    std::string_view approving_{};  // only while desk_.approve runs

    DeviceNameContext owner_{};
    bool had_owner_{false}, phone_forgotten_{false};
    std::optional<std::uint64_t> lost_ms_{};
    Counters counters_{};
};

}  // namespace opentrail::companion::discovery
