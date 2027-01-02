# SPDX-FileCopyrightText: 2027 Justinas V. Daugmaudis
# SPDX-License-Identifier: BSL-1.0

import shlex
from pathlib import Path

from invoke import Context, Exit, task

ROOT = Path(__file__).resolve().parent


@task(
    name="format",
    help={
        "check": "Change nothing, and fail if a file isn't formatted",
        "clang-format": "The clang-format binary to use",
    },
)
def format_sources(c: Context, check: bool = False, clang_format: str = "clang-format") -> None:
    """Apply .clang-format to every .cpp and .cppm file that git tracks."""
    # Without it, clang-format would silently fall back to the LLVM style
    if not (ROOT / ".clang-format").is_file():
        raise Exit(f"{ROOT / '.clang-format'} is missing")

    with c.cd(ROOT):
        # Only tracked files, which leaves out the dependencies that CMake downloads
        tracked = c.run("git ls-files -z --deduplicate -- '*.cpp' '*.cppm'", hide="out").stdout
        # Deleted files are still tracked until the deletion is staged
        files = [f for f in tracked.split("\0") if f and (ROOT / f).is_file()]
        if not files:
            return

        mode = ["--dry-run", "--Werror"] if check else ["-i"]
        c.run(shlex.join([clang_format, "--style=file", *mode, *files]))
