#!/usr/bin/env python3
"""check_moon_mod.py -- OpenSWOS Setup's moon mod against scripts/make_moon_mod.py's.

    python3 -I scripts/check_moon_mod.py SETUP_MODS/moon SCRIPT_MODS/moon

The two lay their JSON out differently (the setup as its team files, Python as json.dumps), so a
JSON file is compared by value and every other file byte for byte. The same files on both sides.
Exit status 0 when they are the same, 1 when not.
"""
import json
import os
import sys


def files(root):
    out = set()
    for d, _, names in os.walk(root):
        for n in names:
            out.add(os.path.relpath(os.path.join(d, n), root).replace(os.sep, "/"))
    return out


def first_difference(a, b, path=""):
    if type(a) != type(b):
        return "%s: %r vs %r" % (path or "/", a, b)
    if isinstance(a, dict):
        for k in sorted(set(a) | set(b)):
            if k not in a or k not in b:
                return "%s/%s: only on one side" % (path, k)
            d = first_difference(a[k], b[k], "%s/%s" % (path, k))
            if d:
                return d
    elif isinstance(a, list):
        if len(a) != len(b):
            return "%s: %d vs %d items" % (path or "/", len(a), len(b))
        for i, (x, y) in enumerate(zip(a, b)):
            d = first_difference(x, y, "%s[%d]" % (path, i))
            if d:
                return d
    elif a != b:
        return "%s: %r vs %r" % (path or "/", a, b)
    return None


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    a, b = sys.argv[1], sys.argv[2]
    fa, fb = files(a), files(b)
    bad = 0
    for rel in sorted(fa ^ fb):
        print("only in %s: %s" % (a if rel in fa else b, rel))
        bad += 1
    for rel in sorted(fa & fb):
        pa, pb = os.path.join(a, rel), os.path.join(b, rel)
        if rel.endswith(".json"):
            d = first_difference(json.load(open(pa, encoding="utf-8")), json.load(open(pb, encoding="utf-8")))
        else:
            d = None if open(pa, "rb").read() == open(pb, "rb").read() else "the bytes differ"
        if d:
            print("%s: %s" % (rel, d))
            bad += 1
    print("%d files, %s" % (len(fa | fb), "the same" if not bad else "%d differ" % bad))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
