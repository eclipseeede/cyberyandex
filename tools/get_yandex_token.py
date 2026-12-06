#!/usr/bin/env python3
"""One-time Yandex Music OAuth token validator and config.json writer."""

from __future__ import annotations

import argparse
import getpass
import json
import sys
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any

ACCOUNT_STATUS_URL = "https://api.music.yandex.net/account/status"
YANDEX_CLIENT_HEADER = "YandexMusicAndroid/24023621"
DEFAULT_CONFIG_REL_PATH = Path("red4ext") / "plugins" / "YandexWave" / "config.json"

DEFAULT_CONFIG: dict[str, Any] = {
    "oauth_token": "",
    "stream_port": 47321,
    "preferred_bitrate_kbps": 192,
    "pause_when_inactive": True,
    "station_name": "Моя волна",
}


def scrub_token(text: str, token: str) -> str:
    """Redact any occurrence of the OAuth token from text."""
    clean = token.strip()
    if not clean:
        return text
    return text.replace(clean, "[REDACTED]")


def validate_account_status(body_bytes: bytes | str) -> dict[str, Any]:
    """Parse /account/status JSON and verify UID and active Yandex Plus status."""
    if isinstance(body_bytes, (bytes, bytearray)):
        try:
            text = bytes(body_bytes).decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ValueError("Invalid UTF-8 in /account/status response") from exc
    elif isinstance(body_bytes, str):
        text = body_bytes
    else:
        raise ValueError("Response body must be bytes or str")

    try:
        root = json.loads(text)
    except json.JSONDecodeError as exc:
        raise ValueError("Invalid JSON in /account/status response") from exc

    if not isinstance(root, dict):
        raise ValueError("/account/status JSON root must be an object")

    result = root.get("result")
    if not isinstance(result, dict):
        raise ValueError("Missing 'result' object in /account/status response")

    account = result.get("account")
    if not isinstance(account, dict):
        raise ValueError("Missing 'account' object in /account/status response")

    raw_uid = account.get("uid")
    if isinstance(raw_uid, bool) or raw_uid is None:
        uid = ""
    elif isinstance(raw_uid, int):
        uid = str(raw_uid)
    elif isinstance(raw_uid, str):
        uid = raw_uid.strip()
    else:
        uid = ""

    if not uid:
        raise ValueError("Missing non-empty account 'uid' in /account/status response")

    plus = result.get("plus")
    has_plus = isinstance(plus, dict) and plus.get("hasPlus") is True
    if not has_plus:
        raise ValueError("Yandex Plus subscription is required (hasPlus != true)")

    login = account.get("login")
    if not isinstance(login, str):
        login = ""

    display_name = account.get("displayName")
    if not isinstance(display_name, str):
        display_name = ""

    return {
        "uid": uid,
        "login": login,
        "display_name": display_name,
        "has_plus": True,
    }


def build_config_dict(existing: dict[str, Any] | None, token: str) -> dict[str, Any]:
    """Build updated config.json dictionary preserving existing settings."""
    clean_token = token.strip() if isinstance(token, str) else ""
    if not clean_token:
        raise ValueError("OAuth token must not be empty")

    config: dict[str, Any] = dict(DEFAULT_CONFIG)
    if existing is not None:
        if not isinstance(existing, dict):
            raise ValueError("Existing config must be a JSON object")
        for key, value in existing.items():
            if key != "oauth_token":
                config[key] = value

    config["oauth_token"] = clean_token
    return config


def fetch_account_status(token: str, timeout: float = 10.0) -> dict[str, Any]:
    """Validate OAuth token against Yandex Music /account/status."""
    clean_token = token.strip()
    if not clean_token:
        raise ValueError("OAuth token must not be empty")

    req = urllib.request.Request(
        ACCOUNT_STATUS_URL,
        headers={
            "Authorization": f"OAuth {clean_token}",
            "X-Yandex-Music-Client": YANDEX_CLIENT_HEADER,
            "Accept": "application/json;charset=utf-8",
        },
        method="GET",
    )

    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            body = resp.read()
    except urllib.error.HTTPError as exc:
        try:
            if exc.code in (401, 403):
                raise RuntimeError(f"Authentication failed (HTTP {exc.code})") from None
            reason = scrub_token(str(exc.reason), clean_token)
            raise RuntimeError(f"Yandex Music API error (HTTP {exc.code}): {reason}") from None
        finally:
            exc.close()
    except urllib.error.URLError as exc:
        reason = scrub_token(str(exc.reason), clean_token)
        raise RuntimeError(f"Network error contacting Yandex Music API: {reason}") from None

    return validate_account_status(body)


def resolve_config_path(config_arg: str | None, game_dir_arg: str | None) -> Path:
    """Resolve destination config.json path from CLI flags."""
    if config_arg:
        return Path(config_arg)
    if game_dir_arg:
        return Path(game_dir_arg) / DEFAULT_CONFIG_REL_PATH
    return DEFAULT_CONFIG_REL_PATH


def load_existing_config(path: Path) -> dict[str, Any] | None:
    """Load existing config.json if present."""
    if not path.exists():
        return None
    raw = path.read_text(encoding="utf-8-sig")
    parsed = json.loads(raw)
    if not isinstance(parsed, dict):
        raise ValueError(f"Existing config file is not a JSON object: {path}")
    return parsed


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Validate a Yandex Music OAuth token and write YandexWave config.json."
    )
    parser.add_argument(
        "--token-file",
        help="Path to a UTF-8 file containing the OAuth token (otherwise prompts securely).",
    )
    parser.add_argument(
        "--config",
        help="Explicit path to output config.json (default: red4ext/plugins/YandexWave/config.json).",
    )
    parser.add_argument(
        "--game-dir",
        help="Path to Cyberpunk 2077 root directory (writes <game-dir>/red4ext/plugins/YandexWave/config.json).",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=10.0,
        help="HTTP request timeout in seconds (default: 10).",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    token = ""

    try:
        if args.token_file:
            token = Path(args.token_file).read_text(encoding="utf-8-sig").strip()
        else:
            token = getpass.getpass("Enter Yandex Music OAuth token (input hidden): ").strip()

        if not token:
            print("Error: OAuth token is empty.", file=sys.stderr)
            return 1

        account_info = fetch_account_status(token, timeout=args.timeout)
        config_path = resolve_config_path(args.config, args.game_dir)
        existing = load_existing_config(config_path)
        updated = build_config_dict(existing, token)

        config_path.parent.mkdir(parents=True, exist_ok=True)
        config_path.write_text(
            json.dumps(updated, indent=2, ensure_ascii=False) + "\n",
            encoding="utf-8",
        )

        identity = account_info["login"] or f"uid={account_info['uid']}"
        print(
            f"Verified Yandex Plus account ({identity}, uid={account_info['uid']}). "
            f"Saved config to: {config_path}"
        )
        return 0
    except Exception as exc:
        safe_msg = scrub_token(str(exc), token)
        print(f"Error: {safe_msg}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
