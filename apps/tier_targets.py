#!/usr/bin/env python3
"""Generate the TierTargets table of src/ArenaBotStats.cpp.

Reads AzerothCore's item_template dump and, for every arena season and stat
kit, sums the template stats of a full PvP honor kit: the 5-piece set, offset
waist/feet/wrists, neck, cloak, two rings and weapons. Trinkets, gems,
enchants and set bonuses are left out. Prints the C++ initializer to stdout.

Usage (from the AzerothCore root):
    python modules/mod-arena-bot-stats/apps/tier_targets.py \
        data/sql/base/db_world/item_template.sql

Rules, so the numbers can be checked:
- Items are "<Season> Gladiator's ..." with item level >= 187, usable by the
  kit's class (AllowableClass) and, for armor slots, of its armor type.
- In each slot the lowest item level of that season is used (the honor
  version, not the rating-gated one), then the best-scoring item for the kit.
- Savage has no offset pieces, neck, cloak or rings: those slots fall back to
  Hateful items.
- Attack power is "AP-equivalent": item AP plus strength and agility times
  the kit's factors, the same factors as KitApFactors in the C++ file.
"""

import re
import sys

SEASONS = ["Savage", "Hateful", "Deadly", "Furious", "Relentless", "Wrathful"]
FALLBACK = {"Savage": "Hateful"}
MIN_ITEM_LEVEL = 187

# ITEM_MOD_* stat types
AGI, STR, STA, RES, AP, SP = 3, 4, 7, 35, 38, 45

CLOTH, LEATHER, MAIL, PLATE = 1, 2, 3, 4

# Same order as enum class Kit in the C++ file.
# name, class id used to pick items, armor subclass, weapon layout,
# (strength, agility) AP factors, caster
KITS = [
    ("PlateMelee", 1, PLATE, "2h", (2, 0), False),
    ("Rogue", 4, LEATHER, "dual", (1, 1), False),
    ("EnhShaman", 7, MAIL, "dual", (1, 1), False),
    ("FeralDruid", 11, LEATHER, "2h", (2, 1), False),
    ("Hunter", 3, MAIL, "hunter", (0, 1), False),
    ("ClothCaster", 8, CLOTH, "staff_wand", (0, 0), True),
    ("LeatherCaster", 11, LEATHER, "staff", (0, 0), True),
    ("MailCaster", 7, MAIL, "main_off", (0, 0), True),
    ("PlateCaster", 2, PLATE, "main_off", (0, 0), True),
]

# InventoryType values per armor slot (chest has two: chest and robe)
ARMOR_SLOTS = [
    ("head", (1,)), ("shoulder", (3,)), ("chest", (5, 20)),
    ("waist", (6,)), ("legs", (7,)), ("feet", (8,)),
    ("wrist", (9,)), ("hands", (10,)),
]

INSERT = "INSERT INTO `item_template` VALUES"


def parse_rows(text, start):
    """Yield the value lists of one INSERT statement starting at start."""
    i = start
    n = len(text)
    while i < n:
        while text[i] in " \r\n\t,":
            i += 1
        if text[i] != "(":
            return
        i += 1
        values, cur, quoted = [], [], False
        while True:
            c = text[i]
            if quoted:
                if c == "\\":
                    cur.append(text[i + 1])
                    i += 2
                    continue
                if c == "'":
                    quoted = False
                else:
                    cur.append(c)
            elif c == "'":
                quoted = True
            elif c == ",":
                values.append("".join(cur))
                cur = []
            elif c == ")":
                values.append("".join(cur))
                i += 1
                break
            else:
                cur.append(c)
            i += 1
        yield values


def load_items(path):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    header = text[text.index("CREATE TABLE `item_template`"):]
    header = header[:header.index("PRIMARY KEY")]
    columns = re.findall(r"^\s+`(\w+)` ", header, re.M)
    col = {name: n for n, name in enumerate(columns)}

    items = []
    pos = text.find(INSERT)
    while pos >= 0:
        for values in parse_rows(text, pos + len(INSERT)):
            name = values[col["name"]]
            if "Gladiator's" not in name:
                continue
            stats = {}
            for k in range(1, 11):
                stat = int(values[col["stat_type%d" % k]])
                if stat:
                    value = int(values[col["stat_value%d" % k]])
                    stats[stat] = stats.get(stat, 0) + value
            items.append({
                "name": name,
                "class": int(values[col["class"]]),
                "subclass": int(values[col["subclass"]]),
                "inv": int(values[col["InventoryType"]]),
                "level": int(values[col["ItemLevel"]]),
                "classes": int(values[col["AllowableClass"]]),
                "stats": stats,
            })
        pos = text.find(INSERT, pos + 1)
    return items


def kit_score(stats, factors, caster):
    score = stats.get(RES, 0) + stats.get(STA, 0)
    if caster:
        return score + stats.get(SP, 0)
    return (score + stats.get(AP, 0) + factors[0] * stats.get(STR, 0)
            + factors[1] * stats.get(AGI, 0))


def season_pool(items, season, class_id):
    mask = 1 << (class_id - 1)
    prefix = season + " Gladiator's"
    return [it for it in items
            if it["name"].startswith(prefix)
            and it["level"] >= MIN_ITEM_LEVEL
            and (it["classes"] == -1 or it["classes"] & mask)]


def kit_totals(items, season, kit):
    name, class_id, armor, weapons, factors, caster = kit
    pools = [season_pool(items, season, class_id)]
    if season in FALLBACK:
        pools.append(season_pool(items, FALLBACK[season], class_id))

    def pick(match, what):
        for pool in pools:
            found = [it for it in pool if match(it)]
            if found:
                lowest = min(it["level"] for it in found)
                found = [it for it in found if it["level"] == lowest]
                return max(found,
                           key=lambda it: kit_score(it["stats"], factors,
                                                    caster))
        raise SystemExit("%s %s: no item for %s" % (season, name, what))

    def weapon(*inv_types):
        return lambda it: it["class"] == 2 and it["inv"] in inv_types

    def weapon_subclass(subclass):
        return lambda it: it["class"] == 2 and it["subclass"] == subclass

    picks = []
    for slot, inv_types in ARMOR_SLOTS:
        picks.append(pick(lambda it, t=inv_types: it["class"] == 4
                          and it["subclass"] == armor and it["inv"] in t,
                          slot))
    picks.append(pick(lambda it: it["inv"] == 2, "neck"))
    picks.append(pick(lambda it: it["inv"] == 16, "cloak"))
    ring = pick(lambda it: it["inv"] == 11, "ring")
    picks += [ring, ring]

    if weapons == "2h":
        picks.append(pick(weapon(17), "two-hand"))
    elif weapons == "dual":
        picks.append(pick(weapon(13, 21), "main hand"))
        picks.append(pick(weapon(13, 22), "off hand"))
    elif weapons == "hunter":
        picks.append(pick(weapon(17), "two-hand"))
        picks.append(pick(weapon(15, 26), "ranged"))
    elif weapons in ("staff", "staff_wand"):
        picks.append(pick(weapon_subclass(10), "staff"))
        if weapons == "staff_wand":
            picks.append(pick(weapon_subclass(19), "wand"))
    elif weapons == "main_off":
        picks.append(pick(weapon(13, 21), "main hand"))
        picks.append(pick(lambda it: it["inv"] in (14, 23), "off-hand"))

    total = {}
    for it in picks:
        for stat, value in it["stats"].items():
            total[stat] = total.get(stat, 0) + value

    ap = (total.get(AP, 0) + factors[0] * total.get(STR, 0)
          + factors[1] * total.get(AGI, 0))
    sp = total.get(SP, 0) if caster else 0
    return total.get(RES, 0), total.get(STA, 0), ap if not caster else 0, sp


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    items = load_items(sys.argv[1])

    lines = ["    {{"]
    for season in SEASONS:
        lines.append("        // " + season)
        lines.append("        {{")
        for kit in KITS:
            row = "            { %4d, %4d, %4d, %4d },"
            row %= kit_totals(items, season, kit)
            if season == SEASONS[0]:
                row += " // " + kit[0]
            lines.append(row)
        lines.append("        }},")
    lines.append("    }};")
    # LF on every platform, so the output pastes into the LF-only source.
    sys.stdout.buffer.write(("\n".join(lines) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
