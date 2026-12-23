#include "gateway_link_runtime.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

#include "board_group_messages_runtime.hpp"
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
#include "opentrail/gateway_link_dev0.hpp"
#include "opentrail/group_member_messenger.hpp"
// Generated at configure time from the build's local settings file (never in
// the repository): OPENTRAIL_GATEWAY_WIFI_SSID, _WIFI_PASSWORD, _SERVER_HOST,
// _SERVER_PORT, _NAME.
#include "gateway_settings.h"

namespace opentrail::target::heltec_v4_bench {
namespace {

namespace gw = opentrail::gateway;
constexpr const char* kTag = "gateway";
constexpr const char* kPath = "/api/gateway/link";
// The contract: reconnect after 5 s, backing off to 60 s.
constexpr std::uint32_t kFirstBackoffMs = 5000, kLongestBackoffMs = 60000;
constexpr std::uint64_t kPositionScanMs = 5000, kPositionRepeatMs = 60000;
constexpr std::size_t kReceiveBytes = 1024;
constexpr std::size_t kFrameBytes = gw::kMessageBytes + 14;

std::atomic<bool> g_have_ip{false};
std::atomic<bool> g_welcomed{false};
StaticSemaphore_t g_lock_control;
SemaphoreHandle_t g_lock = nullptr;
// Under g_lock. In PSRAM (about 10 KB): the board's internal RAM is the
// radio's and Bluetooth's (bench 2026-12-23: with it in internal RAM the radio
// SPI bus found no DMA memory at boot).
gw::Outbox* g_outbox = nullptr;
std::atomic<std::uint32_t> g_sent{0}, g_acked{0}, g_errors{0}, g_links{0};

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

bool send_all(int sock, const std::uint8_t* data, std::size_t size) {
    while (size) {
        const auto n = send(sock, data, size, 0);
        if (n <= 0) return false;
        data += n;
        size -= static_cast<std::size_t>(n);
    }
    return true;
}

bool send_frame(int sock, std::uint8_t opcode, const std::uint8_t* payload, std::size_t size) {
    std::array<std::uint8_t, kFrameBytes> frame{};
    std::array<std::uint8_t, 4> mask{};
    esp_fill_random(mask.data(), mask.size());
    const auto n = gw::websocket_frame(frame.data(), frame.size(), opcode, payload, size, mask);
    return n != 0 && send_all(sock, frame.data(), n);
}

int open_link() {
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
    std::array<std::uint8_t, 16> key{};
    esp_fill_random(key.data(), key.size());
    std::array<char, 256> request{};
    const auto size = gw::websocket_request(request.data(), request.size(), OPENTRAIL_GATEWAY_SERVER_HOST,
                                            OPENTRAIL_GATEWAY_SERVER_PORT, kPath, key);
    std::array<char, 1024> head{};
    std::size_t got = 0;
    if (size == 0 || !send_all(sock, reinterpret_cast<const std::uint8_t*>(request.data()), size)) {
        close(sock);
        return -1;
    }
    // Read the response head one byte at a time, so no frame byte after it is
    // taken here.
    while (got < head.size() && !(got >= 4 && std::memcmp(head.data() + got - 4, "\r\n\r\n", 4) == 0)) {
        if (recv(sock, head.data() + got, 1, 0) != 1) break;
        ++got;
    }
    if (!gw::websocket_accepted(head.data(), got)) {
        ESP_LOGW(kTag, "link refused by the server");
        close(sock);
        return -1;
    }
    return sock;
}

void handle_text(const char* json, std::size_t size) {
    gw::ServerMessage message{};
    if (!gw::decode_server(json, size, message)) return;
    switch (message.type) {
    case gw::ServerType::welcome:
        g_welcomed.store(true);
        ESP_LOGI(kTag, "link welcome");
        break;
    case gw::ServerType::ack:
    case gw::ServerType::error:
        // An error names a message the server will never take (it checks the
        // same fields every time): it leaves the outbox like an ack.
        if (message.type == gw::ServerType::error) {
            g_errors.fetch_add(1);
            ESP_LOGW(kTag, "server refused id=%.*s", static_cast<int>(message.id_size), message.id.data());
        }
        if (message.id_size && xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
            if (g_outbox->ack(message.id_view()) && message.type == gw::ServerType::ack) g_acked.fetch_add(1);
            xSemaphoreGive(g_lock);
        }
        break;
    default:
        break;
    }
}

// One open link: hello, then send what is due and read what comes, until
// either side closes it or it fails.
void run_link(int sock) {
    std::array<char, gw::kMessageBytes> hello{};
    char firmware[] = "meshtrail-gateway dev-0";
    const auto size = gw::encode_hello(hello.data(), hello.size(), OPENTRAIL_GATEWAY_NAME, firmware);
    if (size == 0 || !send_frame(sock, gw::kOpText, reinterpret_cast<const std::uint8_t*>(hello.data()), size)) return;
    g_links.fetch_add(1);
    std::uint64_t last_sent = now_ms();  // our last JSON message (WebSocket pongs do not count)
    std::array<std::uint8_t, kReceiveBytes> in{};
    std::size_t have = 0;
    timeval poll{0, 200000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &poll, sizeof poll);
    while (g_have_ip.load()) {
        // Send at most one due message per pass, once the server welcomed us.
        if (g_welcomed.load() && xSemaphoreTake(g_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            std::array<char, gw::kMessageBytes> json{};
            std::size_t json_size = 0;
            if (auto* entry = g_outbox->due(now_ms())) {
                json_size = entry->size;
                std::copy_n(entry->json.begin(), json_size, json.begin());
                g_outbox->mark_sent(*entry, now_ms());
            }
            xSemaphoreGive(g_lock);
            if (json_size) {
                if (!send_frame(sock, gw::kOpText, reinterpret_cast<const std::uint8_t*>(json.data()), json_size))
                    return;
                g_sent.fetch_add(1);
                last_sent = now_ms();
            }
        }
        if (g_welcomed.load() && gw::ping_due(last_sent, now_ms())) {
            std::array<char, 32> ping{};
            const auto ping_size = gw::encode_ping(ping.data(), ping.size());
            if (ping_size == 0 ||
                !send_frame(sock, gw::kOpText, reinterpret_cast<const std::uint8_t*>(ping.data()), ping_size))
                return;
            last_sent = now_ms();
        }
        const auto n = recv(sock, in.data() + have, in.size() - have, 0);
        if (n == 0) return;  // closed
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;
            return;
        }
        have += static_cast<std::size_t>(n);
        while (true) {
            gw::FrameHeader header{};
            const auto parsed = gw::websocket_parse(in.data(), have, in.size() - 14, header);
            if (parsed == gw::FrameParse::invalid) return;
            if (parsed == gw::FrameParse::need_more || header.header_bytes + header.length > have) break;
            const auto* payload = in.data() + header.header_bytes;
            const auto length = static_cast<std::size_t>(header.length);
            if (header.opcode == gw::kOpClose) return;
            if (header.opcode == gw::kOpPing && !send_frame(sock, gw::kOpPong, payload, length)) return;
            // The server's answers are small single frames.
            if (header.opcode == gw::kOpText && header.fin) handle_text(reinterpret_cast<const char*>(payload), length);
            const auto used = header.header_bytes + length;
            std::memmove(in.data(), in.data() + used, have - used);
            have -= used;
        }
    }
}

void link_task(void*) {
    std::uint32_t backoff = kFirstBackoffMs;
    while (true) {
        if (!g_have_ip.load()) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        const int sock = open_link();
        if (sock >= 0) {
            ESP_LOGI(kTag, "link open %s:%u", OPENTRAIL_GATEWAY_SERVER_HOST,
                     static_cast<unsigned>(OPENTRAIL_GATEWAY_SERVER_PORT));
            backoff = kFirstBackoffMs;
            run_link(sock);
            shutdown(sock, SHUT_RDWR);
            close(sock);
            ESP_LOGW(kTag, "link closed sent=%u acked=%u errors=%u", static_cast<unsigned>(g_sent.load()),
                     static_cast<unsigned>(g_acked.load()), static_cast<unsigned>(g_errors.load()));
        }
        g_welcomed.store(false);
        if (xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE) {
            g_outbox->link_lost();
            xSemaphoreGive(g_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(backoff));
        backoff = std::min(kLongestBackoffMs, backoff * 2);
    }
}

// App task state: the last text handed to the link, and the last position
// sent per member.
std::uint32_t g_last_serial = 0;
std::uint32_t g_position_count = 0;
std::uint32_t g_boot_tag = 0;  // random per boot, for position ids
std::uint64_t g_positions_at = 0;
struct Sent {
    gw::MemberKey member{};
    location::v1::Coordinates position{};
    std::uint64_t at{0};
};
std::array<Sent, 16> g_positions{};

void offer_texts(companion::GroupMemberMessenger& messenger) {
    // Texts the server acknowledged leave the board's kept texts (in the
    // phone's place): every text below the lowest still waiting.
    const auto lowest = g_outbox->lowest_text_serial();
    messenger.collect_inbound(lowest ? *lowest - 1 : g_last_serial);
    companion::GroupMemberMessenger::Inbound in{};
    while (!g_outbox->full() && messenger.next_inbound(g_last_serial, in)) {
        g_last_serial = in.serial;
        gw::MemberKey member{};
        std::copy_n(in.sender.begin(), member.size(), member.begin());
        char name[gw::kNameBytes];
        const auto name_size = gw::member_name(member, name, sizeof name);
        char id[gw::kIdBytes];
        const auto id_size = gw::text_id(id, sizeof id, in.group, member, in.number);
        std::array<char, gw::kMessageBytes> json{};
        const auto size = gw::encode_group_text(json.data(), json.size(), {id, id_size}, in.group, member,
                                                {name, name_size}, in.text.data(), in.size);
        // A text the contract cannot carry is skipped (and collected).
        if (size != 0) (void)g_outbox->push(gw::Outbox::Kind::text, in.serial, member, {id, id_size}, json.data(), size);
    }
}

void offer_positions(companion::GroupMemberMessenger& messenger, std::uint64_t now) {
    if (g_positions_at != 0 && now - g_positions_at < kPositionScanMs) return;
    g_positions_at = now;
    companion::GroupMemberMessenger::Pin pin{};
    for (std::size_t i = 0; messenger.any_pin_at(i, now, pin); ++i) {
        if (pin.stale) continue;
        gw::MemberKey member{};
        std::copy_n(pin.member.begin(), member.size(), member.begin());
        auto slot = std::find_if(g_positions.begin(), g_positions.end(), [&](const Sent& s) { return s.member == member; });
        if (slot == g_positions.end())
            slot = std::min_element(g_positions.begin(), g_positions.end(),
                                    [](const Sent& a, const Sent& b) { return a.at < b.at; });
        const bool moved = slot->member != member || slot->position.latitude_e4 != pin.position.latitude_e4 ||
                           slot->position.longitude_e4 != pin.position.longitude_e4;
        if (!moved && now - slot->at < kPositionRepeatMs) continue;
        char name[gw::kNameBytes];
        const auto name_size = gw::member_name(member, name, sizeof name);
        char id[gw::kIdBytes];
        // Positions are never resent after a restart, so a boot-unique prefix is enough.
        const auto id_size = static_cast<std::size_t>(std::snprintf(
            id, sizeof id, "p-%08lx-%lu", static_cast<unsigned long>(g_boot_tag),
            static_cast<unsigned long>(++g_position_count)));
        std::array<char, gw::kMessageBytes> json{};
        const auto size = gw::encode_position(json.data(), json.size(), {id, id_size}, member, {name, name_size},
                                              pin.position.latitude_e4, pin.position.longitude_e4);
        if (size == 0 || !g_outbox->push(gw::Outbox::Kind::position, 0, member, {id, id_size}, json.data(), size))
            continue;
        *slot = {member, pin.position, now};
    }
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
    g_outbox = new (outbox) gw::Outbox();
    g_lock = xSemaphoreCreateMutexStatic(&g_lock_control);
    g_boot_tag = esp_random();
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
    if (xTaskCreateWithCaps(&link_task, "gw_link", 6144, nullptr, 4, nullptr, MALLOC_CAP_SPIRAM) != pdPASS) {
        ESP_LOGE(kTag, "link task failed");
        return;
    }
    ESP_LOGI(kTag, "gateway started name=%s server=%s:%u", OPENTRAIL_GATEWAY_NAME, OPENTRAIL_GATEWAY_SERVER_HOST,
             static_cast<unsigned>(OPENTRAIL_GATEWAY_SERVER_PORT));
    log_heap("after_wifi");
}

void service_gateway_link(std::uint64_t now, BoardGroupMessagesRuntime& messages) {
    if (!g_lock || xSemaphoreTake(g_lock, 0) != pdTRUE) return;
    if (auto* messenger = messages.gateway_messenger()) {
        offer_texts(*messenger);
        offer_positions(*messenger, now);
    }
    xSemaphoreGive(g_lock);
}

}  // namespace opentrail::target::heltec_v4_bench
