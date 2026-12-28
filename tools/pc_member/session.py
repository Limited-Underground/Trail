"""The phone side of one MeshTrail board connection, as the app runs it (BleCompanionRuntime.kt).

Order after the GATT link opens (bonded, encrypted):
  1. read Protocol Info: the OTB0 authorization record with the device's provisional session nonce;
  2. claim: AUTHORIZATION_CLAIM_START (kind 3, exchange 1, purpose authorize) -> STATUS pending -> RESULT accepted.
     No button: holding the owner bond is the proof. The claim runs on every connection;
  3. read Protocol Info again: the 16-byte configuration info, profile 5;
  4. initial snapshot request (exchange 1, profile 5 frame), then the version check;
  5. one request at a time, matched by session nonce and exchange id; the app polls, the board does not push.

The link is anything with open/read_info/write/close (transport.BleLink, or a fake board in the host tests).
"""
from __future__ import annotations

import asyncio
import time
from dataclasses import dataclass
from typing import Callable, Optional

from . import codec
from .codec import ConfigKind, FrameKind, Fragment

CLAIM_TIMEOUT_S = 30.0
REQUEST_TIMEOUT_S = 6.0
NEGOTIATION_TIMEOUT_S = 15.0
QUIET_BEFORE_CLOSE_S = 1.0  # let the board finish sending before the link goes (I-462)
QUIET_LIMIT_S = 4.0
RECONNECT_DELAYS_S = (1.0, 2.0, 4.0)
RECONNECT_PERIOD_S = 15.0
# How the board refuses a write (ATT error): it lacks the command, or it is busy and took nothing.
ATT_NOT_SUPPORTED, ATT_BUSY = 0x06, 0x11
BUSY_TRIES = 10
BUSY_WAIT_S = 0.5
UPDATE_BOARD = 'Update your device: its firmware is too old for this tool. Groups, chats and location are off until then.'
UPDATE_TOOL = 'Update this tool: the device needs a newer one. Groups, chats and location are off until then.'

# Profile 5 request kind -> the reply kind the app accepts for it.
REPLY_KINDS = {
    FrameKind.SNAPSHOT_REQUEST: FrameKind.SNAPSHOT,
    FrameKind.ACTION_REQUEST: FrameKind.ACTION_RESULT,
    ConfigKind.NAME_REQUEST: ConfigKind.NAME_RESPONSE,
    ConfigKind.REGION_REQUEST: ConfigKind.REGION_RESPONSE,
    ConfigKind.TIME_REQUEST: ConfigKind.TIME_RESPONSE,
    ConfigKind.PROFILE_REQUEST: ConfigKind.PROFILE_RESPONSE,
    ConfigKind.PARAMETERS_REQUEST: ConfigKind.PARAMETERS_RESPONSE,
    ConfigKind.LOCATION_REQUEST: ConfigKind.LOCATION_RESPONSE,
    ConfigKind.GROUP_REQUEST: ConfigKind.GROUP_RESPONSE,
    ConfigKind.DIRECT_REQUEST: ConfigKind.DIRECT_RESPONSE,
    ConfigKind.COMPAT_REQUEST: ConfigKind.COMPAT_RESPONSE,
}

# Not asked for while the version check says one side needs an update.
NEEDS_VERSION = (ConfigKind.LOCATION_REQUEST, ConfigKind.GROUP_REQUEST, ConfigKind.DIRECT_REQUEST)


class SessionError(Exception):
    pass


class ClaimDenied(SessionError):
    pass


class UpdateNeeded(SessionError):
    """The version check says one side is too old (D-352). Status, names, region and time still work."""


class NotSupported(SessionError):
    """The board does not have this command (ATT 0x06). The link goes on."""


class WriteRefused(Exception):
    """From the link: the board refused a write with this ATT error code."""

    def __init__(self, code: int):
        super().__init__(f'ATT error 0x{code:02x}')
        self.code = code


@dataclass
class Status:
    name: Optional[str] = None
    public_name: Optional[str] = None
    public_visible: Optional[bool] = None
    radio: Optional[str] = None
    gnss: Optional[str] = None
    gnss_satellites: Optional[int] = None
    power: Optional[str] = None
    power_source: Optional[str] = None
    battery_percent: Optional[int] = None
    battery_mv: Optional[int] = None
    location_sharing: Optional[str] = None
    firmware_version: Optional[str] = None
    device_step: Optional[int] = None
    compatibility: Optional[str] = None


class MemberSession:
    def __init__(self, link_factory: Callable[[Callable[[bytes], None], Callable[[], None]], object], log,
                 auto_reconnect: bool = True):
        self._link_factory = link_factory
        self._log = log
        self._link = None
        self._auto_reconnect = auto_reconnect
        self._closing = False
        self._nonce = 0
        self._next_exchange = 1
        self._claim_queue: Optional[asyncio.Queue] = None
        self._pending: dict[int, tuple[int, asyncio.Future]] = {}
        self._lock = asyncio.Lock()
        self._reconnect_task: Optional[asyncio.Task] = None
        self._ready = asyncio.Event()
        self.auth_info: Optional[codec.AuthorizationInfo] = None
        self.config_info: Optional[codec.ConfigurationInfo] = None
        self.compat: Optional[codec.CompatReply] = None
        self.connections = 0
        self.on_ready: list[Callable[[], None]] = []
        self.sync_time_on_ready = True
        self._last_frame_at = 0.0

    # ---------------------------------------------------------------- version check

    @property
    def update_needed(self) -> Optional[str]:
        """What the person must update, in words; None when both sides can talk."""
        c = self.compat
        if c is None:
            return None
        if c.status == 'app_update_needed' or codec.APP_STEP < c.oldest_app_step:
            return UPDATE_TOOL
        if c.status == 'device_update_needed' or c.device_step < codec.OLDEST_DEVICE_STEP:
            return UPDATE_BOARD
        return None

    def has(self, feature: int) -> bool:
        """Both sides have this feature (codec.FEATURE_*)."""
        return self.compat is not None and bool(self.compat.device_features & codec.FEATURES_ALL & feature)

    # ---------------------------------------------------------------- connection

    @property
    def ready(self) -> bool:
        return self._ready.is_set()

    async def connect(self) -> None:
        """Open the link and run the app's negotiation; raises SessionError on failure."""
        self._closing = False
        self._ready.clear()
        link = self._link_factory(self._on_frame, self._on_disconnect)
        self._link = link
        self._pending.clear()
        self._claim_queue = asyncio.Queue()
        self._log.write('link_open')
        try:
            await link.open()
            self._log.write('link_up')
            await asyncio.wait_for(self._negotiate(link), CLAIM_TIMEOUT_S + 3 * NEGOTIATION_TIMEOUT_S)
        except BaseException as error:
            self._log.write('connect_failed', error=type(error).__name__, detail=str(error)[:200])
            await self._drop_link()
            raise
        self.connections += 1
        self._ready.set()
        self._log.write('ready', connection=self.connections, device_step=self.auth_info.device_step,
                        compatibility=self.compat.status if self.compat else None)
        for callback in list(self.on_ready):
            callback()
        if self.sync_time_on_ready:
            try:
                await self.sync_time()
            except (SessionError, asyncio.TimeoutError) as error:
                self._log.write('time_sync_failed', error=str(error)[:120])

    async def _negotiate(self, link) -> None:
        info = codec.decode_authorization_info(await link.read_info())
        if info is None:
            raise SessionError('Protocol Info is not the authorization record (board not running MeshTrail V1?)')
        self.auth_info = info
        self._nonce = info.provisional_session_nonce
        self._log.write('protocol_info', record='authorization', device_step=info.device_step,
                        oldest_app_step=info.oldest_app_step)
        start = codec.encode_fragment(Fragment(FrameKind.AUTHORIZATION_CLAIM_START, self._nonce, 1,
                                               codec.encode_claim_start(codec.ClaimPurpose.AUTHORIZE)))
        self._log.write('claim_start', exchange=1)
        await link.write(start)
        pending_seen = False
        deadline = asyncio.get_running_loop().time() + CLAIM_TIMEOUT_S
        while True:
            remaining = deadline - asyncio.get_running_loop().time()
            if remaining <= 0:
                raise SessionError('no claim result within 30 s')
            frame = await asyncio.wait_for(self._claim_queue.get(), remaining)
            if frame.session_nonce != self._nonce or frame.exchange_id != 1:
                raise SessionError('claim reply for another session or exchange')
            if frame.kind == FrameKind.AUTHORIZATION_CLAIM_STATUS and not pending_seen:
                status = codec.decode_claim_status(frame.payload)
                if status is None or status.purpose != codec.ClaimPurpose.AUTHORIZE:
                    raise SessionError('malformed claim status')
                correlation = status.correlation
                pending_seen = True
                deadline = asyncio.get_running_loop().time() + CLAIM_TIMEOUT_S
                self._log.write('claim_pending')
                continue
            if frame.kind == FrameKind.AUTHORIZATION_CLAIM_RESULT and pending_seen:
                result = codec.decode_claim_result(frame.payload)
                if result is None or result.purpose != codec.ClaimPurpose.AUTHORIZE or \
                        result.correlation != correlation:
                    raise SessionError('malformed claim result')
                self._log.write('claim_result', outcome=result.outcome, reason=result.reason)
                if result.outcome != 'accepted':
                    raise ClaimDenied(f'board refused this PC: {result.outcome} ({result.reason})')
                break
            raise SessionError('claim reply out of order')
        self._claim_queue = None
        config = codec.decode_configuration_info(await link.read_info())
        if config is None:
            raise SessionError('after the claim, Protocol Info is not configuration profile 5')
        self.config_info = config
        self._log.write('protocol_info', record='configuration', profile=config.minor)
        # The app's initial snapshot reuses exchange 1 (firstRequestId); later requests count up from 2.
        snapshot = await self._exchange(FrameKind.SNAPSHOT_REQUEST, codec.encode_snapshot_request(), 1,
                                        NEGOTIATION_TIMEOUT_S)
        self._next_exchange = 2
        self.last_snapshot = codec.decode_status_snapshot(snapshot)
        if self.last_snapshot is None:
            raise SessionError('malformed initial snapshot')
        reply = await self._exchange(ConfigKind.COMPAT_REQUEST, codec.encode_compat_request(),
                                     self._allocate(), NEGOTIATION_TIMEOUT_S)
        self.compat = codec.decode_compat_reply(reply)
        if self.compat is None:
            raise SessionError('malformed version check reply')
        self._log.write('version_check', status=self.compat.status, device_step=self.compat.device_step,
                        oldest_app_step=self.compat.oldest_app_step,
                        features=f'0x{self.compat.device_features:x}')
        if self.update_needed:
            self._log.write('update_needed', text=self.update_needed)

    def _allocate(self) -> int:
        exchange = self._next_exchange
        if not 1 <= exchange <= 0xfffffffe:
            raise SessionError('exchange ids used up; reconnect')
        self._next_exchange += 1
        return exchange

    async def close(self) -> None:
        self._closing = True
        if self._reconnect_task is not None:
            self._reconnect_task.cancel()
        if self._ready.is_set():
            await self._wait_quiet()
        await self._drop_link()
        self._log.write('closed')

    async def _drop_link(self) -> None:
        self._ready.clear()
        link, self._link = self._link, None
        for _, future in self._pending.values():
            if not future.done():
                future.set_exception(SessionError('link closed'))
        self._pending.clear()
        if link is not None:
            await link.close()

    def _on_disconnect(self) -> None:
        was_ready = self._ready.is_set()
        self._ready.clear()
        for _, future in self._pending.values():
            if not future.done():
                future.set_exception(SessionError('board disconnected'))
        self._pending.clear()
        self._log.write('disconnected')
        if was_ready and self._auto_reconnect and not self._closing and \
                (self._reconnect_task is None or self._reconnect_task.done()):
            self._reconnect_task = asyncio.get_running_loop().create_task(self._reconnect())

    async def _reconnect(self) -> None:
        """As the app: three quick retries (1, 2, 4 s), then every 15 s until the board is back."""
        attempt = 0
        while not self._closing:
            delay = RECONNECT_DELAYS_S[attempt] if attempt < len(RECONNECT_DELAYS_S) else RECONNECT_PERIOD_S
            attempt += 1
            await asyncio.sleep(delay)
            old = self._link
            self._link = None
            if old is not None:
                await old.close()
            try:
                self._log.write('reconnect_try', attempt=attempt)
                await self.connect()
                return
            except ClaimDenied as error:
                self._log.write('reconnect_stopped', reason=str(error))
                return
            except (SessionError, OSError, asyncio.TimeoutError, Exception) as error:  # noqa: BLE001 - keep trying
                self._log.write('reconnect_failed', attempt=attempt, error=type(error).__name__)

    async def wait_ready(self, timeout: Optional[float] = None) -> None:
        await asyncio.wait_for(self._ready.wait(), timeout)

    # ---------------------------------------------------------------- frames

    async def _wait_quiet(self) -> None:
        """Close only once the board has sent nothing for a moment, so no indication is cut off mid-flight."""
        loop = asyncio.get_running_loop()
        deadline = loop.time() + QUIET_LIMIT_S
        while loop.time() < deadline:
            async with self._lock:
                idle = loop.time() - self._last_frame_at
            if idle >= QUIET_BEFORE_CLOSE_S and not self._pending:
                return
            await asyncio.sleep(max(0.05, QUIET_BEFORE_CLOSE_S - idle))

    def _on_frame(self, data: bytes) -> None:
        self._last_frame_at = asyncio.get_running_loop().time()
        frame = codec.decode_fragment(data)
        if frame is None:
            self._log.write('frame_malformed', bytes=len(data))
            return
        self._log.write('frame_in', kind=f'0x{frame.kind:02x}', profile=frame.minor, exchange=frame.exchange_id,
                        length=len(frame.payload))
        if self._claim_queue is not None and frame.minor == 0:
            self._claim_queue.put_nowait(frame)
            return
        entry = self._pending.get(frame.exchange_id)
        if entry is None or frame.session_nonce != self._nonce or \
                self.config_info is None or frame.minor != self.config_info.minor:
            self._log.write('frame_unmatched', kind=f'0x{frame.kind:02x}', exchange=frame.exchange_id)
            return
        expected_kind, future = entry
        if frame.kind == ConfigKind.COMPAT_RESPONSE and expected_kind != ConfigKind.COMPAT_RESPONSE:
            # D-352: a board that no longer serves this app answers any command with the version check's reply.
            reply = codec.decode_compat_reply(frame.payload)
            if reply is not None and reply.status == 'app_update_needed' and not future.done():
                self.compat = reply
                future.set_exception(UpdateNeeded(UPDATE_TOOL))
                del self._pending[frame.exchange_id]
            return
        if frame.kind != expected_kind:
            self._log.write('frame_unmatched', kind=f'0x{frame.kind:02x}', exchange=frame.exchange_id)
            return
        del self._pending[frame.exchange_id]
        if not future.done():
            future.set_result(frame.payload)

    async def _exchange(self, kind: int, payload: bytes, exchange: int, timeout: float) -> bytes:
        link = self._link
        if link is None:
            raise SessionError('not connected')
        frame = codec.encode_fragment(Fragment(kind, self._nonce, exchange, payload, minor=self.config_info.minor))
        if frame is None:
            raise SessionError('request does not encode')
        future = asyncio.get_running_loop().create_future()
        self._pending[exchange] = (REPLY_KINDS[kind], future)
        self._log.write('frame_out', kind=f'0x{kind:02x}', profile=self.config_info.minor, exchange=exchange,
                        length=len(payload))
        try:
            await self._write(link, frame, kind)
            return await asyncio.wait_for(future, timeout)
        except asyncio.TimeoutError:
            raise SessionError(f'no reply to kind 0x{kind:02x} within {timeout:.0f} s') from None
        finally:
            self._pending.pop(exchange, None)

    async def _write(self, link, frame: bytes, kind: int) -> None:
        """A busy board took nothing, so the same frame goes again; one that lacks the command keeps the link."""
        for tries_left in range(BUSY_TRIES - 1, -1, -1):
            try:
                await link.write(frame)
                return
            except WriteRefused as refused:
                if refused.code == ATT_NOT_SUPPORTED:
                    self._log.write('not_supported', kind=f'0x{kind:02x}')
                    raise NotSupported('your device does not have this yet: it needs newer firmware') from None
                if refused.code != ATT_BUSY:
                    raise SessionError(f'the board refused the request ({refused})') from None
                if not tries_left:
                    raise SessionError('the board is busy; try again in a moment') from None
                await asyncio.sleep(BUSY_WAIT_S)

    async def request(self, kind: int, payload: bytes, timeout: float = REQUEST_TIMEOUT_S) -> bytes:
        """One profile 5 request and its reply payload. Serialized: the board takes one at a time."""
        if payload is None:
            raise SessionError('request does not encode (a value is out of range)')
        async with self._lock:
            if not self._ready.is_set():
                raise SessionError('board not ready')
            if kind in NEEDS_VERSION and self.update_needed:
                raise UpdateNeeded(self.update_needed)
            return await self._exchange(kind, payload, self._allocate(), timeout)

    # ---------------------------------------------------------------- status

    async def snapshot(self) -> codec.StatusSnapshot:
        reply = codec.decode_status_snapshot(await self.request(FrameKind.SNAPSHOT_REQUEST,
                                                                codec.encode_snapshot_request()))
        if reply is None:
            raise SessionError('malformed status snapshot')
        return reply

    async def device_name(self) -> Optional[str]:
        reply = codec.decode_name(await self.request(ConfigKind.NAME_REQUEST,
                                                     codec.encode_name(codec.NamePayload(1))))
        if reply is None or reply.kind != 0x81:
            raise SessionError('malformed name reply')
        return reply.name or None

    async def sync_time(self) -> bool:
        """The app's display clock: ask, answer the challenge with this PC's local time of day (24-hour)."""
        first = codec.decode_time(await self.request(ConfigKind.TIME_REQUEST, codec.encode_time(codec.TimePayload(1))))
        if first is None or first.kind != 2:
            raise SessionError('malformed time reply')
        now = time.localtime()
        second = now.tm_hour * 3600 + now.tm_min * 60 + now.tm_sec
        result = codec.decode_time(await self.request(ConfigKind.TIME_REQUEST, codec.encode_time(
            codec.TimePayload(3, 0, 2, first.challenge, second))))
        if result is None or result.kind != 4 or (result.code == 0 and result.challenge != first.challenge):
            raise SessionError('malformed time reply')
        self._log.write('time_sync', result='set' if result.code == 0 else f'refused {result.code}')
        return result.code == 0

    async def set_device_name(self, name: str) -> codec.NamePayload:
        """The app's "Your name": read the revision, then write with it."""
        current = codec.decode_name(await self.request(ConfigKind.NAME_REQUEST, codec.encode_name(codec.NamePayload(1))))
        if current is None or current.kind != 0x81:
            raise SessionError('malformed name reply')
        request = codec.encode_name(codec.NamePayload(2, current.revision, name))
        if request is None:
            raise SessionError('a name is 1 to 32 characters')
        reply = codec.decode_name(await self.request(ConfigKind.NAME_REQUEST, request))
        if reply is None:
            raise SessionError('malformed name reply')
        self._log.write('device_name', result=f'0x{reply.kind:02x}', reason=reply.reason)
        return reply

    async def region(self) -> codec.RegionPayload:
        """The saved radio region (selection 0: none saved, and the board holds its transmitter)."""
        reply = codec.decode_region(await self.request(ConfigKind.REGION_REQUEST,
                                                       codec.encode_region(codec.RegionPayload(1))))
        if reply is None or reply.kind != 0x81:
            raise SessionError('malformed region reply')
        return reply

    async def set_region(self, selection_id: int) -> codec.RegionPayload:
        """As the app does at setup: read the revision, then select with it."""
        if selection_id not in codec.REGION_CATALOG:
            raise SessionError('unknown region')
        current = await self.region()
        if current.revision == 2 ** 64 - 1:
            raise SessionError('region: revision exhausted')
        reply = codec.decode_region(await self.request(
            ConfigKind.REGION_REQUEST, codec.encode_region(codec.RegionPayload(2, 0, current.revision, selection_id))))
        if reply is None:
            raise SessionError('malformed region reply')
        self._log.write('region_set', result=f'0x{reply.kind:02x}', status=reply.status,
                        region=codec.REGION_CATALOG.get(reply.selection_id))
        return reply

    async def public_profile(self) -> codec.PublicProfile:
        reply = codec.decode_public_profile(await self.request(ConfigKind.PROFILE_REQUEST,
                                                               codec.encode_public_profile(codec.PublicProfile(1))))
        if reply is None:
            raise SessionError('malformed public profile reply')
        return reply

    async def set_public_name(self, name: str, visible: bool = True) -> codec.PublicProfile:
        current = await self.public_profile()
        request = codec.encode_public_profile(codec.PublicProfile(2, 0, current.revision, name, visible))
        reply = codec.decode_public_profile(await self.request(ConfigKind.PROFILE_REQUEST, request))
        if reply is None:
            raise SessionError('malformed public profile reply')
        self._log.write('public_name', result=f'0x{reply.kind:02x}', reason=reply.reason)
        return reply

    async def device_parameters(self) -> Optional[codec.DeviceParameters]:
        """Two pages of one OTDP snapshot; None when the board does not offer them."""
        async with self._lock:
            if not self._ready.is_set():
                raise SessionError('board not ready')
            first_exchange = self._allocate()
            first = codec.parameters_page(
                await self._exchange(ConfigKind.PARAMETERS_REQUEST, codec.encode_parameters_request(),
                                     first_exchange, REQUEST_TIMEOUT_S), 0)
            if first is None:
                return None
            second = codec.parameters_page(
                await self._exchange(ConfigKind.PARAMETERS_REQUEST, codec.encode_parameters_request(first_exchange),
                                     self._allocate(), REQUEST_TIMEOUT_S), 1)
        if second is None:
            return None
        return codec.decode_device_parameters(first + second)

    async def status(self) -> Status:
        out = Status()
        snap = await self.snapshot()
        out.radio, out.gnss, out.power, out.location_sharing = snap.radio, snap.gnss, snap.power, snap.position_sharing  # noqa: E501
        try:
            out.name = await self.device_name()
        except SessionError as error:
            self._log.write('status_part_failed', part='name', error=str(error))
        try:
            profile = await self.public_profile()
            out.public_name, out.public_visible = profile.name or None, profile.visible
        except SessionError as error:
            self._log.write('status_part_failed', part='public_profile', error=str(error))
        try:
            params = await self.device_parameters()
        except SessionError as error:
            params = None
            self._log.write('status_part_failed', part='device_parameters', error=str(error))
        if params is not None:
            out.battery_percent, out.battery_mv = params.battery_percent, params.battery_mv
            out.power_source, out.firmware_version = params.power_source, params.firmware_version
            out.gnss_satellites = params.gnss_satellites
        out.device_step = self.auth_info.device_step if self.auth_info else None
        out.compatibility = self.compat.status if self.compat else None
        self._log.write('status', **{k: v for k, v in vars(out).items()})
        return out
