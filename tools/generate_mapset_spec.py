#!/usr/bin/env python3
"""Generate the mapset specification table from tracked manifests."""

import argparse
import csv
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
START = "<!-- mapset-spec:start -->"
END = "<!-- mapset-spec:end -->"


def text_cell(value: str) -> str:
    return value.replace("|", "\\|").replace("\r", " ").replace("\n", " ").strip()


def size_text(size: int) -> str:
    return f"{size / 1024 / 1024:.1f} MiB" if size >= 102400 else f"{size / 1024:.0f} KiB"


def table() -> str:
    with (ROOT / "tools/mapsets_sources.tsv").open(encoding="utf-8", newline="") as source:
        source_rows = list(csv.DictReader(source, delimiter="\t"))
    with (ROOT / "doc/dev/mapsets-selection.tsv").open(encoding="utf-8", newline="") as source:
        selection = {row["id"]: row for row in csv.DictReader(source, delimiter="\t")}
    ids = [row["id"] for row in source_rows]
    if not ids or len(ids) != len(set(ids)) or set(ids) != selection.keys():
        raise ValueError("Mapset IDs differ between source and selection manifests")

    lines = [
        f"## 収録セット（{len(source_rows)}件）", "",
        "| 識別名 | 名称 | 区域 | Wordbook | 格子 | GLC容量 |",
        "|---|---|---|---|---:|---:|",
    ]
    for row in sorted(source_rows, key=lambda row: (not row["id"].startswith("jp-"), row["id"])):
        chosen = selection[row["id"]]
        unit_inv = int(chosen["unit_inv"])
        size = int(chosen["glc_bytes"])
        if unit_inv <= 0 or size <= 0:
            raise ValueError(f"Invalid GLC selection: {row['id']}")
        languages = "ja, en" if row["language"] == "ja" else "en"
        values = (
            f"`{row['id']}`", row["title"], row["description"],
            languages, f"1/{unit_inv}°", size_text(size),
        )
        lines.append("| " + " | ".join(text_cell(value) for value in values) + " |")
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Fail if the table needs regeneration")
    args = parser.parse_args()
    target = ROOT / "doc/mapsets-spec.md"
    source = target.read_text(encoding="utf-8")
    if source.count(START) != 1 or source.count(END) != 1:
        raise ValueError("Mapset table markers missing or repeated")
    before, remainder = source.split(START, 1)
    _, after = remainder.split(END, 1)
    output = before + START + "\n" + table() + "\n" + END + after
    if output != source:
        if args.check:
            parser.error("Mapset table is out of date")
        target.write_text(output, encoding="utf-8")
    print(f"{'Checked' if args.check else 'Updated'} {target}")


if __name__ == "__main__":
    main()
