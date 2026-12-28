#include "opentrail/companion_configuration_codec.hpp"
#include "opentrail/companion_compatibility.hpp"
#include "opentrail/companion_group_configuration.hpp"
// Not defined: off. This file must not need the identity component.
#if OPENTRAIL_GROUPS_NEARBY
#include "opentrail/companion_group_nearby_configuration.hpp"
#endif
#if OPENTRAIL_SERVER_DIRECT
#include "opentrail/companion_server_direct_configuration.hpp"
#endif
#include "opentrail/companion_direct_configuration.hpp"
#include "opentrail/companion_location_codec.hpp"
#include "opentrail/companion_device_name_codec.hpp"
#include "opentrail/companion_confirmation_codec.hpp"
#include <algorithm>
#include "opentrail/companion_public_profile_codec.hpp"

namespace opentrail::companion {
namespace {
bool info_valid(const ConfigurationInfo& i) {
    return i.minor_version==kConfirmationEvaluationMinor ? i.capabilities==kConfirmationEvaluationCapabilities :
        (i.minor_version==3 || i.minor_version==kPublicProfileMinor) ? i.capabilities==0xff :
        i.minor_version==2 && (i.capabilities & 0x10U)==0 && (i.capabilities & 0xc0U)!=0;
}
bool magic(const std::uint8_t* b, const char* text) {
    return b[0] == text[0] && b[1] == text[1] && b[2] == text[2] && b[3] == text[3];
}
template<class T> T read(const std::uint8_t* b) {
    T n = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) n |= static_cast<T>(static_cast<T>(b[i]) << (i * 8U));
    return n;
}
template<class T> void write(std::uint8_t* b, T n) {
    for (std::size_t i = 0; i < sizeof(T); ++i) b[i] = static_cast<std::uint8_t>(n >> (i * 8U));
}
bool time_valid(const ConfigurationTimePayload& t) {
    if (t.code > 8) return false;
    switch (t.kind) {
    case 1: return t.code == 0 && t.format == 0 && t.challenge_id == 0 && t.local_second_of_day == 0;
    case 2: return t.code == 0 && t.format == 0 && t.challenge_id != 0 && t.local_second_of_day == 0;
    case 3: return t.code == 0 && (t.format == 1 || t.format == 2) && t.challenge_id != 0 && t.local_second_of_day < 86400;
    case 4: return t.format == 0 && t.local_second_of_day == 0 && (t.code != 0 || t.challenge_id != 0);
    default: return false;
    }
}
bool frame_valid(const ConfigurationFrame& f) {
    if ((f.minor_version!=2 && f.minor_version!=3 && f.minor_version!=kPublicProfileMinor && f.minor_version!=kConfirmationEvaluationMinor) || f.session_nonce == 0 || f.exchange_id == 0 || f.payload_bytes > kConfigurationPayloadBytes) return false;
    switch (f.kind) {
    case 1: case 2: case 0x81: case 0x82: case 0x83: return true;
    case 4: case 0x86: {
        const auto d = decode_device_name_payload(f.payload.data(), f.payload_bytes);
        if (!d.decoded()) return false;
        const bool request = d.value.kind == DeviceNameKind::read || d.value.kind == DeviceNameKind::write;
        return (f.kind == 4) == request;
    }
    case 5: case 0x87: {
        const auto d = decode_configuration_time_payload(f.payload.data(), f.payload_bytes);
        return d.decoded() && ((f.kind == 5) == (d.value.kind == 1 || d.value.kind == 3));
    }
    case 6: case 0x88: {
        if(f.minor_version!=3 && f.minor_version!=kPublicProfileMinor && f.minor_version!=kConfirmationEvaluationMinor) return false;
        const auto d=decode_configuration_region_payload(f.payload.data(),f.payload_bytes);
        return d.decoded() && ((f.kind==6)==(d.value.kind==1 || d.value.kind==2));
    }
    case kConfigurationParametersRequest: {
        const auto* payload = f.payload.data();
        if (f.minor_version != kPublicProfileMinor ||
            f.payload_bytes < kConfigurationParametersHeaderBytes ||
            !magic(payload, "OTDQ") || payload[4] != 1 || payload[6] || payload[7]) {
            return false;
        }
        if (payload[5] == 0) return f.payload_bytes == kConfigurationParametersHeaderBytes;
        if (payload[5] != 1 || f.payload_bytes != kConfigurationParametersHeaderBytes + 4) {
            return false;
        }
        const auto previous = configuration_parameters_first_exchange(f);
        return previous != 0 && previous < f.exchange_id;
    }
    case kConfigurationParametersResponse: {
        const auto* payload = f.payload.data();
        if (f.minor_version != kPublicProfileMinor ||
            f.payload_bytes < kConfigurationParametersHeaderBytes ||
            !magic(payload, "OTDR") || payload[4] != 1 || payload[6] || payload[7]) {
            return false;
        }
        if (payload[5] == 0) return f.payload_bytes == kConfigurationPayloadBytes;
        return payload[5] == 1 &&
            f.payload_bytes == kConfigurationParametersHeaderBytes +
                kConfigurationParametersRecordBytes - kConfigurationParametersFirstPageBytes;
    }
    case 8: case 0x8a: {
        if(f.minor_version!=kPublicProfileMinor) return false;
        const auto d=decode_public_profile_payload(f.payload.data(),f.payload_bytes);
        return d.decoded() && ((f.kind==8)==(d.value.kind==DeviceNameKind::read || d.value.kind==DeviceNameKind::write));
    }
    case kConfigurationLocationCommandKind:
        return f.minor_version == kPublicProfileMinor &&
            decode_configuration_location_command(f.payload.data(), f.payload_bytes).decoded();
    case kConfigurationLocationResultKind:
        return f.minor_version == kPublicProfileMinor &&
            decode_configuration_location_result(f.payload.data(), f.payload_bytes).decoded();
    case kConfigurationGroupCommandKind:
#if OPENTRAIL_GROUPS_NEARBY
        if (is_group_nearby_payload(f.payload.data(), f.payload_bytes))
            return f.minor_version == kPublicProfileMinor &&
                decode_group_nearby_command(f.payload.data(), f.payload_bytes).decoded();
#endif
#if OPENTRAIL_SERVER_DIRECT
        if (is_server_direct_payload(f.payload.data(), f.payload_bytes))
            return f.minor_version == kPublicProfileMinor &&
                decode_server_direct_command(f.payload.data(), f.payload_bytes).decoded();
#endif
        return f.minor_version == kPublicProfileMinor &&
            decode_group_configuration_command(f.payload.data(), f.payload_bytes).decoded();
    case kConfigurationDirectCommandKind:
        return f.minor_version == kPublicProfileMinor &&
            decode_direct_configuration_command(f.payload.data(), f.payload_bytes).decoded();
    case kConfigurationDirectResultKind:
        return f.minor_version == kPublicProfileMinor &&
            decode_direct_configuration_result(f.payload.data(), f.payload_bytes).decoded();
    case kConfigurationGroupResultKind:
#if OPENTRAIL_GROUPS_NEARBY
        if (is_group_nearby_payload(f.payload.data(), f.payload_bytes))
            return f.minor_version == kPublicProfileMinor &&
                decode_group_nearby_result(f.payload.data(), f.payload_bytes).decoded();
#endif
#if OPENTRAIL_SERVER_DIRECT
        if (is_server_direct_payload(f.payload.data(), f.payload_bytes))
            return f.minor_version == kPublicProfileMinor &&
                decode_server_direct_result(f.payload.data(), f.payload_bytes).decoded();
#endif
        return f.minor_version == kPublicProfileMinor &&
            decode_group_configuration_result(f.payload.data(), f.payload_bytes).decoded();
    // D-353: the compatibility exchange (OTCV; a longer payload is fine).
    case kConfigurationCompatibilityKind: {
        CompatibilityRequest r{};
        return f.minor_version == kPublicProfileMinor && decode_compatibility_request(f.payload.data(), f.payload_bytes, r);
    }
    case kConfigurationCompatibilityResultKind: {
        CompatibilityResult r{};
        return f.minor_version == kPublicProfileMinor && decode_compatibility_result(f.payload.data(), f.payload_bytes, r);
    }
    case 7: case 0x89: {
        if(f.minor_version!=kConfirmationEvaluationMinor) return false;
        const auto d=decode_confirmation_payload(f.payload.data(),f.payload_bytes);
        return d.decoded() && ((f.kind==7)==(d.value.kind>=1 && d.value.kind<=3));
    }
    default: return false;
    }
}
ConfigurationEncodeResult emit(const std::uint8_t* bytes, std::size_t size, std::uint8_t* out, std::size_t cap) {
    if (out == nullptr) return {ConfigurationCodecError::invalid_argument, 0};
    if (cap < size) return {ConfigurationCodecError::output_too_small, 0};
    std::copy(bytes, bytes + size, out);
    return {ConfigurationCodecError::none, size};
}
}
namespace {

constexpr std::uint8_t kLocationFormat = 1;
constexpr std::uint8_t kLocationFormatStaysOn = 2;
constexpr std::uint8_t kDirectLocationSlot = 0xff;

template<class T> T read_location_word(const std::uint8_t* bytes) {
    T value = 0;
    for (std::size_t n = 0; n < sizeof(T); ++n) value = static_cast<T>((value << 8U) | bytes[n]);
    return value;
}

template<class T> void write_location_word(std::uint8_t* bytes, T value) {
    for (std::size_t n = sizeof(T); n != 0; --n) {
        bytes[n - 1] = static_cast<std::uint8_t>(value);
        value >>= 8U;
    }
}

std::int32_t read_location_coordinate(const std::uint8_t* bytes) {
    const auto value = read_location_word<std::uint32_t>(bytes);
    const auto decoded = static_cast<std::int64_t>(value) -
        ((value & 0x80000000U) != 0 ? 0x100000000LL : 0);
    return static_cast<std::int32_t>(decoded);
}

bool location_scope_valid(const ConfigurationLocationScope& scope) {
    if (scope.id == 0 || scope.generation == 0) return false;
    const auto nonzero = [](std::uint8_t value) { return value != 0; };
    const bool admin = std::any_of(scope.admin.begin(), scope.admin.end(), nonzero);
    const bool digest = std::any_of(scope.digest.begin(), scope.digest.end(), nonzero);
    switch (scope.kind) {
        case ConfigurationLocationKind::group:
            return scope.slot < kConfigurationGroupSlots && scope.generation <= 0xffffffffULL && admin && digest;
        case ConfigurationLocationKind::direct:
            return scope.slot == kDirectLocationSlot && !admin && !digest;
    }
    return false;
}

// Version 2 share_off and state name a scope by kind, slot and ID: an off must
// work even when the phone no longer knows the current roster or generation.
bool location_scope_named(const ConfigurationLocationScope& scope) {
    if (scope.id == 0) return false;
    const auto nonzero = [](std::uint8_t value) { return value != 0; };
    switch (scope.kind) {
        case ConfigurationLocationKind::group:
            return scope.slot < kConfigurationGroupSlots && scope.generation <= 0xffffffffULL;
        case ConfigurationLocationKind::direct:
            return scope.slot == kDirectLocationSlot && std::none_of(scope.admin.begin(), scope.admin.end(), nonzero) &&
                   std::none_of(scope.digest.begin(), scope.digest.end(), nonzero);
    }
    return false;
}

bool location_command_valid(const ConfigurationLocationCommand& command) {
    using Op = ConfigurationLocationOperation;
    const bool no_fix = command.sample == 0 && command.age_ms == 0 &&
        command.latitude_e4 == 0 && command.longitude_e4 == 0;
    const bool fresh_fix = command.sample != 0 && command.age_ms < kConfigurationLocationFixLifetimeMs &&
        command.latitude_e4 >= -900000 && command.latitude_e4 <= 900000 &&
        command.longitude_e4 >= -1800000 && command.longitude_e4 <= 1800000;
    switch (command.operation) {
        case Op::share_off: case Op::state:
            return location_scope_named(command.scope) && command.lease == 0 && no_fix;
        case Op::phone_position:
            return command.scope == ConfigurationLocationScope{} && command.lease == 0 && fresh_fix;
        default:
            break;
    }
    if (!location_scope_valid(command.scope)) return false;
    switch (command.operation) {
        case Op::consent: case Op::withdraw: case Op::share_on: return command.lease == 0 && no_fix;
        case Op::request:
            return command.scope.kind == ConfigurationLocationKind::direct && command.lease == 0 && no_fix;
        case Op::start: return command.lease == 0 && fresh_fix;
        case Op::renew: return command.lease != 0 && (fresh_fix || no_fix);
        case Op::stop: return command.lease != 0 && no_fix;
        default: return false;
    }
}

bool location_result_valid(const ConfigurationLocationResult& result) {
    using Op = ConfigurationLocationOperation;
    using Status = ConfigurationLocationStatus;
    if (result.status < Status::ok || result.status > Status::unavailable) return false;
    if (configuration_location_v2(result.operation)) {
        // No lease; the ID is zero exactly for a phone position.
        return result.lease == 0 && (result.flags & ~kConfigurationLocationFlags) == 0 &&
               (result.operation == Op::phone_position) == (result.id == 0) &&
               (result.operation != Op::phone_position || result.generation == 0);
    }
    if (result.id == 0 || result.generation == 0 || result.operation < Op::consent || result.operation > Op::withdraw ||
        result.flags != 0) return false;
    const bool has_lease = result.status == Status::ok &&
        (result.operation == Op::start || result.operation == Op::renew);
    return has_lease == (result.lease != 0);
}

std::uint8_t location_format(ConfigurationLocationOperation operation) {
    return configuration_location_v2(operation) ? kLocationFormatStaysOn : kLocationFormat;
}

}  // namespace

ConfigurationEncodeResult encode_configuration_location_command(const ConfigurationLocationCommand& command,
    std::uint8_t* out, std::size_t capacity) {
    if (!location_command_valid(command)) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationLocationCommandBytes> bytes{
        location_format(command.operation), static_cast<std::uint8_t>(command.operation),
        static_cast<std::uint8_t>(command.scope.kind), command.scope.slot};
    write_location_word(bytes.data() + 4, command.scope.id);
    write_location_word(bytes.data() + 12, command.scope.generation);
    write_location_word(bytes.data() + 20, command.lease);
    write_location_word(bytes.data() + 28, command.sample);
    write_location_word(bytes.data() + 36, command.age_ms);
    write_location_word(bytes.data() + 40, static_cast<std::uint32_t>(command.latitude_e4));
    write_location_word(bytes.data() + 44, static_cast<std::uint32_t>(command.longitude_e4));
    std::copy(command.scope.admin.begin(), command.scope.admin.end(), bytes.begin() + 48);
    std::copy(command.scope.digest.begin(), command.scope.digest.end(), bytes.begin() + 80);
    return emit(bytes.data(), bytes.size(), out, capacity);
}

ConfigurationDecodeResult<ConfigurationLocationCommand> decode_configuration_location_command(
    const std::uint8_t* bytes, std::size_t size) {
    if (!bytes || size != kConfigurationLocationCommandBytes) return {};
    ConfigurationLocationCommand command{};
    command.operation = static_cast<ConfigurationLocationOperation>(bytes[1]);
    // The body version names the operation set: 1 the lease, 2 stays on.
    if (bytes[0] != location_format(command.operation)) return {};
    command.scope.kind = static_cast<ConfigurationLocationKind>(bytes[2]);
    command.scope.slot = bytes[3];
    command.scope.id = read_location_word<std::uint64_t>(bytes + 4);
    command.scope.generation = read_location_word<std::uint64_t>(bytes + 12);
    command.lease = read_location_word<std::uint64_t>(bytes + 20);
    command.sample = read_location_word<std::uint64_t>(bytes + 28);
    command.age_ms = read_location_word<std::uint32_t>(bytes + 36);
    command.latitude_e4 = read_location_coordinate(bytes + 40);
    command.longitude_e4 = read_location_coordinate(bytes + 44);
    std::copy_n(bytes + 48, command.scope.admin.size(), command.scope.admin.begin());
    std::copy_n(bytes + 80, command.scope.digest.size(), command.scope.digest.begin());
    if (!location_command_valid(command)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, command};
}

ConfigurationEncodeResult encode_configuration_location_result(const ConfigurationLocationResult& result,
    std::uint8_t* out, std::size_t capacity) {
    if (!location_result_valid(result)) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationLocationResultBytes> bytes{
        location_format(result.operation), static_cast<std::uint8_t>(result.operation),
        static_cast<std::uint8_t>(result.status), result.flags};
    write_location_word(bytes.data() + 4, result.id);
    write_location_word(bytes.data() + 12, result.generation);
    write_location_word(bytes.data() + 20, result.lease);
    return emit(bytes.data(), bytes.size(), out, capacity);
}

ConfigurationDecodeResult<ConfigurationLocationResult> decode_configuration_location_result(
    const std::uint8_t* bytes, std::size_t size) {
    if (!bytes || size != kConfigurationLocationResultBytes ||
        bytes[0] != location_format(static_cast<ConfigurationLocationOperation>(bytes[1]))) return {};
    const ConfigurationLocationResult result{
        static_cast<ConfigurationLocationOperation>(bytes[1]), static_cast<ConfigurationLocationStatus>(bytes[2]),
        read_location_word<std::uint64_t>(bytes + 4), read_location_word<std::uint64_t>(bytes + 12),
        read_location_word<std::uint64_t>(bytes + 20), bytes[3]};
    if (!location_result_valid(result)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, result};
}

std::uint32_t configuration_parameters_first_exchange(const ConfigurationFrame& frame) {
    return frame.payload[5] == 1
        ? read<std::uint32_t>(frame.payload.data() + kConfigurationParametersHeaderBytes)
        : 0;
}

ConfigurationEncodeResult encode_configuration_info(const ConfigurationInfo& i, std::uint8_t* out, std::size_t cap) {
    if (!info_valid(i)) return {ConfigurationCodecError::malformed, 0};
    const std::array<std::uint8_t, 16> b{'O','T','B','0',0,i.minor_version,1,i.capabilities,128,0,151,0,1,1,0,0};
    return emit(b.data(), b.size(), out, cap);
}
ConfigurationDecodeResult<ConfigurationInfo> decode_configuration_info(const std::uint8_t* b, std::size_t n,std::uint8_t expected) {
    if (b == nullptr || n != 16) return {};
    ConfigurationInfo i{b[7],b[5]};
    if (!magic(b,"OTB0") || b[4] != 0 || b[5]!=expected || b[6] != 1 || !info_valid(i) ||
        read<std::uint16_t>(b+8) != 128 || read<std::uint16_t>(b+10) != 151 ||
        b[12] != 1 || b[13] != 1 || b[14] != 0 || b[15] != 0) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, i};
}
ConfigurationEncodeResult encode_configuration_time_payload(const ConfigurationTimePayload& t, std::uint8_t* out, std::size_t cap) {
    if (!time_valid(t)) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t,24> b{'O','T','T','C',1,t.kind,t.code,t.format};
    write(b.data()+8,t.challenge_id);
    write(b.data()+16,t.local_second_of_day);
    return emit(b.data(), b.size(), out, cap);
}
ConfigurationDecodeResult<ConfigurationTimePayload> decode_configuration_time_payload(const std::uint8_t* b, std::size_t n) {
    if (b == nullptr || n != 24) return {};
    ConfigurationTimePayload t{b[5],b[6],b[7],read<std::uint64_t>(b+8),read<std::uint32_t>(b+16)};
    if (!magic(b,"OTTC") || b[4] != 1 || b[20] || b[21] || b[22] || b[23] || !time_valid(t))
        return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none,t};
}
ConfigurationEncodeResult encode_configuration_frame(const ConfigurationFrame& f, std::uint8_t* out, std::size_t cap) {
    if (!frame_valid(f)) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t,kConfigurationRecordBytes> b{'O','T','C','0',0,f.minor_version,f.kind,0};
    write(b.data()+8,f.session_nonce);
    write(b.data()+12,f.exchange_id);
    b[17] = 1;
    write(b.data()+18,f.payload_bytes);
    std::copy(f.payload.begin(),f.payload.begin()+f.payload_bytes,b.begin()+20);
    return emit(b.data(),20+f.payload_bytes,out,cap);
}
ConfigurationDecodeResult<ConfigurationFrame> decode_configuration_envelope(const std::uint8_t* b, std::size_t n,std::uint8_t expected) {
    if (b == nullptr || n < 20 || n > 148) return {};
    const auto size = read<std::uint16_t>(b+18);
    if (!magic(b,"OTC0") || b[4] || b[5]!=expected || (b[5]!=2 && b[5]!=3 && b[5]!=kPublicProfileMinor && b[5]!=kConfirmationEvaluationMinor) || b[7] || b[16] || b[17] != 1 || n != 20U+size)
        return {ConfigurationCodecError::malformed, {}};
    ConfigurationFrame f{};
    f.minor_version=b[5];
    f.kind = b[6]; f.session_nonce = read<std::uint32_t>(b+8); f.exchange_id = read<std::uint32_t>(b+12);
    f.payload_bytes = size;
    if (f.session_nonce == 0 || f.exchange_id == 0 || size > kConfigurationPayloadBytes)
        return {ConfigurationCodecError::malformed, {}};
    std::copy(b+20,b+n,f.payload.begin());
    return {ConfigurationCodecError::none,f};
}
ConfigurationDecodeResult<ConfigurationFrame> decode_configuration_frame(const std::uint8_t* b, std::size_t n,std::uint8_t expected) {
    const auto envelope = decode_configuration_envelope(b, n, expected);
    if (!envelope.decoded()) return envelope.error == ConfigurationCodecError::malformed
        ? ConfigurationDecodeResult<ConfigurationFrame>{ConfigurationCodecError::malformed, {}}
        : ConfigurationDecodeResult<ConfigurationFrame>{};
    if (!frame_valid(envelope.value)) return {ConfigurationCodecError::malformed, {}};
    return envelope;
}
bool configuration_transport_compatible(const ConfigurationInfo& i, std::uint8_t requested,
    std::uint16_t mtu, std::size_t send, std::size_t receive, bool indications) {
    return info_valid(i) && (requested == 0x40 || requested == 0x80 || ((i.minor_version==3 || i.minor_version==kPublicProfileMinor || i.minor_version==kConfirmationEvaluationMinor) && requested==0x10)) && (i.capabilities & requested) != 0 &&
        mtu >= 151 && send >= 148 && receive >= 148 && indications;
}
namespace {
bool region_valid(const ConfigurationRegionPayload& p) {
    switch(p.kind) {
    case 1:return p.status==0 && p.revision==0 && p.selection_id==0;
    case 2:return p.status==0 && p.selection_id!=0;
    case 0x81:return p.status==0 && ((p.revision==0 && p.selection_id==0) || (p.revision!=0 && p.selection_id!=0));
    case 0x82:return p.status==0 && p.revision!=0 && p.selection_id!=0;
    case 0x83:return p.status>=1 && p.status<=4 && p.revision==0 && p.selection_id==0;
    case 0x84:return p.status==5 && p.revision==0 && p.selection_id==0;
    default:return false;
    }
}
}
ConfigurationEncodeResult encode_configuration_region_payload(const ConfigurationRegionPayload& p,std::uint8_t* out,std::size_t capacity) {
    if(!region_valid(p)) return {ConfigurationCodecError::malformed,0};
    std::array<std::uint8_t,24> b{'O','T','R','C',1,p.kind,p.status,0};
    write(b.data()+8,p.revision);write(b.data()+16,p.selection_id);
    return emit(b.data(),b.size(),out,capacity);
}
ConfigurationDecodeResult<ConfigurationRegionPayload> decode_configuration_region_payload(const std::uint8_t* b,std::size_t size) {
    if(b==nullptr || size!=24) return {};
    const ConfigurationRegionPayload p{b[5],b[6],read<std::uint64_t>(b+8),read<std::uint16_t>(b+16)};
    if(!magic(b,"OTRC") || b[4]!=1 || b[7] ||
        std::any_of(b+18,b+24,[](auto value){return value!=0;}) || !region_valid(p)) return {ConfigurationCodecError::malformed,{}};
    return {ConfigurationCodecError::none,p};
}
namespace {
constexpr std::size_t kGroupHeaderBytes = 8;
constexpr std::size_t kGroupIdOffset = GroupConfigurationScope{}.admin.size();
constexpr std::size_t kRosterDigestOffset = kGroupIdOffset + sizeof(std::uint64_t);
constexpr std::size_t kGroupScopeBytes = kRosterDigestOffset + GroupConfigurationScope{}.roster_digest.size();
constexpr std::size_t kGroupScopedBytes = kGroupHeaderBytes + kGroupScopeBytes;
constexpr std::size_t kGroupReadCommandBytes = kGroupHeaderBytes + 4;
constexpr std::size_t kGroupReadResultScopeOffset = kGroupReadCommandBytes + sizeof(std::uint16_t);
constexpr std::size_t kGroupReadResultBytes = kGroupReadResultScopeOffset + kGroupScopeBytes;
static_assert(kGroupScopeBytes == 72);
static_assert(kGroupReadResultBytes + kConfigurationRosterFragmentBytes == kConfigurationPayloadBytes);

// I-158: Create may carry the group's name: label size (1) then 1..47 bytes.
// Without a name it stays the original 9-byte command.
bool create_label_valid(const GroupConfigurationLabel& label) {
    return label.size <= kConfigurationInviteLabelBytes &&
        std::all_of(label.bytes.begin() + label.size, label.bytes.end(), [](std::uint8_t b) { return b == 0; });
}
std::size_t create_command_size(const GroupConfigurationLabel& label) {
    return label.size == 0 ? kGroupHeaderBytes + 1 : kGroupHeaderBytes + 2 + label.size;
}

bool group_header_valid(const std::uint8_t* b, std::size_t size) {
    return b != nullptr && size >= kGroupHeaderBytes && magic(b, "OTGC") && b[4] == 1 && b[7] == 0;
}

std::size_t group_command_size(GroupConfigurationOperation operation, std::uint16_t offset) {
    switch (operation) {
    case GroupConfigurationOperation::discover: return kGroupHeaderBytes;
    case GroupConfigurationOperation::create: return kGroupHeaderBytes + 1;
    case GroupConfigurationOperation::stop_trust:
    case GroupConfigurationOperation::leave_group:
    case GroupConfigurationOperation::end_group:
    case GroupConfigurationOperation::forget_group: return kGroupScopedBytes;
    case GroupConfigurationOperation::read_roster:
        return kGroupReadCommandBytes + (offset == 0 ? 0 : kGroupScopeBytes);
    case GroupConfigurationOperation::invite:
    case GroupConfigurationOperation::read_invite:
    case GroupConfigurationOperation::join:
    case GroupConfigurationOperation::join_progress:
    case GroupConfigurationOperation::send_group_text:
    case GroupConfigurationOperation::read_group_messages:
    case GroupConfigurationOperation::group_delivery:
    case GroupConfigurationOperation::read_group_locations:
    case GroupConfigurationOperation::accept_member:
    case GroupConfigurationOperation::group_pairs:
    case GroupConfigurationOperation::group_coming:
    case GroupConfigurationOperation::group_admin:
        return 0;  // Sized by the invite and join progress codecs below.
    }
    return 0;
}

bool group_scope_valid(const GroupConfigurationScope& scope) {
    const auto nonzero = [](std::uint8_t value) { return value != 0; };
    return scope.group_id != 0 &&
        std::any_of(scope.admin.begin(), scope.admin.end(), nonzero) &&
        std::any_of(scope.roster_digest.begin(), scope.roster_digest.end(), nonzero);
}

GroupConfigurationScope read_group_scope(const std::uint8_t* b) {
    GroupConfigurationScope scope{};
    std::copy_n(b, scope.admin.size(), scope.admin.begin());
    scope.group_id = read<std::uint64_t>(b + kGroupIdOffset);
    std::copy_n(b + kRosterDigestOffset, scope.roster_digest.size(), scope.roster_digest.begin());
    return scope;
}

void write_group_scope(const GroupConfigurationScope& scope, std::uint8_t* b) {
    std::copy(scope.admin.begin(), scope.admin.end(), b);
    write(b + kGroupIdOffset, scope.group_id);
    std::copy(scope.roster_digest.begin(), scope.roster_digest.end(), b + kRosterDigestOffset);
}

GroupConfigurationReadRequest read_group_position(const std::uint8_t* b) {
    return {b[0], static_cast<GroupConfigurationRosterState>(b[1]), read<std::uint16_t>(b + 2)};
}

void write_group_position(std::uint8_t* b, std::uint8_t slot,
    GroupConfigurationRosterState state, std::uint16_t offset) {
    b[0] = slot;
    b[1] = static_cast<std::uint8_t>(state);
    write(b + 2, offset);
}

bool group_position_valid(std::uint8_t slot, std::uint16_t offset) {
    return slot < kConfigurationGroupSlots && offset < kConfigurationGroupRosterBytes &&
        offset % kConfigurationRosterFragmentBytes == 0;
}

bool group_roster_state_valid(GroupConfigurationRosterState state) {
    return state == GroupConfigurationRosterState::active ||
        state == GroupConfigurationRosterState::distrusted ||
        state == GroupConfigurationRosterState::ended;
}

bool group_command_valid(const GroupConfigurationCommand& command) {
    const auto& position = command.read;
    if (command.operation == GroupConfigurationOperation::read_roster) {
        if (command.location_rule != 0 || !group_position_valid(position.slot, position.offset)) return false;
        if (position.offset == 0) {
            return position.state == GroupConfigurationRosterState::none &&
                command.scope == GroupConfigurationScope{};
        }
        return group_roster_state_valid(position.state) && group_scope_valid(command.scope);
    }
    if (position.slot != 0 || position.state != GroupConfigurationRosterState::none ||
        position.offset != 0) return false;
    const auto max_rule = command.operation == GroupConfigurationOperation::create ? 2 : 0;
    return command.location_rule <= max_rule &&
        (command.operation == GroupConfigurationOperation::stop_trust ||
         command.operation == GroupConfigurationOperation::leave_group ||
         command.operation == GroupConfigurationOperation::end_group ||
         command.operation == GroupConfigurationOperation::forget_group ?
            group_scope_valid(command.scope) : command.scope == GroupConfigurationScope{});
}

std::size_t group_result_header_size(GroupConfigurationOperation operation, GroupConfigurationStatus status) {
    if (status == GroupConfigurationStatus::records_full)
        return operation == GroupConfigurationOperation::create ? kGroupHeaderBytes : 0;
    if (group_command_size(operation, 0) == 0 || status > GroupConfigurationStatus::missing ||
        (status == GroupConfigurationStatus::missing && operation != GroupConfigurationOperation::read_roster))
        return 0;
    if (operation == GroupConfigurationOperation::discover) {
        return status == GroupConfigurationStatus::ok || status == GroupConfigurationStatus::unavailable ?
            kGroupHeaderBytes : 0;
    }
    if (status != GroupConfigurationStatus::ok) return kGroupHeaderBytes;
    return operation == GroupConfigurationOperation::read_roster ? kGroupReadResultBytes : kGroupScopedBytes;
}

std::size_t group_result_size(const GroupConfigurationResult& result) {
    const auto header_size = group_result_header_size(result.operation, result.status);
    if (header_size == 0) return 0;
    const auto& fragment = result.fragment;
    if (header_size == kGroupReadResultBytes) {
        if (!group_position_valid(fragment.slot, fragment.offset) ||
            !group_roster_state_valid(fragment.state) || !group_scope_valid(result.scope) ||
            fragment.offset >= fragment.total_bytes || fragment.total_bytes > kConfigurationGroupRosterBytes)
            return 0;
        const auto count = std::min(kConfigurationRosterFragmentBytes,
            static_cast<std::size_t>(fragment.total_bytes - fragment.offset));
        return fragment.size == count ? header_size + count : 0;
    }
    if (fragment.slot != 0 || fragment.state != GroupConfigurationRosterState::none ||
        fragment.offset != 0 || fragment.total_bytes != 0 || fragment.size != 0) return 0;
    const bool scope_valid = header_size == kGroupScopedBytes ?
        group_scope_valid(result.scope) : result.scope == GroupConfigurationScope{};
    return scope_valid ? header_size : 0;
}

// F8 Invite, Read Invite and Join (operations 5 to 7). Layouts after the
// 8-byte OTGC header, little-endian:
//   Invite command:       scope(72) label_size(1) label(1..47)
//   Read Invite command:  invite_id(16) offset(2)
//   Join command:         offset(2) total(2) page
//   Invite result:        scope(72) invite_id(16) total(2)
//   Read Invite result:   invite_id(16) offset(2) total(2) page
//   Join result:          offset(2) total(2), then scope(72) invite_id(16) on the last page
// A page is min(96, total - offset) bytes. Failures carry no body.
constexpr std::size_t kInviteIdBytes = kConfigurationInviteIdBytes;
constexpr std::size_t kInvitePageBytes = kConfigurationInviteFragmentBytes;
constexpr std::size_t kInviteCommandFixed = kGroupScopedBytes + 1;
constexpr std::size_t kReadInviteCommandBytes = kGroupHeaderBytes + kInviteIdBytes + 2;
constexpr std::size_t kJoinCommandFixed = kGroupHeaderBytes + 4;
constexpr std::size_t kInviteResultBytes = kGroupScopedBytes + kInviteIdBytes + 2;
constexpr std::size_t kReadInviteResultFixed = kGroupHeaderBytes + kInviteIdBytes + 4;
constexpr std::size_t kJoinResultFinalBytes = kJoinCommandFixed + kGroupScopeBytes + kInviteIdBytes;
static_assert(kInviteCommandFixed + kConfigurationInviteLabelBytes == kConfigurationPayloadBytes);
static_assert(kReadInviteResultFixed + kInvitePageBytes <= kConfigurationPayloadBytes);
static_assert(kJoinCommandFixed + kInvitePageBytes <= kConfigurationPayloadBytes);
static_assert(kJoinResultFinalBytes <= kConfigurationPayloadBytes);

// Join Progress: the command is the header alone; an ok result adds
// step(1) side(1) zero(2) group(8, little-endian).
constexpr std::size_t kJoinProgressResultBytes = kGroupHeaderBytes + 4 + 8;

bool join_progress_valid(const GroupJoinProgress& p) {
    const auto step = static_cast<std::uint8_t>(p.step);
    const auto side = static_cast<std::uint8_t>(p.side);
    if (step > static_cast<std::uint8_t>(GroupJoinStep::update_other_device) || side > static_cast<std::uint8_t>(GroupJoinSide::admin))
        return false;
    // No join: nothing else. A join names its side and group.
    return p.step == GroupJoinStep::none ? p.side == GroupJoinSide::none && p.group_id == 0
                                         : p.side != GroupJoinSide::none && p.group_id != 0;
}

bool join_progress_command_clean(const GroupConfigurationCommand& c) {
    return c.location_rule == 0 && c.scope == GroupConfigurationScope{} && c.read.slot == 0 &&
        c.read.state == GroupConfigurationRosterState::none && c.read.offset == 0 &&
        c.label == GroupConfigurationLabel{} && c.invite.size == 0 && c.invite.offset == 0 &&
        c.invite.total_bytes == 0 &&
        std::all_of(c.invite.invite_id.begin(), c.invite.invite_id.end(), [](std::uint8_t b) { return b == 0; });
}

bool join_progress_result_clean(const GroupConfigurationResult& r) {
    const GroupConfigurationInvitePage empty{};
    return r.scope == GroupConfigurationScope{} && r.fragment.slot == 0 && r.fragment.offset == 0 &&
        r.fragment.total_bytes == 0 && r.fragment.size == 0 &&
        r.fragment.state == GroupConfigurationRosterState::none && r.invite.invite_id == empty.invite_id &&
        r.invite.offset == 0 && r.invite.total_bytes == 0 && r.invite.size == 0;
}

bool invite_operation(std::uint8_t operation) {
    return operation >= static_cast<std::uint8_t>(GroupConfigurationOperation::invite) &&
        operation <= static_cast<std::uint8_t>(GroupConfigurationOperation::join);
}

bool invite_id_valid(const std::array<std::uint8_t, kInviteIdBytes>& id) {
    return std::any_of(id.begin(), id.end(), [](std::uint8_t b) { return b != 0; });
}

// Returns the page size for a valid offset and total, else zero.
std::size_t invite_page_size(std::uint16_t offset, std::uint16_t total) {
    if (total < kConfigurationInviteMinimumBytes || total > kConfigurationInviteBytes ||
        offset >= total || offset % kInvitePageBytes != 0) return 0;
    return std::min<std::size_t>(kInvitePageBytes, total - offset);
}

bool invite_label_valid(const GroupConfigurationLabel& label) {
    return label.size >= 1 && label.size <= kConfigurationInviteLabelBytes &&
        std::all_of(label.bytes.begin() + label.size, label.bytes.end(), [](std::uint8_t b) { return b == 0; });
}

std::size_t invite_command_size(const GroupConfigurationCommand& c) {
    if (c.location_rule != 0 || !(c.read.slot == 0 && c.read.state == GroupConfigurationRosterState::none &&
            c.read.offset == 0)) return 0;
    switch (c.operation) {
    case GroupConfigurationOperation::invite:
        return group_scope_valid(c.scope) && invite_label_valid(c.label) ? kInviteCommandFixed + c.label.size : 0;
    case GroupConfigurationOperation::read_invite:
        return c.scope == GroupConfigurationScope{} && c.label == GroupConfigurationLabel{} &&
            invite_id_valid(c.invite.invite_id) && c.invite.offset < kConfigurationInviteBytes &&
            c.invite.offset % kInvitePageBytes == 0 ? kReadInviteCommandBytes : 0;
    case GroupConfigurationOperation::join: {
        const auto page = invite_page_size(c.invite.offset, c.invite.total_bytes);
        return c.scope == GroupConfigurationScope{} && c.label == GroupConfigurationLabel{} &&
            page != 0 && c.invite.size == page ? kJoinCommandFixed + page : 0;
    }
    default: return 0;
    }
}

ConfigurationEncodeResult encode_invite_command(const GroupConfigurationCommand& c, std::uint8_t* out,
    std::size_t capacity) {
    const auto size = invite_command_size(c);
    if (size == 0) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationPayloadBytes> b{'O','T','G','C',1, static_cast<std::uint8_t>(c.operation)};
    auto* p = b.data() + kGroupHeaderBytes;
    if (c.operation == GroupConfigurationOperation::invite) {
        write_group_scope(c.scope, p);
        p[kGroupScopeBytes] = c.label.size;
        std::copy_n(c.label.bytes.begin(), c.label.size, p + kGroupScopeBytes + 1);
    } else if (c.operation == GroupConfigurationOperation::read_invite) {
        std::copy(c.invite.invite_id.begin(), c.invite.invite_id.end(), p);
        write(p + kInviteIdBytes, c.invite.offset);
    } else {
        write(p, c.invite.offset);
        write(p + 2, c.invite.total_bytes);
        std::copy_n(c.invite.bytes.begin(), c.invite.size, p + 4);
    }
    return emit(b.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationCommand> decode_invite_command(const std::uint8_t* b, std::size_t size) {
    GroupConfigurationCommand c{static_cast<GroupConfigurationOperation>(b[5])};
    const auto* p = b + kGroupHeaderBytes;
    if (c.operation == GroupConfigurationOperation::invite) {
        if (size < kInviteCommandFixed) return {ConfigurationCodecError::malformed, {}};
        c.scope = read_group_scope(p);
        c.label.size = p[kGroupScopeBytes];
        if (c.label.size > kConfigurationInviteLabelBytes) return {ConfigurationCodecError::malformed, {}};
        if (size == kInviteCommandFixed + c.label.size)
            std::copy_n(p + kGroupScopeBytes + 1, c.label.size, c.label.bytes.begin());
    } else if (c.operation == GroupConfigurationOperation::read_invite) {
        if (size != kReadInviteCommandBytes) return {ConfigurationCodecError::malformed, {}};
        std::copy_n(p, kInviteIdBytes, c.invite.invite_id.begin());
        c.invite.offset = read<std::uint16_t>(p + kInviteIdBytes);
    } else {
        if (size < kJoinCommandFixed) return {ConfigurationCodecError::malformed, {}};
        c.invite.offset = read<std::uint16_t>(p);
        c.invite.total_bytes = read<std::uint16_t>(p + 2);
        c.invite.size = static_cast<std::uint8_t>(std::min<std::size_t>(size - kJoinCommandFixed, 0xff));
        if (size - kJoinCommandFixed <= kInvitePageBytes)
            std::copy_n(p + 4, size - kJoinCommandFixed, c.invite.bytes.begin());
    }
    if (size != invite_command_size(c)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, c};
}

bool invite_result_status_valid(GroupConfigurationStatus status) {
    return status <= GroupConfigurationStatus::uncertain;
}

std::size_t invite_result_size(const GroupConfigurationResult& r) {
    // I-199: a Join the board refuses because its message records are full.
    const bool full = r.status == GroupConfigurationStatus::records_full &&
        r.operation == GroupConfigurationOperation::join;
    if ((!invite_result_status_valid(r.status) && !full) || r.fragment.slot != 0 || r.fragment.offset != 0 ||
        r.fragment.total_bytes != 0 || r.fragment.size != 0 ||
        r.fragment.state != GroupConfigurationRosterState::none) return 0;
    const auto& page = r.invite;
    if (r.status != GroupConfigurationStatus::ok) {
        const GroupConfigurationInvitePage empty{};
        return r.scope == GroupConfigurationScope{} && page.invite_id == empty.invite_id && page.offset == 0 &&
            page.total_bytes == 0 && page.size == 0 && page.bytes == empty.bytes ? kGroupHeaderBytes : 0;
    }
    switch (r.operation) {
    case GroupConfigurationOperation::invite:
        return group_scope_valid(r.scope) && invite_id_valid(page.invite_id) && page.offset == 0 && page.size == 0 &&
            page.total_bytes >= kConfigurationInviteMinimumBytes && page.total_bytes <= kConfigurationInviteBytes ?
            kInviteResultBytes : 0;
    case GroupConfigurationOperation::read_invite: {
        const auto count = invite_page_size(page.offset, page.total_bytes);
        return r.scope == GroupConfigurationScope{} && invite_id_valid(page.invite_id) && count != 0 &&
            page.size == count ? kReadInviteResultFixed + count : 0;
    }
    case GroupConfigurationOperation::join: {
        const auto count = invite_page_size(page.offset, page.total_bytes);
        if (count == 0 || page.size != 0) return 0;
        if (page.offset + count < page.total_bytes)
            return r.scope == GroupConfigurationScope{} && !invite_id_valid(page.invite_id) ? kJoinCommandFixed : 0;
        return group_scope_valid(r.scope) && invite_id_valid(page.invite_id) ? kJoinResultFinalBytes : 0;
    }
    default: return 0;
    }
}

ConfigurationEncodeResult encode_invite_result(const GroupConfigurationResult& r, std::uint8_t* out,
    std::size_t capacity) {
    const auto size = invite_result_size(r);
    if (size == 0) return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationPayloadBytes> b{'O','T','G','C',1,
        static_cast<std::uint8_t>(r.operation), static_cast<std::uint8_t>(r.status)};
    auto* p = b.data() + kGroupHeaderBytes;
    const auto& page = r.invite;
    if (size == kGroupHeaderBytes) return emit(b.data(), size, out, capacity);
    switch (r.operation) {
    case GroupConfigurationOperation::invite:
        write_group_scope(r.scope, p);
        std::copy(page.invite_id.begin(), page.invite_id.end(), p + kGroupScopeBytes);
        write(p + kGroupScopeBytes + kInviteIdBytes, page.total_bytes);
        break;
    case GroupConfigurationOperation::read_invite:
        std::copy(page.invite_id.begin(), page.invite_id.end(), p);
        write(p + kInviteIdBytes, page.offset);
        write(p + kInviteIdBytes + 2, page.total_bytes);
        std::copy_n(page.bytes.begin(), page.size, p + kInviteIdBytes + 4);
        break;
    default:
        write(p, page.offset);
        write(p + 2, page.total_bytes);
        if (size == kJoinResultFinalBytes) {
            write_group_scope(r.scope, p + 4);
            std::copy(page.invite_id.begin(), page.invite_id.end(), p + 4 + kGroupScopeBytes);
        }
        break;
    }
    return emit(b.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationResult> decode_invite_result(const std::uint8_t* b, std::size_t size) {
    GroupConfigurationResult r{static_cast<GroupConfigurationOperation>(b[5]),
        static_cast<GroupConfigurationStatus>(b[6])};
    const auto* p = b + kGroupHeaderBytes;
    auto& page = r.invite;
    if (r.status == GroupConfigurationStatus::ok) {
        switch (r.operation) {
        case GroupConfigurationOperation::invite:
            if (size != kInviteResultBytes) return {ConfigurationCodecError::malformed, {}};
            r.scope = read_group_scope(p);
            std::copy_n(p + kGroupScopeBytes, kInviteIdBytes, page.invite_id.begin());
            page.total_bytes = read<std::uint16_t>(p + kGroupScopeBytes + kInviteIdBytes);
            break;
        case GroupConfigurationOperation::read_invite:
            if (size < kReadInviteResultFixed || size > kReadInviteResultFixed + kInvitePageBytes)
                return {ConfigurationCodecError::malformed, {}};
            std::copy_n(p, kInviteIdBytes, page.invite_id.begin());
            page.offset = read<std::uint16_t>(p + kInviteIdBytes);
            page.total_bytes = read<std::uint16_t>(p + kInviteIdBytes + 2);
            page.size = static_cast<std::uint8_t>(size - kReadInviteResultFixed);
            std::copy_n(p + kInviteIdBytes + 4, page.size, page.bytes.begin());
            break;
        default:
            if (size != kJoinCommandFixed && size != kJoinResultFinalBytes)
                return {ConfigurationCodecError::malformed, {}};
            page.offset = read<std::uint16_t>(p);
            page.total_bytes = read<std::uint16_t>(p + 2);
            if (size == kJoinResultFinalBytes) {
                r.scope = read_group_scope(p + 4);
                std::copy_n(p + 4 + kGroupScopeBytes, kInviteIdBytes, page.invite_id.begin());
            }
            break;
        }
    }
    if (size != invite_result_size(r)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, r};
}

// ---- F8 member messages (operations 10 to 12), little-endian ----
constexpr std::size_t kTextCommandFixed = kGroupHeaderBytes + 8 + 1;
constexpr std::size_t kReadMessagesCommandBytes = kGroupHeaderBytes + 4;
constexpr std::size_t kDeliveryCommandBytes = kGroupHeaderBytes + 8 + 4;
constexpr std::size_t kDeliveryResultBytes = kGroupHeaderBytes + 8 + 4 + 4;
constexpr std::size_t kSendResultBytes = kGroupHeaderBytes + 8 + 4 + 2;
constexpr std::size_t kMessageResultFixed = kGroupHeaderBytes + 4 + 4 + 8 + kConfigurationSenderAliasBytes + 4 + 3;
// I-212 Read Group Locations: group (8), index (1); result group (8), index,
// count, member tag (8), stale, latitude, longitude (4 each, signed), age (4).
constexpr std::size_t kLocationsCommandBytes = kGroupHeaderBytes + 8 + 1;
constexpr std::size_t kLocationResultBytes = kGroupHeaderBytes + 8 + 2 + kConfigurationSenderAliasBytes + 1 + 12;
constexpr std::uint8_t kMaximumLocationPeers = 5;
// I-159 Accept Member: group (8), member tag (8); the result echoes both.
// Group Pairs: group (8); result: group (8), count (1), count x (member tag,
// state). Counts 0 to 5 (the other members of a group of at most six).
constexpr std::size_t kAcceptCommandBytes = kGroupHeaderBytes + 8 + kConfigurationSenderAliasBytes;
constexpr std::size_t kAcceptResultBytes = kAcceptCommandBytes;
constexpr std::size_t kPairsCommandBytes = kGroupHeaderBytes + 8;
constexpr std::size_t kPairsResultFixed = kGroupHeaderBytes + 8 + 1;
// I-501 Group Admin: group (8); result: group (8), 1 when this board
// administers it, else 0.
constexpr std::size_t kAdminResultBytes = kGroupHeaderBytes + 8 + 1;
constexpr std::size_t kPairsEntryBytes = kConfigurationSenderAliasBytes + 1;
static_assert(kPairsResultFixed + kConfigurationGroupPairEntries * kPairsEntryBytes <= kConfigurationPayloadBytes);
constexpr std::int32_t kMaximumLatitudeE4 = 900000, kMaximumLongitudeE4 = 1800000;
static_assert(kTextCommandFixed + kConfigurationGroupTextBytes <= kConfigurationPayloadBytes);
static_assert(kMessageResultFixed + kConfigurationGroupTextBytes <= kConfigurationPayloadBytes);

bool message_operation(std::uint8_t operation) {
    return (operation >= static_cast<std::uint8_t>(GroupConfigurationOperation::send_group_text) &&
            operation <= static_cast<std::uint8_t>(GroupConfigurationOperation::group_pairs)) ||
        operation == static_cast<std::uint8_t>(GroupConfigurationOperation::group_coming) ||
        operation == static_cast<std::uint8_t>(GroupConfigurationOperation::group_admin);
}

bool pair_operation(GroupConfigurationOperation operation) {
    return operation == GroupConfigurationOperation::accept_member ||
        operation == GroupConfigurationOperation::group_pairs ||
        operation == GroupConfigurationOperation::group_coming ||
        operation == GroupConfigurationOperation::group_admin;
}

template <std::size_t Size>
bool any_set(const std::array<std::uint8_t, Size>& bytes) {
    return std::any_of(bytes.begin(), bytes.end(), [](std::uint8_t b) { return b != 0; });
}

bool message_command_clean(const GroupConfigurationCommand& c) {
    return c.location_rule == 0 && c.scope == GroupConfigurationScope{} && c.read.slot == 0 &&
        c.read.state == GroupConfigurationRosterState::none && c.read.offset == 0 &&
        c.label == GroupConfigurationLabel{} && c.invite.size == 0 && c.invite.offset == 0 &&
        c.invite.total_bytes == 0 && c.invite.invite_id == GroupConfigurationInvitePage{}.invite_id;
}

bool zero_from(const std::array<std::uint8_t, kConfigurationGroupTextBytes>& bytes, std::size_t from) {
    for (std::size_t i = from; i < bytes.size(); ++i)
        if (bytes[i] != 0) return false;
    return true;
}

bool message_text_valid(const GroupConfigurationTextCommand& t, GroupConfigurationOperation operation) {
    switch (operation) {
    case GroupConfigurationOperation::send_group_text:
        return t.group_id != 0 && t.number == 0 && t.after == 0 && t.size >= 1 &&
            t.size <= kConfigurationGroupTextBytes && zero_from(t.bytes, t.size) && !any_set(t.member);
    case GroupConfigurationOperation::read_group_messages:
        return t.group_id == 0 && t.number == 0 && t.size == 0 && zero_from(t.bytes, 0) && !any_set(t.member);
    case GroupConfigurationOperation::group_delivery:
        // I-158: number 0 asks for an ended group's end progress.
        return t.group_id != 0 && t.after == 0 && t.size == 0 && zero_from(t.bytes, 0) && !any_set(t.member);
    case GroupConfigurationOperation::read_group_locations:
        return t.group_id != 0 && t.number == 0 && t.after < kMaximumLocationPeers && t.size == 0 &&
            zero_from(t.bytes, 0) && !any_set(t.member);
    case GroupConfigurationOperation::accept_member:
        return t.group_id != 0 && t.number == 0 && t.after == 0 && t.size == 0 && zero_from(t.bytes, 0) &&
            any_set(t.member);
    case GroupConfigurationOperation::group_pairs:
    case GroupConfigurationOperation::group_coming:
    case GroupConfigurationOperation::group_admin:
        return t.group_id != 0 && t.number == 0 && t.after == 0 && t.size == 0 && zero_from(t.bytes, 0) &&
            !any_set(t.member);
    default:
        return false;
    }
}

ConfigurationEncodeResult encode_message_command(const GroupConfigurationCommand& c, std::uint8_t* out,
                                                 std::size_t capacity) {
    if (!message_command_clean(c) || !message_text_valid(c.text, c.operation))
        return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationPayloadBytes> b{'O','T','G','C',1, static_cast<std::uint8_t>(c.operation)};
    std::size_t size = 0;
    switch (c.operation) {
    case GroupConfigurationOperation::send_group_text:
        write(b.data() + kGroupHeaderBytes, c.text.group_id);
        b[kGroupHeaderBytes + 8] = c.text.size;
        std::copy_n(c.text.bytes.begin(), c.text.size, b.data() + kTextCommandFixed);
        size = kTextCommandFixed + c.text.size;
        break;
    case GroupConfigurationOperation::read_group_messages:
        write(b.data() + kGroupHeaderBytes, c.text.after);
        size = kReadMessagesCommandBytes;
        break;
    case GroupConfigurationOperation::read_group_locations:
        write(b.data() + kGroupHeaderBytes, c.text.group_id);
        b[kGroupHeaderBytes + 8] = static_cast<std::uint8_t>(c.text.after);
        size = kLocationsCommandBytes;
        break;
    case GroupConfigurationOperation::accept_member:
        write(b.data() + kGroupHeaderBytes, c.text.group_id);
        std::copy(c.text.member.begin(), c.text.member.end(), b.data() + kGroupHeaderBytes + 8);
        size = kAcceptCommandBytes;
        break;
    case GroupConfigurationOperation::group_pairs:
    case GroupConfigurationOperation::group_coming:
    case GroupConfigurationOperation::group_admin:
        write(b.data() + kGroupHeaderBytes, c.text.group_id);
        size = kPairsCommandBytes;
        break;
    default:
        write(b.data() + kGroupHeaderBytes, c.text.group_id);
        write(b.data() + kGroupHeaderBytes + 8, c.text.number);
        size = kDeliveryCommandBytes;
        break;
    }
    return emit(b.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationCommand> decode_message_command(const std::uint8_t* b,
                                                                            std::size_t size) {
    GroupConfigurationCommand c{static_cast<GroupConfigurationOperation>(b[5])};
    auto& t = c.text;
    switch (c.operation) {
    case GroupConfigurationOperation::send_group_text:
        if (size < kTextCommandFixed + 1 || size > kTextCommandFixed + kConfigurationGroupTextBytes)
            return {ConfigurationCodecError::malformed, {}};
        t.group_id = read<std::uint64_t>(b + kGroupHeaderBytes);
        t.size = b[kGroupHeaderBytes + 8];
        if (size != kTextCommandFixed + t.size) return {ConfigurationCodecError::malformed, {}};
        std::copy_n(b + kTextCommandFixed, t.size, t.bytes.begin());
        break;
    case GroupConfigurationOperation::read_group_messages:
        if (size != kReadMessagesCommandBytes) return {ConfigurationCodecError::malformed, {}};
        t.after = read<std::uint32_t>(b + kGroupHeaderBytes);
        break;
    case GroupConfigurationOperation::read_group_locations:
        if (size != kLocationsCommandBytes) return {ConfigurationCodecError::malformed, {}};
        t.group_id = read<std::uint64_t>(b + kGroupHeaderBytes);
        t.after = b[kGroupHeaderBytes + 8];
        break;
    case GroupConfigurationOperation::accept_member:
        if (size != kAcceptCommandBytes) return {ConfigurationCodecError::malformed, {}};
        t.group_id = read<std::uint64_t>(b + kGroupHeaderBytes);
        std::copy_n(b + kGroupHeaderBytes + 8, t.member.size(), t.member.begin());
        break;
    case GroupConfigurationOperation::group_pairs:
    case GroupConfigurationOperation::group_coming:
    case GroupConfigurationOperation::group_admin:
        if (size != kPairsCommandBytes) return {ConfigurationCodecError::malformed, {}};
        t.group_id = read<std::uint64_t>(b + kGroupHeaderBytes);
        break;
    default:
        if (size != kDeliveryCommandBytes) return {ConfigurationCodecError::malformed, {}};
        t.group_id = read<std::uint64_t>(b + kGroupHeaderBytes);
        t.number = read<std::uint32_t>(b + kGroupHeaderBytes + 8);
        break;
    }
    if (!message_text_valid(t, c.operation)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, c};
}

// Missing means: no newer text (Read Group Messages), no such sent text
// (Group Delivery) or no such group (Send Group Text).
bool message_status_valid(GroupConfigurationStatus status) {
    return status <= GroupConfigurationStatus::missing;
}

bool message_result_clean(const GroupConfigurationResult& r) {
    return r.scope == GroupConfigurationScope{} && r.fragment.slot == 0 && r.fragment.offset == 0 &&
        r.fragment.total_bytes == 0 && r.fragment.size == 0 &&
        r.fragment.state == GroupConfigurationRosterState::none && r.invite.size == 0 && r.invite.offset == 0 &&
        r.invite.total_bytes == 0 && r.invite.invite_id == GroupConfigurationInvitePage{}.invite_id &&
        r.progress == GroupJoinProgress{};
}

bool delivery_valid(const GroupConfigurationDelivery& d, bool send) {
    // I-158: a Group Delivery answer with number 0 is an ended group's end
    // progress; a sent text always has a number.
    return d.group_id != 0 && (d.number != 0 || !send) && d.delivered + d.failed <= d.total &&
        d.total + d.no_pair <= 5 && (!send || (d.delivered == 0 && d.failed == 0));
}

bool location_valid(const GroupConfigurationLocation& l) {
    return l.group_id != 0 && l.count >= 1 && l.count <= kMaximumLocationPeers && l.index < l.count &&
        l.latitude_e4 >= -kMaximumLatitudeE4 && l.latitude_e4 <= kMaximumLatitudeE4 &&
        l.longitude_e4 >= -kMaximumLongitudeE4 && l.longitude_e4 <= kMaximumLongitudeE4;
}

bool pairs_valid(const GroupConfigurationPairs& p, GroupConfigurationOperation operation) {
    if (p.group_id == 0) return false;
    if (operation == GroupConfigurationOperation::group_admin)
        return p.count == 0 && p.entries == GroupConfigurationPairs{}.entries;
    if (p.admin) return false;
    if (operation == GroupConfigurationOperation::accept_member) {
        if (p.count != 1 || !any_set(p.entries[0].member) || p.entries[0].state != GroupPairState::none) return false;
        return std::all_of(p.entries.begin() + 1, p.entries.end(),
                           [](const GroupConfigurationPairs::Entry& e) { return e == GroupConfigurationPairs::Entry{}; });
    }
    if (p.count > kConfigurationGroupPairEntries) return false;
    const bool coming = operation == GroupConfigurationOperation::group_coming;
    for (std::size_t i = 0; i < p.entries.size(); ++i) {
        const auto& e = p.entries[i];
        if (i < p.count ? (!any_set(e.member) || e.state > GroupPairState::failed ||
                           (coming ? e.state != GroupPairState::none : e.coming != 0))
                        : !(e == GroupConfigurationPairs::Entry{}))
            return false;
    }
    return true;
}

bool message_valid(const GroupConfigurationMessage& m) {
    return m.serial != 0 && m.group_id != 0 && m.number != 0 && m.size >= 1 &&
        m.size <= kConfigurationGroupTextBytes && zero_from(m.bytes, m.size);
}

ConfigurationEncodeResult encode_message_result(const GroupConfigurationResult& r, std::uint8_t* out,
                                                std::size_t capacity) {
    if (!message_result_clean(r) || !message_status_valid(r.status))
        return {ConfigurationCodecError::malformed, 0};
    std::array<std::uint8_t, kConfigurationPayloadBytes> b{'O','T','G','C',1,
        static_cast<std::uint8_t>(r.operation), static_cast<std::uint8_t>(r.status)};
    if (r.status != GroupConfigurationStatus::ok) {
        if (!(r.delivery == GroupConfigurationDelivery{}) || !(r.message == GroupConfigurationMessage{}) ||
            !(r.location == GroupConfigurationLocation{}) || !(r.pairs == GroupConfigurationPairs{}))
            return {ConfigurationCodecError::malformed, 0};
        return emit(b.data(), kGroupHeaderBytes, out, capacity);
    }
    std::size_t size = 0;
    auto* p = b.data() + kGroupHeaderBytes;
    if (pair_operation(r.operation)) {
        const auto& q = r.pairs;
        if (!(r.delivery == GroupConfigurationDelivery{}) || !(r.message == GroupConfigurationMessage{}) ||
            !(r.location == GroupConfigurationLocation{}) || !pairs_valid(q, r.operation))
            return {ConfigurationCodecError::malformed, 0};
        write(p, q.group_id);
        if (r.operation == GroupConfigurationOperation::group_admin) {
            p[8] = q.admin ? 1 : 0;
            return emit(b.data(), kAdminResultBytes, out, capacity);
        }
        if (r.operation == GroupConfigurationOperation::accept_member) {
            std::copy(q.entries[0].member.begin(), q.entries[0].member.end(), p + 8);
            return emit(b.data(), kAcceptResultBytes, out, capacity);
        }
        p[8] = q.count;
        for (std::size_t i = 0; i < q.count; ++i) {
            auto* e = p + 9 + i * kPairsEntryBytes;
            std::copy(q.entries[i].member.begin(), q.entries[i].member.end(), e);
            e[kConfigurationSenderAliasBytes] = r.operation == GroupConfigurationOperation::group_coming
                ? q.entries[i].coming : static_cast<std::uint8_t>(q.entries[i].state);
        }
        return emit(b.data(), kPairsResultFixed + q.count * kPairsEntryBytes, out, capacity);
    }
    if (!(r.pairs == GroupConfigurationPairs{})) return {ConfigurationCodecError::malformed, 0};
    if (r.operation == GroupConfigurationOperation::read_group_locations) {
        const auto& l = r.location;
        if (!(r.delivery == GroupConfigurationDelivery{}) || !(r.message == GroupConfigurationMessage{}) ||
            !location_valid(l))
            return {ConfigurationCodecError::malformed, 0};
        write(p, l.group_id);
        p[8] = l.index;
        p[9] = l.count;
        std::copy(l.member.begin(), l.member.end(), p + 10);
        p += 10 + kConfigurationSenderAliasBytes;
        p[0] = l.stale ? 1 : 0;
        write(p + 1, l.latitude_e4);
        write(p + 5, l.longitude_e4);
        write(p + 9, l.age_s);
        return emit(b.data(), kLocationResultBytes, out, capacity);
    }
    if (!(r.location == GroupConfigurationLocation{})) return {ConfigurationCodecError::malformed, 0};
    if (r.operation == GroupConfigurationOperation::read_group_messages) {
        const auto& m = r.message;
        if (!(r.delivery == GroupConfigurationDelivery{}) || !message_valid(m))
            return {ConfigurationCodecError::malformed, 0};
        write(p, m.boot);
        write(p + 4, m.serial);
        write(p + 8, m.group_id);
        std::copy(m.sender.begin(), m.sender.end(), p + 16);
        write(p + 16 + kConfigurationSenderAliasBytes, m.number);
        p += 20 + kConfigurationSenderAliasBytes;
        p[0] = m.conflict ? 1 : 0;
        p[1] = m.missing_before;
        p[2] = m.size;
        std::copy_n(m.bytes.begin(), m.size, p + 3);
        size = kMessageResultFixed + m.size;
    } else {
        const bool send = r.operation == GroupConfigurationOperation::send_group_text;
        const auto& d = r.delivery;
        if (!(r.message == GroupConfigurationMessage{}) || !delivery_valid(d, send))
            return {ConfigurationCodecError::malformed, 0};
        write(p, d.group_id);
        write(p + 8, d.number);
        p[12] = d.total;
        p[13] = d.no_pair;
        if (!send) {
            p[14] = d.delivered;
            p[15] = d.failed;
        }
        size = send ? kSendResultBytes : kDeliveryResultBytes;
    }
    return emit(b.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationResult> decode_message_result(const std::uint8_t* b,
                                                                          std::size_t size) {
    GroupConfigurationResult r{static_cast<GroupConfigurationOperation>(b[5]),
        static_cast<GroupConfigurationStatus>(b[6])};
    if (!message_status_valid(r.status) || size > kConfigurationPayloadBytes)
        return {ConfigurationCodecError::malformed, {}};
    if (r.status != GroupConfigurationStatus::ok) {
        if (size != kGroupHeaderBytes) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, r};
    }
    const auto* p = b + kGroupHeaderBytes;
    if (pair_operation(r.operation)) {
        auto& q = r.pairs;
        if (size < kGroupHeaderBytes + 8) return {ConfigurationCodecError::malformed, {}};
        q.group_id = read<std::uint64_t>(p);
        if (r.operation == GroupConfigurationOperation::group_admin) {
            if (size != kAdminResultBytes || p[8] > 1) return {ConfigurationCodecError::malformed, {}};
            q.admin = p[8] == 1;
        } else if (r.operation == GroupConfigurationOperation::accept_member) {
            if (size != kAcceptResultBytes) return {ConfigurationCodecError::malformed, {}};
            q.count = 1;
            std::copy_n(p + 8, kConfigurationSenderAliasBytes, q.entries[0].member.begin());
        } else {
            if (size < kPairsResultFixed) return {ConfigurationCodecError::malformed, {}};
            q.count = p[8];
            if (q.count > kConfigurationGroupPairEntries || size != kPairsResultFixed + q.count * kPairsEntryBytes)
                return {ConfigurationCodecError::malformed, {}};
            for (std::size_t i = 0; i < q.count; ++i) {
                const auto* e = p + 9 + i * kPairsEntryBytes;
                std::copy_n(e, kConfigurationSenderAliasBytes, q.entries[i].member.begin());
                if (r.operation == GroupConfigurationOperation::group_coming)
                    q.entries[i].coming = e[kConfigurationSenderAliasBytes];
                else
                    q.entries[i].state = static_cast<GroupPairState>(e[kConfigurationSenderAliasBytes]);
            }
        }
        if (!pairs_valid(q, r.operation)) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, r};
    }
    if (r.operation == GroupConfigurationOperation::read_group_locations) {
        if (size != kLocationResultBytes) return {ConfigurationCodecError::malformed, {}};
        auto& l = r.location;
        l.group_id = read<std::uint64_t>(p);
        l.index = p[8];
        l.count = p[9];
        std::copy_n(p + 10, kConfigurationSenderAliasBytes, l.member.begin());
        p += 10 + kConfigurationSenderAliasBytes;
        if (p[0] > 1) return {ConfigurationCodecError::malformed, {}};
        l.stale = p[0] == 1;
        l.latitude_e4 = read<std::int32_t>(p + 1);
        l.longitude_e4 = read<std::int32_t>(p + 5);
        l.age_s = read<std::uint32_t>(p + 9);
        if (!location_valid(l)) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, r};
    }
    if (r.operation == GroupConfigurationOperation::read_group_messages) {
        if (size < kMessageResultFixed + 1) return {ConfigurationCodecError::malformed, {}};
        auto& m = r.message;
        m.boot = read<std::uint32_t>(p);
        m.serial = read<std::uint32_t>(p + 4);
        m.group_id = read<std::uint64_t>(p + 8);
        std::copy_n(p + 16, kConfigurationSenderAliasBytes, m.sender.begin());
        m.number = read<std::uint32_t>(p + 16 + kConfigurationSenderAliasBytes);
        p += 20 + kConfigurationSenderAliasBytes;
        if (p[0] > 1) return {ConfigurationCodecError::malformed, {}};
        m.conflict = p[0] == 1;
        m.missing_before = p[1];
        m.size = p[2];
        if (m.size > kConfigurationGroupTextBytes || size != kMessageResultFixed + m.size)
            return {ConfigurationCodecError::malformed, {}};
        std::copy_n(p + 3, m.size, m.bytes.begin());
        if (!message_valid(m)) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, r};
    }
    const bool send = r.operation == GroupConfigurationOperation::send_group_text;
    if (size != (send ? kSendResultBytes : kDeliveryResultBytes)) return {ConfigurationCodecError::malformed, {}};
    auto& d = r.delivery;
    d.group_id = read<std::uint64_t>(p);
    d.number = read<std::uint32_t>(p + 8);
    d.total = p[12];
    d.no_pair = p[13];
    if (!send) {
        d.delivered = p[14];
        d.failed = p[15];
    }
    if (!delivery_valid(d, send)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, r};
}
} // namespace

ConfigurationEncodeResult encode_group_configuration_command(const GroupConfigurationCommand& command,
    std::uint8_t* out, std::size_t capacity) {
    if (message_operation(static_cast<std::uint8_t>(command.operation)))
        return encode_message_command(command, out, capacity);
    if (!(command.text == GroupConfigurationTextCommand{})) return {ConfigurationCodecError::malformed, 0};
    if (command.operation == GroupConfigurationOperation::join_progress) {
        if (!join_progress_command_clean(command)) return {ConfigurationCodecError::malformed, 0};
        const std::array<std::uint8_t, kGroupHeaderBytes> bytes{'O','T','G','C',1,
            static_cast<std::uint8_t>(command.operation)};
        return emit(bytes.data(), bytes.size(), out, capacity);
    }
    if (invite_operation(static_cast<std::uint8_t>(command.operation)))
        return encode_invite_command(command, out, capacity);
    const bool create = command.operation == GroupConfigurationOperation::create;
    if ((create ? !create_label_valid(command.label) : !(command.label == GroupConfigurationLabel{})) ||
        command.invite.size != 0 || command.invite.offset != 0 ||
        command.invite.total_bytes != 0) return {ConfigurationCodecError::malformed, 0};
    const auto size = create ? create_command_size(command.label) :
        group_command_size(command.operation, command.read.offset);
    if (size == 0 || !group_command_valid(command)) return {ConfigurationCodecError::malformed, 0};

    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O','T','G','C',1,
        static_cast<std::uint8_t>(command.operation)};
    static_assert(kGroupReadCommandBytes + kGroupScopeBytes <= kConfigurationPayloadBytes &&
                  kGroupHeaderBytes + 2 + kConfigurationInviteLabelBytes <= kConfigurationPayloadBytes);
    if (create) {
        bytes[kGroupHeaderBytes] = command.location_rule;
        if (command.label.size != 0) {
            bytes[kGroupHeaderBytes + 1] = command.label.size;
            std::copy_n(command.label.bytes.begin(), command.label.size, bytes.data() + kGroupHeaderBytes + 2);
        }
    }
    if (command.operation == GroupConfigurationOperation::stop_trust ||
        command.operation == GroupConfigurationOperation::leave_group ||
        command.operation == GroupConfigurationOperation::end_group ||
        command.operation == GroupConfigurationOperation::forget_group)
        write_group_scope(command.scope, bytes.data() + kGroupHeaderBytes);
    if (command.operation == GroupConfigurationOperation::read_roster) {
        const auto& position = command.read;
        write_group_position(bytes.data() + kGroupHeaderBytes, position.slot, position.state, position.offset);
        if (position.offset != 0) write_group_scope(command.scope, bytes.data() + kGroupReadCommandBytes);
    }
    return emit(bytes.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationCommand> decode_group_configuration_command(
    const std::uint8_t* b, std::size_t size) {
    if (!group_header_valid(b, size) || b[6] != 0) return {ConfigurationCodecError::malformed, {}};
    if (message_operation(b[5])) {
        if (size > kConfigurationPayloadBytes) return {ConfigurationCodecError::malformed, {}};
        return decode_message_command(b, size);
    }
    if (b[5] == static_cast<std::uint8_t>(GroupConfigurationOperation::join_progress)) {
        if (size != kGroupHeaderBytes) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, GroupConfigurationCommand{GroupConfigurationOperation::join_progress}};
    }
    if (invite_operation(b[5])) return decode_invite_command(b, size);
    GroupConfigurationCommand command{static_cast<GroupConfigurationOperation>(b[5])};
    if (command.operation == GroupConfigurationOperation::read_roster) {
        if (size < kGroupReadCommandBytes) return {ConfigurationCodecError::malformed, {}};
        command.read = read_group_position(b + kGroupHeaderBytes);
    }
    if (command.operation == GroupConfigurationOperation::create && size > kGroupHeaderBytes + 1) {
        command.label.size = b[kGroupHeaderBytes + 1];
        if (command.label.size == 0 || command.label.size > kConfigurationInviteLabelBytes ||
            size != create_command_size(command.label)) return {ConfigurationCodecError::malformed, {}};
        std::copy_n(b + kGroupHeaderBytes + 2, command.label.size, command.label.bytes.begin());
    } else if (size != group_command_size(command.operation, command.read.offset)) {
        return {ConfigurationCodecError::malformed, {}};
    }
    if (command.operation == GroupConfigurationOperation::create) command.location_rule = b[kGroupHeaderBytes];
    if (command.operation == GroupConfigurationOperation::stop_trust ||
        command.operation == GroupConfigurationOperation::leave_group ||
        command.operation == GroupConfigurationOperation::end_group ||
        command.operation == GroupConfigurationOperation::forget_group)
        command.scope = read_group_scope(b + kGroupHeaderBytes);
    if (command.operation == GroupConfigurationOperation::read_roster && command.read.offset != 0)
        command.scope = read_group_scope(b + kGroupReadCommandBytes);
    if (!group_command_valid(command)) return {ConfigurationCodecError::malformed, {}};
    return {ConfigurationCodecError::none, command};
}

ConfigurationEncodeResult encode_group_configuration_result(const GroupConfigurationResult& result,
    std::uint8_t* out, std::size_t capacity) {
    if (message_operation(static_cast<std::uint8_t>(result.operation)))
        return encode_message_result(result, out, capacity);
    if (!(result.delivery == GroupConfigurationDelivery{}) || !(result.message == GroupConfigurationMessage{}) ||
        !(result.location == GroupConfigurationLocation{}) || !(result.pairs == GroupConfigurationPairs{}))
        return {ConfigurationCodecError::malformed, 0};
    if (result.operation == GroupConfigurationOperation::join_progress) {
        const bool ok = result.status == GroupConfigurationStatus::ok;
        if (!join_progress_result_clean(result) || !invite_result_status_valid(result.status) ||
            (ok ? !join_progress_valid(result.progress) : !(result.progress == GroupJoinProgress{})))
            return {ConfigurationCodecError::malformed, 0};
        std::array<std::uint8_t, kJoinProgressResultBytes> bytes{'O','T','G','C',1,
            static_cast<std::uint8_t>(result.operation), static_cast<std::uint8_t>(result.status)};
        if (!ok) return emit(bytes.data(), kGroupHeaderBytes, out, capacity);
        bytes[kGroupHeaderBytes] = static_cast<std::uint8_t>(result.progress.step);
        bytes[kGroupHeaderBytes + 1] = static_cast<std::uint8_t>(result.progress.side);
        write(bytes.data() + kGroupHeaderBytes + 4, result.progress.group_id);
        return emit(bytes.data(), bytes.size(), out, capacity);
    }
    if (invite_operation(static_cast<std::uint8_t>(result.operation)))
        return encode_invite_result(result, out, capacity);
    if (result.invite.size != 0 || result.invite.offset != 0 || result.invite.total_bytes != 0)
        return {ConfigurationCodecError::malformed, 0};
    const auto size = group_result_size(result);
    if (size == 0) return {ConfigurationCodecError::malformed, 0};

    std::array<std::uint8_t, kConfigurationPayloadBytes> bytes{'O','T','G','C',1,
        static_cast<std::uint8_t>(result.operation), static_cast<std::uint8_t>(result.status)};
    if (size == kGroupScopedBytes) write_group_scope(result.scope, bytes.data() + kGroupHeaderBytes);
    if (size > kGroupReadResultBytes) {
        const auto& fragment = result.fragment;
        write_group_position(bytes.data() + kGroupHeaderBytes, fragment.slot, fragment.state, fragment.offset);
        write(bytes.data() + kGroupReadCommandBytes, fragment.total_bytes);
        write_group_scope(result.scope, bytes.data() + kGroupReadResultScopeOffset);
        std::copy_n(fragment.bytes.begin(), fragment.size, bytes.data() + kGroupReadResultBytes);
    }
    return emit(bytes.data(), size, out, capacity);
}

ConfigurationDecodeResult<GroupConfigurationResult> decode_group_configuration_result(
    const std::uint8_t* b, std::size_t size) {
    if (!group_header_valid(b, size)) return {ConfigurationCodecError::malformed, {}};
    if (message_operation(b[5])) return decode_message_result(b, size);
    if (b[5] == static_cast<std::uint8_t>(GroupConfigurationOperation::join_progress)) {
        GroupConfigurationResult r{GroupConfigurationOperation::join_progress,
            static_cast<GroupConfigurationStatus>(b[6])};
        if (!invite_result_status_valid(r.status)) return {ConfigurationCodecError::malformed, {}};
        if (r.status != GroupConfigurationStatus::ok)
            return size == kGroupHeaderBytes ? ConfigurationDecodeResult<GroupConfigurationResult>{
                ConfigurationCodecError::none, r} : ConfigurationDecodeResult<GroupConfigurationResult>{
                ConfigurationCodecError::malformed, {}};
        if (size != kJoinProgressResultBytes || b[kGroupHeaderBytes + 2] != 0 || b[kGroupHeaderBytes + 3] != 0)
            return {ConfigurationCodecError::malformed, {}};
        r.progress.step = static_cast<GroupJoinStep>(b[kGroupHeaderBytes]);
        r.progress.side = static_cast<GroupJoinSide>(b[kGroupHeaderBytes + 1]);
        r.progress.group_id = read<std::uint64_t>(b + kGroupHeaderBytes + 4);
        if (!join_progress_valid(r.progress)) return {ConfigurationCodecError::malformed, {}};
        return {ConfigurationCodecError::none, r};
    }
    if (invite_operation(b[5])) {
        if (size > kConfigurationPayloadBytes) return {ConfigurationCodecError::malformed, {}};
        return decode_invite_result(b, size);
    }
    GroupConfigurationResult result{static_cast<GroupConfigurationOperation>(b[5]),
        static_cast<GroupConfigurationStatus>(b[6])};
    const auto header_size = group_result_header_size(result.operation, result.status);
    if (header_size == 0 || size < header_size || size > kConfigurationPayloadBytes)
        return {ConfigurationCodecError::malformed, {}};
    if (header_size == kGroupScopedBytes) result.scope = read_group_scope(b + kGroupHeaderBytes);
    if (header_size == kGroupReadResultBytes) {
        const auto position = read_group_position(b + kGroupHeaderBytes);
        result.fragment.slot = position.slot;
        result.fragment.state = position.state;
        result.fragment.offset = position.offset;
        result.fragment.total_bytes = read<std::uint16_t>(b + kGroupReadCommandBytes);
        result.fragment.size = static_cast<std::uint8_t>(size - header_size);
        result.scope = read_group_scope(b + kGroupReadResultScopeOffset);
    }
    if (size != group_result_size(result)) return {ConfigurationCodecError::malformed, {}};
    if (header_size == kGroupReadResultBytes)
        std::copy_n(b + header_size, result.fragment.size, result.fragment.bytes.begin());
    return {ConfigurationCodecError::none, result};
}

} // namespace opentrail::companion
