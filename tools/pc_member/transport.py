"""BLE transport for the PC member tool: Windows (bleak + WinRT), the phone app's GATT path.

Imported lazily by the CLI so the codecs and session logic stay testable without Bluetooth packages.
Nothing here stores keys: the Windows bond is held by Windows, the board's keys stay on the board.
"""
from __future__ import annotations

import asyncio
import threading
from dataclasses import dataclass
from typing import Awaitable, Callable, Optional

SERVICE_UUID = '5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d0'
PAIRABLE_MARKER_UUID = '5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d1'
PROTOCOL_INFO_UUID = '5e0f2a01-7c6b-4ea3-a210-0c4f1f43b7d0'
COMMAND_UUID = '5e0f2a02-7c6b-4ea3-a210-0c4f1f43b7d0'
STREAM_UUID = '5e0f2a03-7c6b-4ea3-a210-0c4f1f43b7d0'
SETUP_CODE_ALPHABET = set('23456789ABCDEFGHJKLMNPQRSTUVWXYZ')
MINIMUM_ATT_MTU = 151


def describe(error: BaseException, step: str, dropped: bool) -> str:
    """One line for the bench: the step, whether the board dropped the link, and the error's type and text."""
    text = str(error).strip()
    kind = type(error).__name__
    detail = f'{kind}: {text}' if text else kind
    if dropped:
        return f'the board dropped the link during {step} ({detail})'
    return f'{step} failed ({detail})'


class TransportError(Exception):
    pass


@dataclass(frozen=True)
class Advert:
    address: str
    pairable: bool          # advertises the D1 marker: an unowned board in its 60 s window
    setup_code: Optional[str]  # the 6-character name an unowned board shows while pairable
    rssi: Optional[int]


def _uuid(u: str) -> str:
    return u.lower()


async def scan(seconds: float = 10.0) -> list[Advert]:
    """Boards advertising the MeshTrail service (owned) or the pairable marker (unowned, window open)."""
    from bleak import BleakScanner
    found = await BleakScanner.discover(timeout=seconds, return_adv=True)
    adverts = []
    for address, (_device, adv) in found.items():
        uuids = {_uuid(u) for u in adv.service_uuids or ()}
        pairable = PAIRABLE_MARKER_UUID in uuids and SERVICE_UUID not in uuids
        owned = SERVICE_UUID in uuids and PAIRABLE_MARKER_UUID not in uuids
        if not (pairable or owned):
            continue
        name = adv.local_name
        code = name if pairable and name and len(name) == 6 and set(name) <= SETUP_CODE_ALPHABET else None
        adverts.append(Advert(address, pairable, code, adv.rssi))
    return adverts


def _address_int(address: str) -> int:
    return int(address.replace(':', '').replace('-', ''), 16)


async def is_paired(address: str) -> bool:
    from winrt.windows.devices.bluetooth import BluetoothLEDevice
    device = await BluetoothLEDevice.from_bluetooth_address_async(_address_int(address))
    if device is None:
        return False
    try:
        return bool(device.device_information.pairing.is_paired)
    finally:
        device.close()


async def link_state(address: str) -> dict:
    """What Windows thinks of the board before a connect (for the log): paired, and connected at the OS level.
    A board Windows no longer has a bond for, or one Windows still holds a link to, explains a failing connect."""
    try:
        from winrt.windows.devices.bluetooth import BluetoothConnectionStatus, BluetoothLEDevice
        device = await BluetoothLEDevice.from_bluetooth_address_async(_address_int(address))
    except Exception as error:  # noqa: BLE001 - diagnostics only
        return {'windows_state': type(error).__name__}
    if device is None:
        return {'windows_state': 'unknown device'}
    try:
        return {'windows_paired': bool(device.device_information.pairing.is_paired),
                'windows_connected': device.connection_status == BluetoothConnectionStatus.CONNECTED}
    finally:
        device.close()


async def pair_with_passkey(address: str, ask_passkey: Callable[[], str]) -> str:
    """LE Secure Connections passkey entry, as Android's pairing prompt does for the phone.

    The board is DISPLAY_ONLY with MITM: it shows six digits on its screen and the PC types them.
    bleak's own pair() offers Just Works only, so this uses WinRT custom pairing with PROVIDE_PIN.
    ask_passkey() runs on a WinRT thread and must return the six digits the board shows; the digits
    are passed straight to Windows and never logged. Returns 'paired' or 'already_paired'.
    """
    from winrt.windows.devices.bluetooth import BluetoothLEDevice
    from winrt.windows.devices.enumeration import (DevicePairingKinds, DevicePairingProtectionLevel,
                                                   DevicePairingResultStatus)
    device = await BluetoothLEDevice.from_bluetooth_address_async(_address_int(address))
    if device is None:
        raise TransportError('board not found by Windows')
    try:
        pairing = device.device_information.pairing
        if pairing.is_paired:
            return 'already_paired'
        if not pairing.can_pair:
            raise TransportError('Windows says the board cannot pair now (pairing window closed?)')
        custom = pairing.custom
        failure: list[str] = []

        def handler(_sender, args):
            deferral = args.get_deferral()
            try:
                if args.pairing_kind == DevicePairingKinds.PROVIDE_PIN:
                    pin = ask_passkey().strip()
                    if len(pin) == 6 and pin.isdigit():
                        args.accept_with_pin(pin)
                    else:
                        failure.append('passkey must be six digits')
                elif args.pairing_kind == DevicePairingKinds.CONFIRM_ONLY:
                    # The board requires MITM, so Just Works is not expected; refuse rather than weaken it.
                    failure.append('board offered Just Works pairing; refused')
                else:
                    failure.append(f'unexpected pairing kind {int(args.pairing_kind)}')
            finally:
                deferral.complete()

        token = custom.add_pairing_requested(handler)
        try:
            kinds = DevicePairingKinds.PROVIDE_PIN | DevicePairingKinds.CONFIRM_ONLY
            result = await custom.pair_with_protection_level_async(
                kinds, DevicePairingProtectionLevel.ENCRYPTION_AND_AUTHENTICATION)
        finally:
            custom.remove_pairing_requested(token)
        status = result.status
        if status == DevicePairingResultStatus.PAIRED:
            return 'paired'
        if status == DevicePairingResultStatus.ALREADY_PAIRED:
            return 'already_paired'
        raise TransportError(f'pairing failed: status {int(status)}' + (f' ({failure[0]})' if failure else ''))
    finally:
        device.close()


async def unpair(address: str) -> str:
    from winrt.windows.devices.bluetooth import BluetoothLEDevice
    device = await BluetoothLEDevice.from_bluetooth_address_async(_address_int(address))
    if device is None:
        return 'not_found'
    try:
        result = await device.device_information.pairing.unpair_async()
        return str(int(result.status))
    finally:
        device.close()


class BleLink:
    """One GATT connection: read Protocol Info, write commands with response, receive Stream indications."""

    def __init__(self, address: str, on_frame: Callable[[bytes], None], on_disconnect: Callable[[], None]):
        self.address = address
        self._on_frame = on_frame
        self._on_disconnect = on_disconnect
        self._client = None

    @property
    def connected(self) -> bool:
        return self._client is not None and self._client.is_connected

    @property
    def mtu(self) -> int:
        return self._client.mtu_size if self._client else 23

    async def open(self, timeout: float = 20.0) -> None:
        """Connect, check the service and MTU, subscribe to Stream. On any failure the WinRT link is closed
        before the error is raised, and the error says which step failed (I-462: an empty "error:")."""
        from bleak import BleakClient
        self.dropped = False

        def dropped(_client) -> None:
            self.dropped = True
            self._on_disconnect()
        client = BleakClient(self.address, disconnected_callback=dropped, timeout=timeout)
        self._client = client
        step = 'connect'
        try:
            await client.connect()
            step = 'service check'
            services = client.services
            for uuid in (PROTOCOL_INFO_UUID, COMMAND_UUID, STREAM_UUID):
                if services.get_characteristic(uuid) is None:
                    raise TransportError('the board does not have the MeshTrail companion service')
            if client.mtu_size < MINIMUM_ATT_MTU:
                raise TransportError(f'ATT MTU {client.mtu_size} is below {MINIMUM_ATT_MTU}')
            step = 'subscribe'
            await client.start_notify(STREAM_UUID, lambda _c, data: self._on_frame(bytes(data)))
        except BaseException as error:
            await self.close()
            if isinstance(error, TransportError) or not isinstance(error, Exception):
                raise
            raise TransportError(describe(error, step, self.dropped)) from error

    async def read_info(self) -> bytes:
        return bytes(await self._client.read_gatt_char(PROTOCOL_INFO_UUID))

    async def write(self, frame: bytes) -> None:
        await self._client.write_gatt_char(COMMAND_UUID, frame, response=True)

    async def close(self) -> None:
        client, self._client = self._client, None
        if client is not None:
            try:
                await asyncio.wait_for(client.disconnect(), 10.0)
            except Exception:  # noqa: BLE001 - closing: nothing more to do
                pass
