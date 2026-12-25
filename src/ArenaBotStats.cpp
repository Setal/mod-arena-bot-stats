/*
 * This file is part of the mod-arena-bot-stats module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "AiFactory.h"
#include "ArenaBotStatsDefs.h"
#include "ArenaBotStatsTargets.h"
#include "ArenaTeam.h"
#include "ArenaTeamMgr.h"
#include "Battleground.h"
#include "ConfigValueCache.h"
#include "DBCStores.h"
#include "DataMap.h"
#include "Item.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "ScriptMgr.h"
#include "StringFormat.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string>

using namespace ArenaBotStats;

enum class ArenaBotStatsConfig
{
    ENABLED,
    SEASON,
    RATING_SCALING,

    NUM_CONFIGS,
};

constexpr uint32 DefaultSeasonConfig = 5; // Relentless

// Arena team ratings at which rating scaling adds one more tier to the configured season.
constexpr std::array<uint32, 3> RatingTierThresholds = { 1000, 1500, 2000 };

class ArenaBotStatsConfigData : public ConfigValueCache<ArenaBotStatsConfig>
{
public:
    ArenaBotStatsConfigData() : ConfigValueCache(ArenaBotStatsConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(ArenaBotStatsConfig::ENABLED, "ArenaBotStats.Enable", true);
        SetConfigValue<uint32>(ArenaBotStatsConfig::SEASON, "ArenaBotStats.Season", DefaultSeasonConfig,
            Reloadable::Yes, [](uint32 const& value) { return value >= 1 && value <= uint32(Season::Count); },
            "between 1 (Savage) and 8 (Wrathful++)");
        SetConfigValue<bool>(ArenaBotStatsConfig::RATING_SCALING, "ArenaBotStats.RatingScaling", false);
    }
};

static ArenaBotStatsConfigData sArenaBotStatsConfig;

namespace
{
    // Resolved by the bot's main talent tree, not by its live strategies (which can change mid-match).
    Spec GetSpec(Player* player)
    {
        uint8 const tab = AiFactory::GetPlayerSpecTab(player);
        switch (player->getClass())
        {
            case CLASS_WARRIOR:
                return tab == WARRIOR_TAB_PROTECTION ? Spec::WarriorProt : Spec::WarriorDps;
            case CLASS_DEATH_KNIGHT:
                return Spec::DeathKnight;
            case CLASS_PALADIN:
                if (tab == PALADIN_TAB_HOLY)
                    return Spec::PaladinHoly;
                return tab == PALADIN_TAB_PROTECTION ? Spec::PaladinProt : Spec::PaladinRet;
            case CLASS_ROGUE:
                return Spec::Rogue;
            case CLASS_HUNTER:
                return Spec::Hunter;
            case CLASS_SHAMAN:
                if (tab == SHAMAN_TAB_ENHANCEMENT)
                    return Spec::ShamanEnh;
                return tab == SHAMAN_TAB_RESTORATION ? Spec::ShamanResto : Spec::ShamanEle;
            case CLASS_DRUID:
                if (tab == DRUID_TAB_FERAL)
                    return Spec::DruidFeral;
                return tab == DRUID_TAB_RESTORATION ? Spec::DruidResto : Spec::DruidBalance;
            case CLASS_PRIEST:
                return tab == PRIEST_TAB_SHADOW ? Spec::PriestShadow : Spec::PriestHeal;
            case CLASS_MAGE:
                return Spec::Mage;
            default:
                return Spec::Warlock;
        }
    }

    // Same folding the core does when applying: crit taken rating is resilience.
    void AddStat(StatArray& stats, uint32 statType, int32 value)
    {
        if (statType == ITEM_MOD_CRIT_TAKEN_RATING)
            statType = ITEM_MOD_RESILIENCE_RATING;

        if (statType < MAX_ITEM_MOD)
            stats[statType] += value;
    }

    // Random property / suffix stats ("of the Bear" etc.) live in the item's PROP enchantment slots.
    void AddRandomPropertyStats(Item const* item, StatArray& stats)
    {
        if (!item->GetItemRandomPropertyId())
            return;

        for (uint32 slot = PROP_ENCHANTMENT_SLOT_0; slot < MAX_ENCHANTMENT_SLOT; ++slot)
        {
            uint32 const enchantId = item->GetEnchantmentId(EnchantmentSlot(slot));
            if (!enchantId)
                continue;

            SpellItemEnchantmentEntry const* enchant = sSpellItemEnchantmentStore.LookupEntry(enchantId);
            if (!enchant)
                continue;

            for (uint8 effect = 0; effect < MAX_SPELL_ITEM_ENCHANTMENT_EFFECTS; ++effect)
            {
                if (enchant->type[effect] != ITEM_ENCHANTMENT_TYPE_STAT)
                    continue;

                // Same amount resolution as Player::ApplyEnchantment: suffix enchants store 0 and scale by item.
                uint32 amount = enchant->amount[effect];
                if (!amount)
                {
                    ItemRandomSuffixEntry const* suffix =
                        sItemRandomSuffixStore.LookupEntry(std::abs(item->GetItemRandomPropertyId()));
                    if (suffix)
                    {
                        for (uint8 k = 0; k < MAX_ITEM_ENCHANTMENT_EFFECTS; ++k)
                        {
                            if (suffix->Enchantment[k] == enchantId)
                            {
                                amount = uint32((suffix->AllocationPct[k] * item->GetItemSuffixFactor()) / 10000);
                                break;
                            }
                        }
                    }
                }

                AddStat(stats, enchant->spellid[effect], int32(amount));
            }
        }
    }

    // Template (or level-scaled, for heirlooms) stats and armor of one item, read the way
    // Player::_ApplyItemBonuses reads them.
    void AddItemTemplateStats(Player* player, ItemTemplate const* proto, StatArray& stats)
    {
        ScalingStatDistributionEntry const* ssd = proto->ScalingStatDistribution ?
            sScalingStatDistributionStore.LookupEntry(proto->ScalingStatDistribution) : nullptr;

        uint32 ssdLevel = player->GetLevel();
        if (ssd && ssdLevel > ssd->MaxLevel)
            ssdLevel = ssd->MaxLevel;

        ScalingStatValuesEntry const* ssv = proto->ScalingStatValue ?
            sScalingStatValuesStore.LookupEntry(ssdLevel) : nullptr;

        for (uint8 i = 0; i < MAX_ITEM_PROTO_STATS; ++i)
        {
            if (ssv && ssd)
            {
                if (ssd->StatMod[i] < 0)
                    continue;

                AddStat(stats, uint32(ssd->StatMod[i]),
                    int32((ssv->getssdMultiplier(proto->ScalingStatValue) * ssd->Modifier[i]) / 10000));
            }
            else if (i < proto->StatsCount)
                AddStat(stats, proto->ItemStat[i].ItemStatType, proto->ItemStat[i].ItemStatValue);
        }

        if (ssv)
            stats[ITEM_MOD_SPELL_POWER] += int32(ssv->getSpellBonus(proto->ScalingStatValue));

        uint32 armor = proto->Armor;
        if (ssv)
        {
            if (uint32 ssvArmor = ssv->getArmorMod(proto->ScalingStatValue))
                if (proto->ScalingStatValue > 0 || ssvArmor < proto->Armor)
                    armor = ssvArmor;
        }
        else if (armor && proto->ArmorDamageModifier)
            armor -= uint32(proto->ArmorDamageModifier);

        if (armor)
        {
            bool baseArmor = false;
            if (proto->Class == ITEM_CLASS_ARMOR)
            {
                switch (proto->SubClass)
                {
                    case ITEM_SUBCLASS_ARMOR_CLOTH:
                    case ITEM_SUBCLASS_ARMOR_LEATHER:
                    case ITEM_SUBCLASS_ARMOR_MAIL:
                    case ITEM_SUBCLASS_ARMOR_PLATE:
                    case ITEM_SUBCLASS_ARMOR_SHIELD:
                        baseArmor = true;
                        break;
                    default:
                        break;
                }
            }
            stats[baseArmor ? STAT_ARMOR_BASE : STAT_ARMOR_BONUS] += int32(armor);
        }

        if (proto->ArmorDamageModifier > 0)
            stats[STAT_ARMOR_BONUS] += int32(proto->ArmorDamageModifier);
    }

    // Raw stats of the equipped gear: template + random property stats and armor, no conversion. Gems, enchants,
    // set bonuses, buffs and talents are left out on purpose: the targets exclude them too, and live unit values
    // would also include the talent multipliers the bonus itself goes through.
    StatArray GetEquippedGearStats(Player* player)
    {
        StatArray stats{};
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (!item || item->IsBroken())
                continue;

            AddItemTemplateStats(player, item->GetTemplate(), stats);
            AddRandomPropertyStats(item, stats);
        }
        return stats;
    }

    // Applies one stat exactly like an equipped item would: a copy of the switch in Player::_ApplyItemBonuses
    // (src/server/game/Entities/Player/Player.cpp) plus its armor handling. Keep the two in step. Going through
    // the same modifiers means talents, auras and class conversions (strength to attack power, intellect to mana
    // and spell crit, spirit to spell power, ...) treat the bonus exactly like gear.
    void ApplyStat(Player* player, uint32 statType, int32 value, bool apply)
    {
        float const val = float(value);
        switch (statType)
        {
            case ITEM_MOD_MANA:
                player->HandleStatFlatModifier(UNIT_MOD_MANA, BASE_VALUE, val, apply);
                break;
            case ITEM_MOD_HEALTH:
                player->HandleStatFlatModifier(UNIT_MOD_HEALTH, BASE_VALUE, val, apply);
                break;
            case ITEM_MOD_AGILITY:
                player->HandleStatFlatModifier(UNIT_MOD_STAT_AGILITY, BASE_VALUE, val, apply);
                player->UpdateStatBuffMod(STAT_AGILITY);
                break;
            case ITEM_MOD_STRENGTH:
                player->HandleStatFlatModifier(UNIT_MOD_STAT_STRENGTH, BASE_VALUE, val, apply);
                player->UpdateStatBuffMod(STAT_STRENGTH);
                break;
            case ITEM_MOD_INTELLECT:
                player->HandleStatFlatModifier(UNIT_MOD_STAT_INTELLECT, BASE_VALUE, val, apply);
                player->UpdateStatBuffMod(STAT_INTELLECT);
                break;
            case ITEM_MOD_SPIRIT:
                player->HandleStatFlatModifier(UNIT_MOD_STAT_SPIRIT, BASE_VALUE, val, apply);
                player->UpdateStatBuffMod(STAT_SPIRIT);
                break;
            case ITEM_MOD_STAMINA:
                player->HandleStatFlatModifier(UNIT_MOD_STAT_STAMINA, BASE_VALUE, val, apply);
                player->UpdateStatBuffMod(STAT_STAMINA);
                break;
            case ITEM_MOD_DEFENSE_SKILL_RATING:
                player->ApplyRatingMod(CR_DEFENSE_SKILL, value, apply);
                break;
            case ITEM_MOD_DODGE_RATING:
                player->ApplyRatingMod(CR_DODGE, value, apply);
                break;
            case ITEM_MOD_PARRY_RATING:
                player->ApplyRatingMod(CR_PARRY, value, apply);
                break;
            case ITEM_MOD_BLOCK_RATING:
                player->ApplyRatingMod(CR_BLOCK, value, apply);
                break;
            case ITEM_MOD_HIT_MELEE_RATING:
                player->ApplyRatingMod(CR_HIT_MELEE, value, apply);
                break;
            case ITEM_MOD_HIT_RANGED_RATING:
                player->ApplyRatingMod(CR_HIT_RANGED, value, apply);
                break;
            case ITEM_MOD_HIT_SPELL_RATING:
                player->ApplyRatingMod(CR_HIT_SPELL, value, apply);
                break;
            case ITEM_MOD_CRIT_MELEE_RATING:
                player->ApplyRatingMod(CR_CRIT_MELEE, value, apply);
                break;
            case ITEM_MOD_CRIT_RANGED_RATING:
                player->ApplyRatingMod(CR_CRIT_RANGED, value, apply);
                break;
            case ITEM_MOD_CRIT_SPELL_RATING:
                player->ApplyRatingMod(CR_CRIT_SPELL, value, apply);
                break;
            case ITEM_MOD_HIT_TAKEN_MELEE_RATING:
                player->ApplyRatingMod(CR_HIT_TAKEN_MELEE, value, apply);
                break;
            case ITEM_MOD_HIT_TAKEN_RANGED_RATING:
                player->ApplyRatingMod(CR_HIT_TAKEN_RANGED, value, apply);
                break;
            case ITEM_MOD_HIT_TAKEN_SPELL_RATING:
                player->ApplyRatingMod(CR_HIT_TAKEN_SPELL, value, apply);
                break;
            case ITEM_MOD_CRIT_TAKEN_MELEE_RATING:
                player->ApplyRatingMod(CR_CRIT_TAKEN_MELEE, value, apply);
                break;
            case ITEM_MOD_CRIT_TAKEN_RANGED_RATING:
                player->ApplyRatingMod(CR_CRIT_TAKEN_RANGED, value, apply);
                break;
            case ITEM_MOD_CRIT_TAKEN_SPELL_RATING:
                player->ApplyRatingMod(CR_CRIT_TAKEN_SPELL, value, apply);
                break;
            case ITEM_MOD_HASTE_MELEE_RATING:
                player->ApplyRatingMod(CR_HASTE_MELEE, value, apply);
                break;
            case ITEM_MOD_HASTE_RANGED_RATING:
                player->ApplyRatingMod(CR_HASTE_RANGED, value, apply);
                break;
            case ITEM_MOD_HASTE_SPELL_RATING:
                player->ApplyRatingMod(CR_HASTE_SPELL, value, apply);
                break;
            case ITEM_MOD_HIT_RATING:
                player->ApplyRatingMod(CR_HIT_MELEE, value, apply);
                player->ApplyRatingMod(CR_HIT_RANGED, value, apply);
                player->ApplyRatingMod(CR_HIT_SPELL, value, apply);
                break;
            case ITEM_MOD_CRIT_RATING:
                player->ApplyRatingMod(CR_CRIT_MELEE, value, apply);
                player->ApplyRatingMod(CR_CRIT_RANGED, value, apply);
                player->ApplyRatingMod(CR_CRIT_SPELL, value, apply);
                break;
            case ITEM_MOD_HIT_TAKEN_RATING:
                player->ApplyRatingMod(CR_HIT_TAKEN_MELEE, value, apply);
                player->ApplyRatingMod(CR_HIT_TAKEN_RANGED, value, apply);
                player->ApplyRatingMod(CR_HIT_TAKEN_SPELL, value, apply);
                break;
            case ITEM_MOD_CRIT_TAKEN_RATING:
            case ITEM_MOD_RESILIENCE_RATING:
                player->ApplyRatingMod(CR_CRIT_TAKEN_MELEE, value, apply);
                player->ApplyRatingMod(CR_CRIT_TAKEN_RANGED, value, apply);
                player->ApplyRatingMod(CR_CRIT_TAKEN_SPELL, value, apply);
                break;
            case ITEM_MOD_HASTE_RATING:
                player->ApplyRatingMod(CR_HASTE_MELEE, value, apply);
                player->ApplyRatingMod(CR_HASTE_RANGED, value, apply);
                player->ApplyRatingMod(CR_HASTE_SPELL, value, apply);
                break;
            case ITEM_MOD_EXPERTISE_RATING:
                player->ApplyRatingMod(CR_EXPERTISE, value, apply);
                break;
            case ITEM_MOD_ATTACK_POWER:
                player->HandleStatFlatModifier(UNIT_MOD_ATTACK_POWER, TOTAL_VALUE, val, apply);
                player->HandleStatFlatModifier(UNIT_MOD_ATTACK_POWER_RANGED, TOTAL_VALUE, val, apply);
                break;
            case ITEM_MOD_RANGED_ATTACK_POWER:
                player->HandleStatFlatModifier(UNIT_MOD_ATTACK_POWER_RANGED, TOTAL_VALUE, val, apply);
                break;
            case ITEM_MOD_MANA_REGENERATION:
                player->ApplyManaRegenBonus(value, apply);
                break;
            case ITEM_MOD_ARMOR_PENETRATION_RATING:
                player->ApplyRatingMod(CR_ARMOR_PENETRATION, value, apply);
                break;
            case ITEM_MOD_SPELL_POWER:
                player->ApplySpellPowerBonus(value, apply);
                break;
            case ITEM_MOD_HEALTH_REGEN:
                player->ApplyHealthRegenBonus(value, apply);
                break;
            case ITEM_MOD_SPELL_PENETRATION:
                player->ApplySpellPenetrationBonus(value, apply);
                break;
            case ITEM_MOD_BLOCK_VALUE:
                player->HandleBaseModFlatValue(SHIELD_BLOCK_VALUE, val, apply);
                break;
            case ITEM_MOD_SPELL_HEALING_DONE: // deprecated
                player->ApplySpellHealingBonus(value, apply);
                break;
            case ITEM_MOD_SPELL_DAMAGE_DONE: // deprecated
                player->ApplySpellDamageBonus(value, apply);
                break;
            case STAT_ARMOR_BASE: // cloth/leather/mail/plate/shield armor: multiplied by talents and forms
                player->HandleStatFlatModifier(UNIT_MOD_ARMOR, BASE_VALUE, val, apply);
                break;
            case STAT_ARMOR_BONUS: // armor on other items and "bonus armor": not multiplied
                player->HandleStatFlatModifier(UNIT_MOD_ARMOR, TOTAL_VALUE, val, apply);
                break;
            default:
                LOG_ERROR("module", "mod-arena-bot-stats: stat type {} has no apply rule, skipped", statType);
                break;
        }
    }

    // Stored on the Player (CustomData), so it dies with the Player object and needs no locking
    // across map update threads. Remembers exactly what was added, so a config reload while the
    // bot is still in the arena cannot unbalance the removal.
    std::string const BonusDataKey = "mod-arena-bot-stats.bonus";

    struct ArenaBotStatsBonus : public DataMap::Base
    {
        StatArray Applied{};
    };

    // Bots only: no PlayerbotAI means a human player, and a SelfBot is a human's own character.
    bool IsEligibleBot(Player* player)
    {
        return player && !IsRealPlayer(player) && !IsSelfBot(player);
    }

    void ApplyBonus(Player* player, StatArray const& bonus, bool apply)
    {
        for (uint32 statType = 0; statType < MAX_BONUS_STAT; ++statType)
            if (bonus[statType])
                ApplyStat(player, statType, bonus[statType], apply);
    }

    std::string FormatStats(StatArray const& stats)
    {
        std::string text;
        for (uint32 statType = 0; statType < MAX_BONUS_STAT; ++statType)
        {
            if (!stats[statType])
                continue;

            if (!text.empty())
                text += ' ';
            text += Acore::StringFormat("{}={}", statType, stats[statType]);
        }
        return text.empty() ? "none" : text;
    }

    // Rating of the arena team the bot fights for in this match. 0 without one (skirmish, disbanded team).
    uint32 GetArenaTeamRating(Battleground const* bg, Player const* player)
    {
        ArenaTeam const* team = sArenaTeamMgr->GetArenaTeamById(bg->GetArenaTeamIdForTeam(player->GetBgTeamId()));
        return team ? team->GetRating() : 0;
    }

    // Tiers the rating adds to the configured season: one per threshold reached.
    uint32 GetRatingTierBonus(uint32 rating)
    {
        return uint32(std::count_if(RatingTierThresholds.begin(), RatingTierThresholds.end(),
            [rating](uint32 threshold) { return rating >= threshold; }));
    }

    void AddArenaBonus(Battleground const* bg, Player* player)
    {
        if (player->GetLevel() != TierLevel)
            return;

        // Guard against a second AddPlayer for the same arena stay.
        if (player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey))
            return;

        uint32 const baseSeason = sArenaBotStatsConfig.GetConfigValue<uint32>(ArenaBotStatsConfig::SEASON);
        bool const scaling = sArenaBotStatsConfig.GetConfigValue<bool>(ArenaBotStatsConfig::RATING_SCALING);
        uint32 const rating = scaling ? GetArenaTeamRating(bg, player) : 0;

        // Config seasons are 1-based. Past the last tier, the highest one is used.
        uint32 const season = std::min(baseSeason + GetRatingTierBonus(rating), uint32(Season::Count));
        Spec const spec = GetSpec(player);
        SpecTarget const& target = TierTargets[season - 1][std::size_t(spec)];
        StatArray const gear = GetEquippedGearStats(player);

        // Top up each stat of the season's kit separately; gear already at or above it gets nothing for that
        // stat, and a surplus in one stat never pays for a shortfall in another.
        StatArray bonus{};
        bool any = false;
        for (uint8 i = 0; i < target.Count; ++i)
        {
            StatValue const& stat = target.Stats[i];
            bonus[stat.Type] = std::max(0, stat.Value - gear[stat.Type]);
            any = any || bonus[stat.Type];
        }

        LOG_DEBUG("module", "mod-arena-bot-stats: bot {} spec {} season {} (base {}, scaling {}, team rating {})"
            " gear [{}] bonus [{}]", player->GetName(), uint32(spec), season, baseSeason, scaling ? "on" : "off",
            rating, FormatStats(gear), FormatStats(bonus));

        if (!any)
            return;

        ApplyBonus(player, bonus, true);
        player->CustomData.GetDefault<ArenaBotStatsBonus>(BonusDataKey)->Applied = bonus;

        // Start the match at the new maximum health and mana.
        if (player->IsAlive())
        {
            player->SetFullHealth();
            if (player->getPowerType() == POWER_MANA)
                player->SetPower(POWER_MANA, player->GetMaxPower(POWER_MANA));
        }
    }

    void RemoveArenaBonus(Player* player)
    {
        // RemovePlayerAtLeave can run more than once (leave, then map removal); only undo what was applied.
        ArenaBotStatsBonus const* data = player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey);
        if (!data)
            return;

        StatArray const bonus = data->Applied;
        player->CustomData.Erase(BonusDataKey);
        ApplyBonus(player, bonus, false);

        LOG_DEBUG("module", "mod-arena-bot-stats: removed [{}] from bot {}", FormatStats(bonus), player->GetName());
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

        AddArenaBonus(bg, player);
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
