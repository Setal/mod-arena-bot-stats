/*
 * This file is part of the mod-arena-bot-stats module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_ARENA_BOT_STATS_PLAYERBOTS_H
#define MOD_ARENA_BOT_STATS_PLAYERBOTS_H

#include "ArenaBotStatsDefs.h"

class Player;

// The module's only link to mod-playerbots. Include playerbots headers and call its functions in
// ArenaBotStatsPlayerbots.cpp only, so a change over there needs a fix in one place.
namespace ArenaBotStats
{
    // Bots only: false for human players, SelfBots (a human's own character) and nullptr.
    bool IsEligibleBot(Player* player);

    // Resolved by the bot's main talent tree, not by its live strategies (which can change mid-match).
    Spec GetSpec(Player* player);
}

#endif // MOD_ARENA_BOT_STATS_PLAYERBOTS_H
