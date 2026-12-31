#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 project contributors
# SPDX-License-Identifier: GPL-3.0-only

"""Combine verified per-page Chandra Markdown without moving extracted images."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import signal
import tempfile
from urllib.parse import quote
import uuid

from client import safe_name


def merge_pages(root, names, output_name):
    if not safe_name(output_name) or Path(output_name).suffix.lower() != ".md":
        raise ValueError("Invalid combined Markdown name.")
    if not names or len(set(names)) != len(names):
        raise ValueError("The page list is empty or contains duplicate names.")
    root = root.absolute()
    parts = []
    model_identity = None
    for index, name in enumerate(names, 1):
        if not safe_name(name):
            raise ValueError("Invalid Chandra page name.")
        page = root / name
        if page.is_symlink() or not page.is_dir():
            raise ValueError(f"Chandra page directory is unavailable: {page}")
        manifest_path = page / ".scantailor-chandra.json"
        if manifest_path.is_symlink():
            raise ValueError(f"Unsafe Chandra page manifest: {manifest_path}")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        if not isinstance(manifest, dict):
            raise ValueError(f"Invalid Chandra page manifest: {manifest_path}")
        files = manifest.get("files")
        input_digest = manifest.get("image_sha256")
        markdown_name = f"{name}.md"
        metadata_name = f"{name}_metadata.json"
        if (
            not isinstance(files, dict)
            or markdown_name not in files
            or metadata_name not in files
            or not isinstance(input_digest, str)
            or len(input_digest) != 64
            or any(c not in "0123456789abcdef" for c in input_digest)
        ):
            raise ValueError(f"Invalid Chandra page manifest: {manifest_path}")
        content = None
        metadata = None
        for filename, digest in files.items():
            if not safe_name(filename) or not isinstance(digest, str):
                raise ValueError(f"Invalid Chandra output name in {manifest_path}.")
            source = page / filename
            if source.is_symlink() or not source.is_file():
                raise ValueError(f"Chandra output is missing or unsafe: {source}")
            data = source.read_bytes()
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"Chandra output was modified after recognition: {source}")
            if filename == markdown_name:
                content = data.decode("utf-8")
            elif filename == metadata_name:
                metadata = json.loads(data)
        if (
            not isinstance(metadata, dict)
            or not isinstance(metadata.get("identity"), dict)
            or not metadata["identity"]
            or metadata.get("image_sha256") != manifest.get("image_sha256")
        ):
            raise ValueError(f"Invalid Chandra page metadata: {page / metadata_name}")
        if model_identity is None:
            model_identity = metadata["identity"]
        elif metadata["identity"] != model_identity:
            raise ValueError("Chandra pages were produced by different model versions or settings.")
        for filename in files:
            if Path(filename).suffix.lower() in (".webp", ".png", ".jpg", ".jpeg"):
                target = f"{quote(name, safe='')}/{quote(filename, safe='')}"
                content = content.replace(f"]({filename})", f"]({target})")
                content = content.replace(f'src="{filename}"', f'src="{target}"')
                content = content.replace(f"src='{filename}'", f"src='{target}'")
        content = content.strip("\n")
        parts.append(f"<!-- Page {index}: {quote(name, safe='')} -->\n\n{content}")
    combined = ("\n\n".join(parts) + "\n").encode("utf-8")
    destination = root / output_name
    if destination.is_symlink():
        raise ValueError(f"Unsafe combined Markdown path: {destination}")
    if destination.is_file() and destination.read_bytes() == combined:
        return False
    backup = None
    if destination.exists():
        if not destination.is_file():
            raise ValueError(f"Combined Markdown path is not a file: {destination}")
        backup_root = root / ".scantailor-chandra-backups"
        if backup_root.is_symlink():
            raise ValueError(f"Unsafe Chandra backup directory: {backup_root}")
        backup_root.mkdir(mode=0o700, exist_ok=True)
        backup = backup_root / f"{output_name}-{uuid.uuid4().hex}"
        destination.rename(backup)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=root, prefix=".chandra-document-", delete=False) as output:
            temporary = Path(output.name)
            output.write(combined)
        os.replace(temporary, destination)
    except OSError:
        if backup is not None and not destination.exists():
            backup.rename(destination)
        raise
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--pages", required=True, type=Path)
    parser.add_argument("--output-name", default="document.md")
    args = parser.parse_args()
    names = json.loads(args.pages.read_text(encoding="utf-8"))
    if not isinstance(names, list) or not all(isinstance(name, str) for name in names):
        raise ValueError("The Chandra page list must be a JSON string array.")
    changed = merge_pages(args.root, names, args.output_name)
    print(json.dumps({"written": changed, "pages": len(names)}))


def cancelled(_signum, _frame):
    raise InterruptedError("Chandra merge cancelled.")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, cancelled)
    try:
        main()
    except (OSError, ValueError, UnicodeError) as error:
        import sys

        print(f"Chandra merge: {error}", file=sys.stderr)
        sys.exit(1)
