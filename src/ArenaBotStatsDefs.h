/*
 * This file is part of the mod-arena-bot-stats module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#ifndef MOD_ARENA_BOT_STATS_DEFS_H
#define MOD_ARENA_BOT_STATS_DEFS_H

#include "Define.h"
#include "ItemTemplate.h"

#include <array>
#include <cstddef>

// Types and limits shared by the logic (ArenaBotStats.cpp) and the generated table (ArenaBotStatsTargets.h).
// No logic here. The order of Season, Spec and WeaponType must match the TIERS, SPECS and WEAPON_TYPES
// lists in apps/tier_targets.py: the generated header checks it at compile time.
namespace ArenaBotStats
{
    // WotLK arena seasons, in the order the config option numbers them (1-based there).
    enum class Season : uint8
    {
        Savage,
        Hateful,
        Deadly,
        Furious,
        Relentless,
        Wrathful,

        // Imaginary tiers for a harder challenge: the Wrathful kit with raised stats. No such items exist.
        WrathfulPlus,
        WrathfulPlusPlus,

        Count
    };

    // One PvP kit per spec, resolved from the bot's class and main talent tree.
    enum class Spec : uint8
    {
        WarriorDps,     // Arms, Fury
        WarriorProt,
        DeathKnight,
        PaladinRet,
        PaladinProt,
        PaladinHoly,
        Rogue,
        Hunter,
        ShamanEle,
        ShamanEnh,
        ShamanResto,
        DruidBalance,
        DruidFeral,
        DruidResto,
        PriestShadow,
        PriestHeal,     // Discipline, Holy
        Mage,
        Warlock,

        Count
    };

    // Weapon groups that share one DPS within a season.
    enum class WeaponType : uint8
    {
        OneHand,
        TwoHand,
        Ranged,         // bow, gun, crossbow
        Thrown,
        FeralStaff,     // whatever a Feral Druid wields

        Count
    };

    // Armor is not an ITEM_MOD: the core adds it per item, as base armor (multiplied by talents and forms) for
    // cloth/leather/mail/plate/shield pieces and as bonus armor (not multiplied) for everything else. These two
    // pseudo-stats carry it through the same table and top-up as the ITEM_MODs, with ids past MAX_ITEM_MOD.
    constexpr uint8 STAT_ARMOR_BASE = MAX_ITEM_MOD;
    constexpr uint8 STAT_ARMOR_BONUS = MAX_ITEM_MOD + 1;
    constexpr std::size_t MAX_BONUS_STAT = MAX_ITEM_MOD + 2;

    // Most stat types a single kit may have; the generated table asserts it stays within this.
    constexpr std::size_t MaxTargetStats = 16;

    // All seasons are level 80 gear; other brackets are left alone.
    constexpr uint8 TierLevel = 80;

    // One stat of a kit: an ItemModType or STAT_ARMOR_*, and its raw template total.
    struct StatValue
    {
        uint8 Type;
        int32 Value;
    };

    struct SpecTarget
    {
        std::array<StatValue, MaxTargetStats> Stats;
        uint8 Count;
    };

    using SeasonTargets = std::array<SpecTarget, std::size_t(Spec::Count)>;

    // Weapon DPS, indexed by WeaponType.
    using WeaponDpsArray = std::array<float, std::size_t(WeaponType::Count)>;

    // Per-stat totals, indexed by ItemModType or STAT_ARMOR_*.
    using StatArray = std::array<int32, MAX_BONUS_STAT>;
}

#endif // MOD_ARENA_BOT_STATS_DEFS_H
