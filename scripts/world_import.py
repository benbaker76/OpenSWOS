#!/usr/bin/env python3
"""world_import.py -- build a world's game data from the SWOS 96/97 Mod's
(docs/WORLD_2026_27.md, phase 3).

    python3 -I scripts/world_import.py              # World 2026-27 -> bin/data_json/worlds/2627/
    python3 -I scripts/world_import.py --mod DIR --out DIR --data-c FILE
                                                    # from another copy of the Mod's data, into
                                                    # another folder (scripts/world_import_compare.sh:
                                                    # the same import from two sets of packs)

Reads the Mod's data as Davide Lorigliola sent it (bin/data_json/worlds/2627/mod/: his
teams in OpenSWOS team JSON, his packs) -- or as scripts/world_from_mod.py writes it from an
installed Mod (docs/WORLD_2026_27.md 6d) and writes what the game reads for that world:

    bin/data_json/worlds/2627/teams/ITALY.json        the country's team file, our format
    bin/data_json/worlds/2627/competitions/leagues.json  the league records that differ
                                                        from 96/97, by id (an overlay:
                                                        src/save_format_json.c)
    bin/data_json/worlds/2627/data/TEAM.020           the same teams as the binary file the
                                                        Amiga reads (RNC, as 96/97's)
    src/world_data.c                                  the same records baked, for the Amiga
                                                        (and both targets at start-up:
                                                        World_InstallBaked) -- committed, it
                                                        holds only league shapes and the
                                                        cups' brackets (team-file ordinals)

The world so far is ONE country, Italy, whole: 256 clubs, its league Serie A, Serie B,
Serie C's three groups side by side and Serie D's nine (phase 4: levels of groups,
include/league_groups.h; Serie D's odd groups play real rounds, include/fixture_rounds.h), its
Coppa Italia and Coppa Italia Serie C from the real draw (include/world_cups.h). Every other
country stays 96/97's (the overlay falls back to it).

What our engine cannot show yet is mapped, and counted on the way:
  - 16 players a team; the Mod's extra squad players (its long benches' 17-30) are kept apart,
    "extra_players" beside "players" (the same fields and ids), which the game reads past --
    its long benches and CPU replacements will play them (docs/WORLD_2026_27.md, the Mod 4.1);
  - nationalities past the Mod's 213 (none in 2026-27) -> the club's country's;
  - shirt numbers outside 1..99 -> the free ones.

Ids: every team and player gets its uuid here, CANONICAL for netplay (docs/TEAM_IDS.md):
uuid5 in the database's namespace of "2627/team/<club id>" and ".../player/<index>" --
the Mod's club id (club:ita.<press name>), so a club keeps its id whatever its file or
place -- and the checksum of what a match plays it by, as scripts/assign_team_uuids.py
computes it. The data is not to be published yet: bin/data_json/worlds/ is ignored.
"""
import collections
import copy
import csv
import glob
import hashlib
import json
import os
import re
import sys
import uuid

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(REPO, "scripts"))
import emit_competitions
import world_split                     # noqa: E402  (emit_league)
import swos_team_file as tf                  # noqa: E402  (the binary TEAM.nnn)
TAG = "2627"                # the world imported (--tag): its folder, its ids' namespace, its baked file
WORLD = os.path.join(REPO, "bin", "data_json", "worlds", TAG)
MOD = os.path.join(WORLD, "mod")
DATA_C = os.path.join(REPO, "src", "world_data.c")
BASE = os.path.join(REPO, "bin", "data_json")

NAMESPACE = uuid.UUID("af19cc5a-6529-537b-935b-407bd73b75fb")   # assign_team_uuids.py's
SKILLS = ("passing", "velocity", "heading", "tackling", "control", "speed", "finishing")
NATIONS_NAMED = 214         # the short country names (_shortCountryNames: the game's 153, the Mod's 61)
PURPLE, MAROON = 10, 6
counts = collections.Counter()


def checksum(players):
    data = bytearray()
    for p in players:
        data.append(p["position"] & 7)
        data.extend(p[k] & 15 for k in SKILLS)
        data.append(p["price"] & 255)
    return hashlib.sha1(bytes(data)).hexdigest()[:16]


def player(p, home_nation):
    """The Mod's packed player record, as our split one."""
    pf, ci = p["position_and_face"] & 255, p["cards_injuries"] & 255
    face = (pf >> 3) & 3
    if face == 3:
        counts["face 3 (black, blond hair)"] += 1
    nat = p["nationality"] & 255
    if nat >= NATIONS_NAMED:
        nat = home_nation
        counts["nationality without a name -> the club's country's"] += 1
    vh, tc, sf = p["velocity_heading"] & 255, p["tackling_control"] & 255, p["speed_finishing"] & 255
    out = {
        "nationality": nat,
        "cached_match_value": p["field_1"] & 255,
        "shirt_number": p["shirt_number"] & 255,
        "player_name": p["player_name"],
        "looks": p.get("field_19", 0) & 7 if len(p["player_name"]) < 22 else 0,   # (byte 25: the Mod's looks)
        "position": pf >> 5,
        "face": face,
        "flags": pf & 7,
        "cards": ci & 3,
        "injury": (ci >> 2) & 7,
        "status_bucket": ci >> 5,
        "passing": p["passing"] & 255,
        "velocity": vh >> 4, "heading": vh & 15,
        "tackling": tc >> 4, "control": tc & 15,
        "speed": sf >> 4, "finishing": sf & 15,
        "price": p["price"] & 255,
        "goal_stats": [g & 255 for g in p["goal_stats"]],
        "form": p["some_flag"] & 255,
    }
    if out["looks"]:
        counts["players with a look (bald, shaved, white hair)"] += 1
    else:
        del out["looks"]
    if p.get("born"):               # (a B team's player: his year of birth, the call-ups' under-23 rule)
        out["born"] = int(p["born"])
        counts["players with a year of birth (B teams)"] += 1
    return out


def shirt_numbers(players):
    """Numbers outside 1..99 (the game draws 1..99: shirt_numbers.c) take the free ones, in order
    (as the Mod's mkseason renumbers them)."""
    used = {p["shirt_number"] for p in players if 1 <= p["shirt_number"] <= 99}
    free = [n for n in range(1, 100) if n not in used]
    for p in players:
        if not 1 <= p["shirt_number"] <= 99:
            p["shirt_number"] = free.pop(0)
            counts["shirt number outside 1..99 -> a free one"] += 1


def team(entry, country, ordinal, global_number, league, home_nation):
    t, x = entry["team"], entry.get("x_swos9697", {})
    kits = [k & 255 for k in t["kit_colors"]]
    if PURPLE in kits:
        counts["purple kits"] += 1
    players = [player(p, home_nation) for p in entry["players"]]
    shirt_numbers(players)
    # The Mod's extra squad players (x_swos9697 "extra_players", its long benches' 17..30): kept
    # apart, numbered after the 16 (whose numbers stay as they were), ids from 16 on.
    extras = [player(p, home_nation) for p in x.get("extra_players") or []]
    if extras:
        counts["extra squad players kept apart (extra_players)"] += len(extras)
        shirt_numbers(players + extras)
    club = x.get("club_id") or "club:%d.%d" % (country, ordinal)
    tid = str(uuid.uuid5(NAMESPACE, "%s/team/%s" % (TAG, club)))
    for group, first in ((players, 0), (extras, 16)):
        for i, p in enumerate(group):
            p_out = {"uuid": str(uuid.uuid5(NAMESPACE, "%s/team/%s/player/%d" % (TAG, club, first + i)))}
            p_out.update(p)
            group[i] = p_out
    names = ("shirt_type", "stripes_color", "basic_color", "shorts_color", "socks_color")
    head = {
        "country_number": country, "team_ordinal": ordinal,
        "global_team_number": global_number, "team_controls": t["team_controls"] & 255,
        "team_name": t["team_name"], "writes_zero_here": t["writes_zero_here"] & 255,
        "and_with_0xfe": t["and_with_0xfe"] & 255, "tactics": t["tactics"] & 255,
        "league": league,
    }
    for i, n in enumerate(names):
        head["primary_" + n] = kits[i]
    for i, n in enumerate(names):
        head["secondary_" + n] = kits[5 + i]
    head["coach_name"] = t["coach_name"]
    head["player_values_dirty"] = t["some_flag"] & 255
    head["player_numbers"] = [n & 255 for n in t["player_numbers"]]
    out = {"uuid": tid, "checksum": checksum(players), "team": head, "players": players}
    if extras:
        out["extra_players"] = extras       # (not in the checksum: what a match plays is the 16)
    return out


SERIE_C_GROUPS = 3          # Serie C: three groups side by side under Serie B


def mod_division(e):
    div = e.get("x_swos9697", {}).get("division")    # a string in the Mod's data ("0")
    return int(div) if div not in (None, "") else None


# A country over two team files (include/world.h): the Mod's second file of it (Davide's v4,
# 2026-10-31: the real Serie D's 162 clubs make Italy 262, a file holds 256) -- its number, its
# file's name of ours. Its clubs are the country's slots 256.. (in a team word: the file, and
# their ordinal in it).
SECOND_FILES = {"ITA": (197, "ITALY_2")}
WORLD_SLOTS = 512           # (include/world.h)


def slot_team(country, slot, code="ITA"):
    """A slot's (file, ordinal)."""
    return (country, slot) if slot < 256 else (SECOND_FILES[code][0], slot - 256)


def italy():
    """Italy whole, 262 clubs (the country's range of global numbers grows to them:
    world_data.c, resize_country), in the Mod's divisions, the league's fourteen: Serie A 0,
    Serie B 1, Serie C's groups 2..4, Serie D's 5..13. Its first file's 256 in their divisions'
    order, then the Mod's second file's clubs (ITA_2.json, its Serie D clubs the first could not
    hold), slots 256.. ."""
    base = json.load(open(os.path.join(BASE, "teams", "ITALY.json"), encoding="utf-8"))
    mod = json.load(open(os.path.join(MOD, "teams", "ITA.json"), encoding="utf-8"))
    path2 = os.path.join(MOD, "teams", "ITA_2.json")
    mod2 = json.load(open(path2, encoding="utf-8"))["teams"] if os.path.exists(path2) else []
    slots = base["teams"]
    country = slots[0]["team"]["country_number"]
    home = collections.Counter(p["nationality"] for t in slots for p in t["players"]).most_common(1)[0][0]
    by_div = collections.defaultdict(list)
    for e in mod["teams"]:
        by_div[mod_division(e)].append(e)
    sizes = [len(by_div[d]) for d in range(2 + SERIE_C_GROUPS)]
    if sizes != [20] * (2 + SERIE_C_GROUPS) or None in by_div:
        sys.exit("Italy: expected Serie A, B and C's groups of 20 and every club in a division,"
                 " got %s" % sizes)
    picked = [(e, d) for d in sorted(by_div) for e in by_div[d]]
    if len(picked) != 256 and mod2:
        sys.exit("Italy: a second file with %d clubs in the first" % len(picked))
    picked += [(e, e["team"]["league"] & 255) for e in mod2]      # (its "division" is "D group A")
    first = slots[0]["team"]["global_team_number"]   # recomputed at load (SetTeamGlobalNumbers)
    teams = [team(e, *slot_team(country, i), first + i, league, home) for i, (e, league) in enumerate(picked)]
    out = copy.copy(base)
    out["teams"], out["count"] = teams[:256], min(256, len(teams))
    second = None
    if len(teams) > 256:
        number = SECOND_FILES["ITA"][0]
        second = {"type": "team", "country": number, "count": len(teams) - 256, "teams": teams[256:]}
        counts["Italy's second file: clubs"] += len(teams) - 256
    return out, second, picked


# The world's countries onto ours (include/world.h): a Mod country by its name (as 96/97 names
# it), or new -- numbers no club country has (src/strings_data.c _countriesTable: free).
COUNTRY_ALIASES = {"NETHERLANDS": "HOLLAND", "CZECH REP.": "CZECH REPUBLIC", "FAROE IS.": "FAROE ISLANDS",
                   "EIRE": "REPUBLIC IRELAND", "N. IRELAND": "NORTHERN IRELAND", "SERBIA": "YUGOSLAVIA"}
# A 96/97 country the world calls by another name (an alias above that is not just a spelling):
# its number -> (continent byte, name, adjective, nationality, short name). The country keeps its
# number, clubs and competitions; World 2026-27 shows the Mod's name (World_InstallBaked), and 96/97
# keeps its own. Yugoslavia is Serbia in the Mod (Davide, 2026-11-04: "a bug").
RENAMED_COUNTRIES = {41: (0, "SERBIA", "SERBIAN", 37, "SRB")}
# A 96/97 nationality code whose nation changed name: today's FIFA code in the world (the Mod 4.1's
# careerworld.NAT_TODAY, Davide 05/11; 37 YUG -> SRB is the rename above). The national teams keep
# the game's names for now (the Mod's NAT_TEAM_TODAY renames them: its own copies of TEAM.080).
NAT_TODAY = {6: "CZE", 47: "MKD", 86: "COD", 101: "SWZ"}
# A new country's number is in every save that holds it: fixed here, never by order. Free:
# 99 (and, if 96/97's national teams never need them, 100-251).
NEW_COUNTRY_NUMBERS = {
    "AND": 47, "ARM": 52, "AZE": 53, "BIH": 54, "CAN": 56, "CHN": 57, "CRC": 58, "EGY": 59,
    "GEO": 61, "GIB": 63, "GUA": 68, "HON": 70, "IRN": 74, "KAZ": 86, "KOR": 87, "KOS": 88,
    "KSA": 89, "LIE": 90, "MAR": 91, "MDA": 92, "MKD": 93, "MNE": 94, "PAN": 95, "QAT": 96,
    "TUN": 97, "UAE": 98,
}


def mod_counts():
    """The Mod's countries: code, name, its team files (Davide's COUNTS.json, beside the teams)."""
    for path in (os.path.join(MOD, "teams", "COUNTS.json"),):
        if os.path.exists(path):
            return json.load(open(path, encoding="utf-8"))
    out = []                    # (no COUNTS.json: from the team files themselves)
    for f in sorted(os.listdir(os.path.join(MOD, "teams"))):
        if re.fullmatch(r"[A-Z]{3}\.json", f):
            d = json.load(open(os.path.join(MOD, "teams", f), encoding="utf-8"))
            out.append({"code": f[:3], "country": d.get("country_name"), "json": f[:3], "files": 1,
                        "clubs": len(d["teams"])})
    return out


def world_countries():
    """[{code, name, number, new, base}] -- base: our team file's name (teams/<base>.json), or
    None for a country new to the game."""
    ours = {c["name"].replace("_", " "): c for c in json.load(open(os.path.join(
        BASE, "competitions", "countries.json"), encoding="utf-8"))["countries"] if c["number"] < 80}
    out = []
    for c in sorted(mod_counts(), key=lambda c: c["code"]):
        name = COUNTRY_ALIASES.get(c["country"], c["country"])
        o = ours.get(name)
        if o:
            out.append({"code": c["code"], "name": name, "number": o["number"], "new": False,
                        "base": os.path.splitext(os.path.basename(o["team_file"]))[0], "mod": c})
        else:
            if c["code"] not in NEW_COUNTRY_NUMBERS:
                sys.exit("world countries: %s (%s) is new: give it a number (NEW_COUNTRY_NUMBERS)"
                         % (c["code"], c["country"]))
            out.append({"code": c["code"], "name": c["country"], "number": NEW_COUNTRY_NUMBERS[c["code"]],
                        "new": True, "base": None, "mod": c})
    return out


CUP_ONLY_CLUBS = False      # (a classic world's: clubs of no division that play the national cup)
NO_LEAGUE = 4               # (a club in no division: 96/97's own files mark theirs 4, Italy's 13, England's one)


def country_teams(wc):
    """A country whole (as italy(): the Mod's clubs in their divisions' order), our team file's
    form; a new country's from nothing. Returns (the file, [(entry, division)])."""
    files = [f.strip() for f in wc["mod"]["json"].split(",") if not f.strip().endswith("_POOL")]
    mod = {"teams": []}                 # ("ESP, ESP_POOL": the pool's apart; "BRA_1, BRA_2": one file of ours)
    for f in files:
        mod["teams"] += json.load(open(os.path.join(MOD, "teams", f + ".json"), encoding="utf-8"))["teams"]
    states = any(c.get("type") == "state" for c in mod_pack(wc["code"]).get("competitions", []))
    if wc["base"]:
        base = json.load(open(os.path.join(BASE, "teams", wc["base"] + ".json"), encoding="utf-8"))
        home = collections.Counter(p["nationality"] for t in base["teams"]
                                   for p in t["players"]).most_common(1)[0][0]
    else:
        base = {"type": "team", "country": wc["number"], "country_name": wc["name"], "count": 0, "teams": []}
        named = [p["nationality"] & 255 for t in mod["teams"] for p in t["players"]
                 if (p["nationality"] & 255) < NATIONS_NAMED]
        home = collections.Counter(named).most_common(1)[0][0] if named else 0xFF
    by_div = collections.defaultdict(list)
    for e in mod["teams"]:
        by_div[mod_division(e)].append(e)
    if None in by_div and not states and not CUP_ONLY_CLUBS:
        sys.exit("%s: a club in no division" % wc["code"])
    # (a club of no division: a state championship's only (Brazil's), after the league's clubs)
    picked = [(e, d) for d in sorted(k for k in by_div if k is not None) for e in by_div[d]]
    picked += [(e, None) for e in by_div.get(None, [])]
    if len(picked) > 256:
        sys.exit("%s: %d clubs, a file holds 256" % (wc["code"], len(picked)))
    teams = [team(e, wc["number"], i, i, NO_LEAGUE if league is None else league, home)
             for i, (e, league) in enumerate(picked)]
    out = copy.copy(base)
    out["country"], out["teams"], out["count"] = wc["number"], teams, len(teams)
    return out, picked


def area_byte(x):
    """A level's area as the Mod's tools/mkseason.py area_byte writes it (MIT, Davide Lorigliola;
    4.0.5): low nibble the 1st choice (A = 0), high nibble the 2nd + 1 (F none, E any group: a
    second team; + 8 never another group, 'C,B!') -- 'C' -> F2h, 'C,B' -> 22h, 'C,B!' -> A2h,
    'A,*' -> E0h (src/league_groups.c reads it)."""
    first, _, second = x.partition(",")
    ban = second.endswith("!")
    second = second.rstrip("!")
    return "ABCDEFGHI".index(first) | (0xE0 if second == "*" else
                                       ("ABCDEFGHI".index(second) + 1 | 8 * ban) << 4 if second else 0xF0)


def area_list(a, n, own=None):
    """A club's area bytes at the n levels of groups, from its 'area' ("X/Y" a level each, one for
    every level, or none: own -- its own group's index, as the Mod's Pack.parallel -- else none)."""
    if "/" in a:
        return [area_byte(x) for x in a.split("/")][:n]
    if a:
        return [area_byte(a)] * n
    return [None if own is None else own] * n


def area_codes(entry):
    """A pool identity's area bytes at the levels of groups (the Mod's ripool IDA_TAB), None: none."""
    return (area_list(entry.get("x_swos9697", {}).get("area") or "", 2) + [None, None])[:2]


def country_pool(code, name, country, home):
    """A league's off-file pool below its lowest division (the Mod's <CODE>_POOL.json, the
    pack's league 'reserve': Italy's Eccellenza; Spain's, Germany's, the Netherlands' and
    Portugal's, which only a B team forced out of the lowest division goes down to): its
    clubs in our format, in the pack's first order (the queue a relegated slot takes from:
    the file's own order), each one's areas -- the group a slot that takes it plays in
    (src/team_pool.c). The pool's file number is the Mod's (pool_file). None: no pool."""
    path = os.path.join(MOD, "teams", code + "_POOL.json")
    lg = pack_league(mod_pack(code))
    if not (lg.get("reserve") or {}).get("off_file") or not os.path.exists(path):
        return None, None
    mod = json.load(open(path, encoding="utf-8"))
    file = mod["x_swos9697"]["pool_file"]
    order = lg["reserve"]["first"]
    if len(order) != len(mod["teams"]):
        sys.exit("%s's pool: %d clubs, the pack's first order %d" % (code, len(mod["teams"]), len(order)))
    teams = [team(e, file, i, 0, 0, home) for i, e in enumerate(mod["teams"])]
    out = {"type": "team", "country": file, "count": len(teams), "teams": teams}
    counts["pool clubs"] += len(teams)
    return out, {"name": name, "country": country, "file": file, "json": name.upper() + "_POOL.json",
                 "count": len(teams), "areas": [area_codes(e) for e in mod["teams"]],
                 "ids": [e.get("x_swos9697", {}).get("club_id") for e in mod["teams"]]}


def home_nation(teams):
    return collections.Counter(p["nationality"] for t in teams["teams"] for p in t["players"]).most_common(1)[0][0]


def mod_league():
    pack = json.load(open(os.path.join(MOD, "packs", "ita", "pack.json"), encoding="utf-8"))
    return next(c for c in pack["competitions"] if c["key"] == "league")


def italian_league():
    """96/97's record, as 2026-27's pyramid: Serie A 20 (3 down), Serie B 20 (3 up, 3 down),
    Serie C's three groups of 20 (each champion up, 3 down) and Serie D's nine groups of 17
    or 18 (each champion up; none down, while no pool below takes them). The Mod's play-offs
    and play-outs (Serie B's third up, Serie C's and D's) are not played yet."""
    leagues = json.load(open(os.path.join(BASE, "competitions", "leagues.json"), encoding="utf-8"))
    rec = copy.deepcopy(next(l for l in leagues["leagues"] if l["id"] == "_italianLeague"))
    a, b = rec["divisions"]
    a.update(teams=20, relegated=3)
    b.update(teams=20, promoted=3, relegated=3)
    mod = mod_league()["divisions"]
    for d in mod[2:2 + SERIE_C_GROUPS]:
        rec["divisions"].append(dict(b, teams=d["teams"], promoted=1, relegated=3))
    for d in mod[2 + SERIE_C_GROUPS:]:
        rec["divisions"].append(dict(b, teams=d["teams"], promoted=1, relegated=0))
    for d in mod[2:]:
        # Display text: no string symbol has it (world_data_c bakes one).
        rec["name"] += [d["names"]["*"][0]] * 2
    rec["divisions_count"] = len(rec["divisions"])
    return {"type": leagues.get("type", "leagues"), "count": 1, "leagues": [rec]}


def italian_groups(picked, country, league):
    """The league's levels and each club's group at the levels of groups by its area (the
    Mod's "X/Y": X its Serie C group, Y its Serie D one)."""
    rec = league["leagues"][0]
    sizes = [d["teams"] for d in rec["divisions"]]
    levels, first = [], 0
    for n in (1, 1, SERIE_C_GROUPS, len(sizes) - 2 - SERIE_C_GROUPS):
        name = None
        if n > 1:       # the groups' names without the group: "SERIE D GIRONE A" -> "SERIE D"
            names = [rec["name"][2 * d] for d in range(first, first + n)]
            name = re.sub(r"\s*\bGIRONE\s*$", "", os.path.commonprefix(names)).strip()
        levels.append((first, n, sizes[first:first + n], name))
        first += n
    own = {first + g: g for first, n, _, _ in levels if n > 1 for g in range(n)}
    clubs = []
    for ordinal, (e, division) in enumerate(picked):
        a = e.get("x_swos9697", {}).get("area") or ""
        if not a:
            counts["club without an area at a level of groups"] += 1
        clubs.append((ordinal, division, area_list(a, 2, own.get(division))))
    return {"name": "Italy", "country": country, "levels": levels, "clubs": clubs}


def country_groups(wc, pk, picked, rec):
    """A league's levels (as italian_groups, any country: its pack's 'parallel' levels of
    groups side by side) and each club's group at the levels of groups by its area (the Mod's
    "X/Y", or one letter for every level: El Salvador's). None: no level of groups."""
    lg = pack_league(pk)
    par = lg.get("parallel")
    par = par if isinstance(par, list) else [par] if par else []
    if not par:
        return None
    sizes = [d["teams"] for d in rec["divisions"]]
    groups_at = {q["first"]: q["count"] for q in par}
    levels, first = [], 0
    while first < len(sizes):
        n = groups_at.get(first, 1)
        name = None
        if n > 1:       # the groups' names without their own part: "SEGUNDA DIVISION OCCIDENTE" -> "SEGUNDA DIVISION"
            names = [rec["name"][2 * d] for d in range(first, first + n)]
            name = re.sub(r"\s*\b(GIRONE|GROUP)\s*$", "", os.path.commonprefix(names)).strip()
            name = re.sub(r"\s+\S*$", "", name) if not names[0].startswith(name + " ") else name
        levels.append((first, n, sizes[first:first + n], name))
        first += n
    nlv = sum(1 for _, n, _, _ in levels if n > 1)
    own = {first + g: g for first, n, _, _ in levels if n > 1 for g in range(n)}
    clubs = []
    for ordinal, (e, division) in enumerate(picked):
        areas = area_list(e.get("x_swos9697", {}).get("area") or "", nlv, own.get(division))
        clubs.append((ordinal, division, (areas + [None, None])[:2]))
    return {"name": wc["name"].title().replace(" ", ""), "country": wc["number"], "levels": levels, "clubs": clubs}


# The Mod's knockout play-offs (pack.json 'ko_playoffs'), compiled as tools/gplay.py's
# compile_spec compiles them -- ported, the same bytes (league_playoffs_check.sh compares
# them for every pack), so src/league_playoffs.c walks them as gplay.c does. Every kind is
# compiled: the season end moves clubs by promotion, play-out and promedio; the others it
# walks past (a placement is the career club's contest; title, europe, stage_title need the
# splits and stages still to come).
KINDS = {"promotion": 1, "europe": 2, "placement": 3, "playout": 4, "title": 5, "continental": 6,
         "promedio": 7, "stage_title": 8}
HOSTS = {"listed": 0, "better": 1, "drawn": 2, "neutral": 3}
LEVELS = {"better": 0, "et_pens": 1, "et_better": 2, "pens": 3, "away_pens": 4, "away_better": 5}
RESERVE = 0xFE
SKIP_SAME = 0x80            # (host byte bit 7: a tie of one club with itself is not played)
BEST_LOSER = 0x3F           # (member 'BL': the best placed loser of the previous round)


def compile_spec(pos, ndiv, clubs=None):
    """pack.json 'ko_playoffs' -> the bytes gplay.c walks, ended by a 0 (the Mod's
    tools/gplay.py compile_spec, MIT, Davide Lorigliola: its bytes only, not its tables of
    names, stages and round names). clubs: {key: (file, ordinal, division)} -- an entrant
    {"club": key} is that club, as the Mod's mkseason.gplay resolves it: its bytes (8, division,
    file, ordinal), the Mod's exactly. (The game's team words are its own: the library makes
    one from the two bytes, sr_league.team_file_high -- the rules library's PR #10.)"""
    out = bytearray()
    for po in pos:
        key = po.get("key", "?")
        kind = KINDS.get(po.get("kind"))
        if not kind:
            sys.exit("%s: kind %s" % (key, po.get("kind")))
        if kind == 7:                           # (Argentina: matches this season, loser_div)
            m, ld = po.get("matches"), po.get("loser_div")
            if not (isinstance(m, int) and 1 <= m < 256 and isinstance(ld, int) and 0 < ld < ndiv):
                sys.exit("%s: promedio needs matches 1..255 and loser_div 1..%d" % (key, ndiv - 1))
            out += bytes((7, 0, 0, m, ld, 0))
            continue
        ents = []
        for e in po["entrants"]:
            if isinstance(e, dict) and "club" in e and clubs and e["club"] in clubs:
                f, o, dv = clubs[e["club"]]
                e = {"club_team": f | o << 8, "div": dv}
            if isinstance(e, list) and len(e) == 2:
                d, p = e
                if not (0 <= d < ndiv and p >= 1):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((0, d, p, 0))
            elif isinstance(e, dict) and e.get("best_without_europe"):
                ents.append((1, e["div"], 0, 0))
            elif isinstance(e, dict) and "stage_place" in e:
                d, st, a_ = e.get("div", 0), e["stage_place"], e.get("place", 1)
                if not (0 <= d < ndiv and (0 <= st < 2 or 4 <= st < 8) and a_ >= 1):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((3, d, a_, st))
            elif isinstance(e, dict) and "split_seed" in e:
                d, st, k = e.get("div", 0), e.get("stage", 0), e["split_seed"]
                if not (0 <= d < ndiv and 0 <= st < 2 and 1 <= k <= 4):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((6, d, k, st))
            elif isinstance(e, dict) and "title_seed" in e:
                d, k, r_ = e.get("div", 0), e["title_seed"], {"uru": 1, "per": 2}.get(e.get("rule"))
                if not (0 <= d < ndiv and 1 <= k <= 4 and r_):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((7, d, k, r_))
            elif isinstance(e, dict) and "club_team" in e:    # (4.0.5 NZ: a given club, by its team word)
                d, g = e.get("div", 0), e["club_team"]
                if not (0 <= d < ndiv and 0 <= g < 0x10000):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((8, d, g & 0xFF, g >> 8))
            elif isinstance(e, dict) and e.get("loser_of_previous"):
                ents.append((4, 0, 0, 0))
            elif isinstance(e, dict) and "stage_title" in e:
                c, d = e["stage_title"], e.get("div", 0)
                if not (c in (1, 2, 3, 4) and 0 <= d < ndiv):
                    sys.exit("%s: entrant %s" % (key, e))
                ents.append((5, d, c, 0))
            elif isinstance(e, dict) and e.get("league_cup_winner"):
                a_, b_ = e.get("if_places", [0, 0])
                ents.append((2, 0, a_, b_))
            else:
                sys.exit("%s: entrant %s" % (key, e))
        if not 2 <= len(ents) <= 63:
            sys.exit("%s: 2..63 entrants" % key)
        rounds, nt, npl, nrd = bytearray(), 0, 0, 0

        def code(m):
            if m == "BL":
                if not nt:
                    sys.exit("%s: BL needs an earlier knockout round" % key)
                return BEST_LOSER
            if isinstance(m, int):
                if not 0 <= m < len(ents):
                    sys.exit("%s: member %s" % (key, m))
                return m
            mm = re.fullmatch(r"([WLP])(\d+)", str(m))
            if not mm or int(mm.group(2)) >= (npl if mm.group(1) == "P" else nt):
                sys.exit("%s: member %s" % (key, m))
            return {"W": 0x80, "L": 0xC0, "P": 0x40}[mm.group(1)] | int(mm.group(2))

        for rd in po["rounds"]:
            for c in list(rd.get("clubs") or []):     # ({'best_of': [P..]}: a ranking round first)
                if isinstance(c, dict) and "best_of" in c:
                    bo = c["best_of"]
                    if not (2 <= len(bo) <= 24 and all(re.fullmatch(r"P\d+", str(m)) for m in bo)):
                        sys.exit("%s: best_of: 2..24 earlier placings" % key)
                    rounds += bytes((len(bo), 0x80, HOSTS["neutral"], 0, 0, 0)) + bytes(code(m) for m in bo)
                    rounds += bytes(len(bo))
                    rd = dict(rd, clubs=["P%d" % npl if x is c else x for x in rd["clubs"]])
                    npl += len(bo)
                    nrd += 1
            nrd += 1
            if "group" in rd:                           # (a round robin)
                g, mem = rd["group"], rd["members"]
                meet, bonus = g.get("rounds", 2), g.get("bonus", [0] * len(mem))
                if not (2 <= len(mem) <= 24 and meet in (1, 2, 3, 4) and len(bonus) == len(mem)
                        and all(0 <= x < 256 for x in bonus) and g.get("host", "listed") in ("listed", "neutral")):
                    sys.exit("%s: a group of 2..24 members" % key)
                rounds += bytes((len(mem), 0x80 | meet, HOSTS[g.get("host", "listed")], 0, 0, 0))
                rounds += bytes(code(m) for m in mem) + bytes(bonus)
                npl += len(mem)
                continue
            tl = list(rd.get("ties") or [])             # (a best_worst / draw block first, then listed ties)
            blk = rd if rd.get("pairing") else (tl.pop(0) if tl and isinstance(tl[0], dict) else None)
            if blk is not None and (blk.get("pairing") not in ("best_worst", "draw") or len(blk["clubs"]) % 2):
                sys.exit("%s: pairing best_worst / draw with an even number of clubs" % key)
            if any(isinstance(t, dict) for t in tl):
                sys.exit("%s: a best_worst block only as the first tie" % key)
            bm = list(blk["clubs"]) if blk is not None else []
            mem = bm + [m for t in tl for m in t]
            ties = len(mem) // 2
            pairing = len(bm) | (0x80 if blk is not None and blk.get("pairing") == "draw" else 0)
            codes = [code(m) for m in mem]
            legs = rd.get("legs", 1)
            if rd.get("series"):
                if rd["series"] != 3 or legs != 1:
                    sys.exit('%s: "series": 3 (single matches)' % key)
                legs = 3
            if legs not in (1, 2, 3) or rd.get("host", "listed") not in HOSTS or rd.get("level", "et_pens") not in LEVELS:
                sys.exit("%s: legs, host, level" % key)
            gap = rd.get("gap", 0)
            host = HOSTS[rd.get("host", "listed")] | (SKIP_SAME if rd.get("skip_if_same") else 0)
            rounds += bytes((ties, legs, host, LEVELS[rd.get("level", "et_pens")], pairing, gap))
            rounds += bytes(codes)
            nt += ties
        if nt > 63 or npl > 64:
            sys.exit("%s: at most 63 ties, 64 group placings" % key)
        win = po.get("winners", 1)
        if not 1 <= win <= 7:
            sys.exit("%s: winners 1..7 (flags bits 4-6; bit 7 skip_second)" % key)
        wd, ld = po.get("winner_div", 0), po.get("loser_div", 0)
        ld = RESERVE if ld == "reserve" else ld
        if kind == 8:                               # (stage_title: the stage | its division << 2)
            wd, ld = po.get("stage"), 0
            sdv = {e.get("div", 0) for e in po.get("entrants", []) if isinstance(e, dict)}
            wd |= (sdv.pop() if sdv else 0) << 2
        flags = ((1 if po.get("skip_qualified") else 0) | (2 if po.get("host_by_record") else 0)
                 | ((win if win > 1 else 0) << 4) | (8 if po.get("draw_pot") else 0)
                 | (4 if po.get("supercup") else 0) | (0x80 if po.get("skip_second") else 0))
        # (4.0.5: 'supercup' is not played at the season end -- Mexico's Campeon de Campeones, the
        #  next season's supercup; 'skip_second': New Zealand's placings skip B teams)
        out += bytes((kind, len(ents), nrd, wd, ld, flags))
        out += b"".join(bytes(e) for e in ents) + rounds
    return bytes(out + b"\0")


def compile_playoff(po, ndiv):
    """One play-off's bytes (compile_spec of one, without the end)."""
    return compile_spec([po], ndiv)[:-1]


SECOND_RULES = {             # the Mod's mkseason.SECOND_RULES: the top level a B team may reach
    "ita": (1, 1),          # (0xFF: any, the first team's always a bound), play-offs allowed
    "esp": (0xFF, 0), "ger": (2, 0), "ned": (1, 0), "por": (0xFF, 0),
    "nzl": (0xFF, 0),       # (4.0.5: the A-League reserves -- first teams in Australia)
}


def italian_playoffs(country, league, picked=None):
    """Italy's play-off rules: the Mod's counts per division, its Italian rules (dplay.c:
    Serie B's play-off and play-out, Serie C's play-off) and the pack's knockouts played
    at the season end (its groups' play-outs; Serie D's go to the pool below, not yet)."""
    mod = mod_league()
    ndiv = len(mod["divisions"])
    spec = compile_spec(mod.get("ko_playoffs", []), ndiv)
    counts["play-offs compiled"] += len(mod.get("ko_playoffs", []))
    seconds, top, flags = [], 0xFF, 0
    rules = (mod.get("second_teams") or {}).get("rules")
    if rules in SECOND_RULES and picked:
        top, po = SECOND_RULES[rules]
        flags = po | (2 if (mod.get("reserve") or {}).get("off_file") else 0)
        ordinal = {e.get("x_swos9697", {}).get("club_id"): o for o, (e, _) in enumerate(picked)}
        for o, (e, _) in enumerate(picked):
            first = e.get("x_swos9697", {}).get("second_of")
            if first:
                seconds.append((o, ordinal.get(first, 0xFF)))
        counts["B teams"] += len(seconds)
    return {"name": "Italy", "country": country, "divisions": ndiv,
            "seconds": seconds, "secondTop": top, "secondFlags": flags,
            "promoted": [d["promoted"] for d in mod["divisions"]],
            "relegated": [d["relegated"] for d in mod["divisions"]],
            "italy": mod.get("playoffs") == "ita", "serieB": 1, "groupFirst": 2,
            "groups": SERIE_C_GROUPS, "spec": spec, "names": playoff_names(mod.get("ko_playoffs", [])),
            "records": playoff_records(mod.get("ko_playoffs", [])),
            "combined": stage_combined(mod.get("ko_playoffs", [])),
            "winners": winners_lines(json.load(open(os.path.join(MOD, "packs", "ita", "pack.json"),
                                                    encoding="utf-8")), mod)}


CUP_ROUND = {"two_legs": 0x94, "two_legs_pens": 0x84, "single": 0x14, "single_et": 0x54}
# (the Mod's mkseason.ROUND, the bytes its DOS build plays: legs 7-6 -- 2 two legs, 1 a
#  single match at a ground, 0 a single match --, extra time 5-4, penalties 3-2)
LEAGUE_CUP_ID = 163         # a free competition id (include/comp_identity.h: 162..255)


def bracket_order(rows, rounds):
    """A cup's real draw (ties.csv: round, home, away; a bye has no away) as the engine plays
    a fixed bracket: from the final down, each tie the winners of the earlier round's two
    ties holding its clubs, its home club's first -- so tie k of each later round is the
    winners of ties 2k and 2k + 1 of the one before. Round 1's real ties are played first
    (the engine plays a round's first ties, the byes wait after them): `order1` gives each of
    round 1's ties, as played, its place in the bracket (world_cups.c puts the winners there
    after round 1). Returns (round 1's ties as played, the flips -- none: every later tie
    with its home club first --, the rounds the draw covers, order1)."""
    by_round = collections.defaultdict(list)
    for r in rows:
        by_round[int(r["round"])].append((r["home"], r["away"] or None))
    last = max(by_round)
    if len(by_round[last]) != 1 or sorted(by_round) != list(range(1, last + 1)):
        sys.exit("a cup's draw: rounds 1..%d, one tie in the last (%s)" % (last, sorted(by_round)))

    def holds(r, club):
        for i, t in enumerate(by_round[r]):
            if club in t:
                return i
        sys.exit("a cup's draw: %s not in round %d" % (club, r))

    def lay(r, i):
        if r == 1:
            return [i]
        h, a = by_round[r][i]
        return lay(r - 1, holds(r - 1, h)) + lay(r - 1, holds(r - 1, a))

    order = lay(last, 0)
    if sorted(order) != list(range(len(by_round[1]))):
        sys.exit("a cup's draw: round 1's ties do not make one bracket")
    real = [i for i in order if by_round[1][i][1]]
    played = real + [i for i in order if not by_round[1][i][1]]
    order1 = [order.index(i) for i in played]
    return [by_round[1][i] for i in played], [0] * (last - 1), last, order1


def italian_cups(picked, country):
    """Italy's cups as the Mod's pack has them (packs/ita: pack.json's cup and league_cup,
    ties.csv): the Coppa Italia from its round of 16, the Coppa Italia Serie C from its
    first round (one tie, the others' byes), each club list in the order of the real
    bracket. Returns their records and the world's table of them (src/world_cups.c)."""
    pack = json.load(open(os.path.join(MOD, "packs", "ita", "pack.json"), encoding="utf-8"))
    names = {r["key"]: r["name"] for r in csv.DictReader(open(os.path.join(MOD, "packs", "ita", "clubs.csv"),
                                                              encoding="utf-8"))}
    ordinal = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}
    division = {o: d for o, (_, d) in enumerate(picked)}
    rows = list(csv.DictReader(open(os.path.join(MOD, "packs", "ita", "ties.csv"), encoding="utf-8")))
    cups = json.load(open(os.path.join(BASE, "competitions", "cups.json"), encoding="utf-8"))
    base = next(c for c in cups["competitions"] if c["id"] == "_italianCup")
    out = []
    for key, slot in (("cup", 1), ("league_cup", 2)):
        spec = next(c for c in pack["competitions"] if c["key"] == key)
        ties, flips, rounds, order1 = bracket_order([r for r in rows if r["competition"] == key], len(spec["rounds"]))
        if rounds != len(spec["rounds"]):
            sys.exit("%s: %d rounds in the draw, %d in the pack" % (key, rounds, len(spec["rounds"])))
        entrants = [c for t in ties for c in t if c]
        size = 1 << (len(ties) * 2 - 1).bit_length()
        if size > 32 or len(entrants) != len(set(entrants)):
            sys.exit("%s: %d clubs in a bracket of %d" % (key, len(entrants), size))
        rec = copy.deepcopy(base)
        rec["comp"].update(team_list_offset=21, seed_reorder_flag=1)   # (the clubs as listed)
        if slot == 2:
            rec["id"] = "_italianLeagueCup"
            rec["comp"].update(comp_id=LEAGUE_CUP_ID - 256, end_month=16)  # (as England's: before the league's end)
            rec["name"] = spec["names"]["*"]
        rec.update(teams=size, away_goals_mode=0,
                   round_rule_flags=[{"legs": b >> 6, "extra_time": b >> 4 & 3, "penalties": b >> 2 & 3}
                                     for b in [CUP_ROUND[x] for x in spec["rounds"]] + [0] * (6 - rounds)],
                   team_seed_list=[dict(zip(("country", "ordinal"), slot_team(country, ordinal[names[c]])))
                                   for c in entrants])
        real = sum(1 for t in ties if t[1])
        # From the second season (the Mod's 4.0.1, tools/cupsf.py): per division of the
        # real list, its clubs and how many of them wait for round 2
        byes = {c for t in ties if not t[1] for c in t if c}
        quota = collections.OrderedDict()
        for c in entrants:
            d = division[ordinal[names[c]]]
            q = quota.setdefault(255 if d is None else d, [0, 0])   # (255: a classic world's cup-only clubs)
            q[0] += 1
            q[1] += c in byes
        out.append({"slot": slot, "record": rec, "n": len(entrants), "ties": real,
                    "europe": 0, "flips": flips, "order1": order1, "numbered": 0, "first_round": 1,
                    "quota": [(d, n, b) for d, (n, b) in sorted(quota.items())]})
        counts["%s: clubs (byes)" % key] += len(entrants)
        counts["%s: first round byes" % key] += len(ties) - real
    return out


# ---- Any country (phase 8: the whole world) ---------------------------------------------

# A cup a country has in the world and not in 96/97: its competition id, fixed (in saves:
# never by order). Free: 162..255 but the ones taken (include/comp_identity.h).
NEW_COMP_IDS = {
    ("BOL", "cup"): 164, ("CHI", "cup"): 165, ("CHI", "league_cup"): 166, ("GHA", "cup"): 167,
    ("IND", "cup"): 168, ("RSA", "league_cup"): 169, ("SUR", "cup"): 170, ("VEN", "cup"): 171,
    ("NZL", "cup"): 172, ("POR", "league_cup"): 173,
    # (the countries new to the game)
    ("AND", "cup"): 203, ("ARM", "cup"): 204, ("AZE", "cup"): 205, ("BIH", "cup"): 206, ("CAN", "cup"): 207,
    ("CHN", "cup"): 208, ("CRC", "cup"): 209, ("EGY", "cup"): 210, ("EGY", "league_cup"): 211,
    ("GEO", "cup"): 212, ("GIB", "cup"): 213, ("IRN", "cup"): 214, ("KAZ", "cup"): 215, ("KOR", "cup"): 216,
    ("KOS", "cup"): 217, ("KSA", "cup"): 218, ("LIE", "cup"): 219, ("MAR", "cup"): 220, ("MDA", "cup"): 221,
    ("MKD", "cup"): 222, ("MNE", "cup"): 223, ("QAT", "cup"): 224, ("QAT", "league_cup"): 225,
    ("TUN", "cup"): 226, ("UAE", "cup"): 227, ("UAE", "league_cup"): 228,
    # (the split countries')
    ("ECU", "cup"): 229, ("FIN", "league_cup"): 230, ("ISL", "league_cup"): 231,
    ("NIR", "league_cup"): 232, ("WAL", "league_cup"): 233,
    # (the fixture stages' countries')
    ("COL", "cup"): 234, ("PAR", "cup"): 235, ("PER", "cup"): 236, ("SLV", "cup"): 237, ("URU", "cup"): 238,
    # (the 30-club countries'; 239..243 are comp_identity.h's)
    ("USA", "cup"): 244, ("ARG", "cup"): 245, ("BRA", "cup"): 246,
}
# (the ids a world's own contests hold: include/comp_identity.h -- none of the above may take one)
RESERVED_COMP_IDS = {200, 201, 202, 239, 240, 241, 242, 243, 247, 248, 249}
assert not RESERVED_COMP_IDS & set(NEW_COMP_IDS.values()), "NEW_COMP_IDS: an id of comp_identity.h's"
# A new country's league: an id of its own (fixed: saves hold it), its record's shape a 96/97
# country's of the same continent (its season's months), its continent's byte (the first of
# its _countriesTable name: 0 Europe, the cups' test) and region (the picker's 80..85).
NEW_LEAGUE_IDS = {
    "AND": 174, "ARM": 175, "AZE": 176, "BIH": 177, "CAN": 178, "CHN": 179, "CRC": 180, "EGY": 181,
    "GEO": 182, "GIB": 183, "GUA": 184, "HON": 185, "IRN": 186, "KAZ": 187, "KOR": 188, "KOS": 189,
    "KSA": 190, "LIE": 191, "MAR": 192, "MDA": 193, "MKD": 194, "MNE": 195, "PAN": 196, "QAT": 197,
    "TUN": 198, "UAE": 199,
}
assert not RESERVED_COMP_IDS & set(NEW_LEAGUE_IDS.values()), "NEW_LEAGUE_IDS: an id of comp_identity.h's"
CONTINENTS = {          # pack 'continent': (name byte, region, the 96/97 league its record is shaped on)
    "europe": (0, 80, "_albanianLeague"), "north_america": (1, 83, "_mexicanLeague"),
    "south_america": (2, 82, "_bolivianLeague"), "asia": (3, 84, "_japaneseLeague"),
    "oceania": (4, 85, "_newZealandLeague"), "africa": (5, 81, "_ghanaLeague"),
}
REGION_TABLES = {80: "_europeTable", 81: "_africaTable", 82: "_southAmericaTable",
                 83: "_northAmericaTable", 84: "_asiaTable", 85: "_oceaniaTable"}


def file_name(name):
    """A new country's team file name (teams/<it>.json): its name in capitals and _."""
    return re.sub(r"[^A-Z0-9]+", "_", name.upper()).strip("_")


def our_lists():
    """96/97's continent lists (the picker's: competition_data.c's QualifyingGroups) and its
    season end's countries (_careerCompetitionIdRemapTable), from the source."""
    src = open(os.path.join(REPO, "src", "competition_data.c"), encoding="utf-8").read()
    regions = {}
    for region, sym in REGION_TABLES.items():
        m = re.search(r"QualifyingGroup %s = \{.*?\},\s*\{([^}]*)\}" % sym, src, re.S)
        regions[region] = [int(x) for x in m.group(1).replace(" ", "").split(",") if x and int(x) != 255]
    m = re.search(r"_careerCompetitionIdRemapTable\[\d+\] = \{([^}]*)\}", src, re.S)
    season = [int(x) for x in m.group(1).split(",") if x.strip() and int(x) != 255]
    return regions, season


def world_lists(news):
    """The world's continent lists: 96/97's with each new country put in by its name (the
    lists are in name order), and its season end's countries: 96/97's, the new ones after
    (the old ones' order, and so their seasons, as they were)."""
    regions, season = our_lists()
    names = {c["number"]: c["name"].replace("_", " ") for c in json.load(open(os.path.join(
        BASE, "competitions", "countries.json"), encoding="utf-8"))["countries"]}
    for wc in news:
        lst = regions[wc["region"]]
        at = next((i for i, n in enumerate(lst) if names.get(n, "") > wc["name"]), len(lst))
        lst.insert(at, wc["number"])
        names[wc["number"]] = wc["name"]
        season.append(wc["number"])
    for number, rename in RENAMED_COUNTRIES.items():     # (the picker's order by the world's name;
        names[number] = rename[1]                        #  the season list's stays as it was)
        for lst in regions.values():
            if number in lst:
                lst.remove(number)
                at = next((i for i, n in enumerate(lst) if names.get(n, "") > rename[1]), len(lst))
                lst.insert(at, number)
    return regions, season



# Our corrections of a pack's knockout play-offs, where the Mod's format is not the real one: per
# world, (pack, kind) -> the play-off's entrants and rounds (its other members kept). Austria 2026-27
# (Playa, 2026-12-09, from Liquipedia): the qualification round's winner (7th) v the championship
# round's 5th, one match at the 5th's; the winner v the 4th, two legs -- the Mod had 7th v 8th,
# the winner v the 5th. The table's colours: world_zones.py ZONE_FIXES.
PLAYOFF_FIXES = {
    "2627": {
        ("aut", "europe"): {"entrants": [[0, 4], [0, 5], [0, 7]],     # (by place: a taken place passes down)
                            "rounds": [{"ties": [[1, 2]], "legs": 1, "level": "et_pens"},
                                       {"ties": [["W0", 0]], "legs": 2, "level": "et_pens"}]},
    },
}


def mod_pack(code):
    pk = json.load(open(os.path.join(MOD, "packs", code.lower(), "pack.json"), encoding="utf-8"))
    for (pc, kind), fix in PLAYOFF_FIXES.get(TAG, {}).items():
        if pc != code.lower():
            continue
        for c in pk.get("competitions", []):
            if c.get("key") == "league":
                c["ko_playoffs"] = [dict(po, **fix) if po.get("kind") == kind else po
                                    for po in c.get("ko_playoffs") or []]
    return pk


def pack_league(pk):
    return next(c for c in pk["competitions"] if c["key"] == "league")


def text_names(names):
    """A pack's names {lang: [long, short]} -> [long, short] (the game's English)."""
    n = names.get("*") or names.get("en") or next(iter(names.values()))
    return [n[0], n[1] if len(n) > 1 else n[0]]


def our_records(kind):
    path = os.path.join(BASE, "competitions", kind + ".json")
    d = json.load(open(path, encoding="utf-8"))
    return {r["id"]: r for r in d["leagues" if kind == "leagues" else "competitions"]}


def our_country_table(number):
    for c in json.load(open(os.path.join(BASE, "competitions", "country_competitions.json"),
                            encoding="utf-8"))["countries"]:
        if c["number"] == number:
            return c
    return {}


def country_league(wc, pk, picked):
    """The country's 96/97 league record as the pack's pyramid: its divisions' clubs, the
    Mod's promotion and relegation counts (its play-offs add the rest: league_playoffs.c),
    the real names; no 96/97 play-off links (the qualifier offsets 0: the world's play-offs
    are the pack's)."""
    lg = pack_league(pk)
    if wc["new"]:
        rec = copy.deepcopy(our_records("leagues")[CONTINENTS[pk["continent"]][2]])
        rec["id"] = "_world%sLeague" % wc["code"].title()
        rec["new"] = {"country": wc["number"], "name": wc["name"], "byte": CONTINENTS[pk["continent"]][0]}
        rec["comp"].update(comp_id=NEW_LEAGUE_IDS[wc["code"]], team_number=wc["number"])
        rec["playoff_links"], rec["promotion_link_data"] = [], []
    else:
        rec = copy.deepcopy(our_records("leagues")[our_country_table(wc["number"])["leagues"][0]])
    mdivs = lg.get("divisions") or [{"teams": sum(1 for _, d in picked if d is not None), "promoted": 0, "relegated": 0,
                                    "names": lg["names"]}]
    sizes = collections.Counter(d for _, d in picked)
    template = rec["divisions"][0]
    rec["divisions"], names = [], []
    for i, d in enumerate(mdivs):
        if sizes[i] != d["teams"]:
            sys.exit("%s: division %d has %d clubs in the file, %d in the pack" % (wc["code"], i, sizes[i], d["teams"]))
        # BALANCED counts (the original's season end checks each division's moves sum to
        # zero, DIY_ValidateLeagueScratchBuffer): as many up from it as come down from the
        # one above, as Italy's; the Mod's own counts (the play-offs add the rest) are its
        # play-off rules' (country_playoffs, league_playoffs.c)
        rec["divisions"].append(dict(template, teams=d["teams"],
                                     promoted=mdivs[i - 1].get("relegated", 0) if i else 0,
                                     relegated=d.get("relegated", 0) if i + 1 < len(mdivs) else 0,
                                     promoted_po=0, relegated_po=0, qualifier_link_offset=0))
        names += text_names(d.get("names") or lg["names"])
    rec["name"] = names
    rec["comp"]["name_table_offset"] = 33               # (the league layout's: names follow)
    rec["divisions_count"] = len(rec["divisions"])
    rec["rounds"] = lg.get("games", rec["rounds"])
    rec["points_for_win"] = lg.get("win_points", rec["points_for_win"])
    return rec


def playoff_names(pos):
    """Each play-off's names, the pack's English ones (or its every-language '*'): [(long, short)],
    in the spec's order -- a played contest's name (world_playoff.c)."""
    keys = [po.get("key") for po in pos]
    out = []
    for po in pos:
        nm = po.get("names") or {}
        ln, sh = (nm.get("en") or nm.get("*") or ["PLAY-OFF", "PLAY-OFF"])[:2]
        then = keys.index(po["then_build"]) + 1 if po.get("then_build") in keys else 0
        out.append((ln.upper()[:23], sh.upper()[:15], then,    # (then: the play-off built when it ends + 1)
                    playoff_round_names(po)))
    return out


def playoff_records(pos):
    """Each play-off's season record line when the career club wins it (the Mod's gplay.py
    names_lines: the pack's 'record', else the long name) -- world_playoff.c's record lines."""
    out = []
    for po in pos:
        nm = po.get("names") or {}
        ln = (nm.get("en") or nm.get("*") or ["PLAY-OFF"])[0]
        rec = po.get("record") or {}
        out.append((rec.get("en") or rec.get("*") or ln).upper()[:31])
    return out


# The menus' small font, as the game's GetTextWidth adds it (the Mod's complist.SMALL_W):
# a season record line is at most REC_PX wide (ManagementRecordMenu's competition column).
SMALL_W = dict({c: 6 for c in 'ABCDEFGHJKLMNOPQRSTUVWXYZ023456789!"#$%&*+/<=>?@'},
               **{"I": 2, "1": 2, "'": 2, "(": 3, ")": 3, ",": 2, "-": 4, ".": 2, ":": 2, " ": 3})
REC_PX = 144


def small_px(text):
    return sum(SMALL_W.get(c, 6) for c in text.upper())


def combined_title(parts):
    """Several stage titles won in one season -> one record line (the Mod's gplay.py combined, its
    English: 'TORNEO APERTURA AND CLAUSURA' style, fitted to REC_PX): parts = [(long, short)] in
    stage order."""
    join = lambda xs: xs[0] if len(xs) == 1 else ", ".join(xs[:-1]) + " AND " + xs[-1]
    cands = []
    words = [p[0].split() for p in parts]
    k = 0
    while all(len(w) > k + 1 and w[k] == words[0][k] for w in words):
        k += 1
    if k:
        cands.append(" ".join(words[0][:k]) + " " + join([" ".join(w[k:]) for w in words]))
    shorts = [p[1] for p in parts]
    first = [x.split()[0] for x in shorts]
    cands += [join(shorts), "/".join(shorts), join(first), "/".join(first)]
    for c in cands:
        if small_px(c) <= REC_PX:
            return c
    n = max(len(x) for x in shorts)
    while n > 3:
        n -= 1
        c = "/".join(x if len(x) <= n else x[:n].rstrip() + "." for x in shorts)
        if small_px(c) <= REC_PX:
            return c
    sys.exit("combined stage titles %s: no name fits %d px" % (shorts, REC_PX))


def stage_combined(pos):
    """A league's stage titles won together: one record line per mask of stages 0..2, 8 masks a
    division 0..3 (the Mod's GPC rows: 32 entries; None where fewer than two, or a stage has no
    title); None for a league with fewer than two stage titles."""
    stages = []
    for po in pos:
        if po.get("kind") != "stage_title":
            continue
        nm = po.get("names") or {}
        ln, sh = (nm.get("en") or nm.get("*") or [po.get("key", "?").upper()] * 2)[:2]
        sdv = {e.get("div", 0) for e in po.get("entrants", []) if isinstance(e, dict)}
        stages.append((po.get("stage"), (ln.upper(), sh.upper()), sdv.pop() if sdv else 0))
    if len(stages) < 2:
        return None
    row = []
    for m in range(32):
        st = {stg: names for stg, names, dv in stages if dv == m >> 3}
        mm = m & 7
        ok = bin(mm).count("1") >= 2 and all(x in st for x in range(3) if mm & 1 << x)
        row.append(combined_title([st[x] for x in range(3) if mm & 1 << x]) if ok else None)
    return row


# A play-off's game rounds' names (the Mod's gplay.py rnames: pack 'round_names', one per game round,
# a best-of-three's games apart; else F, SF, QF, R16 from the end): _cupRoundStringTable's indices,
# 0xFF the game's own (world_playoff.c).
ROUND_NAME_KEYS = {"WC": 16, "R1G1": 17, "R1G2": 18, "R1G3": 19, "CSF": 20, "CF": 21, "CUP": 22,
                   "PRE": 15, "R16": 12, "QF": 6, "SF": 7, "F": 8}
ROUND_NAMES_MAX = 12                    # (gplay.c KG)


def playoff_round_names(po):
    names = po.get("round_names")
    if not names:
        rs = po.get("rounds") or []
        names = [] if (not rs or len(rs) > 4 or len(rs[-1].get("ties") or []) != 1 or
                       any("group" in r or r.get("legs", 1) not in (1, 2) or not r.get("ties") for r in rs)) \
            else ["R16", "QF", "SF", "F"][4 - len(rs):]
    if not isinstance(names, list) or len(names) > ROUND_NAMES_MAX or any(x not in ROUND_NAME_KEYS for x in names):
        sys.exit("%s: round_names: up to %d of %s" % (po.get("key"), ROUND_NAMES_MAX, " ".join(ROUND_NAME_KEYS)))
    return [ROUND_NAME_KEYS[x] for x in names] + [0xFF] * (ROUND_NAMES_MAX - len(names))


# The SEASON WINNERS page (the Mod's winners.py; its titles from fmtgame.win_lines): per division a
# list of (title, source), the source as the Mod writes it -- 'L' hh dd the table's 1st once it has
# played hh matches; 'S' k hh dd stage table k's 1st after hh match days; 'K' pi play-off pi's last
# tie; 'D' s pi ss stage title s (play-off pi, its stage after ss days); 'Q' r pi a title_seed
# play-off; 'T' pi tt tie tt of play-off pi; 'P' k the Italian play-offs (dplay); 'C' a state
# championship. English only, as the rest of the world's names.
WN_PX = 298                             # (the page's width: fmtgame.PX_MAX)
WN_SKIP = ("promedio", "playout", "placement")
WN_TITLES = {   # fmtgame.WN_TITLES, English: (country, play-off key) -> title; (country, None): the table's
    ("usa", "mls_po"): "MLS CUP", ("aus", "finals"): "A-LEAGUE MEN CHAMPIONS", ("can", "cpl_po"): "NORTH STAR CUP",
    ("mlt", "final_four"): "MALTESE CHAMPIONS",
    # (the Mod 4.0.5: no ("ita", "poule_scudetto") title -- the line is the Poule's own name, not
    #  'PLAYOFFS - SERIE D CHAMPIONS', which read as the Serie D groups' play-offs)
    ("usa", None): "SUPPORTERS' SHIELD", ("aus", None): "A-LEAGUE PREMIERS", ("can", None): "CPL SHIELD",
    ("per", None): "LIGA 1 - ACCUMULATED TABLE", ("gua", None): "LIGA NACIONAL - ANNUAL TABLE",
    ("slv", None): "PRIMERA DIVISION - ANNUAL TABLE", ("par", None): "DIVISION PROFESIONAL - ANNUAL TABLE",
    ("uru", None): "CAMPEONATO URUGUAYO - ANNUAL TABLE",
}
WN_SUBS = {("usa", "mls_po"): [(14, "EASTERN CONFERENCE CHAMPIONS"), (15, "WESTERN CONFERENCE CHAMPIONS")]}
WN_ITALY = ("PLAY-OFF SERIE B", "PLAY-OUT SERIE B", "PLAY-OFF SERIE C")    # (dplay.NAMES)


def text_upper(text):
    """fmtgame.ascii_up: upper case in the game's font, accents dropped."""
    import unicodedata
    return unicodedata.normalize("NFKD", text).encode("ascii", "ignore").decode().upper()


def wn_px(text):
    widths = {" ": 3, "'": 2, "(": 3, ")": 3, ",": 2, "-": 4, ".": 2, "1": 2, ":": 2, ";": 3, "I": 2}
    return sum(widths.get(c, 6) for c in text)


def wn_fit(names, tail=""):
    """fmtgame._wn_fit: the long name (+ tail), else the short one, else the last without the tail."""
    if isinstance(names, (str, list)):
        v = [names] if isinstance(names, str) else names
    else:
        v = names.get("en") or names.get("*") or next(iter(names.values()))
        v = v if isinstance(v, list) else [v]
    for t in [x + tail for x in v] + [v[-1]]:
        t = text_upper(t).replace(";", ",")
        if wn_px(t + ":") <= WN_PX:
            return t
    sys.exit("SEASON WINNERS: %s does not fit" % v)


def wn_po_divs(po):
    out = set()
    for e in po.get("entrants") or []:
        if isinstance(e, list) and len(e) == 2:
            out.add(e[0])
        elif isinstance(e, dict) and ("div" in e or "stage_place" in e or "split_seed" in e):
            out.add(e.get("div", 0))
    return out


def wn_stages(div):
    sp = div.get("split") or {}
    return sp.get("stages") or ([sp] if sp else [])


def wn_stage_start(div, po):
    days = 0
    for st in wn_stages(div):
        if po.get("build_after") and st.get("then") == po["build_after"]:
            return days if days < 0xFF else 0xFF
        days += len(st.get("fixtures") or [])
    return 0xFF


def wn_end_played(div):
    """fmtgame.end_played: the matches the table's 1st has played once the league is over."""
    n, g = div["teams"], div["games"]
    stages = wn_stages(div)
    fx = [st for st in stages if "fixtures" in st]
    if fx:
        cnt = {}
        for st in fx:
            for day in st["fixtures"]:
                for m in day:
                    for c in m[:2]:
                        cnt[c] = cnt.get(c, 0) + 1
        out = cnt.popitem()[1] if cnt and len(set(cnt.values())) == 1 else None
    elif stages:
        st = stages[-1]
        gr = (st.get("groups") or [{}])[0]
        a, b = gr.get("places", [1, 0])
        r = {"none": 0, "single": 1, "double": 2, "triple": 3, "quadruple": 4}[gr.get("rounds", "single")]
        base = max([x["after"] for x in stages if x.get("reset")] or [0])
        out = st["after"] - base + (b - a) * r if n % 2 == 0 and a == 1 and b > a else None
    else:
        out = (n - 1) * g
    return out if out is not None and 0 < out < 256 else None


def winners_lines(pk, lg, teams=0):
    """fmtgame.win_lines for every division of the league (complist._league's: a division's split,
    else the league's for the first), and a state championship's line (division 0xFE): [(division,
    title, source)]; the title None: the contest's own name."""
    cc = (pk.get("id") or "").rsplit("-", 1)[-1]
    pos = lg.get("ko_playoffs") or []
    pos = pos if isinstance(pos, list) else []
    mdivs = lg.get("divisions") or [{"teams": teams, "names": lg["names"]}]   # (teams: the league's clubs)
    par = lg.get("parallel")
    par = par[0] if isinstance(par, list) else par
    out = []
    for k, dv in enumerate(mdivs):
        div = dict(dv, games=dv.get("games", lg.get("games", 2)),
                   split=dv.get("split") or (lg.get("split") if k == 0 else None))
        lines, title_po = [], False
        for pi, po in enumerate(pos):
            divs = wn_po_divs(po)
            if po.get("kind") in WN_SKIP or po.get("supercup") or not po.get("names") or k not in divs or pi > 0xFF:
                continue
            title_po |= po.get("kind") == "title" and divs == {k}
            st = po.get("stage") if po.get("kind") == "stage_title" else None
            seed = next((e.get("rule") for e in po.get("entrants") or []
                         if isinstance(e, dict) and "title_seed" in e), None)
            src = ("D%d%02X%02X" % (st, pi, wn_stage_start(div, po)) if st is not None and 0 <= st < 3 else
                   "Q%d%02X" % ({"uru": 1, "per": 2}[seed], pi) if seed in ("uru", "per") else "K%02X" % pi)
            own = WN_TITLES.get((cc, po.get("key")))
            if own and po.get("kind") == "title":
                own = "PLAYOFFS - " + own
            lines.append((wn_fit(own or po["names"]), src))
            for tie, nm in WN_SUBS.get((cc, po.get("key")), []):
                lines.append((wn_fit(nm), "T%02X%02X" % (pi, tie)))
        if lg.get("playoffs") == "ita" and par:
            if k == par["upper"]:
                lines += [(wn_fit(WN_ITALY[0]), "P1"), (wn_fit([WN_ITALY[1]], " - RELEGATED"), "P2")]
            elif par["first"] <= k < par["first"] + par["count"]:
                lines.append((wn_fit(WN_ITALY[2]), "P3"))
        if not lines:
            continue
        tabs = [st for st in wn_stages(div) if st.get("table") is not None]
        days = sum(len(st.get("fixtures") or []) for st in wn_stages(div))
        end = wn_end_played(div)
        src = None
        if tabs and 0 < days < 256:
            src = "S%d%02X" % (2 if any(st.get("annual") for st in tabs) else tabs[-1]["table"], days)
        elif not tabs and end is not None:
            src = "L%02X" % end
        if src:
            own = WN_TITLES.get((cc, None)) if title_po or tabs else None
            lines.insert(0, (wn_fit(own) if own else wn_fit(dv["names"], " (REGULAR SEASON)" if title_po else ""),
                             src + "%02X" % k))
        out += [(k, t, s) for t, s in lines]
    if any(c.get("type") == "state" for c in pk.get("competitions", [])):
        out.append((0xFE, None, "C"))
    counts["SEASON WINNERS titles"] += len(out)
    return out


def country_playoffs(wc, pk, picked):
    """A country's play-off rules (as italian_playoffs, any country): the Mod's counts per
    division, the pack's knockouts compiled, its B teams' rules."""
    lg = pack_league(pk)
    mdivs = lg.get("divisions") or [{"teams": len(picked), "promoted": 0, "relegated": 0}]
    ndiv = len(mdivs)
    # (the pack's clubs by key, as the Mod's mkseason has them: clubs.csv, a club found in the team
    #  file by its name)
    rows = list(csv.DictReader(open(os.path.join(MOD, "packs", wc["code"].lower(), "clubs.csv"), encoding="utf-8")))
    by_name = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}
    ordinal = {r["key"]: by_name[r["name"]] for r in rows if r["name"] in by_name}
    clubs = {r["key"]: (wc["number"], ordinal[r["key"]], int(r["division"] or 0))
             for r in rows if r["key"] in ordinal}
    spec = compile_spec(lg.get("ko_playoffs", []), ndiv, clubs)
    counts["play-offs compiled"] += len(lg.get("ko_playoffs", []))
    seconds, top, flags = [], 0xFF, 0
    rules = (lg.get("second_teams") or {}).get("rules")
    if rules in SECOND_RULES:
        top, po = SECOND_RULES[rules]
        flags = po | (2 if (lg.get("reserve") or {}).get("off_file") else 0)
        # (B teams from clubs.csv's second_of, as the Mod's second_table: a first team outside the
        #  league -- 4.0.5's New Zealand reserves, of Australian clubs -- is FFh)
        for r in rows:
            if r.get("second_of") and r["key"] in ordinal:
                seconds.append((ordinal[r["key"]], ordinal.get(r["second_of"], 0xFF)))
        seconds.sort()
        counts["B teams"] += len(seconds)
    winners = winners_lines(pk, lg, len(picked))
    if spec == b"\0" and not seconds and not winners:
        return None
    return {"name": wc["name"].title().replace(" ", ""), "country": wc["number"], "divisions": ndiv,
            "seconds": seconds, "secondTop": top, "secondFlags": flags,
            "promoted": [d.get("promoted", 0) for d in mdivs], "relegated": [d.get("relegated", 0) for d in mdivs],
            "italy": 0, "serieB": 0, "groupFirst": 0, "groups": 0, "spec": spec,
            "names": playoff_names(lg.get("ko_playoffs", [])),
            "records": playoff_records(lg.get("ko_playoffs", [])),
            "combined": stage_combined(lg.get("ko_playoffs", [])), "winners": winners}


CUP_CLUBS = []              # (a classic world's: (country, [(slot, division)]) its cups' clubs from season 2)
NATIONALS = None            # (a classic world's national competitions: national_competitions())


def national_competitions(countries):
    """A classic world's national/pack.json "national" (the Mod 3.1, its mkseason competitions()):
    team words ours (file << 8 | ordinal: the file's rows in clubs.csv's order, "numbers": "place"),
    and nations.csv's rules -- (file, ordinal, unused, nationality, home country number) per team."""
    d = os.path.join(MOD, "national")
    if not os.path.exists(os.path.join(d, "pack.json")):
        return None
    pk = json.load(open(os.path.join(d, "pack.json"), encoding="utf-8"))
    n = pk.get("national")
    if not n:
        return None
    as_file = {k: v["as"] for k, v in pk["files"].items()}
    where, count = {}, {}
    for r in csv.DictReader(open(os.path.join(d, "clubs.csv"), encoding="utf-8")):
        f = as_file[r["file"]]
        where[r["key"]] = (f, count.get(f, 0))
        count[f] = count.get(f, 0) + 1
    word = lambda k: where[k][0] << 8 | where[k][1]
    codes = {wc["code"].upper(): wc["number"] for wc in countries}
    cycles = []
    for c in n["cycles"]:
        g = {k: [(take, [word(t) for t in teams]) for take, teams in c[k]] for k in ("wcq", "ecq")}
        cycles.append({"wc_host": word(c["wc_host"]), "ec_host": word(c["ec_host"]),
                       "direct": [word(t) for t in c["wc_direct"]], **g})
    rules = []
    for r in csv.DictReader(open(os.path.join(d, "nations.csv"), encoding="utf-8")):
        if r["key"] not in where:
            continue
        f, o = where[r["key"]]
        home = codes.get(r["home"], 0) if r["code"] else 0
        if r["code"] and r["home"] and r["home"] not in codes:
            sys.exit("national: %s's home %s is no country of the world" % (r["key"], r["home"]))
        rules.append((f, o, int(r["unused"] == "1"), int(r["nat"] or 0) if r["code"] else 0, home, r["key"]))
    rules = [r[:5] + (r[5],) for r in rules]
    return {"holder": word(n["wc_holder"]), "points": n["win_points"], "wc_teams": n["wc_teams"],
            "ec_teams": n["ec_teams"], "cycles": cycles, "rules": rules}


def country_cups(wc, pk, picked):
    """A country's national cup (slot 1) and league cup (slot 2) as its pack has them (as
    italian_cups, any country): its 96/97 records reshaped, or new ones."""
    rows = []
    tp = os.path.join(MOD, "packs", wc["code"].lower(), "ties.csv")
    if os.path.exists(tp):
        rows = list(csv.DictReader(open(tp, encoding="utf-8")))
    names = {r["key"]: r["name"] for r in csv.DictReader(open(os.path.join(MOD, "packs", wc["code"].lower(),
                                                                           "clubs.csv"), encoding="utf-8"))}
    ordinal = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}
    division = {o: d for o, (_, d) in enumerate(picked)}
    ours = our_records("cups")
    table = our_country_table(wc["number"]).get("cups", [])
    template = ours["_italianCup"]
    out = []
    for key, slot in (("cup", 1), ("league_cup", 2)):
        if pk.get("season", {}).get(key) != key:
            continue
        spec = next(c for c in pk["competitions"] if c["key"] == key)
        cup_rows = [r for r in rows if r["competition"] == key]
        if not cup_rows:
            counts["cups without a draw (96/97's kept)"] += 1
            continue
        try:
            ties, flips, rounds, order1 = bracket_order(cup_rows, len(spec["rounds"]))
        except SystemExit as e:
            counts["cups whose draw is no bracket (96/97's kept)"] += 1
            print("  %s %s: %s" % (wc["code"], key, e))
            continue
        entrants = [c for t in ties for c in t if c]
        if any(names.get(c) not in ordinal for c in entrants):
            counts["cups with a club outside the file (96/97's kept)"] += 1
            continue
        size = 1 << (len(ties) * 2 - 1).bit_length()
        if rounds != len(spec["rounds"]) or size > 64 or len(entrants) != len(set(entrants)):
            counts["cups of another shape (96/97's kept)"] += 1
            continue
        if len(table) >= slot:
            rec = copy.deepcopy(ours[table[slot - 1]])
        else:
            if (wc["code"], key) not in NEW_COMP_IDS:
                sys.exit("%s %s: a new cup: give it an id (NEW_COMP_IDS)" % (wc["code"], key))
            rec = copy.deepcopy(template)
            rec["id"] = "_world%s%s" % (wc["code"].title(), "LeagueCup" if slot == 2 else "Cup")
            rec["comp"].update(comp_id=NEW_COMP_IDS[(wc["code"], key)] - 256, team_number=wc["number"])
            if slot == 2:
                rec["comp"]["end_month"] = 16           # (as England's: before the league's end)
        rec["comp"].update(team_list_offset=21, seed_reorder_flag=1)
        rec["name"] = text_names(spec["names"])
        rec.update(teams=size, away_goals_mode=0,
                   round_rule_flags=[{"legs": b >> 6, "extra_time": b >> 4 & 3, "penalties": b >> 2 & 3}
                                     for b in [CUP_ROUND[x] for x in spec["rounds"]] + [0] * (6 - rounds)],
                   team_seed_list=[{"country": wc["number"], "ordinal": ordinal[names[c]]} for c in entrants])
        real = sum(1 for t in ties if t[1])
        byes = {c for t in ties if not t[1] for c in t if c}
        quota = collections.OrderedDict()
        for c in entrants:
            d = division[ordinal[names[c]]]
            q = quota.setdefault(255 if d is None else d, [0, 0])   # (255: a classic world's cup-only clubs)
            q[0] += 1
            q[1] += c in byes
        out.append({"slot": slot, "record": rec, "n": len(entrants), "ties": real,
                    "europe": int(bool(slot == 2 and pk.get("season", {}).get("league_cup_europe"))),
                    "flips": flips, "order1": order1,
                    "quota": [(d, n, b) for d, (n, b) in sorted(quota.items())],
                    "numbered": int(spec.get("round_names") == "numbered"),
                    "first_round": spec.get("first_round", 1)})
        counts["cups"] += 1
    return out


MONTH_DAYS = (31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31)
CUPD_HOST = {"listed": 0, "drawn": 2, "alternate": 4}
CUPD_DRAWN = 0xFEFF
CUPD_MAXT = 168             # (gplay.c CDT)


def week_of(date):
    """'dd/mm' (or 'dd/mm+1': the next calendar year) -> the career calendar's week: 8 a
    month from January of the season's first year, 96 a year (the Mod's split.week_of; the
    competitions' begin and end bytes, the calendar's keys)."""
    d, m = date.split("+")[0].split("/")
    y = int(date.split("+")[1]) if "+" in date else 0
    d, m = int(d), int(m)
    return 96 * y + 8 * (m - 1) + (d - 1) * 8 // MONTH_DAYS[m - 1]


def cupd_table(d, word):
    """The Coppa Italia Serie D's rounds and ties (the Mod's tools/cupd.py compile_table, as
    it is): per round its weeks, legs, host rule (0 listed, 2 drawn, 4 alternate), ties,
    flags (1 drawn pairs, 2 penalties without extra time) and first tie; per tie its sides --
    a team word (file | ordinal << 8), a previous round's tie (index << 8 | FFh), drawn
    (FEFFh), 0 a club outside the file -- and its real winner (1, 2; 0 unknown)."""
    def ref(i):
        assert 0 <= i < 0xFE, i
        return i << 8 | 0xFF

    def weeks(date):
        ds = [x for x in str(date).split() if "/" in x and x[0].isdigit()]
        ws = [week_of(x.strip(",")) for x in ds[:2]]
        return ws + [0] * (2 - len(ws))

    rounds, ties, nprev = [], [], 0
    for ri, r in enumerate(d["rounds"]):
        ms = list(r.get("matches") or [])
        w1, w2 = weeks(r.get("date", ""))
        legs = r.get("legs", 1)
        draw = r.get("pairing") == "draw"
        n = len(ms) if ri < 2 else nprev // 2       # (rounds 0-1 as listed, then halving)
        first, used = len(ties), set()
        for m in ms:
            for side in ("home", "away"):
                f = m.get(side + "_from")
                if f:
                    used.add(int(f[1:]))
        free = [i for i in range(nprev) if i not in used] if ri else []
        for k in range(n):
            if k < len(ms) and not draw:
                m = ms[k]
                ab = []
                for side in ("home", "away"):
                    f, key = m.get(side + "_from"), m.get(side + "_key")
                    ab.append(ref(int(f[1:]) + (first - nprev)) if f and ri else (word(key) or 0))
                win = 0
                if m.get("played") and m.get("winner") is not None:
                    win = 1 if m["winner"] == m.get("home") else 2 if m["winner"] == m.get("away") else 0
                ties.append((ab[0], ab[1], win))
            else:                   # (a tie the source leaves out / a drawn round)
                if draw:
                    a = b = CUPD_DRAWN
                else:
                    a, b = ref(free.pop(0) + first - nprev), ref(free.pop(0) + first - nprev)
                ties.append((a, b, 0))
        if r.get("legs", 1) == 2 and not w2:
            w2 = w1 + 2
        flags = (1 if draw else 0) | (2 if "pens" in str(r.get("rule", "pens")) else 0)
        rounds.append((w1, w2 if legs == 2 else 0, legs, CUPD_HOST.get(r.get("host", "drawn"), 2), n, flags, first))
        nprev = n
    assert len(ties) <= CUPD_MAXT, len(ties)
    return rounds, ties


def italian_cupd(picked, country, pool_ids):
    """The Coppa Italia Serie D (the pack's cupd.json, the Mod's gplay.c cd_*): its table, the
    Serie D level (first division, groups), each ordinal's base division, and the strengths of
    the ties nobody plays (the best 11 players' prices, players.csv: the file's 256 ordinals,
    then the pool's clubs in its order)."""
    pk = os.path.join(MOD, "packs", "ita")
    d = json.load(open(os.path.join(pk, "cupd.json"), encoding="utf-8"))
    clubs = list(csv.DictReader(open(os.path.join(pk, "clubs.csv"), encoding="utf-8")))
    name_of = {r["key"]: r["name"] for r in clubs}
    ordinal = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}

    def word(key):              # (a club of the league's file; the pool's are off-file: 0)
        if not key or key not in name_of or name_of[key] not in ordinal:
            return None
        f, o = slot_team(country, ordinal[name_of[key]])
        return f | o << 8
    rounds, ties = cupd_table(d, word)
    prices = collections.defaultdict(list)
    for r in csv.DictReader(open(os.path.join(pk, "players.csv"), encoding="utf-8")):
        prices[r["club"]].append(int(r.get("price") or 0))

    def strength(key):
        return max(5, min(0xFFFF, sum(sorted(prices.get(key, []), reverse=True)[:11])))
    key_of = {name_of[k]: k for k in name_of}
    st = [5] * WORLD_SLOTS
    for o, (e, _) in enumerate(picked):
        k = key_of.get(e["team"]["team_name"])
        if k:
            st[o] = strength(k)
    pool_names = [t["team"]["team_name"] for t in json.load(open(os.path.join(MOD, "teams", "ITA_POOL.json"),
                                                                   encoding="utf-8"))["teams"]]
    pst = [strength(key_of[n]) if n in key_of else 5 for n in pool_names]
    mod = mod_league()
    par = mod["parallel"]
    df, dc = par[-1]["first"], par[-1]["count"]
    base = [div for _, div in picked] + [0xFF] * (WORLD_SLOTS - len(picked))
    nd = sum(1 for b in base if df <= b < df + dc)
    assert 2 << (len(rounds) - 2) < nd <= (2 << (len(rounds) - 2)) + 41, (nd, len(rounds))
    names = (d.get("names") or {}).get("*") or ["COPPA ITALIA SERIE D", "COPPA SERIE D"]
    counts["Coppa Italia Serie D: rounds, ties"] = len(rounds) * 1000 + len(ties)
    return {"country": country, "rounds": rounds, "ties": ties, "first": df, "groups": dc, "base": base,
            "strength": st, "pool_strength": pst, "names": names}


SUPERCUP_RULES = {"champion": 1, "second": 2, "cup_winner": 3, "cup_finalist": 4, "third": 5, "fourth": 6,
                  "title0": 7, "title1": 8, "uefa_cl": 9, "uefa_el": 10, "uefa_ecl": 11}   # (gplay.c SCR_*)


def supercups(picks):
    """The Super Cups (the converter's supercups.json, as the Mod's tools/supercups2627.json; its gplay.c
    GP_SCT, src/world_supercup.c): per Super Cup its country (WORLD_SUPERCUP_UEFA: the UEFA Super Cup), the
    national cup's contest id (the Mod's generator's seed), from_season, early, the weeks, level, its 2 or 4
    rules with their fallbacks, the first season's entrants ({country, ordinal}), the stage-title play-offs
    (pidx), the names. picks: {code: (wc, picked)}."""
    path = os.path.join(MOD, "supercups.json")
    if not os.path.exists(path):
        return []
    spec = json.load(open(path, encoding="utf-8"))
    keyed = {}

    def club(code, key):
        if code not in keyed:
            wc, picked = picks[code]
            rows = csv.DictReader(open(os.path.join(MOD, "packs", code.lower(), "clubs.csv"), encoding="utf-8"))
            by_name = {e["team"]["team_name"]: o for o, (e, d) in enumerate(picked)}
            keyed[code] = {r["key"]: slot_team(wc["number"], by_name[r["name"]], code)
                           for r in rows if r["name"] in by_name}
        if key not in keyed[code]:
            sys.exit("supercup %s: %s is not in the team file" % (code, key))
        return keyed[code][key]
    out = []
    for code in sorted(k for k in spec if not k.startswith("_")):
        d = spec[code]
        uefa = code == "uefa"
        if not uefa and code.upper() not in picks:
            continue
        rules = d["rule"]
        n = len(rules)
        fb = d.get("if_double")
        fb = fb if isinstance(fb, list) else [None] + [fb] * (n - 1)
        rb = [SUPERCUP_RULES[r] | (SUPERCUP_RULES[f] << 4 if f else 0) for r, f in zip(rules, fb)]
        first = [club(e.split(":")[0].upper(), e.split(":")[1]) if uefa else club(code.upper(), e)
                 for e in d["first_entrants"]]
        assert n in (2, 4) and len(first) == n, code
        titles = d.get("titles") or [0, 0]
        if titles and not isinstance(titles[0], int):     # (the Mod's keys: the pack's play-off indices)
            keys = [po.get("key") for po in pack_league(mod_pack(code.upper())).get("ko_playoffs", [])]
            titles = [keys.index(t) for t in titles]
        seed = d.get("cup_id")
        if seed is None and not uefa:
            cup = next((c for c in mod_pack(code.upper()).get("competitions", []) if c.get("key") == "cup"), None)
            seed = int(cup["id"], 16) if cup and cup.get("id") else 0
        w1 = week_of(d["date"])
        w2 = week_of(d["final_date"]) if n == 4 else w1
        names = ((d.get("names") or {}).get("*") or (d.get("names") or {}).get("en"))[:2]
        rec = (d.get("record") or {}).get("*") or (d.get("record") or {}).get("en") or names[0]
        out.append({"code": code, "country": 0xFF if uefa else picks[code.upper()][0]["number"],
                    "seed": seed or 0, "from": d.get("from_season", 1), "early": int(bool(d.get("early"))),
                    "week": w1, "final": w2, "level": 1 if d.get("level") == "et_pens" else 0, "n": n,
                    "rules": rb + [0] * (4 - n), "first": first + [(0, 0)] * (4 - n), "titles": titles[:2],
                    "names": [x.upper() for x in names], "record": rec.upper()})
    counts["super cups"] = len(out)
    return out


def team_file_binary(teams):
    """The binary TEAM.nnn of a team file, as scripts/emit_teams.py makes 96/97's."""
    return tf.dict_filename(teams), tf.rnc_pack(tf.dict_to_blob(teams), tf.dict_rnc_method(teams))



WORLD_DATA_C = """/*
 * %(file)s -- world %(tag)s's baked competition records (include/world.h).
 *
 * GENERATED by scripts/world_import.py from data_json/worlds/%(tag)s/: edit
 * the JSON (or the script), not this. One file a world: its functions are %(P)s_*, which
 * src/world_baked.c calls while %(tag)s is the world (World_Current()). %(P)s_InstallBaked
 * copies the world's records over 96/97's compiled ones at start-up, on both targets
 * (frontend.c) -- the Amiga has no JSON -- keeping each league's compiled playoff plumbing,
 * as the SDL JSON install does.
 * SWOS_WORLDS=0 (include/swos_types.h) compiles every world's data out: the functions stay,
 * their tables empty.
 */
#include "game_types.h"
#include "competition_data.h"
#include "world.h"
#include "league_groups.h"
#include "world_nationals.h"
#include "league_playoffs.h"
#include "team_pool.h"
#include "fixture_rounds.h"
#include "world_cups.h"
#include "world_cupd.h"
#include "world_supercup.h"
#include "league_split.h"
#include "league_phase.h"
#include "uefa_coef.h"
#include "world_europe.h"

#if SWOS_WORLDS
%(externs)s
#endif

#if SWOS_WORLDS
%(records)s
#endif

/* The countries new to the game (96/97 has no clubs there): each one's name (its first
 * byte its continent's: 0 Europe), its table (its league; its cups go in with the world's,
 * world_cups.c); the world's continent lists (the career picker's: 96/97's with the new
 * countries in, by name) and its season end's countries (96/97's order, the new ones
 * after). */
#if SWOS_WORLDS
%(countries)s
#endif

const uint8_t *%(P)s_ContinentCountries(uint8_t region)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(region_cases)s
#endif
    default:
        return 0;
    }
}

const uint8_t *%(P)s_SeasonCountries(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(season_cases)s
#endif
    default:
        return 0;
    }
}

const char *%(P)s_CountryTeamFile(uint8_t country)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(file_cases)s
#endif
    default:
        return 0;
    }
}

#if SWOS_WORLDS
/* A country over two team files (include/world.h): its second file, and the country a file's
 * clubs play for. */
uint8_t %(P)s_SecondFile(uint8_t country)
{
    switch (World_Current()) {
%(second_cases)s
    default:
        return 0;
    }
}

uint8_t %(P)s_FileCountry(uint8_t file)
{
    switch (World_Current()) {
%(file_country_cases)s
    default:
        return file;
    }
}
#endif

/* A country's range of global team numbers (base + ordinal, _teamsCountryNumbers) sized
 * to the world's clubs: every later country's base moves by the difference. The league
 * state table holds GLOBAL_TEAM_NUMBERS; past it is a broken world, said so. */
extern uint16_t _teamsCountryNumbers[256];
extern volatile uint16_t _panicReasonCode;
extern void PanicHaltLoop(void);

static void resize_country(uint16_t country, uint16_t teams)
{
    const int16_t delta = (int16_t)(teams - (_teamsCountryNumbers[country + 1] -
                                             _teamsCountryNumbers[country]));
    for (uint16_t i = country + 1; i < 256; i++)
        _teamsCountryNumbers[i] = (uint16_t)(_teamsCountryNumbers[i] + delta);
    if (_teamsCountryNumbers[255] > GLOBAL_TEAM_NUMBERS) {
        _panicReasonCode = 0x8F02;
        PanicHaltLoop();
    }
}

static void install_league(CompetitionLeague *dst, const CompetitionLeague *src)
{
    char *p0 = dst->playoffLinkPtrs[0], *p1 = dst->playoffLinkPtrs[1];
    *dst = *src;
    dst->playoffLinkPtrs[0] = p0;
    dst->playoffLinkPtrs[1] = p1;
}

void %(P)s_InstallBaked(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(cases)s
#endif
    default:
        break;
    }
}

/* The leagues with groups side by side (src/league_groups.c): each one's levels, and its
 * clubs with their division in the team file and their area at each level of groups. */
#if SWOS_WORLDS
%(groups)s
#endif

const LeagueGroups *%(P)s_LeagueGroups(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(group_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* A classic world's countries without groups: each league club's slot and division in the team
 * file (levels 0: a division its own level), for its cups' clubs from the second season
 * (src/world_cups.c build; the Mod's cupsf.py / gplay.c cf_build). */
#if SWOS_WORLDS
%(cupclubs)s
#endif

const LeagueGroups *%(P)s_CupClubs(uint16_t country)
{
#if SWOS_WORLDS
%(cupclub_cases)s
#endif
    (void)country;
    return 0;
}

/* A classic world's national competitions (src/world_nationals.c; the Mod 3.1's national/pack.json:
 * its cycles' hosts, qualifying groups and direct qualifiers, its holder, its national teams' rules). */
#if SWOS_WORLDS
%(nationals)s
#endif

const WorldNationals *%(P)s_Nationals(void)
{
#if SWOS_WORLDS
%(nationals_case)s
#endif
    return 0;
}

/* The leagues' play-offs and play-outs (src/league_playoffs.c): the Mod's counts per
 * division, its Italian rules, its knockouts compiled as tools/gplay.py compiles them. */
#if SWOS_WORLDS
%(playoffs)s
#endif

const LeaguePlayoffs *%(P)s_LeaguePlayoffs(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(po_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* The off-file pools (src/team_pool.c): the team file each serves, its own file, its
 * clubs' areas at the levels of groups. */
#if SWOS_WORLDS
%(pools)s
#endif

const TeamPool *%(P)s_TeamPools(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(pool_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* The national cups (src/world_cups.c): their records, the clubs in the real bracket's
 * order, round 1's real ties and the later rounds' ties played the other way round; from
 * the second season, per division its clubs and how many of them have a bye. */
#if SWOS_WORLDS
%(cups)s
#endif

const WorldCup *%(P)s_Cups(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(cup_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* The European cups as 36-club league phases (src/league_phase.c): their records, the first
 * season's clubs (2026-27's real league phases), every country's places from the second on. */
#if SWOS_WORLDS
%(europe)s
#endif

CompetitionLeaguePhase *%(P)s_LeaguePhaseCups(const uint8_t (**places)[4], int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(europe_cases)s
#endif
    default:
        *places = 0;
        *count = 0;
        return 0;
    }
}

/* The European cups as knockouts (src/world_europe.c; a classic world's, the Mod's careerworld): their
 * records, each country's places from the second season on. */
#if SWOS_WORLDS
%(ko)s
#endif

const WorldEuropeKO *%(P)s_EuropeKnockouts(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(ko_cases)s
#endif
    default:
        return 0;
    }
}

/* The other confederations' cups (src/world_conti.c): their spec (scripts/world_conti.py). */
#if SWOS_WORLDS
%(conti)s
#endif

/* The fingerprint of the world's data this build was made with (its package's WORLD.ini:
 * scripts/world_import.py world_fingerprint), "" for none: a package of other data does not
 * fit the league records above. */
const char *%(P)s_DataFingerprint(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(fp_cases)s
#endif
    default:
        return "";
    }
}

/* Real squad numbers (a pack's 'squad_numbers', the Mod's benchnum.py): a career keeps every
 * player's own shirt number (teams.c, transfer_market.c). */
int32_t %(P)s_SquadNumbers(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(squad_cases)s
#endif
    default:
        return 0;
    }
}

const uint8_t *%(P)s_ContiSpec(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(conti_cases)s
#endif
    default:
        return 0;
    }
}

const WorldStates *%(P)s_States(uint8_t country)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(st_cases)s
#endif
    default:
        break;
    }
    return 0;
}

const WorldPromedio *%(P)s_Promedio(uint8_t country, int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(prom_cases)s
#endif
    default:
        break;
    }
    *count = 0;
    return 0;
}

const WorldContiCup *%(P)s_ContiCups(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(conti_cup_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* The UEFA coefficients' seeds (src/uefa_coef.c): the associations' last 5 seasons, the clubs'. */
const WorldUefaSeeds *%(P)s_UefaSeeds(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(coef_cases)s
#endif
    default:
        return 0;
    }
}

/* The divisions' mid-season splits and own meetings (src/league_split.c): the SWOS 96/97
 * Mod's tables, compiled as its split.py compiles them (scripts/world_split.py). */
#if SWOS_WORLDS
%(splits)s
#endif

const LeagueSplit *%(P)s_LeagueSplits(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(split_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}

/* The Coppa Italia Serie D (src/world_cupd.c): its rounds and ties as the Mod's cupd.py
 * compiles them, the Serie D level, each ordinal's base division, the strengths. */
#if SWOS_WORLDS
%(cupd)s
#endif

const WorldCupD *%(P)s_CupD(void)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(cupd_cases)s
#endif
    default:
        return 0;
    }
}

/* The Super Cups (src/world_supercup.c): the Mod's GP_SCT, as tools/supercup.py compiles
 * tools/supercups2627.json. */
#if SWOS_WORLDS
%(supercups)s
#endif

const WorldSuperCup *%(P)s_SuperCups(int32_t *count)
{
    switch (World_Current()) {
#if SWOS_WORLDS
%(supercup_cases)s
#endif
    default:
        *count = 0;
        return 0;
    }
}
"""


def c_string(text):
    return '"%s"' % text.replace("\\", "\\\\").replace('"', '\\"')


def squad_numbers():
    """The world keeps real squad numbers when a pack says so (pack.json 'squad_numbers': the
    Mod's benchnum.py reads it world-wide)."""
    for f in sorted(glob.glob(os.path.join(MOD, "packs", "*", "pack.json"))):
        if json.load(open(f, encoding="utf-8")).get("squad_numbers"):
            return True
    return False


def world_data_c(tag, leagues, resized, groups, playoffs, pools, cups, cupd, news=(), splits=(), euro=None, conti=None,
                 guests=(), proms=(), states=(), squad=False, fingerprint="", seconds=(), ko=None, supercups=()):
    externs, strings, records, installs, new_countries = set(), [], [], [], []
    symbols = {}

    def symbol(text):
        if text not in symbols:
            symbols[text] = "kWorld%s_name%d" % (tag, len(symbols))
        return symbols[text]

    for country, n in resized:
        installs.append("        resize_country(%d, %d);" % (country, n))
    for rec in leagues["leagues"]:
        names = []
        for n in rec["name"]:
            if n and not n.startswith("_"):          # display text, not a string symbol
                if n not in symbols:
                    strings.append("static char %s[] = %s;" % (symbol(n), c_string(n)))
                n = symbols[n]
            elif n:
                externs.add("extern char %s[];" % n)
            names.append(n)
        baked = dict(rec, id="kWorld%s%s" % (tag, rec["id"]), name=names)
        records.append("static " + emit_competitions.emit_league(baked))
        if rec.get("new"):      # (a country new to the game: its own table, its name)
            nw = rec["new"]
            name_sym, table_sym = "kWorld%s_country%d" % (tag, nw["country"]), "kWorld%s%sTable" % (tag, rec["id"])
            new_countries.append("static const char %s[] = \"\\%03o\" %s \"\\0\" %s;" % (
                name_sym, nw["byte"], c_string(nw["name"]), c_string(nw["name"])))
            new_countries.append("static Competition *%s[] = { (Competition *)&%s, (Competition *)-2, "
                                 "(Competition *)-1 };" % (table_sym, baked["id"]))
            installs.append("        _countriesTable[%d] = (void *)%s;   /* %s */" % (nw["country"], name_sym, nw["name"]))
            installs.append("        _competitionsTable[%d] = %s;" % (nw["country"], table_sym))
            installs.append("        Comp_Register((Competition *)&%s);" % baked["id"])
            continue
        externs.add("extern CompetitionLeague %s;" % rec["id"])
        installs.append("        install_league(&%s, &%s);" % (rec["id"], baked["id"]))
    for number, (byte, name, adjective, nation, short) in sorted(RENAMED_COUNTRIES.items()):
        name_sym = "kWorld%s_country%d" % (tag, number)
        new_countries.append("static const char %s[] = \"\\%03o\" %s \"\\0\" %s;" % (
            name_sym, byte, c_string(name), c_string(adjective)))
        installs.append("        _countriesTable[%d] = (void *)%s;   /* %s, renamed */" % (number, name_sym, name))
        if nation is not None:              # (a classic world's nations keep the game's codes)
            installs.append("        _shortCountryNames[%d * 3] = '%s'; _shortCountryNames[%d * 3 + 1] = '%s'; "
                            "_shortCountryNames[%d * 3 + 2] = '%s';   /* nationality %d */"
                            % (nation, short[0], nation, short[1], nation, short[2], nation))
        externs.update(("extern void *_countriesTable[262];", "extern uint8_t _shortCountryNames[NATIONALITY_CODES * 3];"))
    for nation, short in sorted(NAT_TODAY.items()):
        installs.append("        _shortCountryNames[%d * 3] = '%s'; _shortCountryNames[%d * 3 + 1] = '%s'; "
                        "_shortCountryNames[%d * 3 + 2] = '%s';   /* nationality %d, today's code */"
                        % (nation, short[0], nation, short[1], nation, short[2], nation))
        externs.add("extern uint8_t _shortCountryNames[NATIONALITY_CODES * 3];")
    installs.append("        FixtureRounds_Install();")
    installs.append("        World_SyncSecondFiles();")
    regions, season = world_lists(news)
    lists = []
    for region in sorted(regions):
        lists.append("static const uint8_t kWorld%s_region%d[] = { %s255 };" % (
            tag, region, "".join("%d, " % n for n in regions[region])))
    lists.append("static const uint8_t kWorld%sSeasonCountries[] = { %s, 255 };" % (
        tag, ", ".join(map(str, season))))
    region_cases = ("    case WORLD_%s:\n        return region >= 80 && region <= 85 ? kWorld%sRegions[region - 80] : 0;"
                    % (tag, tag))
    lists.append("static const uint8_t *const kWorld%sRegions[6] = { %s };" % (
        tag, ", ".join("kWorld%s_region%d" % (tag, r) for r in range(80, 86))))
    season_cases = "    case WORLD_%s:\n        return kWorld%sSeasonCountries;" % (tag, tag)
    file_cases = "    case WORLD_%s:\n        switch (country) {\n%s\n        default:\n            return 0;\n        }" % (
        tag, "\n".join('        case %d:\n            return "teams/%s.json";' % (number, base)
                       for number, base in [(wc["number"], wc["base"]) for wc in news] + list(guests)
                       + [(f, name) for _, f, name in seconds]))
    second_cases = "    case WORLD_%s:\n        switch (country) {\n%s\n        default:\n            return 0;\n        }" % (
        tag, "\n".join("        case %d:\n            return %d;" % (c, f) for c, f, _ in seconds))
    file_country_cases = "    case WORLD_%s:\n        switch (file) {\n%s\n        default:\n            return file;\n        }" % (
        tag, "\n".join("        case %d:\n            return %d;" % (f, c) for c, f, _ in seconds))
    cases = "    case WORLD_%s:\n%s\n        break;" % (tag, "\n".join(installs))
    group_tables, group_entries = [], []
    for g in groups:
        sym = "kWorld%s_%s" % (tag, g["name"].lower())
        rows = []
        for first, n, sizes, name in g["levels"]:
            if name and name not in symbols:
                strings.append("static char %s[] = %s;" % (symbol(name), c_string(name)))
            rows.append("    { %d, %d, { %s }, %s }," % (first, n, ", ".join(map(str, sizes)),
                                                       symbol(name) if name else "0"))
        group_tables.append("static const LeagueLevel %sLevels[] = {\n%s\n};" % (sym, "\n".join(rows)))
        rows = ["    { %d, %d, { %s } }," % (o, b, ", ".join(
            "LEAGUE_GROUPS_NO_AREA" if x is None else str(x) for x in a)) for o, b, a in g["clubs"]]
        group_tables.append("static const LeagueGroupClub %sClubs[] = {\n%s\n};" % (sym, "\n".join(rows)))
        group_entries.append("    { %d, %d, %sLevels, %d, %sClubs },   /* %s */" % (
            g["country"], len(g["levels"]), sym, len(g["clubs"]), sym, g["name"]))
    group_tables.append("static const LeagueGroups kWorld%sGroups[] = {\n%s\n};" % (
        tag, "\n".join(group_entries) or "    { 0 },"))
    group_cases = ("    case WORLD_%s:\n        *count = %d;\n        return kWorld%sGroups;"
                   % (tag, len(groups), tag))
    cc_rows, cc_entries = [], []
    for country, clubs in CUP_CLUBS:
        sym = "kWorld%s_cupClubs%d" % (tag, country)
        cc_rows.append("static const LeagueGroupClub %s[] = {\n%s\n};" % (sym, "\n".join(
            "    { %d, %d, { LEAGUE_GROUPS_NO_AREA, LEAGUE_GROUPS_NO_AREA } }," % (o, d) for o, d in clubs)))
        cc_entries.append("    { %d, 0, 0, %d, %s }," % (country, len(clubs), sym))
    cupclub_tables = "\n\n".join(cc_rows + ["static const LeagueGroups kWorld%sCupClubs[] = {\n%s\n};" % (
        tag, "\n".join(cc_entries))]) if cc_entries else ""
    cupclub_cases = ("    if (World_Current() == WORLD_%s)\n        for (int32_t i = 0; i < %d; i++)\n"
                     "            if (kWorld%sCupClubs[i].country == country)\n                return &kWorld%sCupClubs[i];"
                     % (tag, len(cc_entries), tag, tag)) if cc_entries else ""
    nat_tables, nat_case = "", ""
    if NATIONALS:
        n = NATIONALS
        rows = []
        for i, c in enumerate(n["cycles"]):
            def groups(gs):
                out = []
                for j in range(8):
                    take, teams = gs[j] if j < len(gs) else (0, [])
                    out.append("{ %d, %d, { %s } }" % (len(teams), take, ", ".join(
                        "0x%04X" % t for t in teams + [0] * (6 - len(teams)))))
                return ",\n        ".join(out)
            rows.append("static const uint16_t kWorld%sNatDirect%d[] = { %s };" % (
                tag, i, ", ".join("0x%04X" % t for t in c["direct"]) or "0"))
            rows.append("static const WorldNatCycle kWorld%sNatCycle%d = {\n    0x%04X, 0x%04X,\n    {\n        %s\n    },\n"
                        "    {\n        %s\n    },\n    %d, kWorld%sNatDirect%d\n};" % (
                            tag, i, c["wc_host"], c["ec_host"], groups(c["wcq"]), groups(c["ecq"]),
                            len(c["direct"]), tag, i))
        rows.append("static const WorldNatCycle *const kWorld%sNatCycles[] = { %s };" % (
            tag, ", ".join("&kWorld%sNatCycle%d" % (tag, i) for i in range(len(n["cycles"])))))
        rows.append("static const WorldNatRule kWorld%sNatRules[] = {\n%s\n};" % (tag, "\n".join(
            "    { %d, %d, %d, %d, %d },   /* %s */" % r for r in n["rules"])))
        rows.append("static const WorldNationals kWorld%sNationals = {\n    0x%04X, %d, %d, %d,\n    %d, kWorld%sNatCycles,\n"
                    "    %d, kWorld%sNatRules\n};" % (tag, n["holder"], n["points"], n["wc_teams"], n["ec_teams"],
                                                    len(n["cycles"]), tag, len(n["rules"]), tag))
        nat_tables = "\n\n".join(rows)
        nat_case = "    if (World_Current() == WORLD_%s)\n        return &kWorld%sNationals;" % (tag, tag)
    po_tables, po_entries = [], []
    for po in playoffs:
        sym = "kWorld%s_%s" % (tag, po["name"].lower())
        po_tables.append("static const uint8_t %sPromoted[] = { %s };" % (sym, ", ".join(map(str, po["promoted"]))))
        po_tables.append("static const uint8_t %sRelegated[] = { %s };" % (sym, ", ".join(map(str, po["relegated"]))))
        spec = po["spec"]
        po_tables.append("static const uint8_t %sSpec[%d] = {\n%s\n};" % (sym, len(spec), "\n".join(
            "    " + ", ".join("0x%02X" % b for b in spec[i:i + 16]) + "," for i in range(0, len(spec), 16))))
        po_tables.append("static const uint8_t %sSeconds[][2] = {\n%s\n};" % (sym, "\n".join(
            "    { %d, %d }," % (b, f) for b, f in po["seconds"]) or "    { 0, 0 },"))
        names = po.get("names") or []
        po_tables.append("static const char *const %sNames[][2] = {\n%s\n};" % (sym, "\n".join(
            "    { %s, %s }," % (c_string(a), c_string(b)) for a, b, _, _ in names) or "    { 0, 0 },"))
        po_tables.append("static const uint8_t %sThen[] = { %s };" % (sym, ", ".join(
            str(t) for _, _, t, _ in names) or "0"))
        po_tables.append("static const uint8_t %sRounds[][%d] = {\n%s\n};" % (sym, ROUND_NAMES_MAX, "\n".join(
            "    { %s }," % ", ".join("0x%02X" % x for x in r) for _, _, _, r in names) or "    { 0xFF },"))
        po_tables.append("static const char *const %sRecords[] = { %s };" % (sym, ", ".join(
            c_string(r) for r in po.get("records") or []) or "0"))
        comb = po.get("combined")
        if comb:
            po_tables.append("static const char *const %sCombined[32] = {\n%s\n};" % (sym, "\n".join(
                "    %s," % (c_string(c) if c else "0") for c in comb)))
        win = po.get("winners") or []
        if win:
            po_tables.append("static const LeagueWinLine %sWinners[] = {\n%s\n};" % (sym, "\n".join(
                "    { %d, %s, %s }," % (d, c_string(t) if t else "0", c_string(src)) for d, t, src in win)))
        po_entries.append("    { %d, %d, %sPromoted, %sRelegated, %d, %d, %d, %d, %sSpec, %d, %sSeconds, %d, %d,"
                          " %sNames, %d, %sThen, %sRounds, %sRecords, %s, %s, %d },   /* %s */" % (
            po["country"], po["divisions"], sym, sym, int(po["italy"]), po["serieB"], po["groupFirst"],
            po["groups"], sym, len(po["seconds"]), sym, po["secondTop"], po["secondFlags"], sym, len(names),
            sym, sym, sym, sym + "Combined" if comb else "0", sym + "Winners" if win else "0", len(win),
            po["name"]))
    po_tables.append("static const LeaguePlayoffs kWorld%sPlayoffs[] = {\n%s\n};" % (tag, "\n".join(po_entries)
                                                                                     or "    { 0 },"))
    po_cases = ("    case WORLD_%s:\n        *count = %d;\n        return kWorld%sPlayoffs;"
                % (tag, len(playoffs), tag))
    pool_tables, pool_entries = [], []
    for pl in pools:
        sym = "kWorld%s_%sPool" % (tag, pl["name"].lower())
        pool_tables.append("static const uint8_t %sAreas[][2] = {\n%s\n};" % (sym, "\n".join(
            "    { %s }," % ", ".join("LEAGUE_GROUPS_NO_AREA" if a is None else str(a) for a in ar)
            for ar in pl["areas"])))
        pool_entries.append('    { %d, %d, "%s", %d, %sAreas },   /* %s */' % (
            pl["country"], pl["file"], pl["json"], pl["count"], sym, pl["name"]))
    pool_tables.append("static const TeamPool kWorld%sPools[] = {\n%s\n};" % (tag, "\n".join(pool_entries)
                                                                             or "    { 0 },"))
    pool_cases = ("    case WORLD_%s:\n        *count = %d;\n        return kWorld%sPools;"
                  % (tag, len(pools), tag))
    cup_tables, cup_entries = [], []
    for c in cups:
        rec = c["record"]
        names = []
        for n in rec["name"]:
            if n and not n.startswith("_"):
                if n not in symbols:
                    strings.append("static char %s[] = %s;" % (symbol(n), c_string(n)))
                n = symbols[n]
            elif n:
                externs.add("extern char %s[];" % n)
            names.append(n)
        sym = "kWorld%s%s" % (tag, rec["id"])
        seeds = rec["team_seed_list"]
        if len(seeds) > 32:                 # (a list of more than the record's 32: carried after it)
            body = emit_competitions.emit_cup(dict(rec, id="rec", name=names, team_seed_list=seeds[:32]))
            more = ",\n".join("        { %d, %d }" % (x["country"], x["ordinal"]) for x in seeds[32:])
            cup_tables.append("static struct __attribute__((packed)) { CompetitionCup rec; TeamId more[32]; } %s = {\n"
                              "    %s,\n    {\n%s\n    }\n};" % (
                sym + "Ext", body.split(" = ", 1)[1].rstrip(";").replace("\n", "\n    "), more))
            cup_tables.append("#define %s (%sExt.rec)" % (sym, sym))
        else:
            cup_tables.append("static " + emit_competitions.emit_cup(dict(rec, id=sym, name=names)))
        cup_tables.append("static const uint16_t %sFlips[] = { %s };" % (
            sym, ", ".join(map(str, c["flips"])) or "0"))
        cup_tables.append("static const uint8_t %sOrder1[] = { %s };" % (
            sym, ", ".join(map(str, c.get("order1") or [0]))))
        cup_tables.append("static const uint8_t %sQuota[][3] = { %s };" % (
            sym, ", ".join("{ %d, %d, %d }" % q for q in c["quota"])))
        cup_entries.append("    { %d, %d, &%s, %d, %d, %d, %d, %sFlips, %d, %sQuota, %s, %d, %d },   /* %s */" % (
            rec["comp"]["team_number"], c["slot"], sym, c["n"], c["ties"], c["europe"],
            len(c["flips"]) + 1, sym, len(c["quota"]), sym, sym + "Order1" if c.get("order1") else "0",
            c.get("numbered", 0), c.get("first_round", 1), rec["id"]))
    cup_tables.append("static const WorldCup kWorld%sCups[] = {\n%s\n};" % (tag, "\n".join(cup_entries)
                                                                            or "    { 0 },"))
    cup_cases = ("    case WORLD_%s:\n        *count = %d;\n        return kWorld%sCups;"
                 % (tag, len(cups), tag))
    cd_tables, cd_cases = [], ""
    if cupd:
        sym = "kWorld%sCupD" % tag
        names = []
        for n in cupd["names"]:
            if n not in symbols:
                strings.append("static char %s[] = %s;" % (symbol(n), c_string(n)))
            names.append(symbols[n])

        def rows(data, per):
            return "\n".join("    " + ", ".join(map(str, data[i:i + per])) + "," for i in range(0, len(data), per))
        rb = []
        for w1, w2, legs, host, n, flags, first in cupd["rounds"]:
            rb.append("    { %d, %d, %d, %d, %d, %d, %d, %d }," % (w1, w2, legs, host, n, flags, first & 0xFF, first >> 8))
        cd_tables.append("static const uint8_t %sRounds[][8] = {\n%s\n};" % (sym, "\n".join(rb)))
        tb = []
        for a, b, win in cupd["ties"]:
            tb.append("    { %d, %d, %d, %d, %d, 0 }," % (a & 0xFF, a >> 8, b & 0xFF, b >> 8, win))
        cd_tables.append("static const uint8_t %sTies[][6] = {\n%s\n};" % (sym, "\n".join(tb)))
        cd_tables.append("static const uint8_t %sBase[WORLD_SLOTS] = {\n%s\n};" % (sym, rows(cupd["base"], 32)))
        cd_tables.append("static const uint16_t %sStrength[WORLD_SLOTS] = {\n%s\n};" % (sym, rows(cupd["strength"], 16)))
        cd_tables.append("static const uint16_t %sPoolStrength[] = {\n%s\n};" % (sym, rows(cupd["pool_strength"], 16)))
        cd_tables.append("static const WorldCupD %s = {\n    %d, %d, %sRounds, %d, %sTies, %d, %d, %sBase, %sStrength,\n"
                         "    %d, %sPoolStrength, { %s, %s }\n};" % (
            sym, cupd["country"], len(cupd["rounds"]), sym, len(cupd["ties"]), sym, cupd["first"], cupd["groups"],
            sym, sym, len(cupd["pool_strength"]), sym, names[0], names[1]))
        cd_cases = "    case WORLD_%s:\n        return &%s;" % (tag, sym)
    euro_tables, euro_cases, coef_cases = [], "", ""
    if euro:
        recs = []
        for i, k in enumerate(("cc", "cwc", "uefa")):
            long_, short = UEFA_NAMES[k]
            for n in (long_, short):
                if n not in symbols:
                    strings.append("static char %s[] = %s;" % (symbol(n), c_string(n)))
            clubs = ",\n".join("        { %d, %d }   /* %s */" % (c, o, nm.replace("*/", "")) for c, o, nm in euro["lists"][k])
            recs.append("    {\n        { { %d, 2, -1, 64, 32, 35, 0, 41, 1 }, 0, 0, 1, 3, 53, 6,\n"
                        "          { { 36, 2, 18 }, { 16, 0, 16 }, { 16, 0, 16 }, { 8, 0, 8 }, { 4, 0, 4 }, { 2, 0, 2 } }, 1 },\n"
                        "        { 0, -108, -108, -108, -108, 20 },\n        { %s, %s },\n        {\n%s\n        }\n    }"
                        % (i, symbol(long_), symbol(short), clubs))
        euro_tables.append("static CompetitionLeaguePhase kWorld%sLeaguePhases[3] = {\n%s\n};" % (tag, ",\n".join(recs)))
        euro_tables.append("static const uint8_t kWorld%sEuropePlaces[][4] = {\n%s\n};" % (tag, "\n".join(
            "    { %d, %d, %d, %d },   /* %s */" % p for p in euro["places"])))
        euro_cases = ("    case WORLD_%s:\n        *places = kWorld%sEuropePlaces;\n        *count = %d;\n"
                      "        return kWorld%sLeaguePhases;" % (tag, tag, len(euro["places"]), tag))
        euro_tables.append("static const WorldUefaCountry kWorld%sUefaCountries[] = {\n%s\n};" % (tag, "\n".join(
            "    { %d, { %s } },   /* %s */" % (f, ", ".join(str(x) for x in v), c) for f, v, c in euro["coef_countries"])))
        euro_tables.append("static const WorldUefaClub kWorld%sUefaClubs[] = {\n%s\n};" % (tag, "\n".join(
            "    { %d, %d, %d },   /* %s */" % (f, o, u, nm.replace("*/", "")) for f, o, u, nm in euro["coef_clubs"])))
        euro_tables.append("static const WorldUefaSeeds kWorld%sUefaSeeds = {\n    kWorld%sUefaCountries, %d, "
                           "kWorld%sUefaClubs, %d, %d\n};" % (tag, tag, len(euro["coef_countries"]), tag,
                                                              len(euro["coef_clubs"]), euro["cup_only"]))
        coef_cases = "    case WORLD_%s:\n        return &kWorld%sUefaSeeds;" % (tag, tag)
        records.append("static CompetitionLeaguePhase kWorld%sLeaguePhases[3];   /* (below) */" % tag)
        cases = cases.replace("        FixtureRounds_Install();", "        LeaguePhase_InstallCups(kWorld%sLeaguePhases);\n"
                              "        FixtureRounds_Install();" % tag)
    ko_tables, ko_cases = [], ""
    if ko:
        syms = []
        for rec in ko["cups"]:
            names = []
            for n in rec["name"]:
                externs.add("extern char %s[];" % n)
                names.append(n)
            sym = "kWorld%s%s" % (tag, rec["id"])
            seeds = rec["team_seed_list"]
            body = emit_competitions.emit_cup(dict(rec, id="rec", name=names, team_seed_list=seeds[:32]))
            more = ",\n".join("        { %d, %d }" % (x["country"], x["ordinal"]) for x in seeds[32:]) or "        { 0, 0 }"
            ko_tables.append("static struct __attribute__((packed)) { CompetitionCup rec; TeamId more[32]; } %s = {\n"
                             "    %s,\n    {\n%s\n    }\n};" % (
                sym, body.split(" = ", 1)[1].rstrip(";").replace("\n", "\n    "), more))
            syms.append((sym, len(seeds)))
        ko_tables.append("static const uint8_t kWorld%sEuropePlaces[][4] = {\n%s\n};" % (tag, "\n".join(
            "    { %d, %d, %d, %d },   /* %s */" % p for p in ko["places"])))
        ko_tables.append("static const WorldEuropeKO kWorld%sEuropeKO = {\n    { %s },\n    { %s },\n"
                         "    kWorld%sEuropePlaces, %d\n};" % (
            tag, ", ".join("&%s.rec" % sym for sym, _ in syms),
            ", ".join("(uint16_t)(sizeof(CompetitionCup) + 2 * (%d - 32))" % max(n, 32) for _, n in syms),
            tag, len(ko["places"])))
        ko_cases = "    case WORLD_%s:\n        return &kWorld%sEuropeKO;" % (tag, tag)
        records.append("static const WorldEuropeKO kWorld%sEuropeKO;   /* (below) */" % tag)
        cases = cases.replace("        FixtureRounds_Install();", "        WorldEurope_Install(&kWorld%sEuropeKO);\n"
                              "        FixtureRounds_Install();" % tag)
    split_tables, split_entries = [], []
    for country, d, tb in splits:
        sym = "kWorld%s_split%d_%d" % (tag, country, d)
        split_tables.append("static const uint8_t %s[%d] = {\n%s\n};" % (sym, len(tb), "\n".join(
            "    " + " ".join("%d," % b for b in tb[i:i + 24]) for i in range(0, len(tb), 24))))
        split_entries.append("    { %d, %d, %s }," % (country, d, sym))
    split_tables.append("static const LeagueSplit kWorld%sSplits[] = {\n%s\n};" % (
        tag, "\n".join(split_entries) or "    { 0, 0, 0 },"))
    split_cases = "    case WORLD_%s:\n        *count = %d;\n        return kWorld%sSplits;" % (
        tag, len(splits), tag)
    if news:
        externs.update(("extern void *_countriesTable[262];", "extern void *_competitionsTable[256];"))
    st_tabs, st_items = [], []
    for country, sim, ri, first, words_at, contests in states:
        st_tabs.append("static const uint16_t kWorld%sStatesWords%d[%d] = { %s };" % (
            tag, country, len(words_at), ", ".join(map(str, words_at))))
        rows = []
        for k, ct in enumerate(contests):
            sym = "kWorld%sState%d_%d" % (tag, country, k)
            st_tabs.append("static const uint16_t %sTeams[%d] = { %s };" % (
                sym, len(ct["teams"]), ", ".join("0x%04X" % t for t in ct["teams"])))
            fx = ct["fixture"]
            if fx:
                st_tabs.append("static const uint8_t %sCal[%d][2] = { %s };" % (
                    sym, len(fx[3]), ", ".join("{ %d, %d }" % (a, b) for a, b in fx[3])))
            dr = b"".join(bytes([n, b, g, sz, *pm]) for n, b, g, sz, pm in ct["draws"])
            st_tabs.append("static const uint8_t %sDraws[%d] = { %s };" % (
                sym, max(1, len(dr)), ", ".join(map(str, dr)) or "0"))
            trip = ", ".join("{ %d, %d, %d }" % t for t in ct["stages"])
            rows.append('    { "%s", "%s", %d, %d, %d, %d, %d, %d, { %s }, { %s }, %sTeams, %d, %d, %d, %d, %s, %d, '
                        '%sDraws, 0x%04X },' % (
                            ct["name"], ct["short"], len(ct["teams"]), ct["months"][0], ct["months"][1], ct["points"],
                            ct["meetings"], len(ct["stages"]), trip, ", ".join(map(str, ct["bytes"])), sym,
                            fx[0] if fx else 0, fx[1] if fx else 0, fx[2] if fx else 0, len(fx[3]) if fx else 0,
                            sym + "Cal" if fx else "0", len(ct["draws"]), sym, ct["key"]))
        st_tabs.append("static const WorldStateContest kWorld%sStateContests%d[%d] = {\n%s\n};" % (
            tag, country, len(contests), "\n".join(rows)))
        for nm, b in (("Sim", sim), ("Pools", ri)):
            st_tabs.append("static const uint8_t kWorld%sStates%s%d[%d] = {\n%s\n};" % (tag, nm, country, len(b), "\n".join(
                "    " + ", ".join("0x%02X" % x for x in b[i:i + 16]) + "," for i in range(0, len(b), 16))))
        st_tabs.append("static const WorldStates kWorld%sStates%d = { %d, %d, %d, %d, %d, %d, kWorld%sStatesSim%d, "
                       "kWorld%sStatesPools%d, kWorld%sStatesWords%d, kWorld%sStateContests%d };" % (
                           tag, country, country, STATES_FILE, STATES_WORLD, first, len(words_at), len(sim),
                           tag, country, tag, country, tag, country, tag, country))
        st_items.append("        if (country == %d)\n            return &kWorld%sStates%d;" % (country, tag, country))
    st_cases = ("    case WORLD_%s:\n%s\n        break;" % (tag, "\n".join(st_items))) if st_items else ""
    prom_tabs, prom_items = [], []
    for country, rows in proms:
        prom_tabs.append("static const WorldPromedio kWorld%sPromedio%d[%d] = {\n%s\n};" % (tag, country, len(rows),
                         "\n".join("    { %d, %d, %d, %d, %d }," % (o, m2, m1, p2, p1) for o, p2, m2, p1, m1 in rows)))
        prom_items.append("        if (country == %d) {\n            *count = %d;\n            return kWorld%sPromedio%d;\n        }"
                          % (country, len(rows), tag, country))
    prom_cases = ("    case WORLD_%s:\n%s\n        break;" % (tag, "\n".join(prom_items))) if prom_items else ""
    conti_tab, conti_cases, conti_cup_cases = "", "", ""
    if conti:
        conti, named = conti
        conti_tab = "static const uint8_t kWorld%sContiSpec[%d] = {\n%s\n};" % (tag, len(conti), "\n".join(
            "    " + ", ".join("0x%02X" % b for b in conti[i:i + 16]) + "," for i in range(0, len(conti), 16)))
        conti_tab += "\n\nstatic const WorldContiCup kWorld%sContiCups[%d] = {\n%s\n};" % (tag, len(named), "\n".join(
            '    { "%s", "%s", { %s }, %d, %d, %d },' % (n, sn, ", ".join(str(r) for r in rounds), rank, contest, conf)
            for n, sn, rounds, rank, contest, conf in named))
        conti_cases = "    case WORLD_%s:\n        return kWorld%sContiSpec;" % (tag, tag)
        conti_cup_cases = "    case WORLD_%s:\n        *count = %d;\n        return kWorld%sContiCups;" % (
            tag, len(named), tag)
    sc_tables, sc_cases = [], ""
    if supercups:
        rows = []
        for sc in supercups:
            for n in sc["names"] + [sc["record"]]:
                if n not in symbols:
                    strings.append("static char %s[] = %s;" % (symbol(n), c_string(n)))
            rows.append("    { %d, %d, %d, %d, %d, %d, %d, %d, { %s }, { %s }, { %d, %d }, { %s, %s }, %s },   /* %s */" % (
                sc["country"], sc["seed"], sc["from"], sc["early"], sc["week"], sc["final"], sc["level"], sc["n"],
                ", ".join(map(str, sc["rules"])), ", ".join("{ %d, %d }" % t for t in sc["first"]),
                sc["titles"][0], sc["titles"][1], symbols[sc["names"][0]], symbols[sc["names"][1]],
                symbols[sc["record"]], sc["code"]))
        sc_tables.append("static const WorldSuperCup kWorld%sSuperCups[] = {\n%s\n};" % (tag, "\n".join(rows)))
        sc_cases = ("    case WORLD_%s:\n        *count = %d;\n        return kWorld%sSuperCups;"
                    % (tag, len(supercups), tag))
    return WORLD_DATA_C % {"P": "WorldData" + tag, "tag": tag, "file": os.path.basename(DATA_C),
                           "ko": "\n\n".join(ko_tables), "ko_cases": ko_cases,
                           "europe": "\n\n".join(euro_tables), "europe_cases": euro_cases,
                           "conti": conti_tab + ("\n\n" + "\n\n".join(prom_tabs) if prom_tabs else "")
                                    + ("\n\n" + "\n\n".join(st_tabs) if st_tabs else ""),
                           "st_cases": st_cases,
                           "conti_cases": conti_cases, "conti_cup_cases": conti_cup_cases, "prom_cases": prom_cases,
                           "squad_cases": "    case WORLD_%s:\n        return 1;" % tag if squad else "",
                           "fp_cases": '    case WORLD_%s:\n        return "%s";' % (tag, fingerprint) if fingerprint else "",
                           "coef_cases": coef_cases,
                           "splits": "\n\n".join(split_tables), "split_cases": split_cases,
                           "countries": "\n".join(new_countries + lists), "region_cases": region_cases,
                           "season_cases": season_cases, "file_cases": file_cases,
                           "second_cases": second_cases, "file_country_cases": file_country_cases,
                           "externs": "\n".join(sorted(externs)),
                           "records": "\n\n".join(strings + records), "cases": cases,
                           "groups": "\n\n".join(group_tables), "group_cases": group_cases,
                           "cupclubs": cupclub_tables, "cupclub_cases": cupclub_cases,
                           "nationals": nat_tables, "nationals_case": nat_case,
                           "playoffs": "\n\n".join(po_tables), "po_cases": po_cases,
                           "pools": "\n\n".join(pool_tables), "pool_cases": pool_cases,
                           "cups": "\n\n".join(cup_tables), "cup_cases": cup_cases,
                           "cupd": "\n\n".join(cd_tables), "cupd_cases": cd_cases,
                           "supercups": "\n".join(sc_tables), "supercup_cases": sc_cases}


WRITTEN = set()             # (this run's files: the world's others are an earlier run's, removed)


def write(path, data):
    WRITTEN.add(os.path.abspath(path))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    print("wrote", os.path.relpath(path, REPO))


# The countries imported (docs/WORLD_2026_27.md, phase 8): Italy whole (its own functions),
# then the countries 96/97 has -- their divisions, the pack's knockouts, their cups, by the
# features their leagues need -- and the 26 new to the game (NEW_COUNTRY_NUMBERS): all 91.
PLAIN = ("ALG BEL BLR BOL CHI CRO ENG EST FRA FRO GHA HUN IND IRL JPN LTU LUX LVA NOR POL RSA "
         "RUS SCO SUR SVN SWE TPE TUR UKR VEN "
         # (B teams, an off-file pool below the lowest division: src/team_pool.c)
         "ESP GER NED POR NZL "
         # (a mid-season split: src/league_split.c)
         "ALB AUT BUL CYP CZE DEN ECU FIN GRE ISL ISR NIR ROU SRB SUI SVK WAL "
         # (fixture stages, Apertura / Clausura: their stage titles played, world_playoff.c)
         "COL MEX PAR PER URU MLT SMR "
         # (levels of groups side by side: src/league_groups.c)
         "SLV AUS "
         # (30 clubs, a fixture list's season: league_split.c)
         "USA ARG "
         # (its league and the state-only clubs in one file; the states simulated, the career
         # club's own played: state_sim.c, states.c)
         "BRA").split()


STATES_FILE = 0xFE         # (the states' file's number in the state tables' team words: ours is the country's own)
STATES_WORLD = 1           # (the pools' table's world byte: our world)


def country_states(wc, pk, picked, t):
    """A country's state championships (Brazil's estaduais; scripts/world_states.py, the Mod's statespec and its
    state pools): writes its pool's team file (the Mod's <CODE>_POOL.json, its pool_file's number) and returns
    (pool info as country_pool's, the simulation's table, the pools' table, the first state-only ordinal), or None.
    The tables' team words are the Mod's two files': the league's clubs the country's number, the state-only clubs
    STATES_FILE with their ordinal among them (ours: the first state-only ordinal + it)."""
    import world_states
    states = [c for c in pk.get("competitions", []) if c.get("type") == "state"]
    if not states:
        return None
    path = os.path.join(MOD, "packs", wc["code"].lower())
    key_of = {r["name"]: r["key"] for r in csv.DictReader(open(os.path.join(path, "clubs.csv"), encoding="utf-8"))}
    first = sum(1 for e, d in picked if d is not None)
    ordinal = {key_of.get(e["team"]["team_name"]): i for i, (e, d) in enumerate(picked)}
    pool_mod = json.load(open(os.path.join(MOD, "teams", wc["code"] + "_POOL.json"), encoding="utf-8"))
    pool_keys = [key_of.get(e["team"]["team_name"]) for e in pool_mod["teams"]]
    pool_file = pool_mod["x_swos9697"]["pool_file"]

    def where(k):
        if k in ordinal:
            o = ordinal[k]
            return (wc["number"], o) if o < first else (STATES_FILE, o - first)
        return (pool_file, pool_keys.index(k))
    price = lambda e: sum(p["price"] & 255 for p in e["players"][:16])
    entry = {key_of.get(e["team"]["team_name"]): e for e, d in picked}
    entry.update({k: e for k, e in zip(pool_keys, pool_mod["teams"])})
    word = lambda k: where(k)[0] | where(k)[1] << 8
    sim = world_states.sim_table(states, word, world_states.strengths(path))
    pools = world_states.state_pools(states, where, STATES_FILE, 0, pool_keys.index, lambda k: price(entry[k]))
    spares = [ordinal[k] - first for k in pk.get("state_spares") or []]
    ri = world_states.pool_table([(STATES_WORLD, STATES_FILE, pools, 0, spares, len(picked) - first, len(pool_keys))])
    home = home_nation(t)
    teams = [team(e, pool_file, i, 0, 0, home) for i, e in enumerate(pool_mod["teams"])]
    name = wc["name"].title().replace(" ", "")
    out = {"type": "team", "country": pool_file, "count": len(teams), "teams": teams}
    write(os.path.join(WORLD, "teams", name.upper() + "_POOL.json"), out)
    pname, packed = team_file_binary(out)
    open(os.path.join(WORLD, "data", pname.upper()), "wb").write(packed)
    WRITTEN.add(os.path.abspath(os.path.join(WORLD, "data", pname.upper())))
    counts["state championships (simulated)"] += len(states)
    info = {"name": name, "country": wc["number"], "file": pool_file, "json": name.upper() + "_POOL.json",
            "count": len(teams), "areas": [(None, None)] * len(teams), "ids": []}
    # each state's contest, played by the career club (states.c): the Mod's statecup.contest_bytes' parts --
    # its names, months, points, meetings, stages (groups, per group, qualifiers) and their round bytes, its
    # clubs (our team words), its fixed calendar (lp36.FIXTURES' (groups, per group, days, pairs)) and its
    # knockout stages' fixed draws (ko_draws: clubs, byes, groups, size | flags, codes)
    contests = []
    for c in states:
        sp = world_states.compile_state(c, len(c["clubs"]))
        nm = c["names"].get("*") or c["names"].get("en")
        teams = [wc["number"] << 8 | ordinal[k] for k in c["clubs"]]
        contests.append({"name": nm[0].upper()[:30], "short": nm[1].upper()[:16], "months": sp["months"],
                         "points": sp["points"], "meetings": sp["meetings"], "stages": sp["stages"],
                         "bytes": sp["stage_bytes"], "teams": teams, "fixture": sp["fixture"],
                         "draws": sp["ko_draws"], "key": word(c["clubs"][0])})
    return info, sim, ri, first, list(world_states.SIM_WORDS), contests


def promedio_history(wc, pk, picked):
    """Argentina's promedio history (the Mod's Pack.promedio: league 'promedio_history', [club key,
    points y-2, matches y-2, points y-1, matches y-1]) as [(ordinal, ...)]: the clubs' team file
    order (its global numbers, base + ordinal, the game makes)."""
    hist = (pack_league(pk) or {}).get("promedio_history")
    if not hist:
        return None
    path = os.path.join(MOD, "packs", wc["code"].lower(), "clubs.csv")
    key_of = {r["name"]: r["key"] for r in csv.DictReader(open(path, encoding="utf-8"))}
    ordinal = {key_of.get(e["team"]["team_name"]): i for i, (e, div) in enumerate(picked)}
    out = []
    for key, p2, m2, p1, m1 in hist:
        if key not in ordinal:
            sys.exit("%s promedio_history: %s is not a club of its team file" % (wc["code"], key))
        out.append((ordinal[key], p2, m2, p1, m1))
    if len(out) > 48:
        sys.exit("%s promedio_history: %d clubs (at most 48, league_playoffs.c PR_N)" % (wc["code"], len(out)))
    counts["promedio histories"] += 1
    return out


def division_rows(wc, picked, d):
    """A division's clubs as the Mod's keys (clubs.csv), in its table rows' order: the team
    file's (the Mod's fixture lists name them by key)."""
    path = os.path.join(MOD, "packs", wc["code"].lower(), "clubs.csv")
    key_of = {r["name"]: r["key"] for r in csv.DictReader(open(path, encoding="utf-8"))}
    return [key_of.get(e["team"]["team_name"]) for e, div in picked if div == d]


UEFA_NAMES = {"cc": ("UEFA CHAMPIONS LEAGUE", "CHAMPIONS LEAGUE"), "cwc": ("UEFA EUROPA LEAGUE", "EUROPA LEAGUE"),
              "uefa": ("UEFA CONFERENCE LEAGUE", "CONF. LEAGUE")}     # (the Mod's mkseason.UEFA_NAMES)


def europe(picks):
    """The three European cups as 36-club league phases (the Mod's careerworld.lp_struct): their
    first season's clubs (each pack's first_europe: 2026-27's real league phases, 36 a cup), and
    every country's places from the second season on (europe_places: 34 / 35 / 36, the title
    holders making them 36 -- the Champions League takes its own and the Europa League's, the
    Europa League the Conference League's). picks: {code: (wc, picked)}."""
    lists = {k: [] for k in ("cc", "cwc", "uefa")}
    places, coef_countries, coef_clubs, cup_only = [], [], [], 0
    for code in sorted(picks):
        wc, picked = picks[code]
        pk = mod_pack(code)
        path = os.path.join(MOD, "packs", code.lower(), "clubs.csv")
        names = {r["key"]: r["name"] for r in csv.DictReader(open(path, encoding="utf-8"))}
        ordinal = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}
        for k, keys in (pk.get("first_europe") or {}).items():
            for key in keys:
                if names.get(key) not in ordinal:
                    sys.exit("%s first_europe %s: %s is not in the team file" % (code, k, key))
                lists[k].append((wc["number"], ordinal[names[key]], names[key]))
        ep = pk.get("europe_places")
        if ep:
            places.append((wc["number"], ep.get("cc", 0), ep.get("cwc", 0), ep.get("uefa", 0), code))
        uc = pk.get("uefa_coef")        # (the Mod's mkseason w['coef'] / uefacoef seeds, pack order)
        if uc:
            if len(uc.get("country", [])) != 5:
                sys.exit("%s uefa_coef.country: 5 seasons" % code)
            coef_countries.append((wc["number"], [int(round(v * 1000)) for v in uc["country"]], code))
            for key, v in uc.get("clubs", {}).items():
                if names.get(key) not in ordinal:
                    sys.exit("%s uefa_coef: %s is not in the team file" % (code, key))
                coef_clubs.append((wc["number"], ordinal[names[key]], int(round(v * 8 / 5)), names[key]))
        if code == "LIE":
            cup_only = wc["number"]
    for k, v in lists.items():
        if len(v) != 36:
            sys.exit("the first season's %s: %d clubs, its league phase takes 36" % (k, len(v)))
    return {"lists": lists, "places": places, "coef_countries": coef_countries, "coef_clubs": coef_clubs,
            "cup_only": cup_only}


# The guest clubs' team files (one a confederation; the Mod's 191-194 are our off-file pools'):
# numbers no country has, their global numbers past the world's (as the pools': never in a league).
GUEST_FILES = {"caf": 186, "afc": 187, "ofc": 188, "concacaf": 189}


def guest_team_files():
    """[(number, json name)] of the guest clubs' team files, written (the Mod's guests.build)."""
    import world_conti
    out = []
    for conf, number in sorted(GUEST_FILES.items(), key=lambda kv: kv[1]):
        g = world_conti._read(conf, "guests")
        if not g or not g.get("clubs"):
            continue
        teams = []
        for i, c in enumerate(g["clubs"]):
            home = collections.Counter(int(r["nat"]) for r in c["players"]).most_common(1)[0][0]
            teams.append(team(world_conti.guest_entry(c), number, i, 0, 0, home))
        name = "GUESTS_" + conf.upper()
        write_team_file({"type": "team", "country": number, "count": len(teams), "teams": teams}, name)
        counts["guest clubs (other confederations' cups)"] += len(teams)
        out.append((number, name))
    return out


def conti_spec(picks):
    """The other confederations' cups (scripts/world_conti.py, the Mod's conti.load): their
    associations' league team files the world's countries' numbers; the ranking's clubs (the Mod
    4.1.1: CONMEBOL's, by 'assoc/club') as our team words of them -- the world's countries' clubs
    in their team files (picks: {code: (wc, picked)}), the Mod's _world_maps; season 1's holders
    decided in-game (src/world_conti.c's caller); the guests in their own files (GUEST_FILES)."""
    import world_conti
    if not os.path.isdir(world_conti.DATA):
        return None
    world_conti._Guests.FILES = dict(GUEST_FILES)
    files = {c["code"].lower(): c["number"] for c in world_countries()}
    words = {}
    for code in sorted(picks):
        wc, picked = picks[code]
        path = os.path.join(MOD, "packs", code.lower(), "clubs.csv")
        key_of = {r["name"]: r["key"] for r in csv.DictReader(open(path, encoding="utf-8"))}
        for o, (e, d) in enumerate(picked):     # (a league's clubs: a state-only club is another file's)
            k = key_of.get(e["team"]["team_name"])
            if k and d is not None and o < 256:
                words[(code.lower(), k)] = wc["number"] | o << 8
    spec, assocs, cups = world_conti.load(world_conti.CONFS, files=files, words=words)
    for conf in world_conti.CONFS:          # (a ranked club not in the world's leagues: unranked, as in the Mod)
        for k in ((world_conti._read(conf, "access") or {}).get("ranking") or {}):
            if tuple(k.split("/", 1)) not in words:
                print("conti ranking: %s not in a league of the world (unranked)" % k)
                counts["conti ranking: clubs not in a league of the world"] += 1
    counts["continental cups (conti)"] = len(cups)
    named = []                  # (each cup's names; its rounds' _cupRoundStringTable index, by key; its rank
    rn = {"final": 8, "sf": 7, "qf": 6, "r16": 12, "r32": 13, "pre": 15, "qual": 15}   # in its confederation (the
    for conf, key in cups:                                                              # trophy's: the first a
        c = next(c for c in world_conti._read(conf, "format")["cups"] if c["key"] == key)  # Champions Cup's); no
        long_, short = c["names"]["en"]                                                 # contest of its own: a
        rank = [k for cf, k in cups if cf == conf].index(key)                          # stepladder's ties only)
        named.append((long_.upper()[:30], short.upper()[:16],
                      [rn.get(r["key"], min(j, 5)) for j, r in enumerate(c["rounds"][:8])],
                      min(rank, 2), 0 if c.get("stepladder") else 1, world_conti.CONFS.index(conf)))
    return spec, named


def country_splits(wc, pk, picked):
    """A country's divisions with a mid-season split or meetings of their own (the Mod's
    mkseason.splits, scripts/world_split.py): [(division, table bytes)]. A split of fixture
    stages (Apertura / Clausura, Malta's) is not compiled yet: that division plays as one
    league."""
    lg = pack_league(pk)
    divs = lg.get("divisions") or [{"teams": len(picked)}]
    out = []
    for d, dv in enumerate(divs):
        sp = dv.get("split") or (lg.get("split") if d == 0 else None)
        games = dv.get("games") if "divisions" in lg else None
        n = dv["teams"]
        if n > 20 and not ((sp or {}).get("stages") or [{}])[0].get("fixtures"):
            # (past 20 clubs only a fixture-list season from day 0: the game's pair tables end at 24)
            if sp or games is not None:
                counts["splits of more than 20 clubs not of fixture lists (one league yet)"] += 1
            continue
        builds = {po["build_after"]: i for i, po in enumerate(lg.get("ko_playoffs") or [])
                  if po.get("kind") == "stage_title" and po.get("build_after")}   # (its 'then': play-off i)
        spec = world_split.division_spec(n, sp, games, division_rows(wc, picked, d), builds)
        if spec is None:
            continue
        table, d1, d2 = world_split.entry(0, wc["number"], d, n, spec, world_split.pair_table(n) if n <= 24 else None)
        if spec["stages"] and (n > 32 or d1 + d2 > 48):
            sys.exit("%s division %d: a split of %d clubs and %d days (include/game_types.h "
                     "LEAGUE_SPLIT_MAX_CLUBS 32, _DAYS 48)" % (wc["code"], d, n, d1 + d2))
        counts["splits" if spec["stages"] else "divisions with meetings of their own"] += 1
        out.append((d, table))
    return out


def write_team_file(teams, json_name):
    write(os.path.join(WORLD, "teams", json_name + ".json"), teams)
    name, packed = team_file_binary(teams)
    path = os.path.join(WORLD, "data", name.upper())
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(packed)
    WRITTEN.add(os.path.abspath(path))


def stadiums(picks):
    """competitions/stadiums.json (src/world_stadium.c) from the Mod's tools/stadium_tmw5_clubs.csv and
    stadium_tmw5_venues.csv (4.1, its stadium.py), when they are in the Mod's folder: they are its
    data (its LICENCE §2), so only with Davide's package. Each club by the Mod's team file and
    ordinal (its JSON's team.country_number / team_ordinal) -> ours; names in the game's letters,
    at most 48; the venues by competition and round (the English names) and season (0: every)."""
    clubs_csv = os.path.join(MOD, "stadium_tmw5_clubs.csv")
    venues_csv = os.path.join(MOD, "stadium_tmw5_venues.csv")
    if not os.path.isfile(clubs_csv):
        old = os.path.join(WORLD, "competitions", "stadiums.json")
        if os.path.isfile(old):
            os.remove(old)
            print("removed", os.path.relpath(old, REPO), "(an earlier run's)")
        return
    ours = {}
    for code, (wc, picked) in picks.items():
        for i, (e, _div) in enumerate(picked):
            if i < 256:
                ours[(e["team"]["country_number"], e["team"]["team_ordinal"])] = (wc["number"], i)
    letters = lambda t: re.sub(r"[^A-Z0-9 .'-]", "", text_upper(t).replace('"', "''"))[:48].strip()
    clubs = []
    with open(clubs_csv, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            at = ours.get((int(r["file"]), int(r["ordinal"])))
            name = letters(r.get("stadium") or "")
            if at and name:
                clubs.append([at[0], at[1], name])
            else:
                counts["stadium names without a club of ours"] += 1
    venues = []
    if os.path.isfile(venues_csv):
        with open(venues_csv, encoding="utf-8") as f:
            for r in csv.DictReader(f):
                name = letters(r.get("venue") or "")
                if name:
                    venues.append({"competition": r.get("comp_en") or r["competition"],
                                   "round": r.get("round_en") or r["round"], "name": name,
                                   "season": int(r.get("season") or 0)})
    write(os.path.join(WORLD, "competitions", "stadiums.json"),
          {"clubs": sorted(clubs), "venues": venues})
    counts["stadium names"] += len(clubs)


def bteams(picks):
    """competitions/bteams.json (src/bteam.c, the B-team call-ups) from the Mod's bteams.json
    (scripts/world_from_mod.py, its DATA\\BAGE.nnn): each B team and its first team by the Mod's
    team file and ordinal -> our team words (file << 8 | ordinal), the countries' rules as they are.
    The players' years of birth are on the team files' players ("born")."""
    src = os.path.join(MOD, "bteams.json")
    dst = os.path.join(WORLD, "competitions", "bteams.json")
    if not os.path.isfile(src):
        if os.path.isfile(dst):
            os.remove(dst)
            print("removed", os.path.relpath(dst, REPO), "(an earlier run's)")
        return
    ours = {}
    for code, (wc, picked) in picks.items():
        for i, (e, _div) in enumerate(picked):
            f, o = slot_team(wc["number"], i, code) if code in SECOND_FILES else (wc["number"], i)
            ours[(e["team"]["country_number"], e["team"]["team_ordinal"])] = f << 8 | o
    mod = json.load(open(src, encoding="utf-8"))
    teams = []
    for t in mod["teams"]:
        b, par = ours.get(tuple(t["b"])), ours.get(tuple(t["parent"]))
        if b is None or par is None:
            counts["B teams without a club of ours (left out)"] += 1
            continue
        teams.append({"b": b, "parent": par, "rules": t["rules"]})
    write(dst, {"rules": mod["rules"], "teams": teams})
    counts["B teams (call-ups)"] += len(teams)


# 96/97's pool of foreign players (POOLPLYR.DAT) by its shape: per club, how many of its players
# (4 clubs give 11, ... 152 clubs give 1) -- 349 clubs, 900 players, the count the game reads.
POOL_SHAPE = {11: 4, 10: 4, 9: 3, 8: 8, 7: 2, 6: 13, 5: 17, 4: 30, 3: 44, 2: 72, 1: 152}
POOL_COUNT = 900
# ... and where its clubs are among all clubs by value: the pool's clubs at each tenth of them, in
# percent of the ranking (0 the most valuable). Its clubs reach far down (the 1,510th of 1,631), and
# from every price rank in a club, so its players cost from 3 to 49 -- 153 of them 15 or less.
POOL_CLUB_DECILES = [0, 4, 8, 14, 18, 22, 28, 34, 44, 57, 92]


def pool_club_rank(j, n_pool, n_clubs):
    """The j-th pool club's place in a ranking of n_clubs: 96/97's curve (POOL_CLUB_DECILES),
    interpolated. Never the same place twice: a later club is at least one further down."""
    x = 10.0 * j / n_pool
    i = min(int(x), 9)
    pct = POOL_CLUB_DECILES[i] + (POOL_CLUB_DECILES[i + 1] - POOL_CLUB_DECILES[i]) * (x - i)
    return int(pct * n_clubs / 100)


def write_pool():
    """The world's own POOLPLYR.DAT -- the foreign transfer market's players (GitHub issue 25).
    The market lists a pool record and the bid opens the club and player its team id names, so a
    world playing 96/97's pool opened a stranger (0 of its 900 in either world). Made from the
    world's club files (data/TEAM.nnn; never 80-85, the national teams) in 96/97's shape: the clubs
    ranked by their 16's total value, 349 of them taken along 96/97's curve (POOL_CLUB_DECILES), the
    most valuable given 96/97's largest counts; a club's players spread over its price ranks (n of
    them every 16/n ranks, from a place that turns with each club).

    The spread is what the market needs, not only a likeness: AddRandomForeignMarketPlayer looks,
    three times in four, for a player priced between the career club's cheapest and its dearest + 3,
    and a pool with none there loops for ever (a pool of each club's dearest started at price 22: a
    cheap club's new season never began -- the golden careers, 2026-11-20). The check below holds
    the pool to 96/97's: its players at 15 or less at least half 96/97's 153.

    RNC-packed as 96/97's, into data/ (the Amiga drawer's: it replaces 96/97's file there) and
    teams/ (the PC's: the setup copies teams/ and competitions/; the game lists only
    teams/*.json). Both are in the fingerprint."""
    import swos_team_file as T
    clubs = []
    for path in sorted(glob.glob(os.path.join(WORLD, "data", "TEAM.[0-9][0-9][0-9]"))):
        number = int(path[-3:])
        if 80 <= number <= 85:
            continue
        for t in T.parse_blob(T.rnc_unpack(open(path, "rb").read())):
            players = t["players"][:16]
            if len(players) < 16:
                continue
            clubs.append((-sum(p["price"] for p in players), number, t["team"]["team_ordinal"],
                          t["team"]["team_name"], players))
    clubs.sort(key=lambda c: c[:3])
    counts = [n for n in sorted(POOL_SHAPE, reverse=True) for _ in range(POOL_SHAPE[n])]
    if len(clubs) < len(counts):
        sys.exit("write_pool: %d clubs, the pool's shape needs %d" % (len(clubs), len(counts)))
    pool, last = [], -1
    for j, n in enumerate(counts):
        at = max(pool_club_rank(j, len(counts), len(clubs)), last + 1)
        at = min(at, len(clubs) - (len(counts) - j))      # (room left for the clubs after it)
        last = at
        _, number, ordinal, name, players = clubs[at]
        ranks = sorted(range(16), key=lambda k: (-players[k]["price"], k))
        stride = 16 // n
        turn = (j * 5) % stride if stride > 1 else 0
        for i in range(n):
            k = ranks[min(i * 16 // n + turn, 15)]
            pool.append({"team_id": (number << 8) | ordinal, "player_ordinal": k,
                         "team_name": name, "player": players[k]})
    assert len(pool) == POOL_COUNT, len(pool)
    assert len({(p["team_id"], p["player_ordinal"]) for p in pool}) == POOL_COUNT, "a player twice"
    cheap = sum(1 for p in pool if p["player"]["price"] <= 15)
    if cheap < 153 // 2:
        sys.exit("write_pool: only %d players priced 15 or less (96/97's pool has 153): a cheap "
                 "club's foreign market would never fill" % cheap)
    packed = T.rnc_pack(T.encode_poolplyr_blob(pool))
    for sub in ("data", "teams"):
        with open(os.path.join(WORLD, sub, "POOLPLYR.DAT"), "wb") as f:
            f.write(packed)
    prices = sorted(p["player"]["price"] for p in pool)
    print("wrote the pool: %d players of %d clubs, prices %d-%d, %d at 15 or less "
          "(data/ and teams/POOLPLYR.DAT)" % (len(pool), len(counts), prices[0], prices[-1], cheap))


def world_fingerprint():
    """The world's data as its package carries it -- teams/, competitions/, data/: the SHA-1 of
    every file's path and bytes, in path order, its first 16 hex digits. Baked into world_data.c
    (World_DataFingerprint), written into WORLD.ini: a package and a build of other data are told
    apart (src/world.c World_CheckData)."""
    h = hashlib.sha1()
    for sub in ("teams", "competitions", "data"):
        folder = os.path.join(WORLD, sub)
        for f in sorted(os.listdir(folder)):
            path = os.path.join(folder, f)
            if os.path.isfile(path):
                h.update(("%s/%s\0" % (sub, f)).encode())
                h.update(open(path, "rb").read())
    return h.hexdigest()[:16]


# ---- a classic world (the Mod's historic careers: docs/WORLD_2026_27.md §6g) ---------------------
# What differs from World 2026-27, per classic world: its name, its countries onto ours (by name, the
# aliases; a country 96/97 has not, a number of its own -- a classic world's numbers never meet another
# world's, but they are kept apart anyway), the 96/97 countries it shows by another name, and its new
# competitions' ids (saves hold them: fixed here). Its countries are the world's ALONE: the career
# picker's continents and the season end hold only them (world_lists_classic).
CLASSIC_WORLDS = {
    "8485": {
        "name": "Europe 1984-85",
        "aliases": {"WEST GERMANY": "GERMANY", "SOVIET UNION": "RUSSIA", "CZECHOSLOVAKIA": "CZECH REPUBLIC",
                    "REP. IRELAND": "REPUBLIC IRELAND", "N. IRELAND": "NORTHERN IRELAND"},
        # number -> (continent byte, name, adjective, nationality (None: the game's codes), short)
        "renamed": {14: (0, "WEST GERMANY", "WEST GERMAN", None, ""),
                    31: (0, "SOVIET UNION", "SOVIET", None, ""),
                    6: (0, "CZECHOSLOVAKIA", "CZECHOSLOVAK", None, "")},
        "new": {"GDR": 99},
        "league_ids": {"GDR": 174},
        "comp_ids": {("GDR", "cup"): 203},
    },
}



KO_SIZES = {"cc": 32, "cwc": 32, "uefa": 64}       # (the Mod's careerworld MAX: a type-1 cup holds 64 clubs)
KO_NAMES = {"cc": ("_aEuropeanChampi_1", "_aEuropeanCup"), "cwc": ("_aEuropeanCupWin", "_aEuroCwCup"),
            "uefa": ("_aEufaCup", "_aEufaCup_0")}  # (the game's own names: "the names carry no year")


def europe_knockouts(picks):
    """A classic world's European cups (the Mod's careerworld: knockout cups, the real 1984-85 format --
    Champions' Cup 32, Cup Winners' Cup 32, UEFA Cup 64, two legs, a single final): their records (96/97's
    Cup Winners' Cup's shape, ids 0 / 1 / 2), the first season's clubs (each pack's first_europe, the
    holder's place the root country's), every country's places from the second season on (europe_places;
    the holders join, a place of their own: places + 1 = the cup's size)."""
    lists = {k: [] for k in KO_SIZES}
    places = []
    for code in sorted(picks):
        wc, picked = picks[code]
        pk = mod_pack(code)
        path = os.path.join(MOD, "packs", code.lower(), "clubs.csv")
        names = {r["key"]: r["name"] for r in csv.DictReader(open(path, encoding="utf-8"))}
        ordinal = {e["team"]["team_name"]: o for o, (e, _) in enumerate(picked)}
        for k, keys in (pk.get("first_europe") or {}).items():
            for key in keys:
                if names.get(key) not in ordinal:
                    sys.exit("%s first_europe %s: %s is not in the team file" % (code, k, key))
                lists[k].append((wc["number"], ordinal[names[key]], names[key]))
        ep = pk.get("europe_places") or {}
        places.append((wc["number"], ep.get("cc", 0), ep.get("cwc", 0), ep.get("uefa", 0), code))
    template = our_records("cups")["_cupWinnersCup"]
    cups = []
    for i, k in enumerate(("cc", "cwc", "uefa")):
        n = KO_SIZES[k]
        if len(lists[k]) != n:
            sys.exit("the first season's %s: %d clubs, the cup takes %d" % (k, len(lists[k]), n))
        if sum(p[1 + i] for p in places) + 1 != n:
            sys.exit("%s: the countries' places + the holder are %d, the cup takes %d"
                     % (k, sum(p[1 + i] for p in places) + 1, n))
        rounds = n.bit_length() - 1
        rec = copy.deepcopy(template)
        rec["id"] = "_worldEurope%s" % k.title()
        rec["comp"]["comp_id"] = i
        rec["teams"] = n
        rec["name"] = list(KO_NAMES[k])
        two = dict(template["round_rule_flags"][0])
        final = dict(template["round_rule_flags"][4])
        rec["round_rule_flags"] = [two] * (rounds - 1) + [final] + [{"legs": 0, "extra_time": 0, "penalties": 0}] * (6 - rounds)
        rec["team_seed_list"] = [{"country": c, "ordinal": o} for c, o, _ in lists[k]]
        cups.append(rec)
    counts["European cups (knockouts, 32/32/64)"] += 3
    return {"cups": cups, "places": places, "lists": lists}


def world_lists_classic(news, numbers):
    """A classic world's continent lists (the picker's; its countries alone, in their names' order) and
    its season end's countries (96/97's order, the new ones after)."""
    regions96, season96 = our_lists()
    names = {c["number"]: c["name"].replace("_", " ") for c in json.load(open(os.path.join(
        BASE, "competitions", "countries.json"), encoding="utf-8"))["countries"]}
    for wc in news:
        names[wc["number"]] = wc["name"]
    for number, rename in RENAMED_COUNTRIES.items():
        names[number] = rename[1]
    regions = {r: [] for r in regions96}
    for wc in news:
        regions[wc["region"]].append(wc["number"])
    for r, lst in regions96.items():
        regions[r] += [n for n in lst if n in numbers]
    for r in regions:
        regions[r].sort(key=lambda n: names.get(n, ""))
    season = [n for n in season96 if n in numbers] + [wc["number"] for wc in news]
    return regions, season


def national_files():
    """The era's national teams (the Mod's TEAM.180-185, as 080-085: national/NATnn.json), each in our
    form, over 96/97's national files (teams/EUROPE.json ..., by the overlay)."""
    folder = os.path.join(MOD, "national")
    if not os.path.isdir(folder):
        return 0
    ours = {c["number"]: os.path.splitext(os.path.basename(c["team_file"]))[0]
            for c in json.load(open(os.path.join(BASE, "competitions", "countries.json"),
                                    encoding="utf-8"))["countries"] if 80 <= c["number"] <= 85}
    n = 0
    for number in range(80, 86):
        path = os.path.join(folder, "NAT%d.json" % number)
        if not os.path.exists(path):
            continue
        mod = json.load(open(path, encoding="utf-8"))
        base = json.load(open(os.path.join(BASE, "teams", ours[number] + ".json"), encoding="utf-8"))
        teams = []
        for i, e in enumerate(mod["teams"]):
            home = collections.Counter(p["nationality"] for p in e["players"]).most_common(1)[0][0]
            t = team(e, number, i, i, e["team"]["league"] & 255, home)
            teams.append(t)
        out = copy.copy(base)
        out["country"], out["teams"], out["count"] = number, teams, len(teams)
        write_team_file(out, ours[number])
        n += len(teams)
    counts["national teams (the era's)"] += n
    return n


def main_classic(cfg):
    global CUP_ONLY_CLUBS, COUNTRY_ALIASES, RENAMED_COUNTRIES, NAT_TODAY, NEW_COUNTRY_NUMBERS
    CUP_ONLY_CLUBS = True
    COUNTRY_ALIASES = dict(cfg["aliases"])
    RENAMED_COUNTRIES = dict(cfg["renamed"])
    NAT_TODAY = {}
    NEW_COUNTRY_NUMBERS = dict(cfg["new"])
    NEW_LEAGUE_IDS.clear()
    NEW_LEAGUE_IDS.update(cfg["league_ids"])
    NEW_COMP_IDS.clear()
    NEW_COMP_IDS.update(cfg["comp_ids"])
    leagues = {"type": "leagues", "leagues": []}
    news, cups, picks, resized, playoffs, splits, groups = [], [], {}, [], [], [], []
    numbers = set()
    for wc in world_countries():
        pk = mod_pack(wc["code"])
        t, pk_picked = country_teams(wc)
        picks[wc["code"]] = (wc, pk_picked)
        if wc["new"]:
            wc["base"] = file_name(wc["name"])
            wc["region"] = CONTINENTS[pk["continent"]][1]
            news.append(wc)
        write_team_file(t, wc["base"])
        leagues["leagues"].append(country_league(wc, pk, pk_picked))
        cups += country_cups(wc, pk, pk_picked)
        CUP_CLUBS.append((wc["number"], [(o, d) for o, (_, d) in enumerate(pk_picked) if d is not None]))
        resized.append((wc["number"], t["count"]))
        numbers.add(wc["number"])
        counts["countries imported"] += 1
    global NATIONALS
    NATIONALS = national_competitions(world_countries())
    for rec in leagues["leagues"]:
        rec.pop("playoff_links", None)
        rec.pop("promotion_link_data", None)
    leagues["count"] = len(leagues["leagues"])
    write(os.path.join(WORLD, "competitions", "leagues.json"), leagues)
    national_files()
    for sub, pattern in (("teams", r".*\.json"), ("data", r"TEAM\.\d{3}")):
        folder = os.path.join(WORLD, sub)
        for f in sorted(os.listdir(folder)):
            path = os.path.abspath(os.path.join(folder, f))
            if re.fullmatch(pattern, f) and path not in WRITTEN:
                os.remove(path)
                print("removed", os.path.relpath(path, REPO), "(an earlier run's)")
    write_pool()
    fingerprint = world_fingerprint()
    with open(os.path.join(WORLD, "WORLD.ini"), "w", newline="\n") as f:
        f.write("; A world's data for OpenSWOS -- written by scripts/world_import.py; the package\n"
                "; (scripts/make_world_package.sh) carries it, OpenSWOS Setup installs it.\n"
                "tag = %s\nname = %s\nfingerprint = %s\n" % (TAG, cfg["name"], fingerprint))
    global world_lists
    regions_seasons = world_lists_classic(news, numbers)
    world_lists = lambda _news: regions_seasons            # (world_data_c's lists: the world's alone)
    with open(DATA_C, "w") as f:
        f.write(world_data_c(TAG, leagues, resized, groups, playoffs, [], cups, None, news, splits,
                             None, None, (), (), (), squad_numbers(), fingerprint, (),
                             europe_knockouts(picks)))
    print("wrote %s (data %s)" % (os.path.relpath(DATA_C, REPO), fingerprint))
    for what, n in sorted(counts.items()):
        print("  %-52s %d" % (what, n))


def main():
    global WORLD, MOD, DATA_C
    import argparse
    ap = argparse.ArgumentParser(description="World 2026-27 from the SWOS 96/97 Mod's data")
    ap.add_argument("--mod", help="the Mod's data (default: <out>/mod)")
    ap.add_argument("--out", help="the world's folder (default: bin/data_json/worlds/2627)")
    ap.add_argument("--data-c", help="the baked tables (default: src/world_data.c; another world's "
                                     "src/world_data_<tag>.c)")
    ap.add_argument("--tag", default="2627", help="the world: 2627 (World 2026-27) or a classic one "
                    "(%s)" % ", ".join(sorted(CLASSIC_WORLDS)))
    a = ap.parse_args()
    global TAG
    if a.tag != "2627":
        if a.tag not in CLASSIC_WORLDS:
            sys.exit("no world %s (CLASSIC_WORLDS)" % a.tag)
        TAG = a.tag
        WORLD = os.path.join(REPO, "bin", "data_json", "worlds", TAG)
        DATA_C = os.path.join(REPO, "src", "world_data_%s.c" % TAG)
        for sub in ("teams", "data", "competitions"):
            os.makedirs(os.path.join(WORLD, sub), exist_ok=True)
    if a.out:
        WORLD = os.path.abspath(a.out)
        for sub in ("teams", "data", "competitions"):
            os.makedirs(os.path.join(WORLD, sub), exist_ok=True)
    MOD = os.path.abspath(a.mod) if a.mod else os.path.join(WORLD, "mod")
    if a.data_c:
        DATA_C = os.path.abspath(a.data_c)
    if not os.path.isdir(MOD):
        sys.exit("no %s: the Mod's data (Davide's private copies) is not here" % os.path.relpath(MOD, REPO))
    if TAG != "2627":
        return main_classic(CLASSIC_WORLDS[TAG])
    import world_conti                  # (its conti/ is the --mod folder's, not always the world's copy)
    world_conti.DATA = os.path.join(MOD, "conti")
    (teams, second, picked), leagues = italy(), italian_league()
    write_team_file(teams, "ITALY")
    seconds = []
    if second:
        write_team_file(second, SECOND_FILES["ITA"][1])
        seconds.append((teams["teams"][0]["team"]["country_number"],) + SECOND_FILES["ITA"])
    country = teams["teams"][0]["team"]["country_number"]
    pools, news, splits, picks, proms, states = [], [], [], {}, [], []
    groups = [italian_groups(picked, country, leagues)]
    picks["ITA"] = ({"number": country}, picked)

    def add_pool(code, name, number, base):     # (home: as country_teams, 96/97's file's)
        home = home_nation(json.load(open(os.path.join(BASE, "teams", base + ".json"), encoding="utf-8")))
        pool, info = country_pool(code, name, number, home)
        if pool:
            write(os.path.join(WORLD, "teams", info["json"]), pool)
            pname, packed = team_file_binary(pool)
            open(os.path.join(WORLD, "data", pname.upper()), "wb").write(packed)
            WRITTEN.add(os.path.abspath(os.path.join(WORLD, "data", pname.upper())))
            pools.append(info)
        return info
    pool_info = add_pool("ITA", "Italy", country, "ITALY")
    resized = [(country, len(picked))]
    playoffs = [italian_playoffs(country, leagues, picked)]
    cups = italian_cups(picked, country)
    for wc in world_countries():
        if wc["code"] not in PLAIN and not wc["new"]:
            continue
        pk = mod_pack(wc["code"])
        t, pk_picked = country_teams(wc)
        picks[wc["code"]] = (wc, pk_picked)
        prom = promedio_history(wc, pk, pk_picked)
        if prom:
            proms.append((wc["number"], prom))
        if wc["new"]:           # (its team file's name, after country_teams: 96/97 has none)
            wc["base"] = file_name(wc["name"])
            wc["region"] = CONTINENTS[pk["continent"]][1]
            news.append(wc)
        write_team_file(t, wc["base"])
        leagues["leagues"].append(country_league(wc, pk, pk_picked))
        po = country_playoffs(wc, pk, pk_picked)
        if po:
            playoffs.append(po)
        cups += country_cups(wc, pk, pk_picked)
        splits += [(wc["number"], d, tb) for d, tb in country_splits(wc, pk, pk_picked)]
        grp = country_groups(wc, pk, pk_picked, leagues["leagues"][-1])
        if grp:
            groups.append(grp)
        if not wc["new"]:
            add_pool(wc["code"], wc["name"].title().replace(" ", ""), wc["number"], wc["base"])
        sts = country_states(wc, pk, pk_picked, t)
        if sts:
            pools.append(sts[0])
            states.append((wc["number"], sts[1], sts[2], sts[3], sts[4], sts[5]))
        resized.append((wc["number"], t["count"]))
        counts["countries imported"] += 1
    for rec in leagues["leagues"]:          # (the world's play-offs are the pack's: no 96/97 links)
        if rec["id"] != "_italianLeague":
            rec.pop("playoff_links", None)
            rec.pop("promotion_link_data", None)
    leagues["count"] = len(leagues["leagues"])
    write(os.path.join(WORLD, "competitions", "leagues.json"), leagues)
    guests = guest_team_files()
    stadiums(picks)
    bteams(picks)
    # A country no longer imported keeps no file of an earlier run's: its 96/97 one is read.
    for sub, pattern in (("teams", r".*\.json"), ("data", r"TEAM\.\d{3}")):
        folder = os.path.join(WORLD, sub)
        for f in sorted(os.listdir(folder)):
            path = os.path.abspath(os.path.join(folder, f))
            if re.fullmatch(pattern, f) and path not in WRITTEN:
                os.remove(path)
                print("removed", os.path.relpath(path, REPO), "(an earlier run's)")
    write_pool()
    fingerprint = world_fingerprint()
    with open(os.path.join(WORLD, "WORLD.ini"), "w", newline="\n") as f:
        f.write("; A world's data for OpenSWOS -- written by scripts/world_import.py; the package\n"
                "; (scripts/make_world_package.sh) carries it, OpenSWOS Setup installs it.\n"
                "tag = 2627\nname = World 2026-27\nfingerprint = %s\n" % fingerprint)
    with open(DATA_C, "w") as f:
        f.write(world_data_c("2627", leagues, resized,
                             groups,
                             playoffs, pools, cups, italian_cupd(picked, country, None), news, splits,
                             europe(picks), conti_spec(picks), guests, proms, states, squad_numbers(), fingerprint,
                             seconds, supercups=supercups(picks)))
    print("wrote %s (data %s)" % (os.path.relpath(DATA_C, REPO), fingerprint))
    for what, n in sorted(counts.items()):
        print("  %-52s %d" % (what, n))


if __name__ == "__main__":
    main()
