import argparse
import json
import re
import sys
import zipfile
from pathlib import Path
from tempfile import TemporaryDirectory

VALUE_PATTERN = re.compile(r'^\s*inline\s+constexpr\s+std::string_view\s+(Name|Author|Description|Version)\s*=\s*"((?:\\.|[^"\\])*)";\s*$')
REQUIRED_VALUES = ("Name", "Author", "Description", "Version")


def parse_version(path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        match = VALUE_PATTERN.match(line)
        if match:
            values[match.group(1)] = bytes(match.group(2), "utf-8").decode("unicode_escape")
    missing = [name for name in REQUIRED_VALUES if not values.get(name)]
    if missing:
        raise ValueError("Missing version metadata: " + ", ".join(missing))
    return values


def build_manifest(values: dict[str, str]) -> dict[str, object]:
    name = values["Name"]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9._-]*", name):
        raise ValueError(f"Invalid mod folder name: {name}")
    return {
        "type": "preload-native",
        "name": name,
        "author": values["Author"],
        "description": values["Description"],
        "version": values["Version"],
        "minecraft_versions": ["1.26.71*"],
        "entry": "libBedrockTools.so",
        "icon": "icon.png",
        "overwrite_files": ["icon.png", "resources/minecraft.ttf"],
        "overwrite_folders": [],
    }


def write_package(library: Path, icon: Path | None, font: Path, version_header: Path, output: Path) -> None:
    files = {
        "libBedrockTools.so": library,
        "resources/minecraft.ttf": font,
    }
    if icon is not None and icon.is_file():
        files["icon.png"] = icon
    for path in (*files.values(), version_header):
        if not path.is_file():
            raise FileNotFoundError(f"Package input not found: {path}")

    manifest = build_manifest(parse_version(version_header))
    if "icon.png" not in files:
        manifest.pop("icon")
        manifest["overwrite_files"].remove("icon.png")
    manifest_text = json.dumps(manifest, indent=2, ensure_ascii=False) + "\n"
    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temp_dir:
        temporary = Path(temp_dir) / output.name
        with zipfile.ZipFile(temporary, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
            archive.writestr("manifest.json", manifest_text)
            for name, path in files.items():
                archive.write(path, name)

        with zipfile.ZipFile(temporary) as archive:
            if set(archive.namelist()) != {"manifest.json", *files}:
                raise RuntimeError("Unexpected package entries")
            if json.loads(archive.read("manifest.json")) != manifest:
                raise RuntimeError("Manifest verification failed")
            for name, path in files.items():
                if archive.getinfo(name).file_size != path.stat().st_size:
                    raise RuntimeError(f"Package verification failed for {name}")
            invalid = archive.testzip()
            if invalid is not None:
                raise RuntimeError(f"Package verification failed for {invalid}")

        temporary.replace(output)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--library", required=True, type=Path)
    parser.add_argument("--icon", required=True, type=Path)
    parser.add_argument("--without-icon", action="store_true")
    parser.add_argument("--font", required=True, type=Path)
    parser.add_argument("--version-header", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    try:
        icon = None if args.without_icon else args.icon.resolve()
        write_package(args.library.resolve(), icon, args.font.resolve(), args.version_header.resolve(), args.output.resolve())
    except Exception as error:
        print(error, file=sys.stderr)
        return 1
    print(args.output.resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
