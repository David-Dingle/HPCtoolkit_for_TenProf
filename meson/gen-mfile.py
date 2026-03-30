#!/usr/bin/env python3

# SPDX-FileCopyrightText: Contributors to the HPCToolkit Project
#
# SPDX-License-Identifier: Apache-2.0

# pylint: disable=invalid-name

"Generate a Meson native file for build tools from the current environment."

import argparse
import os
import shutil
import typing
from pathlib import Path
from typing import Set, Tuple

KNOWN_BINARIES: Set[Tuple[str, ...]] = {
    ("patchelf",),
    ("sphinx-build",),
    ("CodeChecker",),
}


def find_binary(names: Tuple[str, ...]) -> typing.Optional[Path]:
    "Search for a binary under multiple different names"
    for name in names:
        path = shutil.which(name)
        if path is not None:
            return Path(path)
    return None


class NativeFile:
    # pylint: disable=too-few-public-methods
    """Represents a Meson native file for build tools."""

    def __init__(self, strict: bool = True) -> None:
        """Initialize the native file with binaries from the active environment."""
        self.binaries = {}
        for names in KNOWN_BINARIES:
            path = find_binary(names)
            if path is not None:
                self.binaries[names[0]] = path
            elif strict:
                raise RuntimeError(f"Could not find binary: {names[0]}")

    def render(self) -> str:
        """Render the native file as a string."""
        result = "[binaries]\n"
        for name, path in self.binaries.items():
            result += f"{name} = '{path}'\n"
        return result


def main() -> None:
    """Main entry point for the script."""
    parser = argparse.ArgumentParser(
        description="Generate a Meson native file for build tools from the current environment."
    )
    parser.add_argument(
        "--loose",
        action="store_true",
        help="Continue even if parts of the environment are not found",
    )
    parser.add_argument(
        "--output-to-pixi-env",
        action="store_true",
        help="Output the native file to the Pixi environment",
    )
    parser.add_argument(
        "output",
        nargs="?",
        type=Path,
        help="Output the native file to a specific path",
    )
    args = parser.parse_args()

    if args.output_to_pixi_env:
        if args.output:
            raise ValueError("Cannot specify both --output-to-pixi-env and -o/--output")
        if not os.environ.get("PIXI_ENVIRONMENT_NAME") or not os.environ.get(
            "CONDA_PREFIX"
        ):
            raise ValueError("--output-to-pixi-env but not in a Pixi environment")
        args.output = Path(os.environ["CONDA_PREFIX"]) / "meson.ini"
    elif not args.output:
        raise ValueError("No output specified")

    result = NativeFile(strict=not args.loose).render()

    if args.output == Path("-"):
        print(result)
    else:
        if args.output.exists():
            args.output.rename(args.output.with_suffix(args.output.suffix + ".bak"))
        args.output.write_text(result)
        print(
            f"Native file written, apply with `meson setup --native-file {args.output}`"
        )


if __name__ == "__main__":
    main()
