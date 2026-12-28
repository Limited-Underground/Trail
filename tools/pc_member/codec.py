"""MeshTrail companion wire codecs for the PC member test tool (D-370).

A line-by-line Python port of the phone app's protocol module
(android/protocol/src/main/kotlin/io/github/nbjelanovic/otprotocol). It adds no
meaning of its own: every layout and check follows that module, and the host
tests check it against the shared fixtures in tests/fixtures that the firmware
and app codecs also check. Decoders return None for anything the app would
refuse. Keys and positions never appear in repr() output.

Standard library only.
"""
from __future__ import annotations

import hashlib
import hmac
import struct
from dataclasses import dataclass, field
from typing import Optional

# ---------------------------------------------------------------- helpers

def u8(b: bytes, i: int) -> int:
    return b[i]


def u16(b: bytes, i: int) -> int:
    return int.from_bytes(b[i:i + 2], 'little')


def u32(b: bytes, i: int) -> int:
    return int.from_bytes(b[i:i + 4], 'little')


def u64(b: bytes, i: int) -> int:
    return int.from_bytes(b[i:i + 8], 'little')


def i32(b: bytes, i: int) -> int:
    return int.from_bytes(b[i:i + 4], 'little', signed=True)


def le(value: int, count: int) -> bytes:
    return (value & ((1 << (8 * count)) - 1)).to_bytes(count, 'little')


def zero(b: bytes, start: int, count: int) -> bool:
    return all(x == 0 for x in b[start:start + count])


def nonzero(b: bytes) -> bool:
    return any(b)


def utf8(b: bytes) -> Optional[str]:
    try:
        return b.decode('utf-8', errors='strict')
    except UnicodeDecodeError:
        return None


class Redacted:
    """Base for records holding keys, codes or positions: repr shows no field values."""

    _shown: tuple = ()

    def __repr__(self) -> str:
        shown = ', '.join(f'{name}={getattr(self, name)!r}' for name in self._shown)
        return f'{type(self).__name__}({shown}{", " if shown else ""}redacted)'


# ---------------------------------------------------------------- OTC0 fragment and OTB0 info (CompanionProtocol.kt)

INFO_MAGIC = b'OTB0'
FRAGMENT_MAGIC = b'OTC0'
FRAGMENT_HEADER_BYTES = 20
MAX_FRAGMENT_PAYLOAD_BYTES = 128
MAX_FRAGMENT_COUNT = 16
MINIMUM_ATT_MTU = 151
KNOWN_CAPABILITY_MASK = 0x2f


class FrameKind:
    SNAPSHOT_REQUEST = 0x01
    ACTION_REQUEST = 0x02
    AUTHORIZATION_CLAIM_START = 0x03
    SNAPSHOT = 0x81
    ACTION_RESULT = 0x82
    EVENT = 0x83
    AUTHORIZATION_CLAIM_STATUS = 0x84
    AUTHORIZATION_CLAIM_RESULT = 0x85
    ALL = (0x01, 0x02, 0x03, 0x81, 0x82, 0x83, 0x84, 0x85)


@dataclass(frozen=True)
class ProtocolInfo:
    role: int
    capabilities: int
    max_fragment_payload_bytes: int
    minimum_att_mtu: int
    max_fragment_count: int
    max_active_controllers: int


def _valid_info(info: ProtocolInfo) -> bool:
    return (info.capabilities & ~KNOWN_CAPABILITY_MASK & 0xff) == 0 and \
        1 <= info.max_fragment_payload_bytes <= MAX_FRAGMENT_PAYLOAD_BYTES and \
        23 <= info.minimum_att_mtu <= 0xffff and \
        info.minimum_att_mtu >= FRAGMENT_HEADER_BYTES + info.max_fragment_payload_bytes + 3 and \
        1 <= info.max_fragment_count <= MAX_FRAGMENT_COUNT and info.max_active_controllers == 1


def encode_protocol_info(info: ProtocolInfo) -> Optional[bytes]:
    if not _valid_info(info) or info.role != 1:
        return None
    return INFO_MAGIC + bytes([0, 0, info.role, info.capabilities]) + le(info.max_fragment_payload_bytes, 2) + \
        le(info.minimum_att_mtu, 2) + bytes([info.max_fragment_count, info.max_active_controllers, 0, 0])


def decode_protocol_info(b: bytes) -> Optional[ProtocolInfo]:
    if len(b) != 16 or b[:4] != INFO_MAGIC or b[4] != 0 or b[5] != 0 or b[14] or b[15] or b[6] != 1:
        return None
    info = ProtocolInfo(b[6], b[7], u16(b, 8), u16(b, 10), b[12], b[13])
    return info if _valid_info(info) else None


@dataclass(frozen=True)
class Fragment:
    kind: int
    session_nonce: int
    exchange_id: int
    payload: bytes = b''
    fragment_index: int = 0
    fragment_count: int = 1
    minor: int = 0

    def __repr__(self) -> str:
        return f'Fragment(kind=0x{self.kind:02x}, minor={self.minor}, exchange={self.exchange_id}, bytes={len(self.payload)})'


def _valid_fragment(f: Fragment) -> bool:
    return 1 <= f.session_nonce <= 0xffffffff and 1 <= f.exchange_id <= 0xffffffff and \
        1 <= f.fragment_count <= MAX_FRAGMENT_COUNT and 0 <= f.fragment_index < f.fragment_count and \
        len(f.payload) <= MAX_FRAGMENT_PAYLOAD_BYTES


def encode_fragment(f: Fragment) -> Optional[bytes]:
    """OTC0 envelope. minor 0 is the V0 companion lane; minor 5 the configuration profile (fragment 0 of 1)."""
    if not _valid_fragment(f):
        return None
    if f.minor == 0 and f.kind not in FrameKind.ALL:
        return None
    return FRAGMENT_MAGIC + bytes([0, f.minor, f.kind, 0]) + le(f.session_nonce, 4) + le(f.exchange_id, 4) + \
        bytes([f.fragment_index, f.fragment_count]) + le(len(f.payload), 2) + f.payload


def decode_fragment(b: bytes) -> Optional[Fragment]:
    """Envelope only (the payload is checked by its own codec)."""
    if len(b) < FRAGMENT_HEADER_BYTES or b[:4] != FRAGMENT_MAGIC:
        return None
    if len(b) > FRAGMENT_HEADER_BYTES + MAX_FRAGMENT_PAYLOAD_BYTES or b[4] != 0 or b[7] != 0:
        return None
    if u16(b, 18) != len(b) - FRAGMENT_HEADER_BYTES:
        return None
    f = Fragment(b[6], u32(b, 8), u32(b, 12), bytes(b[20:]), b[16], b[17], b[5])
    if f.minor == 0 and f.kind not in FrameKind.ALL:
        return None
    if f.minor != 0 and (f.fragment_index != 0 or f.fragment_count != 1):
        return None
    return f if _valid_fragment(f) else None


# ---------------------------------------------------------------- OTB0 authorization info (CompanionAuthorizationProtocolInfo.kt)

AUTH_CLAIM_CAPABILITY = 0x10
AUTH_CAPABILITY_MASK = KNOWN_CAPABILITY_MASK | AUTH_CLAIM_CAPABILITY


@dataclass(frozen=True)
class AuthorizationInfo:
    capabilities: int
    max_fragment_payload_bytes: int
    minimum_normal_att_mtu: int
    max_fragment_count: int
    provisional_session_nonce: int
    device_step: Optional[int] = None
    oldest_app_step: Optional[int] = None
    device_features: Optional[int] = None

    def __repr__(self) -> str:
        return f'AuthorizationInfo(step={self.device_step}, oldest_app_step={self.oldest_app_step}, redacted)'


def decode_authorization_info(b: bytes) -> Optional[AuthorizationInfo]:
    if len(b) < 20 or len(b) > 512 or b[:4] != INFO_MAGIC:
        return None
    v1 = b[4] == 1
    if v1 and len(b) < 32:
        return None
    if not v1 and (len(b) != 20 or b[4] != 0 or b[5] != 1):
        return None
    if b[18] or b[19] or b[6] != 1:
        return None
    info = AuthorizationInfo(b[7], u16(b, 8), u16(b, 10), b[12], u32(b, 14),
                             u16(b, 20) if v1 else None, u16(b, 22) if v1 else None, u64(b, 24) if v1 else None)
    if info.capabilities != AUTH_CAPABILITY_MASK or not 28 <= info.max_fragment_payload_bytes <= 128 or \
            info.minimum_normal_att_mtu < MINIMUM_ATT_MTU or not 1 <= info.max_fragment_count <= 16 or \
            b[13] != 1 or not 1 <= info.provisional_session_nonce <= 0xffffffff:
        return None
    return info


# ---------------------------------------------------------------- configuration info (CompanionConfiguration.kt)

PROFILE = 5  # CompanionPublicProfileCodec.PROFILE: the negotiated V1 configuration profile
NAME_CAPABILITY = 0x40
TIME_CAPABILITY = 0x80


@dataclass(frozen=True)
class ConfigurationInfo:
    minor: int
    capabilities: int


def decode_configuration_info(b: bytes, expected_minor: int = PROFILE) -> Optional[ConfigurationInfo]:
    if len(b) != 16 or b[:4] != INFO_MAGIC or b[4] != 0 or b[5] != expected_minor or b[14] or b[15]:
        return None
    if b[6] != 1 or u16(b, 8) != 128 or u16(b, 10) != 151 or b[12] != 1 or b[13] != 1:
        return None
    caps = b[7]
    if expected_minor == 2:
        ok = caps & ~0xef & 0xff == 0
    elif expected_minor in (3, PROFILE):
        ok = caps == 0xff
    else:
        ok = False
    if not ok or caps & (NAME_CAPABILITY | TIME_CAPABILITY) == 0:
        return None
    return ConfigurationInfo(b[5], caps)


def encode_configuration_info(minor: int, capabilities: int) -> bytes:
    return INFO_MAGIC + bytes([0, minor, 1, capabilities]) + le(128, 2) + le(151, 2) + bytes([1, 1, 0, 0])


# ---------------------------------------------------------------- authorization claim (CompanionAuthorizationWire.kt)

class ClaimPurpose:
    AUTHORIZE = 1
    REPLACE = 2


CLAIM_OUTCOMES = {1: 'accepted', 2: 'denied', 3: 'replaced'}
DENY_REASONS = {0: 'none', 1: 'unknown', 2: 'unsupported', 3: 'physical_presence_required',
                4: 'physical_presence_expired', 5: 'owner_state_conflict', 6: 'policy_denied',
                7: 'persistence_unavailable', 8: 'internal_failure'}


def encode_claim_start(purpose: int) -> bytes:
    return b'OTL0' + bytes([0, 0, purpose, 0])


@dataclass(frozen=True, repr=False)
class ClaimStatus(Redacted):
    purpose: int
    correlation: bytes
    _shown = ('purpose',)


@dataclass(frozen=True, repr=False)
class ClaimResult(Redacted):
    purpose: int
    outcome: str
    reason: str
    correlation: bytes
    _shown = ('purpose', 'outcome', 'reason')


def decode_claim_status(b: bytes) -> Optional[ClaimStatus]:
    if len(b) != 24 or b[:4] != b'OTP0' or b[4] or b[5] or b[6] not in (1, 2) or b[7] != 1:
        return None
    corr = bytes(b[8:24])
    return ClaimStatus(b[6], corr) if nonzero(corr) else None


def decode_claim_result(b: bytes) -> Optional[ClaimResult]:
    if len(b) != 28 or b[:4] != b'OTF0' or b[4] or b[5] or not zero(b, 9, 3):
        return None
    purpose, outcome, reason = b[6], b[7], b[8]
    if purpose not in (1, 2) or outcome not in CLAIM_OUTCOMES or reason not in DENY_REASONS:
        return None
    corr = bytes(b[12:28])
    if not nonzero(corr):
        return None
    if outcome == 2:
        if reason == 0:
            return None
    elif reason != 0 or (outcome == 1 and purpose != 1) or (outcome == 3 and purpose != 2):
        return None
    return ClaimResult(purpose, CLAIM_OUTCOMES[outcome], DENY_REASONS[reason], corr)


# ---------------------------------------------------------------- V0 semantics (CompanionSemantics.kt)

RADIO_STATES = ('unknown', 'unavailable', 'ready', 'degraded', 'fault')
GNSS_STATES = ('unknown', 'unavailable', 'searching', 'current', 'stale', 'fault')
POWER_STATES = ('unknown', 'external', 'normal', 'low', 'critical', 'fault')
SHARING_STATES = ('stopped', 'waiting_for_fix', 'active', 'deferred', 'fault')


def encode_snapshot_request() -> bytes:
    return b'OTX0' + bytes(4)


@dataclass(frozen=True)
class StatusSnapshot:
    revision: int
    radio: str
    gnss: str
    power: str
    position_sharing: str
    queued_actions: int
    pending_alert: int


def decode_status_snapshot(b: bytes) -> Optional[StatusSnapshot]:
    if len(b) != 32 or b[:4] != b'OTN0' or b[4] or b[5] or not zero(b, 24, 8):
        return None
    if b[6] >= len(RADIO_STATES) or b[7] >= len(GNSS_STATES) or b[8] >= len(POWER_STATES) or \
            b[9] >= len(SHARING_STATES):
        return None
    revision = u32(b, 12)
    if revision == 0:
        return None
    return StatusSnapshot(revision, RADIO_STATES[b[6]], GNSS_STATES[b[7]], POWER_STATES[b[8]],
                          SHARING_STATES[b[9]], u16(b, 10), u64(b, 16))


# ---------------------------------------------------------------- profile 5 payloads

class ConfigKind:
    NAME_REQUEST = 0x04
    NAME_RESPONSE = 0x86
    TIME_REQUEST = 0x05
    TIME_RESPONSE = 0x87
    REGION_REQUEST = 0x06
    REGION_RESPONSE = 0x88
    PROFILE_REQUEST = 0x08
    PROFILE_RESPONSE = 0x8a
    PARAMETERS_REQUEST = 0x09
    PARAMETERS_RESPONSE = 0x8b
    LOCATION_REQUEST = 0x0a
    LOCATION_RESPONSE = 0x8c
    GROUP_REQUEST = 0x0b
    GROUP_RESPONSE = 0x8f
    DIRECT_REQUEST = 0x0c
    DIRECT_RESPONSE = 0x90
    COMPAT_REQUEST = 0x0d
    COMPAT_RESPONSE = 0x91


# Device name (CompanionNamePayload.kt): OTNC v1
NAME_KINDS = {1: 'read', 2: 'write', 0x81: 'snapshot', 0x82: 'applied', 0x83: 'rejected', 0x84: 'uncertain'}


@dataclass(frozen=True)
class NamePayload:
    kind: int
    revision: int = 0
    name: str = ''
    reason: int = 0


def _name_text_valid(name: str, max_units: int, max_bytes: int) -> bool:
    return 1 <= len(name) <= max_units and not name.startswith(' ') and not name.endswith(' ') and \
        not any(ord(c) <= 31 or 127 <= ord(c) <= 159 for c in name) and \
        not any(0xd800 <= ord(c) <= 0xdfff for c in name) and len(name.encode('utf-8')) <= max_bytes


def _utf16_units(text: str) -> int:
    return len(text.encode('utf-16-le')) // 2


def _name_valid(p: NamePayload) -> bool:
    valid = _name_text_valid(p.name, 10 ** 6, 96) and _utf16_units(p.name) <= 32
    empty = p.name == ''
    no_reason = p.reason == 0
    return {
        1: no_reason and empty and p.revision == 0,
        2: no_reason and valid and p.revision != 0xffffffffffffffff,
        0x81: no_reason and ((empty and p.revision == 0) or (valid and p.revision > 0)),
        0x82: no_reason and valid and p.revision > 0,
        0x83: not no_reason and empty and p.revision == 0,
        0x84: p.reason == 4 and empty and p.revision == 0,
    }.get(p.kind, False) and 0 <= p.reason <= 5


def encode_name(p: NamePayload) -> Optional[bytes]:
    if not _name_valid(p):
        return None
    name = p.name.encode('utf-8')
    return b'OTNC' + bytes([1, p.kind, p.reason, len(name)]) + le(p.revision, 8) + name


def decode_name(b: bytes) -> Optional[NamePayload]:
    if not 16 <= len(b) <= 112 or b[:4] != b'OTNC' or b[4] != 1 or len(b) != 16 + b[7]:
        return None
    name = utf8(bytes(b[16:]))
    if name is None:
        return None
    p = NamePayload(b[5], u64(b, 8), name, b[6])
    return p if _name_valid(p) else None


# Display time (companion_configuration_codec.cpp, BleConfigurationSession.synchronizeTime): OTTC v1, 24 bytes.
# 1 ask -> 2 challenge; 3 local second of day with the challenge -> 4 result (code 0: set).
@dataclass(frozen=True)
class TimePayload:
    kind: int
    code: int = 0
    format: int = 0  # 1: 12-hour clock, 2: 24-hour clock
    challenge: int = 0
    local_second: int = 0


def _time_valid(t: TimePayload) -> bool:
    if not 0 <= t.code <= 8 or not 0 <= t.challenge < 2 ** 64:
        return False
    return {
        1: t.code == 0 and t.format == 0 and t.challenge == 0 and t.local_second == 0,
        2: t.code == 0 and t.format == 0 and t.challenge != 0 and t.local_second == 0,
        3: t.code == 0 and t.format in (1, 2) and t.challenge != 0 and 0 <= t.local_second < 86400,
        4: t.format == 0 and t.local_second == 0 and (t.code != 0 or t.challenge != 0),
    }.get(t.kind, False)


def encode_time(t: TimePayload) -> Optional[bytes]:
    if not _time_valid(t):
        return None
    return b'OTTC' + bytes([1, t.kind, t.code, t.format]) + le(t.challenge, 8) + le(t.local_second, 4) + bytes(4)


def decode_time(b: bytes) -> Optional[TimePayload]:
    if len(b) != 24 or b[:4] != b'OTTC' or b[4] != 1 or any(b[20:]):
        return None
    t = TimePayload(b[5], b[6], b[7], u64(b, 8), int.from_bytes(b[16:20], 'little'))
    return t if _time_valid(t) else None


# Radio region selection (companion_configuration_codec.cpp, CompanionConfigurationCodec.kt): OTRC v1, 24 bytes.
# The catalog is companion_region_catalog.hpp; V1 is US915 only (D-309).
REGION_CATALOG = {1: 'US915', 2: 'EU868', 3: 'AU915', 4: 'EU433', 5: 'CN470', 6: 'AS923-1', 7: 'AS923-2',
                  8: 'AS923-3', 9: 'AS923-4', 10: 'KR920', 11: 'IN865', 12: 'RU864'}
REGION_REASONS = {1: 'unsupported region', 2: 'changed since it was read (read it again)', 3: 'could not save',
                  4: 'revision exhausted', 5: 'save not confirmed (restart the board and read it again)'}


@dataclass(frozen=True)
class RegionPayload:
    kind: int
    status: int = 0
    revision: int = 0
    selection_id: int = 0

    @property
    def label(self) -> Optional[str]:
        return REGION_CATALOG.get(self.selection_id)


def _region_valid(p: RegionPayload) -> bool:
    return {
        1: p.status == 0 and p.revision == 0 and p.selection_id == 0,
        2: p.status == 0 and p.selection_id != 0,
        0x81: p.status == 0 and ((p.revision == 0 and p.selection_id == 0) or (p.revision != 0 and p.selection_id != 0)),
        0x82: p.status == 0 and p.revision != 0 and p.selection_id != 0,
        0x83: 1 <= p.status <= 4 and p.revision == 0 and p.selection_id == 0,
        0x84: p.status == 5 and p.revision == 0 and p.selection_id == 0,
    }.get(p.kind, False) and 0 <= p.revision < 2 ** 64 and 0 <= p.selection_id < 2 ** 16


def encode_region(p: RegionPayload) -> Optional[bytes]:
    if not _region_valid(p):
        return None
    return b'OTRC' + bytes([1, p.kind, p.status, 0]) + le(p.revision, 8) + le(p.selection_id, 2) + bytes(6)


def decode_region(b: bytes) -> Optional[RegionPayload]:
    if len(b) != 24 or b[:4] != b'OTRC' or b[4] != 1 or b[7] or any(b[18:]):
        return None
    p = RegionPayload(b[5], b[6], u64(b, 8), u16(b, 16))
    return p if _region_valid(p) else None


def region_id(code: str) -> Optional[int]:
    return next((k for k, v in REGION_CATALOG.items() if v.lower() == code.strip().lower()), None)


# Public profile (CompanionPublicProfile.kt): OTPC v1
@dataclass(frozen=True)
class PublicProfile:
    kind: int
    reason: int = 0
    revision: int = 0
    name: str = ''
    visible: bool = False


def _profile_name_valid(name: str) -> bool:
    return 1 <= _utf16_units(name) <= 40 and _name_text_valid(name, 10 ** 6, 96)


def _profile_valid(p: PublicProfile) -> bool:
    if not 0 <= p.reason <= 5:
        return False
    empty, named = p.name == '', _profile_name_valid(p.name)
    return {
        1: p.reason == 0 and empty and p.revision == 0 and not p.visible,
        2: p.reason == 0 and named and p.revision != 0xffffffffffffffff,
        0x81: p.reason == 0 and ((empty and p.revision == 0 and p.visible) or (named and p.revision > 0)),
        0x82: p.reason == 0 and named and p.revision > 0,
        0x83: p.reason != 0 and empty and p.revision == 0 and not p.visible,
        0x84: p.reason == 4 and empty and p.revision == 0 and not p.visible,
    }.get(p.kind, False)


def encode_public_profile(p: PublicProfile) -> Optional[bytes]:
    if not _profile_valid(p):
        return None
    name = p.name.encode('utf-8')
    return b'OTPC' + bytes([1, p.kind, p.reason, len(name)]) + le(p.revision, 8) + \
        bytes([1 if p.visible else 0, 0, 0, 0]) + name


def decode_public_profile(b: bytes) -> Optional[PublicProfile]:
    if not 20 <= len(b) <= 116 or b[:4] != b'OTPC' or b[4] != 1 or b[7] != len(b) - 20 or b[16] > 1 or \
            not zero(b, 17, 3):
        return None
    name = utf8(bytes(b[20:]))
    if name is None:
        return None
    p = PublicProfile(b[5], b[6], u64(b, 8), name, b[16] == 1)
    return p if _profile_valid(p) else None


# Version check (CompanionCompatibility.kt): OTCV v1
APP_STEP = 1
OLDEST_DEVICE_STEP = 1
# Feature bits this tool uses (docs/protocol/COMPATIBILITY.md). A feature is used only when both sides name it.
FEATURE_END_PROGRESS = 1 << 15
FEATURE_GROUP_COMING = 1 << 16
FEATURE_GROUP_ADMIN = 1 << 17
FEATURE_CODE_PROOF = 1 << 20
# Bits 0..15, and the three above. Not named, so the board keeps its older ways with this tool: groups nearby (18)
# and private texts with a server (21), which no normal build has, location after End chat (19), urgent text (22).
FEATURES_ALL = ((1 << 16) - 1) | FEATURE_GROUP_COMING | FEATURE_GROUP_ADMIN | FEATURE_CODE_PROOF


def encode_compat_request(step: int = APP_STEP, oldest: int = OLDEST_DEVICE_STEP,
                          features: int = FEATURES_ALL) -> bytes:
    return b'OTCV' + bytes([1, 0, 0, 0]) + le(step, 2) + le(oldest, 2) + le(features, 8)


@dataclass(frozen=True)
class CompatReply:
    status: str
    device_step: int
    oldest_app_step: int
    device_features: int


def decode_compat_reply(b: bytes) -> Optional[CompatReply]:
    # Bytes 5-7 are ignored: a later board may use them (docs/protocol/COMPATIBILITY.md).
    if not 21 <= len(b) <= 128 or b[:4] != b'OTCV' or b[4] != 1:
        return None
    statuses = {0: 'ok', 1: 'app_update_needed', 2: 'device_update_needed'}
    if b[8] not in statuses:
        return None
    return CompatReply(statuses[b[8]], u16(b, 9), u16(b, 11), u64(b, 13))


# Device parameters (CompanionDeviceParameterPages.kt + CompanionDeviceParametersCodec.kt)
PARAMETERS_RECORD_BYTES = 212
PARAMETERS_FIRST_PAGE_BYTES = 120


def encode_parameters_request(first_exchange: int = 0) -> bytes:
    if first_exchange:
        return b'OTDQ' + bytes([1, 1, 0, 0]) + le(first_exchange, 4)
    return b'OTDQ' + bytes([1, 0, 0, 0])


def parameters_page(b: bytes, page: int) -> Optional[bytes]:
    size = PARAMETERS_FIRST_PAGE_BYTES if page == 0 else PARAMETERS_RECORD_BYTES - PARAMETERS_FIRST_PAGE_BYTES
    if len(b) != 8 + size or b[:4] != b'OTDR' or b[4] != 1 or b[5] != page or b[6] or b[7]:
        return None
    return bytes(b[8:])


@dataclass(frozen=True)
class DeviceParameters:
    sequence: int
    battery_mv: Optional[int]
    battery_percent: Optional[int]
    power_source: Optional[str]
    gnss_state: Optional[str]
    gnss_satellites: Optional[int]
    firmware_version: Optional[str]
    firmware_generation: Optional[int]
    uptime_ms: int


_PARAM_OFFSETS = (32, 40, 48, 60, 96, 104, 112, 120, 132, 140, 148, 164, PARAMETERS_RECORD_BYTES)
_PARAM_RESERVED = (5, 28, 29, 30, 31, 39, 45, 46, 47, 111, 117, 118, 119, 173, 174, 175)
POWER_SOURCES = ('unknown', 'battery_only', 'external', 'charging', 'fault')
PARAM_GNSS_STATES = ('unknown', 'unavailable', 'searching', 'fix', 'stale', 'invalid')


def decode_device_parameters(b: bytes) -> Optional[DeviceParameters]:
    if len(b) != PARAMETERS_RECORD_BYTES or b[:4] != b'OTDP' or b[4] != 1 or u16(b, 6) != PARAMETERS_RECORD_BYTES:
        return None
    if any(b[i] for i in _PARAM_RESERVED):
        return None
    sequence, age, uptime, mask = u32(b, 8), u32(b, 12), u64(b, 16), u32(b, 24)
    if sequence == 0 or mask > 0xfff or uptime > (1 << 64) - 1 - age:
        return None

    def present(bit: int) -> bool:
        return bool(mask & (1 << bit))

    for bit in range(12):
        start = _PARAM_OFFSETS[bit]
        if present(bit):
            if u32(b, start) > uptime:
                return None
        elif not zero(b, start, _PARAM_OFFSETS[bit + 1] - start):
            return None
    mv, pct = u16(b, 36), b[38]
    if present(0) and (not 2800 <= mv <= 4400 or pct > 100):
        return None
    if b[44] >= len(POWER_SOURCES) or b[108] >= len(PARAM_GNSS_STATES) or b[116] > 8:
        return None
    count, known = b[109], b[110]
    if known > 1 or count > 99 or (known == 0 and count != 0):
        return None
    version = generation = None
    if present(11):
        generation, length, partition = u32(b, 168), b[172], u32(b, 176)
        if generation >= 1_000_000_000 or not 1 <= length <= 32:
            return None
        if partition != 0 and (not 0x10000 <= partition <= 0xff0000 or partition % 0x10000):
            return None
        token = bytes(b[180:180 + length])
        if not all(chr(c).isascii() and (chr(c).isalnum() or chr(c) in '._-+') for c in token) or \
                not zero(b, 180 + length, PARAMETERS_RECORD_BYTES - 180 - length):
            return None
        version = token.decode('ascii')
    return DeviceParameters(
        sequence,
        mv if present(0) else None, pct if present(0) else None,
        POWER_SOURCES[b[44]] if present(1) else None,
        PARAM_GNSS_STATES[b[108]] if present(5) else None,
        count if present(5) and known == 1 else None,
        version, generation, uptime)


# ---------------------------------------------------------------- Device ID (MeshTrailDeviceId.kt)

_CROCKFORD = '0123456789ABCDEFGHJKMNPQRSTVWXYZ'


def device_id(key: bytes) -> Optional[str]:
    """The Device ID a person sees for a board: 16 Crockford base32 characters in groups of four."""
    if len(key) != 32 or not nonzero(key):
        return None
    digest = hashlib.sha256(b'MeshTrail device ID v1' + key).digest()[:10]
    bits = int.from_bytes(digest, 'big')
    chars = ''.join(_CROCKFORD[(bits >> (75 - 5 * i)) & 31] for i in range(16))
    return ' '.join(chars[i:i + 4] for i in range(0, 16, 4))
