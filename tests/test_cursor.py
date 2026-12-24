# SPDX-License-Identifier: GPL-2.0-only
"""Compare output 0 control layout to output 1 in the repository capture."""
from pathlib import Path
import struct
import sys

import cursor
from inspect_capture import packets

trace = []
for p in packets(Path(sys.argv[1]).read_bytes()):
    if p[8:14] != b'S\x02\0\x03\x02\0' or p[40] != 64:
        continue
    req, val, idx, size = struct.unpack_from('<BHHH', p, 41)
    if req in (6, 7, 17):
        assert len(p) == 64 + size
        trace.append((req, val, idx, p[64:]))
assert len(trace) == 37
assert trace[-4:] == [(7, 5, 1, b''), (6, 28, 505, b''), (6, 28, 505, b''), (7, 5, 0, b'')]
ref = b''.join(x[3] for x in trace)
assert len(ref) == 16392 and ref[:8] == cursor.HEADER
calls = []
def record(req, val, idx, data=b''):
    calls.append((req, val, idx, data))

cursor.animate(record, lambda _: None)
for actual, source in zip(calls[:33], trace[:33], strict=True):
    req, slot, offset, part = actual
    assert (req + 1, slot, offset, len(part)) == (*source[:3], len(source[3]))
    assert offset == sum(len(c[3]) for c in calls[:offset // 512])
assert b''.join(x[3] for x in calls[:33]) == cursor.sprite()
assert calls[33] == (5, 5, 1, b'') and calls[-1] == (5, 5, 0, b'')
assert len(calls[34:-1]) == 180
assert all(req == 4 and 320 <= x <= 1040 and y == 360 and not data
           for req, x, y, data in calls[34:-1])
calls.clear()
def fail(_):
    raise InterruptedError

try:
    cursor.animate(record, fail)
except InterruptedError:
    assert calls[-1] == (5, 5, 0, b'')
else:
    raise AssertionError("Expected interruption")
print("Output 1 trace verified. Output 0 simulation and interrupted cleanup passed.")
