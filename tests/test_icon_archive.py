import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

ICON_PNG_PATH = REPO_ROOT / "assets" / "icon" / "yandex_wave_icon.png"
ARCHIVE_PATH = REPO_ROOT / "mod" / "archive" / "pc" / "mod" / "YandexWave.archive"
STATION_JSON_PATH = (
    REPO_ROOT
    / "mod"
    / "red4ext"
    / "plugins"
    / "RadioXL"
    / "stations"
    / "YandexWave"
    / "station.json"
)
XBM_DEPOT_PATH = r"yandex_wave\gui\yandex_wave_icon.xbm"
ATLAS_DEPOT_PATH = r"yandex_wave\gui\yandex_wave_icon.inkatlas"
PART_NAME = "yandex_wave_logo"


class TestIconArchive(unittest.TestCase):
    def test_fnv1a64_and_name_hash(self):
        import build_icon_archive as bia

        self.assertEqual(bia.fnv1a64(""), 0xCBF29CE484222325)
        self.assertEqual(bia.fnv1a64("a"), 0xAF63DC4C8601EC8C)
        self.assertEqual(bia.fnv1a64("foobar"), 0x85944171F73967E8)
        self.assertEqual(bia.name_hash(""), 0)
        self.assertEqual(bia.name_hash("None"), 0)
        h = bia.fnv1a64("CBitmapTexture")
        self.assertEqual(bia.name_hash("CBitmapTexture"), ((h >> 32) ^ h) & 0xFFFFFFFF)

    def test_texture_pixels_vertical_flip_and_premultiply(self):
        import build_icon_archive as bia

        # 2x2 RGBA: top row white opaque & red transparent; bottom row green 50% & blue opaque
        rgba = bytes([
            255, 255, 255, 255,   255, 0, 0, 0,
            0, 255, 0, 128,       0, 0, 255, 255,
        ])
        out = bia.texture_pixels(rgba, 2, 2)
        self.assertEqual(len(out), 16)
        # Bottom row becomes first row in output
        # Pixel (0, 1) -> green premultiplied, alpha 128
        self.assertEqual(out[0], 0)
        self.assertGreater(out[1], 128)  # sRGB linear-light premul of 255 @ 128/255 > 128
        self.assertLess(out[1], 255)
        self.assertEqual(out[2], 0)
        self.assertEqual(out[3], 128)
        # Pixel (1, 1) -> blue opaque
        self.assertEqual(tuple(out[4:8]), (0, 0, 255, 255))
        # Top row becomes second row in output
        self.assertEqual(tuple(out[8:12]), (255, 255, 255, 255))
        # Alpha 0 pixel must stay zeroed
        self.assertEqual(tuple(out[12:16]), (0, 0, 0, 0))

    def test_png_exists_and_is_valid_white_on_transparent(self):
        import build_icon_archive as bia

        self.assertTrue(ICON_PNG_PATH.is_file(), f"Missing icon PNG: {ICON_PNG_PATH}")
        width, height, rgba = bia.read_png(ICON_PNG_PATH)
        self.assertEqual((width, height), (256, 256))
        self.assertEqual(len(rgba), 256 * 256 * 4)

        opaque_white = 0
        transparent = 0
        non_white_visible = 0
        for i in range(0, len(rgba), 4):
            r, g, b, a = rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]
            if a == 0:
                transparent += 1
            else:
                if (r, g, b) != (255, 255, 255):
                    non_white_visible += 1
                if a == 255 and (r, g, b) == (255, 255, 255):
                    opaque_white += 1

        self.assertGreater(opaque_white, 1000, "Icon must have substantial opaque white foreground")
        self.assertGreater(transparent, 10000, "Icon must have transparent background")
        self.assertEqual(non_white_visible, 0, "Foreground pixels must be pure white for Radioport tinting")

    def test_build_xbm_and_inkatlas_cr2w(self):
        import build_icon_archive as bia

        rgba = bytes([255, 255, 255, 255] * 16)
        xbm = bia.build_xbm(rgba, 4, 4)
        self.assertEqual(xbm[:4], b"CR2W")
        self.assertEqual(struct.unpack_from("<I", xbm, 4)[0], 195)

        atlas = bia.build_inkatlas(XBM_DEPOT_PATH, PART_NAME, 256, 256)
        self.assertEqual(atlas[:4], b"CR2W")
        self.assertEqual(struct.unpack_from("<I", atlas, 4)[0], 195)
        self.assertIn(PART_NAME.encode("utf-8"), atlas)
        self.assertIn(XBM_DEPOT_PATH.encode("utf-8"), atlas)

    def test_archive_file_valid_and_matches_spec(self):
        import build_icon_archive as bia

        self.assertTrue(ARCHIVE_PATH.is_file(), f"Missing archive: {ARCHIVE_PATH}")
        raw = ARCHIVE_PATH.read_bytes()
        magic, version = struct.unpack_from("<II", raw, 0)
        self.assertEqual(magic, 0x52414452)  # RDAR
        self.assertEqual(version, 12)

        info = bia.verify_archive(ARCHIVE_PATH)
        self.assertEqual(info["version"], 12)
        self.assertTrue(info["crc64_valid"])
        self.assertEqual(len(info["entries"]), 2)

        expected_hashes = sorted([bia.fnv1a64(XBM_DEPOT_PATH), bia.fnv1a64(ATLAS_DEPOT_PATH)])
        actual_hashes = [e["hash"] for e in info["entries"]]
        self.assertEqual(actual_hashes, expected_hashes)

        by_hash = {e["hash"]: e for e in info["entries"]}
        xbm_entry = by_hash[bia.fnv1a64(XBM_DEPOT_PATH)]
        atlas_entry = by_hash[bia.fnv1a64(ATLAS_DEPOT_PATH)]

        self.assertTrue(xbm_entry["cr2w_valid"])
        self.assertEqual(xbm_entry["data"][:4], b"CR2W")
        self.assertIn("CBitmapTexture", xbm_entry["names"])
        self.assertIn("TEXG_Generic_UI", xbm_entry["names"])

        self.assertTrue(atlas_entry["cr2w_valid"])
        self.assertEqual(atlas_entry["data"][:4], b"CR2W")
        self.assertIn("inkTextureAtlas", atlas_entry["names"])
        self.assertIn(PART_NAME, atlas_entry["names"])
        self.assertIn(XBM_DEPOT_PATH, atlas_entry["imports"])

    def test_verify_archive_rejects_corrupt_crc(self):
        import build_icon_archive as bia

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp_archive = Path(tmpdir) / "corrupt.archive"
            data = bytearray(ARCHIVE_PATH.read_bytes())
            # Flip a byte in the index table after header
            index_pos = struct.unpack_from("<Q", data, 8)[0]
            data[index_pos + 16] ^= 0xFF
            tmp_archive.write_bytes(data)
            with self.assertRaises(ValueError):
                bia.verify_archive(tmp_archive)

    def test_station_json_manifest_and_cross_references(self):
        import build_icon_archive as bia

        self.assertTrue(STATION_JSON_PATH.is_file(), f"Missing station.json: {STATION_JSON_PATH}")
        station = json.loads(STATION_JSON_PATH.read_text(encoding="utf-8"))

        self.assertEqual(station["name"], "radio_station_yandex_wave")
        self.assertEqual(station["frequency"], 104.9)
        self.assertEqual(station["displayName"], "Моя волна")
        self.assertNotIn("104.9", station["displayName"])
        self.assertEqual(station["icon"], PART_NAME)
        self.assertEqual(station["atlas"], ATLAS_DEPOT_PATH)
        self.assertFalse(station["atlas"].startswith("base\\"))
        self.assertIs(station["news"], False)
        self.assertIsInstance(station["tracks"], list)
        self.assertEqual(len(station["tracks"]), 1)
        self.assertEqual(station["tracks"][0]["url"], "http://127.0.0.1:47321/stream.mp3")
        self.assertEqual(station["tracks"][0]["title"], "Моя волна")

        info = bia.verify_archive(ARCHIVE_PATH)
        atlas_hash = bia.fnv1a64(station["atlas"].lower())
        by_hash = {e["hash"]: e for e in info["entries"]}
        self.assertIn(atlas_hash, by_hash)
        self.assertIn(station["icon"], by_hash[atlas_hash]["names"])


if __name__ == "__main__":
    unittest.main()
