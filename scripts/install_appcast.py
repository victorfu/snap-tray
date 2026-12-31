#!/usr/bin/env python3
"""Install an appcast or installer links unless a newer version is already deployed."""

import argparse
import json
import re
import shutil
import xml.etree.ElementTree as ET
from pathlib import Path


def latest_version(path):
    version_attribute = "{http://www.andymatuschak.org/xml-namespaces/sparkle}version"
    versions = []
    for item in ET.parse(path).findall("./channel/item"):
        enclosure = item.find("enclosure")
        version = enclosure.get(version_attribute, "") if enclosure is not None else ""
        if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
            raise ValueError(f"Invalid release version in {path}: {version!r}")
        versions.append(tuple(map(int, version.split("."))))
    if not versions:
        raise ValueError(f"No releases found in {path}")
    return max(versions)


def installer_version(path):
    tag = json.loads(path.read_text(encoding="utf-8"))["tag"]
    if not re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag):
        raise ValueError(f"Invalid release tag in {path}: {tag!r}")
    return tuple(map(int, tag[1:].split(".")))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--installers", action="store_true", help="Compare installer JSON tags")
    args = parser.parse_args()
    version = installer_version if args.installers else latest_version
    candidate = version(args.source)
    if args.destination.exists() and version(args.destination) > candidate:
        print(f"Keeping newer release at {args.destination}")
        return
    shutil.copyfile(args.source, args.destination)


if __name__ == "__main__":
    main()
