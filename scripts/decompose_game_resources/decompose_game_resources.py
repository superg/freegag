#!/usr/bin/env python3

from __future__ import annotations

import hashlib
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import tomllib
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable


CONFIG_NAME = "decompose_game_resources.toml"
ANIMATION_EXTENSIONS = frozenset({".flc", ".flz", ".mov", ".mvz", ".rmv"})


@dataclass(frozen=True)
class BuildArchives:
    name: str
    cdf_archives: list[Path]
    sfs_archive: Path


@dataclass(frozen=True)
class FrameComponent:
    index: int
    path: Path
    size: int


@dataclass(frozen=True)
class AnimationComponents:
    directory: Path
    manifest: Path
    manifest_text: str
    manifest_lines: list[str]
    frame_count: int
    video_path_line: int
    video_base: Path
    frames: tuple[FrameComponent, ...]
    audio_path_line: int | None
    audio_path: Path | None
    collision_suffixed: bool


@dataclass(frozen=True)
class DeduplicationSummary:
    audio_groups: int
    audio_files_removed: int
    audio_bytes_reclaimed: int
    video_groups: int
    video_streams_removed: int
    video_files_removed: int
    video_bytes_reclaimed: int
    manifests_updated: int


def read_string(table: dict[str, Any], key: str, section: str) -> str:
    value = table.get(key)
    if not isinstance(value, str) or not value:
        raise ValueError(f"[{section}].{key} must be a nonempty string")
    return value


def read_string_array(table: dict[str, Any], key: str, section: str) -> list[str]:
    value = table.get(key)
    if not isinstance(value, list) or not value:
        raise ValueError(f"[{section}].{key} must be a nonempty array")
    if any(not isinstance(item, str) or not item for item in value):
        raise ValueError(f"[{section}].{key} must contain only nonempty strings")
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


def run_extract(tool: Path, source: Path, suffix: str, working_directory: Path, options: tuple[str, ...] = ()) -> None:
    arguments = [str(tool), "extract", *options, str(source), suffix]
    print(f"{tool.name}: {shlex.join(arguments[1:])}", flush=True)
    subprocess.run(arguments, cwd=working_directory, check=True)


def cdf_collision_suffix(archive: Path, build_name: str) -> str:
    if archive.stem.casefold() == build_name.casefold():
        return build_name
    return f"{archive.stem}.{build_name}"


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
    print(f"{tool.name}: extract {animation}", flush=True)
    try:
        subprocess.run([str(tool), "extract", str(animation)], cwd=temporary_directory, check=True)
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


def parse_manifest_path(line: str, manifest: Path, line_number: int) -> str:
    try:
        tokens = shlex.split(line, comments=False, posix=True)
    except ValueError as error:
        raise ValueError(f"malformed path in {manifest} on line {line_number}: {error}") from error
    if len(tokens) != 2 or tokens[0] != "path" or not tokens[1]:
        raise ValueError(f"invalid path field in {manifest} on line {line_number}")
    return tokens[1]


def resolve_local_component(directory: Path, configured_path: str, description: str) -> Path:
    path = Path(configured_path)
    if not path.is_absolute():
        path = directory / path
    path = path.resolve()
    if path.parent != directory.resolve():
        raise ValueError(f"{description} must be directly inside its animation directory: {path}")
    return path


def has_collision_suffix(directory: Path, collision_suffixes: set[str]) -> bool:
    stem = directory.stem.casefold()
    return any(stem.endswith(f".{suffix.casefold()}") for suffix in collision_suffixes)


def read_animation_components(directory: Path, collision_suffixes: set[str]) -> AnimationComponents:
    if directory.is_symlink() or not directory.is_dir():
        raise ValueError(f"animation path is not a regular directory: {directory}")
    if directory.suffix.casefold() not in ANIMATION_EXTENSIONS:
        raise ValueError(f"unexpected non-animation directory in output: {directory}")

    manifest = directory / f"{directory.name}.manifest"
    if manifest.is_symlink() or not manifest.is_file():
        raise ValueError(f"animation manifest is missing or not a regular file: {manifest}")
    manifest_text = manifest.read_text(encoding="utf-8")
    if "\r" in manifest_text or not manifest_text.endswith("\n"):
        raise ValueError(f"animation manifest must use LF line endings and end with a newline: {manifest}")
    manifest_lines = manifest_text.splitlines(keepends=True)

    section = ""
    frame_count: int | None = None
    video_path_line: int | None = None
    video_path_value: str | None = None
    audio_path_line: int | None = None
    audio_path_value: str | None = None
    audio_section_seen = False
    for line_index, line in enumerate(manifest_lines):
        content = line[:-1]
        if content.startswith("[") and content.endswith("]"):
            section = content[1:-1]
            if section == "audio":
                if audio_section_seen:
                    raise ValueError(f"duplicate audio section in {manifest}")
                audio_section_seen = True
            continue
        if not content:
            continue
        if section == "header" and content.startswith("frame_count "):
            tokens = content.split()
            if len(tokens) != 2 or frame_count is not None:
                raise ValueError(f"invalid or duplicate frame_count in {manifest}")
            try:
                frame_count = int(tokens[1], 10)
            except ValueError as error:
                raise ValueError(f"invalid frame_count in {manifest}") from error
            if frame_count <= 0:
                raise ValueError(f"frame_count must be positive in {manifest}")
        elif section == "video" and content.startswith("path"):
            if video_path_line is not None:
                raise ValueError(f"duplicate video path in {manifest}")
            video_path_line = line_index
            video_path_value = parse_manifest_path(content, manifest, line_index + 1)
        elif section == "audio" and content.startswith("path"):
            if audio_path_line is not None:
                raise ValueError(f"duplicate audio path in {manifest}")
            audio_path_line = line_index
            audio_path_value = parse_manifest_path(content, manifest, line_index + 1)

    if frame_count is None:
        raise ValueError(f"animation manifest is missing frame_count: {manifest}")
    if video_path_line is None or video_path_value is None:
        raise ValueError(f"animation manifest is missing its video path: {manifest}")
    if audio_section_seen and (audio_path_line is None or audio_path_value is None):
        raise ValueError(f"animation audio section is missing its path: {manifest}")

    video_base = resolve_local_component(directory, video_path_value, "video component basename")
    audio_path = resolve_local_component(directory, audio_path_value, "audio component") if audio_path_value is not None else None
    if audio_path is not None:
        if audio_path.suffix.casefold() != ".wav":
            raise ValueError(f"audio component path must end in .WAV: {audio_path}")
        if audio_path == manifest or audio_path.is_symlink() or not audio_path.is_file():
            raise ValueError(f"audio component is missing or not a regular file: {audio_path}")

    frame_pattern = re.compile(rf"^{re.escape(video_base.name)}\.(\d{{4}})\.BMP$", re.IGNORECASE)
    frames: list[FrameComponent] = []
    frame_indices: set[int] = set()
    for entry in directory.iterdir():
        if entry.is_symlink():
            raise ValueError(f"animation component must not be a symlink: {entry}")
        if entry == manifest or entry == audio_path:
            continue
        match = frame_pattern.fullmatch(entry.name)
        if match is None:
            raise ValueError(f"unexpected animation directory entry: {entry}")
        if not entry.is_file():
            raise ValueError(f"video component is not a regular file: {entry}")
        frame_index = int(match.group(1), 10)
        if frame_index == 0 or frame_index in frame_indices:
            raise ValueError(f"invalid or duplicate video frame index in {directory}: {frame_index:04d}")
        frame_indices.add(frame_index)
        frames.append(FrameComponent(frame_index, entry, entry.stat().st_size))
    if not frames or 1 not in frame_indices:
        raise ValueError(f"animation is missing its first video frame: {directory}")
    frames.sort(key=lambda frame: frame.index)

    return AnimationComponents(
        directory,
        manifest,
        manifest_text,
        manifest_lines,
        frame_count,
        video_path_line,
        video_base,
        tuple(frames),
        audio_path_line,
        audio_path,
        has_collision_suffix(directory, collision_suffixes),
    )


def hash_file(path: Path) -> bytes:
    digest = hashlib.sha256()
    with path.open("rb") as input_file:
        while chunk := input_file.read(1024 * 1024):
            digest.update(chunk)
    return digest.digest()


def files_equal(left: Path, right: Path) -> bool:
    if left.stat().st_size != right.stat().st_size:
        return False
    with left.open("rb") as left_file, right.open("rb") as right_file:
        while True:
            left_chunk = left_file.read(1024 * 1024)
            right_chunk = right_file.read(1024 * 1024)
            if left_chunk != right_chunk:
                return False
            if not left_chunk:
                return True


def video_streams_equal(left: AnimationComponents, right: AnimationComponents) -> bool:
    return len(left.frames) == len(right.frames) and all(
        left_frame.index == right_frame.index and files_equal(left_frame.path, right_frame.path)
        for left_frame, right_frame in zip(left.frames, right.frames, strict=True)
    )


def audio_streams_equal(left: AnimationComponents, right: AnimationComponents) -> bool:
    assert left.audio_path is not None and right.audio_path is not None
    return files_equal(left.audio_path, right.audio_path)


def partition_exact_groups(
    candidates: list[AnimationComponents], equivalent: Callable[[AnimationComponents, AnimationComponents], bool]
) -> list[list[AnimationComponents]]:
    groups: list[list[AnimationComponents]] = []
    for candidate in candidates:
        for group in groups:
            if equivalent(candidate, group[0]):
                group.append(candidate)
                break
        else:
            groups.append([candidate])
    return [group for group in groups if len(group) > 1]


def quote_manifest_path(path: str) -> str:
    escaped = path.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def relative_manifest_path(source_directory: Path, target: Path) -> str:
    return Path(os.path.relpath(target, source_directory)).as_posix()


def write_manifest_temporary(animation: AnimationComponents, replacements: dict[int, str]) -> Path:
    if animation.manifest.read_text(encoding="utf-8") != animation.manifest_text:
        raise ValueError(f"animation manifest changed during deduplication: {animation.manifest}")
    lines = animation.manifest_lines.copy()
    for line_index, path in replacements.items():
        lines[line_index] = f"path {quote_manifest_path(path)}\n"
    temporary_file = tempfile.NamedTemporaryFile(
        mode="w",
        encoding="utf-8",
        newline="\n",
        prefix=f".decompose_game_resources.{animation.manifest.name}.",
        suffix=".tmp",
        dir=animation.directory,
        delete=False,
    )
    temporary_path = Path(temporary_file.name)
    try:
        with temporary_file:
            temporary_file.write("".join(lines))
            temporary_file.flush()
            os.fsync(temporary_file.fileno())
        os.chmod(temporary_path, animation.manifest.stat().st_mode)
    except BaseException:
        temporary_path.unlink(missing_ok=True)
        raise
    return temporary_path


def deduplicate_animation_streams(output_directory: Path, collision_suffixes: set[str]) -> DeduplicationSummary:
    output_directory = output_directory.resolve()
    animation_directories = sorted(
        (entry for entry in output_directory.iterdir() if entry.is_dir() and entry.name.casefold() != "xtet"),
        key=lambda entry: (entry.name.casefold(), entry.name),
    )
    animations = [read_animation_components(directory, collision_suffixes) for directory in animation_directories]
    if not animations:
        raise ValueError(f"output contains no animation directories: {output_directory}")

    digest_cache: dict[Path, bytes] = {}

    def digest(path: Path) -> bytes:
        if path not in digest_cache:
            digest_cache[path] = hash_file(path)
        return digest_cache[path]

    audio_sizes: dict[int, list[AnimationComponents]] = {}
    video_shapes: dict[tuple[tuple[int, int], ...], list[AnimationComponents]] = {}
    for animation in animations:
        if animation.audio_path is not None:
            audio_sizes.setdefault(animation.audio_path.stat().st_size, []).append(animation)
        shape = tuple((frame.index, frame.size) for frame in animation.frames)
        video_shapes.setdefault(shape, []).append(animation)

    audio_hashes: dict[tuple[int, bytes], list[AnimationComponents]] = {}
    for size, candidates in audio_sizes.items():
        if len(candidates) > 1:
            for candidate in candidates:
                assert candidate.audio_path is not None
                audio_hashes.setdefault((size, digest(candidate.audio_path)), []).append(candidate)
    audio_groups: list[list[AnimationComponents]] = []
    for candidates in audio_hashes.values():
        if len(candidates) > 1:
            audio_groups.extend(partition_exact_groups(candidates, audio_streams_equal))

    video_hashes: dict[tuple[tuple[int, int, bytes], ...], list[AnimationComponents]] = {}
    for candidates in video_shapes.values():
        if len(candidates) > 1:
            for candidate in candidates:
                signature = tuple((frame.index, frame.size, digest(frame.path)) for frame in candidate.frames)
                video_hashes.setdefault(signature, []).append(candidate)
    video_groups: list[list[AnimationComponents]] = []
    for candidates in video_hashes.values():
        if len(candidates) > 1:
            video_groups.extend(partition_exact_groups(candidates, video_streams_equal))

    def common_rank(animation: AnimationComponents) -> tuple[bool, str, str]:
        return animation.collision_suffixed, animation.directory.name.casefold(), animation.directory.name

    manifest_replacements: dict[Path, dict[int, str]] = {}
    animations_by_manifest = {animation.manifest: animation for animation in animations}
    audio_removals: list[tuple[AnimationComponents, AnimationComponents]] = []
    video_removals: list[tuple[AnimationComponents, AnimationComponents]] = []
    for group in audio_groups:
        canonical = min(group, key=common_rank)
        assert canonical.audio_path is not None
        for duplicate in group:
            if duplicate is canonical:
                continue
            assert duplicate.audio_path is not None and duplicate.audio_path_line is not None
            manifest_replacements.setdefault(duplicate.manifest, {})[duplicate.audio_path_line] = relative_manifest_path(duplicate.directory, canonical.audio_path)
            audio_removals.append((duplicate, canonical))

    for group in video_groups:
        canonical = min(group, key=lambda animation: (-animation.frame_count, *common_rank(animation)))
        for duplicate in group:
            if duplicate is canonical:
                continue
            manifest_replacements.setdefault(duplicate.manifest, {})[duplicate.video_path_line] = relative_manifest_path(duplicate.directory, canonical.video_base)
            video_removals.append((duplicate, canonical))

    temporary_manifests: list[tuple[Path, Path]] = []
    try:
        for manifest in sorted(manifest_replacements, key=lambda path: (path.as_posix().casefold(), path.as_posix())):
            animation = animations_by_manifest[manifest]
            temporary_manifests.append((write_manifest_temporary(animation, manifest_replacements[manifest]), manifest))
        for temporary, manifest in temporary_manifests:
            if manifest.is_symlink() or not manifest.is_file():
                raise ValueError(f"animation manifest changed before publication: {manifest}")
            os.replace(temporary, manifest)
        temporary_manifests.clear()
    finally:
        for temporary, _ in temporary_manifests:
            temporary.unlink(missing_ok=True)

    audio_bytes_reclaimed = 0
    for duplicate, canonical in audio_removals:
        assert duplicate.audio_path is not None and canonical.audio_path is not None
        audio_bytes_reclaimed += duplicate.audio_path.stat().st_size
        duplicate.audio_path.unlink()
        print(f"Shared audio: {duplicate.directory.name} -> {canonical.directory.name}", flush=True)

    video_files_removed = 0
    video_bytes_reclaimed = 0
    for duplicate, canonical in video_removals:
        for frame in duplicate.frames:
            video_bytes_reclaimed += frame.path.stat().st_size
            frame.path.unlink()
            video_files_removed += 1
        print(
            f"Shared video: {duplicate.directory.name} -> {canonical.directory.name} "
            f"({len(duplicate.frames)} frames, frame_count {duplicate.frame_count} -> {canonical.frame_count})",
            flush=True,
        )

    summary = DeduplicationSummary(
        len(audio_groups),
        len(audio_removals),
        audio_bytes_reclaimed,
        len(video_groups),
        len(video_removals),
        video_files_removed,
        video_bytes_reclaimed,
        len(manifest_replacements),
    )
    print(
        f"Deduplicated {summary.audio_groups} audio groups and {summary.video_groups} video groups: "
        f"removed {summary.audio_files_removed} WAVs and {summary.video_files_removed} BMPs, "
        f"reclaimed {summary.audio_bytes_reclaimed + summary.video_bytes_reclaimed} bytes, "
        f"updated {summary.manifests_updated} manifests",
        flush=True,
    )
    return summary


def validate_build_name(name: str) -> None:
    path = Path(name)
    if path.name != name or name in {".", ".."}:
        raise ValueError(f"build must be an immediate directory name: {name!r}")


def find_build_archives(input_directory: Path, build_names: list[str]) -> list[BuildArchives]:
    folded_names: set[str] = set()
    for name in build_names:
        validate_build_name(name)
        folded = name.casefold()
        if folded in folded_names:
            raise ValueError(f"duplicate build in [resources].builds: {name}")
        folded_names.add(folded)

    actual_directories = sorted(
        (entry for entry in input_directory.iterdir() if entry.is_dir()),
        key=lambda entry: (entry.name.casefold(), entry.name),
    )
    configured_names = set(build_names)
    unlisted = [entry.name for entry in actual_directories if entry.name not in configured_names]
    if unlisted:
        raise ValueError(f"input directory contains unlisted build directories: {', '.join(unlisted)}")

    builds: list[BuildArchives] = []
    for name in build_names:
        build_directory = input_directory / name
        if not build_directory.is_dir():
            raise ValueError(f"configured build directory does not exist: {build_directory}")
        entries = list(build_directory.iterdir())
        cdf_archives = sorted(
            (entry for entry in entries if entry.is_file() and entry.suffix.casefold() == ".cdf"),
            key=lambda entry: (entry.name.casefold(), entry.name),
        )
        if not cdf_archives:
            raise ValueError(f"build contains no top-level CDF archives: {build_directory}")
        sfs_matches = [entry for entry in entries if entry.name.casefold() == "xtetdll.sfs" and entry.is_file()]
        if len(sfs_matches) != 1:
            raise ValueError(f"build must contain exactly one top-level XTETDLL.SFS: {build_directory}")
        builds.append(BuildArchives(name, cdf_archives, sfs_matches[0]))
    return builds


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
    build_names = read_string_array(resources, "builds", "resources")

    for tool in (cdf_archive_tool, sfs_archive_tool, flc_animation_tool):
        if not tool.is_file():
            raise ValueError(f"tool is not a regular file: {tool}")
    if not input_directory.is_dir():
        raise ValueError(f"input path is not a directory: {input_directory}")

    builds = find_build_archives(input_directory, build_names)
    output_directory.mkdir(parents=True, exist_ok=True)
    if not output_directory.is_dir():
        raise ValueError(f"output path is not a directory: {output_directory}")
    xtet_directory = output_directory / "xtet"
    xtet_directory.mkdir(exist_ok=True)
    if not xtet_directory.is_dir():
        raise ValueError(f"XTET output path is not a directory: {xtet_directory}")

    for build in builds:
        for archive in build.cdf_archives:
            run_extract(cdf_archive_tool, archive, cdf_collision_suffix(archive, build.name), output_directory, ("--add-format-extensions",))
    for build in builds:
        run_extract(sfs_archive_tool, build.sfs_archive, f"XTETDLL.{build.name}", xtet_directory)

    animations = find_animations(output_directory)
    print(f"Found {len(animations)} animations", flush=True)
    for animation in animations:
        extract_animation(flc_animation_tool, animation)

    collision_suffixes = {cdf_collision_suffix(archive, build.name) for build in builds for archive in build.cdf_archives}
    deduplicate_animation_streams(output_directory, collision_suffixes)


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
