/*
 * This file is part of the mod-arena-bot-stats module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "ArenaBotStatsDefs.h"
#include "ArenaBotStatsPlayerbots.h"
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

    // Template stats and armor of one item, read the way Player::_ApplyItemBonuses reads them.
    void AddItemTemplateStats(ItemTemplate const* proto, StatArray& stats)
    {
        for (uint8 i = 0; i < proto->StatsCount; ++i)
            AddStat(stats, proto->ItemStat[i].ItemStatType, proto->ItemStat[i].ItemStatValue);

        uint32 armor = proto->Armor;
        if (armor && proto->ArmorDamageModifier)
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

            AddItemTemplateStats(item->GetTemplate(), stats);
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

        // DPS the bot's weapons are raised to while this data exists; all 0 for specs that do not rely on them.
        WeaponDpsArray WeaponDps{};
        int32 FeralAttackPower = 0;
    };

    // Specs whose damage comes from their weapons. Casters and healers keep their weapon damage as it is.
    bool IsWeaponSpec(Spec spec)
    {
        switch (spec)
        {
            case Spec::WarriorDps:
            case Spec::WarriorProt:
            case Spec::DeathKnight:
            case Spec::PaladinRet:
            case Spec::PaladinProt:
            case Spec::Rogue:
            case Spec::Hunter:
            case Spec::ShamanEnh:
            case Spec::DruidFeral:
                return true;
            default:
                return false;
        }
    }

    // By the weapon itself, not by the spec's kit, so dual wielding Death Knights, Titan's Grip and the like get
    // the right DPS. WeaponType::Count for anything that is not topped up (shields, wands, relics, ...).
    WeaponType GetWeaponType(Player const* player, ItemTemplate const* proto)
    {
        if (proto->Class != ITEM_CLASS_WEAPON || proto->SubClass == ITEM_SUBCLASS_WEAPON_WAND || !proto->Delay)
            return WeaponType::Count;

        switch (proto->InventoryType)
        {
            case INVTYPE_WEAPON:
            case INVTYPE_WEAPONMAINHAND:
            case INVTYPE_WEAPONOFFHAND:
                return player->IsClass(CLASS_DRUID) ? WeaponType::FeralStaff : WeaponType::OneHand;
            case INVTYPE_2HWEAPON:
                return player->IsClass(CLASS_DRUID) ? WeaponType::FeralStaff : WeaponType::TwoHand;
            case INVTYPE_RANGED:
            case INVTYPE_RANGEDRIGHT:
                return WeaponType::Ranged;
            case INVTYPE_THROWN:
                return WeaponType::Thrown;
            default:
                return WeaponType::Count;
        }
    }

    // Raises the weapon's own damage to the target DPS, keeping its speed and the spread between minimum and
    // maximum. Called for every weapon the core applies, so the top-up also survives disarms and weapon swaps.
    void RaiseWeaponDamage(Player* player, ItemTemplate const* proto, float& minDamage, float& maxDamage)
    {
        ArenaBotStatsBonus const* data = player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey);
        if (!data)
            return;

        WeaponType const type = GetWeaponType(player, proto);
        float const average = (minDamage + maxDamage) / 2.0f;
        if (type == WeaponType::Count || average <= 0.0f)
            return;

        // Extra elemental damage counts towards the weapon's DPS, but only the main damage is raised.
        float target = data->WeaponDps[std::size_t(type)] * float(proto->Delay) / 1000.0f;
        for (uint8 i = 1; i < MAX_ITEM_PROTO_DAMAGES; ++i)
            target -= (proto->Damage[i].DamageMin + proto->Damage[i].DamageMax) / 2.0f;

        if (target <= average)
            return;

        minDamage *= target / average;
        maxDamage *= target / average;
    }

    // Has the core set the damage of the equipped weapons again, which runs RaiseWeaponDamage on each: the
    // top-up is added while the bot has bonus data and gone once that is erased. A disarmed weapon is skipped
    // by the core and gets the same treatment when the disarm ends. Returns the DPS changes for the log.
    std::string RefreshWeaponDamage(Player* player)
    {
        std::string text;
        for (uint8 slot : { EQUIPMENT_SLOT_MAINHAND, EQUIPMENT_SLOT_OFFHAND, EQUIPMENT_SLOT_RANGED })
        {
            Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (!item || item->IsBroken())
                continue;

            ItemTemplate const* proto = item->GetTemplate();
            if (GetWeaponType(player, proto) == WeaponType::Count)
                continue;

            WeaponAttackType const attackType = Player::GetAttackBySlot(slot);
            auto const getDps = [player, proto, attackType]()
            {
                return (player->GetWeaponDamageRange(attackType, MINDAMAGE) +
                    player->GetWeaponDamageRange(attackType, MAXDAMAGE)) * 500.0f / float(proto->Delay);
            };

            float const before = getDps();
            player->_ApplyWeaponDamage(slot, proto, nullptr, true);

            if (!text.empty())
                text += ' ';
            text += Acore::StringFormat("{}={:.1f}->{:.1f}", slot, before, getDps());
        }
        return text.empty() ? "none" : text;
    }

    // Cat and bear forms ignore weapon damage; the core gives druids attack power from the weapon's DPS instead
    // (end of Player::_ApplyItemBonuses). Returns what is missing to the attack power of a weapon with that DPS.
    int32 GetFeralAttackPowerBonus(Player* player, float targetDps)
    {
        Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_MAINHAND);
        if (!item || item->IsBroken())
            return 0;

        ItemTemplate const* proto = item->GetTemplate();
        if (GetWeaponType(player, proto) != WeaponType::FeralStaff)
            return 0;

        // Same formula as ItemTemplate::getFeralBonus.
        return std::max(0, int32(targetDps * 14.0f) - 767 - proto->getFeralBonus());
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

        bool const raiseWeapons = IsWeaponSpec(spec);
        std::string weapons = "none";
        int32 feralAttackPower = 0;

        if (any || raiseWeapons)
        {
            ApplyBonus(player, bonus, true);
            ArenaBotStatsBonus* data = player->CustomData.GetDefault<ArenaBotStatsBonus>(BonusDataKey);
            data->Applied = bonus;

            if (raiseWeapons)
            {
                data->WeaponDps = WeaponDpsTargets[season - 1];
                weapons = RefreshWeaponDamage(player);
            }

            if (spec == Spec::DruidFeral)
            {
                feralAttackPower = GetFeralAttackPowerBonus(player,
                    data->WeaponDps[std::size_t(WeaponType::FeralStaff)]);
                data->FeralAttackPower = feralAttackPower;
                if (feralAttackPower)
                    player->ApplyFeralAPBonus(feralAttackPower, true);
            }
        }

        LOG_DEBUG("module", "mod-arena-bot-stats: bot {} spec {} season {} (base {}, scaling {}, team rating {})"
            " gear [{}] bonus [{}] weapon dps [{}] feral attack power {}", player->GetName(), uint32(spec), season,
            baseSeason, scaling ? "on" : "off", rating, FormatStats(gear), FormatStats(bonus), weapons,
            feralAttackPower);

        if (!any)
            return;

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

        ArenaBotStatsBonus const bonus = *data;
        player->CustomData.Erase(BonusDataKey);
        ApplyBonus(player, bonus.Applied, false);

        if (bonus.FeralAttackPower)
            player->ApplyFeralAPBonus(bonus.FeralAttackPower, false);

        // With the data gone this restores the weapons' own damage.
        std::string const weapons = RefreshWeaponDamage(player);

        LOG_DEBUG("module", "mod-arena-bot-stats: removed [{}] weapon dps [{}] feral attack power {} from bot {}",
            FormatStats(bonus.Applied), weapons, bonus.FeralAttackPower, player->GetName());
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

class ArenaBotStatsPlayerScript : public PlayerScript
{
public:
    ArenaBotStatsPlayerScript() : PlayerScript("ArenaBotStatsPlayerScript", {
        PLAYERHOOK_ON_APPLY_WEAPON_DAMAGE
    }) { }

    void OnPlayerApplyWeaponDamage(Player* player, uint8 /*slot*/, ItemTemplate const* proto, float& minDamage,
        float& maxDamage, uint8 damageIndex) override
    {
        if (damageIndex == 0)
            RaiseWeaponDamage(player, proto, minDamage, maxDamage);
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
    new ArenaBotStatsPlayerScript();
    new ArenaBotStatsWorldScript();
}
