#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Compile the illustrated OpenSampl manual for the MPC or a browser."""
import argparse
import base64
from dataclasses import dataclass, field
from html import escape
import json
from pathlib import Path
import re


@dataclass
class Page:
    title: str
    lines: list[str] = field(default_factory=list)
    image: Path | None = None
    caption: str = ""


def load(source):
    sections = []
    page = None
    for line in source.read_text(encoding="utf-8").splitlines():
        if line.startswith("## "):
            sections.append((line[3:], []))
            page = None
        elif line.startswith("### ") and sections:
            page = Page(line[4:])
            sections[-1][1].append(page)
        elif line.startswith("# ") or (not line and page is None):
            continue
        elif page is None:
            raise ValueError(f"Text outside a manual page: {line}")
        elif image := re.fullmatch(r"!\[(.+)\]\((manual-images/[a-z0-9-]+\.png)\)", line):
            if page.image or any(page.lines):
                raise ValueError(f"An illustration must have its own page: {page.title}")
            page.caption, image_path = image.groups()
            page.image = source.parent / image_path
        else:
            if page.image and line:
                raise ValueError(f"Unexpected text next to an illustration: {page.title}")
            page.lines.append(line)
    if not sections or any(not pages for _, pages in sections):
        raise ValueError("Every chapter needs at least one page")
    for _, pages in sections:
        for item in pages:
            if not item.image and not any(item.lines):
                raise ValueError(f"Empty manual page: {item.title}")
    return sections


def header(sections):
    def quote(value):
        return json.dumps(value, ensure_ascii=False)

    images = {}
    for _, pages in sections:
        for page in pages:
            if page.image:
                images.setdefault(page.image, f"image_{len(images)}")

    header_lines = [
        "// Generated from docs/OPENSAMPL-MANUAL.md. Do not edit.",
        "#pragma once",
        "#include <cstddef>",
        "namespace opensampl_manual {",
        "struct Page { const char* title; const char* body; const unsigned char* image; std::size_t size; };",
        "struct Chapter { const char* title; const Page* pages; int count; };",
    ]
    for image, name in images.items():
        data = image.read_bytes()
        header_lines.append(f"inline constexpr unsigned char {name}[] = {{")
        for i in range(0, len(data), 24):
            header_lines.append("    " + ",".join(f"0x{x:02x}" for x in data[i:i+24]) + ",")
        header_lines.append("};")
    for index, (_, pages) in enumerate(sections):
        header_lines.append(f"inline constexpr Page pages_{index}[] = {{")
        for page in pages:
            content = page.caption if page.image else "\n".join(page.lines).strip().replace("`", "")
            content = re.sub(r"\*\*([^*\n]+)\*\*", r"\1", content)
            data = f"{images[page.image]}, sizeof({images[page.image]})" if page.image else "nullptr, 0"
            header_lines.append(f"    {{{quote(page.title)}, {quote(content)}, {data}}},")
        header_lines.append("};")
    header_lines.append("inline constexpr Chapter chapters[] = {")
    for index, (title, pages) in enumerate(sections):
        header_lines.append(f"    {{{quote(title)}, pages_{index}, {len(pages)}}},")
    header_lines.extend(("};", "} // namespace opensampl_manual", ""))
    return "\n".join(header_lines)


def browser(sections):
    items = ['''<!doctype html>
<html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>OpenSampl User Manual</title>
<style>
:root{color-scheme:dark;--ink:#ecf3f4;--muted:#aabdc1;--accent:#8de1c9;--panel:#18252c}
*{box-sizing:border-box}body{margin:0;color:var(--ink);background:#10191e;font:16px/1.62 system-ui,sans-serif}
header{padding:3rem 0 2rem;border-bottom:1px solid #30444c}main,header>div{width:min(900px,92%);margin:auto}
h1,h2,h3{line-height:1.18}h1{font-size:clamp(2rem,5vw,3.5rem);margin:0;letter-spacing:-.05em}
h2{color:var(--accent);margin:0 0 1rem}h3{margin:1.55rem 0 .4rem}
p{max-width:71ch;margin:.45rem 0 .8rem}nav,section{padding:1.6rem 0;border-bottom:1px solid #30444c}
nav ol{columns:2;margin:0;padding-left:1.6rem;column-gap:2rem}a{color:var(--accent)}
figure{margin:1rem 0 1.4rem}img{display:block;width:min(100%,480px);height:auto;image-rendering:pixelated;border:1px solid #38515a;border-radius:8px}
figcaption{color:var(--muted);font-size:.92rem;margin-top:.45rem;max-width:52ch}
code{background:var(--panel);border-radius:3px;padding:.12rem .27rem;overflow-wrap:anywhere}
@media(max-width:550px){nav ol{columns:1}} @media print{body{background:white;color:black}h2,a{color:#194d42}figcaption{color:#333}img{width:320px}figure{break-inside:avoid}}
</style>
<header id="top"><div><h1>OpenSampl User Manual</h1></div></header><main>
<nav aria-label="Contents"><h2>Contents</h2><ol>''']
    for i, (title, _) in enumerate(sections, 1):
        items.append(f'<li><a href="#chapter-{i}">{escape(title)}</a></li>')
    items.append("</ol></nav>")
    for i, (title, pages) in enumerate(sections, 1):
        items.append(f'<section id="chapter-{i}"><h2>{escape(title)}</h2>')
        for page in pages:
            items.append(f"<h3>{escape(page.title)}</h3>")
            if page.image:
                data = base64.b64encode(page.image.read_bytes()).decode("ascii")
                caption = escape(page.caption)
                items.append(f'<figure><img src="data:image/png;base64,{data}" width="320" height="240" alt="{caption}"><figcaption>{caption}</figcaption></figure>')
            else:
                for paragraph in "\n".join(page.lines).strip().split("\n\n"):
                    marked = re.sub(r"`([^`]+)`", r"<code>\1</code>", escape(paragraph))
                    items.append(f"<p>{marked}</p>")
        items.append('<a href="#top">Back to contents</a></section>')
    items.append("</main></html>")
    return "\n".join(items)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--html", action="store_true")
    args = parser.parse_args()
    sections = load(args.source)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    temporary = args.output.with_suffix(args.output.suffix + ".tmp")
    temporary.write_text((browser if args.html else header)(sections), encoding="utf-8")
    temporary.replace(args.output)


if __name__ == "__main__":
    main()
