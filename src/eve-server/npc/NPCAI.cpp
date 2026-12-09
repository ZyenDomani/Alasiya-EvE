/*
    ------------------------------------------------------------------------------------
    LICENSE:
    ------------------------------------------------------------------------------------
    This file is part of EVEmu: EVE Online Server Emulator
    Copyright 2006 - 2016 The EVEmu Team
    For the latest information visit https://evemu.dev
    ------------------------------------------------------------------------------------
    This program is free software; you can redistribute it and/or modify it under
    the terms of the GNU Lesser General Public License as published by the Free Software
    Foundation; either version 2 of the License, or (at your option) any later
    version.

    This program is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public License along with
    this program; if not, write to the Free Software Foundation, Inc., 59 Temple
    Place - Suite 330, Boston, MA 02111-1307, USA, or go to
    http://www.gnu.org/copyleft/lesser.txt.
    ------------------------------------------------------------------------------------
    Author:        Zhur
    Rewrite:    Allan
    AI Version: 1.87
    */

/** @todo  ai update ideas
 *   method to use npc's preferred sig radius for targets
 *   finish flee and signal action methods (and determine who can use them and when)
 *      - this should take system sov, npc anomalies, destruction speed, and pirate faction
 *   add methods to check target/targeter warping out and chance of npc following (and possibly calling backup)
 *
 *
 * @later:
 *   advanced npc fleets can change formation shape during maneuvers.  send ball update with new shape but ONLY for slaves
 *   (idea...warpout...see same pc...localchat "you again??" or bcast "hey guys, that <shiptype>'s back")
 *
 * NPC__AI_LOGIC
 * NPC__AI_TRACE
 * NPC__AI_MESSAGE
 *
 */

/*  update to include newly-discovered formation data
 * [ High-Sec (1.0 - 0.8) ] ──> No Formations ──> Individual Free-for-All
 * [ Low/Mid (0.7 - 0.1) ]  ──> Post-Warp Form ──> Breaks Form on Engaged State
 * [ Null-Sec (0.0 - -1.0) ] ──> Full-Grid Form ──> Persistent Focus-Fire in Formation
 */


#include "../eve-server.h"

#include "../../eve-common/EVE_Damage.h"

#include "../Client.h"
#include "../StatisticMgr.h"
#include "../StressTestMgr.h"
#include "effects/EffectsDataMgr.h"
#include "effects/EffectsProcessor.h"
#include "inventory/AttributeEnum.h"
#include "npc/NPC.h"
#include "npc/NPCAI.h"
#include "npc/Drone.h"
#include "ship/Missile.h"
#include "ship/Ship.h"
#include "ship/modules/TurretMath.h"
#include "system/Damage.h"
#include "system/SystemBubble.h"
#include "system/BallPark.h"

NPCAI::NPCAI(NPC* mySE)
: myNPC(mySE),
m_attackTarget(nullptr),
m_missileTarget(nullptr),
m_self(mySE->GetSelf()),
m_homePoint(NULL_ORIGIN),
m_chaseTimeEnd(0),
m_flyRange(0.0),
m_flyRangeSq(0.0),
m_missileRange(0.0),
m_attackSpeed(0),
m_chaseDelayMs(0),
m_attackDelayMin(0),
m_attackDelayMax(0),
m_chaseDurationMs(0),
m_missileLaunchSpeed(0),
m_missileTimer(0),
m_warpOutTimer(0),
m_retargetTimer(0),
m_findTargetTimer(0),
m_sigRadModifier(0.0f),
m_switchTargChance(0.0f),
m_trackingSpeed(0.0f),
m_damageMultiplier(0.0f),
m_defenderChance(0.0f),
m_armorRepairDelayChance(0.0f),
m_shieldBoosterDelayChance(0.0f),
m_chaseDelayChance(0.0f),
m_chaseDurationChance(0.0f),
m_fxID(0),
m_turretID(0),
m_size(NPC::Size::None),
m_armorFxID(0),
m_shieldFxID(0),
m_maxSpeed(0),
m_cruiseSpeed(0),
m_missileID(0),
m_state(NPCAI::State::Idle),
m_maxLockedTargets(0),
m_stress(StressTestMgr::Mode::Invalid),
m_useSigRadius(false),
m_useSecondTarget(false),
m_useTargSwitching(false)
{
    assert(myNPC != nullptr);
    assert(m_self.get() != nullptr);
}

void NPCAI::Init() {
    // speeds
    m_maxSpeed = m_self->GetAttribute(AttrMaxVelocity).get_uint32();    // absolute
    m_cruiseSpeed = m_self->GetAttribute(AttrEntityCruiseSpeed).get_uint32();   // ship speed when not chasing target
    // this is just for turrets and only used by ToHit math
    m_trackingSpeed = m_self->GetAttribute(AttrTrackingSpeed).get_float();  //rad/sec
	// time between turret shots, in ms
    int32 attackSpeed = m_self->GetAttribute(AttrSpeed).get_int();

    if (m_self->HasAttribute(AttrEntityDefenderChance)) {
        m_defenderChance = m_self->GetAttribute(AttrEntityDefenderChance).get_float();
        m_defenderChance += sConfig.npc.DefenderMissileChance;
    }

    if (m_self->HasAttribute(AttrEntityMissileTypeID)) {
        m_missileID = m_self->GetAttribute(AttrEntityMissileTypeID).get_int16();
        m_missileLaunchSpeed = m_self->GetAttribute(AttrMissileLaunchDuration).get_int();
        // if they have missiles at all, then there is a slight chance for defenders.  15% default
        if (m_defenderChance < 0.1f)
            m_defenderChance = sConfig.npc.DefenderMissileChance;
        // check for missile boats and load their specific data here.  run check later for ?? = 0 to fill out others
    }
    if (m_self->HasAttribute(AttrEntityAttackDelayMin)) {
        m_attackDelayMin = m_self->GetAttribute(AttrEntityAttackDelayMin).get_int();
        m_attackDelayMax = m_self->GetAttribute(AttrEntityAttackDelayMax).get_int();
    }
    if (sConfig.npc.UseDamageMultiplier)
        m_damageMultiplier = m_self->GetAttribute(AttrDamageMultiplier).get_float();

    // sizes
	const std::string& grpName = m_self->type().groupName();
    if (EvE::icontains(grpName, "Hauler") or EvE::icontains(grpName, "Industrial")) {
        m_size = NPC::Size::Indy;
    } else if (EvE::icontains(grpName, "Capital")
            or EvE::icontains(grpName, "Dreadnought")
            or EvE::icontains(grpName, "Carrier")
            or EvE::icontains(grpName, "Supercarrier")
            or EvE::icontains(grpName, "Mothership")
            or EvE::icontains(grpName, "Titan")) {
        m_size = NPC::Size::Capital;
    } else if (EvE::icontains(grpName, "Swarm")) {
        m_size = NPC::Size::Swarm;
    } else if (EvE::icontains(grpName, "Frigate")) {
        m_size = NPC::Size::Frigate;
    } else if (EvE::icontains(grpName, "Destroyer")) {
        m_size = NPC::Size::Destroyer;
    } else if (EvE::icontains(grpName, "Cruiser")) {
        m_size = NPC::Size::Cruiser;
    } else if (EvE::icontains(grpName, "BattleCruiser")) {
        m_size = NPC::Size::BCruiser;
    } else if (EvE::icontains(grpName, "BattleShip")) {
        m_size = NPC::Size::BShip;
    } else {
        // Radius fallback for Officer / Other / Rogue Drone / Sleeper / Mission hulls
        // d31,d45,dn50,dn150,d250,dn350
        const float radius = m_self->radius();
        if (radius < 55.0f) {
            m_size = NPC::Size::Frigate;
        } else if (radius < 170.0f) {
            m_size = NPC::Size::Destroyer;
        } else if (radius < 270.0f) {
            m_size = NPC::Size::Cruiser;
        } else if (radius < 350.0f) {
            m_size = NPC::Size::BCruiser;
        } else if (radius < 1000.0f) {
            m_size = NPC::Size::BShip;
        } else {
            m_size = NPC::Size::Capital;
        }
    }

    // these are now calculated on the fly for active module fx that would alter tracking
    const double baseOpt = m_self->GetAttribute(AttrMaxRange).get_float();
    const double baseFall = m_self->GetAttribute(AttrFalloff).get_float();
    const double dbFly = m_self->GetAttribute(AttrEntityFlyRange).get_float();

    // If pure missile hull (maxRange == 0 and has missileTypeID), cache missile flight range
    if (baseOpt <= 0.0 && m_missileID > 0) {
        const ItemType* iType = sItemFactory.GetType(m_missileID);
        if (iType != nullptr) {
            const double vel  = iType->GetAttribute(AttrMaxVelocity).get_float();
            const double time = iType->GetAttribute(AttrExplosionDelay).get_float() * 0.001;
            m_missileRange = vel * time;
        }
    }

    const double initAttack = (m_missileRange > 0.0) ? (m_missileRange * 0.85) : (baseOpt + baseFall);
    m_flyRange   = (initAttack > 0.0 && dbFly > 0.0) ? std::min(dbFly, initAttack * 0.95) : dbFly;
    m_flyRangeSq = m_flyRange * m_flyRange;

    // check for elite npcs and adjust (lower) sigRadMod accordingly
    std::string name = m_self->name();
    if (EvE::icontains(name, "Arch")     or EvE::icontains(name, "Elder")
    or  EvE::icontains(name, "Dire")     or EvE::icontains(name, "Loyal")
    or  EvE::icontains(name, "Divine")   or EvE::icontains(name, "Chief")
    or  EvE::icontains(name, "Taibu")    or EvE::icontains(name, "Elite")
    or  EvE::icontains(name, "Guardian")) {
        m_sigRadModifier = 3.5f;
    }

    // ship targets
    if ((attackSpeed < 1) and (m_missileLaunchSpeed < 1)) {
        //NOTE:  these are passive npcs
        if (is_log_enabled(NPC__INFO))
            _log(NPC__INFO, "%s(%u): setting to passive.", myNPC->GetName(), myNPC->GetID());
        // set map in bubble for passives to have escort guard them?   maybe later with more advanced AI
        m_state = NPCAI::State::Passive;
        m_maxLockedTargets = 0;
        m_flyRange /= 10;             // these are all set to 200k
    } else if (m_self->HasAttribute(AttrMaxLockedTargets)) {
        m_maxLockedTargets = m_self->GetAttribute(AttrMaxLockedTargets).get_int8();
    } else {
        //m_self->GetAttribute(AttrMaxAttackTargets).get_uint32()     most npc have no data here.  use <size>+1
        m_maxLockedTargets =  std::min<int32>(10, (m_size / 50) + 2);
    }

    if (m_self->HasAttribute(AttrEntityChaseMaxDelayChance)) {
        m_chaseDelayChance = m_self->GetAttribute(AttrEntityChaseMaxDelayChance).get_float();
        m_chaseDelayMs = m_self->GetAttribute(AttrEntityChaseMaxDelay).get_int();
    }

    if (m_self->HasAttribute(AttrEntityChaseMaxDurationChance)) {
        m_chaseDurationChance = m_self->GetAttribute(AttrEntityChaseMaxDurationChance).get_float();
        m_chaseDurationMs = m_self->GetAttribute(AttrEntityChaseMaxDuration).get_int();
    }

    //AttrEntityReactionFactor = 466,  //The chance of an entity attacking the same target as its group members.  2702 entries

    // advanced AI variables - only used by sleepers on live.  will update advanced npcs to use these also
    m_useTargSwitching  = m_self->GetAttribute(AttrAI_ShouldUseTargetSwitching).get_bool();
    m_useSecondTarget   = m_self->GetAttribute(AttrAI_ShouldUseSecondaryTarget).get_bool();
    m_useSigRadius      = m_self->GetAttribute(AttrAI_ShouldUseSignatureRadius).get_bool();
    if (m_self->HasAttribute(AttrAI_ChanceToNotTargetSwitch))
        m_switchTargChance = 1.0f - m_self->GetAttribute(AttrAI_ChanceToNotTargetSwitch).get_float();

    // disallowOffensiveModifiers  If this module is in use and this attribute is 1, then offensive modules cannot be used on the ship if they apply modifiers for the duration of their effect. If this is put on a ship or NPC with value of 1, then the ship or NPC are immune to offensive modifiers (target jamming, tracking disruption etc.)
    // 459 entries

    // m_self->GetAttribute(AttrEwImmuneTarget).get_bool();

    // make map of available 'modules' for this npc so the AI knows what it has access to

    // booster cycle time
    int32 shieldBoosterMs = m_self->GetAttribute(AttrEntityShieldBoostDuration).get_uint32();
    // this is chance an npc has of delaying boost (if applicable)
    if (m_self->HasAttribute(AttrEntityShieldBoostDelayChance)) {
        m_shieldBoosterDelayChance = m_self->GetAttribute(AttrEntityShieldBoostDelayChance).get_float();
    } else if (m_self->HasAttribute(AttrEntityShieldBoostDelayChanceSmall)) {
        m_shieldBoosterDelayChance = m_self->GetAttribute(AttrEntityShieldBoostDelayChanceSmall).get_float();
    } else if (m_self->HasAttribute(AttrEntityShieldBoostDelayChanceMedium)) {
        m_shieldBoosterDelayChance = m_self->GetAttribute(AttrEntityShieldBoostDelayChanceMedium).get_float();
    } else if (m_self->HasAttribute(AttrEntityShieldBoostDelayChanceLarge)) {
        m_shieldBoosterDelayChance = m_self->GetAttribute(AttrEntityShieldBoostDelayChanceLarge).get_float();
    }

    // repper cycle time
    int32 armorRepairMs = m_self->GetAttribute(AttrEntityArmorRepairDuration).get_int();
    // this is chance an npc has of delaying rep (if applicable)
    if (m_self->HasAttribute(AttrEntityArmorRepairDelayChance)) {
        m_armorRepairDelayChance = m_self->GetAttribute(AttrEntityArmorRepairDelayChance).get_float();
    } else if (m_self->HasAttribute(AttrEntityArmorRepairDelayChanceSmall)) {
        m_armorRepairDelayChance = m_self->GetAttribute(AttrEntityArmorRepairDelayChanceSmall).get_float();
    } else if (m_self->HasAttribute(AttrEntityArmorRepairDelayChanceMedium)) {
        m_armorRepairDelayChance = m_self->GetAttribute(AttrEntityArmorRepairDelayChanceMedium).get_float();
    } else if (m_self->HasAttribute(AttrEntityArmorRepairDelayChanceLarge)) {
        m_armorRepairDelayChance = m_self->GetAttribute(AttrEntityArmorRepairDelayChanceLarge).get_float();
    }

    sFxDataMgr.GetTypeEffect(m_self->typeID(), m_effectMap);
    //    concordWarpScramble =   3713,     // effects.WarpScramble
    // concordModifyTargetSpeed =   3714,     // effects.ModifyTargetSpeed
    for (const auto& effect : m_effectMap) {
        switch (effect.effectID) {
            // Self & Remote Repairs
            case EvE::GFXID::shieldBoosting:  {
                m_shieldFxID = effect.effectID;
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(399)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(399);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(399)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Indy:
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(10836)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(10836);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(10836)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::BShip: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(10838)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(10838);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(10838)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Capital: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(20703)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(20703);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(20703)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                }
            } break;

            case EvE::GFXID::entityShieldBoostingSmall: {
                m_shieldFxID = effect.effectID;
                if (shieldBoosterMs < 1000)
                    shieldBoosterMs = sItemFactory.GetType(399)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(399);
                slot.targetSE = myNPC;
                slot.durationMs = shieldBoosterMs;
                slot.modifier = sItemFactory.GetType(399)->GetAttribute(AttrShieldBonus).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;
            case EvE::GFXID::entityShieldBoostingMedium: {
                m_shieldFxID = effect.effectID;
                if (shieldBoosterMs < 1000)
                    shieldBoosterMs = sItemFactory.GetType(10836)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(10836);
                slot.targetSE = myNPC;
                slot.durationMs = shieldBoosterMs;
                slot.modifier = sItemFactory.GetType(10836)->GetAttribute(AttrShieldBonus).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;
            case EvE::GFXID::entityShieldBoostingLarge: {
                m_shieldFxID = effect.effectID;
                if (shieldBoosterMs < 1000)
                    shieldBoosterMs = sItemFactory.GetType(10838)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(10838);
                slot.targetSE = myNPC;
                slot.durationMs = shieldBoosterMs;
                slot.modifier = sItemFactory.GetType(10838)->GetAttribute(AttrShieldBonus).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::NPCRemoteShieldBoost: {
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(3586)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3586);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(3586)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Indy:
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(3596)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3596);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(3596)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::BShip: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(3606)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3606);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(3606)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Capital: {
                        if (shieldBoosterMs < 1000)
                            shieldBoosterMs = sItemFactory.GetType(3616)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3616);
                        slot.targetSE = myNPC;
                        slot.durationMs = shieldBoosterMs;
                        slot.modifier = sItemFactory.GetType(3616)->GetAttribute(AttrShieldBonus).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                }
            } break;

            case EvE::GFXID::remoteHullRepair: {
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        m_moduleMap.emplace(effect.effectID, 524);
                    } break;
                    case NPC::Size::Indy:
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        m_moduleMap.emplace(effect.effectID, 3653);
                    } break;
                    case NPC::Size::BShip:
                    case NPC::Size::Capital: {
                        m_moduleMap.emplace(effect.effectID, 3663);
                    } break;
                }
            } break;

            case EvE::GFXID::armorRepair: {
                // guid 3530 (small)  3540 (large)  AttrArmorDamageAmount
                m_armorFxID = effect.effectID;
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(3530)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3530);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(3530)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Indy:
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(3528)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3528);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(3528)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::BShip: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(3538)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(3538);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(3538)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Capital: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(20701)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(20701);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(20701)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                }
            } break;

            case EvE::GFXID::entityArmorRepairingSmall: {
                m_armorFxID = effect.effectID;
                if (armorRepairMs < 1000)
                    armorRepairMs = sItemFactory.GetType(523)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(523);
                slot.targetSE = myNPC;
                slot.durationMs = armorRepairMs;
                slot.modifier = sItemFactory.GetType(523)->GetAttribute(AttrArmorDamageAmount).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::entityArmorRepairingMedium: {
                m_armorFxID = effect.effectID;
                if (armorRepairMs < 1000)
                    armorRepairMs = sItemFactory.GetType(3528)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(3528);
                slot.targetSE = myNPC;
                slot.durationMs = armorRepairMs;
                slot.modifier = sItemFactory.GetType(3528)->GetAttribute(AttrArmorDamageAmount).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::entityArmorRepairingLarge: {
                m_armorFxID = effect.effectID;
                if (armorRepairMs < 1000)
                    armorRepairMs = sItemFactory.GetType(3538)->GetAttribute(AttrDuration).get_float();
                ModuleSlot slot(3538);
                slot.targetSE = myNPC;
                slot.durationMs = armorRepairMs;
                slot.modifier = sItemFactory.GetType(3538)->GetAttribute(AttrArmorDamageAmount).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::targetArmorRepair:
            case EvE::GFXID::NPCRemoteArmorRepair: {
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(11355)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(11355);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(11355)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Indy:
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(11357)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(11357);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(11357)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::BShip: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(11359)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(11359);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(11359)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                    case NPC::Size::Capital: {
                        if (armorRepairMs < 1000)
                            armorRepairMs = sItemFactory.GetType(24569)->GetAttribute(AttrDuration).get_float();
                        ModuleSlot slot(24569);
                        slot.targetSE = myNPC;
                        slot.durationMs = armorRepairMs;
                        slot.modifier = sItemFactory.GetType(24569)->GetAttribute(AttrArmorDamageAmount).get_float();
                        m_moduleMap.emplace(effect.effectID, std::move(slot));
                    } break;
                }
            } break;

            // Tackle & EWAR (offensive)
            case EvE::GFXID::warpScramble: {
                // guid 447  bright red/orange
                ModuleSlot slot(447);
                const ItemType* iType = sItemFactory.GetType(447);
                slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                slot.modifier = iType->GetAttribute(AttrWarpScrambleStrength).get_float();  //105
                slot.range = iType->GetAttribute(AttrMaxRange).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::modifyTargetSpeed:  //decreaseTargetSpeed
            case EvE::GFXID::modifyTargetSpeed2: {
                // guid 526  white/cyan
                ModuleSlot slot(526);
                const ItemType* iType = sItemFactory.GetType(526);
                slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                slot.modifier = iType->GetAttribute(AttrSpeedBonus).get_float();  //20
                slot.range = iType->GetAttribute(AttrMaxRange).get_float();
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            // ECM / Damp / Tracking Disruption / Neut
            case EvE::GFXID::entitySensorDampen: { // guid 1968
                ModuleSlot slot(1968);
                const ItemType* iType = sItemFactory.GetType(1968);
                slot.durationMs = iType->GetAttribute(AttrDuration).get_float(); //73
                    slot.modifier = iType->GetAttribute(AttrMaxTargetRangeBonus).get_float(); //309
            //-both-
              //      slot.modifier = iType->GetAttribute(scanResolutionBonus).get_float();  //566
                slot.range = iType->GetAttribute(AttrMaxRange).get_float();
                // this also has 'falloff' (158)  range+falloff = 50% effective.  range+falloff+falloff=max range
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::entityTrackingDisrupt: { // guid 1978
                ModuleSlot slot(1978);
                const ItemType* iType = sItemFactory.GetType(1978);
                slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                slot.modifier = iType->GetAttribute(AttrFalloffBonus).get_float();  //349
                slot.range = 20000;  //not defined in item.  default to 20km
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

            case EvE::GFXID::entityCapacitorDrain: {  // guid 533
                ModuleSlot slot(533);
                const ItemType* iType = sItemFactory.GetType(533);
                slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                slot.modifier = iType->GetAttribute(AttrEnergyDestabilizationAmount).get_float();
                slot.range = iType->GetAttribute(AttrMaxRange).get_float(); //54
                m_moduleMap.emplace(effect.effectID, std::move(slot));
                // this also affects delay chance (1015-1020)
            } break;

            case EvE::GFXID::ewTargetPaint: {
                ModuleSlot slot(12709);
                const ItemType* iType = sItemFactory.GetType(12709);
                if (m_self->HasAttribute(AttrEntityTargetPaintDuration)) {
                    slot.durationMs = m_self->GetAttribute(AttrEntityTargetPaintDuration).get_float();
                } else {
                    // npc duration not defined; fallback to module duration
                    slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                }
                slot.modifier = iType->GetAttribute(AttrSignatureRadiusBonus).get_float();
                slot.range = iType->GetAttribute(AttrMaxRange).get_float();  //54
                // this also has 'falloff' (158)  range+falloff = 50% effective.  range+falloff+falloff=max range
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;

    // todo:  check for others here...
    //	• ECM Jammer (1957): AttrScanGravimetricStrengthBonus (238..241) <<-- this isnt right here.
            case EvE::GFXID::remoteEcmBurst: {
                ModuleSlot slot(1957);
                const ItemType* iType = sItemFactory.GetType(1957);
                if (m_self->HasAttribute(AttrentityRemoteECMDuration)) {
                    slot.durationMs = m_self->GetAttribute(AttrentityRemoteECMDuration).get_float();
                } else {
                    // npc duration not defined; fallback to module duration
                    slot.durationMs = iType->GetAttribute(AttrDuration).get_float();  //73
                }
                slot.modifier = iType->GetAttribute(AttrScanGravimetricStrengthBonus).get_float();
                slot.range = iType->GetAttribute(AttrMaxRange).get_float(); //54
                // this also has 'falloff' (158)  range+falloff = 50% effective.  range+falloff+falloff=max range
                m_moduleMap.emplace(effect.effectID, std::move(slot));
            } break;
        }
    }

    // set capabilities, turretIDs and verify missile timer
    if ((m_missileID > 0) and (m_missileLaunchSpeed <= 100)) {
        if (attackSpeed > 1000) {
            m_missileLaunchSpeed = attackSpeed;
        } else {
            switch (m_size) {
                case NPC::Size::Swarm: {
                    m_missileLaunchSpeed = 2500;
                } break;
                case NPC::Size::Frigate: {
                    m_missileLaunchSpeed = 3000;
                } break;
                case NPC::Size::Destroyer: {
                    m_missileLaunchSpeed = 4000;
                } break;
                case NPC::Size::Cruiser: {
                    m_missileLaunchSpeed = 5500;
                } break;
                case NPC::Size::BCruiser: {
                    m_missileLaunchSpeed = 7500;
                } break;
                case NPC::Size::BShip: {
                    m_missileLaunchSpeed = 10000;
                } break;
                // no default on purpose
            }
        }
    }

    /** ccp's gfx maps are wrong, so this custom gfx map for npcs will fix that data
     * we are setting turret and charge typeIDs based on faction, hull, range and dmg.
     *   -allan  30Nov26
     */
    enum : uint8 { DmgEM = 0, DmgTherm = 1, DmgKin = 2, DmgExp = 3 };

    const float dmg[4] = {
        myNPC->GetEM(),
        myNPC->GetThermal(),
        myNPC->GetKinetic(),
        myNPC->GetExplosive()
    };

    uint8 primaryDmg = DmgEM;
    float maxDmg = dmg[0];
    for (uint8 i = 1; i < 4; ++i) {
        if (dmg[i] > maxDmg) {
            maxDmg = dmg[i];
            primaryDmg = i;
        }
    }

    if (maxDmg <= 0.1f)
        primaryDmg = static_cast<uint8>(MakeRandomUInt(0, 3));

    uint16 effectID = 0;
    uint16 turretID = 0;
    uint16 chargeID = 0;
    const bool isSniper = (m_self->GetAttribute(AttrMaxRange).get_int() > m_self->GetAttribute(AttrFalloff).get_int());
    switch (myNPC->GetWarFactionID()) {
        // lasers
        case Faction::Sanshas:
        case Faction::BloodRaider: {
            effectID = EvE::GFXID::targetAttack;
            // laser, multifreq, radio  (deep red)
            switch (m_size) {
                case NPC::Size::Swarm:  // laser, multifreq, radio  (deep red)
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 454; //med beam laser
                        chargeID = 239;//     Radio S
                    } else {
                        turretID = 451; //dual pulse laser
                        chargeID = 246;//     Multifrequency S
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 459; //heavy beam laser
                        chargeID = 247;//     Radio M
                    } else {
                        turretID = 458; //heavy pulse laser
                        chargeID = 254;//     Multifrequency M
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 464; //tachyon beam laser
                        chargeID = 255;//     Radio L
                    } else {
                        turretID = 462; //mega pulse laser
                        chargeID = 262;//     Multifrequency L
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20444; // Dual Giga Pulse Laser
                        chargeID = 17688;//     Radio XL
                    } else {
                        turretID = 20446; // Dual Giga Beam Laser
                        chargeID = 17686;//     Multifrequency XL
                    }
                } break;
                // no default on purpose
            }
        } break;

        case Faction::Amarr:    // laser, multi or gamma, std or uv (gold-yellow & white-blue)
        case Faction::Khanid: {
            effectID = EvE::GFXID::targetAttack;
            // laser, multi or gamma, std or uv (gold-yellow & white-blue)
            switch (m_size) {
                case NPC::Size::Swarm:
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 454; //med beam laser
                        chargeID = (primaryDmg == DmgEM) ? 242 : 243;//     Standard S  243 Ultraviolet
                    } else {
                        turretID = 452; //dual pulse laser
                        chargeID = (primaryDmg == DmgEM) ? 245 : 246;//     Gamma S  246 Multifrequency
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 459; //heavy beam laser
                        chargeID = (primaryDmg == DmgEM) ? 250 : 251;//     Standard M  251 Ultraviolet
                    } else {
                        turretID = 458; //heavy pulse laser
                        chargeID = (primaryDmg == DmgEM) ? 253 : 254;//     Gamma M  254 Multifrequency
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 464; //tachyon beam laser
                        chargeID = (primaryDmg == DmgEM) ? 258 : 259;//     Standard L  259 Ultraviolet
                    } else {
                        turretID = 462; //mega pulse laser
                        chargeID = (primaryDmg == DmgEM) ? 261 : 252;//     Gamma L  252 Multifrequency
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20444; // Dual Giga Pulse Laser
                        chargeID = (primaryDmg == DmgEM) ? 17690 : 17692;//      Standard XL  17692 Ultraviolet
                    } else {
                        turretID = 20446; // Dual Giga Beam Laser
                        chargeID = (primaryDmg == DmgEM) ? 17680 : 17686;//     Gamma XL  17686 Multifrequency
                    }
                } break;
                // no default on purpose
            }
        } break;

        case Faction::Sleeper: {
            effectID = EvE::GFXID::targetAttack;
            // laser, gamma, xray (gold-amber, emerald green)
            switch (m_size) {
                case NPC::Size::Swarm:
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 454; //med beam laser
                        chargeID = 244;//     Xray S
                    } else {
                        turretID = 451; //dual pulse laser
                        chargeID = 245;//     Gamma S
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 459; //heavy beam laser
                        chargeID = 252;//     Xray M
                    } else {
                        turretID = 458; //heavy pulse laser
                        chargeID = 253;//     Gamma M
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 464; //tachyon beam laser
                        chargeID = 260;//     Xray L
                    } else {
                        turretID = 462; //mega pulse laser
                        chargeID = 261;//     Gamma L
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20444; // Dual Giga Pulse Laser
                        chargeID = 17694;//       Xray XL
                    } else {
                        turretID = 20446; // Dual Giga Beam Laser
                        chargeID = 17680;//      Gamma XL
                    }
                } break;
                // no default on purpose
            }
        } break;

        // hybrids
        case Faction::CONCORD:     // hybrid, antimatter, iron or tungsten
        case Faction::Caldari:     // hybrid, antimatter, iron or tungsten
        case Faction::Guristas:    // hybrid, antimatter, iron or tungsten
        case Faction::MordusLegion: {
            effectID = EvE::GFXID::projectileFired;
            // hybrid, antimatter, iron or tungsten
            switch (m_size) {
                case NPC::Size::Swarm:
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 565; // 150mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 215 : 216;//     Iron Charge S  216 Tungsten
                    } else {
                        turretID = 564; // light neutron blaster
                        chargeID = 222;//     Antimatter Charge S
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 570; // 250mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 223 : 224;//     Iron Charge M  224 Tungsten
                    } else {
                        turretID = 568; // heavy neutron blaster
                        chargeID = 230;//     Antimatter Charge M
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 574; // 425mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 231 : 232;//     Iron Charge L 232 Tungsten
                    } else {
                        turretID = 573; // neutron blaster cannon
                        chargeID = 238;//     Antimatter Charge L
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20448; // Dual 1000mm Railgun
                        chargeID = (primaryDmg == DmgTherm) ? 17652 : 17660;//      Iron Charge XL 17660 Tungsten
                    } else {
                        turretID = 20450; // Ion Siege Blaster Cannon
                        chargeID = 17648;//      Antimatter Charge XL
                    }
                } break;
                // no default on purpose
            }
        } break;

        case Faction::Gallente:       // hybrid, antimatter, lead or iron (blue-white plasma)
        case Faction::Serpentis: {
            effectID = EvE::GFXID::projectileFired;
            // hybrid, antimatter, lead or iron (blue-white plasma)
            switch (m_size) {
                case NPC::Size::Swarm:
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 565; // 150mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 215 : 216;//     Iron Charge S  218 Lead
                    } else {
                        turretID = 564; // light neutron blaster
                        chargeID = 222;//     Antimatter Charge S
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 570; // 250mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 223 : 226;//     Iron Charge M  226 Lead
                    } else {
                        turretID = 568; // heavy neutron blaster
                        chargeID = 230;//     Antimatter Charge M
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 572; // dual 250mm railgun
                        chargeID = (primaryDmg == DmgTherm) ? 231 : 234;//     Iron Charge L 234 Lead
                    } else {
                        turretID = 573; // neutron blaster cannon
                        chargeID = 238;//     Antimatter Charge L
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20448; // Dual 1000mm Railgun
                        chargeID = (primaryDmg == DmgTherm) ? 17652 : 17654; //      Iron Charge XL  17654 Lead
                    } else {
                        turretID = 20450; // Ion Siege Blaster Cannon
                        chargeID = 17648; //  Antimatter Charge XL
                    }
                } break;
                // no default on purpose
            }
        } break;

        // projectiles
        case Faction::Thukker:    // projectile, phased plasma or fusion, emp or tit sabot (orange-yellow exp, blue-white kin)
        case Faction::Angel:      // projectile, phased plasma or fusion, emp or tit sabot (orange-yellow exp, blue-white kin)
        case Faction::Minmatar: {
            effectID = EvE::GFXID::projectileFired;
            // projectile, phased plasma or fusion, emp or tit sabot (orange-yellow exp, blue-white kin)
            switch (m_size) {
                case NPC::Size::Swarm:
                case NPC::Size::Frigate:
                case NPC::Size::Destroyer: {
                    if (isSniper) {
                        turretID = 488; // 280mm howitzer
                        chargeID = (primaryDmg == DmgEM) ? 185 : 182;//   emp  182 tit sabot
                    } else {
                        turretID = 485; // 150mm light ac
                        chargeID = (primaryDmg == DmgTherm) ? 184 : 183;//   phased plasma S  183 fusion
                    }
                } break;
                case NPC::Size::Cruiser:
                case NPC::Size::BCruiser: {
                    if (isSniper) {
                        turretID = 493; // 720mm howitzer
                        chargeID = (primaryDmg == DmgEM) ? 193 : 190;//   emp  190 tit sabot
                    } else {
                        turretID = 491; // 425mm ac
                        chargeID = (primaryDmg == DmgTherm) ? 192 : 191;//  phased plasma M   191 fusion
                    }
                } break;
                case NPC::Size::BShip: {
                    if (isSniper) {
                        turretID = 498; // 1400mm howitzer
                        chargeID = (primaryDmg == DmgEM) ? 201 : 198;//   emp  198 tit sabot
                    } else {
                        turretID = 496; // 800mm arty
                        chargeID = (primaryDmg == DmgTherm) ? 200 : 199;//  phased plasma L  199 fusion
                    }
                } break;
                case NPC::Size::Capital: {
                    if (isSniper) {
                        turretID = 20452; // 6x2500mm Repeating Artillery
                        chargeID = (primaryDmg == DmgEM) ? 17668 : 17676;//   EMP XL  17678 Titanium Sabot XL
                    } else {
                        turretID = 20454; // Quad 3500mm Siege Artillery
                        chargeID = (primaryDmg == DmgTherm) ? 17674 : 17670;//     Phased Plasma XL   17670 Fusion XL
                    }
                } break;
                // no default on purpose
            }
        } break;

        // mixed
        case Faction::RogueDrone: {
            // ofc, these are special...because they are self-aware hybrids, they use a bit of everything.
            // [laser, xray, uv] or [projectile, phased plasma, carbonized lead]
            bool useLaser = false;
            const float energyDmg = myNPC->GetEM() + myNPC->GetThermal();
            const float projDmg   = myNPC->GetKinetic() + myNPC->GetExplosive();
            if (energyDmg > projDmg) {
                useLaser = true;
            } else if (projDmg > energyDmg) {
                useLaser = false;
            } else {
                // True omni/equal split (or zero turret dmg): fall back to Mersenne Twister 50/50
                useLaser = IsEven(MakeRandomInt());
            }

            if (useLaser) {
                effectID = EvE::GFXID::targetAttack;
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (isSniper) {
                            turretID = 454; //med beam laser
                            chargeID = 244;//     Xray S
                        } else {
                            turretID = 451; //dual pulse laser
                            chargeID = 243;//     Ultraviolet S
                        }
                    } break;
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (isSniper) {
                            turretID = 459; //heavy beam laser
                            chargeID = 252;//     Xray M
                        } else {
                            turretID = 458; //heavy pulse laser
                            chargeID = 251;//     Ultraviolet M
                        }
                    } break;
                    case NPC::Size::BShip: {
                        if (isSniper) {
                            turretID = 464; //tachyon beam laser
                            chargeID = 260;//     Xray L
                        } else {
                            turretID = 462; //mega pulse laser
                            chargeID = 259;//     Ultraviolet L
                        }
                    } break;
                    case NPC::Size::Capital: {
                        if (isSniper) {
                            turretID = 20444; // Dual Giga Pulse Laser
                            chargeID = 255;//     Radio L
                        } else {
                            turretID = 20446; // Dual Giga Beam Laser
                            chargeID = 262;//     Multifrequency L
                        }
                    } break;
                    // no default on purpose
                }
            } else {
                effectID = EvE::GFXID::projectileFired;
                switch (m_size) {
                    case NPC::Size::Swarm:
                    case NPC::Size::Frigate:
                    case NPC::Size::Destroyer: {
                        if (isSniper) {
                            turretID = 488; // 280mm howitzer
                            chargeID = 178;//   Carbonized Lead
                        } else {
                            turretID = 485; // 150mm light ac
                            chargeID = 184;//   phased plasma S
                        }
                    } break;
                    case NPC::Size::Cruiser:
                    case NPC::Size::BCruiser: {
                        if (isSniper) {
                            turretID = 493; // 720mm howitzer
                            chargeID = 186;//   Carbonized Lead
                        } else {
                            turretID = 491; // 425mm ac
                            chargeID = 192;//  phased plasma M
                        }
                    } break;
                    case NPC::Size::BShip: {
                        if (isSniper) {
                            turretID = 498; // 1400mm howitzer
                            chargeID = 194;//   Carbonized Lead
                        } else {
                            turretID = 496; // 800mm arty
                            chargeID = 200;//  phased plasma L
                        }
                    } break;
                    case NPC::Size::Capital: {
                        if (isSniper) {
                            turretID = 20452; // 6x2500mm Repeating Artillery
                            chargeID = 17664;//     Carbonized Lead XL
                        } else {
                            turretID = 20454; // Quad 3500mm Siege Artillery
                            chargeID = 17674;//     Phased Plasma XL
                        }
                    } break;
                        // no default on purpose
                }
            }
        } break;

        // unknown/incomplete/none
        case Faction::SistersOfEVE:    // unknown yet
        case Faction::Syndicate:       // unknown yet
        case Faction::Society:         // unknown yet
        case Faction::Jove:            // unknown yet
        case Faction::Ammatar:         // unknown yet
        case Faction::ORE:             // non-aggressive gallente faction
        case Faction::InterBus: {      // non-aggressive
            effectID = 0;
        } break;
    }

    m_turretID = turretID;
    m_fxID = effectID;

    // put weapons in module map
    if (effectID > 0 and turretID > 0) {
        ModuleSlot weaponSlot(turretID, chargeID);
        if (attackSpeed < 1000) {
            _log(NPC__WARNING, "NPC::INIT - %s(%u) has effect, turret, but no attackSpeed", \
                    m_self->name(), m_self->itemID());
            attackSpeed = 4500;
        }
        weaponSlot.durationMs = attackSpeed;
        m_moduleMap.emplace(effectID, std::move(weaponSlot));
    }

    m_attackSpeed = attackSpeed;

    if (m_moduleMap.empty() and (m_missileID == 0)) {
        if (is_log_enabled(NPC__AI_MESSAGE))
    	    _log(NPC__AI_MESSAGE, "Created %s(%u) as passive %s %s.",  \
                    m_self->name(), m_self->itemID(), sDataMgr.GetFactionName(myNPC->GetWarFactionID()).c_str(), \
                    GetSizeName());
        return;
    }

    if (is_log_enabled(NPC__AI_MESSAGE)) {
        _log(NPC__AI_MESSAGE, "Created %s(%u), a %s %s %s.  GFX: %s, Turret: %s, Charge: %s, Missile: %s", \
                m_self->name(), m_self->itemID(), sDataMgr.GetFactionName(myNPC->GetWarFactionID()).c_str(), \
                (isSniper ? "Sniper" : "Brawler"), GetSizeName(), sFxDataMgr.GetEffectName(effectID).c_str(), \
                sDataMgr.GetTypeName(turretID), sDataMgr.GetTypeName(chargeID), sDataMgr.GetTypeName(m_missileID));

        sLog.Warning("NPCAI::INIT()", "module map dump:");
        for (auto& cur : m_moduleMap)
            _log(NPC__AI_MESSAGE, "%s(%i), using %s(%u)", sFxDataMgr.GetEffectName(cur.first).c_str(), cur.first, \
                sDataMgr.GetTypeName(cur.second.moduleTypeID), cur.second.moduleTypeID);
    }
}

void NPCAI::Process() {
    if (m_warpOutTimer.Check(false)) {
        // timer hit, time to warp away....
        WarpOut();
        return;
    }

    if (m_missileTimer.Enabled() and m_missileTimer.Check()) {
        LaunchMissile(m_missileID, m_attackTarget);
        if (m_stress)
            sStressTest.RecordMissile(myNPC);
    }

    MoveData* mData = myNPC->GetMoveData();
    if (mData->SkipTic())
        return;

/* works but not implemented yet
 * 20:14:24 [NPC AI Msg] Squad Leader 750000001 commanding all squad members to <FOCUS FIRE> on kitty
 *
    // Inside the Squad Leader's AI cycle frame:  (not implemented yet)
    if (myNPC->IsSquadLeader() and (m_attackTarget != nullptr)) {
        Squad* mySquad = myNPC->GetSquad();

        // Check if the squad needs a focus-fire target reassignment
        if ((mySquad != nullptr) and (mySquad->GetSquadTarget() != m_attackTarget)) {

            // use leaders reaction factor to determine group effort
            // should also take 'tacticalTier' into consideration here
            mySquad->GetTier();  will return Squad::Tier::x

            float reactionChance = m_self->GetAttribute(AttrEntityReactionFactor).get_float();

            if (MakeRandomFloat() < reactionChance) {
                _log(NPC__AI_MESSAGE, "Squad Leader %u commanding all squad members to <FOCUS FIRE> on %s",
                     myNPC->GetID(), m_attackTarget->GetName());

                mySquad->SetSquadTarget(m_attackTarget);

                // Wake up the other rats in the squad to re-evaluate their locks immediately
                for (NPC* member : mySquad->GetMembers()) {
                    if (member && member != myNPC && member->GetAI()) {
                        member->GetAI()->SwitchTarget(); // force update
                    }
                }
            }
        }
        // Every few processing frames, the leader directs the squad
        if (MakeRandomUInt() < 25) {
            // Directive 1: Broadcast the Focus-Fire Target to the squad
            myNPC->GetSquad()->SetSquadTarget(m_attackTarget);
            // Directive 2: Special Commander Ability (e.g., Fleet Shield Boost Signal)
            if (myNPC->GetCommandRank() == NPCAI::Rank::Commander && InOptimalRange(m_attackTarget)) {
                _log(NPC__AI_MESSAGE, "Leader %u activating fleet-wide Tracking Link enhancement!", myNPC->GetID());
                // Execute an overarching broadcast effect to buff all teammates in the vector
                for (NPC* member : myNPC->GetSquad()->GetMembers()) {
                    if (member && member != myNPC) {
                        // update this to use config option
                        member->ApplyTrackingBoost(15.0f); // +15% tracking speed buff
                    }
                }
            }
        }
    }
*/
    //  (not implemented yet)
    /*
    if (BallPark::GetBallMode() == Destiny::Ball::Mode::FORMATION) {
        if (m_attackTarget != nullptr) {
            Vector3d delta = m_attackTarget->GetPosition() - myNPC->GetPosition();
            double currentDistance = delta.Length();

            // If a brawling frigate realizes the target is far beyond its
            // optimal range, it breaks ranks to execute an independent tackle burn!
            // should we check for ability to tackle first?  well, yeah...duh
            if (m_size == NPC::Size::Frigate && currentDistance > (m_optimalRange * 1.5f)) {
                _log(NPC__AI_LOGIC, "%s breaking formation to engage independent tackle at %.0fm.",
                     myNPC->GetName(), currentDistance);

                SetChasing(m_attackTarget);
                return;
            }
        }
    }*/

    if (m_retargetTimer.Check()) {
        // make sure player count is still high enough to target-switch
        if (myNPC->SysBubble() != nullptr)
            if (myNPC->SysBubble()->CountPlayers() > 1) {
                if (is_log_enabled(NPC__AI_LOGIC))
                    _log(NPC__AI_LOGIC, "%s retarget hit. Clear target for re-evaluation.", myNPC->GetName());

                ClearTarget(m_attackTarget);
            }

        // either way, kill the timer
        m_retargetTimer.Disable();
    }

    /* NPCAI::State definitions   -allan 25July15  (UD 1June16)  (UD/RW Sept25) (again 29Nov26)
     *   Idle,       // not doing anything, nothing in sight....idle.  call Wander() to loosely orbit random object in bubble ~10-20k at 1/2 orbit speed
     *   Chasing,    // target within npc sight range.  attacking begins here.  use m_maxSpeed to get within falloff
     *   Following,  // between optimal and falloff.  try to get closer, but still orbiting and attacking
     *   Engaged,    // actively fighting (in orbit).  use m_cruiseSpeed.
     *   Fleeing,    // running away....use m_maxSpeed then warp away once out of range	(does this make sense??)
     *   Signaling   // calling for help..use m_cruiseSpeed *2 to speed tank while calling for reinforcements
     *   WarpOut        // may no longer be used/needed as state check
     *   WarpFollow
     *   Passive     // no attack
     *   Delay       // speedboost timed delay
     */

    switch(m_state) {
        // passive npcs can warp out, so check this first
        case NPCAI::State::WarpOut: {
            // do nothing here until warp is complete
            return;
        } break;

        case NPCAI::State::RandomWander: {
            // this is for stress fleets - leader npc traveling in random directions
            if (IsEven(MakeRandomUInt())) {
                // pic random direction
                Vector3d dir(MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f));
                mData->SetHeading(dir);
                mData->SetTargetPoint(dir * 1e6);
                BallPark::GotoDirection(mData);
                BallPark::SetSpeedFraction(mData, MakeRandomFloat(0.5f, 1.0f));
            }
            return;
        } break;

        case NPCAI::State::Idle: {
            SystemBubble* pBubble = myNPC->SysBubble();
            // while npc waiting to warp-in, bubble is null
            if (!m_stress and (pBubble == nullptr)) {
                myNPC->SystemMgr()->AddNPC(myNPC);
                pBubble = myNPC->SysBubble();
                if (pBubble == nullptr)
                    return;
            }

            if (pBubble->IsNormal() and !m_stress)
                return;

            // these npcs dont wander;  stop and wait until player enters
            if (!m_stress and (pBubble->IsAnomaly() or pBubble->IsIncursion() or pBubble->IsMission())) {
                if (mData->IsMoving())
                    BallPark::Stop(mData);
                return;
            }

            if (!m_stress and !pBubble->HasPlayers() and (myNPC->SystemMgr()->PlayerCount() > 0)) {
                if (sConfig.npc.IdleWander)
                    SetWander();
                return;
            }

            // we are truly idle and there are players in bubble
            if (!m_findTargetTimer.Enabled()) {
                if (!m_stress and (m_attackDelayMin > 0) and IsEven(MakeRandomInt())) {
                    int32 delay = MakeRandomInt(m_attackDelayMin, m_attackDelayMax);
                    m_findTargetTimer.Start(delay);
                    if (is_log_enabled(NPC__AI_TRACE))
                        _log(NPC__AI_TRACE, "%s(%u) has attack delay.  Setting target delay timer of %ims.", \
                            myNPC->GetName(), myNPC->GetID(), delay);
                } else if (HasTurret() and (m_attackSpeed > 0)) {
                    m_findTargetTimer.Start(m_attackSpeed);
                    if (is_log_enabled(NPC__AI_TRACE))
                        _log(NPC__AI_TRACE, "%s(%u) has no attack delay.  Setting target timer to %ims", \
                                myNPC->GetName(), myNPC->GetID(), m_attackSpeed);
                } else if (m_missileLaunchSpeed > 0) {
                    m_findTargetTimer.Start(m_missileLaunchSpeed);
                    if (is_log_enabled(NPC__AI_TRACE))
                        _log(NPC__AI_TRACE, "%s(%u) has no attack delay.  Setting target timer to %ims", \
                                myNPC->GetName(), myNPC->GetID(), m_missileLaunchSpeed);
                } else {
                    if (is_log_enabled(NPC__AI_TRACE))
                        _log(NPC__AI_TRACE, "%s(%u) has no attack delay or speed.  Setting to passive", \
                            myNPC->GetName(), myNPC->GetID());
                    m_state = NPCAI::State::Passive;
                }

                return;
            }

            // revert to old working code until i get time to update all the new shit
            if (m_findTargetTimer.Check()) {
                if (m_stress) {
                    // targeting for stress fleets
                    Target(sStressTest.GetEnemyTarget(myNPC->SysBubble()->GetID(), myNPC->GetWarFactionID()));
                    return;
                } else {
                    std::vector<Client*> clientVec;
                    myNPC->SysBubble()->GetPlayers(clientVec); // what about player drones?  yes...later
                    for (auto& cur : clientVec) {
                        if (cur->IsInvul())
                            continue;
                        if (cur->GetShipSE() == nullptr)
                            continue;
                        if (cur->InPod()) {
                            if (sConfig.npc.TargetPod) {
                                if (myNPC->SystemMgr()->GetSecurityRating() > sConfig.npc.TargetPodSec)
                                    continue;
                            } else {
                                continue;
                            }
                        }
                        // also check to see if <cur> is targeting us before return
                        Vector3d delta = cur->GetShipSE()->GetPosition() - myNPC->GetPosition();
                        if (delta.LengthSq() > m_self->GetAttribute(AttrEntityAttackRange).get_float())
                            continue;

                        // got a good target.  get out of here
                        Target(cur->GetShipSE());
                        return;
                    }
                }
            }

            return;
        } break;

        case NPCAI::State::Engaged: {
            if (!isValidTarget())
                PickTarget();

            // If the retargeting timer isn't running yet, initialize it based on space depth
            if (!m_retargetTimer.Enabled() and (myNPC->SysBubble()->CountPlayers() > 1)) {
                float secStatus = myNPC->SystemMgr()->GetSecurityRating();
                int32 countdownMS = 180000; // Default High-Sec: 3 minutes
                if (secStatus <= -0.3f) {
                    countdownMS = MakeRandomUInt(30000, 45000);   // Null-Sec: 30-45 seconds
                } else if (secStatus <= 0.4f) {
                    countdownMS = MakeRandomUInt(60000, 90000);   // Low-Sec: 60-90 seconds
                }

                m_retargetTimer.Start(countdownMS);
            }
        } break;

        case NPCAI::State::Following: {
            if (!isValidTarget())
                PickTarget();
        } break;

        case NPCAI::State::Chasing: {
            if (!isValidTarget())
                PickTarget();
            if ((m_chaseTimeEnd > 0) and (m_chaseTimeEnd < GetFileTimeNow())) {
                // chase time exceeded.  cancel chase
                if (is_log_enabled(NPC__AI_TRACE))
                    _log(NPC__AI_TRACE, "%s(%u): chaseTime exceeded.", myNPC->GetName(), myNPC->GetID());
                SetIdle();
                // return to bubble center?
                //if (!InAttackRange(getbeltse)
                //    destiny.follow(beltse);
                return;
            }
            // can we still doaction while chasing?  depends on distance, but missiles should be ok
        } break;

        case NPCAI::State::Fleeing:
        //  note:  higher-class ships have a chance of warping away once thier support is destroyed.
        case NPCAI::State::WarpFollow: {
            if (!isValidTarget())
                PickTarget();
            //  not sure yet
            _log(NPC__AI_TRACE, "%s(%u): Called %s - needs to be completed.", \
                    myNPC->GetName(), myNPC->GetID(), GetStateName(m_state));
            SetIdle();
            return;
        } break;

        case NPCAI::State::Signaling: {
            //  not sure yet
            _log(NPC__AI_TRACE, "%s(%u): Called %s - needs to be completed.", \
                    myNPC->GetName(), myNPC->GetID(), GetStateName(m_state));
            SetIdle();
            return;
        } break;

        case NPCAI::State::Assisting: {
            if (!isValidTarget())
                PickTarget();
            // hauler escort assisting will orbit hauler while hauler boosts

            //  not sure yet
            sLog.Warning("NPC::Process", "%s(%u): Called %s - needs to be completed.", \
                    myNPC->GetName(), myNPC->GetID(), GetStateName(m_state));
            SetIdle();
            return;
        } break;

        case NPCAI::State::Passive: {
            // need to write something for passive npcs (haulers, maybe others)
            // passives can remote-boost (shield, armor, sebo, etc); anything else?
            //sLog.Warning("NPC::Process", "%s(%u): Called %s - needs to be completed.", \
                    myNPC->GetName(), myNPC->GetID(), GetStateName(m_state));
            // verify these are truly passive.  so far, most are not
            if (HasTurret() or (m_missileID > 0))
                SetIdle();
            return;
        } break;

        case NPCAI::State::Delay: {
            if ((m_chaseTimeEnd > 0) and (m_chaseTimeEnd < GetFileTimeNow())) {
                // chase time delay expired.  engage chase speed
                SetChasing(m_attackTarget);
            }

            return;
        } break;
    }

    CheckDistance(m_attackTarget);
    DoAction();
}

bool NPCAI::IsFighting() const {
    // more to this here...but is it used?
    switch (m_state) {
        case NPCAI::State::Idle:
        case NPCAI::State::Fleeing:
        case NPCAI::State::Passive:
        case NPCAI::State::WarpOut:
        case NPCAI::State::Signaling: {
            return false;
        } break;
        case NPCAI::State::Chasing:
        case NPCAI::State::Engaged:
        case NPCAI::State::Following:
        case NPCAI::State::WarpFollow: {
            return true;
        } break;
    }

    return false;
}

void NPCAI::WarpOut()
{
    m_warpOutTimer.Disable();

    if (m_state == NPCAI::State::WarpOut) {
        _log(NPC__AI_TRACE, "%s(%u):  Calling WarpOut while state=WarpOut.", myNPC->GetName(), myNPC->GetID());
        m_state = NPCAI::State::Idle;
        return;
    }

    /** @todo  eventually, this will check with anomaly mgr for possible npc hideouts in system
     * based on npc faction, system, players in system, players in bubble, and *more later*
     * to determine a warpto target for this npc, or this group
     *
     * for now, if there are players in system, just warp to another belt.
     * if there are no players in this system, avoid using proc tics on npcs
     */

    SystemManager* pSys = myNPC->SystemMgr();
    if (pSys->BeltCount() < 2)
        return;
    if (pSys->PlayerCount()) {
        // pSys->GetAnomMgr();
        uint32 newBeltID = pSys->GetRandBeltID();
        if (newBeltID == sBubbleMgr.GetBeltID(myNPC->SysBubble()->GetID()))
            newBeltID = pSys->GetRandBeltID();
        if (newBeltID == sBubbleMgr.GetBeltID(myNPC->SysBubble()->GetID()))
            newBeltID = pSys->GetRandBeltID();

        SpaceEntity* newBeltSE = pSys->GetSE(newBeltID);
        SystemBubble* pBubble = sBubbleMgr.FindBubble(newBeltSE);
        if (pBubble == myNPC->SysBubble())
            return;
        if (is_log_enabled(NPC__AI_LOGIC))
            _log(NPC__AI_LOGIC, "%s(%u):  Calling WarpOut.  Headed to bubble %u", \
                myNPC->GetName(), myNPC->GetID(), pBubble->GetID());

        m_homePoint = NULL_ORIGIN;
        m_state = NPCAI::State::WarpOut;
        myNPC->GetSpawnMgr()->WarpOutSpawn(myNPC, pBubble);
    }
}

void NPCAI::WarpOutComplete() {
    m_warpOutTimer.Disable();
    m_state = NPCAI::State::Idle;
    m_homePoint = myNPC->GetPosition();
}

void NPCAI::SetWander() {
    if (myNPC->GetSpawnMgr() == nullptr)
        return;

    MoveData* mData = myNPC->GetMoveData();
    SystemBubble* pBubble = myNPC->SysBubble();
    if (pBubble == nullptr) {
        m_state = NPCAI::State::Idle;
        BallPark::Stop(mData);
        return;
    }

    // also check if bubble has players but outside sensor range.  this will allow players to get creative with ship positioning to avoid aggro
    //   no, right now this is only called when there are no players in bubble
    if (pBubble->IsBelt()) {
        if ((m_attackTarget == nullptr) or (m_attackTarget == myNPC)) {
            SetIdle();
            return;
        }

        // loosely orbit target;  should we change this to beltSE?  yes
        ChangeSpeed();
        // should this be moved to attacktarget?
        mData->SetTargetSE(m_attackTarget);
        BallPark::OrbitBall(myNPC->GetMoveData());
    } else {
        // not belt, can we see our warp-in point?
        Vector3d delta = m_homePoint - myNPC->GetPosition();
        double distSq = delta.LengthSq();
        if (distSq < (15000 * 15000)) {
            // yeah, so just stop where you are...
            m_state = NPCAI::State::Idle;
            BallPark::Stop(mData);
        } else {
            // nope, return to your warp-in point
            CheckHomePoint();
        }
    }
}

// not doing anything....idle.
void NPCAI::SetIdle() {
    // should we check passive here?
    if (m_state == NPCAI::State::Idle)
        return;

    if (is_log_enabled(NPC__AI_TRACE))
        _log(NPC__AI_TRACE, "%s(%u): SetIdle: returning to idle.", myNPC->GetName(), myNPC->GetID());

    myNPC->TargetMgr()->ClearAllTargets();

    m_state = NPCAI::State::Idle;

    // cancel all gfx and modules
    ClearAllTimers();

    ChangeSpeed();
    CheckHomePoint();

    //disallow warpout checks if anomaly, incursion, mission or stressFleet
    SystemBubble* pBubble = myNPC->SysBubble();
    if ((pBubble != nullptr) and (m_stress or (pBubble->IsAnomaly() or pBubble->IsIncursion() or pBubble->IsMission()))) {
        BallPark::Stop(myNPC->GetMoveData());
        myNPC->GetMoveData()->SetSkipTic(true);
        return;
    }

    if (sConfig.npc.WarpOut > 0)
        if ((myNPC->GetSpawnMgr() != nullptr)
        and !(myNPC->GetSpawnMgr()->IsChaining(myNPC->SysBubble()->GetID())))
            m_warpOutTimer.Start(sConfig.npc.WarpOut * EvE::Timer::Second); // s to ms
}

// this one should distinguish between shoot and effect
void NPCAI::SetEngaged(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;

    // actively fighting
    m_warpOutTimer.Disable();

    // are we switching targets?
    if (m_state == NPCAI::State::Engaged) {
        // we are currently engaged
        if (m_attackTarget == pTargetSE)
            return;
    } else {
        m_state = NPCAI::State::Engaged;
    }

    // looks like we're trying to switch main target
    if (m_attackTarget != pTargetSE)
        Target(pTargetSE);
    // update speed
    ChangeSpeed();

    MoveData* mData = myNPC->GetMoveData();
    mData->SetTargetSE(m_attackTarget);
    mData->SetDesiredDistance(m_flyRange);

    if (sConfig.npc.UseOrbit) {
        BallPark::OrbitBall(mData);
    } else {
        BallPark::FollowBall(mData);
    }
}

void NPCAI::SetFollowing(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;
	// are we switching targets?
    if ((m_state == NPCAI::State::Following) and myNPC->GetMoveData()->IsFollowing() and (m_attackTarget == pTargetSE))
        return;

    m_state = NPCAI::State::Following;
    // actively fighting
    m_warpOutTimer.Disable();
    // looks like we're trying to switch main target
    if (m_attackTarget != pTargetSE)
        Target(pTargetSE);
    // update speed
    ChangeSpeed();

    MoveData* mData = myNPC->GetMoveData();
    mData->SetTargetSE(m_attackTarget);
    mData->SetDesiredDistance(m_flyRange);
    BallPark::FollowBall(mData);
}

void NPCAI::SetChasing(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;
    // are we switching targets?   if not, determine if chase delay was set so we can activate full speed
    if ((m_state == NPCAI::State::Chasing) and (m_attackTarget == pTargetSE))
        return;

    m_warpOutTimer.Disable();

    bool newTarg = false;
    if (m_attackTarget != pTargetSE) {
        Target(pTargetSE);
        newTarg = true;
    }

    if (m_state != NPCAI::State::Chasing) {
        if (m_chaseTimeEnd == 0) {
            // check chance for npc to delay activating mwd while chasing
            if (MakeRandomFloat() < m_chaseDelayChance) {
                m_state = NPCAI::State::Delay;
                ChangeSpeed();
                m_chaseTimeEnd = GetFileTimeNow() + (m_chaseDelayMs * EvE::Time::mSecond);
                if (is_log_enabled(NPC__AI_LOGIC))
                    _log(NPC__AI_LOGIC, "%s(%u): SetChasing(0) - Delay MWD speed for %ims", \
                            myNPC->GetName(), myNPC->GetID(), m_chaseDelayMs);
            } else {
                m_state = NPCAI::State::Chasing;
                ChangeSpeed();
                if (is_log_enabled(NPC__AI_LOGIC))
                    _log(NPC__AI_LOGIC, "%s(%u): SetChasing(1) - Not Delayed - Full speed of %um/s enabled", \
                        myNPC->GetName(), myNPC->GetID(), m_maxSpeed);
            }
        } else {
            m_chaseTimeEnd = 0;
            m_state = NPCAI::State::Chasing;
            ChangeSpeed();
            if (is_log_enabled(NPC__AI_LOGIC))
                _log(NPC__AI_LOGIC, "%s(%u): SetChasing(2) - Delay Complete. Full speed of %um/s enabled", \
                    myNPC->GetName(), myNPC->GetID(), m_maxSpeed);
        }
    }

    // check distance for possible attack while chasing
    double optimal = 0.0;

    if (HasTurret()) {
        // Turret or hybrid hull (live attributes pick up Tracking Disruptors automatically)
        optimal = m_self->GetAttribute(AttrMaxRange).get_float();
    } else if (m_missileRange > 0.0) {
        // Pure missile sniper (e.g., Pith Destroyer: maxRange == 0)
        optimal = m_missileRange * 0.70;
    }

// make sure we're not overwriting this...
    if (m_chaseTimeEnd == 0) {
        // if not attacking and chase speed enabled, check and set chase duration
        if (MakeRandomFloat() < m_self->GetAttribute(AttrEntityChaseMaxDurationChance).get_float()) {
            // we are increasing chase duration by a factor of ten.  most are 2.5-10s in db
            m_chaseTimeEnd = GetFileTimeNow() + (m_self->GetAttribute(AttrEntityChaseMaxDuration).get_long() * EvE::Time::mSecond * 10);
            if (is_log_enabled(NPC__AI_LOGIC))
                _log(NPC__AI_LOGIC, "%s(%u): SetChasing() - Chase time duration set for %llims", \
                        myNPC->GetName(), myNPC->GetID(), m_chaseTimeEnd);
        }
    }

    MoveData* mData = myNPC->GetMoveData();
    // start chasing / still chasing
    mData->SetTargetSE(m_attackTarget);
    mData->SetDesiredDistance(optimal);
    //head towards target
    BallPark::FollowBall(mData);

    if (is_log_enabled(NPC__AI_TRACE))
        _log(NPC__AI_TRACE, "%s(%u): Begin chasing.  Target is %s(%u).  %s target.  state:%s", \
            myNPC->GetName(), myNPC->GetID(), m_attackTarget->GetName(), m_attackTarget->GetID(), \
            newTarg?"new":"same", sDataMgr.GetBallModeName(mData->GetBallMode()));
}

// not used yet
void NPCAI::SetFleeing(SpaceEntity* pTargetSE) {
    //  this state is only usable by higher-class npcs.
    if (pTargetSE == nullptr)
        return;
    // are we switching targets?
    if ((m_state == NPCAI::State::Fleeing) and myNPC->GetMoveData()->IsMoving() and (m_attackTarget == pTargetSE))
        return;

    // actively fleeing
    m_state = NPCAI::State::Fleeing;
    m_warpOutTimer.Disable();

    //  disengage, then warp out.  << both these will need to be written.
    ChangeSpeed();

    MoveData* mData = myNPC->GetMoveData();
    mData->SetTargetSE(m_attackTarget);
    mData->SetDesiredDistance(m_self->GetAttribute(AttrMaxRange).get_float());

    // we will need a better direction here...like to local stronghold (which is not written yet)
	// (idea...warpout...see same pc...localchat "you again??")
    Vector3d head;
    Vector3d sPos = myNPC->SystemMgr()->GetStrongHold(myNPC->GetWarFactionID());  // or do we want corpID here?
    if (sPos == NULL_ORIGIN) {
        // no stronghold in this system...retreat from target
        head = myNPC->GetPosition() - pTargetSE->GetPosition();
    } else {
        head = sPos - myNPC->GetPosition();
    }

    head.Normalize();
    mData->SetHeading(head);
    mData->SetTargetPoint(head * 1e6);
    BallPark::GotoDirection(mData);

    if (is_log_enabled(NPC__AI_TRACE))
        _log(NPC__AI_TRACE, "%s(%u): Begin fleeing.  Target is %s(%u).  state:%s", \
            myNPC->GetName(), myNPC->GetID(), m_attackTarget->GetName(), \
            m_attackTarget->GetID(), sDataMgr.GetBallModeName(mData->GetBallMode()));
}

// not used yet
void NPCAI::SetSignaling(SpaceEntity* pTargetSE) {
	if (pTargetSE == nullptr)
		return;
    // are we switching targets?
    if ((m_state == NPCAI::State::Signaling) and  myNPC->GetMoveData()->IsMoving() and (m_attackTarget == pTargetSE))
        return;

    m_warpOutTimer.Disable();

    m_state = NPCAI::State::Signaling;

    // local chat for all players in current bubble -->  "there is a distress signal coming from a nearby ship"
    //  will have to figure out how to code this, then test for spam.   maybe put on config
    BcastLocal(m_state);

    //  start speedtanking while signaling.  (im sure this is cheating, but fuckem.)
    ChangeSpeed();
    MoveData* mData = myNPC->GetMoveData();
    mData->SetTargetSE(m_attackTarget);
    mData->SetDesiredDistance(m_self->GetAttribute(AttrMaxRange).get_float());

    if (sConfig.npc.UseOrbit) {
        BallPark::OrbitBall(mData);
        // update to speed x2
    } else {
        // we will need a better direction here...like to local stronghold (which is not written yet)   (idea...warpout...see same pc...localchat "you again??")
        // for now, go opposite from target
        Vector3d head = myNPC->GetPosition() - pTargetSE->GetPosition();
        head.Normalize();
        mData->SetHeading(head);
        BallPark::GotoDirection(mData);
    }

    if (is_log_enabled(NPC__AI_TRACE))
        _log(NPC__AI_TRACE, "%s(%u): Begin signaling.  Target is %s(%u).", \
            myNPC->GetName(), myNPC->GetID(), m_attackTarget->GetName(), m_attackTarget->GetID());
}

void NPCAI::CheckDistance(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;
    if (m_state > NPCAI::State::Assisting)
        return;

    double optimal = 0.0;
    double attack  = 0.0;
    double chase   = 0.0;
    Vector3d delta = pTargetSE->GetPosition() - myNPC->GetPosition();
    double distSq = delta.LengthSq();

    // npc distances are pull live from attrib data.  this enables module fx
   if (HasTurret()) {
        // Turret or hybrid hull (live attributes pick up Tracking Disruptors automatically)
        optimal = m_self->GetAttribute(AttrMaxRange).get_float();
        const double falloff = m_self->GetAttribute(AttrFalloff).get_float();
        const double effFalloff = (falloff > 0.0) ? falloff : (optimal * 0.25);

        attack = optimal + effFalloff;
        const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
        chase  = (dbChase > attack) ? dbChase : (attack + effFalloff);
    } else if (m_missileRange > 0.0) {
        // Pure missile sniper (e.g., Pith Destroyer: maxRange == 0)
        optimal = m_missileRange * 0.70;
        attack  = m_missileRange * 0.85;
        const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
        chase   = (dbChase > attack) ? dbChase : m_missileRange;
    }

    if (m_stress and (distSq > 16900000000.0)) {
        // stress fleet ships will warp closer when >130km from target
        int64 warpDistance = delta.Length();
        //in the off-chance dist < 1 - could be set to (unlikely)
        MoveData* mData = myNPC->GetMoveData();
        mData->SetMassive(false);
        mData->warpState.Reset();

        m_state = State::WarpOut;

        // expand normal to avoid dupe sqrt since we have dist already
        const double invDist = 1.0 / warpDistance;
        Vector3d head = (delta * invDist);
        Vector3d destPoint = pTargetSE->GetPosition();
        destPoint -= (head * attack);
        warpDistance -= attack;

        // required warp data
        mData->SetHeading(head);
        mData->SetSkipTic(false);
        mData->SetTargetDistance(warpDistance);
        mData->SetTargetPoint(destPoint);
        mData->warpState.targBubble = myNPC->SysBubble();
        BallPark::WarpTo(mData);
        return;
    }

    double dbSight = m_self->GetAttribute(AttrEntityAttackRange).get_double();
    if (dbSight <= 0.0)
        dbSight = chase * 2;

    const double sight = std::max(dbSight, chase + optimal);

    // Check hardest ceiling first: Absolute sensory limits
    if (distSq > (sight * sight)) {
        if (m_stress) {
            SetChasing(pTargetSE);
            return;
        }
        if (!myNPC->TargetMgr()->IsTargetedBy(pTargetSE)) {
            ClearTarget(pTargetSE);
            // do we have other targets?
            if (myNPC->TargetMgr()->HasNoTargets())
                return;
            // targets remain...run check on them, too
            CheckDistance(myNPC->TargetMgr()->GetFirstTarget());
            return;
        }

        //  out of sight and no ref...idle/return
        SetIdle();
        return;
    }

    // state-aware hysteresis for distance checks and state updates when target within sight range.
    // make npc's smart enough to know target is capable of outrunning us.   check near to far
    switch(m_state) {
        case NPCAI::State::Idle: {
            // dunno yet; run the gambit
            if (distSq <= (attack * attack)) {
                if ((m_state == State::Engaged)
                and (m_attackTarget == pTargetSE))
                    return;
                SetEngaged(pTargetSE);
            } else if (distSq <= (chase * chase)) {
                if ((m_state == State::Following)
                and (m_attackTarget == pTargetSE))
                    return;
                SetFollowing(pTargetSE);
            } else if (distSq <= (sight * sight)) {
                if ((m_state == State::Chasing)
                and (m_attackTarget == pTargetSE))
                    return;
                SetChasing(pTargetSE);
            } else {
                // Fallback safety
                SetIdle();
            }
        } break;
        case NPCAI::State::Engaged: {
            // are we still within decent attack dist?
            attack *= 1.1;
            if (distSq <= (attack * attack)) {
                if ((m_state == State::Engaged)
                and (m_attackTarget == pTargetSE))
                    return;
            }
            // nope, something moved.
            SetFollowing(pTargetSE);
        } break;
        case NPCAI::State::Following: {
            attack *= 0.85;
            if (distSq <= (attack * attack)) {
                SetEngaged(pTargetSE);
                break;
            }
            if (distSq > (chase * chase)) {
                SetChasing(pTargetSE);
                break;
            }
            // target is still outside attack; continue
        } break;
        case NPCAI::State::Chasing: {
            if (distSq <= (attack * attack)) {
                SetEngaged(pTargetSE);
            } else if (distSq <= (chase * chase)) {
                SetFollowing(pTargetSE);
            }
            // target is still in chase range; continue
        } break;

        // do we have anything to do with the other states here? - dont think so yet...
        case NPCAI::State::Assisting:
        case NPCAI::State::Invalid:
        case NPCAI::State::Passive:
        case NPCAI::State::Wandering:
        case NPCAI::State::Delay:
        case NPCAI::State::WarpOut:
        case NPCAI::State::WarpFollow: {
        } break;
    }

    if (is_log_enabled(NPC__TRACE))
        _log(NPC__TRACE, "%s(%u): CheckDistance:  target: %s(%u), state: %s, dist: %.0fm", \
                myNPC->GetName(), myNPC->GetID(), pTargetSE->GetName(), pTargetSE->GetID(), \
                GetStateName(m_state), std::sqrt(distSq));
}

void NPCAI::Target(SpaceEntity* pTargetSE) {
    // do a couple sanity checks...
    if ((m_maxLockedTargets < 1) or (pTargetSE == nullptr))
        return;
    if (m_state > State::Signaling)
        return;
    if (myNPC->TargetMgr()->IsTargeting(pTargetSE)) {
        // already targeting this one, but could be switching main target.  update and return
        m_attackTarget = pTargetSE;
        return;
    }

    double optimal = 0.0;
    double attack  = 0.0;
    double chase   = 0.0;

    if (HasTurret()) {
        // Turret or hybrid hull (live attributes pick up Tracking Disruptors automatically)
        optimal = m_self->GetAttribute(AttrMaxRange).get_float();
        const double falloff = m_self->GetAttribute(AttrFalloff).get_float();
        const double effFalloff = (falloff > 0.0) ? falloff : (optimal * 0.25);

        attack = optimal + effFalloff;
        const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
        chase  = (dbChase > attack) ? dbChase : (attack + effFalloff);
    } else if (m_missileRange > 0.0) {
        // Pure missile sniper (e.g., Pith Destroyer: maxRange == 0)
        optimal = m_missileRange * 0.70;
        attack  = m_missileRange * 0.85;
        const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
        chase   = (dbChase > attack) ? dbChase : m_missileRange;
    }

    double dbSight = m_self->GetAttribute(AttrEntityAttackRange).get_float();
    if (dbSight <= 0.0)
        dbSight = chase * 2;

    const double sight = std::max(dbSight, chase + optimal);

    bool chasing = false;
    if (!myNPC->TargetMgr()->StartTargeting(pTargetSE, GetTargetingTime(), m_maxLockedTargets, sight, chasing)) {
        if (!chasing) {
            if (myNPC->TargetMgr()->HasNoTargets()) {
                if (is_log_enabled(NPC__AI_TRACE))
                    _log(NPC__AI_TRACE, "%s(%u): Targeting of %s(%u) failed and not chasing.  Returning to Idle.", \
                            myNPC->GetName(), myNPC->GetID(), pTargetSE->GetName(), pTargetSE->GetID());
                SetIdle();
            }
            m_findTargetTimer.Disable();
            return;
        }
    }

    m_findTargetTimer.Disable();
    m_attackTarget = pTargetSE;
    if (chasing) {
        SetChasing(pTargetSE);
    } else {
        CheckDistance(pTargetSE);
    }
}

void NPCAI::CheckHomePoint() {
    // avoid roaming too far from warp-in point
    bool tooFar = false;
    double distanceSq = 8000.0 * 8000.0;
    Vector3d delta = m_homePoint - myNPC->GetPosition();
    double distSq = delta.LengthSq();
    switch (m_state) {
        case NPCAI::State::Idle:
        case NPCAI::State::Passive:
        case NPCAI::State::Wandering: {
            // nothing going on here.  keep kinda close
            if (distSq > distanceSq)
                tooFar = true;
        } break;
        case NPCAI::State::Engaged:
        case NPCAI::State::Chasing:
        case NPCAI::State::Assisting: {
            // we are actively busy; not too concerned yet
            if (distSq > (distanceSq * 14.1))
                tooFar = true;
        } break;
        case NPCAI::State::Fleeing:
        case NPCAI::State::Following:
        case NPCAI::State::Signaling: {
            // we are really busy; even less concerned
            if (distSq > (distanceSq * 28.2))
                tooFar = true;
        } break;
    }

    if (tooFar) {
        // we are too far away.  wander back at current speed
        MoveData* mData = myNPC->GetMoveData();
        mData->Clear();
        mData->SetTargetPoint(m_homePoint);
        mData->SetDesiredDistance(2500);
        mData->UpdateSpeed(m_cruiseSpeed);
        BallPark::GotoPoint(mData);
    }
}

void NPCAI::Targeted(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;

    if (is_log_enabled(NPC__AI_TRACE))
    	_log(NPC__AI_TRACE, "%s(%u): %s(%u) started target lock on me while i\'m %s.", \
            myNPC->GetName(), myNPC->GetID(), pTargetSE->GetName(), pTargetSE->GetID(), GetStateName(m_state));

    switch(m_state) {
        case NPCAI::State::Idle:
        case NPCAI::State::Wandering: {
            m_findTargetTimer.Disable();
            Target(pTargetSE);
        } break;

        /** @todo  determine if new targeter entity is weaker than current target. use optimalSigRadius to test for 'preferred' target */
        case NPCAI::State::Delay:
        case NPCAI::State::Engaged:
        case NPCAI::State::Chasing:
        case NPCAI::State::Following: {
        } break;
        // probably do nothing for these
        case NPCAI::State::Fleeing:
        case NPCAI::State::Signaling: {
        } break;
    }
}

void NPCAI::TargetLost(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;

    if (m_attackTarget != pTargetSE) {
        // not our primary target...still gotta loop module targets and cancel if applicable
        for (auto& pair : m_moduleMap)
            if (pair.second.targetSE == pTargetSE)
                DeactivateSlot(pair.first);

        return;
    }

    if (m_stress) {
        // determine what mode we're in, then decide on action
        if (m_state == State::Idle)
            return;
        PickTarget();
        return;
    }

    if (myNPC->TargetMgr()->HasNoTargets() and !myNPC->SysBubble()->HasPlayers()) {
        SetIdle();
        return;
    }

    if (is_log_enabled(NPC__AI_TRACE))
        _log(NPC__AI_TRACE, "%s(%u): Target %s(%u) lost, but more targets remain.", \
                myNPC->GetName(), myNPC->GetID(), pTargetSE->GetName(), pTargetSE->GetID());

    switch(m_state) {
	// may eventually do different things based on current state.
        case NPCAI::State::Idle:
        case NPCAI::State::Fleeing:
    	case NPCAI::State::WarpOut: {
            // we dont care
            return;
        } break;
        case NPCAI::State::Delay:
    	case NPCAI::State::Chasing:
    	case NPCAI::State::Engaged:
        case NPCAI::State::Following:
        case NPCAI::State::Signaling:
        case NPCAI::State::WarpFollow: {
            PickTarget();
        }
    }
}

void NPCAI::TargetWarping(SpaceEntity* pSE) {
    // implement chance for npc to follow warping player
    // sConfig.npc.WarpFollowChance;
    // NPCAI::State::WarpFollow

    // find modules targeting this guy and deactivate them.
    for (auto& pair : m_moduleMap)
        if (pair.second.targetSE == pSE)
            DeactivateSlot(pair.first);
}

bool NPCAI::isValidTarget() {
    if (m_attackTarget == nullptr)
        return false;

    if (m_attackTarget->IsDead() or (m_attackTarget->SysBubble() != myNPC->SysBubble())) {
        ClearTarget(m_attackTarget);
        return false;
    }

    return true;
}

void NPCAI::ClearTarget(SpaceEntity* pTargetSE) {
    myNPC->TargetMgr()->ClearTarget(pTargetSE);

    if (m_attackTarget == pTargetSE)
        m_attackTarget = nullptr;

    if (myNPC->TargetMgr()->HasNoTargets())
        SetIdle();
}

void NPCAI::ShipArrived(Client* pClient) {
    for (auto& cur : m_moduleMap)
  	    if (cur.second.active)
            SendGFX(cur.first, true, pClient);

    // see what we're doing first, then decide from there.
    /*
    if (droneMatchesEliteHunterProfile) {
        if (MakeRandomFloat() <= m_switchTargChance) {
            // The fuzzy logic passes: The NPC notices and immediately targets the drone!
            currentScore *= 12.5f;
        } else {
            // The NPC is currently distracted or delayed: Treat it like a normal player ship for this tick
            currentScore *= 1.0f;
        }
    } */

    // most likely states first
    switch (m_state) {
        case NPCAI::State::Passive: {
            // eventually we'll do some tests here, maybe signal.  for now, nothing
            return;
        } break;
        case NPCAI::State::Wandering: {
            // if we're wandering.  set to idle, let Proc() handle the rest
            SetIdle();
            return;
        } break;
        case NPCAI::State::Idle:
        case NPCAI::State::Engaged:
        case NPCAI::State::Chasing:
        case NPCAI::State::Delay:
        case NPCAI::State::Assisting:
        case NPCAI::State::Fleeing:
        case NPCAI::State::Signaling:
        case NPCAI::State::Following:
        case NPCAI::State::WarpOut:
        case NPCAI::State::WarpFollow:
        case NPCAI::State::Invalid: {
            // dont care at this time...maybe later.
        } break;
    }
}

void NPCAI::DoAction() {
    if ((m_state <= NPCAI::State::Idle) or m_moduleMap.empty())
        return;

    for (auto& pair : m_moduleMap) {
        const uint16 fxID = pair.first;
        ModuleSlot& slot = pair.second;

        if (slot.active and slot.cycleTimer.Check()) {
            if ((slot.targetSE != myNPC) and !myNPC->TargetMgr()->CanAttack())
                continue;

            switch (fxID) {
                // Self-repairs are triggered by ReportDamage() and cycled in Process()
                case EvE::GFXID::shieldBoosting:
                case EvE::GFXID::entityShieldBoostingSmall:
                case EvE::GFXID::entityShieldBoostingMedium:
                case EvE::GFXID::entityShieldBoostingLarge: {
                    myNPC->UseShieldRecharge();
                } break;
                case EvE::GFXID::armorRepair:
                case EvE::GFXID::entityArmorRepairingSmall:
                case EvE::GFXID::entityArmorRepairingMedium:
                case EvE::GFXID::entityArmorRepairingLarge: {
                    myNPC->UseArmorRepairer();
                } break;

                // Fleet Logistics
                //case EvE::GFXID::NPCRemoteShieldBoost:
                //case EvE::GFXID::NPCRemoteArmorRepair:
                case EvE::GFXID::targetArmorRepair:
                case EvE::GFXID::remoteHullRepair: {
                    ProcessRemoteRepair(fxID, slot);
                } break;

                // EWAR & Cap Warfare
                case EvE::GFXID::entitySensorDampen:
                case EvE::GFXID::entityTrackingDisrupt:
                case EvE::GFXID::entityCapacitorDrain:
                case EvE::GFXID::energyDestabilization:
                case EvE::GFXID::energyVampire:
                case EvE::GFXID::ewTargetPaint: {
                // case EvE::GFXID::entityTargetJam:
                    ProcessEwar(fxID, slot);
                } break;

                // main weapon attack
                case EvE::GFXID::targetAttack:
                case EvE::GFXID::projectileFired: {
                    ShootTarget(slot.targetSE);
                    if (m_stress)
                        sStressTest.RecordShot(myNPC);
                } break;

                // Tackle - set in activate; here to avoid default error msg below
                case EvE::GFXID::warpScramble:
                case EvE::GFXID::concordWarpScramble:
                case EvE::GFXID::modifyTargetSpeed:
                case EvE::GFXID::modifyTargetSpeed2:
                case EvE::GFXID::concordModifyTargetSpeed: {
                } break;

                // log error for cases not handled?  should never hit
                default:
                    sLog.Warning("NPCAI::DoAction()", "%s(%u) has active timer for fxID %u", myNPC->GetName(), myNPC->GetID(), fxID);
            }
        }
    }
}

void NPCAI::ProcessRemoteRepair(uint16 fxID, ModuleSlot& slot) {
    const double range = (m_size >= NPC::Size::BShip) ? 40000.0
                       : (m_size >= NPC::Size::Cruiser) ? 25000.0 : 15000.0;
    const double exitRangeSq = (range * 1.15) * (range * 1.15);

    auto getHealthPct = [&](SpaceEntity* pEnt) -> float {
        InventoryItemRef tItem = pEnt->GetSelf();
        if (tItem.get() == nullptr)
            return 1.0f;
        if (fxID == EvE::GFXID::NPCRemoteShieldBoost) {
            const float cap = tItem->GetAttribute(AttrShieldCapacity).get_float();
            return (cap > 0.0f) ? (tItem->GetAttribute(AttrShieldCharge).get_float() / cap) : 1.0f;
        } else if (fxID == EvE::GFXID::remoteHullRepair) {
            const float hp = tItem->GetAttribute(AttrHP).get_float();
            return (hp > 0.0f) ? (1.0f - (tItem->GetAttribute(AttrDamage).get_float() / hp)) : 1.0f;
        } else {
            const float hp = tItem->GetAttribute(AttrArmorHP).get_float();
            return (hp > 0.0f) ? (1.0f - (tItem->GetAttribute(AttrArmorDamage).get_float() / hp)) : 1.0f;
        }
    };

    // 1. Validate existing rep target (keep cycling until >= 95% HP, dead, or out of range)
    if (slot.active) {
        if ((slot.targetSE == nullptr)
         or slot.targetSE->IsDead()
         or (slot.targetSE->SysBubble() != myNPC->SysBubble())
         or ((slot.targetSE->GetPosition() - myNPC->GetPosition()).LengthSq() > exitRangeSq)
         or (getHealthPct(slot.targetSE) >= 0.95f)) {
            DeactivateSlot(fxID);
        } else if (slot.cycleTimer.Check()) {
            // Apply one cycle of remote shield / armor / hull repair to slot.targetSE here
        }
        return;
    }

    // 2. Scan bubble for most damaged same-faction ally under 85% HP within range
    std::vector<NPC*> npcVec;
    myNPC->SysBubble()->GetNPCs(npcVec);

    NPC* lowestAlly = nullptr;
    float lowestPct = 0.85f;
    const double rangeSq = range * range;
    const uint32 myFaction = myNPC->GetWarFactionID();

    for (NPC* pNPC : npcVec) {
        if ((pNPC == nullptr) or (pNPC == myNPC) or pNPC->IsDead())
            continue;
        if (pNPC->GetWarFactionID() != myFaction)
            continue;
        if ((pNPC->GetPosition() - myNPC->GetPosition()).LengthSq() > rangeSq)
            continue;

        const float pct = getHealthPct(pNPC);
        if (pct < lowestPct) {
            lowestPct = pct;
            lowestAlly = pNPC;
        }
    }

    if (lowestAlly != nullptr) {
        slot.targetSE = lowestAlly;
        slot.active   = true;
        slot.cycleTimer.Start(slot.durationMs);
        // Apply initial cycle of remote repair (or wait for first cycle tick) & start beam GFX
        SendGFX(fxID, true);
    }
}

void NPCAI::ProcessEwar(uint16 fxID, ModuleSlot& slot) {
    if (slot.targetSE == nullptr or slot.targetSE->IsDead()) {
        DeactivateSlot(fxID);
        return;
    }

    const double distSq = (slot.targetSE->GetPosition() - myNPC->GetPosition()).LengthSq();
    if (slot.active and (slot.range > 0.0f) and (distSq > (slot.range * slot.range))) {
        DeactivateSlot(fxID);
        return;
    }

    InventoryItemRef tItem = slot.targetSE->GetSelf();
    if (tItem.get() == nullptr)
        return;

    switch (fxID) {
        // Pulsed Capacitor Warfare (runs every cycle)
        case EvE::GFXID::entityCapacitorDrain:
        case EvE::GFXID::energyDestabilization: {
            const float curCap = tItem->GetAttribute(AttrCapacitorCharge).get_float();
            tItem->SetAttribute(AttrCapacitorCharge, std::max(0.0f, curCap - slot.modifier), IsCharacterID(tItem->ownerID()));
        } break;

        case EvE::GFXID::energyVampire: {
            const float curCap = tItem->GetAttribute(AttrCapacitorCharge).get_float();
            const float drained = std::min(curCap, slot.modifier);
            if (drained > 0.0f) {
                tItem->SetAttribute(AttrCapacitorCharge, curCap - drained);
                const float myCap = m_self->GetAttribute(AttrCapacitorCharge).get_float();
                const float maxCap = m_self->GetAttribute(AttrCapacitorCapacity).get_float();
                m_self->SetAttribute(AttrCapacitorCharge, std::min(maxCap, myCap + drained), false);
            }
        } break;

        // Persistent EWAR (applied once while active)
        case EvE::GFXID::entitySensorDampen: {
            if (slot.appliedModifier != 0.0f)
                return;
            const float factor = std::max(0.10f, 1.0f + (slot.modifier * 0.01f)); // -15.2 -> 0.848f
            tItem->SetAttribute(AttrMaxTargetRange, (tItem->GetAttribute(AttrMaxTargetRange).get_float() * factor), IsCharacterID(tItem->ownerID()));
            tItem->SetAttribute(AttrScanResolution, (tItem->GetAttribute(AttrScanResolution).get_float() * factor), IsCharacterID(tItem->ownerID()));
            slot.appliedModifier = factor;
        } break;

        case EvE::GFXID::entityTrackingDisrupt: {
            if (slot.appliedModifier != 0.0f)
                return;
            const float modFrac = slot.modifier * 0.01f; // 15 -> 0.15f
            const float falloffFactor = std::max(0.10f, 1.0f - modFrac);
            const float rangeFactor   = std::max(0.10f, 1.0f - (modFrac * 0.5f));
            tItem->SetAttribute(AttrFalloff,
                    (tItem->GetAttribute(AttrFalloff).get_float() * falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrTrackingSpeed, (tItem->GetAttribute(AttrTrackingSpeed).get_float() * falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrMaxRange,      (tItem->GetAttribute(AttrMaxRange).get_float() * rangeFactor), IsCharacterID(tItem->ownerID()));
            slot.appliedModifier = modFrac;
        } break;

        case EvE::GFXID::ewTargetPaint: {
            if (slot.appliedModifier != 0.0f)
                return;
            const float factor = 1.0f + (slot.modifier * 0.01f); // +25 -> 1.25f
            tItem->SetAttribute(AttrSignatureRadius, (tItem->GetAttribute(AttrSignatureRadius).get_float() * factor), IsCharacterID(tItem->ownerID()));
            slot.appliedModifier = factor;
        } break;

        case EvE::GFXID::remoteEcmBurst: {
            SystemBubble* pBubble = myNPC->SysBubble();
            if (pBubble == nullptr)
                return;

            const double rangeSq = static_cast<double>(slot.range) * static_cast<double>(slot.range);
            const Vector3d& myPos = myNPC->GetPosition();
            bool inRange = false;

            // Fast path: check primary target first (O(1))
            if (m_attackTarget != nullptr and !m_attackTarget->IsDead())
                if ((m_attackTarget->GetPosition() - myPos).LengthSq() <= rangeSq)
                    inRange = true;

            // grab entity map
            std::map<uint32, SpaceEntity*> seMap;
            pBubble->GetEntities(seMap);

            // if primary not in range, search for any in range
            if (!inRange) {
                const uint32 myFaction = myNPC->GetWarFactionID();

                for (const auto& pair : seMap) {
                    SpaceEntity* pSE = pair.second;
                    if ((pSE == nullptr) or (pSE == myNPC) or pSE->IsDead())
                        continue;
                    if (!pSE->IsShipSE() and !pSE->IsNPCSE())
                        continue;
                    if (pSE->GetWarFactionID() == myFaction)
                        continue;

                    if ((pSE->GetPosition() - myPos).LengthSq() <= rangeSq) {
                        // we only need one...
                        inRange = true;
                        break;
                    }
                }
            }

            if (!inRange)
                return;

            SendGFX(fxID, true);

            const float burstStrength = (slot.modifier > 0.0f) ? slot.modifier : 6.0f;

            for (const auto& pair : seMap) {
                SpaceEntity* pVictim = pair.second;
                if (pVictim == nullptr or pVictim == myNPC or pVictim->IsDead() or pVictim->TargetMgr() == nullptr)
                    continue;
                if (pVictim->GetWarFactionID() == myNPC->GetWarFactionID())
                    continue;
                if ((pVictim->GetPosition() - myNPC->GetPosition()).LengthSq() > rangeSq)
                    continue;

                InventoryItemRef vItem = pVictim->GetSelf();
                if (vItem.get() == nullptr)
                    continue;

                const float sensorStr = std::max({
                    vItem->GetAttribute(AttrScanGravimetricStrength).get_float(),
                    vItem->GetAttribute(AttrScanLadarStrength).get_float(),
                    vItem->GetAttribute(AttrScanMagnetometricStrength).get_float(),
                    vItem->GetAttribute(AttrScanRadarStrength).get_float()
                });

                const float jamChance = (sensorStr > 0.0f) ? std::min(1.0f, burstStrength / sensorStr) : 1.0f;
                if (MakeRandomFloat() < jamChance)
                    pVictim->TargetMgr()->ClearAllTargets();
            }
        } break;
    }
}

void NPCAI::ActivateSlot(uint16 fxID, SpaceEntity* pTargetSE/*nullptr*/) {
    if ((pTargetSE == nullptr) or (pTargetSE->IsDead()))
        return;

    auto itr = m_moduleMap.find(fxID);
    if (itr == m_moduleMap.end())
        return;

    ModuleSlot& slot = itr->second;

// by reversing these next two methods, we can change behaviour here...range first allows module to continue on previous target whereas if we have a diff target, current activation is cancelled, even if 'new' target is out of range.
    // Range guard for targeted modules (self-reppers have targetSE == myNPC and range == 0)
    if ((pTargetSE != myNPC) and (slot.range > 0.0f)) {
        const double distSq = (pTargetSE->GetPosition() - myNPC->GetPosition()).LengthSq();
        if (distSq > (slot.range * slot.range))
            return;
    }
    // If switching targets while already active, cleanly revert prior modifier first
    if (slot.active and (slot.targetSE != pTargetSE))
        DeactivateSlot(fxID);

    // now we're good...continue with activation
    slot.targetSE = pTargetSE;

    // Apply once-and-done Tackle & persistent EWAR modifiers on activation
    if ((slot.targetSE != myNPC) and (slot.appliedModifier == 0.0f)) {
        InventoryItemRef tItem = slot.targetSE->GetSelf();
        if (tItem) {
            switch (fxID) {
                case EvE::GFXID::warpScramble:
                case EvE::GFXID::concordWarpScramble: {
                    const float cur = tItem->GetAttribute(AttrWarpScrambleStatus).get_float();
                    tItem->SetAttribute(AttrWarpScrambleStatus, (cur + slot.modifier), IsCharacterID(tItem->ownerID()));
                    slot.appliedModifier = slot.modifier;
                } break;

                case EvE::GFXID::modifyTargetSpeed:
                case EvE::GFXID::modifyTargetSpeed2:
                case EvE::GFXID::concordModifyTargetSpeed: {
                    const float factor = std::max(0.05f, 1.0f + (slot.modifier * 0.01f)); // e.g. -50 -> 0.50f
                    tItem->SetAttribute(AttrMaxVelocity, (tItem->GetAttribute(AttrMaxVelocity).get_float() * factor), IsCharacterID(tItem->ownerID()));
                    slot.appliedModifier = factor;
                } break;

                case EvE::GFXID::entitySensorDampen: {
                    const float factor = std::max(0.10f, 1.0f + (slot.modifier * 0.01f)); // -15.2 -> 0.848f
                    tItem->SetAttribute(AttrMaxTargetRange, (tItem->GetAttribute(AttrMaxTargetRange).get_float() * factor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrScanResolution, (tItem->GetAttribute(AttrScanResolution).get_float() * factor), IsCharacterID(tItem->ownerID()));
                    slot.appliedModifier = factor;
                } break;

                case EvE::GFXID::entityTrackingDisrupt: {
                    const float modFrac = slot.modifier * 0.01f; // 15 -> 0.15f
                    const float falloffFactor = std::max(0.10f, 1.0f - modFrac);
                    const float rangeFactor   = std::max(0.10f, 1.0f - (modFrac * 0.5f));
                    tItem->SetAttribute(AttrFalloff,       (tItem->GetAttribute(AttrFalloff).get_float() * falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrTrackingSpeed, (tItem->GetAttribute(AttrTrackingSpeed).get_float() * falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrMaxRange,      (tItem->GetAttribute(AttrMaxRange).get_float() * rangeFactor), IsCharacterID(tItem->ownerID()));
                    slot.appliedModifier = modFrac;
                } break;

                case EvE::GFXID::ewTargetPaint: {
                    const float factor = 1.0f + (slot.modifier * 0.01f); // +25 -> 1.25f
                    tItem->SetAttribute(AttrSignatureRadius, (tItem->GetAttribute(AttrSignatureRadius).get_float() * factor), IsCharacterID(tItem->ownerID()));
                    slot.appliedModifier = factor;
                } break;

                case EvE::GFXID::remoteEcmBurst: {
                    // figure out what i need to do here...
                } break;

                default: {
                    // Weapons, Self-Reppers, Remote Reps, and Pulsed Neuts/ECM cycle in DoAction()
                } break;
            }
        }
    }

    slot.active    = true;
    slot.startTime = GetFileTimeNow();
    slot.cycleTimer.Start(slot.durationMs);
    SendGFX(fxID, true);
}

void NPCAI::DeactivateSlot(uint16 fxID) {
    auto itr = m_moduleMap.find(fxID);
    if (itr == m_moduleMap.end())
        return;

    ModuleSlot& slot = itr->second;
    if (slot.appliedModifier != 0.0f and slot.targetSE != nullptr and !slot.targetSE->IsDead()) {
        InventoryItemRef tItem = slot.targetSE->GetSelf();
        if (tItem.get() != nullptr) {
            switch (fxID) {
                case EvE::GFXID::warpScramble:
                case EvE::GFXID::concordWarpScramble: {
                    const float cur = tItem->GetAttribute(AttrWarpScrambleStatus).get_float();
                    tItem->SetAttribute(AttrWarpScrambleStatus, std::max(0.0f, cur - slot.appliedModifier), IsCharacterID(tItem->ownerID()));
                } break;
                case EvE::GFXID::modifyTargetSpeed:
                case EvE::GFXID::modifyTargetSpeed2:
                case EvE::GFXID::concordModifyTargetSpeed: {
                    tItem->SetAttribute(AttrMaxVelocity, (tItem->GetAttribute(AttrMaxVelocity).get_float() / slot.appliedModifier), IsCharacterID(tItem->ownerID()));
                } break;
                case EvE::GFXID::entitySensorDampen: {
                    tItem->SetAttribute(AttrMaxTargetRange, (tItem->GetAttribute(AttrMaxTargetRange).get_float() / slot.appliedModifier), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrScanResolution, (tItem->GetAttribute(AttrScanResolution).get_float() / slot.appliedModifier), IsCharacterID(tItem->ownerID()));
                } break;
                case EvE::GFXID::entityTrackingDisrupt: {
                    const float falloffFactor = std::max(0.10f, 1.0f - slot.appliedModifier);
                    const float rangeFactor   = std::max(0.10f, 1.0f - (slot.appliedModifier * 0.5f));
                    tItem->SetAttribute(AttrFalloff,       (tItem->GetAttribute(AttrFalloff).get_float() / falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrTrackingSpeed, (tItem->GetAttribute(AttrTrackingSpeed).get_float() / falloffFactor), IsCharacterID(tItem->ownerID()));
                    tItem->SetAttribute(AttrMaxRange,      (tItem->GetAttribute(AttrMaxRange).get_float() / rangeFactor), IsCharacterID(tItem->ownerID()));
                } break;
                case EvE::GFXID::ewTargetPaint: {
                    tItem->SetAttribute(AttrSignatureRadius, (tItem->GetAttribute(AttrSignatureRadius).get_float() / slot.appliedModifier), IsCharacterID(tItem->ownerID()));
                } break;
            }
        }
    }

    SendGFX(fxID, false);
    slot.Reset();
}

bool NPCAI::HasTurret() {
    if (m_moduleMap.find(EvE::GFXID::targetAttack) != m_moduleMap.end())
        return true;
    if (m_moduleMap.find(EvE::GFXID::projectileFired) != m_moduleMap.end())
        return true;
    return false;
}

int64 NPCAI::GetModuleID(uint16 gfxID) {
    const int64 npcOffset = static_cast<int64>(myNPC->GetID() - 750000000);
    return kFakeItemBase + (npcOffset << 16) + static_cast<int64>(gfxID);
}

PyList* NPCAI::GetModuleList() {
    PyList* list = new PyList();
    auto itr = m_moduleMap.find(EvE::GFXID::targetAttack);
    if (itr != m_moduleMap.end()) {
        list->AddItem(new_tuple(GetModuleID(itr->first), itr->second.moduleTypeID));
        return list;
    }

    itr = m_moduleMap.find(EvE::GFXID::projectileFired);
    if (itr != m_moduleMap.end()) {
        list->AddItem(new_tuple(GetModuleID(itr->first), itr->second.moduleTypeID));
        return list;
    }
    return PyStatic.mtList();
}

void NPCAI::ProcessTackle(uint16 fxID, NPCAI::ModuleSlot& slot) {
    // will this be used?
}


void NPCAI::AttackTarget(SpaceEntity* pTargetSE) {
    if ((pTargetSE == nullptr) or pTargetSE->IsDead())
        return;
    // make sure we're werent set to idle while yellow-boxing
    if (m_state == State::Idle) {
        if (is_log_enabled(NPC__AI_TRACE))
            _log(NPC__AI_TRACE, "%s(%u): called AttackTarget while idle.", myNPC->GetName(), myNPC->GetID());
        return;
    }

    // main attack target lock just completed
    if (m_attackTarget == pTargetSE) {
        //set missiles if available
        if (!m_missileTimer.Enabled() and (m_missileLaunchSpeed > 0))
            m_missileTimer.Start(m_missileLaunchSpeed);
    }

    for (auto& cur : m_moduleMap) {
        const uint16 fxID = cur.first;
        ModuleSlot& slot = cur.second;
        // this isnt ready yet...
       // if (slot.targetSE != pTargetSE)
       //     continue;
        if (!sFxDataMgr.isOffensive(fxID))
            continue;

        ActivateSlot(fxID, pTargetSE);
    }
}

// gfx code modified for NPCs using 'real' module typeIDs
void NPCAI::SendGFX(uint16 gfxID, bool start/*false*/, Client* pClient/*nullptr*/) {
    if (gfxID < 1) {
        // not necessarily an error.  just make note
        if (is_log_enabled(NPC__WARNING))
            _log(NPC__WARNING, "SendGFX(): gfxID < 1 for %s(%u) - (typeID: %u).", \
                myNPC->GetName(), myNPC->GetID(), myNPC->GetTypeID());
        return;
    }

    // get fx data
    auto itr = m_moduleMap.find(gfxID);
    if (itr == m_moduleMap.end())
        return;

    bool isOffensive = sFxDataMgr.isOffensive(gfxID);
    if (start and isOffensive and (itr->second.targetSE == nullptr)) {
        // this is an error.  make note
        if (is_log_enabled(NPC__ERROR))
            _log(NPC__ERROR, "SendGFX(): %s(%u) calling SendGFX start with no targeSE.", \
                myNPC->GetName(), myNPC->GetID());
        return;
    }

    int32 moduleTypeID = itr->second.moduleTypeID;
    int32 chargeTypeID = itr->second.chargeTypeID;
    SpaceEntity* pTargetSE = itr->second.targetSE;

    if (pTargetSE == myNPC)
        pTargetSE = nullptr;
    if (moduleTypeID == 0)
        moduleTypeID = myNPC->GetTypeID();

    int32 repeat = 0;
    if (start)
        repeat = 20000;

    std::string guidStr = sFxDataMgr.GetEffectGuid(gfxID);
    if (is_log_enabled(NPC__AI_MESSAGE)) {
        if (pClient == nullptr) {
            // we dont want this spamming logs on EVERY player added to bubble
            if (start) {
                std::string chargeType = "";
                if (chargeTypeID > 0) {
                    chargeType += "(loaded with ";
                    chargeType += sDataMgr.GetTypeName(chargeTypeID);
                    chargeType += ")";
                }
                sLog.Green("NPCAI::GFX", " %s(%u); starting %s(%u) using %s %s ", \
                        myNPC->GetName(), myNPC->GetID(), guidStr.c_str(), gfxID, \
                        sDataMgr.GetTypeName(moduleTypeID), chargeType.c_str());
            } else {
                sLog.Warning("NPCAI::GFX", " %s(%u): stopping %s(%u)", \
                        myNPC->GetName(), myNPC->GetID(), guidStr.c_str(), gfxID);
            }
        }
    }

        /*  still working on these...(from activemodule code)
         * !start - remove effect
         * start and !active - start ONE-SHOT event of (duration) - SuperWeapon only
         * repeat > 0 - start REPEAT event of <duration> for <repeat> cycles (turn off with !start)
         * !repeat - start TOGGLE event (turn off with !start)
         */
    OnSpecialFX14 effect;
        effect.entityID         = myNPC->GetID();                       // npc UID
        effect.targetID         = (pTargetSE == nullptr) ? PyStatic.NewNone() : new PyInt(pTargetSE->GetID());
        if ((gfxID == EvE::GFXID::targetAttack)
        or (gfxID == EvE::GFXID::projectileFired)) {
            effect.moduleID     =  myNPC->GetID();                      // npc UID for moduleID (self.modules[self.id])
        } else {
            effect.moduleID     = GetModuleID(gfxID);                   // unique 'module' id to allow client to pair <shipID, moduleID> in fxSequencer properly
        }
        effect.moduleTypeID     = moduleTypeID;                         // module or npc typeID
        effect.otherTypeID      = (chargeTypeID == 0) ? PyStatic.NewNone() : new PyInt(chargeTypeID); // charge typeID
        effect.area             = PyStatic.mtList();                    // may be used later.  advanced data
        effect.guid             = std::move(guidStr);                   // based on gfxID  (effect.xxx)
        effect.isOffensive      = isOffensive;                          // bool
        effect.start            = start;                                // int bool
        effect.active           = itr->second.active;                   // int bool
        effect.duration         = itr->second.durationMs;               // in ms
        effect.repeat           = repeat;                               // npc repeat? yes
        effect.startTime        = itr->second.startTime;                // starting as logged/noted
        effect.graphicInfo      = PyStatic.NewNone();                   // always none for npc
    PyTuple *up = effect.Encode();
    if (is_log_enabled(EFFECTS__DUMP_NPC))
        up->Dump(EFFECTS__DUMP_NPC, "");

    //  this is for fx that dont have to resend on every cycle (reppers/tackle)
    if (pClient == nullptr) {
        if (myNPC->SysBubble() != nullptr)
            myNPC->SysBubble()->BubblecastUpdate(&up, "NPC GFX Bcast");
    } else {
        // this is to update new player in bubble with active gfx
        pClient->QueueDestinyUpdate(&up);
    }
    PyDecRef(up);
}

void NPCAI::ReportDamage(uint8 type, SpaceEntity* pSourceSE) {
    // TODO:  fix this to still allow rep if enabled no matter source's status
    if ((pSourceSE == nullptr) or (pSourceSE == myNPC) or (pSourceSE->IsDead()))
        return;
    if ((myNPC == nullptr) or myNPC->IsDead())
        return;

    if (m_stress) {
        SystemBubble* pBubble = myNPC->SysBubble();
        if (pBubble == nullptr) {
            // make note here?
            SetIdle();
            return;
        }

        if (sStressTest.GetMode(pBubble->GetID()) < StressTestMgr::Mode::Orbit) {
            SetIdle();
            myNPC->GetMoveData()->SetSkipTic();
            return;
        }
    }

    if (is_log_enabled(NPC__AI_MESSAGE))
        _log(NPC__AI_MESSAGE, "ReportDamage: %s(%u) has %s.", \
            myNPC->GetName(), myNPC->GetID(), sDataMgr.GetDmgRptName(type));

    if (m_state == NPCAI::State::Chasing) {
        if ((pSourceSE != nullptr) and (m_attackTarget == pSourceSE)) {
            // npc taking damage from chase target.  cancel duration timer
            // so currently we are ignoring damage taken while chasing...maybe call help after x amt damage?
            return;
        }
    }

    if (m_useTargSwitching and (pSourceSE != m_attackTarget)) {
        float roll = MakeRandomFloat();
        if (roll <= m_switchTargChance) {
            if (is_log_enabled(NPC__AI_LOGIC))
                _log(NPC__AI_LOGIC, "%s(%u): Switching targets to %s.", \
                        myNPC->GetName(), myNPC->GetID(), pSourceSE->GetName());

            // test for multiple targets here...maybe do missiles on existing and focus turrets on new?
            ClearTarget(m_attackTarget);
            Target(pSourceSE);
            return;
        }
    }

    switch (type) {
        case Dmg::Type::None:
        case Dmg::Type::HullHalf: {
            // nothing here; no npcs have hull reppers...yet
        } break;
        case Dmg::Type::ArmorHalf:
        case Dmg::Type::ArmorZero: {
            if (m_state == NPCAI::State::Passive) {
                // call for help ('signaling' will notifiy reppers, if applicable)
                SetSignaling(pSourceSE);
                // most passives can boost, so fall thru to set their own timer, also if applicable
            }

            auto itr = m_moduleMap.find(m_armorFxID);
            if (itr == m_moduleMap.end())
                return;
            if ((sConfig.npc.UseRepair) and (!itr->second.active))
                if (MakeRandomFloat() < m_armorRepairDelayChance)
                    ActivateSlot(m_armorFxID, myNPC);
        } break;
        case Dmg::Type::ShieldHalf:
        case Dmg::Type::ShieldZero: {
            // if we were chasing on a timer, negate timer
            m_chaseTimeEnd = 0;

            if (m_state == NPCAI::State::Passive) {
                // call for help ('signaling' will notifiy reppers, if applicable)
                SetSignaling(pSourceSE);
                // most passives can boost, so fall thru to set their own timer, also if applicable
            }

            auto itr = m_moduleMap.find(m_shieldFxID);
            if (itr == m_moduleMap.end())
                return;
            if ((sConfig.npc.UseRepair) and (!itr->second.active))
                if (MakeRandomFloat() < m_armorRepairDelayChance)
                    ActivateSlot(m_shieldFxID, myNPC);
        } break;
    }
}

void NPCAI::ShootTarget(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return;

    Damage d(myNPC,
             m_self,
             TurretMath::GetNPCToHit(myNPC, pTargetSE)
            );

    d *= m_damageMultiplier;
    pTargetSE->ApplyDamage(d);
}

// not used yet
void NPCAI::Guard(SpaceEntity* pTargetSE) {
    // this will be used by escorts in hauler spawn
    _log(NPC__AI_LOGIC, "Guard(); ");
}

// not used yet
void NPCAI::Assist(SpaceEntity* pTargetSE) {
    // relocate after completion
    // this will determine what is needed and activate proper module
    _log(NPC__AI_LOGIC, "Assist(); ");

}

void NPCAI::LaunchMissile(uint16 typeID, SpaceEntity* pTargetSE) {
    if ((typeID == 0) or (pTargetSE == nullptr))
        return;
    if ((m_state < State::Chasing) or (m_state > State::Fleeing)) {
        m_missileTimer.Disable();
        return;
    }
    // create and Launch a missile; start flying
    ItemData idata(typeID, myNPC->GetID(), myNPC->GetLocationID(), flagMissile, "NPC Missile", myNPC->GetPosition());
    InventoryItemRef missileRef = sItemFactory.SpawnItem(idata);
    if (missileRef.get() == nullptr)
        return;  // dont care
    SystemManager* pSystem = myNPC->SystemMgr();
    Missile* pMissile = new Missile(missileRef, *(pSystem->GetServiceMgr()),  pSystem, m_self, pTargetSE, myNPC);
    if (pMissile == nullptr)
        return; // dont care

    pSystem->MakeMissile(pMissile->GetMoveData());
}

void NPCAI::MissileLaunched(Missile* pMissile) {
    // check chance to shoot defender missile at incoming missile (working, verified 28jul26)
    if (MakeRandomFloat() < m_defenderChance)
        LaunchMissile(EVEDB::invTypes::DefenderI, pMissile); // defender missile
}

uint16 NPCAI::GetTargetingTime() const {
    uint16 targetTime = (m_self->GetAttribute(AttrScanSpeed).get_uint32());
    // if target time not defined (~1/2 are), use npc size to set lock time
    if (targetTime < 1500) {
        // min npc scan speed in db is 2000
        switch (m_size) {
            case NPC::Size::Swarm: {
                targetTime = 1500;
            } break;
            case NPC::Size::Frigate: {
                targetTime = 2000;
            } break;
            case NPC::Size::Destroyer: {
                targetTime = 2500;
            } break;
            case NPC::Size::Cruiser: {
                targetTime = 3500;
            } break;
            case NPC::Size::BCruiser: {
                targetTime = 4500;
            } break;
            case NPC::Size::BShip: {
                targetTime = 6000;
            } break;
            case NPC::Size::Indy: {
                targetTime = 8000;
            } break;
        }
    }

    return targetTime;

/* old  ~2008
	  (10000/D4) / ASINH(D5)

   new  ~2011
      40000 / (D4 * arcsinh(D5)^2)
	Where D4 is Scan Resolution
	Where D5 is Target Signature Radius.
*/
}

void NPCAI::DisableRepTimers(bool shield/*true*/, bool armor/*true*/) {
    if (shield)
        DeactivateSlot(m_shieldFxID);

    if (armor)
        DeactivateSlot(m_armorFxID);
}

void NPCAI::ClearAllTimers() {
// loop thru all modules and cancel as required (where active=true)
    for (auto& cur : m_moduleMap) {
        if (cur.second.active) {
            // this module is active.  cancel gfx
            SendGFX(cur.first, false);
        }
        cur.second.Reset();
    }

    m_attackTarget = nullptr;
    m_missileTimer.Disable();
    m_warpOutTimer.Disable();
    m_findTargetTimer.Disable();
}

// helper method to update speed and modifiers on npcs
void NPCAI::ChangeSpeed() {
    SpaceEntity* pTargetSE;
    // this needs more work to make these checks smarter....
    if (m_attackTarget != nullptr) {
        pTargetSE = m_attackTarget;
    //} else if (m_actionTarget != nullptr) {
    //    pTargetSE = m_actionTarget;
    } else {
        // should things be reset to default here?
        return;
    }

    const float baseSigRad = m_self->GetDefaultAttribute(AttrSignatureRadius).get_float();
    const double baseMass  = m_self->GetDefaultAttribute(AttrMass).get_double();

    double mass      = baseMass;
    float sigRadius  = baseSigRad;
    float speed      = static_cast<float>(m_cruiseSpeed);
    float maxSpeed   = static_cast<float>(m_maxSpeed);
    float multiplier = m_sigRadModifier;

    Vector3d delta = pTargetSE->GetPosition() - myNPC->GetPosition();
    double distSq = delta.LengthSq();

    MoveData* tData = pTargetSE->GetMoveData(); // should never be null

    switch (m_state) {
        case NPCAI::State::Assisting: {
            // we should match target speed, if able
            speed = tData->GetMaxSpeed() * tData->GetUSF();
            if (speed > maxSpeed) {
                _log(NPC__AI_MESSAGE, "%s cannot keep up with target %s while assisting. Returning to Idle.", \
                        myNPC->GetName(), pTargetSE->GetName());
                // this is a problem...we'll need a method to decide what to do here
                SetIdle();
                return;
            }
        } break;
        case NPCAI::State::Signaling: {
            speed *= 2.0f;
            // this should probably be changed, but test for now...
            multiplier *= 0.85;
        } break;
        case NPCAI::State::Engaged:
        case NPCAI::State::Chasing:
        case NPCAI::State::Fleeing:
        case NPCAI::State::Following: {
            double optimal = 0.0;
            double attack  = 0.0;
            double chase   = 0.0;

            if (HasTurret()) {
                // Turret or hybrid hull (live attributes pick up Tracking Disruptors automatically)
                optimal = m_self->GetAttribute(AttrMaxRange).get_float();
                const double falloff = m_self->GetAttribute(AttrFalloff).get_float();
                const double effFalloff = (falloff > 0.0) ? falloff : (optimal * 0.25);

                attack = optimal + effFalloff;
                const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
                chase  = (dbChase > attack) ? dbChase : (attack + effFalloff);
            } else if (m_missileRange > 0.0) {
                // Pure missile sniper (e.g., Pith Destroyer: maxRange == 0)
                optimal = m_missileRange * 0.70;
                attack  = m_missileRange * 0.85;
                const double dbChase = m_self->GetAttribute(AttrEntityChaseMaxDistance).get_float();
                chase   = (dbChase > attack) ? dbChase : m_missileRange;
            }

            double dbSight = m_self->GetAttribute(AttrEntityAttackRange).get_float();
            if (dbSight <= 0.0)
                dbSight = chase * 2;

            const double sight = std::max(dbSight, chase + optimal);

            double optimalSq = optimal * optimal; //max range
            double optimal2Sq = optimal * optimal * 4;
            double attackSq = attack * attack;    // optimal + falloff

            if (optimal2Sq > attackSq)
                std::swap(optimal2Sq, attackSq);

            // run near-to-far
            if (distSq <= optimalSq) {
                // we are well within attack range...slow down a bit
                speed *= 0.9f;
                multiplier *= 0.31f; //1.86
            } else if (distSq <= optimal2Sq) {
                speed = EvE::min(maxSpeed, speed * 1.2f);  // speed up a little to get closer
                multiplier *= 0.5f; //3.0
            } else if (distSq <= attackSq) {
                speed = EvE::min(maxSpeed, std::max(maxSpeed * 0.5f, speed * 1.5f));
                multiplier *= 0.75f; //4.0
            } else if (distSq <= (chase * chase)) {
                speed = maxSpeed * 0.75f;
                multiplier *= 0.9f; //5.4
            } else if (distSq <= (sight * sight)) {
                speed = maxSpeed;  //6.0
                // full modifier here
            } else {
                // are we actively chasing something?
                if (m_state == State::Chasing)
                    return;
                // outside sight range.  reset to lazy-wander (set idle here?)
                speed *= 0.5f;
                multiplier *= 0.25f; //1.5
                SetIdle();
            }
        } break;
        default:
            // covers Passive, Wandering, Delay, WarpOut, WarpFollow
            // set to cruise speed and 'default' mods
            break;
    }

    MoveData* mData = myNPC->GetMoveData(); // should never be null
    if (mData == nullptr)
        return;

    // determine how close we are to 'new' speed to see if speed is actually changing.
    // whats a 'good' threshold here?  7-1/2%?  we dont wanna spam players
    const bool speedChanged = std::abs(mData->GetUSF() - (speed / maxSpeed)) > 0.075f;

    if (speedChanged) {
        // modify sigRad and mass based on set speed (full mwd speed = full modifier)
        // npc dont have AttrEntityMaxVelocitySignatureRadiusMultiplier, so this 'corrects' it.
        sigRadius *= multiplier; // 1.5 - 6.0
        // Simulate AB/MWD mass addition when actively boosting above cruise speed
        mass *= (0.5 * multiplier); // 0.75 - 3.0  except advanced.

        if (mass < baseMass)
            mass = baseMass;

        if (mass != m_self->GetAttribute(AttrMass).get_double()) {
            // if mass changed, update ship vars too
            m_self->SetAttribute(AttrMass, mass, false);
            mData->SetAgilityInertia();
        }

        m_self->SetAttribute(AttrSignatureRadius, sigRadius, false);
    }

    if (!speedChanged)
        return; // Nothing changed — skip redundant updates and packets

    if (is_log_enabled(NPC__AI_LOGIC))
        _log(NPC__AI_LOGIC, "ChangeSpeed(); %s(%u) is updating speed from %0.1fm/s(%0.1fasfx%0.1fmax) to %0.1fm/s for state: %s.", \
            myNPC->GetName(), myNPC->GetID(), mData->GetCurSpeed(), mData->GetASF(), maxSpeed, speed, GetStateName(m_state));

    if (speedChanged) {
        const float frac = std::min(1.0f, speed / maxSpeed);
        BallPark::SetSpeedFraction(mData, frac);
    }
}

void NPCAI::SetStress(uint8 set) {
    m_stress = set;
    // this npc is part of the stress test fleet.  update distances to enhance interaction
    m_self->SetAttribute(AttrEntityAttackRange, 210000.0, false);
    m_self->SetAttribute(AttrEntityChaseMaxDistance, 150000.0, false);

    if (m_self->HasAttribute(AttrMaxRange)) {
        EvilNumber num(3.0f);
        m_self->MultiplyAttribute(AttrMaxRange, num);
    }
}

// stresstest ai state update method
void NPCAI::SetMode(uint8 mode, SpaceEntity* pTargetSE /*nullptr*/) {
    m_stress = mode;
    switch (mode) {
        default:
        case StressTestMgr::Mode::Idle: {
            SetIdle();
        } break;
        case StressTestMgr::Mode::Orbit: {
            if (pTargetSE != nullptr) {
                ChangeSpeed();
                MoveData* mData = myNPC->GetMoveData();
                mData->Clear();
                mData->SetTargetSE(pTargetSE);
                mData->SetDesiredDistance(MakeRandomInt(2500, 10000));
                BallPark::OrbitBall(mData);
            } else {
                SetWander();
            }
        } break;
        case StressTestMgr::Mode::Swarm: {
            myNPC->GetMoveData()->Clear();
            if (pTargetSE != nullptr) {
                SetChasing(pTargetSE);
            } else {
                SetWander();
            }
        } break;
        case StressTestMgr::Mode::Warp: {
            myNPC->GetMoveData()->Clear();
            SystemBubble* pBubble = myNPC->SysBubble();
            if (pBubble != nullptr) {
                Vector3d warpPt = pBubble->GetCenter();
                warpPt.MakeRandomPointOnSphereLayer(130000.0, 200000.0);
                myNPC->WarpTo(pBubble, warpPt, 0);
            }
        } break;
        case StressTestMgr::Mode::Follow: {
            myNPC->GetMoveData()->Clear();
            if (pTargetSE != nullptr) {
                SetFollowing(pTargetSE);
            } else {
                SetIdle();
            }
        } break;
        case StressTestMgr::Mode::Combat: {
            myNPC->GetMoveData()->Clear();
            if (myNPC->SysBubble() != nullptr)
                Target(sStressTest.GetEnemyTarget(myNPC->SysBubble()->GetID(), myNPC->GetWarFactionID()));
        } break;
    }
}

void NPCAI::SetRandom() {
    // this is the current leader of a follow group.  travel random directions at random times.
    m_state = State::RandomWander;

    MoveData* mData = myNPC->GetMoveData();
    Vector3d dir(MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f));
    mData->SetHeading(dir);
    BallPark::SetSpeedFraction(mData, MakeRandomFloat(0.5f, 1.0f));
    BallPark::GotoDirection(mData);
}

void NPCAI::BcastLocal(uint8 state) {
    // Only execute the broadcast package once every 30-60 server seconds
    /*
    if (myNPC->SysBubble() != nullptr)
    if (m_aiTickCount % 60 == 0) {
        std::string alertMsg = myNPC->GetName() + " is broadcasting an encrypted distress frequency to local reinforcements!";
        myNPC->SysBubble()->SendLocalChatNotification(alertMsg);
    }*/
}

const char* NPCAI::GetStateName(int8 stateID) const {
    switch (stateID) {
        case NPCAI::State::Invalid:        return "Invalid";
        case NPCAI::State::Passive:        return "Passive";
        case NPCAI::State::Delay:          return "MWD Delay";
        case NPCAI::State::Wandering:      return "Wandering";
        case NPCAI::State::Idle:           return "Idle";
        case NPCAI::State::Chasing:        return "Chasing";
        case NPCAI::State::Following:      return "Following";
        case NPCAI::State::Engaged:        return "Engaged";
        case NPCAI::State::Fleeing:        return "Fleeing";
        case NPCAI::State::Signaling:      return "Signaling";
        case NPCAI::State::WarpOut:        return "Warping Out";
        case NPCAI::State::WarpFollow:     return "Following Warp";
        default:                           return "None";
    }
}

const char* NPCAI::GetSizeName() const {
    switch (m_size) {
        case NPC::Size::None:            return "None";
        case NPC::Size::Swarm:           return "Swarm";
        case NPC::Size::Frigate:         return "Frigate";
        case NPC::Size::Destroyer:       return "Destroyer";
        case NPC::Size::Cruiser:         return "Cruiser";
        case NPC::Size::BCruiser:        return "BCruiser";
        case NPC::Size::BShip:           return "BShip";
        case NPC::Size::Indy:            return "Indy";
        default:                         return "Invalid";
    }
}

/*
    switch (m_state) {
        case NPCAI::State::Invalid: {
        } break;
        case NPCAI::State::Passive: {
        } break;
        case NPCAI::State::Wandering: {
        } break;
        case NPCAI::State::Assisting: {
        } break;
        case NPCAI::State::Idle: {
    	} break;
        case NPCAI::State::Delay: {
    	} break;
    	case NPCAI::State::Chasing: {
    	} break;
    	case NPCAI::State::Engaged: {
    	} break;
        case NPCAI::State::Fleeing: {
        } break;
        case NPCAI::State::Following: {
        } break;
        case NPCAI::State::Signaling: {
        } break;
    	case NPCAI::State::WarpOut: {
    	} break;
        case NPCAI::State::WarpFollow: {
    	} break;
    }
 */

/*
        switch (m_size) {
            case NPC::Size::Swarm: {
            } break;
            case NPC::Size::Frigate: {
            } break;
            case NPC::Size::Destroyer: {
            } break;
            case NPC::Size::Cruiser: {
            } break;
            case NPC::Size::BCruiser: {
            } break;
            case NPC::Size::BShip: {
            } break;
            case NPC::Size::Indy: {
            } break;
            case NPC::Size::Capital: {
            } break;
        }
*/

// this needs more work
void NPCAI::PickTarget() {
    // check for existing target
    if (myNPC->TargetMgr()->HasNoTargets()) {
        m_attackTarget = nullptr;
    } else {
        m_attackTarget = myNPC->TargetMgr()->GetFirstTarget();
        m_findTargetTimer.Disable();
        return;
    }

    if (myNPC->SysBubble() == nullptr)
        return;

    if (m_stress) {
        // targeting for stress fleets
        Target(sStressTest.GetEnemyTarget(myNPC->SysBubble()->GetID(), myNPC->GetWarFactionID()));
        return;
    }

    // get possible targets in bubble
    std::vector<Client*> clientVec;
    myNPC->SysBubble()->GetPlayers(clientVec);

    std::vector<DroneSE*> droneVec;
    myNPC->SysBubble()->GetDrones(droneVec);

    if (clientVec.empty() && droneVec.empty()) {
        m_findTargetTimer.Disable();
        return;
    }

    float highestThreatScore = -1.0f;
    size_t totalCandidates = clientVec.size() + droneVec.size();

    SpaceEntity* bestCandidate = nullptr;
    SpaceEntity* targetEntity = nullptr;
    bool isDrone = false;
    Client* pClient = nullptr;
    // threat assessment loop
    for (size_t i = 0; i < totalCandidates; ++i) {
        isDrone = false;
        if (i < clientVec.size()) {
            pClient = clientVec[i];
            if ((pClient == nullptr) or pClient->IsInvul() or pClient->GetShipSE()->IsDead())
                continue;
            targetEntity = pClient->GetShipSE();
        } else {
            size_t droneIndex = i - clientVec.size();
            DroneSE* pDrone = droneVec[droneIndex];
            if ((pDrone == nullptr) or pDrone->IsDead())
                continue;
            targetEntity = pDrone;  //pDrone->GetSE();
            isDrone = true;
        }

        if (targetEntity == nullptr) //|| !InSightRange(targetEntity))
            continue;

        // Pod protection gating matching your original security check rules
        if (!isDrone) {
            if (pClient->InPod()) {
                if (sConfig.npc.TargetPod) {
                    if (myNPC->SystemMgr()->GetSecurityRating() > sConfig.npc.TargetPodSec)
                        continue;
                } else {
                    continue;
                }
            }
        }

        float targetRadius = targetEntity->GetRadius();

        // If we are a Battleship (m_size == 350) or Battlecruiser (300),
        // our tracking speed is too slow to hit tiny drones. Skip them entirely!
        if (m_size >= NPC::Size::BCruiser && targetRadius <= NPC::Size::Swarm)
            continue;

        Vector3d delta = targetEntity->GetPosition() - myNPC->GetPosition();
        double distSq = delta.LengthSq();
        if (distSq <= 1.0f)
            distSq = 1.0f;

        // Base Scoring: Signature vs Proximity
        targetRadius *= 1000.0f;
        float currentScore = (targetRadius * targetRadius) / distSq;
/*
        // Prioritize targets sitting inside our weapon's optimal combat profile
        if (distSq <= m_optimalRange) {
            currentScore *= 2.0f; // Perfect accuracy zone!
        } else if (distSq <= m_falloffDistance) {
            currentScore *= 1.2f; // Falloff accuracy zone
        } else {
            currentScore *= 0.5f; // Heavy accuracy degradation zone
        }
*/
        // Dynamic Elite Target Switching
        if (isDrone && m_useTargSwitching) {
            currentScore *= 12.5f;
        } else if (isDrone) {
            // basic rats ignore drones unless forced
            currentScore *= 0.2f;
        }

        // Apply your dynamic accumulative situational modifiers (EWar, Points, Scrams)
        currentScore *= AggroModifiers(targetEntity);

        if (currentScore > highestThreatScore) {
            highestThreatScore = currentScore;
            bestCandidate = targetEntity;
        }
    }

/*
    if (m_useSecondTarget) {
        // If our primary attack target is set, but we have no separate action target yet
        if (m_attackTarget != nullptr && m_actionTarget == nullptr) {
            // Find a secondary candidate on the grid (e.g., the second highest threat or an EWar target)
            m_actionTarget = FindSecondaryTarget();

            if (m_actionTarget != nullptr) {
                _log(NPC__AI_MESSAGE, "Elite NPC %u splitting focus. Shooting %s, applying EWar to %s",
                    myNPC->GetID(), m_attackTarget->GetName(), m_actionTarget->GetName());
            }
        }
    } else {
        // Standard basic rat: Action target always mirrors the attack target
        m_actionTarget = m_attackTarget;
    } */

    // if no combat ships were scored:
    /*
    if (bestCandidateIsOnlyAMiner && pCurrentSquad != nullptr) {
        _log(NPC__AI_TRACE, "Only miners detected on belt. Initiating Squad Intimidation Formation.");

        // Command the entire squad to enter formation mode around the miners
        pCurrentSquad->SetFormationID(EVEDB::Formations::Wedge);
        pCurrentSquad->StartIntimidationHoldTimer(20000); // Hold for 20 seconds
    } */

    // Single clean lock execution per system tick frame
    if (bestCandidate != nullptr)
        Target(bestCandidate);

    m_findTargetTimer.Disable();
}

// not used yet (incomplete)
void NPCAI::SwitchTarget() {
    _log(NPC__AI_LOGIC, "SwitchTarget(); ");
    // find a way to get all targets, are we picking by preferred here?   probably so
    std::map<SpaceEntity*, TargetEntry*> targets;
    myNPC->TargetMgr()->GetAllTargets(targets);
    std::map<SpaceEntity*, TargetedByEntry*> targetby;
    myNPC->TargetMgr()->GetAllTargeters(targetby);
    m_attackTarget = nullptr;
}

float NPCAI::AggroModifiers(SpaceEntity* pTargetSE) {
    if (pTargetSE == nullptr)
        return 0.0f;

    float modifier = 1.0f;

    // 1. Is this entity actively tracking/targeting us? (Basic situational awareness)
    if (myNPC->TargetMgr()->IsTargetedBy(pTargetSE))
        modifier *= 1.3f;

    // 2. Is this entity actively firing weapons or applying damage to us?
    if (pTargetSE->TargetMgr() != nullptr )
        if (pTargetSE->TargetMgr()->GetFirstTarget(true) == myNPC)
            modifier *= 1.5f;

/** @todo:  this needs more work...

    if (myNPC->TargetMgr()->IsActivelyJammingMe(pTargetSE->GetID()))
        modifier *= 2.5f;
    if (myNPC->TargetMgr()->IsActivelyScramblingMe(pTargetSE->GetID()))
        modifier *= 3.5f;

    // 5. Macro Logistics Check: Is this ship a healer keeping our enemies alive?
    // (Crucial for advanced Sleeper / Incursion target prioritization)
    if (pTargetSE->IsActivelyHealingAllies())
        modifier *= 3.0f; // Target the Logistics Cruisers first!

    // INDUSTRIALS / MINING HULL THREAT REDUCTION
    if (pTargetSE->groupID() == mining ship, including frigates) {
        // Drastically reduce its aggro footprint from the combat perspective
        modifier *= 0.15f;

        // CRITICAL LOGIC EXCEPTIONS: Did they release combat drones?
        if (pTargetSE->HasActiveCombatDronesOnGrid()) {
            // They have chosen to fight! Restore their threat modifier back to normal parameters
            modifier *= 6.67f;
        }
    }
*/

    return modifier;
}

// poll this at 1/10s or less
SpaceEntity* NPCAI::EvaluateThreats() {
    // sConfig.npc.ThreatRadius
    SpaceEntity* bestTarget = nullptr;
    float highestThreatScore = -1.0f;

    // Get the list of all active entities on our current grid/bubble
    std::map<uint32, SpaceEntity*> visibleEntities;
    myNPC->SysBubble()->GetEntities(visibleEntities);

    Vector3d delta;
    double distanceSq;
    for (auto& cur : visibleEntities) {
        // 1. Ensure target is valid, alive, and attackable
        if (cur.second->IsNPCSE() or cur.second->IsDead())
            continue;

        delta = cur.second->GetPosition() - myNPC->GetPosition();
        distanceSq = delta.LengthSq();
      //  if (distanceSq > m_chaseRangeSq)
        //    continue; // Out of locking range

        // 2. Base Threat: Signature Radius vs Distance
        float baseThreat = cur.second->GetSelf()->GetAttribute(AttrSignatureRadius).get_float();
		baseThreat *= baseThreat;
        baseThreat /= std::max(distanceSq, 1.0);

        // 3. Modifiers Layer (EWAR & Logistics tracking)
        float droneBias = 0.0f;
        float ewarModifier = 0.0f;
        float logiModifier = 0.0f;
        /*  TODO:  not sure where/how to do these checks yet...
        if (cur.second->IsJammingMe(m_id))
            ewarModifier += 0.5f; // NPCs absolutely HATE ECM
        if (cur.second->IsWebbingMe(m_id))
            ewarModifier += 0.2f;
        if (cur.second->IsPaintingMe(m_id))
            ewarModifier += 0.15f;

        if (cur.second->IsHealing()) {
            // Priority target: Switch to the logistics cruiser keeping players alive
            logiModifier += 0.4f;
        }

        // 4. Advanced Hull Drone Bias
        if (entity->IsDrone()) {
            if (m_attributes.aiClass == AI_CLASS_SLEEPER || m_attributes.aiClass == AI_CLASS_AMARR_ELITE) {
                // This hull actively prioritizes clearing drones off the field!
                droneBias += 0.35f;
            } else {
                // Normal pirate hulls generally ignore drones unless provoked
                droneBias -= 0.1f;
            }
        }
        */

        // 5. Calculate Final Score
        float finalThreatScore = baseThreat * (1.0f + ewarModifier + logiModifier + droneBias);

        // 6. Retain the apex threat
        if (finalThreatScore > highestThreatScore) {
            highestThreatScore = finalThreatScore;
            bestTarget = cur.second;
        }
    }

    return bestTarget;
}

SpaceEntity* NPCAI::FindSecondaryTarget() {
    //  finish this...
    return nullptr;
}

void NPCAI::ExecuteCombatMovement(SpaceEntity* pPlayerTarget) {
    Squad* pSquad = myNPC->GetSquad();
/** todo:  will need more thought and infrastructure to implement this
    // Fallback: If no squad or formation is active, run your original free-for-all pathfinding
    if (pSquad == nullptr || !pSquad->IsFormationActive()) {
        OrbitBall(pPlayerTarget, m_flyRange);
        return;
    }

    if (myNPC->IsSquadLeader()) {
        // The Leader acts as the master absolute world navigator
        OrbitBall(pPlayerTarget, m_flyRange);

        _log(NPC__AI_TRACE, "Squad Leader %u executing master orbit path around %s.",
             myNPC->GetID(), pPlayerTarget->GetName());
    } else {
        // The Subordinates completely ignore the player target!
        NPC* leader = pSquad->GetLeader();
        uint8 mySlotIndex = myNPC->GetMemberSlotIndex();

        // Command Destiny to execute a relative follow lock on the Leader entity,
        // passing your static sDataMgr offset index to prevent collisions!
        FollowInFormation(leader, mySlotIndex);
    }
    */
}
