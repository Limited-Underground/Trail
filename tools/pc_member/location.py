"""This PC's fixed test position, sent the way the app sends its phone's GPS fix (D-287, location op 8).

The app sends its phone's fix while the board shares something and has no GPS fix of its own. The tool sends a
fixed test position the bench chose; it is never logged (only that one was sent and what the board said).
"""
from __future__ import annotations

import time
from dataclasses import dataclass
from typing import Optional

from . import codec_location as loc
from .codec import ConfigKind
from .session import MemberSession, SessionError

SEND_EVERY_S = 5.0
SHARE_REFUSED = "Your device can't share your location here right now."


def sharing_words(reply: Optional[loc.LocationReply]) -> str:
    """What this board shares in one chat or group, in the app's words (location_mine_*)."""
    if reply is None or reply.status != 'ok':
        return 'Your location: checking with your device\u2026'
    if not reply.flags & loc.FLAG_SHARING:
        return 'Your location: not shared'
    if reply.flags & loc.FLAG_BOARD_FIX:
        return "Your location: shared every 5 minutes from your device's GPS"
    if reply.flags & loc.FLAG_PHONE_FIX:
        return 'Your location: shared every 5 minutes from the test position'
    return 'Your location: sharing is on, waiting for a GPS fix'


@dataclass
class FixedPosition:
    latitude_e4: int
    longitude_e4: int


def parse_degrees(latitude: str, longitude: str) -> FixedPosition:
    lat, lon = float(latitude), float(longitude)
    if not -90.0 <= lat <= 90.0 or not -180.0 <= lon <= 180.0:
        raise SessionError('latitude must be -90..90 and longitude -180..180 degrees')
    return FixedPosition(round(lat * 10_000), round(lon * 10_000))


class LocationClient:
    def __init__(self, session: MemberSession):
        self.session = session
        self.position: Optional[FixedPosition] = None
        self._last_sent = 0.0
        self.last_reply: Optional[loc.LocationReply] = None

    async def _ask(self, request: loc.LocationRequest) -> loc.LocationReply:
        payload = loc.encode_location(request)
        if payload is None:
            raise SessionError('location: the request does not encode')
        reply = loc.decode_location_reply(await self.session.request(ConfigKind.LOCATION_REQUEST, payload))
        if reply is None or reply.operation != loc.LocOp.NAMES[request.operation]:
            raise SessionError('location: malformed reply')
        return reply

    async def send_position(self) -> loc.LocationReply:
        """One PHONE_POSITION with the fixed position, captured now (age 0)."""
        if self.position is None:
            raise SessionError('no test position set; use `position LAT LON`')
        reply = await self._ask(loc.phone_position(int(time.time() * 1000), 0, self.position.latitude_e4,
                                                   self.position.longitude_e4))
        self._last_sent = time.monotonic()
        changed = self.last_reply is None or (reply.status, reply.flags) != (self.last_reply.status,
                                                                            self.last_reply.flags)
        self.last_reply = reply
        if changed:
            self.session._log.write('phone_fix_sent', status=reply.status, flags=f'0x{reply.flags:02x}',
                                    sharing=bool(reply.flags & loc.FLAG_SHARING),
                                    board_fix=bool(reply.flags & loc.FLAG_BOARD_FIX),
                                    phone_fix=bool(reply.flags & loc.FLAG_PHONE_FIX))
        return reply

    async def tick(self) -> None:
        """For the background listener: send the fixed position every few seconds while one is set."""
        if self.position is not None and time.monotonic() - self._last_sent >= SEND_EVERY_S:
            await self.send_position()

    async def direct_share(self, scope: bytes, generation: int, on: bool) -> loc.LocationReply:
        """Share on/off with a Ready direct chat: its ID is the chat scope's first 8 bytes (little-endian)."""
        reply = await self._direct(scope, generation, loc.LocOp.SHARE_ON if on else loc.LocOp.SHARE_OFF)
        self.session._log.write('direct_share', on=on, status=reply.status,
                                sharing=bool(reply.flags & loc.FLAG_SHARING),
                                peer_shares=bool(reply.flags & loc.FLAG_PEER_SHARES))
        return reply

    async def direct_state(self, scope: bytes, generation: int) -> loc.LocationReply:
        """Whether this board shares its location in a chat (changes nothing)."""
        return await self._direct(scope, generation, loc.LocOp.STATE)

    async def _direct(self, scope: bytes, generation: int, operation: int) -> loc.LocationReply:
        scope_id = int.from_bytes(scope[:8], 'little')
        reply = await self._ask(loc.LocationRequest(operation, kind=loc.DIRECT_KIND, slot=loc.DIRECT_SLOT,
                                                    scope_id=scope_id, generation=generation))
        if reply.scope_id != scope_id:
            raise SessionError('location: the board answered for another chat')
        return reply
