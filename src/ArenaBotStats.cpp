/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license: https://github.com/azerothcore/azerothcore-wotlk/blob/master/LICENSE-AGPL3
 */

#include "Battleground.h"
#include "ConfigValueCache.h"
#include "DataMap.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "ScriptMgr.h"

#include <array>

enum class ArenaBotStatsConfig
{
    ENABLED,
    RESILIENCE_BONUS,

    NUM_CONFIGS,
};

class ArenaBotStatsConfigData : public ConfigValueCache<ArenaBotStatsConfig>
{
public:
    ArenaBotStatsConfigData() : ConfigValueCache(ArenaBotStatsConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(ArenaBotStatsConfig::ENABLED, "ArenaBotStats.Enable", true);
        SetConfigValue<uint32>(ArenaBotStatsConfig::RESILIENCE_BONUS, "ArenaBotStats.Resilience.Bonus", 700);
    }
};

static ArenaBotStatsConfigData sArenaBotStatsConfig;

namespace
{
    // In 3.3.5a "resilience" is not a single rating: ITEM_MOD_RESILIENCE_RATING feeds the three
    // crit-taken ratings at once (see Player::_ApplyItemBonuses). Mirror that exactly.
    constexpr std::array<CombatRating, 3> ResilienceRatings =
    {
        CR_CRIT_TAKEN_MELEE,
        CR_CRIT_TAKEN_RANGED,
        CR_CRIT_TAKEN_SPELL
    };

    // Stored on the Player (CustomData), so it dies with the Player object and needs no locking
    // across map update threads. Remembers exactly what was added, so a config reload while the
    // bot is still in the arena cannot unbalance the removal.
    std::string const BonusDataKey = "mod-arena-bot-stats.bonus";

    struct ArenaBotStatsBonus : public DataMap::Base
    {
        int32 Resilience = 0;
    };

    // Bots only: no PlayerbotAI means a human player, and a SelfBot is a human's own character.
    bool IsEligibleBot(Player* player)
    {
        return player && !IsRealPlayer(player) && !IsSelfBot(player);
    }

    void ApplyResilience(Player* player, int32 amount, bool apply)
    {
        for (CombatRating cr : ResilienceRatings)
            player->ApplyRatingMod(cr, amount, apply);
    }

    void AddArenaBonus(Player* player)
    {
        int32 const resilience = static_cast<int32>(
            sArenaBotStatsConfig.GetConfigValue<uint32>(ArenaBotStatsConfig::RESILIENCE_BONUS));
        if (resilience <= 0)
            return;

        // Guard against a second AddPlayer for the same arena stay.
        if (player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey))
            return;

        ApplyResilience(player, resilience, true);
        player->CustomData.GetDefault<ArenaBotStatsBonus>(BonusDataKey)->Resilience = resilience;

        LOG_DEBUG("module", "mod-arena-bot-stats: +{} resilience to bot {}", resilience, player->GetName());
    }

    void RemoveArenaBonus(Player* player)
    {
        // RemovePlayerAtLeave can run more than once (leave, then map removal); only undo what was applied.
        ArenaBotStatsBonus const* bonus = player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey);
        if (!bonus)
            return;

        int32 const resilience = bonus->Resilience;
        player->CustomData.Erase(BonusDataKey);
        ApplyResilience(player, resilience, false);

        LOG_DEBUG("module", "mod-arena-bot-stats: -{} resilience from bot {}", resilience, player->GetName());
    }
}

class ArenaBotStatsBattlegroundScript : public AllBattlegroundScript
{
public:
    ArenaBotStatsBattlegroundScript() : AllBattlegroundScript("ArenaBotStatsBattlegroundScript", {
        ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_ADD_PLAYER,
        ALLBATTLEGROUNDHOOK_ON_BATTLEGROUND_REMOVE_PLAYER_AT_LEAVE
    }) { }

    void OnBattlegroundAddPlayer(Battleground* bg, Player* player) override
    {
        if (!sArenaBotStatsConfig.GetConfigValue<bool>(ArenaBotStatsConfig::ENABLED))
            return;

        if (!bg || !bg->isArena() || !IsEligibleBot(player))
            return;

        AddArenaBonus(player);
    }

    void OnBattlegroundRemovePlayerAtLeave(Battleground* /*bg*/, Player* player) override
    {
        // Not gated on Enable or on bot detection: whatever was applied must always be undone,
        // even if the module was disabled by a reload or the bot's AI is already gone.
        if (player)
            RemoveArenaBonus(player);
    }
};

class ArenaBotStatsWorldScript : public WorldScript
{
public:
    ArenaBotStatsWorldScript() : WorldScript("ArenaBotStatsWorldScript", {
        WORLDHOOK_ON_BEFORE_CONFIG_LOAD
    }) { }

    void OnBeforeConfigLoad(bool reload) override
    {
        sArenaBotStatsConfig.Initialize(reload);
    }
};

void AddArenaBotStatsScripts()
{
    new ArenaBotStatsBattlegroundScript();
    new ArenaBotStatsWorldScript();
}
