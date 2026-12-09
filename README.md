# mod-arena-bot-stats

An [AzerothCore](https://www.azerothcore.org) module that grants extra stats to
[playerbots](https://github.com/mod-playerbots/mod-playerbots) regardless of
their gear, without changing the gear itself.

Bonuses are applied only while a bot is inside an arena and removed as soon as
it leaves. Human players, including SelfBots, are never touched.

> Status: early. Only resilience is supported so far.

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
| `ArenaBotStats.Resilience.Bonus` | `700` | Flat resilience rating added to bots inside an arena. |

## License

Released under the MIT License (see `LICENSE`).
