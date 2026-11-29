#!/usr/bin/env python3
"""Install a release appcast unless the deployed feed already offers a newer version."""

import argparse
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    candidate = latest_version(args.source)
    if args.destination.exists() and latest_version(args.destination) > candidate:
        print(f"Keeping newer appcast at {args.destination}")
        return
    shutil.copyfile(args.source, args.destination)


if __name__ == "__main__":
    main()
