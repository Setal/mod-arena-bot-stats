# mod-arena-bot-stats

An [AzerothCore](https://www.azerothcore.org) module that grants extra stats to
[playerbots](https://github.com/mod-playerbots/mod-playerbots) regardless of
their gear, without changing the gear itself.

> Status: early skeleton. The module loads and reads its config; no stats are
> applied yet.

## Requirements

- AzerothCore (Playerbot branch)
- mod-playerbots

## Installation

1. Clone this repository into the `modules/` folder of your AzerothCore source:
   ```
   cd modules
   git clone https://github.com/Setalsikaret/mod-arena-bot-stats.git
   ```
2. Re-run CMake and rebuild the server.
3. Copy `conf/mod_arena_bot_stats.conf.dist` to `mod_arena_bot_stats.conf` in
   your server's config folder and adjust it.

## Configuration

| Option | Default | Description |
| --- | --- | --- |
| `ArenaBotStats.Enable` | `0` | Enable the module. |

## License

Released under the MIT License (see `LICENSE`).
