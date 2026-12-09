# mod-arena-bot-stats

An [AzerothCore](https://www.azerothcore.org) module that grants extra stats to
[playerbots](https://github.com/mod-playerbots/mod-playerbots) regardless of
their gear, without changing the gear itself.

You pick a WotLK arena season (Savage to Wrathful). When a level 80 bot enters
an arena, it is topped up to the stats a full PvP kit of that season gives its
class and spec. The bonus is removed as soon as it leaves. Human players,
including SelfBots, are never touched.

## How the bonus is worked out

- **Stats**: resilience, stamina, and either attack power (melee, hunters) or
  spell power (casters, healers).
- **Top-up, not flat**: for each stat, the bonus is the season's target minus
  what the bot's own gear already gives, never below zero. A bot already in that
  season's gear gets (almost) nothing. A badly geared bot gets the full amount.
- **Gear counted**: the item stats and random "of the ..." stats of equipped,
  non-broken items. Gems and enchants are left out on both sides. Strength and
  agility count as attack power with the class's conversion, so plate
  (strength) and leather/mail (attack power, agility) kits compare fairly.
- **Kit by talent spec**: the bot's main talent tree picks the kit, so hybrids
  get the right stats:

| Kit | Classes / specs |
| --- | --- |
| Plate melee | Warrior, Death Knight, Retribution/Protection Paladin |
| Rogue | Rogue |
| Enhancement Shaman | Enhancement Shaman |
| Feral Druid | Feral Druid |
| Hunter | Hunter |
| Cloth caster | Mage, Warlock, Priest |
| Leather caster | Balance and Restoration Druid |
| Mail caster | Elemental and Restoration Shaman |
| Plate caster | Holy Paladin |

The targets are built into the module. They were summed from `item_template`
for each season's honor kit: the 5-piece set, offset waist/feet/wrists, neck,
cloak, two rings and weapons, with no trinkets. Savage had no offset pieces, so
it uses Hateful ones for those slots.

The work runs only when a bot enters or leaves an arena, never per tick.

## Requirements

This module **will not compile** without mod-playerbots: it includes playerbots
headers and calls its functions to tell bots apart from real players.

- [AzerothCore, Playerbot branch](https://github.com/mod-playerbots/azerothcore-wotlk/tree/Playerbot)
- [mod-playerbots](https://github.com/mod-playerbots/mod-playerbots), present in the same `modules/` folder
- Both modules built as `static` (the default), so this module can link against mod-playerbots

## Installation

1. Clone this repository into the `modules/` folder of your AzerothCore source:
   ```
   cd modules
   git clone https://github.com/Setal/mod-arena-bot-stats.git
   ```
2. Re-run CMake and rebuild the server.
3. Copy `conf/mod_arena_bot_stats.conf.dist` to `mod_arena_bot_stats.conf` in
   your server's config folder and adjust it.

## Configuration

| Option | Default | Description |
| --- | --- | --- |
| `ArenaBotStats.Enable` | `1` | Enable the module. |
| `ArenaBotStats.Season` | `6` | Season to emulate: `1` Savage, `2` Hateful, `3` Deadly, `4` Furious, `5` Relentless, `6` Wrathful. |

## License

Released under the MIT License (see `LICENSE`).
