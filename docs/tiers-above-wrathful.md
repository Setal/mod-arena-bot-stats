# Tiers above Wrathful

`ArenaBotStats.Season` takes two imaginary tiers above the last real season:
`7` (Wrathful+) and `8` (Wrathful++). They are for servers where bots in
Wrathful stats are not hard enough. This page records how their numbers were
worked out and what was decided.

With `ArenaBotStats.RatingScaling` enabled, highly rated bot teams can reach
these tiers from a lower configured season too. See
[rating-scaling.md](rating-scaling.md).

## What the data shows

Kit totals from Relentless to Wrathful, measured from `item_template` with
`apps/tier_targets.py`:

- Primary stats, stamina, resilience, attack power, spell power and MP5 grew
  by 19-22%.
- Armor on armor pieces grew by about 7%.
- Weapon DPS grew by 15% on melee and thrown weapons and by 20% on bows, guns
  and crossbows.
- Hit and crit do not follow a trend: jewelry comes with hit in some seasons
  and crit in others, so hit fell by 19-40% while crit rose by 41-55%
  (healers lost all their hit).

## Method

Take the Wrathful totals of each spec and raise them per step by 20%, armor by
7%, rounded to the nearest whole number. Weapon DPS is raised by 15%. Wrathful+ is one step. Wrathful++ is
two steps, compounded.

| Season | Name | Every stat except armor | Armor | Weapon DPS | Arms Warrior strength | Two-hander DPS |
| --- | --- | --- | --- | --- | --- | --- |
| `6` | Wrathful | - | - | - | 1017 | 295 |
| `7` | Wrathful+ | +20% | +7% | +15% | 1220 | 339 |
| `8` | Wrathful++ | +44% | +14% | +32% | 1464 | 390 |

## Decisions

| Decision | Why | Not chosen |
| --- | --- | --- |
| Two tiers above Wrathful | Room for a harder challenge, in two sizes | One tier only, as first planned |
| The default is `5` (Relentless) | One tier below the last real season, so rating scaling has room to add tiers. The imaginary tiers stay opt-in: they need a higher season or rating scaling | `6` (Wrathful), the default before rating scaling |
| +20% per step | Same size as the last real season step | +10% / +20%, +30% / +60% |
| Every stat grows | The tiers behave like real new seasons | All except resilience; offense only |
| Armor grows by 7% per step | Its real rate, about a third of the other stats | The same 20% as the rest |
| Weapon DPS grows by 15% per step | Its real rate for melee weapons. Wrathful+ two-handers stay just under Shadowmourne (344 DPS). One rate for all weapons is simpler and limits hunter burst | The same 20% as the stats: too big a jump; 20% for ranged only |
| Names Wrathful+ and Wrathful++ | They show directly that this is raised Wrathful gear | Mythical / Ascendant; Projected I / II |
| Raise the Wrathful kit | Keeps its balance of hit and crit | A curve fitted per stat over all seasons: off by up to 34% for hit and 21% for crit, because of the jewelry swap |
| Raised stats, not better items | The rating-gated Wrathful items add only 1-2%, too little for a tier | A tier from the rating-gated items |
| Numbers come from the script | They can be reproduced and checked | Typing them in by hand |

The tiers follow the same rules as the real seasons: bots are topped up stat
by stat, never lowered, and so is the weapon damage of melee specs and hunters.

## Changing or adding tiers

1. `apps/tier_targets.py`: edit `STAT_GROWTH`, `ARMOR_GROWTH`,
   `WEAPON_GROWTH` or the `IMAGINARY` list, then run the script to rebuild
   `src/ArenaBotStatsTargets.h`.
2. For a new tier, also add it to `enum class Season` in
   `src/ArenaBotStatsDefs.h` (the generated header checks that the lists match)
   and raise the range text in `src/ArenaBotStats.cpp`.
3. Update `conf/mod_arena_bot_stats.conf.dist`, `README.md` and this page.
