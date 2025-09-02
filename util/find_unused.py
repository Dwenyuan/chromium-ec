#!/usr/bin/env python3
# Copyright 2025 The ChromiumOS Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""

Find unused sources, functions and configs by comparing sources to build artifacts.

This script relies on heuristics and GDB's "info sources" / "info functions".
Results must be interpreted by a developer.

Limitations:
- Cannot reliably detect unused header files (.h).
- May miss files included via assembly .inc directives if not in symbol table.
- Heuristics for function definition detection may have false positives/negatives.
- Requires ELF files with debug symbols to be present in build/ directory.
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import fnmatch
import os
from pathlib import Path
import re
import subprocess
import sys


MAX_WORKERS = 64


# Find files using native find
def find_files(paths, patterns):
    sources = set()
    filter_pattern = []
    for pattern in patterns:
        # Add or, except on first pass
        if filter_pattern:
            filter_pattern.append("-o")
        filter_pattern.extend(["-name", pattern])
    for path in paths:
        if not path.exists():
            continue
        cmd = ["find", str(path), "-type", "f"] + filter_pattern
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            check=False,
        )
        found_files = [Path(p) for p in result.stdout.splitlines()]
        sources.update(found_files)
    return sources


# Execute batch gdb command
def gdb(cmd, elf):
    result = subprocess.run(
        ["gdb", "-q", "--batch", "--readnow", "--ex", cmd, elf],
        capture_output=True,
        text=True,
        check=False,
    )
    return result.stdout


# Find sources used in elf
def sources_from_elf(elf) -> list:
    output = gdb(cmd="info sources", elf=elf)
    if not output:
        return []
    if ":" not in output:
        return []
    sources = [
        Path(source) for source in output.split(":")[1].strip().split(", ")
    ]
    # Filter files like <artificial>
    sources = filter(
        lambda x: not (x.name.startswith("<") and x.name.endswith(">")), sources
    )
    return list(sources)


# Find functions used in elf
def find_functions_in_elf(elf) -> list:
    # Returns a list of tuples (file, function_name)
    output = gdb(cmd="info functions -q -n", elf=elf)
    if not output:
        return []

    file = None
    functions = []

    for line in output.splitlines():
        line = line.strip()
        if not line:
            continue

        # Check if the line declares a new file context
        if line.startswith("File "):
            file = line.removeprefix("File ").removesuffix(":")
            continue
        match = re.match(
            r"(?:[0-9]+:\s+)?([\w:*\s]+\s\**?([\w.:<>~\s,[\]()]+))\(.*\)(?:\s\[[\w\s.]+\])?;",
            line,
        )
        if not match:
            continue
        if file:
            functions.append((Path(file), match.group(2)))
    return functions


# Finds all configs referenced in the source code
def find_configs(paths) -> set:
    configs = set()
    config_pattern = "CONFIG_[A-Z0-9_]*[A-Z0-9]"
    for path in paths:
        cmd = [
            "grep",
            "--recursive",
            "--no-filename",
            "--binary-files=without-match",
            "--only-matching",
            "--extended-regexp",
            config_pattern,
            str(path),
        ]
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            check=False,
        )
        configs.update(result.stdout.splitlines())
    return configs


# Find all enabled configs in .config build artifacts
def find_set_configs(paths) -> set:
    configs = set()
    config_set_pattern = "^CONFIG_[A-Z0-9_]*[A-Z0-9]+=.*"
    for path in paths:
        cmd = [
            "grep",
            "--recursive",
            "--no-filename",
            "--binary-files=without-match",
            "--extended-regexp",
            "--include=ec.config",
            "--include=.config",
            config_set_pattern,
            str(path),
        ]
        result = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            check=False,
        )
        configs.update([c.split("=")[0] for c in result.stdout.splitlines()])
    return configs


def find_functions_in_file(path):
    # Find all defined functions in a file
    functions = []
    try:
        with open(path, "r", errors="ignore") as f:
            content = f.read()
    except Exception:
        return []
    matches = re.findall(
        r"^(\w+[\w:*\s]+\s\**([\w.:]+)\([\w\s,*]*\))\s*{", content, re.MULTILINE
    )
    for match in matches:
        functions.append((path, match[1]))
    return functions


def find_all_defined_functions(paths) -> set:
    functions = set()
    sources = find_files(
        paths=paths, patterns=["*.c", "*.h", "*.cc", "*.S", "*.inc"]
    )
    for source in sources:
        functions.update(find_functions_in_file(source))
    return functions


def normalize_path(ec_root, zephyr_root, path):
    path = Path(path)
    try:
        path = path.resolve()
    except Exception:
        pass
    path_str = str(path)

    # Handle cros_sdk paths
    if "/mnt/host/source/src/platform/ec/" in path_str:
        path = Path(path_str.split("/mnt/host/source/src/platform/ec/")[1])
    elif "/mnt/host/source/src/platform/ec-legacy/" in path_str:
        path = Path(
            path_str.split("/mnt/host/source/src/platform/ec-legacy/")[1]
        )
    elif "/mnt/host/source/src/third_party/zephyr/main/" in path_str:
        path = (
            Path("zephyr-main")
            / path_str.split("/mnt/host/source/src/third_party/zephyr/main/")[1]
        )

    # Handle absolute paths relative to roots
    if ec_root and path.is_absolute() and path.is_relative_to(ec_root):
        path = path.relative_to(ec_root)
    elif (
        zephyr_root and path.is_absolute() and path.is_relative_to(zephyr_root)
    ):
        path = Path("zephyr-base") / path.relative_to(zephyr_root)

    path_str = str(path)
    path_str = re.sub(r"build/zephyr/[\w-]+/modules/ec/", "", path_str)
    path_str = re.sub(r"build/zephyr/[\w-]+/build-r[ow]/", "", path_str)

    return Path(path_str)


def find_unused_functions(ec_root, zephyr_root, source_paths, build_paths):
    print(f"Finding all defined functions in {len(source_paths)} paths...")
    all_functions = find_all_defined_functions(paths=source_paths)
    all_functions = set(
        [
            (normalize_path(ec_root, zephyr_root, f[0]), f[1])
            for f in all_functions
        ]
    )
    print(f"* Found {len(all_functions)} defined functions")

    print(f"Finding elf files in {len(build_paths)} paths...")
    all_elfs = list(find_files(paths=build_paths, patterns=["*.elf", "*.exe"]))
    print(f"* Found {len(all_elfs)} elf files")

    print("Extracting functions from elf files...")
    used_functions = set()
    count = 0
    with ThreadPoolExecutor(max_workers=MAX_WORKERS) as executor:
        futures = [
            executor.submit(find_functions_in_elf, elf) for elf in all_elfs
        ]
        for future in futures:
            count += 1
            elf_functions = future.result()
            used_functions.update(
                [
                    (normalize_path(ec_root, zephyr_root, f[0]), f[1])
                    for f in elf_functions
                ]
            )
            print(f"{count}/{len(all_elfs)}", end="\r")
    print(f"\n* Extracted {len(used_functions)} unique functions from elfs")

    unused_functions = all_functions - used_functions
    print(f"\nUNUSED FUNCTIONS({len(unused_functions)}):\n")
    for path, function_name in sorted(list(unused_functions)):
        print(f"{str(path)}: {function_name}")


def find_unused_configs(source_paths, build_paths):
    print("Finding all referenced configs...")
    all_configs = find_configs(source_paths)
    print(f"* Found {len(all_configs)} configs")

    print("Finding all set configs...")
    set_configs = find_set_configs(build_paths)
    print(f"* Found {len(set_configs)} set configs")

    never_set_configs = all_configs - set_configs
    print(f"\nNEVER SET CONFIGS({len(never_set_configs)}):\n")
    for config in sorted(list(never_set_configs)):
        print(config)


def find_unused_sources(ec_root, zephyr_root, source_paths, build_paths):
    print(f"Finding all source files in {len(source_paths)} paths...")
    all_sources = find_files(
        paths=source_paths, patterns=["*.c", "*.h", "*.cc", "*.S", "*.inc"]
    )
    all_sources = set(
        [normalize_path(ec_root, zephyr_root, s) for s in all_sources]
    )
    print(f"* Found {len(all_sources)} source files")

    print(f"Finding elf files in {len(build_paths)} paths...")
    all_elfs = list(find_files(paths=build_paths, patterns=["*.elf", "*.exe"]))
    print(f"* Found {len(all_elfs)} elf files")

    print("Extracting sources from elf files...")
    used_sources = set()
    count = 0
    with ThreadPoolExecutor(max_workers=MAX_WORKERS) as executor:
        futures = [executor.submit(sources_from_elf, elf) for elf in all_elfs]
        for future in futures:
            count += 1
            elf_sources = future.result()
            used_sources.update(
                [normalize_path(ec_root, zephyr_root, s) for s in elf_sources]
            )
            print(f"{count}/{len(all_elfs)}", end="\r")

    print(f"\n* Extracted {len(used_sources)} unique source files from elfs")

    unused_sources = []
    for source in sorted(list(all_sources)):
        # Can't reliably detect unused header files using this method
        if source.suffix in [".h"]:
            continue
        if source not in used_sources:
            unused_sources.append(source)

    print(f"\nUNUSED SOURCES({len(unused_sources)}):\n")
    for source in unused_sources:
        print(source)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["sources", "configs", "functions"])
    parser.add_argument("--ec-root", type=Path, help="Path to EC root")
    parser.add_argument("--zephyr-root", type=Path, help="Path to Zephyr root")
    parser.add_argument("--board", help="Filter by board name (e.g. 'taniks')")
    parser.add_argument(
        "--include-tests", action="store_true", help="Include test directories"
    )
    args = parser.parse_args()

    if args.ec_root:
        ec_root = args.ec_root.resolve()
    else:
        ec_root = Path(__file__).resolve().parent.parent

    # Try to find zephyr root if not provided
    if args.zephyr_root:
        zephyr_root = args.zephyr_root.resolve()
    else:
        # Heuristic for Zephyr root in chromiumos tree
        zephyr_root = (
            ec_root.parent / "third_party" / "zephyrproject" / "zephyr"
        )
        if not zephyr_root.exists():
            zephyr_root = Path("/mnt/host/source/src/third_party/zephyr/main/")

    ec_zephyr_root = ec_root / "zephyr"
    source_paths = [
        ec_root / "baseboard",
        ec_root / "board",
        ec_root / "builtin",
        ec_root / "chip",
        ec_root / "common",
        ec_root / "core",
        ec_root / "crypto",
        ec_root / "driver",
        ec_root / "extra",
        ec_root / "include",
        ec_root / "libc",
        ec_root / "power",
        ec_zephyr_root / "app",
        ec_zephyr_root / "boards",
        ec_zephyr_root / "chip",
        ec_zephyr_root / "drivers",
        ec_zephyr_root / "dts",
        ec_zephyr_root / "include",
        ec_zephyr_root / "lib",
        ec_zephyr_root / "libc",
        ec_zephyr_root / "program",
        ec_zephyr_root / "shim",
        ec_zephyr_root / "subsys",
    ]

    test_source_paths = [
        ec_root / "test",
        ec_zephyr_root / "test",
        ec_zephyr_root / "fake",
        ec_zephyr_root / "emul",
    ]

    if args.include_tests:
        source_paths.extend(test_source_paths)

    source_paths = [p for p in source_paths if p.exists()]

    if args.board:
        build_paths = [ec_root / "build" / args.board]
        test_build_paths = [ec_root / "twister-out" / args.board]
    else:
        build_paths = [ec_root / "build"]
        test_build_paths = [ec_root / "twister-out"]

    build_paths = [p for p in build_paths if p.exists()]
    test_build_paths = [p for p in test_build_paths if p.exists()]

    if not source_paths:
        print(f"Error: No source paths found in {ec_root}")
        sys.exit(1)

    match args.command:
        case "sources":
            find_unused_sources(ec_root, zephyr_root, source_paths, build_paths)
        case "configs":
            find_unused_configs(source_paths, build_paths + test_build_paths)
        case "functions":
            find_unused_functions(
                ec_root, zephyr_root, source_paths, build_paths
            )


if __name__ == "__main__":
    main()
