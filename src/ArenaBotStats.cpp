/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license: https://github.com/azerothcore/azerothcore-wotlk/blob/master/LICENSE-AGPL3
 */

#include "ConfigValueCache.h"
#include "Log.h"
#include "ScriptMgr.h"

enum class ArenaBotStatsConfig
{
    ENABLED,

    NUM_CONFIGS,
};

class ArenaBotStatsConfigData : public ConfigValueCache<ArenaBotStatsConfig>
{
public:
    ArenaBotStatsConfigData() : ConfigValueCache(ArenaBotStatsConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(ArenaBotStatsConfig::ENABLED, "ArenaBotStats.Enable", false);
    }
};

static ArenaBotStatsConfigData sArenaBotStatsConfig;

class ArenaBotStatsWorldScript : public WorldScript
{
public:
    ArenaBotStatsWorldScript() : WorldScript("ArenaBotStatsWorldScript", {
        WORLDHOOK_ON_BEFORE_CONFIG_LOAD,
        WORLDHOOK_ON_STARTUP
    }) { }

    void OnBeforeConfigLoad(bool reload) override
    {
        sArenaBotStatsConfig.Initialize(reload);
    }

    void OnStartup() override
    {
        if (sArenaBotStatsConfig.GetConfigValue<bool>(ArenaBotStatsConfig::ENABLED))
            LOG_INFO("module", "mod-arena-bot-stats: enabled");
    }
};

void AddArenaBotStatsScripts()
{
    new ArenaBotStatsWorldScript();
}
