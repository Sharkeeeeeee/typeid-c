#!/usr/bin/env python3
"""Check that every file carrying the project version agrees with typeid.h.

typeid.h (TYPEID_VERSION) is the source of truth. Run from anywhere:

    python3 tools/check_version.py

Exits 1 and lists every mismatch if any file disagrees. Pass --expect vX.Y.Z
(for example in a release workflow) to also require that version.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent


def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")


def find(rel, pattern):
    m = re.search(pattern, read(rel), re.MULTILINE)
    if not m:
        return None
    return m.group(1)


def collect():
    versions = {
        "typeid.h": find("typeid.h", r'^#define TYPEID_VERSION "([^"]+)"'),
        "CMakeLists.txt": find("CMakeLists.txt", r"^\s*VERSION\s+(\d+\.\d+\.\d+)"),
        "package.json": json.loads(read("package.json")).get("version"),
        "conanfile.py": find("conanfile.py", r'^\s*version\s*=\s*"([^"]+)"'),
        "ports/typeid-c/vcpkg.json": json.loads(read("ports/typeid-c/vcpkg.json")).get("version"),
    }
    # The newest released heading in the changelog ("## [Unreleased]" is skipped).
    versions["CHANGELOG.md (latest release)"] = find(
        "CHANGELOG.md", r"^## \[(\d+\.\d+\.\d+)\]"
    )
    return versions


def main(argv):
    versions = collect()
    expected = versions["typeid.h"]
    errors = []

    if len(argv) == 3 and argv[1] == "--expect":
        want = argv[2].lstrip("v")
        if want != expected:
            errors.append(f"typeid.h has {expected}, expected {want}")
    elif len(argv) != 1:
        print(__doc__)
        return 2

    for name, value in versions.items():
        if value is None:
            errors.append(f"{name}: no version found")
        elif value != expected:
            errors.append(f"{name}: {value} (typeid.h says {expected})")

    # Install snippets in the README pin the release: a raw.githubusercontent
    # URL (.../vX.Y.Z/typeid.h), a FetchContent GIT_TAG, and the Conan
    # reference (typeid-c/X.Y.Z). Other "vX.Y.Z" text, such as the TypeID spec
    # version, is not ours and is ignored.
    readme = read("README.md")
    pins = re.findall(r"typeid-c/v(\d+\.\d+\.\d+)/", readme)
    pins += re.findall(r"GIT_TAG v(\d+\.\d+\.\d+)", readme)
    pins += re.findall(r"typeid-c/(\d+\.\d+\.\d+)\b", readme)
    if not pins:
        errors.append("README.md: no pinned release found (check the patterns)")
    for tag in sorted(set(pins)):
        if tag != expected:
            errors.append(f"README.md: pins {tag} (typeid.h says {expected})")

    if errors:
        print("Version mismatch:", file=sys.stderr)
        for e in errors:
            print("  " + e, file=sys.stderr)
        return 1
    print(f"version {expected}: all files agree")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
