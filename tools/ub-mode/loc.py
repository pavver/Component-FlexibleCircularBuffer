#!/usr/bin/env python3
"""Count the lines of code of source files for the File Size rule.

Counted: every non-blank line, comments inside the code included.
Not counted:
  * blank lines;
  * the header: the comment lines (license, file banner, shebang) before the first line of code;
  * test code: whole test files (tests/, test/, __tests__/ and spec/ folders, tests.rs,
    test_*.py, *_test.py, *_test.go, *.test.*, *.spec.*), and in Rust the item that
    follows #[cfg(test)], #[cfg(all(test, ...))] or #[cfg(any(test, ...))].
Lines are counted as they are in the file: format the files you changed first.
Known limit: braces are counted per line with string literals removed, so a multi-line
string holding an unbalanced brace can end a #[cfg(test)] item early.

Usage: loc.py [--warn 300] [--limit 500] [--all] [--changed] [PATH ...]
  PATH: files or folders; default: the whole repository. Only files git tracks or sees as
  untracked and not ignored are counted.
  --changed: only the files changed against HEAD (every file when there is no commit yet),
  each compared with its HEAD version: a file is a finding only when it crossed --limit
  or grew while above it ("was N, now M").
Prints the files at or above --warn (every file with --all), largest first.
Exits 1 on a finding (a file above --limit; with --changed, only new or grown ones),
2 outside a git repository.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path, PurePosixPath

LINE_COMMENT = {
    ".py": ("#",), ".sh": ("#",), ".bash": ("#",), ".zsh": ("#",), ".rb": ("#",),
    ".r": ("#",), ".jl": ("#",), ".pl": ("#",), ".ex": ("#",), ".exs": ("#",),
    ".lua": ("--",), ".sql": ("--",), ".hs": ("--",),
    ".clj": (";",), ".cljs": (";",), ".cljc": (";",), ".erl": ("%",), ".nim": ("#",),
}
BLOCK = {".ml": ("(*", "*)"), ".mli": ("(*", "*)"), ".fs": ("(*", "*)")}
C_LIKE = ".rs .js .jsx .ts .tsx .mjs .cjs .go .java .kt .kts .scala .c .h .cc .cpp .hpp .cs " \
         ".swift .php .dart .vue .svelte .zig .fs .ml .mli".split()
SOURCE = set(C_LIKE) | set(LINE_COMMENT)
TEST_FILE = re.compile(r"(^test_.*\.py$|_test\.(py|go)$|\.(test|spec)\.[^.]+$|^tests\.rs$)")
TEST_DIRS = {"tests", "test", "__tests__", "spec"}


def is_test_file(path):
    p = PurePosixPath(path)
    return bool(TEST_FILE.search(p.name)) or any(part in TEST_DIRS for part in p.parts[:-1])


def comment_markers(suffix):
    if suffix in LINE_COMMENT:
        return LINE_COMMENT[suffix], None
    if suffix in BLOCK:
        return ("//",), BLOCK[suffix]
    return ("//",), ("/*", "*/")


def strip_header(lines, suffix):
    """Index of the first line of code after the leading comments and blanks."""
    line_marks, block = comment_markers(suffix)
    i, in_block = 0, False
    while i < len(lines):
        s = lines[i].strip()
        if in_block:
            in_block = block[1] not in s
            if not in_block and s.split(block[1], 1)[1].strip():
                return i
        elif s.startswith(("///", "/**")) and suffix not in LINE_COMMENT:
            return i  # the doc of the first item is code, not header
        elif not s or (i == 0 and s.startswith("#!") and not s.startswith("#![")) \
                or s.startswith(line_marks):
            pass
        elif block and s.startswith(block[0]):
            rest = s[len(block[0]):]
            if block[1] in rest and rest.split(block[1], 1)[1].strip():
                return i  # code follows the comment on the same line
            in_block = block[1] not in rest
        elif suffix == ".py" and (m := PY_DOC.match(s)):
            q = m.group(1)
            if s.count(q) < 2:
                i += 1
                while i < len(lines) and q not in lines[i]:
                    i += 1
        else:
            return i
        i += 1
    return i


PY_DOC = re.compile(r"[rRbBuUfF]{0,2}(\"\"\"|''')")


def code_only(line):
    """The line without string literals and comments, for brace counting."""
    line = re.sub(r"/\*.*?\*/", "", line)
    line = re.sub(r'"(\\.|[^"\\])*"', '""', line)
    line = re.sub(r"'(\\.|[^'\\])'", "''", line)
    return line.split("//", 1)[0]


CFG_TEST = re.compile(r"\s*#\[cfg\((test|(all|any)\(.*\btest\b.*)\)\]")


def rust_test_lines(lines, start):
    """Indexes of the lines that belong to items marked as test-only by #[cfg(...)]."""
    skip, i = set(), start
    while i < len(lines):
        if CFG_TEST.match(lines[i]) and "not(test" not in lines[i]:
            j, depth, opened = i, 0, False
            while j < len(lines):
                code = code_only(lines[j])
                depth += code.count("{") - code.count("}")
                opened = opened or "{" in code
                skip.add(j)
                if (opened and depth <= 0) or (not opened and code.rstrip().endswith(";")):
                    break
                j += 1
            i = j
        i += 1
    return skip


def count_text(text, suffix):
    lines = text.splitlines()
    start = strip_header(lines, suffix)
    if suffix == ".rs" and start < len(lines) and re.match(r"\s*#!\[cfg\(test\)\]", lines[start]):
        return 0  # the whole file is test code
    skip = rust_test_lines(lines, start) if suffix == ".rs" else set()
    return sum(1 for i in range(start, len(lines)) if lines[i].strip() and i not in skip)


def count(path):
    text = Path(path).read_text(encoding="utf-8", errors="replace")
    return count_text(text, PurePosixPath(path).suffix.lower())


def git(*args, check=True):
    return subprocess.run(["git", *args], check=check, capture_output=True, text=True)


def git_files(command, *args):
    return [p for p in git(command, "-z", *args).stdout.split("\0") if p]


def has_head():
    return git("rev-parse", "--verify", "-q", "HEAD", check=False).returncode == 0


def renamed_from():
    """New path -> HEAD path of the files git sees as renamed, both relative to the current folder."""
    top = git("rev-parse", "--show-toplevel").stdout.strip()
    out = git("diff", "--name-status", "-M", "HEAD").stdout.splitlines()
    rel = lambda p: os.path.relpath(os.path.join(top, p))
    return {rel(parts[2]): rel(parts[1]) for parts in (l.split("\t") for l in out)
            if parts[0].startswith("R") and len(parts) == 3}


def count_at_head(path, renames):
    """Lines of code of the HEAD version of a file, followed across a rename; 0 when it is new."""
    if not has_head():
        return 0
    shown = git("show", f"HEAD:./{renames.get(path, path)}", check=False)
    return count_text(shown.stdout, PurePosixPath(path).suffix.lower()) if shown.returncode == 0 else 0


def is_source(path):
    return os.path.isfile(path) and PurePosixPath(path).suffix.lower() in SOURCE \
        and not is_test_file(path)


def source_files(paths, changed):
    listed = git_files("ls-files", "--cached", "--others", "--exclude-standard", "--", *(paths or [":/"]))
    if changed and has_head():
        top = git("rev-parse", "--show-toplevel").stdout.strip()
        diff = {os.path.relpath(os.path.join(top, p)) for p in git_files("diff", "--name-only", "--no-renames", "HEAD")}
        new = set(git_files("ls-files", "--others", "--exclude-standard", "--", *(paths or [":/"])))
        listed = [f for f in listed if f in diff or f in new]
    return [f for f in listed if is_source(f)]


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("paths", nargs="*")
    ap.add_argument("--warn", type=int, default=300)
    ap.add_argument("--limit", type=int, default=500)
    ap.add_argument("--all", action="store_true")
    ap.add_argument("--changed", action="store_true")
    args = ap.parse_args(argv)
    if git("rev-parse", "--show-toplevel", check=False).returncode:
        print("loc: not inside a git repository", file=sys.stderr)
        return 2
    rows = sorted(((count(f), f) for f in source_files(args.paths, args.changed)), reverse=True)
    findings = 0
    renames = renamed_from() if args.changed and has_head() else {}
    for n, f in rows:
        was = count_at_head(f, renames) if args.changed else None
        bad = n > args.limit and (was is None or was <= args.limit or n > was)
        findings += bad
        if args.all or n >= args.warn:
            mark = "OVER" if bad else ("old" if n > args.limit else ("warn" if n >= args.warn else ""))
            since = f"  (was {was}, now {n})" if was is not None else ""
            print(f"{n:6} {mark:4} {f}{since}")
    print(f"{len(rows)} files, {findings} findings", file=sys.stderr)
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
