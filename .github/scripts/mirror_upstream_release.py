#!/usr/bin/env python3
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

UPSTREAM = "Veliathon/UnofficialExanimaMPMod"
REPO = os.environ.get("GITHUB_REPOSITORY", "joshk418/UnofficialExanimaMPMod")
TOKEN = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN")
ROOT = Path(os.environ.get("GITHUB_WORKSPACE") or Path(__file__).resolve().parents[2])
DIST = ROOT / "dist"
API = "https://api.github.com"


def fail(message):
    print(f"error: {message}", file=sys.stderr)
    raise SystemExit(1)


def set_output(key, value):
    line = f"{key}={value}"
    output = os.environ.get("GITHUB_OUTPUT")
    if output:
        with open(output, "a", encoding="utf-8") as handle:
            handle.write(line + "\n")
    print(line)


def request_url(url, accept, raw=False):
    headers = {
        "Accept": accept,
        "User-Agent": "ueMM-release-mirror",
        "X-GitHub-Api-Version": "2022-11-28",
    }
    if TOKEN:
        headers["Authorization"] = f"Bearer {TOKEN}"
    request = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(request, timeout=120) as response:
        body = response.read()
    return body if raw else json.loads(body.decode("utf-8"))


def api(path, raw=False, accept="application/vnd.github+json"):
    return request_url(API + path, accept, raw=raw)


def version_key(tag):
    match = re.search(r"(\d+(?:\.\d+)*)", tag or "")
    return tuple(int(part) for part in match.group(1).split(".")) if match else ()


def latest_stable_release():
    releases = api(f"/repos/{UPSTREAM}/releases?per_page=100")
    stable = [release for release in releases if not release.get("draft") and not release.get("prerelease")]
    if not stable:
        return None
    return max(stable, key=lambda release: (version_key(release.get("tag_name")), release.get("published_at") or ""))


def existing_release(tag):
    releases = api(f"/repos/{REPO}/releases?per_page=100")
    return next((release for release in releases if release.get("tag_name") == tag), None)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def archive_root(names):
    roots = set()
    for name in names:
        normalized = name.replace("\\", "/")
        if not normalized or normalized.startswith("__MACOSX/"):
            continue
        roots.add(normalized.split("/", 1)[0])
    if len(roots) == 1:
        root = next(iter(roots))
        if all(name == root or name.startswith(root + "/") for name in names if name.strip("/")):
            return root + "/"
    return ""


def skip_upstream_file(name):
    if not name or name.endswith("/"):
        return True
    if name.startswith(".github/") or name.startswith("__MACOSX/"):
        return True
    if name in {".gitignore", ".gitattributes", "AGENTS.md", "Play UEMM + Heal.cmd"}:
        return True
    if name.startswith("ExanimaHealMod/"):
        return True
    return False


def extract_asset(asset_path, staging):
    with zipfile.ZipFile(asset_path) as archive:
        root = archive_root(archive.namelist())
        for info in archive.infolist():
            if info.is_dir():
                continue
            name = info.filename.replace("\\", "/")
            if root and name.startswith(root):
                name = name[len(root):]
            name = name.lstrip("/")
            if skip_upstream_file(name) or ".." in Path(name).parts:
                continue
            target = staging / name
            target.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(info) as source, open(target, "wb") as destination:
                shutil.copyfileobj(source, destination)


def copy_heal_mod(staging):
    source = ROOT / "ExanimaHealMod"
    required = [
        source / "bin" / "heal_spell.dll",
        source / "bin" / "heal_watcher.exe",
        source / "bin" / "config.json",
        ROOT / "Play UEMM + Heal.cmd",
    ]
    missing = [str(path) for path in required if not path.is_file()]
    if missing:
        fail("missing heal-mod files: " + ", ".join(missing))

    shutil.copytree(
        source,
        staging / "ExanimaHealMod",
        dirs_exist_ok=True,
        ignore=shutil.ignore_patterns("build", "__pycache__", "*.log", ".gitignore"),
    )
    shutil.copy2(ROOT / "Play UEMM + Heal.cmd", staging / "Play UEMM + Heal.cmd")

    for command in staging.rglob("*.cmd"):
        data = command.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")
        command.write_bytes(data)


def write_heal_readme(staging, release, tag, version):
    text = f"""ExanimaHealMod for Unofficial Exanima Multiplayer Mod {version}
================================================================

This fork release is based on upstream stable release {tag}:
{release.get("html_url", "")}

Start Play UEMM + Heal.cmd, not Exanima Co-op.exe, when you want the heal mod.

How it works
- The launcher starts heal_watcher.exe, waits for exanima_coop.dll, then injects heal_spell.dll.
- Press F8 in game to heal 0.05 permanent health for 0.25 Focus. Cooldown is 1 second.
- Focus must cover the cost. Dead, full-health, or low-Focus casts do nothing.

Configuration
- Edit ExanimaHealMod\\bin\\config.json, then restart the game.
- Logs: %APPDATA%\\ExanimaHealMod\\watcher.log and heal_spell.log.

Caveats
- Experimental, AI-written software. Back up your saves.
- The heal mod was verified against Exanima V 0.9.5.2g. If upstream changes the supported game build, the offsets may not work.
- UEMM and its files remain under the upstream LICENSE.txt. This fork adds the heal mod only.
"""
    (staging / "HEAL-MOD.txt").write_text(text, encoding="utf-8", newline="\r\n")


def build_zip(staging, destination):
    with zipfile.ZipFile(destination, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for path in sorted(staging.rglob("*")):
            if path.is_file():
                archive.write(path, path.relative_to(staging).as_posix())


def main():
    release = latest_stable_release()
    if not release:
        print("No stable upstream release found.")
        set_output("skip", "true")
        return

    tag = release["tag_name"]
    mirror_tag = f"{tag}-heal"
    existing = existing_release(mirror_tag)
    if existing:
        print(f"Already mirrored upstream release {tag} as {mirror_tag}.")
        set_output("skip", "true")
        return

    zips = [asset for asset in release.get("assets", []) if asset.get("name", "").lower().endswith(".zip")]
    if not zips:
        fail(f"upstream release {tag} has no zip asset")

    version = tag[1:] if tag.startswith("v") else tag
    expected_name = f"uemm-{version}.zip".lower()
    asset = next((item for item in zips if item.get("name", "").lower() == expected_name), zips[0])

    DIST.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ueMM-mirror-") as temporary:
        temporary_path = Path(temporary)
        asset_path = temporary_path / asset.get("name", "upstream.zip")
        download_url = asset.get("url") or asset["browser_download_url"]
        asset_path.write_bytes(request_url(download_url, "application/octet-stream", raw=True))

        upstream_sha = sha256(asset_path)
        digest = asset.get("digest", "")
        if digest.startswith("sha256:") and upstream_sha != digest[7:]:
            fail(f"upstream asset digest mismatch for {asset['name']}")

        staging = temporary_path / "staging"
        staging.mkdir()
        extract_asset(asset_path, staging)

        for relative in ["Exanima Co-op.exe", "Exanima Co-op._pth", "gui/coop_launcher.dll", "README.md", "LICENSE.txt"]:
            if not (staging / relative).is_file():
                fail(f"upstream release is missing {relative}")

        copy_heal_mod(staging)
        write_heal_readme(staging, release, tag, version)

        zip_path = DIST / f"UEMM-{version}-Heal.zip"
        build_zip(staging, zip_path)

    mirror_sha = sha256(zip_path)

    header = (
        f"> [!IMPORTANT]\n"
        f"> This is a fork release, not an official upstream release. It mirrors upstream `{tag}` and adds the heal mod.\n"
        f"> Download `{zip_path.name}` and start `Play UEMM + Heal.cmd`.\n\n"
    )
    body = header + (release.get("body") or "").strip()
    if body:
        body += "\n\n---\n\n"
    body += f"""## This fork release

This mirrors the upstream stable release `{tag}` and adds `ExanimaHealMod`.

- Download `{zip_path.name}` and start `Play UEMM + Heal.cmd`.
- Press F8 to heal 0.05 permanent health for 0.25 Focus.
- Read `HEAL-MOD.txt` for config, logs, and caveats.
- The heal mod was verified against Exanima `V 0.9.5.2g`; a change to the supported game build may break its offsets.

Upstream release: {release.get("html_url", "")}

Upstream asset SHA-256: `{upstream_sha}`
Fork asset SHA-256: `{mirror_sha}`
"""
    body_path = DIST / "release-body.md"
    body_path.write_text(body, encoding="utf-8")

    set_output("skip", "false")
    set_output("tag", mirror_tag)
    set_output("title", f"{release.get('name') or f'Unofficial Exanima Multiplayer Mod {version}'} + Heal Mod")
    set_output("asset", zip_path.as_posix())
    set_output("body", body_path.as_posix())
    print(f"Prepared {zip_path} ({mirror_sha}).")


if __name__ == "__main__":
    main()
