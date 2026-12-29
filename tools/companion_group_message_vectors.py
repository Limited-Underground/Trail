# Writes tests/fixtures/companion_group_messages_v1.tsv to stdout. Standard library only;
# it shares no code with the firmware or Console codecs it checks.
import struct, sys
G = 0x0807060504030201
def hdr(op, status=0, reserved=0, version=1, magic=b'OTGC'):
    return magic + bytes([version, op, status, reserved])
def u64(v): return struct.pack('<Q', v)
def u32(v): return struct.pack('<I', v)
rows = []
def add(name, kind, ok, b): rows.append((name, kind, '1' if ok else '0', b.hex()))
hello = b'Meet at the ridge'
# commands
add('send', 'command', 1, hdr(10) + u64(G) + bytes([len(hello)]) + hello)
add('send-80', 'command', 1, hdr(10) + u64(G) + bytes([80]) + b'x' * 80)
add('send-81', 'command', 0, hdr(10) + u64(G) + bytes([81]) + b'x' * 81)
add('send-empty', 'command', 0, hdr(10) + u64(G) + bytes([0]))
add('send-group-0', 'command', 0, hdr(10) + u64(0) + bytes([len(hello)]) + hello)
add('send-size-mismatch', 'command', 0, hdr(10) + u64(G) + bytes([len(hello)]) + hello[:-1])
add('read-0', 'command', 1, hdr(11) + u32(0))
add('read-after', 'command', 1, hdr(11) + u32(42))
add('read-long', 'command', 0, hdr(11) + u32(42) + b'\0')
add('delivery', 'command', 1, hdr(12) + u64(G) + u32(7))
# I-158: number 0 asks an admin board for an ended group's end progress.
add('delivery-number-0', 'command', 1, hdr(12) + u64(G) + u32(0))
add('delivery-group-0', 'command', 0, hdr(12) + u64(0) + u32(7))
add('command-status-set', 'command', 0, hdr(11, status=1) + u32(0))
add('command-reserved', 'command', 0, hdr(11, reserved=1) + u32(0))
add('command-version-2', 'command', 0, hdr(11, version=2) + u32(0))
add('command-bad-magic', 'command', 0, hdr(11, magic=b'OTDC') + u32(0))
# results
add('send-ok', 'result', 1, hdr(10) + u64(G) + u32(7) + bytes([3, 1]))
add('send-ok-over-5', 'result', 0, hdr(10) + u64(G) + u32(7) + bytes([4, 2]))
add('send-ok-number-0', 'result', 0, hdr(10) + u64(G) + u32(0) + bytes([3, 1]))
add('send-missing', 'result', 1, hdr(10, status=5))
add('send-refused', 'result', 1, hdr(10, status=2))
add('send-not-taken', 'result', 1, hdr(10, status=3))
add('send-uncertain', 'result', 1, hdr(10, status=4))
add('send-status-6', 'result', 0, hdr(10, status=6))
add('send-error-with-body', 'result', 0, hdr(10, status=1) + u64(G) + u32(7) + bytes([3, 1]))
add('delivery-ok', 'result', 1, hdr(12) + u64(G) + u32(7) + bytes([3, 1, 2, 1]))
add('delivery-none-yet', 'result', 1, hdr(12) + u64(G) + u32(7) + bytes([3, 1, 0, 0]))
add('delivery-too-many', 'result', 0, hdr(12) + u64(G) + u32(7) + bytes([3, 1, 3, 1]))
add('delivery-short', 'result', 0, hdr(12) + u64(G) + u32(7) + bytes([3, 1]))
add('end-progress', 'result', 1, hdr(12) + u64(G) + u32(0) + bytes([2, 1, 1, 0]))
sender = bytes(range(0x11, 0x19))
def message(boot=1, serial=2, group=G, number=9, conflict=0, missing=0, text=hello, size=None):
    return (hdr(11) + u32(boot) + u32(serial) + u64(group) + sender + u32(number) +
            bytes([conflict, missing, len(text) if size is None else size]) + text)
add('read-ok', 'result', 1, message())
add('read-ok-conflict', 'result', 1, message(conflict=1, missing=2))
add('read-ok-80', 'result', 1, message(text=b'y' * 80))
add('read-81', 'result', 0, message(text=b'y' * 81))
add('read-conflict-2', 'result', 0, message(conflict=2))
add('read-serial-0', 'result', 0, message(serial=0))
add('read-group-0', 'result', 0, message(group=0))
add('read-number-0', 'result', 0, message(number=0))
add('read-empty-text', 'result', 0, message(text=b''))
add('read-size-mismatch', 'result', 0, message(size=len(hello) + 1))
add('read-missing', 'result', 1, hdr(11, status=5))
add('result-reserved', 'result', 0, hdr(11, status=5, reserved=1))
sys.stdout.reconfigure(newline='\n')
out = sys.stdout
out.write('# OTGC v1 group member message vectors (operations 10 to 12). '
          'Generated independently of the codecs by tools/companion_group_message_vectors.py.\n')
out.write('# case\ttype\taccepted\thex\n')
for r in rows: out.write('\t'.join(r) + '\n')
