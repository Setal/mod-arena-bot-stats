/*
 * This file is part of the mod-arena-bot-stats module for AzerothCore. Released under GNU GPL v2 license,
 * redistribute/modify under version 2 of the License, or (at your option) any later version.
 */

#include "ArenaBotStatsPlayerbots.h"
#include "AiFactory.h"
#include "Player.h"
#include "PlayerbotAI.h"

namespace ArenaBotStats
{
    bool IsEligibleBot(Player* player)
    {
        return player && !IsRealPlayer(player) && !IsSelfBot(player);
    }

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
}
