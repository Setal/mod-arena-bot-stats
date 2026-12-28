#!/usr/bin/env python3
"""Generate src/ArenaBotStatsTargets.h of mod-arena-bot-stats.

Reads AzerothCore's item_template dump and, for every arena season and spec,
sums the raw template stats of a full PvP honor kit: the 5-piece set, offset
waist/feet/wrists, neck, cloak, two rings, weapons and, where the class has
one, a ranged weapon or shield. Every ITEM_MOD is kept as it is on the item
(no strength/agility -> attack power conversion: the core does that when the
bonus is applied), plus armor split into base and bonus armor the way
Player::_ApplyItemBonuses splits it. Trinkets, relics, gems, enchants and set
bonuses are left out. Weapon damage goes in a table of its own: the DPS of every
weapon type per season.

Writes the whole header (do not edit it by hand) and prints a review report:
per season and spec, the item picked for every slot and the stat totals, then
the weapon DPS per season.

Usage (from the AzerothCore root):
    python modules/mod-arena-bot-stats/apps/tier_targets.py [item_template.sql]
        [--out PATH] [--check]

    item_template.sql  defaults to data/sql/base/db_world/item_template.sql
    --out PATH         header to write, default src/ArenaBotStatsTargets.h of
                       this module
    --check            write nothing; exit 1 if the header on disk differs
                       from what would be generated

Rules, so the numbers can be checked:
- Items are "<Season> Gladiator's ..." with item level >= 187, no level
  scaling, and usable by the spec's class (AllowableClass).
- The 5 set pieces are the spec's set ("Gladiator's <Set> ..."), all of the
  same itemset.
- Every other slot has an ordered list of name preferences (for example
  Victory = hit before Triumph = crit for melee jewelry). The first preference
  with a match wins; within it, the lowest item level of the season (the honor
  version, not the rating-gated one).
- Savage has no offset pieces, neck, cloak or rings: those slots fall back to
  Hateful items.
- Wrathful+ and Wrathful++ are imaginary tiers with no items of their own: the
  Wrathful totals raised once and twice by about half the step between the last
  two real seasons: 10% on every stat, 4% on armor and 8% on weapon DPS.
- Weapon DPS is taken from the weapons of the kits listed in WEAPON_TYPES.
"""

import argparse
import os
import re
import sys

SEASONS = ["Savage", "Hateful", "Deadly", "Furious", "Relentless", "Wrathful"]
FALLBACK = {"Savage": "Hateful"}
# Imaginary tiers above the last real season: enum name, display name, number
# of growth steps on top of the Wrathful totals.
IMAGINARY_BASE = "Wrathful"
IMAGINARY = [("WrathfulPlus", "Wrathful+", 1),
             ("WrathfulPlusPlus", "Wrathful++", 2)]
# Growth per step in percent: about half of what was measured from Relentless to
# Wrathful (20% stats, 7% armor, 15% melee weapon DPS). The full step made bots,
# healers above all, too hard for players in real gear.
STAT_GROWTH = 10
ARMOR_GROWTH = 4
WEAPON_GROWTH = 8
# Same order as enum class Season in src/ArenaBotStatsDefs.h.
TIERS = SEASONS + [name for name, _, _ in IMAGINARY]
MIN_ITEM_LEVEL = 187

HERE = os.path.dirname(os.path.abspath(__file__))
MODULE_ROOT = os.path.dirname(HERE)
AC_ROOT = os.path.dirname(os.path.dirname(MODULE_ROOT))
DEFAULT_INPUT = os.path.join(AC_ROOT, "data", "sql", "base", "db_world",
                             "item_template.sql")
DEFAULT_OUT = os.path.join(MODULE_ROOT, "src", "ArenaBotStatsTargets.h")

# Must match the limit in src/ArenaBotStatsDefs.h.
MAX_TARGET_STATS = 16

# ItemModType names (src/server/game/Entities/Item/ItemTemplate.h).
ITEM_MODS = {
    0: "ITEM_MOD_MANA", 1: "ITEM_MOD_HEALTH", 3: "ITEM_MOD_AGILITY",
    4: "ITEM_MOD_STRENGTH", 5: "ITEM_MOD_INTELLECT", 6: "ITEM_MOD_SPIRIT",
    7: "ITEM_MOD_STAMINA", 12: "ITEM_MOD_DEFENSE_SKILL_RATING",
    13: "ITEM_MOD_DODGE_RATING", 14: "ITEM_MOD_PARRY_RATING",
    15: "ITEM_MOD_BLOCK_RATING", 16: "ITEM_MOD_HIT_MELEE_RATING",
    17: "ITEM_MOD_HIT_RANGED_RATING", 18: "ITEM_MOD_HIT_SPELL_RATING",
    19: "ITEM_MOD_CRIT_MELEE_RATING", 20: "ITEM_MOD_CRIT_RANGED_RATING",
    21: "ITEM_MOD_CRIT_SPELL_RATING", 22: "ITEM_MOD_HIT_TAKEN_MELEE_RATING",
    23: "ITEM_MOD_HIT_TAKEN_RANGED_RATING",
    24: "ITEM_MOD_HIT_TAKEN_SPELL_RATING",
    25: "ITEM_MOD_CRIT_TAKEN_MELEE_RATING",
    26: "ITEM_MOD_CRIT_TAKEN_RANGED_RATING",
    27: "ITEM_MOD_CRIT_TAKEN_SPELL_RATING", 28: "ITEM_MOD_HASTE_MELEE_RATING",
    29: "ITEM_MOD_HASTE_RANGED_RATING", 30: "ITEM_MOD_HASTE_SPELL_RATING",
    31: "ITEM_MOD_HIT_RATING", 32: "ITEM_MOD_CRIT_RATING",
    33: "ITEM_MOD_HIT_TAKEN_RATING", 34: "ITEM_MOD_CRIT_TAKEN_RATING",
    35: "ITEM_MOD_RESILIENCE_RATING", 36: "ITEM_MOD_HASTE_RATING",
    37: "ITEM_MOD_EXPERTISE_RATING", 38: "ITEM_MOD_ATTACK_POWER",
    39: "ITEM_MOD_RANGED_ATTACK_POWER", 41: "ITEM_MOD_SPELL_HEALING_DONE",
    42: "ITEM_MOD_SPELL_DAMAGE_DONE", 43: "ITEM_MOD_MANA_REGENERATION",
    44: "ITEM_MOD_ARMOR_PENETRATION_RATING", 45: "ITEM_MOD_SPELL_POWER",
    46: "ITEM_MOD_HEALTH_REGEN", 47: "ITEM_MOD_SPELL_PENETRATION",
    48: "ITEM_MOD_BLOCK_VALUE",
}
# Folded like the core applies them: crit taken rating is resilience.
ALIASES = {34: 35}
MAX_ITEM_MOD = 49
STAT_ARMOR_BASE = MAX_ITEM_MOD
STAT_ARMOR_BONUS = MAX_ITEM_MOD + 1
STAT_NAMES = dict(ITEM_MODS)
STAT_NAMES[STAT_ARMOR_BASE] = "STAT_ARMOR_BASE"
STAT_NAMES[STAT_ARMOR_BONUS] = "STAT_ARMOR_BONUS"
SP = 45

ITEM_CLASS_WEAPON, ITEM_CLASS_ARMOR = 2, 4
CLOTH, LEATHER, MAIL, PLATE, SHIELD = 1, 2, 3, 4, 6
BASE_ARMOR_SUBCLASSES = (CLOTH, LEATHER, MAIL, PLATE, SHIELD)

# Weapon subclasses
AXE, AXE2, BOW, GUN, MACE, MACE2, POLEARM, SWORD, SWORD2 = 0, 1, 2, 3, 4, 5, 6, 7, 8
STAFF, FIST, DAGGER, THROWN, CROSSBOW, WAND = 10, 13, 15, 16, 18, 19

WARRIOR, PALADIN, HUNTER, ROGUE, PRIEST, DK, SHAMAN, MAGE, WARLOCK, DRUID = (
    1, 2, 3, 4, 5, 6, 7, 8, 9, 11)

# Set piece slots: InventoryType values (chest has two: chest and robe).
SET_SLOTS = [("head", (1,)), ("shoulder", (3,)), ("chest", (5, 20)),
             ("legs", (7,)), ("hands", (10,))]
OFFSET_SLOTS = [("waist", (6,)), ("feet", (8,)), ("wrist", (9,))]


def weapon(inv_types, subclasses, caster=None):
    """Weapon slot predicate. caster True/False requires/forbids spell power."""
    def match(it):
        if it["class"] != ITEM_CLASS_WEAPON or it["inv"] not in inv_types:
            return False
        if it["subclass"] not in subclasses:
            return False
        if caster is not None and (SP in it["stats"]) != caster:
            return False
        return True
    return match


def shield(it):
    return it["class"] == ITEM_CLASS_ARMOR and it["subclass"] == SHIELD


TWO_HAND_PLATE = weapon((17,), (AXE2, MACE2, POLEARM, SWORD2))
THROWN_WEAPON = weapon((25,), (THROWN,))
MAIN_HAND = (13, 21)
OFF_HAND = (13, 22)

# Weapon layouts: (slot label, predicate, name preferences).
LAYOUTS = {
    "warrior_2h": [("two-hand", TWO_HAND_PLATE, None),
                   ("thrown", THROWN_WEAPON, None)],
    "warrior_shield": [
        ("main hand", weapon(MAIN_HAND, (AXE, MACE, SWORD), False), None),
        ("shield", shield, ["Shield Wall"]),
        ("thrown", THROWN_WEAPON, None)],
    "plate_2h": [("two-hand", TWO_HAND_PLATE, None)],
    "paladin_shield": [
        ("main hand", weapon(MAIN_HAND, (AXE, MACE, SWORD), False), None),
        ("shield", shield, ["Shield Wall"])],
    "paladin_holy": [
        ("main hand", weapon(MAIN_HAND, (MACE,), True), ["Gavel"]),
        ("shield", shield, ["Redoubt"])],
    "rogue": [
        ("main hand", weapon(MAIN_HAND, (DAGGER, SWORD, MACE, FIST), False),
         None),
        ("off hand", weapon(OFF_HAND, (DAGGER, SWORD, MACE, FIST), False),
         None),
        ("thrown", THROWN_WEAPON, None)],
    "hunter": [
        ("two-hand", weapon((17,), (AXE2, POLEARM, SWORD2)), None),
        ("ranged", weapon((15, 26), (BOW, GUN, CROSSBOW)), None)],
    "shaman_enh": [
        ("main hand", weapon(MAIN_HAND, (AXE, MACE, FIST), False), None),
        ("off hand", weapon(OFF_HAND, (AXE, MACE, FIST), False), None)],
    "shaman_ele": [
        ("main hand", weapon(MAIN_HAND, (MACE, DAGGER), True), ["Spellblade"]),
        ("shield", shield, ["Barrier"])],
    "shaman_resto": [
        ("main hand", weapon(MAIN_HAND, (MACE, DAGGER), True), ["Gavel"]),
        ("shield", shield, ["Redoubt"])],
    "druid_feral": [("staff", weapon((17,), (STAFF,), False), None)],
    "druid_balance": [("staff", weapon((17,), (STAFF,), True),
                       ["Focus Staff"])],
    "druid_resto": [("staff", weapon((17,), (STAFF,), True),
                     ["Energy Staff"])],
    # The Grimoire (spell penetration) needs main hand + off-hand; cloth DPS
    # stays on staff + wand because the staff carries the hit rating.
    "cloth_dps": [("staff", weapon((17,), (STAFF,), True), ["Focus Staff"]),
                  ("wand", weapon((26,), (WAND,)), ["Piercing Touch"])],
    "cloth_heal": [("staff", weapon((17,), (STAFF,), True),
                    ["Energy Staff"]),
                   ("wand", weapon((26,), (WAND,)), ["Baton of Light"])],
}

# Name preferences for the non-set slots, by role. Rings come in only two
# variants per season (melee and caster, crit in some seasons and hit in
# others), so healers wear the caster ring.
MELEE = {"offset": ["Triumph"], "jewel": ["Victory", "Triumph"],
         "ring": ["Victory", "Triumph"]}
CASTER = {"offset": ["Dominance"], "jewel": ["Ascendancy", "Dominance"],
          "ring": ["Ascendancy", "Dominance"]}
# Holy Paladin, Resto Shaman: MP5 pieces.
HEAL_MP5 = {"offset": ["Salvation"], "jewel": ["Salvation"],
            "ring": ["Dominance", "Ascendancy"]}
# Resto Druid, healing Priest: spirit pieces ("Salvation" is spirit on cloth
# and leather).
HEAL_SPIRIT = {"offset": ["Salvation"], "jewel": ["Deliverance", "Salvation"],
               "ring": ["Dominance", "Ascendancy"]}

# Same order as enum class Spec in src/ArenaBotStatsDefs.h.
# name, class, set word, armor subclass, jewelry/offset role, weapon layout
SPECS = [
    ("WarriorDps", WARRIOR, "Plate", PLATE, MELEE, "warrior_2h"),
    ("WarriorProt", WARRIOR, "Plate", PLATE, MELEE, "warrior_shield"),
    ("DeathKnight", DK, "Dreadplate", PLATE, MELEE, "plate_2h"),
    ("PaladinRet", PALADIN, "Scaled", PLATE, MELEE, "plate_2h"),
    ("PaladinProt", PALADIN, "Scaled", PLATE, MELEE, "paladin_shield"),
    ("PaladinHoly", PALADIN, "Ornamented", PLATE, HEAL_MP5, "paladin_holy"),
    ("Rogue", ROGUE, "Leather", LEATHER, MELEE, "rogue"),
    ("Hunter", HUNTER, "Chain", MAIL, MELEE, "hunter"),
    ("ShamanEle", SHAMAN, "Mail", MAIL, CASTER, "shaman_ele"),
    ("ShamanEnh", SHAMAN, "Linked", MAIL, MELEE, "shaman_enh"),
    ("ShamanResto", SHAMAN, "Ringmail", MAIL, HEAL_MP5, "shaman_resto"),
    ("DruidBalance", DRUID, "Wyrmhide", LEATHER, CASTER, "druid_balance"),
    ("DruidFeral", DRUID, "Dragonhide", LEATHER, MELEE, "druid_feral"),
    ("DruidResto", DRUID, "Kodohide", LEATHER, HEAL_SPIRIT, "druid_resto"),
    ("PriestShadow", PRIEST, "Satin", CLOTH, CASTER, "cloth_dps"),
    ("PriestHeal", PRIEST, "Mooncloth", CLOTH, HEAL_SPIRIT, "cloth_heal"),
    ("Mage", MAGE, "Silk", CLOTH, CASTER, "cloth_dps"),
    ("Warlock", WARLOCK, "Felweave", CLOTH, CASTER, "cloth_dps"),
]

# Same order as enum class WeaponType in src/ArenaBotStatsDefs.h.
# name, spec and slot label of the kit weapon that sets the DPS. All weapons of
# a type have the same DPS within a season, so one kit stands for all specs.
WEAPON_TYPES = [
    ("OneHand", "WarriorProt", "main hand"),
    ("TwoHand", "WarriorDps", "two-hand"),
    ("Ranged", "Hunter", "ranged"),
    ("Thrown", "WarriorDps", "thrown"),
    ("FeralStaff", "DruidFeral", "staff"),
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


def add_armor(item, armor, armor_damage_modifier):
    """Split armor like the end of Player::_ApplyItemBonuses."""
    stats = item["stats"]
    if armor and armor_damage_modifier:
        armor -= int(armor_damage_modifier)
    if armor > 0:
        base = (item["class"] == ITEM_CLASS_ARMOR
                and item["subclass"] in BASE_ARMOR_SUBCLASSES)
        key = STAT_ARMOR_BASE if base else STAT_ARMOR_BONUS
        stats[key] = stats.get(key, 0) + armor
    if armor_damage_modifier > 0:
        stats[STAT_ARMOR_BONUS] = (stats.get(STAT_ARMOR_BONUS, 0)
                                   + int(armor_damage_modifier))


def weapon_dps(values, col):
    """Weapon DPS in hundredths, 0 for items without weapon damage."""
    delay = int(values[col["delay"]])
    if not delay:
        return 0
    damage = sum(float(values[col[name]]) for name in (
        "dmg_min1", "dmg_max1", "dmg_min2", "dmg_max2"))
    return round(damage * 50000 / delay)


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
            level = int(values[col["ItemLevel"]])
            if level < MIN_ITEM_LEVEL:
                continue
            # Level-scaling (heirloom style) items are not PvP kit pieces.
            if int(values[col["ScalingStatDistribution"]]):
                continue
            stats = {}
            for k in range(1, 11):
                stat = int(values[col["stat_type%d" % k]])
                value = int(values[col["stat_value%d" % k]])
                if stat and value:
                    stat = ALIASES.get(stat, stat)
                    stats[stat] = stats.get(stat, 0) + value
            item = {
                "entry": int(values[col["entry"]]),
                "name": name,
                "class": int(values[col["class"]]),
                "subclass": int(values[col["subclass"]]),
                "inv": int(values[col["InventoryType"]]),
                "level": level,
                "classes": int(values[col["AllowableClass"]]),
                "itemset": int(values[col["itemset"]]),
                "stats": stats,
                "dps": weapon_dps(values, col),
            }
            add_armor(item, int(values[col["armor"]]),
                      float(values[col["ArmorDamageModifier"]]))
            items.append(item)
        pos = text.find(INSERT, pos + 1)
    return items


def season_pool(items, season, class_id):
    mask = 1 << (class_id - 1)
    prefix = season + " Gladiator's "
    return [it for it in items
            if it["name"].startswith(prefix)
            and (it["classes"] == -1 or it["classes"] & mask)]


def suffix(it):
    return it["name"].split("Gladiator's ", 1)[1]


def kit_items(items, season, spec):
    """Return [(slot label, item)] for the spec's kit in that season."""
    name, class_id, set_word, armor, role, layout = spec
    pools = [season_pool(items, season, class_id)]
    if season in FALLBACK:
        pools.append(season_pool(items, FALLBACK[season], class_id))

    def pick(label, match, prefs):
        for pool in pools:
            found = [it for it in pool if match(it)]
            for pref in (prefs or [None]):
                cands = [it for it in found
                         if pref is None or pref in suffix(it)]
                if cands:
                    lowest = min(it["level"] for it in cands)
                    cands = [it for it in cands if it["level"] == lowest]
                    # Same-level variants left here are stat-identical skins
                    # (axe or sword); keep the choice stable.
                    return min(cands, key=lambda it: it["entry"])
        raise SystemExit("%s %s: no item for %s" % (season, name, label))

    picks = []
    set_prefix = "Gladiator's %s " % set_word
    for slot, inv_types in SET_SLOTS:
        picks.append((slot, pick(
            slot, lambda it, t=inv_types: it["class"] == ITEM_CLASS_ARMOR
            and it["subclass"] == armor and it["inv"] in t
            and set_prefix in it["name"], None)))
    sets = {it["itemset"] for _, it in picks}
    if len(sets) != 1:
        raise SystemExit("%s %s: set pieces span itemsets %s"
                         % (season, name, sorted(sets)))

    for slot, inv_types in OFFSET_SLOTS:
        picks.append((slot, pick(
            slot, lambda it, t=inv_types: it["class"] == ITEM_CLASS_ARMOR
            and it["subclass"] == armor and it["inv"] in t,
            role["offset"])))
    picks.append(("neck", pick("neck", lambda it: it["inv"] == 2,
                               role["jewel"])))
    picks.append(("cloak", pick("cloak", lambda it: it["inv"] == 16,
                                role["jewel"])))
    ring = pick("ring", lambda it: it["inv"] == 11, role["ring"])
    picks += [("ring", ring), ("ring", ring)]

    for label, match, prefs in LAYOUTS[layout]:
        picks.append((label, pick(label, match, prefs)))
    return picks


def kit_totals(picks):
    total = {}
    for _, it in picks:
        for stat, value in it["stats"].items():
            total[stat] = total.get(stat, 0) + value
    return {k: v for k, v in total.items() if v}


def season_weapon_dps(kits):
    """DPS in hundredths per WEAPON_TYPES entry, from one season's kits."""
    dps = []
    for name, spec, slot in WEAPON_TYPES:
        value = next(it["dps"] for label, it in kits[spec][0]
                     if label == slot)
        if not value:
            raise SystemExit("%s: %s weapon without damage" % (spec, name))
        dps.append(value)
    return dps


def grow_value(value, percent, steps):
    """Raise a value by a number of growth steps, rounded to nearest."""
    factor = (100 + percent) ** steps
    divisor = 100 ** steps
    return (2 * value * factor + divisor) // (2 * divisor)


def grow(total, steps):
    """Raise kit totals by a number of growth steps."""
    grown = {}
    for stat, value in total.items():
        armor = stat in (STAT_ARMOR_BASE, STAT_ARMOR_BONUS)
        grown[stat] = grow_value(value, ARMOR_GROWTH if armor else STAT_GROWTH,
                                 steps)
    return grown


def stat_label(stat):
    name = STAT_NAMES[stat]
    return name[len("ITEM_MOD_"):] if name.startswith("ITEM_MOD_") else name


def report(results, weapons):
    out = []
    for season in TIERS:
        for spec in SPECS:
            picks, total = results[season][spec[0]]
            out.append("-" * 78)
            out.append("%s %s" % (season, spec[0]))
            if not picks:
                out.append("  imaginary: raised %s totals" % IMAGINARY_BASE)
            for slot, it in picks:
                out.append("  %-9s %6d  ilvl %3d  %s" % (
                    slot, it["entry"], it["level"], it["name"]))
            out.append("  totals: " + ", ".join(
                "%s %d" % (stat_label(k), total[k]) for k in sorted(total)))
    out.append("-" * 78)
    out.append("Weapon DPS")
    for season in TIERS:
        out.append("  %-16s " % season + ", ".join(
            "%s %.2f" % (kind[0], dps / 100)
            for kind, dps in zip(WEAPON_TYPES, weapons[season])))
    return "\n".join(out) + "\n"


def wrap_pairs(pairs, indent, width=120):
    """Lay out "{ X, n }," pairs over lines no wider than width."""
    lines, cur = [], ""
    for pair in pairs:
        piece = pair + ","
        if cur and len(indent) + len(cur) + 1 + len(piece) > width:
            lines.append(indent + cur)
            cur = piece
        else:
            cur = cur + " " + piece if cur else piece
    if cur:
        lines.append(indent + cur)
    return lines


def render_header(results, weapons):
    widest = 0
    body = []
    titles = {name: "%s (imaginary: raised %s totals)" % (title, IMAGINARY_BASE)
              for name, title, _ in IMAGINARY}
    for season in TIERS:
        body.append("        // " + titles.get(season, season))
        body.append("        {{")
        for spec in SPECS:
            _, total = results[season][spec[0]]
            widest = max(widest, len(total))
            if len(total) > MAX_TARGET_STATS:
                raise SystemExit("%s %s: %d stat types, more than %d" % (
                    season, spec[0], len(total), MAX_TARGET_STATS))
            pairs = ["{ %s, %d }" % (STAT_NAMES[k], total[k])
                     for k in sorted(total)]
            body.append("            // " + spec[0])
            body.append("            { {{")
            body += wrap_pairs(pairs, " " * 16)
            body.append("            }}, %d }," % len(total))
        body.append("        }},")

    lines = [
        "/*",
        " * This file is part of the mod-arena-bot-stats module for"
        " AzerothCore. Released under GNU GPL v2 license,",
        " * redistribute/modify under version 2 of the License, or (at your"
        " option) any later version.",
        " */",
        "",
        "// Generated by apps/tier_targets.py from item_template. Do not edit:"
        " rerun the script instead.",
        "// Per season and spec: the raw template stats of a full PvP honor kit"
        " (the script lists the items).",
        "// Per season and weapon type: the DPS of that kit's weapons.",
        "",
        "#ifndef MOD_ARENA_BOT_STATS_TARGETS_H",
        "#define MOD_ARENA_BOT_STATS_TARGETS_H",
        "",
        "#include \"ArenaBotStatsDefs.h\"",
        "",
        "namespace ArenaBotStats",
        "{",
        "    // Order the table was generated in; checked against the enums"
        " below.",
        "    constexpr std::array<Season, %d> GeneratedSeasonOrder ="
        % len(TIERS),
        "    {",
    ]
    lines += ["        Season::%s," % s for s in TIERS]
    lines += [
        "    };",
        "",
        "    constexpr std::array<Spec, %d> GeneratedSpecOrder =" % len(SPECS),
        "    {",
    ]
    lines += ["        Spec::%s," % s[0] for s in SPECS]
    lines += [
        "    };",
        "",
        "    constexpr std::array<WeaponType, %d> GeneratedWeaponOrder ="
        % len(WEAPON_TYPES),
        "    {",
    ]
    lines += ["        WeaponType::%s," % w[0] for w in WEAPON_TYPES]
    lines += [
        "    };",
        "",
        "    constexpr std::size_t GeneratedMaxTargetStats = %d;" % widest,
        "",
        "    constexpr bool IsGeneratedOrderValid()",
        "    {",
        "        for (std::size_t i = 0; i < GeneratedSeasonOrder.size(); ++i)",
        "            if (GeneratedSeasonOrder[i] != Season(i))",
        "                return false;",
        "",
        "        for (std::size_t i = 0; i < GeneratedSpecOrder.size(); ++i)",
        "            if (GeneratedSpecOrder[i] != Spec(i))",
        "                return false;",
        "",
        "        for (std::size_t i = 0; i < GeneratedWeaponOrder.size(); ++i)",
        "            if (GeneratedWeaponOrder[i] != WeaponType(i))",
        "                return false;",
        "",
        "        return true;",
        "    }",
        "",
        "    static_assert(GeneratedSeasonOrder.size() =="
        " std::size_t(Season::Count), \"rerun apps/tier_targets.py\");",
        "    static_assert(GeneratedSpecOrder.size() =="
        " std::size_t(Spec::Count), \"rerun apps/tier_targets.py\");",
        "    static_assert(GeneratedWeaponOrder.size() =="
        " std::size_t(WeaponType::Count), \"rerun apps/tier_targets.py\");",
        "    static_assert(IsGeneratedOrderValid(),"
        " \"Season/Spec/WeaponType order differs"
        " from apps/tier_targets.py\");",
        "    static_assert(GeneratedMaxTargetStats <= MaxTargetStats,"
        " \"raise MaxTargetStats in ArenaBotStatsDefs.h\");",
        "",
        "    constexpr std::array<SeasonTargets, std::size_t(Season::Count)>"
        " TierTargets =",
        "    {{",
    ]
    lines += body
    lines += [
        "    }};",
        "",
        "    // Columns: " + ", ".join(w[0] for w in WEAPON_TYPES),
        "    constexpr std::array<WeaponDpsArray, std::size_t(Season::Count)>"
        " WeaponDpsTargets =",
        "    {{",
    ]
    lines += ["        {{ %s }}, // %s" % (
        ", ".join("%.2ff" % (dps / 100) for dps in weapons[season]),
        titles.get(season, season)) for season in TIERS]
    lines += [
        "    }};",
        "}",
        "",
        "#endif // MOD_ARENA_BOT_STATS_TARGETS_H",
    ]
    for line in lines:
        if len(line) > 120:
            raise SystemExit("generated line over 120 columns: " + line)
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input", nargs="?", default=DEFAULT_INPUT,
                        help="item_template.sql dump")
    parser.add_argument("--out", default=DEFAULT_OUT, help="header to write")
    parser.add_argument("--check", action="store_true",
                        help="only compare with the header on disk")
    args = parser.parse_args()

    items = load_items(args.input)
    results = {}
    for season in SEASONS:
        results[season] = {}
        for spec in SPECS:
            picks = kit_items(items, season, spec)
            results[season][spec[0]] = (picks, kit_totals(picks))
    for name, _, steps in IMAGINARY:
        results[name] = {
            spec[0]: ([], grow(results[IMAGINARY_BASE][spec[0]][1], steps))
            for spec in SPECS}

    weapons = {season: season_weapon_dps(results[season])
               for season in SEASONS}
    for name, _, steps in IMAGINARY:
        weapons[name] = [grow_value(dps, WEAPON_GROWTH, steps)
                         for dps in weapons[IMAGINARY_BASE]]

    header = render_header(results, weapons)

    if args.check:
        try:
            with open(args.out, encoding="utf-8", newline="") as f:
                current = f.read()
        except OSError:
            current = None
        if current != header:
            print("%s is out of date: rerun %s" % (args.out, sys.argv[0]),
                  file=sys.stderr)
            return 1
        print("%s is up to date" % args.out)
        return 0

    # LF on every platform, so the output matches the LF-only sources.
    with open(args.out, "w", encoding="utf-8", newline="\n") as f:
        f.write(header)
    sys.stdout.write(report(results, weapons))
    print("wrote %s" % args.out, file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
