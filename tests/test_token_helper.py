import io
import json
import sys
import tempfile
import unittest
import urllib.error
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parent.parent
TOOLS_DIR = REPO_ROOT / "tools"
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))


class FakeHttpResponse:
    def __init__(self, body_bytes: bytes, status: int = 200):
        self._body = body_bytes
        self.status = status

    def read(self) -> bytes:
        return self._body

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        return False


class TestTokenHelper(unittest.TestCase):
    def test_validate_account_status_valid_plus(self):
        import get_yandex_token as gyt

        payload = json.dumps(
            {
                "invocationInfo": {"req-id": "1"},
                "result": {
                    "account": {
                        "uid": 123456789,
                        "login": "v_nightcity",
                        "displayName": "V",
                    },
                    "plus": {"hasPlus": True},
                },
            }
        ).encode("utf-8")

        info = gyt.validate_account_status(payload)
        self.assertEqual(info["uid"], "123456789")
        self.assertEqual(info["login"], "v_nightcity")
        self.assertTrue(info["has_plus"])

    def test_validate_account_status_rejects_no_plus(self):
        import get_yandex_token as gyt

        no_plus = json.dumps(
            {
                "result": {
                    "account": {"uid": 42, "login": "free_user"},
                    "plus": {"hasPlus": False},
                }
            }
        ).encode("utf-8")
        with self.assertRaises(ValueError):
            gyt.validate_account_status(no_plus)

        missing_plus = json.dumps(
            {
                "result": {
                    "account": {"uid": 42, "login": "free_user"},
                }
            }
        ).encode("utf-8")
        with self.assertRaises(ValueError):
            gyt.validate_account_status(missing_plus)

    def test_validate_account_status_rejects_invalid_payloads(self):
        import get_yandex_token as gyt

        bad_payloads = [
            b"",
            b"not json",
            b"[]",
            b"{}",
            json.dumps({"result": {}}).encode("utf-8"),
            json.dumps({"result": {"account": {}, "plus": {"hasPlus": True}}}).encode("utf-8"),
            json.dumps(
                {"result": {"account": {"uid": ""}, "plus": {"hasPlus": True}}}
            ).encode("utf-8"),
        ]
        for raw in bad_payloads:
            with self.subTest(raw=raw):
                with self.assertRaises(ValueError):
                    gyt.validate_account_status(raw)

    def test_build_config_dict_defaults_and_preserves_settings(self):
        import get_yandex_token as gyt

        fresh = gyt.build_config_dict(None, "  y0_secret_token_abc  ")
        self.assertEqual(fresh["oauth_token"], "y0_secret_token_abc")
        self.assertEqual(fresh["stream_port"], 47321)
        self.assertEqual(fresh["preferred_bitrate_kbps"], 192)
        self.assertIs(fresh["pause_when_inactive"], True)
        self.assertEqual(fresh["station_name"], "Моя волна")

        existing = {
            "oauth_token": "old_token",
            "stream_port": 48123,
            "preferred_bitrate_kbps": 320,
            "pause_when_inactive": False,
            "station_name": "Custom Wave",
        }
        updated = gyt.build_config_dict(existing, "y0_new_token_xyz")
        self.assertEqual(updated["oauth_token"], "y0_new_token_xyz")
        self.assertEqual(updated["stream_port"], 48123)
        self.assertEqual(updated["preferred_bitrate_kbps"], 320)
        self.assertIs(updated["pause_when_inactive"], False)
        self.assertEqual(updated["station_name"], "Custom Wave")

        with self.assertRaises(ValueError):
            gyt.build_config_dict(None, "   \n\t ")

    def test_main_token_file_sends_required_headers_writes_config_and_never_echoes_token(self):
        import get_yandex_token as gyt

        secret = "y0_AgAAAA_SUPER_SECRET_TOKEN_999"
        captured_requests = []

        def fake_urlopen(req, timeout=10):
            captured_requests.append(req)
            body = json.dumps(
                {
                    "result": {
                        "account": {"uid": 987654, "login": "samurai"},
                        "plus": {"hasPlus": True},
                    }
                }
            ).encode("utf-8")
            return FakeHttpResponse(body)

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            token_file = tmp / "token.txt"
            token_file.write_text(f"  {secret}\n", encoding="utf-8")
            config_path = tmp / "red4ext" / "plugins" / "YandexWave" / "config.json"

            stdout_buf = io.StringIO()
            stderr_buf = io.StringIO()
            with (
                mock.patch("urllib.request.urlopen", side_effect=fake_urlopen),
                redirect_stdout(stdout_buf),
                redirect_stderr(stderr_buf),
            ):
                exit_code = gyt.main(
                    ["--token-file", str(token_file), "--config", str(config_path)]
                )

            self.assertEqual(exit_code, 0)
            self.assertEqual(len(captured_requests), 1)
            req = captured_requests[0]
            self.assertEqual(req.full_url, "https://api.music.yandex.net/account/status")
            headers = {k.lower(): v for k, v in req.header_items()}
            self.assertEqual(headers.get("authorization"), f"OAuth {secret}")
            self.assertEqual(
                headers.get("x-yandex-music-client"), "YandexMusicAndroid/24023621"
            )

            self.assertTrue(config_path.is_file())
            written = json.loads(config_path.read_text(encoding="utf-8"))
            self.assertEqual(written["oauth_token"], secret)
            self.assertEqual(written["stream_port"], 47321)
            self.assertEqual(written["preferred_bitrate_kbps"], 192)
            self.assertIs(written["pause_when_inactive"], True)
            self.assertEqual(written["station_name"], "Моя волна")

            combined_out = stdout_buf.getvalue() + "\n" + stderr_buf.getvalue()
            self.assertNotIn(secret, combined_out)

    def test_main_getpass_preserves_existing_config(self):
        import get_yandex_token as gyt

        secret = "y0_MASKED_INPUT_TOKEN_777"

        def fake_urlopen(req, timeout=10):
            body = json.dumps(
                {
                    "result": {
                        "account": {"uid": "555", "login": "johnny"},
                        "plus": {"hasPlus": True},
                    }
                }
            ).encode("utf-8")
            return FakeHttpResponse(body)

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            config_path = tmp / "red4ext" / "plugins" / "YandexWave" / "config.json"
            config_path.parent.mkdir(parents=True, exist_ok=True)
            config_path.write_text(
                json.dumps(
                    {
                        "oauth_token": "old_secret",
                        "stream_port": 49000,
                        "preferred_bitrate_kbps": 320,
                        "pause_when_inactive": False,
                        "station_name": "Night City Wave",
                    },
                    ensure_ascii=False,
                    indent=2,
                ),
                encoding="utf-8",
            )

            stdout_buf = io.StringIO()
            stderr_buf = io.StringIO()
            with (
                mock.patch("getpass.getpass", return_value=secret),
                mock.patch("urllib.request.urlopen", side_effect=fake_urlopen),
                redirect_stdout(stdout_buf),
                redirect_stderr(stderr_buf),
            ):
                exit_code = gyt.main(["--game-dir", str(tmp)])

            self.assertEqual(exit_code, 0)
            written = json.loads(config_path.read_text(encoding="utf-8"))
            self.assertEqual(written["oauth_token"], secret)
            self.assertEqual(written["stream_port"], 49000)
            self.assertEqual(written["preferred_bitrate_kbps"], 320)
            self.assertIs(written["pause_when_inactive"], False)
            self.assertEqual(written["station_name"], "Night City Wave")

            combined_out = stdout_buf.getvalue() + "\n" + stderr_buf.getvalue()
            self.assertNotIn(secret, combined_out)

    def test_main_failure_never_writes_config_or_leaks_token(self):
        import get_yandex_token as gyt

        secret = "y0_FAILED_SECRET_TOKEN_111"

        def fake_http_error(req, timeout=10):
            raise urllib.error.HTTPError(
                req.full_url,
                401,
                f"Unauthorized for {secret}",
                hdrs={},
                fp=io.BytesIO(b'{"error": {"name": "session-expired"}}'),
            )

        with tempfile.TemporaryDirectory() as tmpdir:
            tmp = Path(tmpdir)
            config_path = tmp / "config.json"

            stdout_buf = io.StringIO()
            stderr_buf = io.StringIO()
            with (
                mock.patch("getpass.getpass", return_value=secret),
                mock.patch("urllib.request.urlopen", side_effect=fake_http_error),
                redirect_stdout(stdout_buf),
                redirect_stderr(stderr_buf),
            ):
                exit_code = gyt.main(["--config", str(config_path)])

            self.assertNotEqual(exit_code, 0)
            self.assertFalse(config_path.exists())
            combined_out = stdout_buf.getvalue() + "\n" + stderr_buf.getvalue()
            self.assertNotIn(secret, combined_out)


if __name__ == "__main__":
    unittest.main()
