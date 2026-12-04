#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Validate and compile the supplied OpenSampl Harmony catalog."""
import json
from pathlib import Path
import re
import sys

# Keep the original four genre indices for projects saved before the library.
GENRES = (
    "Hip-Hop", "Trap", "R&B", "Neo-Soul", "Afrobeats", "Boom Bap", "Cinematic",
    "Drill", "EDM", "Gospel", "Jazz", "Lo-Fi", "Pop", "Reggaeton",
    "Rock & Alternative", "Soul",
)
ROOTS = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}


def compile_catalog(source):
    library = json.loads(source.read_text(encoding="utf-8"))
    records = library["progressions"]
    if (library["schema_version"] != 1 or library["reference_tonic"] != "C" or
            library["count"] != len(records) or len(records) > 65535):
        raise ValueError("Unsupported harmony catalog header")

    chord_ids, chords, progressions, seen_ids = {}, [], [], set()
    genre_indices = {genre: [] for genre in GENRES}
    for index, entry in enumerate(records):
        external_id = entry["id"]
        if not re.fullmatch(r"OS_[0-9]{4}", external_id) or external_id in seen_ids:
            raise ValueError(f"Invalid or duplicate progression ID: {external_id}")
        seen_ids.add(external_id)
        tags = entry["genres"]
        if not tags or len(set(tags)) != len(tags) or not set(tags) <= genre_indices.keys():
            raise ValueError(f"Invalid genres on {external_id}")
        for tag in tags:
            genre_indices[tag].append(index)

        progression_chords = []
        if not 2 <= len(entry["chords"]) <= 8:
            raise ValueError(f"Unsupported number of chords on {external_id}")
        for chord in entry["chords"]:
            root, tones = chord["root"], tuple(chord["intervals"])
            symbol = re.fullmatch(r"([A-G])([b#]?)(.*)", chord["symbol"])
            if (not symbol or not 0 <= root < 12 or
                    (ROOTS[symbol[1]] + symbol[2].count("#") - symbol[2].count("b")) % 12 != root or
                    not 2 <= len(tones) <= 6 or tones != tuple(sorted(set(tones))) or
                    tones[0] != 0 or tones[-1] > 36):
                raise ValueError(f"Invalid chord on {external_id}: {chord}")
            key = root, tones, symbol[3], chord["symbol"]
            if key not in chord_ids:
                chord_ids[key] = len(chords)
                chords.append(key)
            progression_chords.append(chord_ids[key])
        progressions.append((entry["name"], int(external_id[3:]), progression_chords))
    if any(not entries for entries in genre_indices.values()):
        raise ValueError("Every catalog genre must contain a progression")

    quote = lambda text: json.dumps(text, ensure_ascii=False)
    lines = [
        "// Generated from data/opensampl-harmony.json. Do not edit.",
        "#pragma once",
        "#include <cstdint>",
        "namespace opensampl_harmony {",
        "struct Chord { const char* suffix; const char* reference; uint8_t root, count, intervals[6]; };",
        "struct Progression { const char* name; uint16_t id; uint8_t count; uint16_t chords[8]; };",
        "struct Genre { const char* name; const uint16_t* entries; int count; };",
        "inline constexpr Chord chords[] = {",
    ]
    for root, tones, suffix, reference in chords:
        lines.append(f"    {{{quote(suffix)}, {quote(reference)}, {root}, {len(tones)}, {{{', '.join(map(str, tones))}}}}},")
    lines.append("};\ninline constexpr Progression progressions[] = {")
    for name, entry_id, ids in progressions:
        lines.append(f"    {{{quote(name)}, {entry_id}, {len(ids)}, {{{', '.join(map(str, ids))}}}}},")
    lines.append("};")
    for i, indices in enumerate(genre_indices.values()):
        lines.append(f"inline constexpr uint16_t genre_{i}[] = {{")
        for j in range(0, len(indices), 20):
            lines.append(f"    {', '.join(map(str, indices[j:j + 20]))},")
        lines.append("};")
    lines.append("inline constexpr Genre genres[] = {")
    for i, (name, indices) in enumerate(genre_indices.items()):
        lines.append(f"    {{{quote(name)}, genre_{i}, {len(indices)}}},")
    lines.extend(("};", "} // namespace opensampl_harmony", ""))
    return "\n".join(lines)


if __name__ == "__main__":
    source, output = map(Path, sys.argv[1:])
    catalog = compile_catalog(source)
    output.parent.mkdir(parents=True, exist_ok=True)
    temporary = output.with_suffix(".tmp")
    temporary.write_text(catalog, encoding="utf-8")
    temporary.replace(output)
