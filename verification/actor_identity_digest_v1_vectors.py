"""Independent OAID v1 wire and digest oracle; no compiler dependency."""
import hashlib
import struct
import uuid

DOMAIN = b"ORESLANG_ACTOR_ID_V1\0"

def field(s):
    b = s.encode("utf-8")
    return struct.pack(">H", len(b)) + b

def text(s):
    return b"\x01" + field(s)

def unsigned(n):
    return b"\x03" + struct.pack(">Q", n)

def signed(n):
    return b"\x04" + struct.pack(">q", n)

def emit(wire):
    print(wire.hex(), hashlib.sha256(DOMAIN + wire).hexdigest())


prefix = b"OAID\x01" + field("tenant-a") + field("commerce") + field("shopping_cart")
for key in (text("customer-42"), text("42"), unsigned(42), signed(42),
            unsigned(2**64 - 1), signed(-2**63),
            b"\x02" + uuid.UUID("018f1234-5678-7abc-8def-0123456789ab").bytes,
            b"\x05\x03" + text("\u00e9") + unsigned(42) + signed(-1),
            text("\ufeffx"), text("\U0001f600")):
    emit(prefix + key)
for i in range(10000):
    n = i * 0x9e3779b97f4a7c15 % 2**64
    emit(prefix + (unsigned(n) if i % 2 == 0 else signed(n - 2**63)))
maximum = b"OAID\x01" + field("a" * 128) * 3 + b"\x05\x03" + text("b" * 256) * 2 + text("c" * 106)
assert len(maximum) == 1024
emit(maximum)
