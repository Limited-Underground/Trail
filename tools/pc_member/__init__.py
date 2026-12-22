"""MeshTrail PC member: a test-only tool that lets this Windows PC act as one more MeshTrail phone (D-370).

Never released, never user-facing. It speaks the MeshTrail App's companion protocol to one board over BLE.
Keys stay on the board; Windows holds the BLE bond; the tool stores only board labels and BLE addresses.

Scriptable use:

    import asyncio
    from pc_member import open_board

    async def main():
        member = await open_board('board-c')      # label saved by `pair`
        print(await member.status())
        await member.close()

    asyncio.run(main())
"""
from __future__ import annotations

from .eventlog import EventLog, MemoryLog
from .session import ClaimDenied, MemberSession, SessionError, Status
from .boards import BoardBook, open_board

__all__ = ['BoardBook', 'ClaimDenied', 'EventLog', 'MemberSession', 'MemoryLog', 'SessionError', 'Status',
           'open_board']
