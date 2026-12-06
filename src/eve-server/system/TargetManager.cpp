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
*/
/** @todo (Allan)  add target lost and target fail reasons.
 * maybe make common function, and pass "add", "clear", "otheradd", reason, etc ??
 *
 * NOTE:  the above suggestions have been completed and are in TargetManager.new
 *      still have bugs to work out.
 */

#include "../eve-server.h"

#include "EVEServerConfig.h"
#include "Profiler.h"
#include "Client.h"
#include "inventory/AttributeEnum.h"
#include "npc/NPC.h"
#include "npc/NPCAI.h"
#include "npc/Drone.h"
#include "pos/Structure.h"
#include "pos/Tower.h"
#include "pos/sovStructures/TCU.h"
#include "pos/sovStructures/IHub.h"
#include "ship/Ship.h"
#include "ship/modules/ActiveModule.h"
#include "ship/modules/MiningLaser.h"
#include "ship/modules/Prospector.h"
#include "system/TargetManager.h"
#include "system/SpaceEntity.h"
#include "system/SystemBubble.h"

TargetManager::TargetManager(SpaceEntity *self)
: mySE(self),
m_canAttack(false)
{
}

bool TargetManager::Process() {
    const double profileStartTime = (sConfig.debug.UseProfiling ? GetProfileTime() : 0.0);

    if (m_targets.empty())
        return false;

    //process outgoing targeting (outgoing will call incoming as needed)
    std::map<SpaceEntity*, TargetEntry*>::iterator itr = m_targets.begin(), end = m_targets.end();
    while (itr != end) {
        if ((itr->first == nullptr) or (itr->second == nullptr)) {
            itr = m_targets.erase(itr);
            end = m_targets.end();
            continue;
        }
        switch (itr->second->state) {
            case State::Idle:
            case State::Locked:{          //do nothing
            } break;
            case State::Passive: {  // this will be used with stealth modules (which, ofc, are not written yet)
                if (itr->second->timer.Check(false)) {
                    itr->second->timer.Disable();
                    itr->second->state = State::Locked;
                    _log(TARGET__TRACE, "%s(%u) has finished passively locking %s(%u)", \
                    mySE->GetName(), mySE->GetID(), itr->first->GetName(), itr->first->GetID());
                    TargetAdded(itr->first);
                    m_canAttack = true;
                    // if npc, notify ai.  for now, we are calling attack
                    if (mySE->IsNPCSE())
                        mySE->GetNPCSE()->GetAI()->AttackTarget(itr->first);
                }
            } break;
            case State::Locking: {
                if (itr->second->timer.Check(false)) {
                    itr->second->timer.Disable();
                    itr->second->state = State::Locked;
                    _log(TARGET__TRACE, "%s(%u) has finished locking %s(%u)", \
                            mySE->GetName(), mySE->GetID(), itr->first->GetName(), itr->first->GetID());
                    if (itr->first->TargetMgr() != nullptr)
                        itr->first->TargetMgr()->TargetedByLocked(mySE);
                    TargetAdded(itr->first);
                    m_canAttack = true;
                    // if npc, notify ai.  for now, we are calling attack
                    if (mySE->IsNPCSE())
                        mySE->GetNPCSE()->GetAI()->AttackTarget(itr->first);
                }
            } break;
        }
        ++itr;
    }

    if (sConfig.debug.UseProfiling)
        sProfiler.AddTime(Profile::Type::targets, GetProfileTime() - profileStartTime);

    return true;
}

void TargetManager::Unload() {
    for (auto &cur : m_targets)
        SafeDelete(cur.second);
    m_targets.clear();
    for (auto &cur : m_targetedBy)
        SafeDelete(cur.second);
    m_targetedBy.clear();
}

bool TargetManager::StartTargeting(SpaceEntity *tSE, ShipItemRef sRef)
{   // NOTE this is for players and CAN throw (client calls this inside try/catch block)
    if (!mySE->HasPilot()) {
        codelog(TARGET__ERROR, "StartTargeting() called by pilot-less ship %s(%u) to target %s(%u)", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        return false;
    }

    if (tSE == nullptr)
        return false;
    //first make sure they are not already in the list
    if (m_targets.find(tSE) != m_targets.end()) {
        _log(TARGET__DEBUG, " %s(%u): Told to target %s(%u), but we are already targeting them. Ignoring request.", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        return false;
    }

    // Check if target is an invulnerable structure
    if (tSE->IsTCUSE()) {
        if (tSE->GetTCUSE()->GetState() == EVEPOS::StructureState::Online) {
            mySE->GetPilot()->SendNotifyMsg("You cannot target an invulnerable structure.");
            return false;
        }
    } else if (tSE->IsIHubSE()) {
        if (tSE->GetIHubSE()->GetState() == EVEPOS::StructureState::Online) {
            mySE->GetPilot()->SendNotifyMsg("You cannot target an invulnerable structure.");
            return false;
        }
    } else if (tSE->IsOutpostSE()) {
            // For now, don't allow targeting outposts. This will need to be changed later.
            mySE->GetPilot()->SendNotifyMsg("You cannot target an invulnerable structure.");
            return false;
    }

    // get lower of ship and char target skills, with minimum of 1
    int8 maxLockedTargets = 1;
    int8 maxCharTargets = mySE->GetPilot()->GetChar()->GetSkillLevel(EvESkill::Targeting);
    maxCharTargets += mySE->GetPilot()->GetChar()->GetSkillLevel(EvESkill::Multitasking);
    if (maxCharTargets > 1)
        maxLockedTargets = maxCharTargets;

    int8 maxShipTargets = static_cast<uint8>(sRef->GetAttribute(AttrMaxLockedTargets).get_uint32());
    if (maxShipTargets > 0)  // is this redundant?
        if (maxLockedTargets > maxShipTargets)
            maxLockedTargets = maxShipTargets;

    if (m_targets.size() >= maxLockedTargets) {
        mySE->GetPilot()->SendNotifyMsg("Your ship and skills combination can only handle %u targets at a time.", maxLockedTargets);
        _log(TARGET__DEBUG, " %s(%u): Told to target %s(%u), but we already have max targets of %u.  Ignoring request.", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID(), maxLockedTargets);
        return false;
    }

    // Check against max target range
    double maxTargetRange = sRef->GetAttribute(AttrMaxTargetRange).get_double();
    Vector3d rangeToTarget = tSE->GetPosition() - mySE->GetPosition();
    // adjust for target radius, in case of ice or other large objects..
    double targetDistance = rangeToTarget.Length();
    if (tSE->IsAsteroidSE())
        targetDistance -= tSE->GetRadius();
    if (targetDistance > maxTargetRange) {
        mySE->GetPilot()->SendNotifyMsg("Your ship and skills combination can only target to %.0f meters.  %s is %.0f meters away.", \
        maxTargetRange, tSE->GetName(), targetDistance);
        _log(TARGET__DEBUG, " %s(%u): Told to target %s(%u), but they are too far away.  Ignoring request.", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        return false;
    }

    // Calculate Time to Lock target:
    float lockTime = TimeToLock(sRef, tSE);

    if (is_log_enabled(TARGET__INFO))
        _log(TARGET__INFO, "Pilot %s in %s(%u) started targeting %s(%u) at %.1fm with %.2fs lock time.", \
                mySE->GetPilot()->GetName(), mySE->GetName(), mySE->GetID(), tSE->GetName(), \
                tSE->GetID(), targetDistance, lockTime);

    TargetEntry *te = new TargetEntry();
        te->state = State::Locking;
        te->timer.Start(lockTime * 1000);      //timer has ms resolution
    m_targets[tSE] = te;
    if (tSE->TargetMgr() != nullptr)
        tSE->TargetMgr()->TargetedAdd(mySE);

    sEntityMgr.AddTargMgr(mySE, this);

    Dump();
    return true;
}

bool TargetManager::StartTargeting(SpaceEntity* tSE, uint16 lockTime, uint8 maxLockedTargets, double maxTargetLockRange, bool &chase)
{       // NOTE  this is for npcs (including player drones)
    if (tSE == nullptr)
        return false;
    // error check for testing drones...will remove later
    if (maxLockedTargets < 1) {
        sLog.Error("TM::StartTargeting()","<1 locked for %s", mySE->GetName());
        if (sConfig.server.StackTrace)
            EvE::traceStack();
        return false;
    }


    //first make sure they are not already in the list
    if (m_targets.find(tSE) != m_targets.end()) {
        _log(TARGET__DEBUG, " %s(%u): Told to target %s(%u), but we are already targeting them. Ignoring request.", \
        mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        return true;
    }
    // Check against max locked target count
    if (m_targets.size() >= maxLockedTargets){
        _log(TARGET__DEBUG, " %s(%u): Told to target %s(%u), but we already have max targets.  Ignoring request.", \
        mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        return false;
    }
    // Check against max target range, except drones
    if (!mySE->IsDroneSE()) {
        Vector3d delta = tSE->GetPosition() - mySE->GetPosition();
        double distSq = delta.LengthSq();
        if (distSq > (maxTargetLockRange * maxTargetLockRange)) {
            _log(TARGET__TRACE, " %s(%u): Told to target %s(%u), but they are too far away.  Begin Approaching.", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
            chase = true;
            return false;
        }
    }

    TargetEntry *te = new TargetEntry();
        te->state = State::Locking;
        te->timer.Start(lockTime);
    m_targets[tSE] = te;
    if (tSE->TargetMgr() != nullptr)
        tSE->TargetMgr()->TargetedAdd(mySE);

    _log(TARGET__INFO, "%s(%u) started targeting %s(%u) (%.2fs lock time)", \
            mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID(), static_cast<float>(lockTime / 1000.0f));

    sEntityMgr.AddTargMgr(mySE, this);

    Dump();

    return true;
}

void TargetManager::RemoveTarget(SpaceEntity* tSE) {
    if (tSE == nullptr)
        return;
    std::map<SpaceEntity*, TargetEntry*>::iterator itr = m_targets.find(tSE);
    if (itr != m_targets.end()) {
        SafeDelete(itr->second);
        m_targets.erase(itr);
    }
    if (m_targets.empty()) {
        m_canAttack = false;
        // no targets to process.  remove from proc map
        sEntityMgr.DeleteTargMgr(mySE);
    }
    _log(TARGET__TRACE, "RemoveTarget:  %s(%u) has removed target %s(%u).", \
            mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());

    Dump();
}

void TargetManager::ClearTarget(SpaceEntity *tSE) {
    if ((tSE == nullptr) or tSE->IsDead())
        return;
    //let the other entity know they are no longer targeted.
    if (tSE->TargetMgr() != nullptr)
        tSE->TargetMgr()->TargetedByLost(mySE);
    //clear it from our own state
    TargetLost(tSE);
    if (m_targets.empty()) {
        m_canAttack = false;
        // no targets to process.  remove from proc map
        sEntityMgr.DeleteTargMgr(mySE);
    }
    _log(TARGET__TRACE, "ClearTarget:  %s(%u) has cleared target %s(%u).", \
            mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
}

void TargetManager::ClearModules() {
    auto itr = m_modules.begin();
    while (itr != m_modules.end()) {
        itr->second->AbortCycle();
        itr = m_modules.erase(itr);
    }
}

void TargetManager::ClearAllTargets(bool notify/*true*/) {
    _log(TARGET__TRACE, "%s(%u) - i am clearing all target data.", mySE->GetName(), mySE->GetID());
    ClearTargets(notify);
    ClearFromTargets();
    if (notify)
        TargetsCleared();
    _log(TARGET__TRACE, "ClearAllTargets:  %s(%u) has cleared all targeting information.", mySE->GetName(), mySE->GetID());
}

void TargetManager::ClearTargets(bool notify/*true*/) {
    m_canAttack = false;

    for (auto &cur : m_targets) {
        // failsafe   still chance this code is incomplete
        if (cur.first->TargetMgr() != nullptr)
            cur.first->TargetMgr()->TargetedByLost(mySE);
        SafeDelete(cur.second);
        _log(TARGET__TRACE, "ClearTargets() - %s(%u) has cleared target %s(%u).",
                mySE->GetName(), mySE->GetID(), cur.first->GetName(), cur.first->GetID());
    }

    m_targets.clear();

    // no targets to process.  remove from proc map
    sEntityMgr.DeleteTargMgr(mySE);

    Dump();
}

void TargetManager::ClearFromTargets() {
    if (m_targetedBy.empty())
        return;

    std::vector<SpaceEntity *> ToNotify;
    for (auto &cur : m_targetedBy) {
        SafeDelete(cur.second);
        //do not notify until we clear our target list! otherwise Bad Things happen. (invalidate iterator here)
        ToNotify.push_back(cur.first);
        _log(TARGET__TRACE, "ClearFrom() - %s(%u) has added %s(%u) to delete list.", \
                mySE->GetName(), mySE->GetID(), cur.first->GetName(), cur.first->GetID());
    }

    m_targetedBy.clear();

    for (auto &cur : ToNotify)
        if (cur->TargetMgr() != nullptr)
            cur->TargetMgr()->TargetLost(mySE);

    Dump();
}

void TargetManager::TargetLost(SpaceEntity *tSE) {
    if (tSE == nullptr)
        return;
    std::map<SpaceEntity *, TargetEntry *>::iterator itr = m_targets.find(tSE);
    if (itr == m_targets.end())
        return;

    SafeDelete(itr->second);
    m_targets.erase(itr);

    if (m_targets.empty()) {
        m_canAttack = false;
        // no targets to process.  remove from proc map
        sEntityMgr.DeleteTargMgr(mySE);
    }
    _log(TARGET__INFO, "%s(%u) has lost lock on %s(%u)", mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());

    if (mySE->IsSentrySE()) {
     // tell sentry it's target is gone.
        return;
    }

    if (mySE->IsDroneSE()) {
        mySE->GetDroneSE()->GetAI()->TargetLost(tSE);
        return;
    }

    //mySE->DestinyMgr()->EntityRemoved(tSE);

    if (mySE->IsNPCSE())
        mySE->GetNPCSE()->TargetLost(tSE);
    if (!mySE->HasPilot())
        return;

    Notify_OnTarget te;
        te.mode = "lost";
        te.targetID = tSE->GetID();
        //te.reason = "Docking";
    Notify_OnMultiEvent multi;
        multi.events = new PyList();
        multi.events->AddItem(te.Encode());
    PyTuple* tmp = multi.Encode();   //this is consumed below
    mySE->GetPilot()->SendNotification("OnMultiEvent", "clientID", &tmp);

    Dump();
}

void TargetManager::TargetedByLocked(SpaceEntity* pSE) {
    // this call tells object that target lock has been completed
    _log(TARGET__TRACE, "%s(%u) has been locked by %s(%u)", \
            mySE->GetName(), mySE->GetID(), pSE->GetName(), pSE->GetID());

    mySE->ShipTargeted(pSE);
}

void TargetManager::TargetedByLost(SpaceEntity* pSE) {
    std::map<SpaceEntity *, TargetedByEntry *>::iterator itr = m_targetedBy.find(pSE);
    if (itr == m_targetedBy.end()) {
        _log(TARGET__DEBUG, "%s(%u) TargetByLost() - Tried to notify %s(%u) of target lost, but they did not have us targeted.", \
                mySE->GetName(), mySE->GetID(), pSE->GetName(), pSE->GetID());
        return;
    }

    _log(TARGET__TRACE, "%s(%u) is no longer locked by %s(%u)", \
            mySE->GetName(), mySE->GetID(), pSE->GetName(), pSE->GetID());

    SafeDelete(itr->second);
    m_targetedBy.erase(itr);
    TargetedLost(pSE);
}

/*****************
 * these are incomplete at this time....
 *   NOTE:  some of these are updates, some events, and some are just notifications
    OnTarget.mode (- reason)
        try - you begin target lock
        add - you successfully locked a target
        clear - you are clearing all targets
        lost - you have lost a target
            - Docking - target docking
            - Destroyed - target destroyed
            - StoppedTargeting - you canceled targeting
        otheradd - somebody else has targeted you
        otherlost - somebody else has lost target lock on you
            - Docking - they docked
            - WarpingOut - they warped away
            - StoppedTargeting - they canceled targeting (after lock completed)
        otherfail - somebody else failed to target you
            - WarpingOut - you warped away before their target lock completed  (notification; not OnTarget event)
*/

void TargetManager::TargetAdded(SpaceEntity* tSE) {
    if (tSE == nullptr)
        return;
    _log(TARGET__TRACE, "%s(%u) - adding locked target %s(%u).", \
            mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
    // call TargetAdded() for AI (if any)
    mySE->TargetAdded(tSE);

    if (!mySE->HasPilot())
        return;

    PyTuple* up(nullptr);
    Notify_OnTarget te;
        te.mode = "add";
        te.targetID = tSE->GetID();
    up = te.Encode();
    // should this be bubblecast?  *victim* targeted by *aggressor*
    mySE->GetPilot()->QueueDestinyEvent(&up);
    OnDamageStateChange odsc;
        odsc.entityID = tSE->GetID();
        odsc.state = tSE->MakeDamageState();
    up = odsc.Encode();
    mySE->GetPilot()->QueueDestinyUpdate(&up);
}

void TargetManager::TargetedAdd(SpaceEntity *tSE) {
    if (tSE == nullptr)
        return;
    //first make sure they are not already in the list
    if (m_targetedBy.find(tSE) != m_targetedBy.end()) {
        _log(TARGET__INFO, "Cannot add %s(%u) to %s(%u)'s locked list: they're already in there.", \
                tSE->GetName(), tSE->GetID(), mySE->GetName(), mySE->GetID());
        return;
    } else {
        //new entry.
        _log(TARGET__TRACE, "%s(%u) - %s(%u) has started target lock on me.", \
                mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
        TargetedByEntry *te = new TargetedByEntry();
        te->state = State::Locking;
        m_targetedBy[tSE] = te;
    }

    mySE->TargetedAdd(tSE);

    if (!mySE->HasPilot())
        return;
    Notify_OnTarget te;
        te.mode = "otheradd";
        te.targetID = tSE->GetID();
    Notify_OnMultiEvent multi;
        multi.events = new PyList();
        multi.events->AddItem(te.Encode());
    PyTuple* tmp = multi.Encode();
    mySE->GetPilot()->SendNotification("OnMultiEvent", "clientID", &tmp);
}

void TargetManager::TargetedLost(SpaceEntity *tSE) {
    if (tSE == nullptr)
        return;
    _log(TARGET__TRACE, "%s(%u) - %s(%u) has lost target lock on me.", \
            mySE->GetName(), mySE->GetID(), tSE->GetName(), tSE->GetID());
    if (!mySE->HasPilot())
        return;
    Notify_OnTarget te;
        te.mode = "otherlost";
        te.targetID = tSE->GetID();
       // te.reason = "WarpingOut";
       // te.reason = "StoppedTargeting";
    Notify_OnMultiEvent multi;
        multi.events = new PyList();
        multi.events->AddItem(te.Encode());
    PyTuple* tmp = multi.Encode();
    mySE->GetPilot()->SendNotification("OnMultiEvent", "clientID", &tmp);
}

void TargetManager::TargetsCleared() {
    if (!mySE->HasPilot())
        return;
    Notify_OnTarget te;
        te.mode = "clear";
        te.targetID = 0;
    Notify_OnMultiEvent multi;
        multi.events = new PyList();
        multi.events->AddItem(te.Encode());
    PyTuple* tmp = multi.Encode();
    mySE->GetPilot()->SendNotification("OnMultiEvent", "clientID", &tmp);
}

bool TargetManager::IsTargeting(SpaceEntity* tSE) {
    if (m_targets.empty())
        return false;

    return (m_targets.find(tSE) != m_targets.end());
}

bool TargetManager::IsTargetLocked(SpaceEntity* tSE) {
    if (m_targets.empty())
        return false;

    auto itr = m_targets.find(tSE);
    if (itr == m_targets.end())
        return false;

    return (itr->second->state == State::Locked);
}

bool TargetManager::IsTargetedBy(SpaceEntity* pSE) {
    return (m_targetedBy.find(pSE) != m_targetedBy.end());
}

SpaceEntity* TargetManager::GetFirstTarget(bool need_locked/*false*/) {
    if (m_targets.empty())
        return nullptr;

    if (!need_locked)
        return m_targets.begin()->first;

    std::map<SpaceEntity *, TargetEntry *>::iterator itr = m_targets.begin();
    for (; itr != m_targets.end(); itr++)
        if (itr->second->state == State::Locked)
            return itr->first;

    return nullptr;
}

PyList* TargetManager::GetTargets() const {
    PyList* result = new PyList();
    if (m_targets.empty())
        return result;

    std::map<SpaceEntity *, TargetEntry *>::const_iterator itr = m_targets.begin();
    for (; itr != m_targets.end(); itr++)
        result->AddItemInt(itr->first->GetID());

    return result;
}

PyList* TargetManager::GetTargeters() const {
    PyList* result = new PyList();
    if (m_targetedBy.empty())
        return result;

    std::map<SpaceEntity*, TargetedByEntry*>::const_iterator itr = m_targetedBy.begin();
    for(; itr != m_targetedBy.end(); itr++)
        result->AddItemInt(itr->first->GetID());

    return result;
}

// no longer used.  1Feb18
// will be used by advanced NPCs....eventually
SpaceEntity* TargetManager::GetTarget(uint32 targetID, bool need_locked/*true*/) const {
    if (m_targets.empty())
        return nullptr;

    std::map<SpaceEntity*, TargetEntry*>::const_iterator itr = m_targets.begin();
    for (; itr != m_targets.end(); itr++) {
        if (itr->first->GetID() != targetID)
            continue;
        //found it...
        if (need_locked and (itr->second->state != State::Locked)) {
            _log(TARGET__INFO, "Found target %u, but it is not locked.", targetID);
            continue;
        }
        _log(TARGET__INFO, "Found target %u: %s (nl? %s)", targetID, itr->first->GetName(), need_locked?"yes":"no");
        return itr->first;
    }
    _log(TARGET__INFO, "Unable to find target %u (nl? %s)", targetID, need_locked?"yes":"no");
    return nullptr;    //not found.
}

void TargetManager::AddTargetModule(ActiveModule* pMod)
{
    _log(TARGET__INFO, "Adding %s's %s to %s's activeModule list.", \
            pMod->GetShipRef()->name(), pMod->GetSelf()->name(), mySE->GetName());

    m_modules.emplace(pMod->itemID(), pMod);
}

void TargetManager::RemoveTargetModule(ActiveModule* pMod)
{
    _log(TARGET__INFO, "Removing the %s on %s from %s's activeModule list.", \
            pMod->GetSelf()->name(), pMod->GetShipRef()->name(), mySE->GetName());

    m_modules.erase(pMod->itemID());
}

// called by SpaceEntity::Killed() and SpaceEntity::Delete()
void TargetManager::Destroyed()
{
    _log(TARGET__INFO, "%s(%u) has been destroyed. %zu modules, %zu targets, and %zu targeters in maps.", \
            mySE->GetName(), mySE->GetID(), m_modules.size(), m_targets.size(), m_targetedBy.size());

    std::string effect = "TargetDestroyed";

    /*
    // determine if this target has assigned drones in space and let them know
    for (auto &cur : m_targetedBy) {
        if (cur.first->IsDroneSE())
            cur.first->GetDroneSE()->TargetDestroyed(mySE);
    } */

    ActiveModule* module = nullptr;
    // iterate thru the map of modules targeting this object, and call Deactivate on each.
    std::map<uint32, ActiveModule*>::iterator itr = m_modules.begin();
    while (itr != m_modules.end()) {
        //  some modules should immediately cease cycle when target destroyed.  miners are NOT in this call
        switch (itr->second->groupID()) {
            case EVEDB::invGroups::Target_Painter:
            case EVEDB::invGroups::Tracking_Disruptor:
            case EVEDB::invGroups::Remote_Sensor_Damper:
            case EVEDB::invGroups::Remote_Sensor_Booster:
            case EVEDB::invGroups::Armor_Repair_Projector:
            case EVEDB::invGroups::Shield_Transporter:
            case EVEDB::invGroups::Energy_Vampire:
            case EVEDB::invGroups::Energy_Transfer_Array:
            case EVEDB::invGroups::Energy_Destabilizer:
            case EVEDB::invGroups::Tractor_Beam:
            case EVEDB::invGroups::Projected_ECCM:
            case EVEDB::invGroups::Ship_Scanner:
            case EVEDB::invGroups::Cargo_Scanner: {
                // AbortCycle() will call AM::Clear(), which removes this module from m_modules
                //  downside is we are trying to iterate thru m_modules.
                module = itr->second;
                // remove current module and advance the iterator
                itr = m_modules.erase(itr);
                module->AbortCycle();
            } break;
            default: {
                itr->second->Deactivate(effect);
                ++itr;
            } break;
        }
    }

    ClearAllTargets();
    Dump();
}

// specific for asteroids; only called by asteroids
void TargetManager::Depleted(InventoryItemRef iRef) {
    //TODO:  determine if this target has assigned drones in space and call drone:targetdestroyed

    // this should only be called by a non-miner module, if shooting roids are enabled.
    std::map<uint32, ActiveModule*>::iterator itr = m_modules.find(iRef->itemID());
    if (itr != m_modules.end()) {
        // just in case, verify this isnt miner, but if it is, send to Depleted
        if (itr->second->IsMiningLaser()) {
            Depleted(itr->second->GetMiningModule());
            return;
        }
    }
    // remove this module from map.
    m_modules.erase(iRef->itemID());
    // if there are miners activated on this rock, get first one and send to Depleted()
    //   to properly create mined ore and shut down modules
    for (auto &cur : m_modules)
        if (cur.second->IsMiningLaser())
            Depleted(cur.second->GetMiningModule());
}

// specific for asteroids; only called by asteroids
void TargetManager::Depleted(MiningLaser* pMod) {
    if (!mySE->IsAsteroidSE()) {
        codelog(MODULE__ERROR, "Depleted() called by Non Asteroid %s", mySE->GetName());
        return;
    }

    //TODO:  determine if this target has assigned drones in space and call drone:targetdestroyed

    // remove master module here to avoid placement in map
    m_modules.erase(pMod->itemID());

    std::multimap<float, MiningLaser*> mMap;
    // iterate thru the map of modules and add to map as MiningLasers with their mining volume
    std::map<uint32, ActiveModule*>::iterator itr = m_modules.begin();
    while (itr != m_modules.end()) {
        // we only want mining lasers here
        if (itr->second->IsMiningLaser())
            mMap.emplace(itr->second->GetMiningModule()->GetMiningVolume(), itr->second->GetMiningModule());
        itr = m_modules.erase(itr);     //remove module from map here to avoid segfault on rock delete
    }

    // call Depleted() on master module with map of active modules
    pMod->Depleted(mMap);
}

float TargetManager::TimeToLock(ShipItemRef sRef, SpaceEntity* tSE) const {
    /*  default to using lock times for all entities
    if ((tSE->IsAsteroidSE()) or (tSE->IsDeployableSE()) or (tSE->IsWreckSE())
        or  (tSE->IsContainerSE()) or (tSE->IsInanimateSE()))
        return 2.0f;
    */

    //  fixed lock time  -allan 24Dec14  -updated 26May15   -revisited after new effects system implementation 25Mar17
    uint32 scanRes(sRef->GetAttribute(AttrScanResolution).get_uint32());
    uint32 sigRad(25); // set base as capsule with 25m signature radius

    if (tSE->GetSelf().get() != nullptr)
        if (tSE->GetSelf()->HasAttribute(AttrSignatureRadius))
            sigRad = tSE->GetSelf()->GetAttribute(AttrSignatureRadius).get_uint32();

        //https://wiki.eveonline.com/en/wiki/Targeting_speed
        //locktime = 40000/(scanres * asinh(sigrad)^2)
        float time(40000 / (scanRes * std::pow(asinh(sigRad), 2)));   // higher scan res means faster lock time.

        /*  distance-based modifier to targeting speed?         sure, why the hell not?   -allan 27.6.15
         *  +0.1s for each 10k distance
         *     distance = pos - targ.pos
         *     disMod = distance / 10k (for 10k increments)
         *     time += disMod * 0.1
         */
        Vector3d delta = tSE->GetPosition() - sRef->position();
        double distance = delta.Length();
        // check for snipers... >85k distance do NOT need additional 7.5+s to targettime
        // should we check LRT skill for pilots to modify this?  yes....not sure how to modify time using this yet...
        /*
         *    uint8 sLevel = 1;
         *    if (ship->HasPilot()) {
         *        sLevel += ship->GetPilot()->GetChar()->GetSkillLevel(EvESkill::LongRangeTargeting);   // bonus to target range
         *        sLevel += ship->GetPilot()->GetChar()->GetSkillLevel(EvESkill::SignatureAnalysis); // skill at operating target systems
         *        sLevel += ship->GetPilot()->GetChar()->GetSkillLevel(EvESkill::Electronics);   // basic ship sensor and computer systems
}
*/
        //if (mySE->IsNPCSE())      // not all snipers are npc
        if (distance > 85000)
            distance -= 75000;

        float disMod = (distance / 10000);
        if (disMod < 1)
            disMod = 0.0f;
        time += (disMod * 0.1f);

        return time;
}

void TargetManager::QueueEvent(PyTuple** event) const
{
    for (auto &cur : m_targetedBy)
        if (cur.first->HasPilot()) {
            PyIncRef(*event);
            cur.first->GetPilot()->QueueDestinyEvent(event);
        }
}

void TargetManager::QueueUpdate(PyTuple** update) const
{
    for (auto &cur : m_targetedBy)
        if (cur.first->HasPilot()) {
            PyIncRef(*update);
            cur.first->GetPilot()->QueueDestinyUpdate(update);
        }
}

/* debugging methods */
std::string TargetManager::TargetList(uint16 &length, uint16 &count) {
    std::ostringstream str;
    if (m_targets.empty()) {
        str << "Targets: <br>";
        str << "   *NONE*<br>";
        length += 23;
    } else {
        str << "Targets: <br>";
        length += 11;
        for (auto &cur : m_targets) {
            str << "  " << cur.first->GetName();
            str << " (" << cur.first->GetID() << ") <br>";
            length += 35;
            ++count;
        }
    }
    if (m_targetedBy.empty())  {
        str << "Targeted by: <br>";
        str << "   *NONE*<br>";
        length += 28;
    } else {
        str << "Targeted by: <br>";
        length += 15;
        for (auto &cur : m_targetedBy) {
            str << "  " << cur.first->GetName();
            str << " (" << cur.first->GetID() << ") <br>";
            length += 35;
            ++count;
        }
    }
    str << "Active Modules: (ship:module)<br>";
    length += 30;
    if (m_modules.empty()) {
        str << "   *NONE*";
        length += 10;
    } else {
        for (auto &cur : m_modules) {
            str << "  " << cur.second->GetShipRef()->itemName();
            str << ":" << cur.second->GetSelf()->itemName() << "<br>";
            length += 55;
            ++count;
        }
    }

    return str.str();
}

void TargetManager::Dump() const {
    if (!is_log_enabled(TARGET__DUMP))
        return;
    if (mySE->IsMissileSE())
        return;

    _log(TARGET__DUMP, "Target Dump for %s(%u):", mySE->GetName(), mySE->GetID());
    if (m_targets.empty()) {
        _log(TARGET__DUMP, "    No Targets");
    } else {
        for (auto &cur : m_targets)
            cur.second->Dump(cur.first);
    }
    if (m_targetedBy.empty()) {
        _log(TARGET__DUMP, "    No Targeters");
    } else {
        for (auto &cur : m_targetedBy)
            cur.second->Dump(cur.first);
    }

    _log(TARGET__DUMP, "    Active Modules: (ship:module(moduleID))");
    if (m_modules.empty()) {
        _log(TARGET__DUMP, "      *NONE*");
    } else {
        for (auto &cur : m_modules)
            _log(TARGET__DUMP, "\t\t %s: %s(%u)", cur.second->GetShipRef()->name(), cur.second->GetSelf()->name(), cur.second->itemID());
    }
}

void TargetEntry::Dump(SpaceEntity* pSE) const {
    if (pSE == nullptr)
        return;
    if (timer.Enabled()) {
        _log(TARGET__DUMP, "    Targeting %s(%u): %s - Timer Running with %ums remaining.", \
                pSE->GetName(), pSE->GetID(), TargetManager::GetStateName(state), timer.GetRemainingTime());
    } else {
        _log(TARGET__DUMP, "    Targeting %s(%u): %s", pSE->GetName(), pSE->GetID(), TargetManager::GetStateName(state));
    }
}

void TargetedByEntry::Dump(SpaceEntity* pSE) const {
    if (pSE == nullptr)
        return;
    _log(TARGET__DUMP, "    Targeted By %s(%u): %s", pSE->GetName(), pSE->GetID(), TargetManager::GetStateName(state));
}

const char* TargetManager::GetStateName(uint8 state) {
    switch(state) {
        case State::Idle:      return "Idle";
        case State::Locking:   return "Locking";
        case State::Passive:   return "Passive";
        case State::Locked:    return "Locked";
        default:                        return "Invalid";
    }
}

const char* TargetManager::GetModeName(uint8 mode) {
    switch(mode) {
        case Mode::None:       return "None";
        case Mode::Add:        return "Add";
        case Mode::Lost:       return "Lost";
        case Mode::Clear:      return "Clear";
        case Mode::OtherAdd:   return "OtherAdd";
        case Mode::OtherLost:  return "OtherLost";
        case Mode::LockedBy:   return "LockedBy";
        default:                        return "Invalid";
    }
}
