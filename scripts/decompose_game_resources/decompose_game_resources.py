#!/usr/bin/env python3

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
import tomllib
from pathlib import Path
from typing import Any


CONFIG_NAME = "decompose_game_resources.toml"
ANIMATION_EXTENSIONS = frozenset({".flc", ".flz", ".mov", ".mvz", ".rmv"})


def read_string(table: dict[str, Any], key: str, section: str) -> str:
    value = table.get(key)
    if not isinstance(value, str) or not value:
        raise ValueError(f"[{section}].{key} must be a nonempty string")
    return value


def read_table(document: dict[str, Any], name: str) -> dict[str, Any]:
    table = document.get(name)
    if not isinstance(table, dict):
        raise ValueError(f"configuration is missing the [{name}] table")
    return table


def resolve_path(value: str, working_directory: Path) -> Path:
    path = Path(value)
    if not path.is_absolute():
        path = working_directory / path
    return path.resolve()


def run_tool(tool: Path, command: str, source: Path, working_directory: Path) -> None:
    print(f"{tool.name}: {command} {source}", flush=True)
    subprocess.run([str(tool), command, str(source)], cwd=working_directory, check=True)


def find_input_files(input_directory: Path) -> tuple[list[Path], Path]:
    entries = list(input_directory.iterdir())
    archives = sorted(
        (entry for entry in entries if entry.is_file() and entry.suffix.casefold() == ".cdf"),
        key=lambda entry: (entry.name.casefold(), entry.name),
    )
    if not archives:
        raise ValueError(f"input directory contains no top-level CDF archives: {input_directory}")

    sfs_matches = [entry for entry in entries if entry.name.casefold() == "xtetdll.sfs"]
    if len(sfs_matches) != 1 or not sfs_matches[0].is_file():
        raise ValueError(f"input directory must contain exactly one top-level XTETDLL.SFS file: {input_directory}")
    return archives, sfs_matches[0]


def find_animations(output_directory: Path) -> list[Path]:
    return sorted(
        (
            path
            for path in output_directory.rglob("*")
            if path.is_file() and not path.is_symlink() and path.suffix.casefold() in ANIMATION_EXTENSIONS
        ),
        key=lambda path: (path.relative_to(output_directory).as_posix().casefold(), path.relative_to(output_directory).as_posix()),
    )


def extract_animation(tool: Path, animation: Path) -> None:
    temporary_directory = Path(tempfile.mkdtemp(prefix=f".{animation.name}.", suffix=".tmp", dir=animation.parent))
    try:
        run_tool(tool, "extract", animation, temporary_directory)
    except BaseException:
        shutil.rmtree(temporary_directory, ignore_errors=True)
        raise

    try:
        animation.unlink()
        temporary_directory.rename(animation)
    except BaseException:
        if animation.exists():
            shutil.rmtree(temporary_directory, ignore_errors=True)
        raise


def decompose(config_path: Path, working_directory: Path) -> None:
    with config_path.open("rb") as config_file:
        document = tomllib.load(config_file)

    tools = read_table(document, "tools")
    resources = read_table(document, "resources")
    cdf_archive_tool = resolve_path(read_string(tools, "cdf_archive_tool", "tools"), working_directory)
    sfs_archive_tool = resolve_path(read_string(tools, "sfs_archive_tool", "tools"), working_directory)
    flc_animation_tool = resolve_path(read_string(tools, "flc_animation_tool", "tools"), working_directory)
    input_directory = resolve_path(read_string(resources, "input", "resources"), working_directory)
    output_directory = resolve_path(read_string(resources, "output", "resources"), working_directory)

    for tool in (cdf_archive_tool, sfs_archive_tool, flc_animation_tool):
        if not tool.is_file():
            raise ValueError(f"tool is not a regular file: {tool}")
    if not input_directory.is_dir():
        raise ValueError(f"input path is not a directory: {input_directory}")

    cdf_archives, sfs_archive = find_input_files(input_directory)
    output_directory.mkdir(parents=True, exist_ok=True)
    if not output_directory.is_dir():
        raise ValueError(f"output path is not a directory: {output_directory}")

    for archive in cdf_archives:
        run_tool(cdf_archive_tool, "extract", archive, output_directory)

    xtet_directory = output_directory / "xtet"
    xtet_directory.mkdir(exist_ok=True)
    if not xtet_directory.is_dir():
        raise ValueError(f"XTET output path is not a directory: {xtet_directory}")
    run_tool(sfs_archive_tool, "extract", sfs_archive, xtet_directory)

    animations = find_animations(output_directory)
    print(f"Found {len(animations)} FLIC animations", flush=True)
    for animation in animations:
        extract_animation(flc_animation_tool, animation)


def main(arguments: list[str]) -> int:
    if len(arguments) > 1:
        print(f"Usage: {Path(sys.argv[0]).name} [config.toml]", file=sys.stderr)
        return 2

    working_directory = Path.cwd()
    config_path = working_directory / CONFIG_NAME if not arguments else resolve_path(arguments[0], working_directory)
    try:
        decompose(config_path, working_directory)
    except (OSError, subprocess.CalledProcessError, tomllib.TOMLDecodeError, ValueError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
