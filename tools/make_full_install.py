#!/usr/bin/env python3
"""Combine a boot release and verified offline runtimes into one SD-card ZIP."""

import argparse
from copy import copy
import hashlib
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

STEM_FILES = (
    "stem-worker", "lib/libonnxruntime.so.1",
    "Models/vocals.onnx", "Models/drums.onnx", "Models/bass.onnx", "Models/other.onnx",
    "LICENSE-Spleeter", "LICENSE-ONNXRuntime", "ThirdPartyNotices-ONNXRuntime.txt",
    "MODEL-SOURCE.txt",
)
AI_FILES = (
    "sat-generate", "sat-generate-a55", "LICENSE.md", "NOTICE", "LICENSE_T5.md",
    "LICENSE-sa3.cpp", "LICENSE-ggml",
    "Models/t5-base-encoder-0.1B-v1.0-Q4_K_M.gguf",
    "Models/stable-audio-open-small-dit-0.3B-v1.0-Q5_K_M.gguf",
    "Models/stable-audio-open-small-oobleck-v1.0-F16.gguf",
)
FEATURES = """Offline tools included
----------------------
OpenSampl/StemRuntime contains the stem separator. Open Sample Edit > Stems
to choose stems and destination pads. Separation runs on the MPC and saves
WAVs under OpenSampl/Stems.

OpenSampl/AI contains the offline one-shot generator. On the main screen, stop
the transport, select a pad and press SHIFT + KNOB FX to enter a prompt.
Generated WAVs are saved in Generated Samples at the card root.

POWERED BY STABILITY AI
The Stable Audio Open Small weights are under the Stability AI Community
License. See OpenSampl/AI/LICENSE.md and OpenSampl/AI/NOTICE for the terms
and model conversion details.

"""


def copy_entry(source, destination, name):
    info = copy(source.getinfo(name))
    with source.open(name) as reader, destination.open(info, "w") as writer:
        shutil.copyfileobj(reader, writer)


def package(boot, stem, ai, ai_update, output):
    with ZipFile(boot) as boot_zip, ZipFile(ai) as ai_zip, ZipFile(ai_update) as update_zip:
        readme = boot_zip.read("README.txt").decode()
        readme = readme.replace(
            "Copy the entire autorun folder to the top level of the card. Verify that",
            "Copy autorun and OpenSampl to the top level of the card. On an existing\n"
            "   card, merge the OpenSampl folder to keep your projects. Verify that",
        )
        start = readme.index("Optional sample separation")
        end = readme.index("To return to the stock app", start)
        readme = readme[:start] + FEATURES + readme[end:]
        with TemporaryDirectory(prefix=".full-install-", dir=output.parent) as temp:
            staged = Path(temp) / output.name
            with ZipFile(staged, "w", compression=ZIP_DEFLATED, compresslevel=3) as archive:
                for name in boot_zip.namelist():
                    if name not in {"README.txt", "tools/install_stem_pack.py"}:
                        copy_entry(boot_zip, archive, name)
                archive.writestr("README.txt", readme)
                for name in STEM_FILES:
                    archive.write(stem / name, "OpenSampl/StemRuntime/" + name)
                for name in AI_FILES:
                    origin = update_zip if name == "sat-generate-a55" else ai_zip
                    copy_entry(origin, archive, "OpenSampl/AI/" + name)
            with ZipFile(staged) as archive:
                corrupt = archive.testzip()
                if corrupt is not None:
                    raise ValueError(f"Failed archive integrity check: {corrupt}")
            with staged.open("rb") as handle:
                digest = hashlib.file_digest(handle, "sha256").hexdigest()
            staged.replace(output)
            output.with_suffix(".zip.sha256").write_text(f"{digest}  {output.name}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot", type=Path)
    parser.add_argument("stem", type=Path, help="Staged upstream Spleeter runtime folder")
    parser.add_argument("ai", type=Path, help="Offline AI pack ZIP")
    parser.add_argument("ai_update", type=Path, help="A55 runner ZIP")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    package(args.boot, args.stem, args.ai, args.ai_update, args.output)


if __name__ == "__main__":
    main()
