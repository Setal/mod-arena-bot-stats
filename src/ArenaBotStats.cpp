/*
 * Copyright (C) 2016+ AzerothCore <www.azerothcore.org>, released under GNU AGPL v3 license: https://github.com/azerothcore/azerothcore-wotlk/blob/master/LICENSE-AGPL3
 */

#include "AiFactory.h"
#include "Battleground.h"
#include "ConfigValueCache.h"
#include "DBCStores.h"
#include "DataMap.h"
#include "Item.h"
#include "Log.h"
#include "Player.h"
#include "PlayerbotAI.h"
#include "ScriptMgr.h"

#include <algorithm>
#include <array>
#include <cstdlib>

enum class ArenaBotStatsConfig
{
    ENABLED,
    SEASON,

    NUM_CONFIGS,
};

// WotLK arena seasons, in the order the config option numbers them (1-based there).
enum class Season : uint8
{
    Savage,
    Hateful,
    Deadly,
    Furious,
    Relentless,
    Wrathful,

    Count
};

constexpr uint32 DefaultSeasonConfig = 6; // Wrathful

class ArenaBotStatsConfigData : public ConfigValueCache<ArenaBotStatsConfig>
{
public:
    ArenaBotStatsConfigData() : ConfigValueCache(ArenaBotStatsConfig::NUM_CONFIGS) { }

    void BuildConfigCache() override
    {
        SetConfigValue<bool>(ArenaBotStatsConfig::ENABLED, "ArenaBotStats.Enable", true);
        SetConfigValue<uint32>(ArenaBotStatsConfig::SEASON, "ArenaBotStats.Season", DefaultSeasonConfig,
            Reloadable::Yes, [](uint32 const& value) { return value >= 1 && value <= uint32(Season::Count); },
            "between 1 (Savage) and 6 (Wrathful)");
    }
};

static ArenaBotStatsConfigData sArenaBotStatsConfig;

namespace
{
    // All seasons are level 80 gear; other brackets are left alone.
    constexpr uint8 TierLevel = 80;

    // One stat kit per armor type and role. Classes sharing a kit get identical totals from their season's items.
    enum class Kit : uint8
    {
        PlateMelee,     // Warrior, Death Knight, Retribution/Protection Paladin
        Rogue,
        EnhShaman,
        FeralDruid,
        Hunter,
        ClothCaster,    // Mage, Warlock, Priest (all specs)
        LeatherCaster,  // Balance and Restoration Druid
        MailCaster,     // Elemental and Restoration Shaman
        PlateCaster,    // Holy Paladin

        Count
    };

    // AttackPower is "AP-equivalent": item attack power plus strength/agility converted with the class factors
    // below, so plate (strength) and leather/mail (attack power, agility) kits compare fairly.
    struct GearStats
    {
        int32 Resilience = 0;
        int32 Stamina = 0;
        int32 AttackPower = 0;
        int32 SpellPower = 0;
    };

    // Template stats of a full PvP kit per season (5-piece set, offset waist/feet/wrists, neck, cloak, two rings,
    // weapons; no trinkets, gems or enchants), summed from item_template. Each slot uses the lowest item level of
    // that season (the honor version, not the rating-gated one). Savage had no offset pieces, so those slots
    // use Hateful items, which is what players wore with it.
    constexpr std::array<std::array<GearStats, size_t(Kit::Count)>, size_t(Season::Count)> TierTargets =
    {{
        // Savage
        {{
            {  512, 1195, 1460,    0 }, // PlateMelee
            {  517, 1001, 1484,    0 }, // Rogue
            {  518, 1001, 1374,    0 }, // EnhShaman
            {  524, 1020, 1508,    0 }, // FeralDruid
            {  541, 1056, 1446,    0 }, // Hunter
            {  541,  972,    0, 1151 }, // ClothCaster
            {  525,  945,    0, 1123 }, // LeatherCaster
            {  542,  957,    0, 1123 }, // MailCaster
            {  542,  957,    0, 1123 }, // PlateCaster
        }},
        // Hateful
        {{
            {  552, 1295, 1586,    0 },
            {  558, 1078, 1605,    0 },
            {  558, 1078, 1500,    0 },
            {  567, 1097, 1631,    0 },
            {  585, 1138, 1582,    0 },
            {  586, 1056,    0, 1269 },
            {  568, 1025,    0, 1236 },
            {  588, 1040,    0, 1236 },
            {  588, 1040,    0, 1236 },
        }},
        // Deadly
        {{
            {  622, 1465, 1806,    0 },
            {  625, 1215, 1826,    0 },
            {  628, 1215, 1760,    0 },
            {  635, 1238, 1854,    0 },
            {  658, 1286, 1850,    0 },
            {  660, 1198,    0, 1436 },
            {  640, 1162,    0, 1399 },
            {  663, 1178,    0, 1399 },
            {  663, 1178,    0, 1399 },
        }},
        // Furious
        {{
            {  732, 1708, 2106,    0 },
            {  720, 1415, 2142,    0 },
            {  720, 1417, 2063,    0 },
            {  732, 1439, 2180,    0 },
            {  757, 1496, 2177,    0 },
            {  763, 1393,    0, 1700 },
            {  739, 1350,    0, 1656 },
            {  773, 1370,    0, 1656 },
            {  773, 1367,    0, 1656 },
        }},
        // Relentless
        {{
            {  872, 2041, 2563,    0 },
            {  876, 1684, 2582,    0 },
            {  876, 1684, 2488,    0 },
            {  872, 1712, 2651,    0 },
            {  900, 1776, 2642,    0 },
            {  925, 1641,    0, 2013 },
            {  897, 1592,    0, 1963 },
            {  940, 1622,    0, 1963 },
            {  940, 1625,    0, 1963 },
        }},
        // Wrathful
        {{
            { 1048, 2438, 3082,    0 },
            { 1048, 2004, 3103,    0 },
            { 1048, 2004, 3012,    0 },
            { 1048, 2039, 3181,    0 },
            { 1082, 2116, 3192,    0 },
            { 1111, 1956,    0, 2421 },
            { 1077, 1898,    0, 2361 },
            { 1128, 1933,    0, 2358 },
            { 1128, 1937,    0, 2358 },
        }},
    }};

    // Attack power each point of strength / agility on gear is worth for the kit (3.3.5 base conversions).
    struct ApFactors
    {
        int32 Strength;
        int32 Agility;
    };

    constexpr std::array<ApFactors, size_t(Kit::Count)> KitApFactors =
    {{
        { 2, 0 }, // PlateMelee
        { 1, 1 }, // Rogue
        { 1, 1 }, // EnhShaman
        { 2, 1 }, // FeralDruid (cat form)
        { 0, 1 }, // Hunter (ranged attack power)
        { 0, 0 },
        { 0, 0 },
        { 0, 0 },
        { 0, 0 },
    }};

    // Resolved by the bot's main talent tree, not by its live strategies (which can change mid-match).
    Kit GetKit(Player* player)
    {
        uint8 const tab = AiFactory::GetPlayerSpecTab(player);
        switch (player->getClass())
        {
            case CLASS_WARRIOR:
            case CLASS_DEATH_KNIGHT:
                return Kit::PlateMelee;
            case CLASS_PALADIN:
                return tab == PALADIN_TAB_HOLY ? Kit::PlateCaster : Kit::PlateMelee;
            case CLASS_ROGUE:
                return Kit::Rogue;
            case CLASS_HUNTER:
                return Kit::Hunter;
            case CLASS_SHAMAN:
                return tab == SHAMAN_TAB_ENHANCEMENT ? Kit::EnhShaman : Kit::MailCaster;
            case CLASS_DRUID:
                return tab == DRUID_TAB_FERAL ? Kit::FeralDruid : Kit::LeatherCaster;
            default: // Mage, Warlock, Priest
                return Kit::ClothCaster;
        }
    }

    struct RawGearStats
    {
        int32 Resilience = 0;
        int32 Stamina = 0;
        int32 AttackPower = 0;
        int32 SpellPower = 0;
        int32 Strength = 0;
        int32 Agility = 0;

        void Add(uint32 statType, int32 value)
        {
            switch (statType)
            {
                case ITEM_MOD_RESILIENCE_RATING: Resilience += value; break;
                case ITEM_MOD_STAMINA:           Stamina += value;    break;
                case ITEM_MOD_ATTACK_POWER:      AttackPower += value; break;
                case ITEM_MOD_SPELL_POWER:       SpellPower += value; break;
                case ITEM_MOD_STRENGTH:          Strength += value;   break;
                case ITEM_MOD_AGILITY:           Agility += value;    break;
                default: break;
            }
        }
    };

    // Random property / suffix stats ("of the Bear" etc.) live in the item's PROP enchantment slots.
    void AddRandomPropertyStats(Item const* item, RawGearStats& stats)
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

                stats.Add(enchant->spellid[effect], int32(amount));
            }
        }
    }

    // Template + random property stats of the equipped gear. Gems, enchants, buffs and talents are left out on
    // purpose: the targets exclude them too, and live unit values would also include the bonus multipliers.
    GearStats GetEquippedGearStats(Player* player, Kit kit)
    {
        RawGearStats raw;
        for (uint8 slot = EQUIPMENT_SLOT_START; slot < EQUIPMENT_SLOT_END; ++slot)
        {
            Item const* item = player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot);
            if (!item || item->IsBroken())
                continue;

            ItemTemplate const* proto = item->GetTemplate();
            for (uint32 i = 0; i < proto->StatsCount && i < MAX_ITEM_PROTO_STATS; ++i)
                raw.Add(proto->ItemStat[i].ItemStatType, proto->ItemStat[i].ItemStatValue);

            AddRandomPropertyStats(item, raw);
        }

        ApFactors const& factors = KitApFactors[size_t(kit)];
        GearStats stats;
        stats.Resilience = raw.Resilience;
        stats.Stamina = raw.Stamina;
        stats.AttackPower = raw.AttackPower + raw.Strength * factors.Strength + raw.Agility * factors.Agility;
        stats.SpellPower = raw.SpellPower;
        return stats;
    }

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
        GearStats Applied;
    };

    // Bots only: no PlayerbotAI means a human player, and a SelfBot is a human's own character.
    bool IsEligibleBot(Player* player)
    {
        return player && !IsRealPlayer(player) && !IsSelfBot(player);
    }

    // Same calls Player::_ApplyItemBonuses makes for the matching ITEM_MODs.
    void ApplyBonus(Player* player, GearStats const& bonus, bool apply)
    {
        if (bonus.Resilience)
            for (CombatRating cr : ResilienceRatings)
                player->ApplyRatingMod(cr, bonus.Resilience, apply);

        if (bonus.Stamina)
        {
            player->HandleStatFlatModifier(UNIT_MOD_STAT_STAMINA, BASE_VALUE, float(bonus.Stamina), apply);
            player->UpdateStatBuffMod(STAT_STAMINA);
        }

        if (bonus.AttackPower)
        {
            player->HandleStatFlatModifier(UNIT_MOD_ATTACK_POWER, TOTAL_VALUE, float(bonus.AttackPower), apply);
            player->HandleStatFlatModifier(UNIT_MOD_ATTACK_POWER_RANGED, TOTAL_VALUE, float(bonus.AttackPower), apply);
        }

        if (bonus.SpellPower)
            player->ApplySpellPowerBonus(bonus.SpellPower, apply);
    }

    void AddArenaBonus(Player* player)
    {
        if (player->GetLevel() != TierLevel)
            return;

        // Guard against a second AddPlayer for the same arena stay.
        if (player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey))
            return;

        uint32 const season = sArenaBotStatsConfig.GetConfigValue<uint32>(ArenaBotStatsConfig::SEASON) - 1;
        Kit const kit = GetKit(player);
        GearStats const& target = TierTargets[season][size_t(kit)];
        GearStats const gear = GetEquippedGearStats(player, kit);

        // Top up to the season's kit; gear already at or above it gets nothing for that stat.
        GearStats bonus;
        bonus.Resilience = std::max(0, target.Resilience - gear.Resilience);
        bonus.Stamina = std::max(0, target.Stamina - gear.Stamina);
        bonus.AttackPower = std::max(0, target.AttackPower - gear.AttackPower);
        bonus.SpellPower = std::max(0, target.SpellPower - gear.SpellPower);

        LOG_DEBUG("module", "mod-arena-bot-stats: bot {} kit {} gear res/sta/ap/sp {}/{}/{}/{}, bonus {}/{}/{}/{}",
            player->GetName(), uint32(kit), gear.Resilience, gear.Stamina, gear.AttackPower, gear.SpellPower,
            bonus.Resilience, bonus.Stamina, bonus.AttackPower, bonus.SpellPower);

        if (!bonus.Resilience && !bonus.Stamina && !bonus.AttackPower && !bonus.SpellPower)
            return;

        ApplyBonus(player, bonus, true);
        player->CustomData.GetDefault<ArenaBotStatsBonus>(BonusDataKey)->Applied = bonus;

        // Start the match at the new maximum health.
        if (bonus.Stamina && player->IsAlive())
            player->SetFullHealth();
    }

    void RemoveArenaBonus(Player* player)
    {
        // RemovePlayerAtLeave can run more than once (leave, then map removal); only undo what was applied.
        ArenaBotStatsBonus const* data = player->CustomData.Get<ArenaBotStatsBonus>(BonusDataKey);
        if (!data)
            return;

        GearStats const bonus = data->Applied;
        player->CustomData.Erase(BonusDataKey);
        ApplyBonus(player, bonus, false);

        LOG_DEBUG("module", "mod-arena-bot-stats: removed res/sta/ap/sp {}/{}/{}/{} from bot {}",
            bonus.Resilience, bonus.Stamina, bonus.AttackPower, bonus.SpellPower, player->GetName());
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
