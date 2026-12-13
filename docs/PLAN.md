# mod-arena-bot-stats plan

## Idea: a projected tier beyond Wrathful

Status: parked. Revisit when Wrathful is not hard enough.

### Goal

A harder difficulty than the last real season, without making the numbers up.
The tier is projected from the trend in the real season data in
`item_template`.

### What the data shows

Kit totals compared to each season's base item level (Hateful 200, Deadly 213,
Furious 226, Relentless 245, Wrathful 264), measured with
`apps/tier_targets.py`:

- Every kit and every stat (resilience, stamina, AP, SP) grows by about
  **1% per item level**, compounding.
- That curve matches all five seasons within **2.4%**.
- The last two seasons were each +19 item levels, which gave about **+20%**
  on every stat.
- Taking the rating-gated version of every item instead of the honor one adds
  only 1–2%. That is too little to be a tier of its own.

### Projection for one more +19 step (item level 283)

| Kit | Wrathful res / sta / off | Projected res / sta / off |
| --- | --- | --- |
| PlateMelee | 1048 / 2438 / 3082 AP | 1277 / 2967 / 3788 AP |
| Rogue | 1048 / 2004 / 3103 AP | 1271 / 2430 / 3810 AP |
| EnhShaman | 1048 / 2004 / 3012 AP | 1270 / 2430 / 3742 AP |
| FeralDruid | 1048 / 2039 / 3181 AP | 1260 / 2471 / 3925 AP |
| Hunter | 1082 / 2116 / 3192 AP | 1300 / 2564 / 3980 AP |
| ClothCaster | 1111 / 1956 / 2421 SP | 1351 / 2365 / 2958 SP |
| LeatherCaster | 1077 / 1898 / 2361 SP | 1310 / 2294 / 2886 SP |
| MailCaster | 1128 / 1933 / 2358 SP | 1381 / 2341 / 2883 SP |
| PlateCaster | 1128 / 1937 / 2358 SP | 1381 / 2347 / 2883 SP |

### Method

For each kit and stat, fit `ln(stat) = a + b * itemLevel` by least squares over
Hateful through Wrathful. Savage is left out: it shares item level 200 with
Hateful and borrows Hateful's offset pieces. Then evaluate the fit at item
level 283. Kits with 0 for a stat stay 0.

### Implementation steps

1. `apps/tier_targets.py`: add the fit and print the projected season as a 7th
   block of `TierTargets`. Keep the fit in the script, so the numbers stay
   reproducible and are not typed in by hand.
2. `src/ArenaBotStats.cpp`: add `Projected` to `enum class Season`, raise the
   config range check to 7, and paste the new table.
3. `conf/mod_arena_bot_stats.conf.dist` and `README.md`: document
   `ArenaBotStats.Season = 7` with a name that makes clear it is not a real
   season, for example "Projected (ilvl 283)".

### Limits

- One step only. A single +19 step is a short extension of a very regular
  curve. Every step past that is less certain.
- Since stats grow by 1% per item level, a harder tier later is the same
  method with a higher item level. No new design is needed.
