"""Verify readback contents on the synthetic Microsoft WARP fixture."""
import json
import struct
from pathlib import Path

files = sorted(Path.cwd().glob("*.json"))
assert len(files) == 14, len(files)
pixels = 0
for sidecar in files:
    m = json.loads(sidecar.read_text())
    raw = sidecar.with_suffix(".raw").read_bytes()
    pitch, width, height = m["pitch"], m["width"], m["height"]
    assert m["plane"] == m["subresource"] == 0
    assert len(raw) == height * pitch and pitch % 256 == 0
    assert m["rowBytes"] == m["pixelBytes"] * width
    expected = (0.25, 0.5, 0.75, 1.0) if sidecar.stem.endswith("-0") else (0.75, 0.5, 0.25, 1.0)
    if sidecar.stem.startswith("depth"):
        assert m["dtype"] == "<f4" and m["channels"] == 1
        expected = expected[:1]
    if m["dtype"] == "<u4":
        expected = expected[:3]
    decoder = struct.Struct({"<u4": "<I", "<f2": "<4e", "<u2": "<4H", "<f4": "<f"}[m["dtype"]])
    for y in range(height):
        assert not any(raw[y * pitch + m["rowBytes"] : (y + 1) * pitch])
        for x in range(width):
            v = decoder.unpack_from(raw, y * pitch + x * m["pixelBytes"])
            if m["dtype"] == "<u4":
                def channel(bits, n):
                    return (1 + (bits & ((1 << n) - 1)) / (1 << n)) * 2 ** (((bits >> n) & 31) - 15)
                v = channel(v[0], 6), channel(v[0] >> 11, 6), channel(v[0] >> 22, 5)
            if m["dtype"] == "<u2":
                v = tuple(k / 65535 for k in v)
            assert len(v) == len(expected) and all(abs(a - b) <= 1 / 65535 for a, b in zip(v, expected))
            pixels += 1
print(f"PASS Microsoft WARP, {len(files)} readbacks, {pixels} exact-format pixels, zero padding")
