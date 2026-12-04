#!/usr/bin/env python3
"""Package the XLand G2 sound library for the OpenSampl SD card."""
from argparse import ArgumentParser
from pathlib import Path, PurePosixPath
import json
import math
import re
import shutil
from zipfile import ZipFile


DESTINATION = PurePosixPath("OpenSampl/Instruments/XLand")
MAP_HEADER = "XPAND3-INSTRUMENT-1"


def content_files(source):
    files = {}
    for entry in source.infolist():
        parts = entry.filename.split("/")
        if entry.is_dir() or entry.filename.startswith("__MACOSX/") or len(parts) < 3 or parts[1] != "Content":
            continue
        relative = parts[2:]
        if any(part in ("", ".", "..") or "\\" in part for part in relative):
            raise ValueError(f"Invalid content path {entry.filename!r}")
        key = PurePosixPath(*relative).as_posix()
        if key in files:
            raise ValueError(f"Duplicate content path {key!r}")
        files[key] = entry
    if not files:
        raise ValueError("No XLand content found in the source ZIP")
    return files


def catalog(source, files):
    instruments = []
    for key, entry in sorted(files.items()):
        if not key.startswith("Instruments/") or not key.endswith(".xpi"):
            continue
        header, *rows = source.read(entry).decode("utf-8-sig").splitlines()
        if header != MAP_HEADER:
            raise ValueError(f"Unsupported map format in {key}")
        name = next((row[5:] for row in rows if row.startswith("name=")), "")
        zones = [row.split("\t") for row in rows if "\t" in row and not row.startswith("#")]
        if not name or not zones:
            raise ValueError(f"Missing name or zones in {key}")
        for row in zones:
            if len(row) not in (9, 10) or str(PurePosixPath(key).parent / row[8]) not in files:
                raise ValueError(f"Missing or invalid mapped sample in {key}: {row}")
        instruments.append({"map": key, "name": name, "regions": len(zones)})

    guide = source.read(files["PRESET-GUIDE.txt"]).decode("utf-8-sig")
    factory = guide.split("FACTORY PRESETS", 1)[1]
    presets = []
    for line in factory.splitlines():
        if not line.strip():
            if presets:
                break
            continue
        row = re.fullmatch(r"(\d+)\s+(.+?)\s*", line.strip())
        if not row:
            break
        number, name = row.groups()
        if int(number) != len(presets) + 1:
            raise ValueError("Factory presets are not in sequential order")
        presets.append({"id": int(number), "name": name})
    if not instruments or not presets:
        raise ValueError("Missing sampled instruments or factory presets")
    return {"format": 1, "instrument": "XLand!", "presets": presets, "instruments": instruments}


def add_programs(inventory, program_path):
    header, *rows = program_path.read_text(encoding="utf-8").splitlines()
    if header != "XLAND_FACTORY_PRESETS_V1" or len(rows) != len(inventory["presets"]):
        raise ValueError("Preset data does not match the source edition")
    for preset, row in zip(inventory["presets"], rows):
        number, name, *values = row.split("\t")
        if (int(number), name) != (preset["id"], preset["name"]):
            raise ValueError(f"Preset mismatch at position {number}")
        parameters = {}
        for value in values:
            key, _, number = value.partition("=")
            number = float(number)
            if not key or key in parameters or not math.isfinite(number):
                raise ValueError(f"Invalid parameter in {name!r}: {value}")
            parameters[key] = number
        for layer in "abcd":
            for field in ("on", "source", "sample", "sound", "level"):
                if f"{layer}_{field}" not in parameters:
                    raise ValueError(f"Missing layer parameter {layer}_{field} in {name!r}")
            slot = parameters[f"{layer}_sample"]
            if slot != int(slot) or not 0 <= slot <= len(inventory["instruments"]):
                raise ValueError(f"Unavailable sample slot in {name!r}: {slot}")
        preset["parameters"] = parameters


def pack(source_path, output, program_path):
    if output.exists():
        raise FileExistsError(output)
    partial = output.with_name(output.name + ".partial")
    try:
        with ZipFile(source_path) as source:
            files = content_files(source)
            inventory = catalog(source, files)
            add_programs(inventory, program_path)
            with ZipFile(partial, "x", compression=8, compresslevel=1) as target:
                for name, entry in sorted(files.items()):
                    with source.open(entry) as incoming, target.open(str(DESTINATION / name), "w") as outgoing:
                        shutil.copyfileobj(incoming, outgoing)
                target.writestr(str(DESTINATION / "library.json"), json.dumps(inventory, indent=2) + "\n")
        partial.rename(output)
    except FileExistsError:
        raise
    except BaseException:
        partial.unlink(missing_ok=True)
        raise
    return inventory


def main():
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="XLand G2 release ZIP")
    parser.add_argument("output", type=Path, help="Destination SD sound-library ZIP")
    parser.add_argument("--programs", required=True, type=Path, help="Factory parameter table from export_xland_presets")
    args = parser.parse_args()
    inventory = pack(args.source, args.output, args.programs)
    print(f"{len(inventory['instruments'])} sampled instruments, {len(inventory['presets'])} complete factory presets")


if __name__ == "__main__":
    main()
