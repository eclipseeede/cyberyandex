"""Pure-Python Cyberpunk 2077 icon PNG generator and RDAR v12 .archive builder.

Ports RadioXL's exact CR2W (.xbm + .inkatlas) and RDAR v12 (.archive) binary
serialization using only the Python standard library.
"""

from __future__ import annotations

import argparse
import math
import re
import struct
import time
import zlib
from pathlib import Path
from typing import Any

MASK64 = 0xFFFFFFFFFFFFFFFF
RDAR_MAGIC = 0x52414452
RDAR_VERSION = 12
LXRS_MAGIC = 0x4C585253
CR2W_MAGIC = b"CR2W"
CR2W_VERSION = 195

DEFAULT_ATLAS_PATH = r"yandex_wave\gui\yandex_wave_icon.inkatlas"
DEFAULT_PART_NAME = "yandex_wave_logo"

SHA1_EMPTY = bytes(
    [
        0xDA, 0x39, 0xA3, 0xEE, 0x5E, 0x6B, 0x4B, 0x0D, 0x32, 0x55,
        0xBF, 0xEF, 0x95, 0x60, 0x18, 0x90, 0xAF, 0xD8, 0x07, 0x09,
    ]
)

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_PNG_PATH = REPO_ROOT / "assets" / "icon" / "yandex_wave_icon.png"
DEFAULT_ARCHIVE_PATH = REPO_ROOT / "mod" / "archive" / "pc" / "mod" / "YandexWave.archive"


# ---------------------------------------------------------------------- hashes


def fnv1a64(s: str) -> int:
    """Compute FNV-1a 64-bit hash over UTF-8 bytes."""
    h = 0xCBF29CE484222325
    for b in s.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & MASK64
    return h


def name_hash(s: str) -> int:
    """Compute CR2W names table 32-bit folded FNV-1a hash."""
    if s == "" or s == "None":
        return 0
    h = fnv1a64(s)
    return ((h >> 32) ^ h) & 0xFFFFFFFF


def crc32_bytes(data: bytes | bytearray | memoryview) -> int:
    """Compute standard IEEE CRC-32."""
    return zlib.crc32(data) & 0xFFFFFFFF


def _build_crc64_table() -> list[int]:
    table: list[int] = []
    for i in range(256):
        c = i
        for _ in range(8):
            c = ((c >> 1) ^ 0xC96C5795D7870F42) if (c & 1) else (c >> 1)
        table.append(c)
    return table


_CRC64_TABLE = _build_crc64_table()


def crc64_xz(data: bytes | bytearray | memoryview) -> int:
    """Compute CRC-64/XZ checksum used by the RDAR v12 index."""
    c = MASK64
    for b in data:
        c = (c >> 8) ^ _CRC64_TABLE[(c ^ b) & 0xFF]
    return c ^ MASK64


# ---------------------------------------------------------------------- bytes


class Writer:
    """Growable little-endian binary writer."""

    def __init__(self) -> None:
        self.buf = bytearray()

    @property
    def length(self) -> int:
        return len(self.buf)

    def u8(self, v: int) -> Writer:
        self.buf.append(v & 0xFF)
        return self

    def u16(self, v: int) -> Writer:
        self.buf.extend(struct.pack("<H", v & 0xFFFF))
        return self

    def u32(self, v: int) -> Writer:
        self.buf.extend(struct.pack("<I", v & 0xFFFFFFFF))
        return self

    def i32(self, v: int) -> Writer:
        self.buf.extend(struct.pack("<i", int(v)))
        return self

    def f32(self, v: float) -> Writer:
        self.buf.extend(struct.pack("<f", float(v)))
        return self

    def u64(self, v: int) -> Writer:
        self.buf.extend(struct.pack("<Q", v & MASK64))
        return self

    def bytes(self, b: bytes | bytearray | memoryview) -> Writer:
        self.buf.extend(b)
        return self

    def pad(self, n: int, byte: int) -> Writer:
        if n > 0:
            self.buf.extend(bytes([byte & 0xFF]) * n)
        return self

    def result(self) -> bytes:
        return bytes(self.buf)


# ---------------------------------------------------------------------- CR2W


class Cr2w:
    """Minimal CR2W v195 writer matching RadioXL's icon archive serializer."""

    def __init__(self) -> None:
        self.names: list[str] = [""]
        self.paths: list[str] = []
        self.exports: list[tuple[str, list[tuple[str, str, tuple[Any, ...]]]]] = []
        self.buffers: list[bytes] = []

    def name(self, s: str) -> int:
        try:
            return self.names.index(s)
        except ValueError:
            self.names.append(s)
            return len(self.names) - 1

    def path(self, p: str) -> int:
        try:
            return self.paths.index(p) + 1
        except ValueError:
            self.paths.append(p)
            return len(self.paths)

    def _fields(
        self, out: Writer, fields: list[tuple[str, str, tuple[Any, ...]]]
    ) -> None:
        out.u8(0)
        for fname, ftype, val in fields:
            out.u16(self.name(fname)).u16(self.name(ftype))
            v = Writer()
            self._value(v, val)
            out.u32(v.length + 4).bytes(v.result())
        out.u16(0)

    def _value(self, out: Writer, val: tuple[Any, ...]) -> None:
        kind = val[0]
        if kind == "u8":
            out.u8(val[1])
        elif kind == "u16":
            out.u16(val[1])
        elif kind == "u32":
            out.u32(val[1])
        elif kind == "i32":
            out.i32(val[1])
        elif kind == "f32":
            out.f32(val[1])
        elif kind == "name":
            out.u16(self.name(val[1]))
        elif kind == "ref":
            out.u16(self.path(val[1]))
        elif kind == "handle":
            self.name(val[2])
            out.i32(val[1])
        elif kind == "buffer":
            out.u16(val[1])
        elif kind == "fields":
            self._fields(out, val[1])
        elif kind == "array":
            arr = val[1]
            out.u32(len(arr))
            for f in arr:
                self._fields(out, f)
        else:
            raise ValueError(f"Unsupported CR2W value kind: {kind!r}")

    def write(self) -> bytes:
        # Register every name while serialising exports before building tables.
        self.name(self.exports[0][0])
        export_data: list[bytes] = []
        for cls, flds in self.exports:
            self.name(cls)
            w = Writer()
            self._fields(w, flds)
            export_data.append(w.result())

        strings = Writer()
        name_offsets: list[int] = []
        for s in self.names:
            name_offsets.append(strings.length)
            strings.bytes(s.encode("utf-8")).u8(0)
        path_offsets: list[int] = []
        for p in self.paths:
            path_offsets.append(strings.length)
            strings.bytes(p.encode("utf-8")).u8(0)
        string_bytes = strings.result()

        names_tbl = Writer()
        for idx, s in enumerate(self.names):
            names_tbl.u32(name_offsets[idx]).u32(name_hash(s))
        names_bytes = names_tbl.result()

        imports_tbl = Writer()
        for at in path_offsets:
            imports_tbl.u32(at).u16(0).u16(4)
        imports_bytes = imports_tbl.result()

        props_bytes = Writer().u16(0).u16(0).u16(0).u16(0).u64(0).result()

        tables: list[tuple[int, int, int]] = [(0, 0, 0)] * 10
        pos = 160
        tables[0] = (pos, len(string_bytes), crc32_bytes(string_bytes))
        pos += len(string_bytes)
        tables[1] = (pos, len(self.names), crc32_bytes(names_bytes))
        pos += len(names_bytes)
        if self.paths:
            tables[2] = (pos, len(self.paths), crc32_bytes(imports_bytes))
            pos += len(imports_bytes)
        tables[3] = (pos, 1, crc32_bytes(props_bytes))
        pos += len(props_bytes)
        exports_pos = pos
        pos += 24 * len(self.exports)
        buffers_pos = pos
        pos += 24 * len(self.buffers)

        exports_tbl = Writer()
        for idx, (cls, _) in enumerate(self.exports):
            edata = export_data[idx]
            exports_tbl.u16(self.name(cls)).u16(0).u32(0).u32(len(edata)).u32(pos).u32(0).u32(0)
            pos += len(edata)
        objects_end = pos
        exports_bytes = exports_tbl.result()
        tables[4] = (exports_pos, len(self.exports), crc32_bytes(exports_bytes))

        buffers_tbl = Writer()
        for idx, b in enumerate(self.buffers):
            buffers_tbl.u32(131072).u32(idx).u32(pos).u32(len(b)).u32(len(b)).u32(crc32_bytes(b))
            pos += len(b)
        buffers_bytes = buffers_tbl.result()
        if self.buffers:
            tables[5] = (buffers_pos, len(self.buffers), crc32_bytes(buffers_bytes))
        buffers_end = pos

        def build_header(crc_val: int) -> bytes:
            h = Writer()
            (
                h.bytes(CR2W_MAGIC)
                .u32(CR2W_VERSION)
                .u32(0)
                .u64(0)
                .u32(0)
                .u32(objects_end)
                .u32(buffers_end)
                .u32(crc_val)
                .u32(6)
            )
            for t_off, t_cnt, t_crc in tables:
                h.u32(t_off).u32(t_cnt).u32(t_crc)
            return h.result()

        header_crc = crc32_bytes(build_header(0xDEADBEEF))
        out = Writer()
        out.bytes(build_header(header_crc))
        out.bytes(string_bytes).bytes(names_bytes)
        if self.paths:
            out.bytes(imports_bytes)
        out.bytes(props_bytes).bytes(exports_bytes).bytes(buffers_bytes)
        for edata in export_data:
            out.bytes(edata)
        for b in self.buffers:
            out.bytes(b)
        return out.result()


# ---------------------------------------------------------------------- pixels


def _build_premultiply_lut() -> bytes:
    def to_linear(c: int) -> float:
        v = c / 255.0
        return v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4

    def to_srgb(v: float) -> float:
        return 12.92 * v if v <= 0.0031308 else 1.055 * (v ** (1.0 / 2.4)) - 0.055

    t = bytearray(65536)
    for c in range(256):
        lin = to_linear(c)
        for a in range(256):
            t[(a << 8) | c] = int(to_srgb((lin * a) / 255.0) * 255.0 + 0.5)
    return bytes(t)


_PREMULTIPLY = _build_premultiply_lut()


def texture_pixels(rgba: bytes | bytearray, width: int, height: int) -> bytes:
    """Convert straight top-down RGBA bytes to bottom-up premultiplied RGBA."""
    expected = width * height * 4
    if len(rgba) != expected:
        raise ValueError(f"Expected {expected} RGBA bytes, got {len(rgba)}")
    out = bytearray(expected)
    row = width * 4
    premul = _PREMULTIPLY
    for y in range(height):
        src = (height - 1 - y) * row
        dst = y * row
        for x in range(0, row, 4):
            a = rgba[src + x + 3]
            if a == 0:
                continue
            k = a << 8
            out[dst + x] = premul[k | rgba[src + x]]
            out[dst + x + 1] = premul[k | rgba[src + x + 1]]
            out[dst + x + 2] = premul[k | rgba[src + x + 2]]
            out[dst + x + 3] = a
    return bytes(out)


# ---------------------------------------------------------------------- resources


def build_xbm(rgba: bytes | bytearray, width: int, height: int) -> bytes:
    """Build an uncompressed CR2W CBitmapTexture (.xbm)."""
    size = width * height * 4
    f = Cr2w()
    f.exports.append(
        (
            "CBitmapTexture",
            [
                ("cookingPlatform", "ECookingPlatform", ("name", "PLATFORM_PC")),
                ("width", "Uint32", ("u32", width)),
                ("height", "Uint32", ("u32", height)),
                (
                    "setup",
                    "STextureGroupSetup",
                    (
                        "fields",
                        [
                            ("group", "GpuWrapApieTextureGroup", ("name", "TEXG_Generic_UI")),
                            ("isStreamable", "Bool", ("u8", 0)),
                            ("hasMipchain", "Bool", ("u8", 0)),
                            ("isGamma", "Bool", ("u8", 1)),
                            ("allowTextureDowngrade", "Bool", ("u8", 0)),
                        ],
                    ),
                ),
                (
                    "renderTextureResource",
                    "rendRenderTextureResource",
                    (
                        "fields",
                        [
                            (
                                "renderResourceBlobPC",
                                "handle:IRenderResourceBlob",
                                ("handle", 2, "rendRenderTextureBlobPC"),
                            ),
                        ],
                    ),
                ),
            ],
        )
    )
    f.exports.append(
        (
            "rendRenderTextureBlobPC",
            [
                (
                    "header",
                    "rendRenderTextureBlobHeader",
                    (
                        "fields",
                        [
                            ("version", "Uint32", ("u32", 2)),
                            (
                                "sizeInfo",
                                "rendRenderTextureBlobSizeInfo",
                                (
                                    "fields",
                                    [
                                        ("width", "Uint16", ("u16", width)),
                                        ("height", "Uint16", ("u16", height)),
                                    ],
                                ),
                            ),
                            (
                                "textureInfo",
                                "rendRenderTextureBlobTextureInfo",
                                (
                                    "fields",
                                    [
                                        ("textureDataSize", "Uint32", ("u32", size)),
                                        ("sliceSize", "Uint32", ("u32", size)),
                                        ("dataAlignment", "Uint32", ("u32", 8)),
                                        ("sliceCount", "Uint16", ("u16", 1)),
                                        ("mipCount", "Uint8", ("u8", 1)),
                                    ],
                                ),
                            ),
                            (
                                "mipMapInfo",
                                "array:rendRenderTextureBlobMipMapInfo",
                                (
                                    "array",
                                    [
                                        [
                                            (
                                                "layout",
                                                "rendRenderTextureBlobMemoryLayout",
                                                (
                                                    "fields",
                                                    [
                                                        ("rowPitch", "Uint32", ("u32", width * 4)),
                                                        ("slicePitch", "Uint32", ("u32", size)),
                                                    ],
                                                ),
                                            ),
                                            (
                                                "placement",
                                                "rendRenderTextureBlobPlacement",
                                                ("fields", [("size", "Uint32", ("u32", size))]),
                                            ),
                                        ]
                                    ],
                                ),
                            ),
                            ("flags", "Uint32", ("u32", 1)),
                        ],
                    ),
                ),
                ("textureData", "serializationDeferredDataBuffer", ("buffer", 1)),
            ],
        )
    )
    f.buffers.append(texture_pixels(rgba, width, height))
    return f.write()


def build_inkatlas(xbm_path: str, part: str, width: int, height: int) -> bytes:
    """Build a CR2W inkTextureAtlas (.inkatlas) with one full-texture part."""
    f = Cr2w()
    f.exports.append(
        (
            "inkTextureAtlas",
            [
                ("cookingPlatform", "ECookingPlatform", ("name", "PLATFORM_PC")),
                ("texture", "raRef:CBitmapTexture", ("ref", xbm_path)),
                (
                    "slots",
                    "[3]inkTextureSlot",
                    (
                        "array",
                        [
                            [
                                ("texture", "raRef:CBitmapTexture", ("ref", xbm_path)),
                                (
                                    "parts",
                                    "array:inkTextureAtlasMapper",
                                    (
                                        "array",
                                        [
                                            [
                                                ("partName", "CName", ("name", part)),
                                                (
                                                    "clippingRectInPixels",
                                                    "Rect",
                                                    (
                                                        "fields",
                                                        [
                                                            ("left", "Int32", ("i32", 0)),
                                                            ("top", "Int32", ("i32", 0)),
                                                            ("right", "Int32", ("i32", width)),
                                                            ("bottom", "Int32", ("i32", height)),
                                                        ],
                                                    ),
                                                ),
                                                (
                                                    "clippingRectInUVCoords",
                                                    "RectF",
                                                    (
                                                        "fields",
                                                        [
                                                            ("Left", "Float", ("f32", 0.0)),
                                                            ("Top", "Float", ("f32", 0.0)),
                                                            ("Right", "Float", ("f32", 1.0)),
                                                            ("Bottom", "Float", ("f32", 1.0)),
                                                        ],
                                                    ),
                                                ),
                                            ]
                                        ],
                                    ),
                                ),
                            ],
                            [],
                            [],
                        ],
                    ),
                ),
            ],
        )
    )
    return f.write()


def build_archive(
    files: list[tuple[str, bytes]], timestamp: float | None = None
) -> bytes:
    """Pack CR2W resource files into an RDAR v12 .archive container."""
    if timestamp is None:
        timestamp = time.time()

    entries = []
    for raw_path, data in files:
        norm_path = raw_path.replace("/", "\\").lower()
        entries.append((fnv1a64(norm_path), norm_path, data))
    entries.sort(key=lambda e: e[0])

    lxrs_body = Writer()
    for _, norm_path, _ in entries:
        lxrs_body.bytes(norm_path.encode("utf-8")).u8(0)
    lxrs = (
        Writer()
        .u32(LXRS_MAGIC)
        .u32(1)
        .u32(lxrs_body.length)
        .u32(lxrs_body.length)
        .u32(len(entries))
    )
    lxrs.bytes(lxrs_body.result())
    lxrs_bytes = lxrs.result()

    out = Writer()
    out.pad(172, 0).bytes(lxrs_bytes)
    stamp = int(timestamp * 1000) * 10000 + 116444736000000000

    rows = Writer()
    segs = Writer()
    seg_count = 0
    for fhash, _, data in entries:
        objects_end = struct.unpack_from("<I", data, 24)[0]
        buf_off = struct.unpack_from("<I", data, 40 + 12 * 5)[0]
        buf_count = struct.unpack_from("<I", data, 44 + 12 * 5)[0]
        first = seg_count

        segs.u64(out.length).u32(objects_end).u32(objects_end)
        out.bytes(data[:objects_end])
        seg_count += 1

        for i in range(buf_count):
            off = struct.unpack_from("<I", data, buf_off + 24 * i + 8)[0]
            disk = struct.unpack_from("<I", data, buf_off + 24 * i + 12)[0]
            mem = struct.unpack_from("<I", data, buf_off + 24 * i + 16)[0]
            segs.u64(out.length).u32(disk).u32(mem)
            out.bytes(data[off : off + disk])
            seg_count += 1

        rows.u64(fhash).u64(stamp).u32(buf_count - 1 if buf_count > 0 else 0).u32(
            first
        ).u32(seg_count).u32(0).u32(0).bytes(SHA1_EMPTY)

    def pad_page() -> None:
        out.pad(4096 - (out.length % 4096), 0xD9)

    pad_page()
    index_pos = out.length
    table = (
        Writer()
        .u32(len(entries))
        .u32(seg_count)
        .u32(0)
        .bytes(rows.result())
        .bytes(segs.result())
        .result()
    )
    out.u32(8).u32(len(table) + 8).u64(crc64_xz(table)).bytes(table)
    index_size = out.length - index_pos
    pad_page()

    result = out.buf
    struct.pack_into("<IIQI", result, 0, RDAR_MAGIC, RDAR_VERSION, index_pos, index_size)
    struct.pack_into("<QQ", result, 32, len(result), len(lxrs_bytes))
    return bytes(result)


def build_icon_archive(
    rgba: bytes | bytearray,
    width: int,
    height: int,
    atlas_path: str = DEFAULT_ATLAS_PATH,
    part: str = DEFAULT_PART_NAME,
    timestamp: float | None = None,
) -> bytes:
    """Build an RDAR v12 .archive containing the .xbm texture and .inkatlas."""
    atlas = atlas_path.replace("/", "\\")
    xbm = re.sub(r"\.inkatlas$", ".xbm", atlas, flags=re.IGNORECASE)
    return build_archive(
        [
            (xbm, build_xbm(rgba, width, height)),
            (atlas, build_inkatlas(xbm, part, width, height)),
        ],
        timestamp=timestamp,
    )


# ---------------------------------------------------------------------- PNG


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    return (
        struct.pack(">I", len(payload))
        + tag
        + payload
        + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    )


def write_png(path: Path, width: int, height: int, rgba: bytes | bytearray) -> None:
    """Write an 8-bit RGBA PNG file using only stdlib zlib/struct."""
    expected = width * height * 4
    if len(rgba) != expected:
        raise ValueError(f"Expected {expected} RGBA bytes, got {len(rgba)}")

    row_bytes = width * 4
    raw = bytearray((row_bytes + 1) * height)
    for y in range(height):
        src = y * row_bytes
        dst = y * (row_bytes + 1)
        raw[dst] = 0  # Filter type 0 (None)
        raw[dst + 1 : dst + 1 + row_bytes] = rgba[src : src + row_bytes]

    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(raw), level=9)
    png_bytes = (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", idat)
        + _png_chunk(b"IEND", b"")
    )
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png_bytes)


def _paeth_predictor(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def read_png(path: Path) -> tuple[int, int, bytes]:
    """Read an 8-bit RGB or RGBA non-interlaced PNG into straight RGBA bytes."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"Invalid PNG signature in {path}")

    pos = 8
    width = height = 0
    bit_depth = color_type = interlace = 0
    idat_parts: list[bytes] = []

    while pos < len(data):
        if pos + 8 > len(data):
            raise ValueError("Truncated PNG chunk header")
        length, tag = struct.unpack_from(">I4s", data, pos)
        pos += 8
        payload = data[pos : pos + length]
        pos += length
        stored_crc = struct.unpack_from(">I", data, pos)[0]
        pos += 4
        if (zlib.crc32(tag + payload) & 0xFFFFFFFF) != stored_crc:
            raise ValueError(f"Corrupt PNG CRC in chunk {tag!r}")

        if tag == b"IHDR":
            width, height, bit_depth, color_type, comp, flt, interlace = struct.unpack(
                ">IIBBBBB", payload
            )
            if bit_depth != 8 or color_type not in (2, 6) or comp != 0 or flt != 0 or interlace != 0:
                raise ValueError(
                    f"Unsupported PNG format: depth={bit_depth}, color={color_type}, interlace={interlace}"
                )
        elif tag == b"IDAT":
            idat_parts.append(payload)
        elif tag == b"IEND":
            break

    if width <= 0 or height <= 0:
        raise ValueError("Missing PNG IHDR")

    bpp = 4 if color_type == 6 else 3
    stride = width * bpp
    decompressed = zlib.decompress(b"".join(idat_parts))
    if len(decompressed) != height * (stride + 1):
        raise ValueError("Unexpected decompressed PNG scanline length")

    recon = bytearray(height * stride)
    for y in range(height):
        src = y * (stride + 1)
        flt_type = decompressed[src]
        scan = decompressed[src + 1 : src + 1 + stride]
        dst = y * stride
        prev_dst = (y - 1) * stride

        for i in range(stride):
            x = scan[i]
            a = recon[dst + i - bpp] if i >= bpp else 0
            b = recon[prev_dst + i] if y > 0 else 0
            c = recon[prev_dst + i - bpp] if (y > 0 and i >= bpp) else 0
            if flt_type == 0:
                val = x
            elif flt_type == 1:
                val = (x + a) & 0xFF
            elif flt_type == 2:
                val = (x + b) & 0xFF
            elif flt_type == 3:
                val = (x + ((a + b) >> 1)) & 0xFF
            elif flt_type == 4:
                val = (x + _paeth_predictor(a, b, c)) & 0xFF
            else:
                raise ValueError(f"Unsupported PNG filter type {flt_type}")
            recon[dst + i] = val

    if color_type == 6:
        return width, height, bytes(recon)

    rgba = bytearray(width * height * 4)
    for idx in range(width * height):
        rgba[idx * 4 : idx * 4 + 3] = recon[idx * 3 : idx * 3 + 3]
        rgba[idx * 4 + 3] = 255
    return width, height, bytes(rgba)


# ---------------------------------------------------------------------- icon SDF


def _sd_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    denom = bax * bax + bay * bay
    h = 0.0 if denom == 0.0 else max(0.0, min(1.0, (pax * bax + pay * bay) / denom))
    dx = pax - bax * h
    dy = pay - bay * h
    return math.hypot(dx, dy)


def _sd_chamfer_ring(px: float, py: float, r_outer: float, r_inner: float, cut: float) -> float:
    ax, ay = abs(px), abs(py)
    d_outer = max(ax - r_outer, ay - r_outer, (ax + ay - cut) * 0.70710678)
    d_inner = max(ax - r_inner, ay - r_inner, (ax + ay - (cut - (r_outer - r_inner) * 1.41421356)) * 0.70710678)
    return max(d_outer, -d_inner)


def generate_icon_rgba(size: int = 256) -> bytes:
    """Generate a crisp 256x256 white-on-transparent Cyberpunk 'Моя волна' emblem."""
    cx = (size - 1) * 0.5
    cy = (size - 1) * 0.5
    scale = size / 256.0

    # 5 dynamic equalizer bars forming an asymmetric wave silhouette
    bars = [
        (-44.0 * scale, 22.0 * scale, 5.8 * scale),
        (-22.0 * scale, 40.0 * scale, 5.8 * scale),
        (0.0, 56.0 * scale, 6.2 * scale),
        (22.0 * scale, 34.0 * scale, 5.8 * scale),
        (44.0 * scale, 46.0 * scale, 5.8 * scale),
    ]

    # Smooth 48-segment wave curve sweeping across the bars
    wave_pts: list[tuple[float, float]] = []
    for i in range(49):
        t = -1.0 + 2.0 * (i / 48.0)
        wx = t * 62.0 * scale
        wy = -20.0 * math.sin(t * math.pi) * scale
        wave_pts.append((wx, wy))

    def sd_arc(px: float, py: float, radius: float, thickness: float, a0: float, a1: float) -> float:
        r = math.hypot(px, py)
        ang = math.atan2(-py, px)
        if a0 <= ang <= a1:
            return abs(r - radius) - thickness
        d_cap0 = math.hypot(px - radius * math.cos(a0), py + radius * math.sin(a0)) - thickness
        d_cap1 = math.hypot(px - radius * math.cos(a1), py + radius * math.sin(a1)) - thickness
        return min(d_cap0, d_cap1)

    rgba = bytearray(size * size * 4)
    for y in range(size):
        py = y - cy
        for x in range(size):
            px = x - cx

            # 1. Outer Cyberpunk chamfered octagonal frame with clean diagonal gaps
            d_ring = _sd_chamfer_ring(px, py, 96.0 * scale, 83.0 * scale, 140.0 * scale)
            band_cut = abs(px + py) * 0.70710678 - 28.0 * scale
            if px * py < 0:
                d_ring = max(d_ring, -band_cut)

            # 2. Concentric broadcast signal arcs seated cleanly inside top-right gap
            d_arc1 = sd_arc(px, py, 92.0 * scale, 4.5 * scale, 0.56, 1.01)
            d_arc2 = sd_arc(px, py, 111.0 * scale, 4.5 * scale, 0.52, 1.05)
            d_arcs = min(d_arc1, d_arc2)

            # 3. Inner 5-bar waveform + sweeping wave ribbon with clean stencil cutout
            d_bars = 1e9
            for bx, bh, bw in bars:
                d_bar = _sd_segment(px, py, bx, -bh + bw, bx, bh - bw) - bw
                d_bars = min(d_bars, d_bar)

            d_wave_center = 1e9
            for i in range(len(wave_pts) - 1):
                ax, ay = wave_pts[i]
                bx, by = wave_pts[i + 1]
                d_wave_center = min(d_wave_center, _sd_segment(px, py, ax, ay, bx, by))

            d_wave = d_wave_center - 4.8 * scale
            d_wave_halo = d_wave_center - 10.5 * scale
            d_bars = max(d_bars, -d_wave_halo)

            d = min(d_ring, d_arcs, d_bars, d_wave)
            alpha = max(0.0, min(1.0, 0.5 - d))
            if alpha > 0.0:
                idx = (y * size + x) * 4
                rgba[idx] = 255
                rgba[idx + 1] = 255
                rgba[idx + 2] = 255
                rgba[idx + 3] = int(round(alpha * 255.0))

    return bytes(rgba)


# ---------------------------------------------------------------------- verify


def _parse_cr2w(data: bytes) -> dict[str, Any]:
    if len(data) < 160 or data[:4] != CR2W_MAGIC:
        raise ValueError("Invalid CR2W magic or truncated header")

    version, flags, _stamp, _build, objects_end, buffers_end, stored_crc, num_chunks = (
        struct.unpack_from("<IIQIIIII", data, 4)
    )
    if version != CR2W_VERSION:
        raise ValueError(f"Unexpected CR2W version {version}, expected {CR2W_VERSION}")

    header_copy = bytearray(data[:160])
    struct.pack_into("<I", header_copy, 32, 0xDEADBEEF)
    if crc32_bytes(header_copy) != stored_crc:
        raise ValueError("CR2W header CRC32 mismatch")

    tables = [struct.unpack_from("<III", data, 40 + 12 * i) for i in range(10)]
    str_off, str_size, str_crc = tables[0]
    strings_raw = data[str_off : str_off + str_size]
    if crc32_bytes(strings_raw) != str_crc:
        raise ValueError("CR2W string table CRC32 mismatch")

    def read_cstr(rel_off: int) -> str:
        end = strings_raw.index(0, rel_off)
        return strings_raw[rel_off:end].decode("utf-8")

    names_off, names_cnt, names_crc = tables[1]
    names_raw = data[names_off : names_off + 8 * names_cnt]
    if crc32_bytes(names_raw) != names_crc:
        raise ValueError("CR2W names table CRC32 mismatch")
    names = [read_cstr(struct.unpack_from("<I", names_raw, 8 * i)[0]) for i in range(names_cnt)]

    imports: list[str] = []
    imp_off, imp_cnt, imp_crc = tables[2]
    if imp_cnt > 0:
        imp_raw = data[imp_off : imp_off + 8 * imp_cnt]
        if crc32_bytes(imp_raw) != imp_crc:
            raise ValueError("CR2W imports table CRC32 mismatch")
        imports = [read_cstr(struct.unpack_from("<I", imp_raw, 8 * i)[0]) for i in range(imp_cnt)]

    return {
        "version": version,
        "objects_end": objects_end,
        "buffers_end": buffers_end,
        "num_chunks": num_chunks,
        "names": names,
        "imports": imports,
    }


def verify_archive(path: Path | str) -> dict[str, Any]:
    """Read and cryptographically/structurally verify an RDAR v12 .archive file."""
    archive_path = Path(path)
    data = archive_path.read_bytes()
    if len(data) < 172:
        raise ValueError(f"Archive too small ({len(data)} bytes)")

    magic, version, index_pos, index_size = struct.unpack_from("<IIQI", data, 0)
    file_size, lxrs_size = struct.unpack_from("<QQ", data, 32)
    if magic != RDAR_MAGIC:
        raise ValueError(f"Invalid RDAR magic: 0x{magic:08x}")
    if version != RDAR_VERSION:
        raise ValueError(f"Unexpected RDAR version: {version}")
    if file_size != len(data):
        raise ValueError(f"Header file_size {file_size} != actual {len(data)}")
    if index_pos + index_size > len(data):
        raise ValueError("Archive index extends past EOF")

    # Parse LXRS depot path list at offset 172
    lxrs_paths: list[str] = []
    if lxrs_size > 0:
        lx_magic, lx_ver, lx_raw_len, lx_uncomp_len, lx_count = struct.unpack_from(
            "<IIIII", data, 172
        )
        if lx_magic != LXRS_MAGIC or lx_ver != 1:
            raise ValueError(f"Invalid LXRS header: magic=0x{lx_magic:08x} ver={lx_ver}")
        lx_body = data[172 + 20 : 172 + 20 + lx_raw_len]
        pos = 0
        for _ in range(lx_count):
            end = lx_body.index(0, pos)
            lxrs_paths.append(lx_body[pos:end].decode("utf-8"))
            pos = end + 1

    # Verify index CRC-64/XZ
    idx_prefix, idx_len_plus_8, stored_crc64 = struct.unpack_from("<IIQ", data, index_pos)
    if idx_prefix != 8:
        raise ValueError(f"Unexpected index prefix {idx_prefix}")
    table = data[index_pos + 16 : index_pos + 8 + idx_len_plus_8]
    if crc64_xz(table) != stored_crc64:
        raise ValueError("RDAR index CRC-64/XZ mismatch")

    entry_count, seg_count, _unknown = struct.unpack_from("<III", table, 0)
    rows_start = 12
    row_size = 56
    segs_start = rows_start + entry_count * row_size
    seg_size = 16

    segments: list[tuple[int, int, int]] = []
    for s in range(seg_count):
        s_off, s_disk, s_mem = struct.unpack_from("<QII", table, segs_start + s * seg_size)
        segments.append((s_off, s_disk, s_mem))

    entries: list[dict[str, Any]] = []
    prev_hash = -1
    for i in range(entry_count):
        row_off = rows_start + i * row_size
        fhash, stamp, inline_bufs, first_seg, end_seg, _u0, _u1 = struct.unpack_from(
            "<QQIIIII", table, row_off
        )
        sha1 = table[row_off + 36 : row_off + 56]
        if fhash <= prev_hash:
            raise ValueError("Archive entries are not strictly sorted by FNV1a64 hash")
        prev_hash = fhash

        entry_segs = segments[first_seg:end_seg]
        chunks = [data[s_off : s_off + s_disk] for s_off, s_disk, _ in entry_segs]
        reconstructed = b"".join(chunks)

        cr2w_info = _parse_cr2w(reconstructed)
        entries.append(
            {
                "hash": fhash,
                "timestamp": stamp,
                "inline_buffers": inline_bufs,
                "segments": entry_segs,
                "sha1": sha1,
                "cr2w_valid": True,
                "names": cr2w_info["names"],
                "imports": cr2w_info["imports"],
                "data": reconstructed,
            }
        )

    return {
        "version": version,
        "file_size": file_size,
        "lxrs_paths": lxrs_paths,
        "crc64_valid": True,
        "entries": entries,
    }


# ---------------------------------------------------------------------- CLI


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build & verify YandexWave.archive")
    parser.add_argument("--png", type=Path, default=DEFAULT_PNG_PATH)
    parser.add_argument("--archive", type=Path, default=DEFAULT_ARCHIVE_PATH)
    parser.add_argument("--atlas", default=DEFAULT_ATLAS_PATH)
    parser.add_argument("--part", default=DEFAULT_PART_NAME)
    parser.add_argument("--regenerate-png", action="store_true")
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args(argv)

    if args.verify_only:
        info = verify_archive(args.archive)
        print(
            f"Verified {args.archive}: RDAR v{info['version']}, "
            f"{len(info['entries'])} entries, paths={info['lxrs_paths']}"
        )
        return 0

    if args.regenerate_png or not args.png.is_file():
        rgba = generate_icon_rgba(256)
        write_png(args.png, 256, 256, rgba)
        print(f"Generated {args.png} (256x256 RGBA)")

    width, height, rgba = read_png(args.png)
    archive_bytes = build_icon_archive(rgba, width, height, args.atlas, args.part)
    args.archive.parent.mkdir(parents=True, exist_ok=True)
    args.archive.write_bytes(archive_bytes)

    info = verify_archive(args.archive)
    print(
        f"Built & verified {args.archive} ({len(archive_bytes)} bytes, "
        f"{len(info['entries'])} entries, paths={info['lxrs_paths']})"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
