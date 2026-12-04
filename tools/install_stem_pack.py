#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Copy the standalone stem runtime from your SampQOL ZIP to your OpenSamplOS card."""

import argparse
import hashlib
from pathlib import Path
import shutil
import tempfile
import zipfile

PAYLOAD = (
    "stem-worker",
    "lib/libonnxruntime.so.1",
    "Models/vocals.onnx",
    "Models/drums.onnx",
    "Models/bass.onnx",
    "Models/other.onnx",
)


def install(archive_path, card):
    if card.name.casefold() != "opensamplos" or not card.is_mount():
        raise ValueError("Select the mounted OpenSamplOS SD card.")
    destination = card / "OpenSampl" / "StemRuntime"
    if destination.exists():
        raise ValueError(f"A stem pack is already present at {destination}.")
    with zipfile.ZipFile(archive_path) as archive:
        prefix = next((name.removesuffix("runtime.sha256") for name in archive.namelist()
                       if name.endswith("/autorun/sampqol-stems/runtime.sha256")), None)
        if prefix is None:
            raise ValueError("The ZIP is missing the standalone sampqol-stems runtime.")
        manifest = dict(reversed(line.split()) for line in archive.read(prefix + "runtime.sha256").decode().splitlines())
        destination.parent.mkdir(parents=True, exist_ok=True)
        stage = Path(tempfile.mkdtemp(prefix=".stem-pack-", dir=destination.parent))
        try:
            for name in PAYLOAD:
                target = stage / name
                target.parent.mkdir(parents=True, exist_ok=True)
                with archive.open(prefix + name) as source, target.open("wb") as output:
                    shutil.copyfileobj(source, output)
                if name in ("stem-worker", "lib/libonnxruntime.so.1"):
                    if manifest.get(name) != hashlib.sha256(target.read_bytes()).hexdigest():
                        raise ValueError(f"Checksum mismatch for {name}.")
            if destination.exists():
                raise ValueError(f"A stem pack is already present at {destination}.")
            stage.rename(destination)
        finally:
            if stage.exists():
                shutil.rmtree(stage)
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="your original SampQOL-Stems-Grid64 ZIP")
    parser.add_argument("card", type=Path, help="mounted OpenSamplOS card, such as /Volumes/OPENSAMPLOS")
    args = parser.parse_args()
    try:
        print(f"Stem pack ready at {install(args.archive, args.card.resolve())}")
    except (OSError, ValueError, KeyError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"{exc}\n")


if __name__ == "__main__":
    main()
