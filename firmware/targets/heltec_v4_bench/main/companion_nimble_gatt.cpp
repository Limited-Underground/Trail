#include "board_device_features.hpp"
#include "companion_nimble_gatt.hpp"

#include "companion_phone_text_gatt.hpp"

#include "companion_gatt_layout.hpp"
#include "companion_connection_diagnostics.hpp"
#include "companion_nimble_runtime.hpp"
#include "companion_configuration_lane.hpp"
#include "companion_group_runtime.hpp"
#if OPENTRAIL_GROUPS_NEARBY
#include "board_group_nearby_runtime.hpp"
#endif
#if OPENTRAIL_SERVER_DIRECT
#include "board_group_messages_runtime.hpp"
#endif
#if OPENTRAIL_RADIO_RUNTIME
#include "board_direct_runtime.hpp"
#endif
#include "opentrail/selected_enrollment_request_owner.hpp"
#include "opentrail/pairing_result_owner.hpp"
#include "confirmation_evaluation_config.hpp"
#include "opentrail/companion_confirmation_codec.hpp"
#if OPENTRAIL_CONFIRMATION_EVALUATION
#include "confirmation_evaluation_backend.hpp"
#include "confirmation_runtime_guard.hpp"
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "host/ble_att.h"
#include "host/ble_gap.h"
#include "host/ble_gatt.h"
#include "host/ble_hs.h"
#include "host/ble_hs_mbuf.h"
#include "host/ble_l2cap.h"
#include "host/ble_uuid.h"
#include "os/os_mbuf.h"
#include "nimble/nimble_port.h"
#include "opentrail/companion_public_link_info.hpp"
#include "opentrail/companion_region_catalog.hpp"
#include <sodium/utils.h>

namespace opentrail::target::heltec_v4_bench {
namespace {

using namespace opentrail::companion;

constexpr char kLogTag[] = "companion_gatt";
#if OPENTRAIL_CONFIRMATION_EVALUATION
constexpr std::uint8_t kSelectedConfigurationMinor = kConfirmationEvaluationMinor;
constexpr std::uint8_t kSelectedConfigurationCapabilities = kConfirmationEvaluationCapabilities;
#else
constexpr std::uint8_t kSelectedConfigurationMinor = kPublicProfileMinor;
constexpr std::uint8_t kSelectedConfigurationCapabilities = 0xff;
#endif

constexpr std::uint8_t kMinimumKeyBytes =
    kCompanionGattMinimumSecurityKeyBytes;

constexpr std::array<std::uint8_t,
                     kCompanionAuthorizationProtocolInfoBytes>
    kAuthorizationProtocolInfo{
        0x4F, 0x54, 0x42, 0x30, 0x01, 0x00, 0x01, 0x3F,
        0x80, 0x00, 0x97, 0x00, 0x10, 0x01, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,  // D-353: step 1, oldest app step 1
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // feature bits (none in this fixed check)
    };

constexpr std::array<std::uint8_t, 16> kServiceUuidBytes{
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x00, 0x2A, 0x0F, 0x5E,
};
constexpr std::array<std::uint8_t, 16> kProtocolInfoUuidBytes{
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x01, 0x2A, 0x0F, 0x5E,
};
constexpr std::array<std::uint8_t, 16> kCommandUuidBytes{
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x02, 0x2A, 0x0F, 0x5E,
};
constexpr std::array<std::uint8_t, 16> kStreamUuidBytes{
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x03, 0x2A, 0x0F, 0x5E,
};
constexpr std::array<std::uint8_t, 16> kPublicLinkInfoUuidBytes{
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x04, 0x2A, 0x0F, 0x5E,
};

const ble_uuid128_t kServiceUuid = BLE_UUID128_INIT(
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x00, 0x2A, 0x0F, 0x5E);
const ble_uuid128_t kProtocolInfoUuid = BLE_UUID128_INIT(
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x01, 0x2A, 0x0F, 0x5E);
const ble_uuid128_t kCommandUuid = BLE_UUID128_INIT(
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x02, 0x2A, 0x0F, 0x5E);
const ble_uuid128_t kStreamUuid = BLE_UUID128_INIT(
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x03, 0x2A, 0x0F, 0x5E);
const ble_uuid128_t kPublicLinkInfoUuid = BLE_UUID128_INIT(
    0xD0, 0xB7, 0x43, 0x1F, 0x4F, 0x0C, 0x10, 0xA2,
    0xA3, 0x4E, 0x6B, 0x7C, 0x04, 0x2A, 0x0F, 0x5E);
const ble_uuid16_t kStreamCccdUuid =
    BLE_UUID16_INIT(BLE_GATT_DSC_CLT_CFG_UUID16);

constexpr ble_gatt_chr_flags kProtocolInfoFlags =
    BLE_GATT_CHR_F_READ |
    BLE_GATT_CHR_F_READ_ENC |
    BLE_GATT_CHR_F_READ_AUTHEN |
    BLE_GATT_CHR_F_READ_AUTHOR;
constexpr ble_gatt_chr_flags kCommandFlags =
    BLE_GATT_CHR_F_WRITE |
    BLE_GATT_CHR_F_WRITE_ENC |
    BLE_GATT_CHR_F_WRITE_AUTHEN |
    BLE_GATT_CHR_F_WRITE_AUTHOR;
constexpr ble_gatt_chr_flags kStreamFlags =
    BLE_GATT_CHR_F_INDICATE |
    BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC |
    BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN |
    BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHOR;
constexpr ble_gatt_chr_flags kPublicLinkInfoFlags =
    BLE_GATT_CHR_F_READ;

CompanionGattAuthorizationCallbackAdapter* g_adapter = nullptr;
bool g_service_added = false;
bool g_handles_bound = false;
std::uint16_t g_service_handle = 0;
std::uint16_t g_protocol_info_handle = 0;
std::uint16_t g_command_handle = 0;
std::uint16_t g_stream_handle = 0;
std::uint16_t g_public_link_info_handle = 0;
std::uint16_t g_stream_cccd_handle = 0;

StaticSemaphore_t g_configuration_mutex_storage{};
SemaphoreHandle_t g_configuration_mutex = nullptr;
class GattLock {
public:
    GattLock() : locked_(g_configuration_mutex != nullptr &&
        xSemaphoreTakeRecursive(g_configuration_mutex, portMAX_DELAY) == pdTRUE) {}
    ~GattLock() { if (locked_) xSemaphoreGiveRecursive(g_configuration_mutex); }
    explicit operator bool() const { return locked_; }
private: bool locked_;
};

DeviceNameAuthority g_configuration_authority{};
bool g_configuration_selected = false;
bool g_configuration_revoked = false;
DeviceNamePersistence* g_configuration_storage = nullptr;
RegionPersistence* g_configuration_region_storage = nullptr;
ConfigurationRegionPayload g_configuration_region_cache{};
DeviceNamePayload g_configuration_name_cache{};
bool g_configuration_name_loaded = false;
std::uint64_t g_configuration_blocked_generation = 0;
std::uint64_t g_configuration_token = (std::uint64_t{1} << 63);
ConfigurationLane g_configuration_lane{};
ConfigurationParametersContinuation g_parameters_continuation;
CompanionPhoneTextBackend* g_phone_text_backend = nullptr;
std::uint16_t g_phone_text_connection = BLE_HS_CONN_HANDLE_NONE;
// Only the app task accesses this backend binding and staged event.
DeviceNameContext g_phone_text_backend_context{};
ConfigurationLane g_phone_text_event{};

std::uint8_t configuration_wire_minor() {
    return g_phone_text_backend == nullptr ? kSelectedConfigurationMinor : phone_text_gatt::profile;
}
// D-110: the phone's board pairing request lasts 5 minutes.
SelectedEnrollmentRequestOwner g_selected_enrollment_requests{SelectedEnrollmentRequestOwner::kBoardPairingLimitMs};
ConfigurationPhoneStatus g_phone_status;
PairingResultOwner g_pairing_result;
ble_npl_event g_configuration_response_event{};
void configuration_response_event(ble_npl_event*);
ConfigurationDispatcher* g_configuration_dispatcher = nullptr;
ConfigurationConfirmationBackend* g_confirmation_backend = nullptr;
ConfigurationLocationBackend* g_location_backend = nullptr;
ConfigurationDirectBackend* g_direct_backend = nullptr;
void update_configuration_authority();
class ConfigurationSource final : public DeviceNameAuthoritySource {
public:
    explicit ConfigurationSource(bool requires_ready = false) : requires_ready_(requires_ready) {}
    DeviceNameAuthority current() noexcept override {
        GattLock lock;
        if (!lock) return {};
        update_configuration_authority();
        auto result = g_configuration_authority;
        if (requires_ready_ && g_phone_status.ready(result, result.context.transport_generation)) {
            result.phase = DeviceNamePhase::ready;
        }
        const auto tick = esp_timer_get_time();
        result.now_ms = tick < 0 ? std::numeric_limits<std::uint64_t>::max() : static_cast<std::uint64_t>(tick) / 1000;
        return result;
    }
private:
    bool requires_ready_;
};
ConfigurationSource g_configuration_source;
#if OPENTRAIL_RADIO_RUNTIME
ConfigurationSource g_location_source{true};
#endif
#if OPENTRAIL_CONFIRMATION_EVALUATION
bool confirmation_dispatcher_ready() {
    return g_configuration_dispatcher != nullptr && g_configuration_dispatcher->ready();
}
ConfirmationReadySource g_confirmation_source{g_configuration_source,
    confirmation_dispatcher_ready, companion_confirmation_runtime_current};
#endif

class NimbleIndicationPort final : public CompanionGattIndicationPort {
public:
    CompanionGattSinkError reserve(
        std::uint16_t connection_handle,
        std::uint64_t transport_generation,
        std::uint32_t session_nonce,
        std::uint16_t stream_value_handle,
        std::uint64_t delivery_token,
        std::size_t max_response_bytes) override {
        if (reserved_ != nullptr || pending_ ||
            connection_handle == BLE_HS_CONN_HANDLE_NONE ||
            transport_generation == 0 || session_nonce == 0 ||
            stream_value_handle == 0 ||
            delivery_token == 0 || max_response_bytes == 0 ||
            max_response_bytes >
                std::numeric_limits<std::uint16_t>::max()) {
            return CompanionGattSinkError::busy;
        }
        auto* candidate = os_msys_get_pkthdr(
            static_cast<std::uint16_t>(max_response_bytes), 0);
        if (candidate == nullptr ||
            OS_MBUF_TRAILINGSPACE(candidate) < max_response_bytes) {
            if (candidate != nullptr) {
                os_mbuf_free_chain(candidate);
            }
            return CompanionGattSinkError::failed;
        }
        reserved_ = candidate;
        connection_handle_ = connection_handle;
        transport_generation_ = transport_generation;
        session_nonce_ = session_nonce;
        stream_value_handle_ = stream_value_handle;
        delivery_token_ = delivery_token;
        return CompanionGattSinkError::none;
    }

    CompanionGattSinkError submit_reserved(
        std::uint16_t connection_handle,
        std::uint64_t transport_generation,
        std::uint32_t session_nonce,
        std::uint16_t stream_value_handle,
        std::uint64_t delivery_token,
        radio::ByteView response) override {
        if (reserved_ == nullptr || pending_ || response.data == nullptr ||
            response.size == 0 || connection_handle != connection_handle_ ||
            transport_generation != transport_generation_ ||
            session_nonce != session_nonce_ ||
            stream_value_handle != stream_value_handle_ ||
            delivery_token != delivery_token_ ||
            OS_MBUF_TRAILINGSPACE(reserved_) < response.size) {
            return CompanionGattSinkError::failed;
        }
        if (os_mbuf_append(reserved_, response.data, response.size) != 0) {
            return CompanionGattSinkError::failed;
        }
        auto* outgoing = reserved_;
        reserved_ = nullptr;
        pending_ = true;
        const auto result = ble_gatts_indicate_custom(
            connection_handle_, stream_value_handle_, outgoing);
        if (result != 0) {
            ESP_LOGE(kLogTag, "claim indication submit failed rc=%d", result);
            pending_ = false;
            clear_tuple();
            return CompanionGattSinkError::failed;
        }
        return CompanionGattSinkError::none;
    }

    void cancel_reservation(std::uint64_t delivery_token) override {
        if (reserved_ != nullptr && delivery_token == delivery_token_) {
            os_mbuf_free_chain(reserved_);
            reserved_ = nullptr;
            clear_tuple();
        }
    }

    void abandon_indication(std::uint64_t delivery_token) override {
        if (pending_ && delivery_token == delivery_token_) {
            pending_ = false;
            clear_tuple();
        }
    }

    void bind_exchange(
        std::uint64_t delivery_token,
        std::uint32_t exchange_id) override {
        if (pending_ && delivery_token == delivery_token_ && exchange_id != 0) {
            exchange_id_ = exchange_id;
        }
    }

    void observe_completion(std::uint64_t delivery_token) override {
        if (pending_ && delivery_token == delivery_token_) {
            pending_ = false;
            clear_tuple();
        }
    }

    [[nodiscard]] CompanionGattAdapterPendingIndication pending_tuple() const {
        if (!pending_ || connection_handle_ == BLE_HS_CONN_HANDLE_NONE ||
            transport_generation_ == 0 || session_nonce_ == 0 ||
            exchange_id_ == 0 || stream_value_handle_ == 0 ||
            delivery_token_ == 0) {
            return {};
        }
        return {
            true,
            connection_handle_,
            transport_generation_,
            session_nonce_,
            exchange_id_,
            stream_value_handle_,
            delivery_token_,
        };
    }

private:
    void clear_tuple() {
        connection_handle_ = BLE_HS_CONN_HANDLE_NONE;
        transport_generation_ = 0;
        session_nonce_ = 0;
        exchange_id_ = 0;
        stream_value_handle_ = 0;
        delivery_token_ = 0;
    }

    os_mbuf* reserved_{nullptr};
    bool pending_{false};
    std::uint16_t connection_handle_{BLE_HS_CONN_HANDLE_NONE};
    std::uint64_t transport_generation_{0};
    std::uint32_t session_nonce_{0};
    std::uint32_t exchange_id_{0};
    std::uint16_t stream_value_handle_{0};
    std::uint64_t delivery_token_{0};
};

NimbleIndicationPort g_indication_port;

int protocol_info_access(std::uint16_t connection_handle,
                         std::uint16_t attribute_handle,
                         ble_gatt_access_ctxt* context,
                         void* argument);
int public_link_info_access(std::uint16_t connection_handle,
                            std::uint16_t attribute_handle,
                            ble_gatt_access_ctxt* context,
                            void* argument);
int command_access(std::uint16_t connection_handle,
                   std::uint16_t attribute_handle,
                   ble_gatt_access_ctxt* context,
                   void* argument);
int stream_access(std::uint16_t connection_handle,
                  std::uint16_t attribute_handle,
                  ble_gatt_access_ctxt* context,
                  void* argument);

#if !OPENTRAIL_CONFIRMATION_EVALUATION
// Version 1 indicates pairing-result support. Version 2 additionally indicates
// the F11 device-parameter reads. The descriptor UUID and handle stay fixed.
const ble_uuid128_t kPairingResultFeatureUuid = BLE_UUID128_INIT(
    0x84, 0xaa, 0x60, 0x74, 0x52, 0x8a, 0x8b, 0x86,
    0xd3, 0x4c, 0xb7, 0x1d, 0x1d, 0xdc, 0x53, 0x8d);
int pairing_result_feature_access(std::uint16_t, std::uint16_t,
                                 ble_gatt_access_ctxt* context, void*) {
    if (context == nullptr || context->om == nullptr ||
        context->op != BLE_GATT_ACCESS_OP_READ_DSC) return BLE_ATT_ERR_READ_NOT_PERMITTED;
    constexpr std::uint8_t version = 2;
    return os_mbuf_append(context->om, &version, sizeof(version)) == 0
        ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}
ble_gatt_dsc_def kPairingResultDescriptors[] = {
    {&kPairingResultFeatureUuid.u, BLE_ATT_F_READ, 0, pairing_result_feature_access, nullptr},
    {},
};
#endif

const ble_gatt_chr_def kCharacteristics[] = {
    {&kProtocolInfoUuid.u, protocol_info_access, nullptr,
#if OPENTRAIL_CONFIRMATION_EVALUATION
     nullptr,
#else
     kPairingResultDescriptors,
#endif
     kProtocolInfoFlags, kMinimumKeyBytes, &g_protocol_info_handle, nullptr},
    {&kCommandUuid.u, command_access, nullptr, nullptr,
     kCommandFlags, kMinimumKeyBytes, &g_command_handle, nullptr},
    {&kStreamUuid.u, stream_access, nullptr, nullptr,
     kStreamFlags, kMinimumKeyBytes, &g_stream_handle, nullptr},
    {&kPublicLinkInfoUuid.u, public_link_info_access, nullptr, nullptr,
     kPublicLinkInfoFlags, 0, &g_public_link_info_handle, nullptr},
    {},
};

const ble_gatt_svc_def kServices[] = {
    {BLE_GATT_SVC_TYPE_PRIMARY, &kServiceUuid.u, nullptr, kCharacteristics},
    {},
};

template <std::size_t Size>
bool uuid_bytes_equal(const ble_uuid128_t& uuid,
                      const std::array<std::uint8_t, Size>& expected) {
    static_assert(Size == sizeof(uuid.value));
    if (uuid.u.type != BLE_UUID_TYPE_128) {
        return false;
    }
    for (std::size_t index = 0; index < Size; ++index) {
        if (uuid.value[index] != expected[index]) {
            return false;
        }
    }
    return true;
}

std::uint64_t now_ms() {
    const auto microseconds = esp_timer_get_time();
    return microseconds <= 0
               ? 0
               : static_cast<std::uint64_t>(microseconds) / 1000U;
}

void update_configuration_authority() {
    if (g_configuration_revoked) {
        g_configuration_authority.phase = DeviceNamePhase::revoked;
        g_phone_status.clear();
        g_pairing_result.retire();
        g_selected_enrollment_requests.retire();
        return;
    }
    const auto status = g_adapter == nullptr ? CompanionGattAdapterStatus{} : g_adapter->status();
    const auto& life = status.lifecycle;
    // I-258: the owner generation is the stored owner's (a fresh random value
    // per owner), so slots and requests bound to an earlier owner never match.
    // No stored owner, no protected configuration. V1 has one owner per
    // device; device and runtime stay fixed.
    const std::uint64_t owner_generation = companion_owner_generation();
    const bool allowed = g_configuration_selected && owner_generation != 0 && status.connected &&
        status.secure_bond && life.encrypted && life.authenticated_bond &&
        life.application_authorized && life.normal_session_active &&
        life.indication_subscribed && life.att_mtu >= 151 &&
        !life.faulted && !companion_app_factory_reset_blocks_protected_access();
    if (!allowed) {
        if (g_configuration_selected) {
            g_configuration_blocked_generation = status.transport_generation;
            g_configuration_selected = false;
        }
        g_configuration_authority.phase = DeviceNamePhase::disconnected;
        g_configuration_authority.now_ms = now_ms();
        g_pairing_result.observe(g_configuration_authority);
        g_phone_status.clear();
        if (g_selected_enrollment_requests.pending())
            (void)g_selected_enrollment_requests.observe(
                g_configuration_authority,
                g_selected_enrollment_requests.request().connection_handle);
        return;
    }
    g_configuration_authority = {DeviceNamePhase::connected,
        {1, 1, 1, owner_generation, status.transport_generation,
         status.transport_generation, life.session_nonce}, now_ms()};
    g_phone_status.observe(g_configuration_authority);
    g_pairing_result.observe(g_configuration_authority);
    if (g_selected_enrollment_requests.pending())
        (void)g_selected_enrollment_requests.observe(
            g_configuration_authority,
            g_selected_enrollment_requests.request().connection_handle);
}

void cancel_enrollment_for_lane(const ConfigurationLane& lane) {
    const auto pending = g_selected_enrollment_requests.request();
    if (lane.occupied && pending.connection_handle == lane.connection &&
        pending.authority == lane.context &&
        pending.delivery_token == lane.token &&
        pending.exchange_id == lane.exchange)
        (void)g_selected_enrollment_requests.cancel_exact(pending);
}

void clear_configuration_lane() {
    if (g_configuration_lane.occupied) {
        cancel_enrollment_for_lane(g_configuration_lane);
        g_indication_port.cancel_reservation(g_configuration_lane.token);
        g_indication_port.abandon_indication(g_configuration_lane.token);
        if (g_phone_text_backend != nullptr || configuration_request_wiped(g_configuration_lane.request_kind)) {
            sodium_memzero(g_configuration_lane.record.data(), g_configuration_lane.record.size());
        }
    }
    g_configuration_lane = {};
    g_parameters_continuation.clear();
}

bool is_factory_reset_command(radio::ByteView encoded) {
    const auto fragment = decode_companion_fragment(encoded);
    if (!fragment.decoded() ||
        fragment.fragment.kind != CompanionFrameKind::action_request ||
        fragment.fragment.fragment_index != 0 ||
        fragment.fragment.fragment_count != 1) {
        return false;
    }
    const auto action = decode_companion_action_request(
        {fragment.fragment.payload.data(),
         fragment.fragment.payload_bytes});
    return action.decoded() &&
           action.value.kind == CompanionActionKind::factory_reset;
}

void registration_callback(ble_gatt_register_ctxt* context, void* argument) {
    if (context == nullptr || argument != g_adapter || g_adapter == nullptr) {
        return;
    }
    if (context->op == BLE_GATT_REGISTER_OP_SVC &&
        context->svc.svc_def == &kServices[0]) {
        g_service_handle = context->svc.handle;
        return;
    }
    if (context->op != BLE_GATT_REGISTER_OP_CHR ||
        context->chr.svc_def != &kServices[0]) {
        return;
    }
    if (context->chr.chr_def == &kCharacteristics[0]) {
        g_protocol_info_handle = context->chr.val_handle;
    } else if (context->chr.chr_def == &kCharacteristics[1]) {
        g_command_handle = context->chr.val_handle;
    } else if (context->chr.chr_def == &kCharacteristics[2]) {
        g_stream_handle = context->chr.val_handle;
    } else if (context->chr.chr_def == &kCharacteristics[3]) {
        g_public_link_info_handle = context->chr.val_handle;
    }
}

bool ensure_exact_registered_handles() {
    if (g_handles_bound) {
        return true;
    }
    if (!g_service_added || g_adapter == nullptr || g_service_handle == 0 ||
        g_protocol_info_handle == 0 || g_command_handle == 0 ||
        g_stream_handle == 0) {
        return false;
    }
    if (g_public_link_info_handle == 0) {
        return false;
    }
    std::uint16_t service = 0;
    std::uint16_t protocol = 0;
    std::uint16_t command = 0;
    std::uint16_t stream = 0;
    std::uint16_t public_link_info = 0;
    std::uint16_t cccd = 0;
    if (ble_gatts_find_svc(&kServiceUuid.u, &service) != 0 ||
        ble_gatts_find_chr(&kServiceUuid.u, &kProtocolInfoUuid.u,
                           nullptr, &protocol) != 0 ||
        ble_gatts_find_chr(&kServiceUuid.u, &kCommandUuid.u,
                           nullptr, &command) != 0 ||
        ble_gatts_find_chr(&kServiceUuid.u, &kStreamUuid.u,
                           nullptr, &stream) != 0 ||
        ble_gatts_find_chr(&kServiceUuid.u, &kPublicLinkInfoUuid.u,
                           nullptr, &public_link_info) != 0 ||
        ble_gatts_find_dsc(&kServiceUuid.u, &kStreamUuid.u,
                           &kStreamCccdUuid.u,
                           &cccd) != 0 ||
        service != g_service_handle || protocol != g_protocol_info_handle ||
        command != g_command_handle || stream != g_stream_handle ||
        public_link_info != g_public_link_info_handle ||
        cccd == 0 || cccd == stream) {
        return false;
    }
#if !OPENTRAIL_CONFIRMATION_EVALUATION
    // Storage keys for CCCDs and the Android cache both depend on this map.
    const ble_uuid16_t standard_gatt = BLE_UUID16_INIT(0x1801);
    const ble_uuid16_t service_changed_uuid = BLE_UUID16_INIT(0x2a05);
    std::uint16_t service_changed = 0;
    std::uint16_t pairing_feature = 0;
    if (ble_gatts_find_chr(&standard_gatt.u, &service_changed_uuid.u,
                           nullptr, &service_changed) != 0 ||
        ble_gatts_find_dsc(&kServiceUuid.u, &kProtocolInfoUuid.u,
                           &kPairingResultFeatureUuid.u, &pairing_feature) != 0 ||
        !companion_gatt_layout::matches_current(service_changed, service, protocol,
                                                pairing_feature, command, stream,
                                                cccd, public_link_info)) {
        return false;
    }
#endif
    if (g_adapter->register_handles({protocol, command, stream, cccd}) !=
        CompanionGattAdapterError::none) {
        return false;
    }
    g_stream_cccd_handle = cccd;
    g_handles_bound = true;
    return true;
}

int read_link_security(std::uint16_t connection_handle,
                       CompanionGattAdapterLinkSecurity& security) {
    if (g_adapter == nullptr || !ensure_exact_registered_handles() ||
        connection_handle == BLE_HS_CONN_HANDLE_NONE) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    ble_gap_conn_desc description{};
    if (ble_gap_conn_find(connection_handle, &description) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    security = {
        description.sec_state.encrypted != 0,
        description.sec_state.authenticated != 0,
        description.sec_state.bonded != 0,
        description.sec_state.key_size,
        ble_att_mtu(connection_handle),
    };
    return 0;
}

int refresh_security(std::uint16_t connection_handle,
                     CompanionGattAdapterLinkSecurity* observed = nullptr) {
    CompanionGattAdapterLinkSecurity security{};
    const auto read = read_link_security(connection_handle, security);
    if (read != 0) {
        return read;
    }
    const auto refreshed = g_adapter->refresh_security(
        connection_handle, security);
    if (observed != nullptr) {
        *observed = security;
    }
    if (!security.encrypted || security.key_size < kMinimumKeyBytes) {
        return BLE_ATT_ERR_INSUFFICIENT_ENC;
    }
    if (!security.authenticated || !security.bonded) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHEN;
    }
    return refreshed == CompanionGattAdapterError::none
               ? 0
               : BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
}

bool phone_text_wire_record(const ConfigurationLane& lane) {
    return g_phone_text_backend != nullptr && lane.bytes > 5 &&
           lane.record[5] == phone_text_gatt::profile;
}

// Caller holds GattLock. Refresh actual link evidence before crossing tasks.
bool phone_text_link_current_locked(const DeviceNameContext& context) {
    if (g_phone_text_backend == nullptr || !g_configuration_selected || g_configuration_revoked ||
        g_phone_text_connection == BLE_HS_CONN_HANDLE_NONE || context.transport_generation == 0 ||
        context.transport_generation == g_configuration_blocked_generation ||
        refresh_security(g_phone_text_connection) != 0) return false;
    update_configuration_authority();
    const auto status = g_adapter->status();
    const auto& life = status.lifecycle;
    const auto& lane = g_configuration_lane;
    const bool expired = phone_text_wire_record(lane) && lane.context == context && lane.expired(now_ms());
    return !expired && g_configuration_authority.phase == DeviceNamePhase::connected &&
           g_configuration_authority.context == context && status.handles_registered &&
           !status.pending.valid && !life.response_pending && life.protocol_info_read &&
           life.phase == CompanionGattAuthorizationPhase::promoted;
}

bool phone_text_command_current(const ConfigurationLane& work) {
    GattLock lock;
    const auto& lane = g_configuration_lane;
    return lock && lane.executing && !lane.indicated && !lane.response_ready &&
           lane.matches(work.connection, work.context.transport_generation, work.context.session_nonce,
                        work.exchange, work.token) &&
           phone_text_link_current_locked(work.context);
}

void wipe_phone_text_event() {
    sodium_memzero(g_phone_text_event.record.data(), g_phone_text_event.record.size());
    g_phone_text_event = {};
}

void queue_verified_gatt_progress(std::uint16_t connection_handle,
                                  std::uint64_t observed_at_ms) {
    if (g_adapter == nullptr) return;
    const auto status = g_adapter->status();
    if (!status.connected || status.transport_generation == 0) return;
    observe_companion_verified_gatt_progress(
        connection_handle, status.transport_generation, observed_at_ms);
}

int protocol_info_access(std::uint16_t connection_handle,
                         std::uint16_t attribute_handle,
                         ble_gatt_access_ctxt* context,
                         void*) {
    using connection_diagnostics::Kind;
    using connection_diagnostics::record;
    record(Kind::protocol_enter);
    GattLock lock;
    record(Kind::protocol_lock, lock ? 1U : 0U);
    const auto finish = [](int result, std::uint32_t bytes = 0) {
        record(Kind::protocol_exit, static_cast<std::uint32_t>(result), bytes);
        return result;
    };
    if (!lock) return finish(BLE_ATT_ERR_INSUFFICIENT_RES);
    if (companion_app_factory_reset_blocks_protected_access()) {
        return finish(BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    }
    if (context == nullptr || context->om == nullptr ||
        context->op != BLE_GATT_ACCESS_OP_READ_CHR ||
        attribute_handle != g_protocol_info_handle) {
        return finish(BLE_ATT_ERR_UNLIKELY);
    }
    const auto security = refresh_security(connection_handle);
    record(Kind::protocol_security, static_cast<std::uint32_t>(security));
    if (security != 0) {
        update_configuration_authority();
        return finish(security);
    }
    const auto status = g_adapter->status();
    if (status.lifecycle.application_authorized && status.lifecycle.normal_session_active) {
        if (g_configuration_dispatcher == nullptr || g_configuration_revoked || status.pending.valid ||
            g_configuration_lane.occupied ||
            status.transport_generation == g_configuration_blocked_generation ||
            !status.lifecycle.indication_subscribed ||
            status.lifecycle.att_mtu < 151) {
            return finish(BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
        }
        std::array<std::uint8_t, kConfigurationInfoBytes> offer{};
        const auto encoded = encode_configuration_info({kSelectedConfigurationCapabilities, kSelectedConfigurationMinor}, offer.data(), offer.size());
        if (!encoded.encoded()) return finish(BLE_ATT_ERR_INSUFFICIENT_RES);
        offer[5] = configuration_wire_minor();
        if (os_mbuf_append(context->om, offer.data(), offer.size()) != 0)
            return finish(BLE_ATT_ERR_INSUFFICIENT_RES);
        g_configuration_selected = true;
        if (g_phone_text_backend != nullptr) g_phone_text_connection = connection_handle;
        update_configuration_authority();
        queue_verified_gatt_progress(connection_handle, now_ms());
        return finish(0, kConfigurationInfoBytes);
    }
    std::array<std::uint8_t,
               kCompanionAuthorizationProtocolInfoBytes> encoded{};
    const auto result = g_adapter->read_protocol_info(
        connection_handle, attribute_handle,
        {encoded.data(), encoded.size()});
    if (result.error != CompanionGattAuthorizationError::none ||
        result.encoded_bytes != encoded.size()) {
        return finish(BLE_ATT_ERR_INSUFFICIENT_AUTHOR);
    }
    if (os_mbuf_append(context->om, encoded.data(), encoded.size()) != 0) {
        return finish(BLE_ATT_ERR_INSUFFICIENT_RES);
    }
    queue_verified_gatt_progress(connection_handle, now_ms());
    return finish(0, kCompanionAuthorizationProtocolInfoBytes);
}

int public_link_info_access(std::uint16_t connection_handle,
                            std::uint16_t attribute_handle,
                            ble_gatt_access_ctxt* context,
                            void*) {
    if (connection_handle == BLE_HS_CONN_HANDLE_NONE || context == nullptr ||
        context->om == nullptr ||
        context->op != BLE_GATT_ACCESS_OP_READ_CHR ||
        attribute_handle != g_public_link_info_handle) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    std::array<std::uint8_t, kCompanionPublicLinkInfoBytes> encoded{};
    const auto result = encode_companion_public_link_info(
        {encoded.data(), encoded.size()});
    if (!result.encoded() || result.encoded_bytes != encoded.size()) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    return os_mbuf_append(context->om, encoded.data(), encoded.size()) == 0
               ? 0
               : BLE_ATT_ERR_INSUFFICIENT_RES;
}

// I-245: say which kind a selected Command refused, at most once a second.
// Only the kind byte and a reason code; never payload bytes.
std::uint64_t g_command_refusal_logged_ms = 0;
std::uint32_t g_command_refusals_suppressed = 0;
int refuse_selected_command(std::uint8_t kind, unsigned reason) {
    const auto now = now_ms();
    if (g_command_refusal_logged_ms != 0 && now >= g_command_refusal_logged_ms &&
        now - g_command_refusal_logged_ms < 1000) {
        ++g_command_refusals_suppressed;
    } else {
        ESP_LOGW(kLogTag, "selected command refused kind=0x%02x reason=%u suppressed=%u",
                 static_cast<unsigned>(kind), reason,
                 static_cast<unsigned>(g_command_refusals_suppressed));
        g_command_refusal_logged_ms = now;
        g_command_refusals_suppressed = 0;
    }
    return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
}

int command_access(std::uint16_t connection_handle,
                   std::uint16_t attribute_handle,
                   ble_gatt_access_ctxt* context,
                   void*) {
    GattLock lock;
    if (!lock) return BLE_ATT_ERR_INSUFFICIENT_RES;
    if (companion_app_factory_reset_blocks_protected_access()) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    if (context == nullptr || context->om == nullptr ||
        context->op != BLE_GATT_ACCESS_OP_WRITE_CHR ||
        attribute_handle != g_command_handle) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    const auto security = refresh_security(connection_handle);
    if (security != 0) {
        update_configuration_authority();
        return security;
    }
    const auto length = OS_MBUF_PKTLEN(context->om);
    if (length == 0 || length > kConfigurationRecordBytes) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    std::array<std::uint8_t, kConfigurationRecordBytes> request{};
    struct RequestWiper {
        std::array<std::uint8_t, kConfigurationRecordBytes>& record;
        ~RequestWiper() {
            if (g_phone_text_backend != nullptr || configuration_request_wiped(record[6])) {
                sodium_memzero(record.data(), record.size());
            }
        }
    } wipe{request};
    if (os_mbuf_copydata(context->om, 0, length, request.data()) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    const radio::ByteView encoded{
        request.data(), static_cast<std::size_t>(length)};
#if OPENTRAIL_CONFIRMATION_EVALUATION
    if (is_factory_reset_command(encoded)) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
#endif
    update_configuration_authority();
    if (g_adapter->status().transport_generation == g_configuration_blocked_generation &&
        g_configuration_blocked_generation != 0) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    if (g_configuration_selected) {
        const auto status = g_adapter->status();
        const auto authority = g_configuration_authority;
        const auto wire_minor = configuration_wire_minor();
        const auto entry = selected_command_entry(g_configuration_lane, status.pending.valid, authority,
            g_configuration_token != std::numeric_limits<std::uint64_t>::max(),
            length > 5 && request[5] == wire_minor);
        if (entry == SelectedCommandEntry::busy) {
            // I-523: the command before this one is not finished (its reply is
            // not yet confirmed). Not 0x08: the phone takes that as a lost
            // authorization and hangs up.
            refuse_selected_command(length > 6 ? request[6] : 0, 7);
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        }
        if (entry != SelectedCommandEntry::admit) {
            return refuse_selected_command(length > 6 ? request[6] : 0, 1);
        }
        const auto admitted_ms = now_ms();
        const auto phone = phone_text_gatt::decode(encoded, phone_text_gatt::target_payload);
        std::uint32_t nonce = 0, exchange = 0;
        std::uint8_t request_kind = 0;
        if (g_phone_text_backend != nullptr && phone.command()) {
            if (!phone_text_link_current_locked(authority.context) ||
                g_phone_text_connection != connection_handle ||
                (phone.kind == phone_text_gatt::Kind::send &&
                 !g_phone_status.ready(authority, status.transport_generation))) {
                return refuse_selected_command(length > 6 ? request[6] : 0, 2);
            }
            nonce = phone.nonce;
            exchange = phone.exchange;
        } else {
            // The bench envelope carries the existing configuration payloads.
            // Normalize only the version byte for the selected dispatcher.
            request[5] = kSelectedConfigurationMinor;
            const auto frame = decode_configuration_frame(encoded.data, encoded.size, kSelectedConfigurationMinor);
            if (!frame.decoded()) {
                // A well-formed app command of this session that this board
                // does not understand (a newer operation or kind): ATT error
                // 0x06, request not supported, so the app keeps the link and
                // knows the board lacks it. Anything else stays 0x08.
                const auto envelope = decode_configuration_envelope(encoded.data, encoded.size,
                                                                    kSelectedConfigurationMinor);
                if (envelope.decoded() && envelope.value.kind < 0x80 &&
                    envelope.value.minor_version == kPublicProfileMinor &&
                    envelope.value.session_nonce == authority.context.session_nonce) {
                    refuse_selected_command(envelope.value.kind, 6);
                    return BLE_ATT_ERR_REQ_NOT_SUPPORTED;
                }
                return refuse_selected_command(length > 6 ? request[6] : 0, 3);
            }
            const SelectedCommandGate gate{kSelectedConfigurationMinor, wire_minor,
                g_location_backend != nullptr, g_direct_backend != nullptr,
                g_phone_status.ready(authority, status.transport_generation)};
            if (!selected_command_kind_admissible(frame.value, gate, g_parameters_continuation,
                    authority, admitted_ms)) {
                return refuse_selected_command(frame.value.kind, 4);
            }
            nonce = frame.value.session_nonce;
            exchange = frame.value.exchange_id;
            request_kind = frame.value.kind;
        }
        if (nonce != authority.context.session_nonce) {
            return refuse_selected_command(length > 6 ? request[6] : 0, 5);
        }
        const auto token = ++g_configuration_token;
        if (g_indication_port.reserve(connection_handle, status.transport_generation,
                nonce, g_stream_handle, token, kConfigurationRecordBytes) != CompanionGattSinkError::none)
            return BLE_ATT_ERR_INSUFFICIENT_RES;
        g_configuration_lane.occupied = true;
        g_configuration_lane.context = authority.context;
        g_configuration_lane.connection = connection_handle;
        g_configuration_lane.token = token;
        if (request_kind == kConfigurationParametersRequest) g_parameters_continuation.clear();
        g_configuration_lane.admitted_ms = admitted_ms;
        g_configuration_lane.exchange = exchange;
        g_configuration_lane.request_kind = request_kind;
        g_configuration_lane.bytes = length;
        g_configuration_lane.record = request;
        queue_verified_gatt_progress(connection_handle, now_ms());
        return 0;
    }
    if (length > kCompanionMaxRequestRecordBytes) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    const bool reset_command = is_factory_reset_command(encoded);
    if (reset_command &&
        !try_acquire_companion_factory_reset_serialization()) {
        return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    }
    const auto observed_at_ms = now_ms();
    const auto result = g_adapter->service_command(
        connection_handle, attribute_handle,
        encoded, observed_at_ms);
    ESP_LOGI(kLogTag, "claim command disposition=%u error=%u",
             static_cast<unsigned>(result.disposition),
             static_cast<unsigned>(result.error));
    if (reset_command) {
        observe_companion_app_factory_reset_command(
            result.pending(), observed_at_ms);
        release_companion_factory_reset_serialization();
    }
    if (!result.pending()) return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
    queue_verified_gatt_progress(connection_handle, observed_at_ms);
    return 0;
}

int stream_access(std::uint16_t,
                  std::uint16_t,
                  ble_gatt_access_ctxt*,
                  void*) {
    return BLE_ATT_ERR_INSUFFICIENT_AUTHOR;
}

void configuration_response_event(ble_npl_event*) {
    GattLock lock;
    if (!lock || !g_configuration_lane.occupied || !g_configuration_lane.response_ready) return;
    auto& lane = g_configuration_lane;
    const auto tick = now_ms();
    const bool phone = phone_text_wire_record(lane);
    const auto invalidate = [&] {
        invalidate_companion_configuration();
        if (!phone) observe_companion_app_factory_reset_command(false, tick);
    };
    if (refresh_security(lane.connection) != 0) {
        invalidate();
        return;
    }
    update_configuration_authority();
    if (!lane.current(g_configuration_authority) || lane.expired(tick) ||
        (phone && !phone_text_link_current_locked(lane.context))) {
        invalidate();
        return;
    }
    lane.response_ready = false;
    lane.indicated = true;
    if (!phone) lane.record[5] = configuration_wire_minor();
    const auto submitted = g_indication_port.submit_reserved(lane.connection,
        lane.context.transport_generation, lane.context.session_nonce, g_stream_handle,
        lane.token, {lane.record.data(), lane.bytes});
    // Keep the dispatcher's version for the exact acknowledged Snapshot check.
    if (!phone) lane.record[5] = kSelectedConfigurationMinor;
    if (submitted != CompanionGattSinkError::none) {
        invalidate();
        return;
    }
    g_indication_port.bind_exchange(lane.token, lane.exchange);
    if (!phone) observe_companion_app_factory_reset_command(true, tick);
}

bool definition_is_pristine() {
    return !g_service_added && !g_handles_bound && g_adapter == nullptr &&
           g_service_handle == 0 && g_protocol_info_handle == 0 &&
           g_command_handle == 0 && g_stream_handle == 0 &&
           g_public_link_info_handle == 0 &&
           g_stream_cccd_handle == 0;
}

}  // namespace

void install_companion_phone_text_backend(CompanionPhoneTextBackend& backend) {
#if (OPENTRAIL_LORA_F7_PHONE_TEST || OPENTRAIL_LORA_F6_PHONE_TEST) && !OPENTRAIL_CONFIRMATION_EVALUATION
    if (g_configuration_mutex == nullptr && g_adapter == nullptr && g_phone_text_backend == nullptr) {
        g_phone_text_backend = &backend;
    }
#else
    (void)backend;
#endif
}

bool companion_phone_text_link_current(const DeviceNameContext& context) {
    GattLock lock;
    return lock && phone_text_link_current_locked(context);
}

SelectedEnrollmentAdmission admit_selected_enrollment_request(
    const DeviceNameContext& context, std::uint32_t exchange_id) {
#if OPENTRAIL_CONFIRMATION_EVALUATION
    (void)context;
    (void)exchange_id;
    return SelectedEnrollmentAdmission::refused;
#else
    GattLock lock;
    if (!lock || g_adapter == nullptr || g_configuration_dispatcher == nullptr ||
        !g_configuration_selected || g_configuration_revoked ||
        companion_app_factory_reset_blocks_protected_access()) return SelectedEnrollmentAdmission::refused;
    update_configuration_authority();
    const auto status = g_adapter->status();
    const auto tick = now_ms();
    g_configuration_authority.now_ms = tick;
    const auto& lane = g_configuration_lane;
    if (lane.context != context ||
        !selected_enrollment_lane_admissible(
            lane, g_configuration_authority, status,
            g_configuration_selected,
            g_phone_status.ready(g_configuration_authority,
                                 status.transport_generation),
            companion_app_factory_reset_blocks_protected_access(),
            exchange_id, tick)) return SelectedEnrollmentAdmission::refused;
    const auto frame = decode_configuration_frame(
        lane.record.data(), lane.bytes, kSelectedConfigurationMinor);
    if (!frame.decoded() || frame.value.kind != 2 ||
        frame.value.exchange_id != exchange_id ||
        frame.value.session_nonce != context.session_nonce) return SelectedEnrollmentAdmission::refused;
    const auto action = decode_companion_action_request(
        {frame.value.payload.data(), frame.value.payload_bytes});
    if (!action.decoded() ||
        action.value.kind != CompanionActionKind::start_enrollment) return SelectedEnrollmentAdmission::refused;
    // D-085: the product request carries the phone-chosen role and code.
    switch (g_selected_enrollment_requests.admit(
        g_configuration_authority, lane.connection, lane.token, exchange_id,
        action.value.enrollment_role, action.value.pairing_code)) {
        case SelectedEnrollmentRequestResult::admitted:
            g_pairing_result.begin(g_selected_enrollment_requests.request());
            return SelectedEnrollmentAdmission::admitted;
        case SelectedEnrollmentRequestResult::busy: return SelectedEnrollmentAdmission::busy;
        case SelectedEnrollmentRequestResult::invalid: return SelectedEnrollmentAdmission::invalid;
        case SelectedEnrollmentRequestResult::retired: return SelectedEnrollmentAdmission::retired;
    }
    return SelectedEnrollmentAdmission::refused;
#endif
}

bool companion_pairing_request_snapshot(
    SelectedEnrollmentRequest& request, DeviceNameAuthority& authority) {
    request = {};
    authority = {};
#if OPENTRAIL_CONFIRMATION_EVALUATION
    return false;
#else
    GattLock lock;
    if (!lock) return false;
    update_configuration_authority();
    g_configuration_authority.now_ms = now_ms();
    if (g_selected_enrollment_requests.pending())
        (void)g_selected_enrollment_requests.observe(
            g_configuration_authority,
            g_selected_enrollment_requests.request().connection_handle);
    authority = g_configuration_authority;
    request = g_selected_enrollment_requests.request();
    return g_selected_enrollment_requests.pending();
#endif
}

void companion_pairing_request_complete(const SelectedEnrollmentRequest& request) {
    GattLock lock;
    if (!lock) return;
    // Completion releases only its exact admission. The independently owned
    // result survives; a stale completion cannot cancel a newer request.
    (void)g_selected_enrollment_requests.cancel_exact(request);
}

bool companion_pairing_result_claim(const SelectedEnrollmentRequest& request) {
    GattLock lock;
    if (!lock || g_configuration_revoked) return false;
    update_configuration_authority();
    const auto current = g_selected_enrollment_requests.request();
    return current.authority == request.authority &&
           current.delivery_token == request.delivery_token &&
           current.exchange_id == request.exchange_id &&
           g_pairing_result.claim(request);
}

void companion_pairing_result_publish(const SelectedEnrollmentRequest& request,
                                     CompanionPairingState state, CompanionPairingReason reason,
                                     std::uint16_t peer_short_id) {
    GattLock lock;
    if (!lock || g_configuration_revoked) return;
    (void)g_pairing_result.publish(request, state, reason, peer_short_id, now_ms());
}

bool companion_pairing_result_snapshot(const DeviceNameContext& context,
                                      CompanionPairingResult& result) {
    GattLock lock;
    if (!lock || g_configuration_revoked) return false;
    update_configuration_authority();
    const auto status = g_adapter == nullptr ? CompanionGattAdapterStatus{} : g_adapter->status();
    if (kSelectedConfigurationMinor != kPublicProfileMinor ||
        g_configuration_authority.phase != DeviceNamePhase::connected ||
        g_configuration_authority.context != context ||
        !g_phone_status.ready(g_configuration_authority, status.transport_generation)) return false;
    // The V1 owner is unique for this boot. Owner/reset retirement clears the
    // slot before any later bond can authorize reads.
    result = g_pairing_result.read(g_configuration_authority);
    return true;
}

bool companion_nimble_gatt_definition_self_check() {
    const auto info = decode_companion_authorization_protocol_info(
        {kAuthorizationProtocolInfo.data(), kAuthorizationProtocolInfo.size()});
    return info.decoded() &&
           info.info.role == CompanionDeviceRole::screenless_client &&
           info.info.capabilities == kCompanionAuthorizationCapabilityMask &&
           info.info.max_fragment_payload_bytes ==
               kCompanionMaxFragmentPayloadBytes &&
           info.info.minimum_normal_att_mtu == kCompanionMinimumAttMtu &&
           info.info.max_fragment_count == kCompanionMaxFragmentCount &&
           info.info.max_active_controllers == 1 &&
           info.info.provisional_session_nonce == 1 &&
           uuid_bytes_equal(kServiceUuid, kServiceUuidBytes) &&
           uuid_bytes_equal(kProtocolInfoUuid, kProtocolInfoUuidBytes) &&
           uuid_bytes_equal(kCommandUuid, kCommandUuidBytes) &&
           uuid_bytes_equal(kStreamUuid, kStreamUuidBytes) &&
           uuid_bytes_equal(kPublicLinkInfoUuid, kPublicLinkInfoUuidBytes) &&
           kServices[0].type == BLE_GATT_SVC_TYPE_PRIMARY &&
           kServices[0].characteristics == kCharacteristics &&
           kServices[1].type == BLE_GATT_SVC_TYPE_END &&
           kCharacteristics[0].flags == kProtocolInfoFlags &&
           kCharacteristics[1].flags == kCommandFlags &&
           (kCharacteristics[1].flags & BLE_GATT_CHR_F_WRITE_NO_RSP) == 0 &&
           kCharacteristics[2].flags == kStreamFlags &&
           (kCharacteristics[2].flags & BLE_GATT_CHR_F_NOTIFY) == 0 &&
           kCharacteristics[0].min_key_size == kMinimumKeyBytes &&
           kCharacteristics[1].min_key_size == kMinimumKeyBytes &&
           kCharacteristics[2].min_key_size == kMinimumKeyBytes &&
           kCharacteristics[3].flags == kPublicLinkInfoFlags &&
           kCharacteristics[3].min_key_size == 0 &&
           kCharacteristics[4].uuid == nullptr && definition_is_pristine();
}

CompanionGattIndicationPort& companion_nimble_gatt_indication_port() {
    return g_indication_port;
}

bool companion_nimble_gatt_phone_ready(std::uint64_t generation) {
    GattLock lock;
    if (!lock || g_configuration_revoked || generation == 0 ||
        generation == g_configuration_blocked_generation ||
        companion_app_factory_reset_blocks_protected_access()) return false;
    update_configuration_authority();
    return g_phone_status.ready(g_configuration_authority, generation);
}

CompanionGattAdapterStatus companion_nimble_gatt_adapter_status() {
    GattLock lock;
    return g_adapter == nullptr ? CompanionGattAdapterStatus{}
                                : g_adapter->status();
}

int register_companion_nimble_gatt_service(
    CompanionGattAuthorizationCallbackAdapter* adapter) {
    if (adapter == nullptr) {
        return BLE_HS_EINVAL;
    }
    if (g_service_added || g_adapter != nullptr ||
        ble_hs_cfg.gatts_register_cb != nullptr ||
        ble_hs_cfg.gatts_register_arg != nullptr) {
        return BLE_HS_EALREADY;
    }
    g_adapter = adapter;
    ble_npl_event_init(&g_configuration_response_event, configuration_response_event, nullptr);
    ble_hs_cfg.gatts_register_cb = registration_callback;
    ble_hs_cfg.gatts_register_arg = adapter;
    auto result = ble_gatts_count_cfg(kServices);
    if (result == 0) {
        result = ble_gatts_add_svcs(kServices);
    }
    if (result != 0) {
        ble_hs_cfg.gatts_register_cb = nullptr;
        ble_hs_cfg.gatts_register_arg = nullptr;
        g_adapter = nullptr;
        return result;
    }
    g_service_added = true;
    return 0;
}

static int configuration_guarded_gap_event(ble_gap_event* event, void* argument) {
    if (event == nullptr || argument != g_adapter || g_adapter == nullptr) {
        return 0;
    }
    switch (event->type) {
        case BLE_GAP_EVENT_CONNECT: {
            if (event->connect.status != 0) {
                return 0;
            }
            if (!ensure_exact_registered_handles()) {
                return static_cast<int>(
                    CompanionGattAdapterError::not_registered);
            }
            const auto connected =
                g_adapter->connect(event->connect.conn_handle);
            return static_cast<int>(connected.error);
        }
        case BLE_GAP_EVENT_DISCONNECT: {
            const auto before = g_adapter->status();
            const auto pending_enrollment = g_selected_enrollment_requests.request();
            const auto handle = event->disconnect.conn.conn_handle;
            const auto disconnected =
                g_adapter->disconnect(handle);
            if (disconnected == CompanionGattAdapterError::none) {
                if (g_phone_text_connection == handle) g_phone_text_connection = BLE_HS_CONN_HANDLE_NONE;
                if (pending_enrollment.connection_handle == handle &&
                    pending_enrollment.authority.transport_generation ==
                        before.transport_generation &&
                    pending_enrollment.authority.session_nonce ==
                        before.lifecycle.session_nonce)
                    (void)g_selected_enrollment_requests.cancel_exact(
                        pending_enrollment);
                if (g_configuration_lane.occupied &&
                    g_configuration_lane.connection == handle &&
                    g_configuration_lane.context.transport_generation ==
                        before.transport_generation &&
                    g_configuration_lane.context.session_nonce ==
                        before.lifecycle.session_nonce)
                    clear_configuration_lane();
                observe_companion_app_factory_reset_response(false);
            }
            return static_cast<int>(disconnected);
        }
        case BLE_GAP_EVENT_ENC_CHANGE:
            if (refresh_security(event->enc_change.conn_handle) == 0) {
                queue_verified_gatt_progress(
                    event->enc_change.conn_handle, now_ms());
            }
            return 0;
        case BLE_GAP_EVENT_MTU:
            if (event->mtu.channel_id == BLE_L2CAP_CID_ATT &&
                refresh_security(event->mtu.conn_handle) == 0) {
                queue_verified_gatt_progress(event->mtu.conn_handle, now_ms());
            }
            return 0;
        case BLE_GAP_EVENT_SUBSCRIBE:
            if (!companion_app_factory_reset_blocks_protected_access() &&
                event->subscribe.attr_handle == g_stream_handle &&
                refresh_security(event->subscribe.conn_handle) == 0) {
                const auto updated = g_adapter->update_stream_subscription(
                    event->subscribe.conn_handle,
                    event->subscribe.attr_handle,
                    event->subscribe.cur_indicate != 0 &&
                        event->subscribe.cur_notify == 0);
                if (updated == CompanionGattAdapterError::none &&
                    event->subscribe.cur_indicate != 0 &&
                    event->subscribe.cur_notify == 0) {
                    queue_verified_gatt_progress(
                        event->subscribe.conn_handle, now_ms());
                }
            }
            return 0;
        case BLE_GAP_EVENT_NOTIFY_TX: {
            if (event->notify_tx.indication == 0 ||
                event->notify_tx.attr_handle != g_stream_handle ||
                event->notify_tx.status == 0) {
                return 0;
            }
            const auto pending = g_indication_port.pending_tuple();
            if (!pending.valid ||
                pending.connection_handle != event->notify_tx.conn_handle ||
                pending.stream_value_handle != event->notify_tx.attr_handle) {
                return 0;
            }
            if (g_configuration_lane.indicated && g_configuration_lane.matches(
                    pending.connection_handle, pending.transport_generation,
                    pending.session_nonce, pending.exchange_id, pending.delivery_token)) {
                const bool phone = phone_text_wire_record(g_configuration_lane);
                const bool confirmed = event->notify_tx.status == BLE_HS_EDONE &&
                    refresh_security(event->notify_tx.conn_handle) == 0;
                update_configuration_authority();
                const auto completed_ms = now_ms();
                g_configuration_authority.now_ms = completed_ms;
                const bool delivered_current = confirmed &&
                    g_configuration_lane.current(g_configuration_authority) &&
                    !g_configuration_lane.expired(completed_ms);
                if (g_configuration_lane.request_kind == kConfigurationParametersRequest) {
                    g_parameters_continuation.complete(
                        g_configuration_lane, g_configuration_authority, delivered_current, completed_ms);
                } else if (!phone) {
                    g_phone_status.complete(g_configuration_lane, g_configuration_authority,
                                            delivered_current, completed_ms, kSelectedConfigurationMinor);
                }
                if (!delivered_current)
                    cancel_enrollment_for_lane(g_configuration_lane);
                g_indication_port.observe_completion(pending.delivery_token);
                if (phone) sodium_memzero(g_configuration_lane.record.data(), g_configuration_lane.record.size());
                g_configuration_lane = {};
                if (!phone) observe_companion_app_factory_reset_response(delivered_current);
                if (!delivered_current) {
                    g_configuration_blocked_generation = pending.transport_generation;
                    g_configuration_selected = false;
                    g_configuration_authority.phase = DeviceNamePhase::disconnected;
                } else queue_verified_gatt_progress(event->notify_tx.conn_handle, completed_ms);
                return 0;
            }
            if (event->notify_tx.status == BLE_HS_EDONE) {
                if (refresh_security(event->notify_tx.conn_handle) == 0) {
                    const auto observed_at_ms = now_ms();
                    if (g_adapter->complete_indication(
                            pending, true, observed_at_ms) ==
                        CompanionGattAdapterError::none) {
                        queue_verified_gatt_progress(
                            event->notify_tx.conn_handle, observed_at_ms);
                        observe_companion_app_factory_reset_response(true);
                        const auto state = g_adapter->status();
                        if (state.lifecycle.phase ==
                            CompanionGattAuthorizationPhase::
                                awaiting_authority) {
                            (void)companion_nimble_gatt_resolve_claim(
                                pending.connection_handle,
                                pending.transport_generation,
                                pending.session_nonce,
                                pending.exchange_id,
                                observed_at_ms);
                        }
                    }
                }
            } else if (event->notify_tx.status == BLE_HS_ETIMEOUT) {
                (void)g_adapter->service_timeout(pending, now_ms());
                observe_companion_app_factory_reset_response(false);
            } else {
                (void)g_adapter->complete_indication(
                    pending, false, now_ms());
                observe_companion_app_factory_reset_response(false);
            }
            return 0;
        }
        case BLE_GAP_EVENT_AUTHORIZE: {
            event->authorize.out_response = BLE_GAP_AUTHORIZE_REJECT;
            if (companion_app_factory_reset_blocks_protected_access()) {
                return 0;
            }
            const auto refresh =
                refresh_security(event->authorize.conn_handle);
            connection_diagnostics::record(connection_diagnostics::Kind::authorization_check,
                event->authorize.attr_handle == g_protocol_info_handle && event->authorize.is_read != 0 ? 1U : 0U,
                static_cast<std::uint32_t>(refresh));
            const auto command_write =
                event->authorize.attr_handle == g_command_handle &&
                event->authorize.is_read == 0;
            if (refresh != 0) {
                if (command_write) {
                    const auto status = g_adapter->status();
                    ESP_LOGI(
                        kLogTag,
                        "claim authorize refresh=%d accepted=0 connected=%d secure=%d phase=%u info=%d sub=%d pending=%d",
                        refresh, status.connected, status.secure_bond,
                        static_cast<unsigned>(status.lifecycle.phase),
                        status.lifecycle.protocol_info_read,
                        status.lifecycle.indication_subscribed,
                        status.lifecycle.response_pending);
                }
                return 0;
            }
            const auto operation = event->authorize.is_read != 0
                                       ? CompanionGattAttributeOperation::read
                                       : CompanionGattAttributeOperation::write;
            const auto accepted = g_adapter->authorize_attribute(
                event->authorize.conn_handle,
                event->authorize.attr_handle,
                operation);
            if (accepted) {
                event->authorize.out_response = BLE_GAP_AUTHORIZE_ACCEPT;
            }
            if (command_write) {
                const auto status = g_adapter->status();
                ESP_LOGI(
                    kLogTag,
                    "claim authorize refresh=0 accepted=%d connected=%d secure=%d phase=%u info=%d sub=%d pending=%d",
                    accepted, status.connected, status.secure_bond,
                    static_cast<unsigned>(status.lifecycle.phase),
                    status.lifecycle.protocol_info_read,
                    status.lifecycle.indication_subscribed,
                    status.lifecycle.response_pending);
            }
            return 0;
        }
        default:
            return 0;
    }
}

int companion_nimble_gatt_gap_event(ble_gap_event* event, void* argument) {
    using connection_diagnostics::Kind;
    using connection_diagnostics::record;
    const auto kind = event == nullptr ? 255U : static_cast<unsigned>(event->type);
    record(Kind::gap_enter, kind);
    GattLock lock;
    record(Kind::gap_lock, kind, lock ? 1U : 0U);
    if (!lock) {
        record(Kind::gap_exit, kind, static_cast<unsigned>(CompanionGattAdapterError::not_registered));
        return static_cast<int>(CompanionGattAdapterError::not_registered);
    }
    const auto result = configuration_guarded_gap_event(event, argument);
    if (event != nullptr && event->type == BLE_GAP_EVENT_AUTHORIZE)
        record(Kind::authorization,
            event->authorize.attr_handle == g_protocol_info_handle && event->authorize.is_read != 0 ? 1U : 0U,
            static_cast<std::uint32_t>(event->authorize.out_response));
    update_configuration_authority();
    record(Kind::gap_exit, kind, static_cast<std::uint32_t>(result));
    return result;
}

bool initialize_companion_configuration(DeviceNamePersistence& storage, ConfigurationBaseHandler& base,
    RegionPersistence& region_storage, PublicProfilePersistence* public_profile) {
    if (g_configuration_mutex != nullptr || g_configuration_dispatcher != nullptr) return false;
    g_configuration_mutex = xSemaphoreCreateRecursiveMutexStatic(&g_configuration_mutex_storage);
    if (g_configuration_mutex == nullptr) return false;
    ConfigurationGroupBackend* group = nullptr;
    ConfigurationDirectBackend* direct = nullptr;
#if OPENTRAIL_CONFIRMATION_EVALUATION
    g_confirmation_backend = &confirmation_evaluation_backend(g_confirmation_source);
#else
    group = &companion_group_backend(g_configuration_source);
#if OPENTRAIL_RADIO_RUNTIME
    g_location_backend = &companion_location_backend(g_location_source);
    // F9: conversations outside a group (D-230, D-232), Link Test only.
    direct = &companion_direct_backend(g_configuration_source);
    g_direct_backend = direct;
#endif
#endif
    static ConfigurationDispatcher dispatcher{g_configuration_source, storage, base, &region_storage,
        kSelectedConfigurationMinor, g_confirmation_backend,
        kSelectedConfigurationMinor == kPublicProfileMinor ? public_profile : nullptr, group, g_location_backend,
        direct};
    dispatcher.set_compatibility(::opentrail::target::heltec_v4_bench::kBoardDeviceFeatures,
        ::opentrail::target::heltec_v4_bench::kBoardOldestAppStep);  // D-353, I-441
#if OPENTRAIL_GROUPS_NEARBY
    dispatcher.set_group_nearby(
        ::opentrail::target::heltec_v4_bench::companion_group_nearby_backend(g_configuration_source));
#endif
#if OPENTRAIL_SERVER_DIRECT
    dispatcher.set_server_direct(::opentrail::target::heltec_v4_bench::companion_server_direct_backend());
#endif
    g_configuration_dispatcher = &dispatcher;
    g_configuration_storage = &storage;
    g_configuration_region_storage = &region_storage;
    return true;
}

std::uint16_t companion_configuration_connection() {
    GattLock lock;
    if (!lock || !g_configuration_lane.occupied) return 0xffff;
    return g_configuration_lane.connection;
}

bool close_companion_confirmation() {
    return g_confirmation_backend == nullptr || g_confirmation_backend->close();
}

void invalidate_companion_configuration_locked(bool revoke) {
    if (revoke) {
        g_pairing_result.retire();
        g_selected_enrollment_requests.retire();
    }
    else if (g_selected_enrollment_requests.pending())
        (void)g_selected_enrollment_requests.cancel_exact(
            g_selected_enrollment_requests.request());
    if (g_adapter != nullptr)
        g_configuration_blocked_generation = g_adapter->status().transport_generation;
    g_configuration_selected = false;
    g_phone_status.clear();
    g_configuration_revoked = g_configuration_revoked || revoke;
    g_configuration_authority.phase = g_configuration_revoked ? DeviceNamePhase::revoked : DeviceNamePhase::disconnected;
    clear_configuration_lane();
}

void invalidate_companion_configuration(bool revoke) {
    GattLock lock;
    if (!lock) return;
    invalidate_companion_configuration_locked(revoke);
}

bool retire_selected_enrollment_request() {
    if (g_configuration_mutex == nullptr) {
        // No GATT callback exists before mutex creation.
        invalidate_companion_configuration_locked(true);
        return g_selected_enrollment_requests.retired() &&
               !g_selected_enrollment_requests.pending();
    }
    GattLock lock;
    if (!lock) return false;
    invalidate_companion_configuration_locked(true);
    return g_selected_enrollment_requests.retired() &&
           !g_selected_enrollment_requests.pending() &&
           g_configuration_revoked && !g_configuration_lane.occupied;
}

namespace {
void retire_inactive_phone_text_link(CompanionPhoneTextBackend& backend) {
    if (g_phone_text_backend_context.transport_generation == 0 ||
        companion_phone_text_link_current(g_phone_text_backend_context)) return;
    wipe_phone_text_event();
    backend.retire(g_phone_text_backend_context);
    g_phone_text_backend_context = {};
}

void pump_phone_text_event(CompanionPhoneTextBackend& backend) {
    if (g_phone_text_backend_context.transport_generation == 0) return;
    const auto& context = g_phone_text_backend_context;
    if (!g_phone_text_event.occupied) {
        {
            GattLock lock;
            if (!lock || g_configuration_lane.occupied ||
                !phone_text_link_current_locked(context) ||
                !g_phone_status.ready(g_configuration_authority, context.transport_generation)) return;
        }
        auto& pending = g_phone_text_event;
        const auto tick = now_ms();
        const auto bytes = backend.next_event(context,
            {pending.record.data(), pending.record.size()}, tick);
        if (bytes == 0) {
            wipe_phone_text_event();
            return;
        }
        const auto event = phone_text_gatt::decode({pending.record.data(), bytes}, phone_text_gatt::target_payload);
        if (!event.event() || event.nonce != context.session_nonce) {
            GattLock lock;
            if (lock && phone_text_link_current_locked(context)) {
                invalidate_companion_configuration_locked(false);
            }
            wipe_phone_text_event();
            return;
        }
        pending.occupied = true;
        pending.context = context;
        pending.admitted_ms = tick;
        pending.exchange = event.exchange;
        pending.bytes = bytes;
    }
    {
        GattLock lock;
        if (!lock) return;
        if (!phone_text_link_current_locked(context)) {
            wipe_phone_text_event();
            return;
        }
        if (g_phone_text_event.expired(now_ms())) {
            // A consumed event must never let a later event skip its cursor.
            invalidate_companion_configuration_locked(false);
            wipe_phone_text_event();
            return;
        }
        if (g_configuration_lane.occupied ||
            !g_phone_status.ready(g_configuration_authority, context.transport_generation) ||
            g_configuration_token == std::numeric_limits<std::uint64_t>::max()) return;
        const auto token = ++g_configuration_token;
        if (g_indication_port.reserve(g_phone_text_connection, context.transport_generation,
                context.session_nonce, g_stream_handle, token, kConfigurationRecordBytes) !=
                CompanionGattSinkError::none) return;
        g_configuration_lane = g_phone_text_event;
        g_configuration_lane.executing = true;
        g_configuration_lane.connection = g_phone_text_connection;
        g_configuration_lane.token = token;
        g_configuration_lane.response_ready = true;
        wipe_phone_text_event();
    }
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &g_configuration_response_event);
}
}  // namespace

void service_companion_configuration() {
    if (g_configuration_dispatcher == nullptr) return;
    if (!acquire_companion_factory_reset_serialization()) return;
    auto* const phone_backend = g_phone_text_backend;
    if (phone_backend != nullptr) retire_inactive_phone_text_link(*phone_backend);
    // First app service follows successful marker-first boot/owner admission.
    // Cache a verified durable value once; display polling never opens NVS.
    if (!g_configuration_name_loaded && g_configuration_storage != nullptr) {
        const auto loaded = g_configuration_storage->load();
        g_configuration_name_loaded = true;
        if (loaded.status == DeviceNameLoadStatus::present && loaded.value.revision != 0 &&
            loaded.value.kind == DeviceNameKind::snapshot &&
            valid_device_name_utf8(loaded.value.name.data(), loaded.value.name_bytes))
            g_configuration_name_cache = loaded.value;
        if (g_configuration_region_storage != nullptr) {
            const auto region = g_configuration_region_storage->load();
            if (region.status == RegionLoadStatus::present && region.value.kind == 0x81 &&
                region.value.revision != 0 && region_selection_supported(region.value.selection_id))
                g_configuration_region_cache = region.value;
        }
    }
    ConfigurationLane work{};
    {
        GattLock lock;
        if (lock) {
            update_configuration_authority();
            g_configuration_authority.now_ms = now_ms();
            if (g_configuration_lane.occupied && g_configuration_lane.expired(now_ms())) {
                const bool phone = phone_text_wire_record(g_configuration_lane);
                invalidate_companion_configuration();
                if (!phone) observe_companion_app_factory_reset_response(false);
            }
            if (g_configuration_lane.occupied && !g_configuration_lane.executing &&
                !g_configuration_lane.indicated) {
                if (!g_configuration_lane.can_execute(g_configuration_authority)) {
                    clear_configuration_lane();
                } else {
                    g_configuration_lane.executing = true;
                    work = g_configuration_lane;
                    if (configuration_request_wiped(work.request_kind)) {
                        sodium_memzero(g_configuration_lane.record.data(), g_configuration_lane.record.size());
                    }
                }
            }
        }
    }
    // No GATT mutex is held while source/owner/storage code executes.
    g_configuration_dispatcher->observe();
    ConfigurationDispatchResult result{};
    const bool phone = phone_text_wire_record(work);
    if (work.occupied && phone) {
        if (phone_backend != nullptr && phone_text_command_current(work)) {
            const auto requested = phone_text_gatt::decode(
                {work.record.data(), work.bytes}, phone_text_gatt::target_payload);
            g_phone_text_backend_context = work.context;
            const auto bytes = phone_backend->command(work.context,
                {work.record.data(), work.bytes}, {result.record.data(), result.record.size()}, now_ms());
            const auto returned = phone_text_gatt::decode({result.record.data(), bytes}, phone_text_gatt::target_payload);
            if (phone_text_gatt::matches_response(requested, returned)) result.bytes = bytes;
        }
        sodium_memzero(work.record.data(), work.record.size());
    } else if (work.occupied) {
        result = g_configuration_dispatcher->submit(work.context,
            work.record.data(), work.bytes, kConfigurationRecordBytes, work.admitted_ms);
        if (result.code == ConfigurationDispatchCode::accepted)
            result = g_configuration_dispatcher->execute();
        if (configuration_request_wiped(work.request_kind)) {
            sodium_memzero(work.record.data(), work.record.size());
        }
    } else if (phone_backend != nullptr) {
        pump_phone_text_event(*phone_backend);
    }
    const auto confirmed = g_configuration_dispatcher->confirmed_name();
    if (confirmed.revision != 0 && confirmed.name_bytes != 0)
        g_configuration_name_cache = confirmed;
    const auto region = g_configuration_dispatcher->confirmed_region();
    if (region.kind == 0x81 && region.revision != 0 && region_selection_supported(region.selection_id))
        g_configuration_region_cache = region;
    release_companion_factory_reset_serialization();
    if (!work.occupied) return;
    // I-149: the app task's stack low-water mark after each phone command, so a
    // bench log shows which command took the headroom. Logged here, at the
    // shallowest point of the command path, never from inside the work.
    ESP_LOGI(kLogTag, "command kind=%u app_stack minimum_free_bytes=%u",
             static_cast<unsigned>(work.request_kind),
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    // I-407: a public profile command (Discoverable, the name people nearby
    // see): what the phone asked and what came back.
    {
        static std::uint32_t logged_profile = 0;
        const auto trace = g_configuration_dispatcher->public_profile_trace();
        if (trace.count != logged_profile) {
            logged_profile = trace.count;
            ESP_LOGI(kLogTag,
                     "public profile %s visible=%u revision=%llu -> %s kind=0x%02x reason=%u visible=%u revision=%llu",
                     trace.request == DeviceNameKind::write ? "write" : "read",
                     static_cast<unsigned>(trace.request_visible),
                     static_cast<unsigned long long>(trace.request_revision),
                     trace.answered ? "answer" : "no answer", static_cast<unsigned>(trace.result),
                     static_cast<unsigned>(trace.reason), static_cast<unsigned>(trace.result_visible),
                     static_cast<unsigned long long>(trace.result_revision));
        }
    }
    {
    GattLock lock;
    if (!lock || !g_configuration_lane.occupied || g_configuration_lane.token != work.token) return;
    update_configuration_authority();
    if (result.bytes == 0 || g_configuration_authority.phase != DeviceNamePhase::connected ||
        g_configuration_authority.context != work.context ||
        (phone && !phone_text_link_current_locked(work.context))) {
        clear_configuration_lane();
        if (!phone) observe_companion_app_factory_reset_command(false, now_ms());
        return;
    }
    g_configuration_lane.record = result.record;
    g_configuration_lane.bytes = result.bytes;
    g_configuration_lane.response_ready = true;
    }
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &g_configuration_response_event);
}

time::OledClockReading companion_configuration_clock() {
    return g_configuration_dispatcher == nullptr ? time::OledClockReading{} : g_configuration_dispatcher->clock();
}

DeviceNamePayload companion_configuration_name() {
    GattLock lock;
    if (!lock || g_configuration_revoked) return {};
    return g_configuration_name_cache;
}

ConfigurationRegionPayload companion_configuration_region() {
    GattLock lock;
    if (!lock || g_configuration_revoked) return {};
    return g_configuration_region_cache;
}

CompanionGattAuthorizationRequestResult
companion_nimble_gatt_resolve_claim(
    std::uint16_t connection_handle,
    std::uint64_t transport_generation,
    std::uint32_t session_nonce,
    std::uint32_t exchange_id,
    std::uint64_t observed_at_ms) {
    GattLock lock;
    if (!lock) return {};
    if (g_adapter == nullptr) {
        return {
            CompanionGattAuthorizationRequestDisposition::rejected,
            CompanionGattAuthorizationError::session_not_open,
            0,
            0,
        };
    }
    CompanionGattAdapterLinkSecurity security{};
    if (read_link_security(connection_handle, security) != 0) {
        return {
            CompanionGattAuthorizationRequestDisposition::rejected,
            CompanionGattAuthorizationError::insecure_link,
            0,
            0,
        };
    }
    const auto result = g_adapter->resolve_claim(
        connection_handle,
        transport_generation,
        session_nonce,
        exchange_id,
        security,
        observed_at_ms);
    if (result.pending()) {
        queue_verified_gatt_progress(connection_handle, observed_at_ms);
    }
    return result;
}

CompanionGattAdapterError companion_nimble_gatt_service_timeout(
    const CompanionGattAdapterPendingIndication& expected,
    std::uint64_t observed_at_ms) {
    GattLock lock;
    return g_adapter == nullptr
               ? CompanionGattAdapterError::no_connection
               : g_adapter->service_timeout(expected, observed_at_ms);
}

}  // namespace opentrail::target::heltec_v4_bench
