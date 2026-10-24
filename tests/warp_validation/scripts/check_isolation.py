"""仅核显式仓库输入与前缀，不读取用户目录或更改被保护内容。"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[3]
ALLOWED_DOCUMENTS = {
    "docs/STATUS.md", "docs/RESEARCH.md",
    "docs/superpowers/specs/2026-10-23-warp-backend-validation-design.md",
    "docs/superpowers/plans/2026-10-23-warp-backend-validation.md",
}


def fingerprint(path):
    resolved = path.resolve()
    if not resolved.is_relative_to(ROOT):
        raise ValueError("InputOutsideRepository")
    digest = hashlib.sha256()
    with resolved.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def git_paths(arguments):
    raw = subprocess.check_output(["git", *arguments, "-z"], cwd=ROOT)
    return [item.decode("utf-8") for item in raw.split(b"\0") if item]


def check_scope():
    paths = set(git_paths(["diff", "HEAD", "--name-only"]))
    paths.update(git_paths(["ls-files", "--others", "--exclude-standard"]))
    if any(not path.startswith("tests/warp_validation/") and path not in ALLOWED_DOCUMENTS for path in paths):
        raise ValueError("UnexpectedWorkspaceChange")


def capture(prefixes, originals=()):
    check_scope()
    products = {}
    for name in git_paths(["ls-files"]):
        if name.startswith(("src/", "include/", "apps/", "dependencies/", "cmake/", "examples/")) or name in ("CMakeLists.txt", "CMakePresets.json"):
            products[name] = fingerprint(ROOT / name)
    entries = []
    for prefix in prefixes:
        prefix = prefix.resolve()
        if not prefix.is_relative_to(ROOT) or not prefix.is_dir():
            raise ValueError("InvalidExplicitPrefix")
        files = {path.relative_to(prefix).as_posix(): fingerprint(path) for path in sorted(prefix.rglob("*")) if path.is_file()}
        entries.append({"prefix": str(prefix), "files": files})
    data = {"schemaVersion": 1, "products": products, "prefixes": entries}
    if originals:
        sources = (ROOT / ".local/warp-validation/sources").resolve()
        data["originalTrees"] = []
        for original in originals:
            original = original.resolve()
            if not original.is_relative_to(sources) or not original.is_dir():
                raise ValueError("InvalidExplicitOriginalTree")
            files = {path.relative_to(original).as_posix(): fingerprint(path) for path in sorted(original.rglob("*")) if path.is_file()}
            data["originalTrees"].append({"prefix": str(original), "files": files})
    return data


def main():
    parser = argparse.ArgumentParser()
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--capture", type=Path)
    group.add_argument("--compare", type=Path)
    parser.add_argument("--prefix", action="append", type=Path, default=[])
    parser.add_argument("--original", action="append", type=Path, default=[])
    options = parser.parse_args()
    destination = (options.capture or options.compare).resolve()
    if not destination.is_relative_to((ROOT / ".local/warp-validation").resolve()):
        raise ValueError("EvidenceOutsideValidationRoot")
    if options.capture:
        if destination.exists():
            raise ValueError("RefusingToReplaceSnapshot")
        data = capture(options.prefix, options.original)
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    else:
        original = json.loads(destination.read_text(encoding="utf-8"))
        if original.get("schemaVersion") != 1:
            raise ValueError("UnknownIsolationSnapshot")
        data = capture([Path(item["prefix"]) for item in original["prefixes"]], [Path(item["prefix"]) for item in original.get("originalTrees", [])])
        if data != original:
            raise ValueError("ProtectedContentChanged")
    print(json.dumps({"protectedProductFiles": len(data["products"]), "explicitPrefixes": len(data["prefixes"]), "unchanged": True}))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(type(error).__name__ + ": " + str(error), file=sys.stderr)
        sys.exit(1)
