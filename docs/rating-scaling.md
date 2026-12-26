# Rating scaling

`ArenaBotStats.RatingScaling` makes bots stronger as their arena team's rating
goes up. Without it every bot gets the same season's stats, so a 2000 rated
team is no harder to beat than a new one. It is off by default.

This follows how arenas work in the real game: a higher rating gives access to
better gear, so highly rated teams are also better geared.

## How the season is picked

`ArenaBotStats.Season` is the starting point. The rating of the bot's own arena
team adds to it:

| Team rating | Added |
| --- | --- |
| 0-999 | +0 |
| 1000-1499 | +1 |
| 1500-1999 | +2 |
| 2000 and up | +3 |

The result never goes above `8` (Wrathful++). If there is no such season left,
the highest one is used.

| Team rating | `Season = 3` | `Season = 5` (default) | `Season = 6` |
| --- | --- | --- | --- |
| 0-999 | Deadly | Relentless | Wrathful |
| 1000-1499 | Furious | Wrathful | Wrathful+ |
| 1500-1999 | Relentless | Wrathful+ | Wrathful++ |
| 2000 and up | Wrathful | Wrathful++ | Wrathful++ |

The default, Relentless, leaves room to grow: the lowest rated teams are one
tier below Wrathful, the last real season, and higher ratings go up from there.
`Season = 3` ends at Wrathful, the best gear players can get. From `4` up, the
highest rated bots reach the
[imaginary tiers](tiers-above-wrathful.md).

## Rules

- **Whose rating**: the team rating of the team the bot plays for, not its
  personal or matchmaking rating, and not the opponent's rating. This is the
  rating shown in the queue announcement.
- **Every bot follows it**, including bots playing in a human player's team:
  they grow with that team's rating.
- **Set on entering the arena** and kept for the whole match. A new rating
  counts from the next match.
- **Skirmishes** have no team rating and use the configured season. So does a
  bot whose arena team no longer exists.
- **Turned off** (`0`), ratings are not looked at and every bot gets exactly
  `ArenaBotStats.Season`.
- Both options can be changed with a config reload. Bots already in an arena
  keep what they have.

Everything else works as described in the [README](../README.md): bots are
topped up stat by stat and never lowered.

## Server settings that matter

The module only sets how strong a bot is. Which opponents a team meets is up to
the core and mod-playerbots:

| Setting | File | Why it matters |
| --- | --- | --- |
| `Arena.MaxRatingDifference` | `worldserver.conf` | At `0`, opponents are picked regardless of rating, and difficulty feels random. The default is `150`. |
| `Arena.RatingDiscardTimer` | `worldserver.conf` | Teams waiting longer than this (10 minutes by default) can be matched with any rating. |
| `Arena.ArenaStartMatchmakerRating` | `worldserver.conf` | Opponents are picked by matchmaking rating, which starts at `1500` even though a new team's rating is `0`. New teams therefore start against bots around 1500. Lower it to let them start against weaker ones. |
| `Playerbots.RandomBotArenaTeamMinRating`, `Playerbots.RandomBotArenaTeamMaxRating` | `playerbots.conf` | New bot teams get a random rating in this range, `1000` to `2000` by default, so few are below 1000. Existing teams keep their rating. |
| `Playerbots.RandomBotArenaTeam2v2Count`, `3v3Count`, `5v5Count` | `playerbots.conf` | With only a few teams there is often none near a player's rating. |

## Known limits

- **Well geared bots show less of a difference.** Bots are never lowered, so if
  their own gear already beats a season's attack or spell power, that season
  adds mostly resilience and stamina. If lower ratings feel the same, raise
  `ArenaBotStats.Season` or limit the gear mod-playerbots gives them.
- **Teams near a limit** (for example 1990-2010) can change season from one
  match to the next.

## Checking it

With debug logging on for `module`, every bot entering an arena logs its
season, the configured one, whether scaling is on and its team's rating
(`0` when scaling is off or there is no team):

```
mod-arena-bot-stats: bot Name spec 7 season 5 (base 3, scaling on, team rating 1620) gear [...] bonus [...] weapon dps [15=80.0->255.7] feral attack power 0
```

`weapon dps` lists each weapon's DPS before and after, by equipment slot: `15`
main hand, `16` off hand, `17` ranged.

## Changing the limits

The rating limits are `RatingTierThresholds` in `src/ArenaBotStats.cpp`; each
one reached adds one season. Update this page, `README.md` and
`conf/mod_arena_bot_stats.conf.dist` when changing them.
