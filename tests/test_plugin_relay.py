# SPDX-License-Identifier: AGPL-3.0-only
"""Contracts between the SamplOS USB screen and the computer relay."""
import io
import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import plugin_relay


class Connection:
    def __init__(self):
        self.payload = bytearray()

    def sendall(self, data):
        self.payload.extend(data)

    def makefile(self, _mode):
        parent = self

        class Output(io.BytesIO):
            def close(self):
                if not self.closed:
                    parent.payload.extend(self.getvalue())
                super().close()

        return Output()

    def receive(self):
        header, body = bytes(self.payload).split(b"\n", 1)
        status, length = header.split()
        assert int(length) == len(body)
        return status, body


class PluginRelayTests(unittest.TestCase):
    def test_catalog_keeps_effects_and_other_hosts(self):
        relay = plugin_relay.Relay()
        rows = [
            {"section": "knob-fx", "id": "dirty-delay", "name": "Dirty Delay"},
            {"section": "plugins", "id": "synth", "name": "Synth",
             "tags": ["instrument"], "hosts": ["melodee-sample"], "host_names": ["Melodee"]},
            {"section": "knob-fx", "id": "paid", "name": "Paid", "price": "paid"},
            {"section": "mods", "id": "launcher", "name": "Launcher"},
        ]
        client = Connection()
        with patch.object(plugin_relay, "read_json", return_value=rows):
            relay.command(client, "CATALOG")
        status, body = client.receive()
        self.assertEqual(status, b"OK")
        entries = {row["id"]: row for row in json.loads(body)}
        self.assertEqual(set(entries), {"knob-fx/dirty-delay", "knob-fx/paid", "plugins/synth"})
        self.assertTrue(entries["knob-fx/dirty-delay"]["canInstall"])
        self.assertFalse(entries["knob-fx/paid"]["canInstall"])
        self.assertEqual(entries["plugins/synth"]["hosts"], "Melodee")
        self.assertFalse(entries["plugins/synth"]["canInstall"])

    def test_release_selection_and_binary_response(self):
        relay = plugin_relay.Relay()
        base = "https://github.com/Maker/Delay/releases/download/delay-v1/"
        relay.entries = plugin_relay.normalize([{
            "section": "knob-fx", "id": "delay", "name": "Delay", "repo": "Maker/Delay",
            "latest_release": {"tag": "delay-v1"}, "release_prefix": "delay-",
        }])
        client = Connection()
        with patch.object(plugin_relay, "read_json", return_value={"assets": [
            {"name": "delay-mpc.zip", "browser_download_url": base + "delay-mpc.zip"},
            {"name": "delay-macos.zip", "browser_download_url": base + "delay-macos.zip"},
            {"name": "foreign-mpc.zip", "browser_download_url": base.replace("Maker", "Foreign") + "foreign-mpc.zip"},
        ]}) as reader:
            relay.command(client, "PACKAGES knob-fx/delay")
        self.assertEqual(json.loads(client.receive()[1]), ["delay-mpc.zip"])
        self.assertTrue(reader.call_args.args[0].endswith("/repos/Maker/Delay/releases/tags/delay-v1"))
        client = Connection()
        with patch.object(plugin_relay, "fetch", return_value=io.BytesIO(b"PK payload")) as download:
            relay.command(client, "INSTALL knob-fx/delay 0")
        download.assert_called_once_with(base + "delay-mpc.zip", plugin_relay.RELEASE_HOSTS)
        self.assertEqual(client.receive(), (b"OK", b"PK payload"))

    def test_refuses_unlisted_or_unselected_downloads(self):
        relay = plugin_relay.Relay()
        client = Connection()
        with patch.object(plugin_relay, "fetch") as fetch:
            for request in ["INSTALL https://example.test/x.zip 0", "INSTALL knob-fx/delay 0",
                            "PACKAGES knob-fx/../../unsafe"]:
                with self.assertRaises(ValueError):
                    relay.command(client, request)
            fetch.assert_not_called()
        self.assertFalse(plugin_relay.direct_zip("https://github.com@elsewhere.test/Maker/x/releases/download/v1/x.zip"))
        self.assertFalse(plugin_relay.direct_zip("https://github.com/Maker/x/archive/main.zip"))
