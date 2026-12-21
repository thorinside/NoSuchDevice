#!/usr/bin/env python3
"""Generate out-of-tree BEAU DSP headers from the pinned vendor/beau submodule.

Verifies locked SHA-256 checksums, exports model.inc with round-trip float32
precision matching vendor/beau/experiments/cello/student/export.py, and strictly
applies vendor/beau/nt/performance.patch to voice.hpp without modifying
vendor/beau.
"""

from __future__ import annotations

import argparse
import hashlib
import re
import sys
from pathlib import Path

HUNK_RE = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")


def verify_locked_hashes(student_dir: Path) -> None:
    locked_path = student_dir / "locked.sha256"
    if not locked_path.is_file():
        raise FileNotFoundError(f"Missing {locked_path}")
    lines = [line.strip() for line in locked_path.read_text(encoding="utf-8").splitlines() if line.strip()]
    if not lines:
        raise ValueError(f"Empty {locked_path}")
    for line in lines:
        expected_sha, rel_name = line.split(None, 1)
        target = student_dir / rel_name
        if not target.is_file():
            raise FileNotFoundError(f"Missing locked file: {target}")
        actual_sha = hashlib.sha256(target.read_bytes()).hexdigest()
        if actual_sha != expected_sha:
            raise ValueError(
                f"SHA-256 mismatch for {rel_name}: expected {expected_sha}, got {actual_sha}"
            )


def generate_model_inc(student_dir: Path) -> str:
    selected_path = student_dir / "checkpoints" / "selected.txt"
    weights = iter(selected_path.read_text(encoding="utf-8").split())

    def row(n: int) -> str:
        return "{" + ",".join("%.9ef" % float(next(weights)) for _ in range(n)) + "}"

    out_lines: list[str] = []
    for _ in range(2):
        count = int(next(weights))
        if not (1 <= count <= 24):
            raise ValueError(f"Invalid convex plane count: {count}")
        out_lines.append("{%d,{" % count + ",".join(row(2) for _ in range(count)) + "}},")
    out_lines.append("{" + row(6) + "," + row(6) + "},")
    out_lines.append(row(18) + ",")
    out_lines.append(row(4) + ",")
    trailing = next(weights, None)
    if trailing is not None:
        raise ValueError(f"Unexpected trailing token in selected.txt: {trailing!r}")
    return "\n".join(out_lines) + "\n"


def apply_unified_patch_strict(source_text: str, patch_text: str) -> str:
    src_lines = source_text.splitlines(keepends=True)
    patch_lines = patch_text.splitlines(keepends=True)

    # Parse hunks
    hunks: list[tuple[int, list[str]]] = []
    i = 0
    while i < len(patch_lines):
        line = patch_lines[i]
        m = HUNK_RE.match(line)
        if m:
            old_start = int(m.group(1))
            i += 1
            body: list[str] = []
            while i < len(patch_lines) and not patch_lines[i].startswith("@@ "):
                if patch_lines[i].startswith(("--- ", "+++ ")):
                    break
                body.append(patch_lines[i])
                i += 1
            hunks.append((old_start, body))
        else:
            i += 1

    if not hunks:
        raise ValueError("No unified diff hunks found in patch")

    out_lines: list[str] = []
    src_idx = 0  # 0-based index into src_lines

    for hunk_num, (old_start, body) in enumerate(hunks, start=1):
        # Match exact hunk start (1-based -> 0-based)
        target_idx = old_start - 1
        if target_idx < src_idx:
            raise ValueError(f"Overlapping hunk {hunk_num} at line {old_start}")
        out_lines.extend(src_lines[src_idx:target_idx])
        src_idx = target_idx

        for pline in body:
            if not pline:
                continue
            tag = pline[0]
            content = pline[1:]
            if tag == " ":
                if src_idx >= len(src_lines) or src_lines[src_idx] != content:
                    got = src_lines[src_idx] if src_idx < len(src_lines) else "<EOF>"
                    raise ValueError(
                        f"Hunk {hunk_num} context mismatch at line {src_idx + 1}: "
                        f"expected {content!r}, got {got!r}"
                    )
                out_lines.append(src_lines[src_idx])
                src_idx += 1
            elif tag == "-":
                if src_idx >= len(src_lines) or src_lines[src_idx] != content:
                    got = src_lines[src_idx] if src_idx < len(src_lines) else "<EOF>"
                    raise ValueError(
                        f"Hunk {hunk_num} deletion mismatch at line {src_idx + 1}: "
                        f"expected {content!r}, got {got!r}"
                    )
                src_idx += 1
            elif tag == "+":
                out_lines.append(content)
            elif pline.startswith("\\ No newline"):
                continue
            else:
                raise ValueError(f"Unexpected diff prefix in hunk {hunk_num}: {pline!r}")

    out_lines.extend(src_lines[src_idx:])
    return "".join(out_lines)


def write_if_changed(path: Path, content: str) -> None:
    if path.is_file() and path.read_text(encoding="utf-8") == content:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".tmp")
    tmp.write_text(content, encoding="utf-8")
    tmp.replace(path)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--beau-dir",
        type=Path,
        default=Path("vendor/beau"),
        help="Path to the vendor/beau submodule (read-only)",
    )
    parser.add_argument(
        "--out-dir",
        type=Path,
        default=Path("build/beau_gen"),
        help="Output directory for generated DSP headers",
    )
    args = parser.parse_args()

    beau_dir = args.beau_dir.resolve()
    student_dir = beau_dir / "experiments" / "cello" / "student"
    patch_path = beau_dir / "nt" / "performance.patch"
    voice_path = student_dir / "voice.hpp"

    verify_locked_hashes(student_dir)
    model_inc = generate_model_inc(student_dir)
    nt_voice_hpp = apply_unified_patch_strict(
        voice_path.read_text(encoding="utf-8"),
        patch_path.read_text(encoding="utf-8"),
    )

    out_dir = args.out_dir
    write_if_changed(out_dir / "model.inc", model_inc)
    write_if_changed(out_dir / "nt_voice.hpp", nt_voice_hpp)
    return 0


if __name__ == "__main__":
    sys.exit(main())
