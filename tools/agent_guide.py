"""Check the English guide migration against the pre-split Git blob (Python 3.10+)."""

import argparse
import csv
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ENTRY = Path("AGENTS.md")
BASE = "aa32bb4519d2b4c8e329eca7343402a00a27f328:AGENTS.md"
MARKER = re.compile(r"<!-- (?:source: (\d+)-(\d+)|/source) -->")
SECTION = r"§(?:\d+\.\d+|[IVX]+)"
LINK = re.compile(r"\[([^\]]+)\]\(([^)]+)\)")


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def classify(lines):
    """Keep contiguous prose and fenced examples together, even across blank code lines."""
    section = "Title"
    fenced = False
    start = 1
    for i, line in enumerate(lines, 1):
        if line.startswith("```"):
            if not fenced:
                start = i
            fenced = not fenced
            kind = "example"
        elif fenced:
            kind = "example"
        elif line.startswith("#"):
            section = line.lstrip("# ").strip()
            start, kind = i, "heading"
        elif line.startswith("|"):
            start, kind = i, "reference row"
        else:
            if i == 1 or not lines[i - 2] or re.match(r"(?:> )?(?:- |\d+\. )", line):
                start = i
            kind = "prose"
        yield i, section, start, kind


def inspect(path, lines, original, locations, navigation):
    first = None
    fenced = False
    for n, line in enumerate(lines + ["<!-- /source -->"], 1):
        match = MARKER.fullmatch(line)
        if match:
            require(not fenced, f"{path}:{n} unclosed fence")
            if first is not None:
                body = lines[offset:n - 1]
                while body and not body[-1].strip():
                    body.pop()
                while body and not body[0].strip():
                    body.pop(0)
                    offset += 1
                expected = [i for i in range(first, last + 1) if original[i - 1].strip()]
                require(expected, f"{path}:{offset} empty source block")
                size = expected[-1] - expected[0] + 1
                require(len(body) == size, f"{path}:{offset} expected {size} lines")
                for j, text in enumerate(body):
                    i = expected[0] + j
                    plain = re.sub(rf"\[({SECTION})\]\([^)]+\)", r"\1", text)
                    require(plain == original[i - 1], f"{path}:{offset+j+1} differs from L{i}")
                    if text.strip():
                        require(i not in locations, f"duplicate L{i}")
                        locations[i] = path, offset + j + 1
            first = None
            if match[1]:
                first, last = map(int, match.groups())
                require(1 <= first <= last <= len(original), f"{path}:{n} bad range")
                offset = n
        elif line.startswith("```"):
            fenced = not fenced
        if not match and first is None and line.strip():
            navigation.append((path, n, line))


def check_links(docs):
    sections = {}
    anchors = set()
    links = []
    refs = set()
    for path, lines in docs.items():
        fenced = False
        for n, line in enumerate(lines, 1):
            refs.update(re.findall(SECTION, line))
            if line.startswith("```"):
                fenced = not fenced
            if fenced:
                continue
            heading = re.match(r"^#{2,3} (\d+\.\d+|[IVX]+)\.? ", line)
            if heading:
                key = "§" + heading[1]
                require(key not in sections, f"duplicate {key}")
                sections[key] = path
            for anchor in re.findall(r'<a (?:id|name)="([^"]+)"', line):
                require((path, anchor) not in anchors, f"{path} duplicate #{anchor}")
                anchors.add((path, anchor))
            for label, href in LINK.findall(line):
                name, _, anchor = href.partition("#")
                target = (ROOT / path.parent / name).resolve().relative_to(ROOT) if name else path
                links.append((path, n, label, target, anchor))
    require(refs <= sections.keys(), f"missing sections {refs - sections.keys()}")
    reached = {ENTRY}
    for path, n, label, target, anchor in links:
        require(target in docs, f"{path}:{n} missing {target}")
        require(not anchor or (target, anchor) in anchors, f"{path}:{n} missing #{anchor}")
        if label in sections:
            require(sections[label] == target, f"{path}:{n} wrong destination for {label}")
        if path == ENTRY:
            reached.add(target)
    require(reached == docs.keys(), f"missing entry links {docs.keys() - reached}")
    print(f"{len(links)} links, {len(refs)} referenced sections, {len(reached)} files")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map", type=Path, help="write a bidirectional TSV index")
    parser.add_argument("--navigation", action="store_true", help="show all additions for review")
    parser.add_argument("--tokens", action="store_true", help="count LF-normalized tokens with tiktoken")
    args = parser.parse_args()
    original = subprocess.check_output(["git", "show", BASE], cwd=ROOT).decode().splitlines()
    paths = [ENTRY, *sorted(p.relative_to(ROOT) for p in (ROOT / "docs/agents").glob("*.md"))]
    docs = {p: (ROOT / p).read_text(encoding="utf-8").splitlines() for p in paths}
    size = (ROOT / ENTRY).stat().st_size
    require(size <= 32768, f"entry exceeds 32 KiB ({size} bytes)")
    locations, navigation = {}, []
    for path, lines in docs.items():
        inspect(path, lines, original, locations, navigation)
    missing = [i for i, line in enumerate(original, 1) if line.strip() and i not in locations]
    require(not missing, f"unmapped lines {missing}")
    print(f"{len(locations)} nonblank lines preserved, {size} entry bytes, "
          f"{len(navigation)} navigation lines for review")
    check_links(docs)
    if args.navigation:
        for path, n, line in navigation:
            print(f"{path}:{n} {line}")
    if args.map:
        with args.map.open("w", newline="", encoding="utf-8") as file:
            writer = csv.writer(file, delimiter="\t")
            writer.writerow(["source", "section", "unit_start", "kind", "file", "line"])
            for i, section, start, kind in classify(original):
                if i in locations:
                    path, n = locations[i]
                    writer.writerow([i, section, start, kind, path.as_posix(), n])
    if args.tokens:
        import tiktoken

        encoding = tiktoken.get_encoding("o200k_base")
        for path, lines in [("baseline", original), *docs.items()]:
            print(path, len(encoding.encode("\n".join(lines) + "\n")))


if __name__ == "__main__":
    main()
