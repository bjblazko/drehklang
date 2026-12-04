#!/usr/bin/env python3
"""kanso's internal/selfcare/meditations.json -> /SelfCare/meditations.txt.

The line format the firmware reads (lib/selfcare/Catalogue.h), one record
per line, fields split by TAB:

  voice  <id>  <name de>  <name en>
  med    <id>  <group>  <minutes>  <quiet end 0|1>  <title de>  <title en>
  line   <pause seconds>

Usage: meditations-to-txt.py <meditations.json> <meditations.txt>
"""
import json
import re
import sys

PREFIX = re.compile(r"^Meditation:\s*")


def clean(text):
    return " ".join(str(text).replace("\t", " ").split())


def main(source, target):
    with open(source, encoding="utf-8") as f:
        data = json.load(f)
    out = []
    for voice in data["voices"]:
        out.append(["voice", voice["id"], clean(voice["de"]), clean(voice["en"])])
    for med in data["meditations"]:
        titles = [clean(PREFIX.sub("", med["title"][lang])) for lang in ("de", "en")]
        out.append(["med", med["id"], med["group"], str(med["minutes"]),
                    "1" if med.get("quiet_end") else "0", *titles])
        for line in med["lines"]:
            out.append(["line", str(line["pause"])])
    with open(target, "w", encoding="utf-8") as f:
        for record in out:
            f.write("\t".join(record) + "\n")
    print(f"{len(data['meditations'])} meditations, {len(data['voices'])} voices")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    main(sys.argv[1], sys.argv[2])
