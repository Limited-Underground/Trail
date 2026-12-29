#include "gateway_link_runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "board_group_messages_runtime.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "board_group_nearby_runtime.hpp"
#endif
#include "companion_group_runtime.hpp"
#include "companion_nimble_runtime.hpp"
#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "opentrail/gateway_commands.hpp"
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/gateway_direct.hpp"
#endif
#include "opentrail/gateway_group_port.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "opentrail/gateway_join_port.hpp"
#endif
#include "opentrail/gateway_link_dev0.hpp"
#include "opentrail/gateway_secure_link.hpp"
#include "opentrail/gateway_tls.hpp"
#include "opentrail/group_member_messenger.hpp"
// Generated at configure time from the build's local settings file (never in
// the repository): OPENTRAIL_GATEWAY_WIFI_SSID, _WIFI_PASSWORD, _SERVER_HOST,
// _SERVER_PORT, _NAME, and for the secure link _SECURE, _SERVER_CERT and _KEY.
#include "gateway_settings.h"

namespace opentrail::target::heltec_v4_bench {
namespace {

namespace gw = opentrail::gateway;
constexpr const char* kTag = "gateway";
constexpr const char* kPath = "/api/gateway/link";
// The settings hold a server certificate (D-465): the link is TLS, and nothing
// is said or taken without it.
constexpr bool kSecure = OPENTRAIL_GATEWAY_SECURE != 0;
constexpr std::uint32_t kHandshakeLimitMs = 15000;
// Checking a certificate needs more stack than the plain link (in PSRAM).
constexpr std::uint32_t kLinkStackBytes = kSecure ? 16384 : 6144;
constexpr std::uint64_t kPositionScanMs = 5000;
constexpr std::size_t kReceiveBytes = 1024;
constexpr std::size_t kFrameBytes = gw::kResultBytes + 14;
constexpr std::uint64_t kRosterRetryMs = 5000;
#if OPENTRAIL_GROUPS_NEARBY
constexpr std::uint64_t kJoinLookMs = 500;
#endif
// How long a text or position of a member without a known name waits for a
// roster that is still to be read: two retries. Then it goes with the ID form.
constexpr std::uint64_t kNameWaitMs = 12000;

#if OPENTRAIL_SERVER_DIRECT
// Private texts need a link whose server certificate was checked. Only a bench
// image offers them on any other link, for made-up texts.
constexpr bool kDirectOnAnyLink = OPENTRAIL_SERVER_DIRECT_BENCH_LINK != 0;
#endif

std::atomic<bool> g_have_ip{false};
std::atomic<bool> g_welcomed{false};
#if OPENTRAIL_GROUPS_NEARBY
// The last welcome came over a secure link: the server is told who asks to
// join. Stays through an outage, so nothing of it is lost.
std::atomic<bool> g_join_link{false};
#endif
// The last welcome said dev-1: the server takes events.
std::atomic<bool> g_server_dev1{false};
// A welcome came: the app task gives every position and stop again (D-414).
std::atomic<bool> g_welcome_new{false};
#if OPENTRAIL_SERVER_DIRECT
// This link carries private texts: offered, and its server takes them.
std::atomic<bool> g_direct_link{false};
// What the last welcome said about them, for the app task.
enum class DirectWord : std::uint8_t { none, off, on };
std::atomic<DirectWord> g_direct_word{DirectWord::none};
#endif
StaticSemaphore_t g_lock_control;
SemaphoreHandle_t g_lock = nullptr;
// Under g_lock. In PSRAM (about 38 KB): the board's internal RAM is the
// radio's and Bluetooth's (bench 2026-12-23: with it in internal RAM the radio
// SPI bus found no DMA memory at boot).
gw::Outbox* g_outbox = nullptr;
// The server's commands on their way to the app task and the one result on its
// way back (under g_lock), and each task's own working memory. In PSRAM.
struct CommandState {
    gw::CommandQueue waiting{};
    std::array<char, gw::kResultBytes> result{};
    std::size_t result_size{0};
    // Link task only.
    std::array<std::uint8_t, kFrameBytes> frame{};
    std::array<char, gw::kResultBytes> sending{};
    gw::Command incoming{};
    // App task only.
    gw::Command running{};
    std::array<char, gw::kResultBytes> answer{};
    gw::CommandDesk desk{};
    gw::RosterWatch watch{};
    gw::SignalBook signals{};
    gw::PositionBook positions{};
#if OPENTRAIL_GROUPS_NEARBY
    gw::JoinWatch joins{};
#endif
#if OPENTRAIL_SERVER_DIRECT
    // Both tasks, under g_lock.
    gw::DirectOutbox direct{};
#endif
};
CommandState* g_commands = nullptr;
// Link task only: what this link may carry, and its TLS (in PSRAM).
gw::LinkGuard g_guard{kSecure};
#if OPENTRAIL_GATEWAY_SECURE
gw::TlsStream* g_tls = nullptr;
#endif
std::atomic<std::uint32_t> g_commands_run{0};
std::atomic<std::uint32_t> g_sent{0}, g_acked{0}, g_errors{0}, g_links{0};

std::uint32_t g_boot_tag = 0;  // random per boot: hello, position and event ids

std::uint64_t now_ms() { return static_cast<std::uint64_t>(esp_timer_get_time() / 1000); }

void on_wifi(void*, esp_event_base_t base, std::int32_t id, void*) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        g_have_ip.store(false);
        esp_wifi_connect();  // the station retries on its own schedule
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        g_have_ip.store(true);
        ESP_LOGI(kTag, "wifi got_ip");
    }
}

// The server's TCP connection.
class SocketStream final : public gw::LinkStream {
public:
    explicit SocketStream(int sock) : sock_(sock) {}
    SocketStream(const SocketStream&) = delete;
    SocketStream& operator=(const SocketStream&) = delete;
    ~SocketStream() {
        shutdown(sock_, SHUT_RDWR);
        ::close(sock_);
    }
    // receive() waits this long before it says kNothingYet.
    void wait_at_most(std::uint32_t ms) {
        const timeval limit{static_cast<time_t>(ms / 1000), static_cast<suseconds_t>(ms % 1000 * 1000)};
        setsockopt(sock_, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof limit);
    }
    bool send(const std::uint8_t* data, std::size_t size) override {
        while (size) {
            const auto n = ::send(sock_, data, size, 0);
            if (n <= 0) return false;
            data += n;
            size -= static_cast<std::size_t>(n);
        }
        return true;
    }
    int receive(std::uint8_t* out, std::size_t capacity) override {
        const auto n = recv(sock_, out, capacity, 0);
        if (n >= 0) return static_cast<int>(n);
        return errno == EAGAIN || errno == EWOULDBLOCK ? kNothingYet : kFailed;
    }

private:
    const int sock_;
};

bool send_frame(gw::LinkStream& link, std::uint8_t opcode, const std::uint8_t* payload, std::size_t size) {
    auto& frame = g_commands->frame;
    std::array<std::uint8_t, 4> mask{};
    esp_fill_random(mask.data(), mask.size());
    const auto n = gw::websocket_frame(frame.data(), frame.size(), opcode, payload, size, mask);
    return n != 0 && link.send(frame.data(), n);
}

// The TCP connection to the server, or -1.
int connect_server() {
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* found = nullptr;
    char port[8];
    std::snprintf(port, sizeof port, "%u", static_cast<unsigned>(OPENTRAIL_GATEWAY_SERVER_PORT));
    if (getaddrinfo(OPENTRAIL_GATEWAY_SERVER_HOST, port, &hints, &found) != 0 || !found) return -1;
    const int sock = socket(found->ai_family, found->ai_socktype, found->ai_protocol);
    if (sock < 0) {
        freeaddrinfo(found);
        return -1;
    }
    timeval timeout{5, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
    const bool connected = connect(sock, found->ai_addr, found->ai_addrlen) == 0;
    freeaddrinfo(found);
    if (!connected) {
        close(sock);
        return -1;
    }
    return sock;
}

#if OPENTRAIL_GATEWAY_SECURE
// TLS over the open connection, with the server's certificate checked. The log
// line is for the bench: `internal_lowest` is the lowest free internal memory
// during this handshake, `stack_free` the link task's least free stack so far.
bool check_server(SocketStream& socket) {
    static constexpr char kCertificates[] = OPENTRAIL_GATEWAY_SERVER_CERT;
    const bool watching = heap_caps_monitor_local_minimum_free_size_start() == ESP_OK;
    const auto started = now_ms();
    const auto result = g_tls->open(socket, kCertificates, sizeof kCertificates, &now_ms, kHandshakeLimitMs);
    const auto took = now_ms() - started;
    const auto lowest = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
    if (watching) heap_caps_monitor_local_minimum_free_size_stop();
    using Open = gw::TlsStream::Open;
    const char* const said = result == Open::ok                    ? "ok"
                             : result == Open::certificate_refused ? "certificate_refused"
                             : result == Open::bad_settings        ? "bad_settings"
                             : result == Open::no_memory           ? "no_memory"
                             : result == Open::timed_out           ? "timed_out"
                                                                   : "failed";
    ESP_LOGI(kTag, "tls %s certificate=%d handshake_ms=%u internal_lowest=%u internal_minimum=%u stack_free=%u", said,
             g_tls->certificate(), static_cast<unsigned>(took), static_cast<unsigned>(lowest),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    return result == Open::ok;
}
#endif

bool open_websocket(gw::LinkStream& link) {
    std::array<std::uint8_t, 16> key{};
    esp_fill_random(key.data(), key.size());
    if (gw::open_websocket(link, OPENTRAIL_GATEWAY_SERVER_HOST, OPENTRAIL_GATEWAY_SERVER_PORT, kPath, key)) return true;
    ESP_LOGW(kTag, "link refused by the server");
    return false;
}

// A server command waits for the app task; false when the link failed.
bool take_command(gw::LinkStream& link, const char* json, std::size_t size) {
    auto& command = g_commands->incoming;
    if (!gw::decode_command(json, size, command)) {
        ESP_LOGW(kTag, "command not readable bytes=%u", static_cast<unsigned>(size));
        return true;
    }
#if OPENTRAIL_GROUPS_NEARBY
    command.secure = g_guard.secure();
#endif
    auto offer = gw::CommandQueue::Offer::busy;
    if (xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
        // The guard is of this link; g_server_dev1 is of the last welcome.
        offer = g_commands->waiting.offer(command, g_guard.takes_commands() && g_server_dev1.load());
        xSemaphoreGive(g_lock);
    }
    if (offer == gw::CommandQueue::Offer::ignored) ESP_LOGW(kTag, "command ignored: no dev-1 welcome");
    if (offer != gw::CommandQueue::Offer::busy) return true;
    std::array<char, 160> busy{};
    const auto n = gw::encode_failure(busy.data(), busy.size(), command.id_view(), gw::Code::busy);
    return n != 0 && send_frame(link, gw::kOpText, reinterpret_cast<const std::uint8_t*>(busy.data()), n);
}

// False when the link failed or must close.
bool handle_text(gw::LinkStream& link, const char* json, std::size_t size) {
    gw::ServerMessage message{};
    if (!gw::decode_server(json, size, message)) return true;
    switch (message.type) {
    case gw::ServerType::welcome:
        g_guard.welcomed();
        g_server_dev1.store(message.dev1);
#if OPENTRAIL_GROUPS_NEARBY
        g_join_link.store(g_guard.secure() && message.dev1);
#endif
#if OPENTRAIL_SERVER_DIRECT
        g_direct_link.store((g_guard.secure() || kDirectOnAnyLink) && message.direct);
        g_direct_word.store(g_direct_link.load() ? DirectWord::on : DirectWord::off);
#endif
        g_welcomed.store(true);
        g_welcome_new.store(true);
        ESP_LOGI(kTag, "link welcome protocol=%s secure=%d", message.dev1 ? "dev-1" : "dev-0",
                 g_guard.secure() ? 1 : 0);
        break;
    case gw::ServerType::command:
        return take_command(link, json, size);
    case gw::ServerType::ack:
    case gw::ServerType::error:
        if (message.key_refused) {
            g_errors.fetch_add(1);
            g_guard.key_refused();
            ESP_LOGW(kTag, "the server does not take this gateway's key");
            return false;
        }
        // An error names a message the server will never take (it checks the
        // same fields every time): it leaves the outbox like an ack.
        if (message.type == gw::ServerType::error) {
            g_errors.fetch_add(1);
            ESP_LOGW(kTag, "server refused id=%.*s", static_cast<int>(message.id_size), message.id.data());
        }
        if (message.id_size && xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
            bool waited = g_outbox->ack(message.id_view());
#if OPENTRAIL_SERVER_DIRECT
            // A private text stays on the board after an error.
            waited = waited || g_commands->direct.answered(message.id_view(), message.type == gw::ServerType::error);
#endif
            if (waited && message.type == gw::ServerType::ack) g_acked.fetch_add(1);
            xSemaphoreGive(g_lock);
        }
        break;
    default:
        break;
    }
    return true;
}

// One open link: hello, then send what is due and read what comes, until
// either side closes it or it fails.
void run_link(gw::LinkStream& link, SocketStream& socket) {
    if (!g_guard.may_talk()) return;
    std::array<char, gw::kMessageBytes> hello{};
    char boot[9];
    std::snprintf(boot, sizeof boot, "%08lx", static_cast<unsigned long>(g_boot_tag));
#if OPENTRAIL_SERVER_DIRECT
    const bool direct = g_guard.certificate_checked() || kDirectOnAnyLink;
#else
    constexpr bool direct = false;
#endif
    char firmware[56];  // D-467: the same version as the boot log; the server takes 64 bytes
    const auto* description = esp_app_get_description();
    std::snprintf(firmware, sizeof firmware, "meshtrail-gateway %.32s",
                  description != nullptr ? description->version : "unknown");
    const auto size = gw::encode_hello(hello.data(), hello.size(), OPENTRAIL_GATEWAY_NAME, firmware, boot,
                                       true, direct, g_guard.key_for_hello(OPENTRAIL_GATEWAY_KEY));
    if (size == 0 || !send_frame(link, gw::kOpText, reinterpret_cast<const std::uint8_t*>(hello.data()), size)) return;
    g_links.fetch_add(1);
    std::uint64_t last_sent = now_ms();  // our last JSON message (WebSocket pongs do not count)
    std::array<std::uint8_t, kReceiveBytes> in{};
    std::size_t have = 0;
    socket.wait_at_most(200);
    while (g_have_ip.load()) {
        // Send at most one due message per pass, once the server welcomed us.
        if (g_welcomed.load() && xSemaphoreTake(g_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            std::array<char, gw::kMessageBytes> json{};
            std::size_t json_size = 0;
            if (auto* entry = g_outbox->due(now_ms())) {
                json_size = gw::Outbox::write(*entry, now_ms(), json.data(), json.size());
                g_outbox->mark_sent(*entry, now_ms());
            }
#if OPENTRAIL_SERVER_DIRECT
            else if (auto* waiting = g_direct_link.load() ? g_commands->direct.due(now_ms()) : nullptr) {
                json_size = waiting->size;
                std::copy_n(waiting->json.begin(), json_size, json.begin());
                g_commands->direct.mark_sent(*waiting, now_ms());
            }
#endif
            xSemaphoreGive(g_lock);
            if (json_size) {
                if (!send_frame(link, gw::kOpText, reinterpret_cast<const std::uint8_t*>(json.data()), json_size))
                    return;
                g_sent.fetch_add(1);
                last_sent = now_ms();
            }
            std::size_t result_size = 0;
            if (xSemaphoreTake(g_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
                result_size = g_commands->result_size;
                std::copy_n(g_commands->result.begin(), result_size, g_commands->sending.begin());
                g_commands->result_size = 0;
                xSemaphoreGive(g_lock);
            }
            if (result_size) {
                if (!send_frame(link, gw::kOpText,
                                reinterpret_cast<const std::uint8_t*>(g_commands->sending.data()), result_size))
                    return;
                last_sent = now_ms();
            }
        }
        if (g_welcomed.load() && gw::ping_due(last_sent, now_ms())) {
            std::array<char, 32> ping{};
            const auto ping_size = gw::encode_ping(ping.data(), ping.size());
            if (ping_size == 0 ||
                !send_frame(link, gw::kOpText, reinterpret_cast<const std::uint8_t*>(ping.data()), ping_size))
                return;
            last_sent = now_ms();
        }
        const auto n = link.receive(in.data() + have, in.size() - have);
        if (n == gw::LinkStream::kNothingYet) continue;
        if (n <= 0) return;  // closed or failed
        have += static_cast<std::size_t>(n);
        while (true) {
            gw::FrameHeader header{};
            const auto parsed = gw::websocket_parse(in.data(), have, in.size() - 14, header);
            if (parsed == gw::FrameParse::invalid) return;
            if (parsed == gw::FrameParse::need_more || header.header_bytes + header.length > have) break;
            const auto* payload = in.data() + header.header_bytes;
            const auto length = static_cast<std::size_t>(header.length);
            if (header.opcode == gw::kOpClose) return;
            if (header.opcode == gw::kOpPing && !send_frame(link, gw::kOpPong, payload, length)) return;
            // The server's answers are small single frames.
            if (header.opcode == gw::kOpText && header.fin &&
                !handle_text(link, reinterpret_cast<const char*>(payload), length))
                return;
            const auto used = header.header_bytes + length;
            std::memmove(in.data(), in.data() + used, have - used);
            have -= used;
        }
    }
}

// One try: connect, check the server when there is a certificate for it, and
// serve the link until it ends.
void serve_server() {
    const int sock = connect_server();
    if (sock < 0) return;
    SocketStream socket{sock};
#if OPENTRAIL_GATEWAY_SECURE
    if (!check_server(socket)) return;
    gw::LinkStream& link = *g_tls;
    const bool certificate_checked = g_tls->certificate_checked();
#else
    gw::LinkStream& link = socket;
    constexpr bool certificate_checked = false;
#endif
    if (open_websocket(link)) {
        g_guard.opened(certificate_checked);
        ESP_LOGI(kTag, "link open %s:%u", OPENTRAIL_GATEWAY_SERVER_HOST,
                 static_cast<unsigned>(OPENTRAIL_GATEWAY_SERVER_PORT));
        run_link(link, socket);
        ESP_LOGW(kTag, "link closed sent=%u acked=%u errors=%u", static_cast<unsigned>(g_sent.load()),
                 static_cast<unsigned>(g_acked.load()), static_cast<unsigned>(g_errors.load()));
    }
#if OPENTRAIL_GATEWAY_SECURE
    g_tls->close();
#endif
}

void link_task(void*) {
    while (true) {
        if (!g_have_ip.load()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        serve_server();
        const auto wait = g_guard.closed();
        g_welcomed.store(false);
#if OPENTRAIL_SERVER_DIRECT
        g_direct_link.store(false);
#endif
        if (xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
            g_outbox->link_lost();
#if OPENTRAIL_SERVER_DIRECT
            g_commands->direct.link_lost();
#endif
            // The server sends a command without a result again, same id.
            g_commands->waiting.clear();
            g_commands->result_size = 0;
            xSemaphoreGive(g_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}

// App task state: the last text handed to the link, and the last position or
// stop given per member and group.
std::uint32_t g_last_serial = 0;
std::uint32_t g_position_count = 0;
std::uint64_t g_positions_at = 0;
static_assert(gw::Outbox::kPositions >= companion::GroupMemberMessenger::kPairs);

// A roster changed (set from inside the group owner's call), or not yet read.
bool g_rosters_changed = true;
std::uint64_t g_rosters_at = 0;
// Since when a roster is to be read; 0: none is.
std::uint64_t g_rosters_since = 0;

// I-522: the member's name in this group's roster, as the People page shows it,
// or the ID form when it has none. 0: its roster is still to be read; wait.
std::size_t shown_name(std::uint64_t group, const gw::MemberKey& member, std::uint64_t now,
                       std::array<char, gw::kNameBytes>& out) {
    const auto name = g_commands->watch.name_of(group, member);
    if (!name.empty() && name.size() <= out.size()) {
        std::copy(name.begin(), name.end(), out.begin());
        return name.size();
    }
    if (g_rosters_changed && now - g_rosters_since < kNameWaitMs) return 0;
    return gw::member_name(member, out.data(), out.size());
}

void offer_texts(companion::GroupMemberMessenger& messenger, std::uint64_t now) {
    // Texts the server acknowledged leave the board's kept texts (in the
    // phone's place): every text below the lowest still waiting.
    const auto lowest = g_outbox->lowest_text_serial();
    messenger.collect_inbound(lowest ? *lowest - 1 : g_last_serial);
    companion::GroupMemberMessenger::Inbound in{};
    while (g_outbox->text_room() && messenger.next_inbound(g_last_serial, in)) {
        gw::MemberKey member{};
        std::copy_n(in.sender.begin(), member.size(), member.begin());
        std::array<char, gw::kNameBytes> name{};
        const auto name_size = shown_name(in.group, member, now, name);
        if (name_size == 0) break;  // the texts keep their order
        g_last_serial = in.serial;
        char id[gw::kIdBytes];
        const auto id_size = gw::text_id(id, sizeof id, in.group, member, in.number);
        std::array<char, gw::kMessageBytes> json{};
        const auto size = gw::encode_group_text(json.data(), json.size(), {id, id_size}, in.group, member,
                                                {name.data(), name_size}, in.text.data(), in.size);
        // A text the contract cannot carry is skipped (and collected).
        if (size != 0) (void)g_outbox->push(gw::Outbox::Kind::text, in.serial, member, {id, id_size}, json.data(), size);
    }
}

// The id of the next position or stop. They are never resent after a restart,
// so a boot-unique prefix is enough.
std::size_t position_id(char (&id)[gw::kIdBytes]) {
    return static_cast<std::size_t>(std::snprintf(id, sizeof id, "p-%08lx-%lu", static_cast<unsigned long>(g_boot_tag),
                                                  static_cast<unsigned long>(++g_position_count)));
}

// D-414: each member's last word in each group, its position or its stop.
void offer_positions(companion::GroupMemberMessenger& messenger, std::uint64_t now) {
    if (g_welcome_new.exchange(false)) {
        g_commands->positions.welcomed();
        g_positions_at = 0;
    }
    if (g_positions_at != 0 && now - g_positions_at < kPositionScanMs) return;
    g_positions_at = now;
    std::array<char, gw::kMessageBytes> json{};
    char id[gw::kIdBytes];
    gw::MemberKey member{};
    companion::GroupMemberMessenger::Pin pin{};
    for (std::size_t i = 0; messenger.any_pin_at(i, now, pin); ++i) {
        if (pin.stale) continue;
        std::copy_n(pin.member.begin(), member.size(), member.begin());
        const auto lat = pin.position.latitude_e4, lon = pin.position.longitude_e4;
        if (!g_commands->positions.position_due(pin.group, member, lat, lon, pin.heard_at, now)) continue;
        std::array<char, gw::kNameBytes> name{};
        const auto name_size = shown_name(pin.group, member, now, name);
        if (name_size == 0) continue;
        const auto id_size = position_id(id);
        const auto size = gw::encode_position(json.data(), json.size(), {id, id_size}, member,
                                              {name.data(), name_size}, lat, lon, pin.group);
        if (size != 0 && g_outbox->push(gw::Outbox::Kind::position, 0, member, {id, id_size}, json.data(), size,
                                        pin.group, pin.heard_at))
            g_commands->positions.position_given(pin.group, member, lat, lon, pin.heard_at, now);
    }
    companion::GroupMemberMessenger::Stop stop{};
    for (std::size_t i = 0; messenger.any_stop_at(i, now, stop); ++i) {
        std::copy_n(stop.member.begin(), member.size(), member.begin());
        if (!g_commands->positions.stop_due(stop.group, member, stop.heard_at)) continue;
        const auto id_size = position_id(id);
        const auto size = gw::encode_position_gone(json.data(), json.size(), {id, id_size}, member, stop.group);
        if (size != 0 && g_outbox->push(gw::Outbox::Kind::position, 0, member, {id, id_size}, json.data(), size,
                                        stop.group, stop.heard_at))
            g_commands->positions.stop_given(stop.group, member, stop.heard_at, now);
    }
}

#if OPENTRAIL_SERVER_DIRECT
class ShownNames final : public gw::DirectService::Names {
public:
    std::size_t shown(std::uint64_t group, const gw::MemberKey& member, std::uint64_t now,
                      std::array<char, gw::kNameBytes>& out) override {
        return shown_name(group, member, now, out);
    }
};
// App task only; made once the boot tag is known.
gw::DirectService* g_direct = nullptr;
bool g_direct_was_on = false;
#endif

// The app task's view of its members, for one command or look.
class BoardLinks final : public gw::MemberLinks {
public:
    companion::GroupMemberMessenger* messenger{nullptr};
    std::uint64_t now{0};
    bool local(gw::MemberKey& out) override { return companion_group_local_key(out); }
    bool connected(std::uint64_t group, const gw::MemberKey& member) override {
        return messenger && messenger->paired(group, member);
    }
    std::optional<std::uint32_t> heard_ago_s(std::uint64_t group, const gw::MemberKey& member) override {
        const auto at = messenger ? messenger->last_heard(group, member) : 0;
        if (at == 0) return std::nullopt;
        return static_cast<std::uint32_t>(now > at ? (now - at) / 1000 : 0);
    }
    std::optional<gw::Signal> signal(const gw::MemberKey& member) override {
        return g_commands->signals.find(member, now);
    }
#if OPENTRAIL_SERVER_DIRECT
    std::optional<gw::DirectState> direct(std::uint64_t group, const gw::MemberKey& member) override {
        return g_direct ? g_direct->state_of(group, member) : std::nullopt;
    }
    gw::Code may_forget(std::uint64_t group) override {
        return g_direct ? g_direct->may_forget(group) : gw::Code::unavailable;
    }
#endif
#if OPENTRAIL_GROUPS_NEARBY
    void removed_by_admin(std::uint64_t group, const gw::MemberKey& member) override {
        group_nearby_removed_by_admin(group, member);
    }
#endif
};
BoardLinks g_links_view;

std::uint32_t g_event_count = 0;

class EventSink final : public gw::RosterWatch::Sink {
public:
    bool take(const gw::GroupEvent& event) override {
        if (!g_server_dev1.load()) return true;  // a dev-0 server has no use for it
        char id[gw::kIdBytes];
        const auto id_size = static_cast<std::size_t>(
            std::snprintf(id, sizeof id, "e-%08lx-%lu", static_cast<unsigned long>(g_boot_tag),
                          static_cast<unsigned long>(++g_event_count)));
        std::array<char, gw::kMessageBytes> json{};
        const auto size = gw::encode_event(json.data(), json.size(), {id, id_size}, event);
        if (size == 0) return true;
        bool kept = false;
        if (xSemaphoreTake(g_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            kept = g_outbox->push(gw::Outbox::Kind::event, 0, {}, {id, id_size}, json.data(), size);
            xSemaphoreGive(g_lock);
        }
        return kept;
    }
};

#if OPENTRAIL_GROUPS_NEARBY
std::uint64_t g_joins_at = 0;

class JoinSink final : public gw::JoinWatch::Sink {
public:
    void drop(std::string_view id) override {
        if (xSemaphoreTake(g_lock, portMAX_DELAY) != pdTRUE) return;
        (void)g_outbox->ack(id);
        xSemaphoreGive(g_lock);
    }
    bool push(std::string_view id, const char* json, std::size_t size) override {
        if (xSemaphoreTake(g_lock, portMAX_DELAY) != pdTRUE) return false;
        const bool kept = g_outbox->push(gw::Outbox::Kind::event, 0, {}, id, json, size);
        xSemaphoreGive(g_lock);
        return kept;
    }
};
#endif

// At most one command a pass, outside g_lock: it may write flash for a while,
// and the link task must go on.
void serve_commands(std::uint64_t now, companion::GroupMemberMessenger* messenger) {
    const auto groups = companion_gateway_groups();
    if (!groups.backend || !groups.owner || !groups.authority) return;
    bool have = false;
    if (xSemaphoreTake(g_lock, 0) != pdTRUE) return;
    if (const auto* next = g_commands->waiting.next(); next && g_commands->result_size == 0) {
        g_commands->running = *next;
        have = true;
    }
    xSemaphoreGive(g_lock);
    const bool look = g_rosters_changed && (g_rosters_at == 0 || now - g_rosters_at >= kRosterRetryMs);
#if OPENTRAIL_GROUPS_NEARBY
    const bool look_joins = g_join_link.load() && now - g_joins_at >= kJoinLookMs;
#else
    constexpr bool look_joins = false;
#endif
    if (!have && !look && !look_joins) return;
    // As for a phone command: never while a factory reset runs. The command
    // keeps its place until then.
    if (!try_acquire_companion_factory_reset_serialization()) return;
    g_links_view.messenger = messenger;
    g_links_view.now = now;
    static gw::OwnerGroupPort port{*groups.backend, *groups.owner, *groups.authority, g_links_view,
                                   OPENTRAIL_GATEWAY_NAME};
#if OPENTRAIL_GROUPS_NEARBY
    static gw::OwnerJoinPort joins{*groups.owner};
    joins.use(group_nearby_board());
    g_commands->desk.serve_joins(&joins);
    JoinSink join_sink;
#endif
    if (have) {
        auto& command = g_commands->running;
        const auto started = esp_timer_get_time();
        const auto size = g_commands->desk.run(command, port, g_commands->answer.data(), g_commands->answer.size());
        const auto took = static_cast<unsigned>((esp_timer_get_time() - started) / 1000);
        // The messenger learns of a new group at once.
        if (command.kind == gw::CommandKind::create && messenger) messenger->invalidate();
#if OPENTRAIL_GROUPS_NEARBY
        // The code this server will show: it is told when the code stops working.
        if (command.kind == gw::CommandKind::invite && command.secure &&
            std::string_view(g_commands->answer.data(), size).find("\"ok\":true") != std::string_view::npos)
            g_commands->joins.invited(command.group, g_commands->desk.last_invite(), now, join_sink);
#endif
        g_commands_run.fetch_add(1);
        // Never the text, names, codes or keys.
        ESP_LOGI(kTag, "command kind=%u ok=%u bytes=%u ms=%u app_stack minimum_free_bytes=%u internal_minimum=%u",
                 static_cast<unsigned>(command.kind),
                 static_cast<unsigned>(std::string_view(g_commands->answer.data(), size).find("\"ok\":true") !=
                                       std::string_view::npos),
                 static_cast<unsigned>(size), took, static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                 static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
        if (xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
            // Gone from the queue meanwhile: the link was lost, and the server
            // asks again (a change is remembered by the desk).
            if (g_commands->waiting.finish(command.id_view())) {
                std::copy_n(g_commands->answer.begin(), size, g_commands->result.begin());
                g_commands->result_size = size;
            }
            xSemaphoreGive(g_lock);
        }
    } else {
        if (look) {
            g_rosters_at = now;
            g_rosters_changed = false;
            EventSink sink;
            if (!g_commands->watch.look(port, sink)) g_rosters_changed = true;
        }
#if OPENTRAIL_GROUPS_NEARBY
        if (look_joins) {
            g_joins_at = now;
            (void)g_commands->joins.look(joins, join_sink, now);
        }
#endif
    }
    release_companion_factory_reset_serialization();
}

}  // namespace

void log_heap(const char* when) {
    ESP_LOGI(kTag, "heap %s internal_free=%u dma_free=%u dma_largest=%u internal_minimum=%u psram_free=%u", when,
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
}

void start_gateway_link() {
    log_heap("before_wifi");
    void* outbox = heap_caps_calloc(1, sizeof(gw::Outbox), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!outbox) {
        ESP_LOGE(kTag, "outbox allocation failed");
        return;
    }
    void* commands = heap_caps_calloc(1, sizeof(CommandState), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!commands) {
        heap_caps_free(outbox);
        ESP_LOGE(kTag, "command state allocation failed");
        return;
    }
    g_outbox = new (outbox) gw::Outbox();
    g_commands = new (commands) CommandState();
    register_gateway_roster_handler([] { g_rosters_changed = true; });
#if OPENTRAIL_GATEWAY_SECURE
    void* tls = heap_caps_calloc(1, sizeof(gw::TlsStream), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!tls) {
        ESP_LOGE(kTag, "tls allocation failed");
        return;
    }
    g_tls = new (tls) gw::TlsStream();
#endif
    g_lock = xSemaphoreCreateMutexStatic(&g_lock_control);
    g_boot_tag = esp_random();
#if OPENTRAIL_SERVER_DIRECT
    static ShownNames names;
    static gw::DirectService direct{names, g_boot_tag};
    g_direct = &direct;
    g_commands->desk.serve_direct(g_direct);
    // Forget Group from this board's own phone keeps the same rule.
    register_gateway_forget_check([](std::uint64_t group) { return g_direct->may_forget(group) == gw::Code::ok; });
#endif
    if (esp_netif_init() != ESP_OK) {
        ESP_LOGE(kTag, "netif init failed");
        return;
    }
    const auto loop = esp_event_loop_create_default();
    if (loop != ESP_OK && loop != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(kTag, "event loop failed");
        return;
    }
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) {
        ESP_LOGE(kTag, "wifi init failed");
        return;
    }
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi, nullptr, nullptr);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi, nullptr, nullptr);
    wifi_config_t config{};
    std::strncpy(reinterpret_cast<char*>(config.sta.ssid), OPENTRAIL_GATEWAY_WIFI_SSID, sizeof config.sta.ssid);
    std::strncpy(reinterpret_cast<char*>(config.sta.password), OPENTRAIL_GATEWAY_WIFI_PASSWORD,
                 sizeof config.sta.password);
    esp_wifi_set_storage(WIFI_STORAGE_RAM);  // the network is the build's, never kept in NVS
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK ||
        esp_wifi_start() != ESP_OK) {
        ESP_LOGE(kTag, "wifi start failed");
        return;
    }
    std::memset(&config, 0, sizeof config);
    // Its stack is in PSRAM too: the link task only uses the network, never
    // flash, so it never runs while the flash cache is off.
    if (xTaskCreateWithCaps(&link_task, "gw_link", kLinkStackBytes, nullptr, 4, nullptr, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(kTag, "link task failed");
        return;
    }
    ESP_LOGI(kTag, "gateway started name=%s server=%s:%u secure=%d", OPENTRAIL_GATEWAY_NAME,
             OPENTRAIL_GATEWAY_SERVER_HOST, static_cast<unsigned>(OPENTRAIL_GATEWAY_SERVER_PORT), kSecure ? 1 : 0);
    log_heap("after_wifi");
}

void note_gateway_signal(std::uint64_t now, BoardGroupMessagesRuntime& messages,
                         const std::array<std::uint8_t, 3>& packet_status) {
    auto* messenger = g_commands ? messages.gateway_messenger() : nullptr;
    gw::MemberKey member{};
    if (!messenger || !messenger->heard_from(now, member)) return;
    // SX126x GetPacketStatus: byte 2 is the signal's own level (-value/2 dBm),
    // byte 1 the SNR (signed quarter dB). Byte 0 counts the noise as well, so
    // it hardly falls any more for a member far away.
    g_commands->signals.note(member, static_cast<std::int16_t>(-static_cast<int>(packet_status[2]) / 2),
                             static_cast<std::int16_t>(static_cast<std::int8_t>(packet_status[1])), now);
}

void service_gateway_link(std::uint64_t now, BoardGroupMessagesRuntime& messages) {
    if (!g_lock) return;
    auto* messenger = messages.gateway_messenger();
    if (!g_rosters_changed) g_rosters_since = 0;
    else if (g_rosters_since == 0) g_rosters_since = now;
#if OPENTRAIL_SERVER_DIRECT
    if (g_direct) {
        g_direct->at(messenger, now);
        if (const auto word = g_direct_word.exchange(DirectWord::none); word != DirectWord::none) {
            const bool on = word == DirectWord::on;
            g_direct->welcomed(on);
            if (on != g_direct_was_on) ESP_LOGI(kTag, "direct messages on=%u", on ? 1U : 0U);
            g_direct_was_on = on;
        }
    }
#endif
    if (messenger && xSemaphoreTake(g_lock, 0) == pdTRUE) {
        offer_texts(*messenger, now);
        offer_positions(*messenger, now);
#if OPENTRAIL_SERVER_DIRECT
        if (g_direct) g_direct->service(g_commands->direct);
#endif
        xSemaphoreGive(g_lock);
    }
    serve_commands(now, messenger);
}

}  // namespace opentrail::target::heltec_v4_bench
