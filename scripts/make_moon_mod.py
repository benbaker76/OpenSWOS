#!/usr/bin/env python3
"""make_moon_mod.py -- the MOON mod's data from the Moon demo's disk and the player's 96/97 data.

    python3 -I scripts/make_moon_mod.py --adf DEMO.adf --assets ASSETS --out MODS/moon

Sensible World of Moon Soccer was a demo of SWOS on Amiga Action's cover disk, issue 65
(Christmas 1994): England, Italy and Scotland made planets -- MOON, MERCURY, VENUS -- with their
clubs' names scrambled, Europe the MILKY WAY, the world the UNIVERSE. Its disk (volume SWOS1,
Amiga OFS; "unpacked disk 1 of 2" in the TOSEC sets -- the magazine's own disk holds it as
MOONSOC.dms) has the three planets' team files, its crater pitch and its menu music.

This makes the game's `moon` mod (docs/MOON.md) from it, as a team database mod
(docs/MODS.md §10.4: "slot": "teamdb", offline only) with the demo's own files beside it:

    mod.json                            the manifest
    data_json/teams/ENGLAND.json ...    the demo's three files, its nationality numbers as 96/97's
    data_json/teams/<every other>.json  the player's 96/97 files, every name scrambled as the demo
                                        scrambled them (a planet's club in a cup list or the pool
                                        is the demo's club of its place)
    data_json/translations/<lang>.json  the planets', leagues' and cups' names, the rest scrambled
    data_json/teamdb.json               the season, the nationality codes (scrambled)
    moon/SWCPITCH.MAP, moon/MENMUSIC.MOD the crater pitch and the menu music, as on the disk (RNC)

Nothing of the demo or of 96/97 is in the repository: the player's own copies make it (OpenSWOS
Setup does the same in C: tools/swosdata, checked against this script's output). The same input
gives the same bytes.
"""
import argparse
import json
import os
import re
import struct
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import swos_team_file as tf                                     # noqa: E402
from assign_team_uuids import checksum, with_checksum, with_uuid_first  # noqa: E402

MOD_UUID = "d1c05e93-b99a-4750-b95a-266b0920103a"   # the moon mod's, for ever: its teams' ids follow
MOD_VERSION = "1"

# The demo's files: the planets' clubs (96/97's file names, the countries they took), and what
# the game shows of the demo besides them.
kPlanetFiles = {"008": "ENGLAND", "020": "ITALY", "033": "SCOTLAND"}
kDiskFiles = ("grafs/SWCPITCH.MAP", "sound/MENMUSIC.MOD")

# The demo's own club: its file holds it scrambled (GRRH XQCNHG, England's 24th, MOON LEAGUE); the
# demo calls it MOON UNITED (its program's string).
kMoonUnited = ("ENGLAND", 23, "GRRH XQCNHG", "MOON UNITED")

# The demo's names (its program's strings), by the game's string symbols (translations).
kMoonCountries = {                      # (symbol: name, adjective -- the demo's planets have none:
    "_aEngland": ("MOON", ""), "_aEngland_0": ("MOON", ""),    #  " MOON\0\0", so a table reads
    "_aItaly": ("MERCURY", ""), "_aScotland": ("VENUS", ""),   #  MOON PREMIER, not MOON MOON PREMIER)
    "_aEurope": ("MILKY WAY", "EUROPEAN"),
}
kMoonStrings = {
    "_aPremierLeague": "MOON PREMIER", "_aPremier": "MOON PREMIER",
    "_aDivisionOne": "MOON LEAGUE", "_aDivisionTwo": "PLUTO LEAGUE",
    "_aDivisionThree": "SATURN LEAGUE",
    "_aCup_4": "SUN CUP", "_aCup_5": "SUN CUP", "_aLeagueCup": "JUPITER CUP",
    "_aLeagueCup_0": "JUPITER CUP",
    "_aSerieA": "MERCURY A", "_aSerieB": "MERCURY B", "_aCoppaItalia": "MERCURY CUP",
    "_aCoppa": "MERCURY CUP",
    "_aCup_6": "VENUS CUP", "_aCup_7": "VENUS CUP",
    "_aEuropeanChampi_1": "MILKY WAY CUP", "_aEuropeanCup": "GALAXY CUP",
    "_aLeagueCup_1": "NEPTUNE CUP", "_aLeagueCup_2": "NEPTUNE CUP",
    "_aEuropeanCupWin": "SATURN CUP", "_aEuroCwCup": "SATURN CUP",
    "_aEufaCup": "MARS CUP", "_aEufaCup_0": "MARS CUP",
    "_aDiv1Playoffs": "MOON PLAYOFFS",
    "_aWorldCup": "UNIVERSE CHAMPIONSHIP",
    "_aWorld": "UNIVERSE", "_aWorld_0": "UNIVERSE", "_aWorld_1": "ÿUNIVERSE",
}
kMoonMarket = {                         # (English only: the other languages keep their sentences)
    "_aPlayersOnDomes": "PLAYERS ON MOON MARKET", "_aPlayersOnForei": "PLAYERS ON UNIVERSE MARKET",
    "_aViewDomesticPl": "VIEW MOON TRANSFER MARKET", "_aViewForeignPla": "VIEW UNIVERSE PLAYER MARKET",
    "_aBuyOtherDomest": "BUY MOON PLAYER", "_aBuyOtherForeig": "BUY ALIEN PLAYER",
}
kLanguages = ("en", "de", "es", "fr", "it", "nl")
kPlanetNationals = {8: "MOON", 20: "MERCURY", 33: "VENUS"}   # (national team names, by country)


def scramble(text):
    """The demo's cipher: each letter seven on, past Z from B (A is never shown)."""
    out = []
    for ch in text:
        if "A" <= ch <= "Z":
            n = ord(ch) - 65 + 7
            out.append(chr(65 + (n if n < 26 else n - 25)))
        else:
            out.append(ch)
    return "".join(out)


# ---- the disk: Amiga OFS, read straight off the image ----

def adf_files(adf):
    """{path: bytes} of every file on an OFS disk image."""
    if len(adf) != 901120 or adf[:3] != b"DOS" or adf[3] & 1:
        raise ValueError("not an Amiga OFS disk image")
    blk = lambda n: adf[n * 512:(n + 1) * 512]
    long_ = lambda b, o: struct.unpack(">I", b[o:o + 4])[0]
    out = {}

    def walk(dir_block, path, depth):
        b = blk(dir_block)
        for i in range(72):
            h = long_(b, 24 + i * 4)
            seen = 0
            while 0 < h < 1760 and seen < 1760:
                e = blk(h)
                name = e[433:433 + min(e[432], 30)].decode("latin-1")
                kind = struct.unpack(">i", e[508:512])[0]
                if kind == 2 and depth < 8:
                    walk(h, path + name + "/", depth + 1)
                elif kind == -3:
                    size, data, d = long_(e, 324), bytearray(), long_(e, 16)
                    while 0 < d < 1760 and len(data) < size:
                        db = blk(d)
                        data += db[24:24 + min(long_(db, 12), 488)]
                        d = long_(db, 16)
                    out[path + name] = bytes(data[:size])
                h = long_(e, 496)
                seen += 1
    walk(880, "", 0)
    return out


def demo_disk(path):
    adf = open(path, "rb").read()
    files = adf_files(adf)
    need = ["data/TEAM.%s" % n for n in kPlanetFiles] + list(kDiskFiles) + ["SWOS2"]
    missing = [n for n in need if n not in files]
    if missing:
        sys.exit("make_moon_mod: %s: no %s -- not the Moon demo's disk?" % (path, ", ".join(missing)))
    return files


def demo_codes(swos2):
    """The demo's nationality codes, as its program lists them (its own order)."""
    prog = tf.rnc_unpack(swos2) if swos2[:3] == b"RNC" else swos2
    at = prog.find(b"ALBAUTBEL")
    if at < 0:
        sys.exit("make_moon_mod: the demo's program has no nationality codes")
    end = at
    while end + 3 <= len(prog) and re.fullmatch(rb"[A-Z]{3}", prog[end:end + 3]):
        end += 3
    s = prog[at:end].decode("ascii")
    return [s[i:i + 3] for i in range(0, len(s), 3)]


def game_codes():
    """96/97's nationality codes, as the game lists them (src/swos_data_bulk_imports.c)."""
    src = open(os.path.join(REPO, "src", "swos_data_bulk_imports.c"), encoding="latin-1").read()
    body = src[src.index("_shortCountryNames[NATIONALITY_CODES * 3] ="):]
    body = body[:body.index(";")]
    s = "".join(re.findall(r'"([^"]*)"', body))
    return [s[i:i + 3] for i in range(0, len(s), 3)]


# ---- the teams ----

def ids(doc):
    """Each team of a file its ids (derived from the mod's uuid) and checksum, as the database has
    them (scripts/assign_team_uuids.py's key order)."""
    ns = uuid.UUID(MOD_UUID)
    teams = []
    for t in doc["teams"]:
        c, o = t["team"]["country_number"], t["team"]["team_ordinal"]
        players = [with_uuid_first(p, str(uuid.uuid5(ns, "team/%d/%d/player/%d" % (c, o, i))))
                   for i, p in enumerate(t["players"])]
        entry = {"uuid": str(uuid.uuid5(ns, "team/%d/%d" % (c, o))), "team": t["team"], "players": players}
        teams.append(with_checksum(entry, checksum(players)))
    doc["teams"] = teams
    return doc


def planet_file(blob, country_name, dcodes, gcodes):
    teams = tf.parse_blob(tf.rnc_unpack(blob))
    for t in teams:
        for p in t["players"]:
            n = p["nationality"] & 255
            code = dcodes[n] if n < len(dcodes) else None
            if code not in gcodes:
                sys.exit("make_moon_mod: %s: nationality %d (%s) not in 96/97's list" % (country_name, n, code))
            to = gcodes.index(code)
            p["nationality"] = to - 256 if to > 127 else to     # (a signed byte, as the database has it)
        if (country_name, t["team"]["team_ordinal"], t["team"]["team_name"]) == kMoonUnited[:3]:
            t["team"]["team_name"] = kMoonUnited[3]
    c = teams[0]["team"]["country_number"]
    return ids({"type": "team", "country": c, "country_name": country_name, "count": len(teams),
                "teams": teams})


def universe(assets_teams, planet_docs):
    """{file name: doc}: the player's 96/97 files but the planets', every name scrambled."""
    planets = {}
    for doc in planet_docs.values():
        for t in doc["teams"]:
            tm = t["team"]
            planets[(tm["country_number"], tm["team_ordinal"])] = {"team": tm, "players": t["players"]}
    out = {}
    for name in sorted(os.listdir(assets_teams)):
        stem = name[:-5]
        if not name.endswith(".json") or stem in planet_docs or stem == "CUSTOM":
            continue
        doc = json.load(open(os.path.join(assets_teams, name), encoding="utf-8"))
        kind = doc.get("type")
        if kind == "pool":
            for pp in doc["players"]:
                pp["team_name"] = scramble(pp["team_name"])
                pp["player"]["player_name"] = scramble(pp["player"]["player_name"])
        elif kind in ("team", "tmd"):
            national = kind == "team" and doc.get("country", 0) >= 80
            teams = []
            for t in doc["teams"]:
                tm = t["team"]
                key = (tm["country_number"], tm["team_ordinal"])
                if kind == "tmd" and key in planets:     # (a planet's club in a cup list: the demo's)
                    teams.append(dict(t, team=planets[key]["team"], players=[
                        {k: v for k, v in p.items() if k != "uuid"} for p in planets[key]["players"]]))
                    continue
                if national and tm["team_name"] in ("ENGLAND", "ITALY", "SCOTLAND"):
                    tm["team_name"] = {"ENGLAND": "MOON", "ITALY": "MERCURY", "SCOTLAND": "VENUS"}[tm["team_name"]]
                else:
                    tm["team_name"] = scramble(tm["team_name"])
                tm["coach_name"] = scramble(tm["coach_name"])
                for p in t["players"]:
                    p["player_name"] = scramble(p["player_name"])
                teams.append(t)
            doc["teams"] = teams
        else:
            continue
        out[stem] = doc
    return out


def translations():
    out = {}
    for lang in kLanguages:
        game = json.load(open(os.path.join(REPO, "bin", "data_json", "translations", lang + ".json"),
                              encoding="utf-8"))
        countries = {}
        for sym, pair in sorted(game.get("countries", {}).items()):
            if sym in kMoonCountries:
                countries[sym] = list(kMoonCountries[sym])
            elif isinstance(pair, list) and len(pair) == 2 and len(pair[0]) > 1 and \
                    "LOSE" not in pair[0] and sym not in ("_aCustom", "_aEditedCustoms"):
                countries[sym] = [scramble(pair[0]), scramble(pair[1])]
        strings = dict(kMoonStrings)
        if lang == "en":
            strings.update(kMoonMarket)
        out[lang] = {"strings": strings, "countries": countries}
    return out


def teamdb(gcodes):
    return {"format": "openswos-teamdb", "version": 1, "name": "MOON", "season_year": 1994,
            "fixes": "1111100",
            "nationality_codes": {str(i): scramble(c) for i, c in enumerate(gcodes)}}


def manifest():
    return {"uuid": MOD_UUID, "id": "moon", "name": "Moon Soccer", "version": MOD_VERSION,
            "author": "Sensible Software (the 1994 demo, Amiga Action 65's cover disk); OpenSWOS",
            "about": "Sensible World of Moon Soccer: England, Italy and Scotland as the planets MOON, "
                     "MERCURY and VENUS, the moon's physics, its crater pitch and its music.",
            "targets": ["sdl"], "changes": "data", "slot": "teamdb", "online": False, "default": False}


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def dump(doc):
    return (json.dumps(doc, indent=1, ensure_ascii=False) + "\n").encode("utf-8")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--adf", required=True, help="the Moon demo's disk (volume SWOS1), an .adf")
    ap.add_argument("--assets", required=True, help="the player's assets folder (OpenSWOS Setup's)")
    ap.add_argument("--out", required=True, help="the mod's folder to write (mods/moon)")
    a = ap.parse_args(argv)
    teams_dir = os.path.join(a.assets, "data_json", "teams")
    if not os.path.isfile(os.path.join(teams_dir, "ENGLAND.json")):
        sys.exit("make_moon_mod: %s has no data_json/teams (run OpenSWOS Setup first)" % a.assets)

    disk = demo_disk(a.adf)
    dcodes, gcodes = demo_codes(disk["SWOS2"]), game_codes()
    planets = {name: planet_file(disk["data/TEAM.%s" % n], name, dcodes, gcodes)
               for n, name in kPlanetFiles.items()}
    files = {"mod.json": dump(manifest()), "data_json/teamdb.json": dump(teamdb(gcodes))}
    for stem, doc in planets.items():
        files["data_json/teams/%s.json" % stem] = dump(doc)
    for stem, doc in universe(teams_dir, planets).items():
        files["data_json/teams/%s.json" % stem] = dump(doc)
    for lang, doc in translations().items():
        files["data_json/translations/%s.json" % lang] = dump(doc)
    for f in kDiskFiles:
        files["moon/" + os.path.basename(f)] = disk[f]
    for rel, data in sorted(files.items()):
        write(os.path.join(a.out, rel), data)
    print("make_moon_mod: %d files -> %s" % (len(files), a.out))


if __name__ == "__main__":
    main()
