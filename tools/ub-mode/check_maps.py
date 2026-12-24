#!/usr/bin/env python3
"""Check the MAP.md tree of a git repository.

Rules:
  * the root folder has a MAP.md;
  * a MAP.md is reachable: the nearest folder above it that is not a pass-through has a MAP.md;
  * a pass-through folder (no source files, exactly one subfolder) needs no map: its
    parent lists the folder or the chain as one entry, e.g. `foo/` or `foo/src/`;
  * a MAP.md lists every source file and every source subfolder of its folder;
  * every name a MAP.md lists exists in its folder;
  * a MAP.md has at most --max-intro lines besides its entries, and every line is
    at most --max-width characters; each entry is one line;
  * more than --warn-entries entries is a warning, not a finding.

An entry is a list item that starts with a backticked name, a dash and a description:
  - `parser.rs` - reads the input into tokens
  - `net/` - talks to the server
Any other line, a list item in prose included, is intro.

Source files are the files git tracks with a source extension, minus the
glob patterns of a `.mapignore` file at the root (one per line, # comments).
Usage: check_maps.py [--changed] [--max-intro N] [--max-width N] [--ext .rs,.py] [PATH ...]
  PATH or --changed: check only the maps of the folders that hold those paths
  (--changed: the files git sees as changed against HEAD, untracked ones included),
  and require a map in every folder from the root down to a folder with changed source;
  print the map entry of each changed source file, for the agent to confirm.
Exits 1 on any finding, 2 outside a git repository.
"""
import argparse
import fnmatch
import os
import re
import subprocess
import sys
from pathlib import PurePosixPath

DEFAULT_EXT = (
    ".rs .py .js .jsx .ts .tsx .mjs .cjs .go .java .kt .kts .scala .c .h .cc .cpp .hpp .cs "
    ".swift .rb .php .lua .sh .bash .zsh .clj .cljs .cljc .ex .exs .erl .hs .ml .mli .fs "
    ".dart .vue .svelte .sql .zig .nim .r .jl .pl"
).split()
LOOSE = re.compile(r"^\s*[-*+]\s+`([^`]+)`")
ENTRY = re.compile(r"^\s*[-*+]\s+`([^`]+)`\s+[-\u2013\u2014]\s+\S")


def git_lines(root, *args):
    out = subprocess.run(["git", "-C", root, *args, "-z"], check=True,
                         capture_output=True, text=True).stdout
    return [p for p in out.split("\0") if p]


def tracked_files(root):
    """The files git knows, untracked ones included, that exist on disk."""
    files = git_lines(root, "ls-files", "--cached", "--others", "--exclude-standard")
    return [p for p in files if os.path.exists(os.path.join(root, p))]


def changed_files(root):
    """Files changed against HEAD, untracked ones included; every file before the first commit."""
    head = subprocess.run(["git", "-C", root, "rev-parse", "--verify", "-q", "HEAD"],
                          capture_output=True, text=True)
    if head.returncode:
        return git_lines(root, "ls-files", "--cached", "--others", "--exclude-standard")
    return git_lines(root, "diff", "--name-only", "--no-renames", "HEAD") + git_lines(
        root, "ls-files", "--others", "--exclude-standard")


def missing_maps(touched, children, through, has_map):
    """Folders on the path to touched source folders that have no map yet."""
    need = set()
    for folder in touched:
        if folder not in children:
            continue
        while folder:
            need.add(folder)
            folder = folder_of(folder)
    return sorted(f for f in need if f not in through and not has_map(f))


def read_ignore(root):
    try:
        with open(f"{root}/.mapignore", encoding="utf-8") as f:
            lines = [l.strip() for l in f]
    except FileNotFoundError:
        return []
    return [l for l in lines if l and not l.startswith("#")]


def ignored(path, patterns):
    parts = PurePosixPath(path).parts
    for pat in patterns:
        pat = pat.rstrip("/")
        if fnmatch.fnmatch(path, pat) or fnmatch.fnmatch(path, pat + "/*"):
            return True
        if "/" not in pat and any(fnmatch.fnmatch(part, pat) for part in parts):
            return True
    return False


def source_tree(files, exts, patterns):
    """Map each folder ('' is root) to the set of its direct source children."""
    children = {"": set()}
    for path in files:
        if PurePosixPath(path).suffix.lower() not in exts or ignored(path, patterns):
            continue
        parts = PurePosixPath(path).parts
        for depth in range(len(parts)):
            folder = "/".join(parts[:depth])
            child = parts[depth] + ("/" if depth < len(parts) - 1 else "")
            children.setdefault(folder, set()).add(child)
    return children


def pass_through(children):
    """Folders with no source files and exactly one source subfolder."""
    return {f for f, kids in children.items()
            if f and len(kids) == 1 and next(iter(kids)).endswith("/")}


def collapse(children, through):
    """Children as a map lists them: a chain of pass-through folders is one entry."""
    shown = {}
    for folder, kids in children.items():
        out = set()
        for child in kids:
            if child.endswith("/"):
                path = f"{folder}/{child[:-1]}" if folder else child[:-1]
                while path in through:
                    path = f"{path}/{next(iter(children[path]))[:-1]}"
                child = (path[len(folder) + 1:] if folder else path) + "/"
            out.add(child)
        shown[folder] = out
    return shown


def map_parent(folder, through):
    parent = folder_of(folder)
    while parent in through:
        parent = folder_of(parent)
    return parent


def chain_prefixes(child):
    """`a/b/c/` may be listed as `a/`, `a/b/` or `a/b/c/`; a file only as itself."""
    parts = child.rstrip("/").split("/")
    return {"/".join(parts[:k]) for k in range(1, len(parts) + 1)} if child.endswith("/") \
        else {child}


def map_lines(picked, exts, has_map, root):
    """The map entry of each changed source file, for the agent to confirm it still holds."""
    shown = []
    for path in sorted(set(picked)):
        if PurePosixPath(path).suffix.lower() not in exts or not os.path.exists(f"{root}/{path}"):
            continue
        folder, name = folder_of(path), PurePosixPath(path).name
        if not has_map(folder):
            continue
        where = f"{root}/{folder}/MAP.md" if folder else f"{root}/MAP.md"
        with open(where, encoding="utf-8") as f:
            line = next((l.strip() for l in f if (m := ENTRY.match(l)) and m.group(1) == name), None)
        shown.append(f"map: {path}: {line or '(no entry)'}")
    return shown


def folder_of(path):
    parent = str(PurePosixPath(path).parent)
    return "" if parent == "." else parent


def entries(lines):
    return [m.group(1).strip().removeprefix("./") for line in lines if (m := ENTRY.match(line))]


def check_map(folder, text, children, through, exists, args):
    where = f"{folder}/MAP.md" if folder else "MAP.md"
    lines = text.splitlines()
    found = []
    names = entries(lines)
    intro = sum(1 for l in lines if l.strip() and not ENTRY.match(l))
    if intro > args.max_intro:
        found.append(f"{where}: {intro} lines besides the entries, limit {args.max_intro}")
    if len(names) > args.warn_entries:
        print(f"warn: {where}: {len(names)} entries; consider splitting the folder", file=sys.stderr)
    for n, line in enumerate(lines, 1):
        if len(line) > args.max_width:
            found.append(f"{where}:{n}: {len(line)} characters, limit {args.max_width}")
    norm = {n.rstrip("/") for n in names}
    misformatted = set()
    for n, line in enumerate(lines, 1):
        loose = LOOSE.match(line)
        if loose and not ENTRY.match(line) and exists(f"{folder}/{loose.group(1).rstrip('/')}"
                                                     if folder else loose.group(1).rstrip("/")):
            found.append(f"{where}:{n}: write the entry as - `{loose.group(1)}` - what it is for")
            misformatted.add(loose.group(1).rstrip("/"))
    for child in sorted(children.get(folder, ())):
        if not any(prefix in norm | misformatted for prefix in chain_prefixes(child)):
            found.append(f"{where}: does not list `{child}`")
    for name in sorted(names):
        target = f"{folder}/{name.rstrip('/')}" if folder else name.rstrip("/")
        if not exists(target):
            found.append(f"{where}: lists `{name}`, which does not exist")
    if folder:
        parent = map_parent(folder, through)
        if not exists(f"{parent}/MAP.md" if parent else "MAP.md"):
            found.append(f"{where}: unreachable, {parent or 'the root'}/ has no MAP.md")
    return found


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("paths", nargs="*")
    ap.add_argument("--changed", action="store_true")
    ap.add_argument("--max-intro", type=int, default=10)
    ap.add_argument("--max-width", type=int, default=120)
    ap.add_argument("--warn-entries", type=int, default=30)
    ap.add_argument("--ext", help="comma-separated source extensions")
    args = ap.parse_args(argv)
    top = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True)
    if top.returncode:
        print("check_maps: not inside a git repository", file=sys.stderr)
        return 2
    root = top.stdout.strip()
    exts = set(args.ext.split(",")) if args.ext else set(DEFAULT_EXT)
    files = tracked_files(root)
    patterns = read_ignore(root)
    children = source_tree(files, exts, patterns)
    through = pass_through(children)
    shown = collapse(children, through)
    tracked = set(files)
    folders = {str(PurePosixPath(p).parent) for p in files}
    for f in list(folders):
        while f not in ("", "."):
            f = str(PurePosixPath(f).parent)
            folders.add(f)

    def exists(rel):
        return rel in tracked or rel in folders

    maps = sorted(p for p in files if PurePosixPath(p).name == "MAP.md")
    found = []
    if args.paths or args.changed:
        picked = changed_files(root) if args.changed else [
            os.path.relpath(os.path.abspath(p), root) for p in args.paths]
        scope = {p.rstrip("/") if os.path.isdir(os.path.join(root, p)) else folder_of(p)
                 for p in picked}
        scope = {"" if d == "." else d for d in scope}
        scope |= {folder_of(d) for d in scope if d}  # a new or removed folder is listed one up
        maps = [m for m in maps if folder_of(m) in scope]
        touched = {folder_of(p) for p in picked
                   if PurePosixPath(p).suffix.lower() in exts and not ignored(p, patterns)}
        for folder in missing_maps(touched, children, through, lambda f: f"{f}/MAP.md" in tracked):
            found.append(f"{folder}/: holds or leads to changed source but has no MAP.md")
    if "MAP.md" not in tracked:
        found.append("MAP.md: the root folder has no map")
    for m in maps:
        folder = folder_of(m)
        with open(f"{root}/{m}", encoding="utf-8") as f:
            found += check_map(folder, f.read(), shown, through, exists, args)
    unmapped = sorted(f for f in children if f and f not in through and f"{f}/MAP.md" not in tracked)
    if args.changed or args.paths:
        for line in map_lines(picked, exts, lambda f: (f"{f}/MAP.md" if f else "MAP.md") in tracked, root):
            print(line)
    for line in found:
        print(line)
    print(f"{len(maps)} maps checked, {len(unmapped)} source folders without a map yet, "
          f"{len(found)} findings", file=sys.stderr)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
