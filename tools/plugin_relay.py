#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Relay Sample Mods releases to SamplOS over the MPC Sample's USB network."""
import argparse
import json
import re
import shutil
import socket
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

CATALOG = "https://samplemods.com/catalog.json"
PORT = 8088
MAX_ARCHIVE = 128 * 1024 * 1024
RELEASE_HOSTS = {"github.com", "raw.githubusercontent.com", "release-assets.githubusercontent.com",
                 "github-releases.githubusercontent.com", "objects.githubusercontent.com"}
ENTRY_ID = re.compile(r"(?:knob-fx|plugins)/[a-zA-Z0-9-]{1,100}\Z")
REPO = re.compile(r"[a-zA-Z0-9_.-]+/[a-zA-Z0-9_.-]+\Z")
DESKTOP_PACKAGE = re.compile(r"(^|[._ -])(source|sources|desktop|mac|macos|darwin|win|windows|win64|x64|x86_64|arm32|armv7|au|vst3)([._ -]|$)",
                             re.IGNORECASE)


def allowed_url(text, hosts):
    url = urllib.parse.urlsplit(text)
    return url.scheme == "https" and url.netloc.lower() in hosts


def direct_zip(text):
    if not isinstance(text, str) or not allowed_url(text, RELEASE_HOSTS):
        return False
    url = urllib.parse.urlsplit(text)
    return url.path.lower().endswith(".zip") and (
        url.hostname == "raw.githubusercontent.com" or
        url.hostname == "github.com" and bool(re.match(r"/[^/]+/[^/]+/releases/download/", url.path)))


class ReleaseRedirect(urllib.request.HTTPRedirectHandler):
    def __init__(self, hosts):
        self.hosts = hosts

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not allowed_url(newurl, self.hosts):
            raise ValueError("The release redirected outside its supported download host.")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def fetch(url, hosts):
    if not allowed_url(url, hosts):
        raise ValueError("Unsupported download host.")
    opener = urllib.request.build_opener(ReleaseRedirect(hosts))
    return opener.open(urllib.request.Request(url, headers={"User-Agent": "SamplOS-Plugin-Relay"}), timeout=20)


def read_json(url, host, budget):
    with fetch(url, {host}) as remote:
        data = remote.read(budget + 1)
    if len(data) > budget:
        raise ValueError("The catalog response is too large.")
    return json.loads(data)


def normalize(raw):
    if not isinstance(raw, list):
        raise ValueError("The Sample Mods catalog format has changed.")
    entries = {}
    for item in raw:
        if not isinstance(item, dict):
            continue
        section = item.get("section", "")
        key = f"{section}/{item.get('id', '')}"
        if not ENTRY_ID.fullmatch(key) or not isinstance(item.get("name"), str):
            continue
        tags = item.get("tags") or []
        hosts = item.get("hosts") or []
        release = item.get("latest_release") or {}
        kind = "effect" if section == "knob-fx" else "instrument" if "instrument" in tags else "plugin"
        compatible = kind == "effect" or any(str(host).lower().startswith(("samplos", "opensampl")) for host in hosts)
        entries[key] = {
            "item": item,
            "row": {"id": key, "kind": kind, "name": item["name"][:100],
                    "maker": str(item.get("author") or "")[:85],
                    "description": str(item.get("description") or "")[:240],
                    "version": str(release.get("label") or item.get("version") or "")[:50],
                    "hosts": ", ".join(map(str, item.get("host_names") or []))[:100],
                    "canInstall": compatible and item.get("price") != "paid"}
        }
    return entries


def release_packages(entry):
    if not entry["row"]["canInstall"]:
        return []
    item = entry["item"]
    options = {}
    for asset in item.get("downloads") or []:
        if isinstance(asset, dict) and direct_zip(asset.get("url")):
            options[asset["url"]] = str(asset.get("label") or asset["url"].rsplit("/", 1)[-1])[:100]
    repo = item.get("repo") or ""
    tag = (item.get("latest_release") or {}).get("tag") or ""
    prefix = item.get("release_prefix") or ""
    if not options and REPO.fullmatch(repo) and tag and tag.startswith(prefix):
        api = f"https://api.github.com/repos/{repo}/releases/tags/{urllib.parse.quote(tag, safe='')}"
        release = read_json(api, "api.github.com", 2 * 1024 * 1024)
        for asset in release.get("assets", []):
            name = str(asset.get("name", ""))
            url = asset.get("browser_download_url")
            if (name.lower().endswith(".zip") and not DESKTOP_PACKAGE.search(name) and direct_zip(url)
                    and urllib.parse.urlsplit(url).path.lower().startswith(f"/{repo.lower()}/releases/download/")):
                options[url] = name[:100]
    return list(options.items())[:32]


def payload(client, status, data):
    client.sendall(f"{status} {len(data)}\n".encode("ascii") + data)


class Relay:
    def __init__(self):
        self.entries = {}
        self.packages = {}

    def command(self, client, line):
        fields = line.split()
        if fields == ["CATALOG"]:
            self.entries = normalize(read_json(CATALOG, "samplemods.com", 4 * 1024 * 1024))
            self.packages.clear()
            rows = sorted((entry["row"] for entry in self.entries.values()), key=lambda row: row["name"].casefold())
            payload(client, "OK", json.dumps(rows, ensure_ascii=False).encode())
            print(f"Sent {len(rows)} Sample Mods listings.", flush=True)
            return
        if len(fields) < 2 or not ENTRY_ID.fullmatch(fields[1]) or fields[1] not in self.entries:
            raise ValueError("Scan Sample Mods again to refresh this listing.")
        action, key = fields[:2]
        if action == "PACKAGES" and len(fields) == 2:
            options = release_packages(self.entries[key])
            self.packages[key] = options
            payload(client, "OK", json.dumps([label for _, label in options], ensure_ascii=False).encode())
            return
        if action != "INSTALL" or len(fields) != 3 or not fields[2].isdigit():
            raise ValueError("Unknown SamplOS request.")
        index = int(fields[2])
        options = self.packages.get(key, [])
        if not 0 <= index < len(options):
            raise ValueError("Reopen the release list on the MPC.")
        url, label = options[index]
        print(f"Downloading {label}…", flush=True)
        with tempfile.TemporaryFile() as archive, fetch(url, RELEASE_HOSTS) as remote:
            size = 0
            while True:
                data = remote.read(65536)
                if not data:
                    break
                size += len(data)
                if size > MAX_ARCHIVE:
                    raise ValueError("The release ZIP exceeds 128 MB.")
                archive.write(data)
            archive.seek(0)
            client.sendall(f"OK {size}\n".encode("ascii"))
            with client.makefile("wb") as output:
                shutil.copyfileobj(archive, output, 65536)
            print(f"Sent {label}.", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.155.1", help="MPC USB network address")
    args = parser.parse_args()
    relay = Relay()
    print("Sample Mods relay ready. Open Settings > Plugin Manager on the MPC, then press B2 to scan.", flush=True)
    try:
        while True:
            try:
                with socket.create_connection((args.host, PORT), timeout=1.5) as client:
                    client.settimeout(30)
                    with client.makefile("rb") as incoming:
                        line = incoming.readline(512)
                    if not line.endswith(b"\n"):
                        continue
                    try:
                        relay.command(client, line.decode("ascii").strip())
                    except (ValueError, urllib.error.URLError) as error:
                        print(error, flush=True)
                        payload(client, "ERR", str(error).encode()[:500])
            except OSError:
                time.sleep(0.75)
    except KeyboardInterrupt:
        print("\nRelay stopped.")


if __name__ == "__main__":
    main()
