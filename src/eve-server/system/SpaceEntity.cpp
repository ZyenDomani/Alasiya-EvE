/*
    ------------------------------------------------------------------------------------
    LICENSE:
    ------------------------------------------------------------------------------------
    This file is part of EVEmu: EVE Online Server Emulator
    Copyright 2006 - 2016 The EVEmu Team
    For the latest information visit http://evemu.org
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

#include "../eve-server.h"

#include "ConsoleCommands.h"
#include "Client.h"
#include "Container.h"
#include "EVEServerConfig.h"
#include "PyServiceMgr.h"
#include "StatisticMgr.h"
#include "account/AccountService.h"
#include "character/Character.h"
#include "fleet/FleetService.h"
#include "inventory/AttributeEnum.h"
#include "planet/CustomsOffice.h"
#include "planet/Planet.h"
#include "pos/Structure.h"
#include "standing/StandingMgr.h"
#include "station/Station.h"
#include "system/SystemBubble.h"
#include "system/SpaceEntity.h"
#include "system/SystemManager.h"


SpaceEntity::SpaceEntity(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
:m_bubble(nullptr),m_system(system),m_targMgr(nullptr),m_moveData(nullptr),m_services(services),
m_self(self),m_harmonic(EVEPOS::Harmonic::Inactive),m_warID(0),m_allyID(0),m_corpID(0),
m_fleetID(0),m_ownerID(1),m_killed(false),m_abandoned(false),m_damageReported(false)
{
    assert(m_system != nullptr);
    assert(m_self.get() != nullptr);

    _log(SE__DEBUG, "Created SE for item %s (%u).", self->name(), self->itemID());
}

SpaceEntity::~SpaceEntity() {
    SafeDelete(m_moveData);
}

void SpaceEntity::Process() {
    // this is no longer used
    if (m_killed) {
        _log(SE__DEBUG, "SE::Process() - %s(%u) is dead but still in system.", m_self->name(), m_self->itemID());
        return;
    }
}

PyTuple* SpaceEntity::MakeDamageState() {
    if (IsWreckSE()) {
        DoDestinyDamageState3 ddds;
            ddds.shield = 0;
            ddds.armor = 0;
            ddds.structure = 1.0;
        return ddds.Encode();
    }
    DoDestinyDamageState ddds;
    MakeDamageState(ddds);
    return ddds.Encode();
}

void SpaceEntity::MakeDamageState(DoDestinyDamageState &into) {
    into.shield = 1;
    into.recharge = 110000;
    into.armor = 1;
    into.structure = 1;
    into.timestamp = GetFileTimeNow();
}

PyDict* SpaceEntity::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for SE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("typeID",       new PyInt(m_self->typeID()));
        slim->SetItemString("ownerID",      new PyInt(m_ownerID));
        slim->SetItemString("itemID",       new PyLong(m_self->itemID()));
    return slim;
}

void SpaceEntity::EncodeStateData(Buffer& into)
{
    using namespace Destiny;

    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = Ball::Mode::RIGID;
        head.radius = m_self->radius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = Ball::Flag::IsGlobal;
    into.Append(head);
    RIGID_Struct main;
        main.formationID = -1;
    into.Append(main);
    _log(SE__DESTINY, "SE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

void SpaceEntity::Killed(Damage& fatal_blow) {
    if (m_targMgr != nullptr) {
        // loop thru list of all modules targeting this entity and let them know it has been killed.
        m_targMgr->Destroyed();
        // remove TargMgr here to avoid redundant calls upon object deletion
        SafeDelete(m_targMgr);
    }
    Delete();
}

void SpaceEntity::Delete() {
    if (m_targMgr != nullptr)
        m_targMgr->Destroyed(); //OnTarget(nullptr, TargetManager::Mode::Clear, TargetManager::Msg::Deleted);
    if (m_system != nullptr)
        m_system->RemoveEntity(this);
    if (!IsContainerSE())
        m_self->Delete();
    // what do we do if it is a Container?  handled in Container.cpp
}

double SpaceEntity::DistanceTo2(const SpaceEntity* other) {
    if (other->m_bubble == nullptr)
        return 1000000.0;

    Vector3d delta =  other->GetPosition() - m_self->position();
    return delta.Length();
}

void SpaceEntity::SendDamageStateChanged() {  //working 24Apr15
     DamageDetails dmgState;
        dmgState.shield = m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double();
        dmgState.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
        dmgState.timestamp = GetFileTimeNow();
        dmgState.armor = (1.0 - (m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double()));
        dmgState.structure = (1.0 - (m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double()));
     OnDamageStateChange dmgChange;
        dmgChange.entityID = m_self->itemID();
        dmgChange.state = dmgState.Encode();
    PyTuple *up = dmgChange.Encode();
    if (m_targMgr != nullptr)
        m_targMgr->QueueUpdate(&up);
    PySafeDecRef(up);
    _log(DAMAGE__MESSAGE, "%s(%u): DamageUpdate - S:%f A:%f H:%f.", \
            GetName(), m_self->itemID(), dmgState.shield, dmgState.armor, dmgState.structure);
}

void SpaceEntity::MakeSlimItemChange() {
    if (m_self->IsDelete())
        return;
    if (m_bubble == nullptr)
        return;
    PyDict* slimPod = MakeSlimItem();
    PyTuple* shipData = new PyTuple(2);
    shipData->SetItem(0, new PyLong(m_self->itemID()));
    shipData->SetItem(1, new PyObject( "foo.SlimItem", slimPod));
    PyTuple* updates = new PyTuple(2);
    updates->SetItem(0, new PyString("OnSlimItemChange"));
    updates->SetItem(1, shipData);
    //consumes updates
    m_bubble->BubblecastUpdate(&updates, "SlimItem Update" );
}

void SpaceEntity::DropLoot(WreckContainerRef wreckRef, uint32 groupID, uint32 ownerID) {
    /*   allan 27Nov14   UD: 31aug25 */
    if (m_system == nullptr)
        return;
    std::vector<LootList> lootList;
    sDataMgr.GetLoot(m_system->GetSecValue(), groupID, lootList);
    if (lootList.empty()) {
        _log(LOOT__INFO, "lootList empty for %s(%u)", m_self->name(), m_self->itemID());
        return;
    }

    uint8 secModX10 = (m_system->GetSecValue() * 10);   //[1, 20]
    uint32 quantity = 0;
    InventoryItemRef iRef(nullptr);
    std::vector<LootList>::iterator itr = lootList.begin();
    while (itr != lootList.end()) {
        if (itr->minDrop == itr->maxDrop) {
            quantity = itr->maxDrop;
        } else {
            quantity = MakeRandomUInt(itr->minDrop, itr->maxDrop);
        }

        if (quantity < 1) {
            continue;
        } else {
            quantity *= secModX10;
        }

        ItemData iLoot(itr->typeID, ownerID, wreckRef->itemID(), flagAutoFit, quantity);
        iRef = sItemFactory.SpawnItem(iLoot);
        wreckRef->AddItem(iRef);

        _log(LOOT__INFO, "added %u  %s(%u) to list for %s(%u)", quantity, iRef->name(), iRef->typeID(), m_self->name(), m_self->itemID());
        ++itr;
    }
}

/** @todo (allan)  this doesnt need to be here */
void SpaceEntity::AwardSecurityStatus(InventoryItemRef iRef, Character* pChar) {
    //New Status = ((10 - Old Status) * Sec Incr) + Old Status
    double oldSec = pChar->GetSecurityRating();

    EvilNumber maxGain(EvilZerof);
    if (iRef->HasAttribute(AttrEntitySecurityMaxGain, maxGain))
        if (oldSec > maxGain.get_double())
            return;
    float killBonus(1.0f);
    if (iRef->HasAttribute(AttrEntitySecurityStatusKillBonus))
        killBonus = iRef->GetAttribute(AttrEntitySecurityStatusKillBonus).get_float();
    double secAward = (((10.0 - oldSec) * killBonus) + oldSec) / 100.0;
    secAward *=  (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::FastTalk, true))));      // 5% increase
    if (killBonus and secAward) {
        secAward *= sConfig.rates.secRate;
        if (is_log_enabled(STANDING__MESSAGE))
            sLog.Magenta("SE::AwardSecurityStatus()"," %s(%u): killBonus: %f.  oldSec: %f.  secAward: %f.",
                     GetName(), iRef->itemID(), killBonus, oldSec, secAward);
        pChar->secStatusChange( secAward );
        std::string msg = "Status Change for killing";
        if (iRef->HasPilot()) {
            msg += iRef->GetPilot()->GetName();
            msg += " in ";
            msg += m_system->GetNameStr();
            sStandingMgr.UpdateStandings(iRef->itemID(), pChar->itemID(), Standings::CombatShipKill, secAward, std::move(msg));
        } else {
            msg += " pirates in ";
            msg += m_system->GetNameStr();
            sStandingMgr.UpdateStandings(corpCONCORD, pChar->itemID(), Standings::LawEnforcement, secAward, msg);
            if (iRef->HasAttribute(AttrEntityFactionLoss)) {
                // decrease standings with faction of this npc kill
                secAward = iRef->GetAttribute(AttrEntityFactionLoss).get_double();
                // TODO:  check for modifiers to this faction loss.
                sStandingMgr.UpdateStandings(iRef->ownerID(), pChar->itemID(), Standings::CombatShipKill, -secAward, std::move(msg));
            }
        }
    }


    /** @todo msg need work for details to appear correctly.  currently working, but could be better. (incomplete, but working)
     * see data in eve/common/script/util/eveFormat.py:300 for details
     *
     *
     * SE::AwardSecurityStatus():  Shadow Serpentis Port Admiral(750000006): killBonus: 0.072000.  oldSec: 0.044933.  secAward: 0.007617.
     * SE::AwardSecurityStatus():               Estamel Tharchon(750000001): killBonus: 0.244141.  oldSec: 0.000000.  secAward: 0.024414.
     *
     */
}

void SpaceEntity::Abandon() {
    m_abandoned = true;

    m_warID = 0;
    m_allyID = 0;
    m_corpID = 0;
    m_fleetID = 0;
    m_ownerID = 1;
    m_self->ChangeOwner(1); // update this to use system owner?    not sure.  logs show this as "1" for all non-player items
    /** @todo  should this have a slimupdate or bubblecast or something?  */
}

MoveData* SpaceEntity::CreateMoveData() {
    if (m_moveData == nullptr) {
        m_moveData = new MoveData(this);
        m_moveData->Init();
    }
    return m_moveData;
}


/* Static / Non-Mobile / Non-Destructable / Celestial Objects - Suns, Planets, Moons, Belts, Gates, Stations */
StaticSpaceEntity::StaticSpaceEntity(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: SpaceEntity(self, services, system)
{
    // nothing to do here
}

bool StaticSpaceEntity::LoadExtras() {
    return true;
}

PyDict* StaticSpaceEntity::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for SSE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",       new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",       new PyInt(m_self->typeID()));
        slim->SetItemString("name",         new PyString(m_self->itemName()));
        slim->SetItemString("nameID",       PyStatic.NewNone());
        slim->SetItemString("ownerID",      PyStatic.NewOne());
    return slim;
}

void StaticSpaceEntity::EncodeStateData(Buffer& into) {
    using namespace Destiny;
    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = Ball::Mode::RIGID;
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.radius = m_self->radius();
        head.flags = Ball::Flag::IsGlobal;
    into.Append(head);
    RIGID_Struct main;
        main.formationID = -1;
    into.Append(main);
    _log(SE__DESTINY, "SSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X, radius:%.1f", GetName(), head.entityID, head.mode, head.flags, head.radius);
}

BeltSE::BeltSE(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: StaticSpaceEntity(self, services, system),
m_beltMgr(nullptr)
{
}

bool BeltSE::LoadExtras() {
    if (!StaticSpaceEntity::LoadExtras())
        return false;

    if (m_bubble == nullptr)
        sBubbleMgr.Add(this);

    m_bubble->SetBelt(m_self);
    _log(BUBBLE__DEBUG, "BeltSE::LoadExtras() - IsBelt set to true for bubble %u.", m_bubble->GetID() );
    return true;
}

StargateSE::StargateSE(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: StaticSpaceEntity(self, services, system),
m_sbuSE(nullptr),
m_jumps(nullptr)
{
}

bool StargateSE::LoadExtras() {
    if (!StaticSpaceEntity::LoadExtras())
        return false;

    if (m_bubble == nullptr)
        sBubbleMgr.Add(this);

    m_bubble->SetGate(this);
    _log(BUBBLE__DEBUG, "StargateSE::LoadExtras() - IsGate set to true for bubble %u.", m_bubble->GetID() );
    m_jumps = SystemDB::ListJumps(m_self->itemID());
    if (m_jumps != nullptr)
        return true;

    return false;
}

PyDict* StargateSE::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for StargateSE %s(%u)", GetName(), m_self->itemID());
    /** @todo  finish gate rotation data
    PyTuple* rotation = new PyTuple(3);
        rotation->SetItem(0, new PyFloat(0));
        rotation->SetItem(1, new PyFloat(0));
        rotation->SetItem(2, new PyFloat(0));*/
    PyDict *slim = new PyDict();
        //slim->SetItemString("dunRotation", rotation);
        slim->SetItemString("typeID",       new PyInt(m_self->typeID()));
        /** @todo (allan) make function to lookup controlling faction id for this */
        //  NOTE:  maybe not...logs show this is "1" for all items.
        slim->SetItemString("ownerID",      PyStatic.NewOne());
        slim->SetItemString("itemID",       new PyLong(m_self->itemID()));
        slim->SetItemString("name",         new PyString(m_self->itemName()));
        slim->SetItemString("nameID",       PyStatic.NewNone());
    if (m_jumps != nullptr)
        slim->SetItemString("jumps", m_jumps->Clone());
    return slim;
}


/* FSE - Non-Static, Non-Mobile, Non-Destructible
 * - ForceFields, CynoFields
 * - no TargetMgr
 */
FieldSpaceEntity::FieldSpaceEntity(InventoryItemRef self, PyServiceMgr& services, SystemManager* system)
: SpaceEntity(self, services, system)
{

}

void FieldSpaceEntity::EncodeStateData(Buffer& into) {
    using namespace Destiny;
    BallHeader head = BallHeader();
    head.entityID = m_self->itemID();
    head.mode = (m_harmonic > EVEPOS::Harmonic::Offline ? Ball::Mode::FIELD : Ball::Mode::STOP);
    head.radius = m_self->radius();
    head.posX = x();
    head.posY = y();
    head.posZ = z();
    head.flags = 0 /*(m_harmonic > EVEPOS::Harmonic::Offline ? Ball::Flag::IsMassive : 0)*/; // leave this as 0 to disable client-side bump checks for now
    into.Append(head);
    MassSector mass = MassSector();
    mass.mass = 10000000000;    // as seen in packets
    mass.cloak = 0;
    mass.harmonic = m_harmonic;
    mass.corporationID = m_corpID;
    mass.allianceID = (IsAllianceID(m_allyID) ? m_allyID : -1);
    into.Append(mass);
    if (head.mode == Ball::Mode::FIELD) {
        FIELD_Struct main;
        main.formationID = -1;
        into.Append(main);
    } else if (head.mode == Ball::Mode::STOP) {
        // TODO: is this accurate?
        STOP_Struct main;
        main.formationID = -1;
        into.Append(main);
    }

    _log(SE__DESTINY, "FSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);

}

PyDict* FieldSpaceEntity::MakeSlimItem() {
    return SpaceEntity::MakeSlimItem();
}


FieldSE::FieldSE(InventoryItemRef self, PyServiceMgr &services, SystemManager *system, const FactionData& data)
: FieldSpaceEntity(self, services, system)
{
    m_warID = data.factionID;
    m_allyID = data.allianceID;
    m_corpID = data.corporationID;
    m_ownerID = data.ownerID;
}

void FieldSE::EncodeStateData(Buffer& into)
{
    using namespace Destiny;
    BallHeader head = BallHeader();
    head.entityID = m_self->itemID();
    head.mode = (m_harmonic > EVEPOS::Harmonic::Offline ? Ball::Mode::FIELD : Ball::Mode::STOP);
    head.radius = m_self->radius();
    head.posX = x();
    head.posY = y();
    head.posZ = z();
    head.flags = 0 /*(m_harmonic > EVEPOS::Harmonic::Offline ? Ball::Flag::IsMassive : 0)*/; // leave this as 0 to disable client-side bump checks for now
    into.Append(head);
    MassSector mass = MassSector();
    mass.mass = 10000000000;    // as seen in packets
    mass.cloak = 0;
    mass.harmonic = m_harmonic;
    mass.corporationID = m_corpID;
    mass.allianceID = (IsAllianceID(m_allyID) ? m_allyID : -1);
    into.Append(mass);
    if (head.mode == Ball::Mode::FIELD) {
        FIELD_Struct main;
        main.formationID = -1;
        into.Append(main);
    } else if (head.mode == Ball::Mode::STOP) {
        // TODO: is this accurate?
        STOP_Struct main;
        main.formationID = -1;
        into.Append(main);
    }

    _log(SE__DESTINY, "FSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

PyDict *FieldSE::MakeSlimItem()
{
    return SpaceEntity::MakeSlimItem();
}

CynoSE::CynoSE(InventoryItemRef self, PyServiceMgr &services, SystemManager *system, const FactionData& data)
: FieldSpaceEntity(self, services, system)
{
    m_warID = data.factionID;
    m_allyID = data.allianceID;
    m_corpID = data.corporationID;
    m_ownerID = data.ownerID;
}

DungeonEditSE::DungeonEditSE(InventoryItemRef self, PyServiceMgr& services, SystemManager* system, Dungeon::RoomObject data)
: FieldSpaceEntity(self, services, system),
m_data(data)
{
}

PyDict* DungeonEditSE::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for DungeonEditSE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
    slim->SetItemString("itemID", new PyLong(m_self->itemID()));
    slim->SetItemString("typeID", new PyInt(m_self->typeID()));
    slim->SetItemString("groupID", new PyInt(m_self->groupID()));
    slim->SetItemString("dunObjectID", new PyInt(m_self->itemID()));
    slim->SetItemString("dunRadius", new PyFloat(m_data.radius));
    slim->SetItemString("dunRoomID", new PyInt(m_data.roomID));
    slim->SetItemString("dunX", new PyFloat(m_data.x));
    slim->SetItemString("dunY", new PyFloat(m_data.y));
    slim->SetItemString("dunZ", new PyFloat(m_data.z));

    return slim;
}


/* Non-Static / Non-Mobile / Non-Destructable / Celestial Objects - Containers, DeadSpace, ScanProbes */
ItemSpaceEntity::ItemSpaceEntity(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: SpaceEntity(self, services, system),
m_keyType(0)
{
}

PyDict* ItemSpaceEntity::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for ISE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",       new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",       new PyInt(m_self->typeID()));
        slim->SetItemString("ownerID",      new PyInt(m_ownerID));
        if (m_self->groupID() == EVEDB::invGroups::Warp_Gate) {
            // this is incomplete........
            slim->SetItemString("dunSkillLevel", PyStatic.NewNone());   //?
            slim->SetItemString("dunSkillTypeID", PyStatic.NewNone());   //?
            slim->SetItemString("dunObjectID", new PyInt(160449));  //?   902139
            slim->SetItemString("dunToGateID", new PyInt(160484));  //?   902140
            slim->SetItemString("dunCloaked", new PyBool(0));   //?
            slim->SetItemString("dunScenarioID", new PyInt(23));    //?  3347
            slim->SetItemString("dunSpawnID", new PyInt(1572));  //?
            slim->SetItemString("dunAmount", new PyFloat(0.0));  //?
            PyList* classList = new PyList();
                classList->AddItem( new PyInt(324));
                classList->AddItem( new PyInt(420));
                classList->AddItem( new PyInt(541));
                classList->AddItem( new PyInt(834));
                classList->AddItem( new PyInt(25));
                classList->AddItem( new PyInt(830));
            slim->SetItemString("dunShipClasses", classList);   //?
            PyList* dirList = new PyList();
                dirList->AddItem(new PyInt(5));     //234
                dirList->AddItem(new PyInt(-1));
                dirList->AddItem(PyStatic.NewZero());
            slim->SetItemString("dunDirection", dirList);
            slim->SetItemString("dunKeyLock", PyStatic.NewNone());   //?
            slim->SetItemString("dunWipeNPC", new PyBool(0));   //?
            slim->SetItemString("dunKeyQuantity", PyStatic.NewOne());   //?
            slim->SetItemString("dunKeyTypeID", new PyInt(m_keyType));   //Training Complex Passkey   group Acceleration_Gate_Keys
            slim->SetItemString("dunOpenUntil", new PyLong(GetFileTimeNow()+EvE::Time::Hour));   //?
            slim->SetItemString("dunRoomName", new PyString("Lobby"));   //?
            slim->SetItemString("dunMusicUrl", new PyString("res:/Sound/Music/Ambient031combat.ogg"));
        }
    /** @todo  finish rotation data
    Large_Collidable_Structure
    Large_Collidable_Ship
    Large_Collidable_Object
    PyTuple* rotation = new PyTuple(3);
        rotation->SetItem(0, new PyFloat(0));
        rotation->SetItem(1, new PyFloat(0));
        rotation->SetItem(2, new PyFloat(0));
    slim->SetItemString("dunRotation", rotation);
    */
    return slim;
}

void ItemSpaceEntity::EncodeStateData(Buffer& into)
{
    using namespace Destiny;
    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = Ball::Mode::RIGID;
        head.radius = m_self->radius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = 0;
    into.Append(head);
    RIGID_Struct main;
        main.formationID = -1;
    into.Append(main);

    _log(SE__DESTINY, "ISE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

void ItemSpaceEntity::MakeDamageState(DoDestinyDamageState &into) {
    if (m_self->groupID() == EVEDB::invGroups::Force_Field) {
        SpaceEntity::MakeDamageState(into);
    } else {
        into.shield = (m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double());
        into.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
        into.timestamp = GetFileTimeNow();
        into.armor = 1.0 - (m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double());
        into.structure = 1.0 - (m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double());
    }
}


/* Non-Static / Non-Mobile / Destructible / Celestial Objects - POS Structures, Outposts, Deployables, empty Ships, Asteroids */
ObjectSpaceEntity::ObjectSpaceEntity(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: SpaceEntity(self, services, system),
m_invul(false)
{
    m_targMgr = new TargetManager(this);

    assert(m_targMgr != nullptr);
}

ObjectSpaceEntity::~ObjectSpaceEntity()
{
    if (m_targMgr != nullptr)
        if (!sConsole.IsShutdown()) {
            m_targMgr->ClearModules();
            m_targMgr->ClearAllTargets(false);
            //m_targMgr->OnTarget(nullptr, TargetManager::Mode::Clear, TargetManager::Msg::Destroyed);
        }

    SafeDelete(m_targMgr);
}

void ObjectSpaceEntity::EncodeStateData(Buffer& into)
{
    using namespace Destiny;
    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = Ball::Mode::RIGID;
        head.radius = m_self->radius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = Ball::Flag::IsMassive;
    into.Append(head);
    RIGID_Struct main;
        main.formationID = -1;
    into.Append(main);

    _log(SE__DESTINY, "OSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

PyDict* ObjectSpaceEntity::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for OSE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",           new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",           new PyInt(GetTypeID()));
        slim->SetItemString("ownerID",          new PyInt(m_ownerID));
        slim->SetItemString("categoryID",       new PyInt(m_self->categoryID()));
        slim->SetItemString("groupID",          new PyInt(m_self->groupID()));
        slim->SetItemString("name",             new PyString(m_self->itemName()));
        slim->SetItemString("corpID",           IsCorpID(m_corpID) ? new PyInt(m_corpID) : PyStatic.NewNone());
        slim->SetItemString("allianceID",       IsAllianceID(m_allyID) ? new PyInt(m_allyID) : PyStatic.NewNone());
        slim->SetItemString("warFactionID",     IsFactionID(m_warID) ? new PyInt(m_warID) : PyStatic.NewNone());
    return slim;
}

void ObjectSpaceEntity::MakeDamageState(DoDestinyDamageState &into) {
    into.shield = (m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double());
    into.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
    into.timestamp = GetFileTimeNow();
    into.armor = 1.0 - (m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double());
    into.structure = 1.0 - (m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double());
}

void ObjectSpaceEntity::UpdateDamage()
{
    SpaceEntity::UpdateDamage();
     DamageDetails dmgState;
        dmgState.shield = m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double();
        dmgState.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
        dmgState.timestamp = GetFileTimeNow();
        dmgState.armor = 1.0 - m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double();
        dmgState.structure = 1.0 - m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double();
     OnDamageStateChange dmgChange;
        dmgChange.entityID = m_self->itemID();
        dmgChange.state = dmgState.Encode();
    PyTuple *up = dmgChange.Encode();
    //source->QueueDestinyUpdate(&up);
    PyDecRef(up);
}

void ObjectSpaceEntity::Killed(Damage &fatal_blow)
{
    // do we need to make wreck items here?
    // do these structures have loot?  probably so eventually

    /** @todo  test and complete this to null current customs office for this planet ... */
    if (IsCOSE()) {
        if (GetCOSE()->GetPlanetID() > 0) {
            SpaceEntity* pSE = m_system->GetSE(GetCOSE()->GetPlanetID());
            pSE->GetPlanetSE()->SetCustomsOffice(nullptr);
        }
    }
}

DeployableSE::DeployableSE(InventoryItemRef self, PyServiceMgr &services, SystemManager *system, const FactionData& data)
: ObjectSpaceEntity(self, services, system)
{
    m_warID = data.factionID;
    m_allyID = data.allianceID;
    m_corpID = data.corporationID;
    m_ownerID = data.ownerID;
}


/* Non-Static / Mobile / Destructible / Celestial Objects - PC's, NPC's, Drones, Ships, Missiles, Wrecks  */
DynamicSpaceEntity::DynamicSpaceEntity(InventoryItemRef self, PyServiceMgr &services, SystemManager* system)
: SpaceEntity(self, services, system),
m_invul(false),
m_frozen(false)
{
    m_targMgr = new TargetManager(this);
    assert(m_targMgr != nullptr);
}

DynamicSpaceEntity::~DynamicSpaceEntity()
{
    if (m_targMgr != nullptr)
        if (!sConsole.IsShutdown()) {
            m_targMgr->ClearModules();
            m_targMgr->ClearAllTargets(false);
            //m_targMgr->OnTarget(nullptr, TargetManager::Mode::Clear, TargetManager::Msg::Destroyed);
        }

    SafeDelete(m_targMgr);
}

PyDict *DynamicSpaceEntity::MakeSlimItem() {
    if (IsNPCSE())
        return SpaceEntity::MakeSlimItem();

    _log(SE__SLIMITEM, "MakeSlimItem for DSE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",           new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",           new PyInt(m_self->typeID()));
        slim->SetItemString("ownerID",          new PyInt(m_ownerID));
        //slim->SetItemString("categoryID",       new PyInt(m_self->categoryID()));
        //slim->SetItemString("groupID",          new PyInt(m_self->groupID()));
        slim->SetItemString("name",             new PyString(m_self->itemName()));
        slim->SetItemString("corpID",           IsCorpID(m_corpID) ? new PyInt(m_corpID) : PyStatic.NewNone());
        slim->SetItemString("allianceID",       IsAllianceID(m_allyID) ? new PyInt(m_allyID) : PyStatic.NewNone());
        slim->SetItemString("warFactionID",     IsFactionID(m_warID) ? new PyInt(m_warID) : PyStatic.NewNone());
    return (slim);
}

void DynamicSpaceEntity::EncodeStateData(Buffer& into)
{
    MoveData* mData = GetMoveData();
    if (mData == nullptr)
        mData = CreateMoveData();
    using namespace Destiny;
    uint8 mode = mData->GetBallMode();  //Ball::Mode::STOP;
    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = mode;
        head.radius = m_self->radius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = Ball::Flag::IsFree;
    into.Append(head);
    MassSector mass = MassSector();
        mass.mass = m_self->type().mass();
        mass.cloak = 0;
        mass.harmonic = m_harmonic;
        mass.corporationID = m_corpID;
        mass.allianceID = (IsAllianceID(m_allyID) ? m_allyID : -1);
    into.Append(mass);
    Vector3d& velocity = mData->GetVelocity();
    DataSector data = DataSector();
        data.velX = velocity.x;
        data.velY = velocity.y;
        data.velZ = velocity.z;
        data.maxSpeed = mData->GetMaxSpeed();
        data.inertia = m_self->GetAttribute(AttrInertiaMod).get_float();
        data.speedfraction = mData->GetASF();
    into.Append(data);
    switch (mode) {
        case Ball::Mode::FOLLOW: {
            FOLLOW_Struct follow;
                follow.formationID = -1;
                follow.followID = mData->GetTargetSE()->GetID();
                follow.followRange = mData->GetDesiredDistance();
            into.Append(follow);
        }  break;
        case Ball::Mode::TROLL: {
            // preliminary implementation:
            TROLL_Struct troll;
                troll.formationID = -1;
                troll.delay = sConfig.rates.DestinyTrollTime;
            into.Append(troll);
        } break;
        default: {
            STOP_Struct main;
                main.formationID = -1;
            into.Append(main);
        } break;
    }
    _log(SE__DESTINY, "DSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

void DynamicSpaceEntity::MakeDamageState(DoDestinyDamageState &into) {
    into.shield = (m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double());
    into.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
    into.timestamp = GetFileTimeNow();
    into.armor = 1.0 - (m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double());
    into.structure = 1.0 - (m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double());
}

void DynamicSpaceEntity::UpdateDamage()
{
    /** @todo (Allan) needs more work */
    SpaceEntity::UpdateDamage();
     DamageDetails dmgState;
        dmgState.shield = m_self->GetAttribute(AttrShieldCharge).get_double() / m_self->GetAttribute(AttrShieldCapacity).get_double();
        dmgState.recharge = m_self->GetAttribute(AttrShieldRechargeRate).get_double();
        dmgState.timestamp = GetFileTimeNow();
        dmgState.armor = 1.0 - m_self->GetAttribute(AttrArmorDamage).get_double() / m_self->GetAttribute(AttrArmorHP).get_double();
        dmgState.structure = 1.0 - m_self->GetAttribute(AttrDamage).get_double() / m_self->GetAttribute(AttrHP).get_double();
     OnDamageStateChange dmgChange;
        dmgChange.entityID = m_self->itemID();
        dmgChange.state = dmgState.Encode();
    PyTuple *up = dmgChange.Encode();
    //source->QueueDestinyUpdate(&up);
    m_bubble->BubblecastUpdate(&up, "SE Damage Update");
    PyDecRef(up);
}

void DynamicSpaceEntity::AwardBounty(Client* pClient)
{
    // this will use a map{charID/BountyData} in system manager for using a bounty timer.
    double bounty = m_self->GetAttribute(AttrEntityKillBounty).get_double();
    bounty *= sConfig.rates.npcBountyMultiply;
    if (bounty < 1)
        return;

    // add data to StatisticMgr  we are not including skill bonuses here, only base payouts
    sStatMgr.Add(Stat::npcBounties, bounty);

    if (IsNPCSE()) {
        // DEDConnections adds 1k5 isk bonus per skillLvl
        bounty += (1500 * pClient->GetChar()->GetSkillLevel(EvESkill::DEDConnections));
    }

    std::string reason = "Bounty for killing ";
    reason += m_self->itemName();
    reason += " in ";
    reason += m_system->GetNameStr();

    BountyData data = BountyData();
    data.fromID = m_self->itemID();
    data.toID = pClient->GetCharacterID();
    data.refTypeID = Journal::EntryType::BountyPrize;
    data.fromKey = Account::KeyType::Cash;
    data.toKey = Account::KeyType::Cash;
    data.reason = reason;

    // handle distribution to fleets
    if (pClient->InFleet()) {
        // get fleet members onGrid and distrubute bounty
        std::vector< uint32 > members;
        sFltSvc.GetFleetMembersOnGrid(pClient, members);
        // split bounty between members
        bounty /= members.size();
        // send bounty to members
        if (sConfig.server.BountyPayoutDelayed and sConfig.server.FleetShareDelayed) {
            for (auto &cur :members)
                m_system->AddBounty(cur, data);
        } else {
            reason += " (FleetShare ";
            reason += " by ";
            reason += pClient->GetName();
            reason += ")";
            data.reason = reason;
            for (auto &cur :members)
                AccountService::TransferFunds(corpCONCORD, cur, bounty, reason.c_str(), Journal::EntryType::BountyPrize, -GetTypeID());
        }
    } else {
        data.amount = bounty;
        if (sConfig.server.BountyPayoutDelayed) {
            m_system->AddBounty(pClient->GetCharacterID(), data);
        } else {
            AccountService::TransferFunds(corpCONCORD, pClient->GetCharacterID(), bounty, reason.c_str(), Journal::EntryType::BountyPrize, -GetTypeID());
        }
    }
}
