/*
    ------------------------------------------------------------------------------------
    LICENSE:
    ------------------------------------------------------------------------------------
    This file is part of EVEmu: EVE Online Server Emulator
    Copyright 2006 - 2016 The EVEmu Team
    Copyright 2016 - 2026 Alasiya-EvE by Allan
    For the latest implementation status visit http://eve.alasiya.net/?p=op_status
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
    Author:     Zhur
    Rewrite:    Allan
    Updates:    James
*/

#include "../eve-server.h"

#include "BallPark.h"
#include "Client.h"
#include "EVEServerConfig.h"
#include "StatisticMgr.h"
#include "account/AccountService.h"
#include "chat/LSCService.h"
#include "exploration/Probes.h"
#include "map/MapData.h"
#include "map/MapDB.h"
#include "npc/Civilian.h"
#include "npc/Drone.h"
#include "npc/NPC.h"
#include "npc/Sentry.h"
#include "packets/Destiny.h"
#include "packets/Missile.h"
#include "planet/Planet.h"
#include "planet/Moon.h"
#include "planet/CustomsOffice.h"
#include "pos/Array.h"
#include "pos/Battery.h"
#include "pos/Module.h"
#include "pos/Structure.h"
#include "pos/Tower.h"
#include "pos/sovStructures/TCU.h"
#include "pos/sovStructures/SBU.h"
#include "pos/sovStructures/IHub.h"
#include "pos/Weapon.h"
#include "ship/Missile.h"
#include "ship/Ship.h"
#include "station/Station.h"
#include "system/Asteroid.h"
#include "system/Container.h"
#include "system/SolarSystem.h"
#include "system/SystemBubble.h"
#include "system/SystemManager.h"
#include "system/cosmicMgrs/AnomalyMgr.h"
#include "system/cosmicMgrs/BeltMgr.h"
#include "system/cosmicMgrs/CivilianMgr.h"
#include "system/cosmicMgrs/DungeonMgr.h"
#include "system/cosmicMgrs/SpawnMgr.h"


SystemManager::SystemManager(uint32 systemID, PyServiceMgr &svc)
:m_services(svc),
m_bountyTimer(0),
m_minutetimer(0, true),
m_anomMgr(new AnomalyMgr(this, svc)),
m_beltMgr(new BeltMgr(this, svc)),
m_dungMgr(new DungeonMgr(this, svc)),
m_spawnMgr(new SpawnMgr(this, svc)),
m_loaded(false),
m_entityChanged(false),
m_docked(0),
m_players(0),
m_beltCount(0),
m_gateCount(0),
m_activityTime(0),
m_activeRatSpawns(0),
m_activeGateSpawns(0),
m_activeRoidSpawns(0),
m_secValue(1.1f),
m_ticStamp(0),
m_minutes(0),
m_civDensity(0),
m_civSpawnTic(0),
// zero-init our data containers
m_data(SystemData()),
m_killData(SystemKillData())
{
    sDataMgr.GetSystemData(systemID, m_data);   // system data is now an internal memory (cached) object.
    m_secValue -= m_data.security;  // range is 0.1 for 1.0 system to 2.0 for -0.9 system

    _log(COMMON__MESSAGE, "Created SystemManager %p for System %s(%u)", this, m_data.name.c_str(), m_data.systemID);
}

SystemManager::~SystemManager() {
    if (m_players or !m_clients.empty()) {
        _log(COMMON__ERROR, "D'tor called for System %u with %u players and/or %zu clients in mmaps", m_data.systemID, m_players, m_clients.size());
        for (auto &cur : m_clients)
            sEntityMgr.Remove(cur.second);
    }

    if (m_loaded)
        UnloadSystem();

    SafeDelete(m_dungMgr);
    SafeDelete(m_anomMgr);
    SafeDelete(m_beltMgr);
    SafeDelete(m_spawnMgr);

    for (auto &cur : m_civilians)
        SafeDelete(cur);
    m_civilians.clear();
}

bool SystemManager::BootSystem() {
    // dont fuck with this order...
    m_solarSystemRef = sItemFactory.GetSolarSystemRef(m_data.systemID);
    assert(m_solarSystemRef.get() != nullptr);

    if (!LoadSystemStatics()) {
        _log(SERVICE__ERROR, "Unable to load System Statics during boot of system %u.", m_data.systemID);
        return false;
    }

    if (!LoadCosmicMgrs()) {
        _log(SERVICE__ERROR, "Unable to load Cosmic Managers during boot of system %u.", m_data.systemID);
        return false;
    }

    if (!LoadSystemDynamics()) {
        _log(SERVICE__ERROR, "Unable to load System Dynamics during boot of system %u.", m_data.systemID);
        return false;
    }

    if (!LoadPlayerDynamics()) {
        _log(SERVICE__ERROR, "Unable to load Player Dynamics during boot of system %u.", m_data.systemID);
        return false;
    }

    if (sConfig.server.BountyPayoutDelayed)
        m_bountyTimer.Start(sConfig.server.BountyPayoutTimer * EvE::Timer::Minute);

    //create our chat channels
    m_services.lsc_service->CreateSystemChannel(m_data.regionID);
    m_services.lsc_service->CreateSystemChannel(m_data.constellationID);
    m_services.lsc_service->CreateSystemChannel(m_data.systemID);

    // inform MarketBot of loaded system and its stations
    //sMktBotMgr.AddSystem();

    // set system active for system status page
    MapDB::SetSystemActive(m_data.systemID, true);

    // load dynamic map data
    MapDB::LoadDynamicData(m_data.systemID, m_killData);

    // Scale True Security to ensure low-sec/null-sec don't wipe out numbers completely
    // High-Sec (1.0) -> Multiplier 1.0
    // Low-Sec (0.1)  -> Multiplier 0.55
    // Null-Sec (-1.0)-> Multiplier 0.0 (or forced minimum if you want smugglers!)
    if (sConfig.cosmic.CiviliansEnabled) {
        float secMultiplier = (m_data.security + 1.0f) / 2.0f;
        if (secMultiplier < 0.1f)
            secMultiplier = 0.0f; // Silence traffic in deep Null

        m_civDensity = static_cast<uint8>(secMultiplier *
                            (sConfig.cosmic.minCivConvoys +
                            (MakeRandomUInt(sConfig.cosmic.minCivConvoys, sConfig.cosmic.maxCivConvoys))));
    }

    //start minute timer
    m_minutetimer.Start(60000);

    return (m_loaded = true);
}

bool SystemManager::LoadCosmicMgrs()
{
    if (m_beltCount)
        m_beltMgr->Init(m_data.regionID);  //nothing to check for in this init.

    if (!m_spawnMgr->Init()) {
        _log(SERVICE__ERROR, "Unable to load Spawn Manager during boot of system %u.", m_data.systemID);
        return false;
    }

    if (!m_dungMgr->Init(m_anomMgr, m_spawnMgr)) {
        _log(SERVICE__ERROR, "Unable to load Dungeon Manager during boot of system %u.", m_data.systemID);
        return false;
    }

    if (!m_anomMgr->Init(m_beltMgr, m_dungMgr, m_spawnMgr)) {
        _log(SERVICE__ERROR, "Unable to load Anomaly Manager during boot of system %u.", m_data.systemID);
        return false;
    }

    return true;
}

//called on 1Hz tic from EntityMgr.
bool SystemManager::ProcessTic() {
    const double profileStartTime = (sConfig.debug.UseProfiling ? GetProfileTime() : 0.0);

    if (!m_deleteLater.empty()) {
        for (auto &cur : m_deleteLater)
            SafeDelete(cur.second);
        m_deleteLater.clear();
    }

    if (!m_npcWarpInMap.empty()) {
        for (auto itr = m_npcWarpInMap.begin(); itr != m_npcWarpInMap.end(); ) {
            if (itr->first > m_ticStamp)
                break; // sorted by tic—nothing else is due yet

            NPC* pNPC = itr->second;
            itr = m_npcWarpInMap.erase(itr);
            if (pNPC != nullptr)
                pNPC->EntityWarpIn();
        }
    }

    std::map<uint32, SpaceEntity*>::iterator itr = m_ticEntities.begin(), end = m_ticEntities.end();
    while (itr != end) {
        const uint32 curID = itr->first;
        /* main process call. */
        BallPark::Process(itr->second, m_ticStamp);
        /* object process call for ai and/or modules */
        itr->second->Process();

    /* the idea here is entities map NEVER has invalid items in it, but our iterator may become invalid
     *   when SE->Process() returns because it will add/remove from the map as needed for
     *   new objects, destroyed objects, moved objects, etc.
     * when map changes, reset itr & end for new map layout then continue (much faster than old way of iteration)
     */
        if (m_entityChanged) {
            m_entityChanged = false;
            // Jumps cleanly to the first itemID strictly greater than curID
            itr = m_ticEntities.upper_bound(curID);
            end = m_ticEntities.end();
            continue;
        }

        // move on to next one.
        ++itr;
    }

    // check bounty timer
    if (m_bountyTimer.Check(sConfig.server.BountyPayoutDelayed))
        PayBounties();

    /* the following are coded for single-tic calls */
    m_anomMgr->Process();
    if (m_beltCount)
        m_beltMgr->Process();
    m_dungMgr->Process();
    m_spawnMgr->Process();

    // process planets for PI
    if (m_minutetimer.Check()) {
        ++m_minutes;  // not used at this time
        for (auto &cur : m_planetMap)
            cur.second->Process();

        //on (x)m tic (config or system)
        if (m_players and m_civDensity) {
            // create spawns to density limits
            if (m_civilians.size() < m_civDensity)
                SpawnCivilian();
        }
    }

    // increment out tic count
    ++m_ticStamp;

    if (sConfig.debug.UseProfiling)
        sProfiler.AddTime(Profile::Type::system, GetProfileTime() - profileStartTime);

    return SystemActivity();
}

bool SystemManager::SystemActivity() {
    if (!sConfig.world.gridUnload)
        return true;
    if (m_activityTime == 0)
        return true;
    if ((sEntityMgr.GetStamp() - m_activityTime) > sConfig.world.gridUnloadTime)
        return false;

    return true;
}

// called from EntityMgr::Process() and EntityMgr::Close()
void SystemManager::UnloadSystem() {
    if (!m_loaded)
        return;

    sLog.Magenta("    SystemManager", "UnloadSystem() called for %s(%u).", m_data.name.c_str(), m_data.systemID);

    // system is being unloaded.  pay bounties now
    PayBounties();

    // set system inactive for system status page
    MapDB::SetSystemActive(m_data.systemID, false);

    /** @todo finish this for lsc */
    m_services.lsc_service->SystemUnload(m_data.systemID, m_data.constellationID, m_data.regionID);

    // remove dungeon shit for this system
    //  are we saving it for later or is it make-on-boot?
    ManagerDB::ClearDungeons(m_data.systemID);

    // unload belts, which saves and removes roids from system
    m_beltMgr->ClearAll();
    // close anomaly mgr, which saves and removes sigs from system
    m_anomMgr->Close();

    // this still needs some work... seems ok to me.  26Dec18
    sBubbleMgr.ClearSystemBubbles(m_data.systemID);

    // inform MarketBot of system unloading to remove system stations from proc loop.
    //sMktBotMgr.RemoveSystem();

    // remove all loaded entities
    std::map<uint32, SpaceEntity*>::iterator itr = m_entities.begin();
    SpaceEntity* pSE = nullptr;
    while (itr != m_entities.end()) {
        if ((itr->first == 0) or (itr->second == nullptr)) {
            // this will catch entities we deleted earlier (roids, dungeons, etc)
            itr = m_entities.erase(itr);
            continue;
        }
        pSE = itr->second;

        if (pSE->TargetMgr() != nullptr)
            pSE->TargetMgr()->Unload();

        if (pSE->IsStaticEntity() or pSE->isGlobal()) {
            if (pSE->IsStationSE()) {
                // tell all client this station is being unloaded  (elusive segfault fix)
                std::vector<Client*> cVec;
                sEntityMgr.GetClients(cVec);
                for (auto &cur : cVec)
                    cur->SetHangarLoaded(pSE->GetID(), false);

                pSE->GetStationSE()->UnloadStation();
                sEntityMgr.RemoveStation(itr->first);
            }
            m_staticEntities.erase(itr->first);
        } else if (pSE->IsShipSE()) {
            pSE->GetShipSE()->GetShipItemRef()->LogOut();
        } else if (pSE->IsNPCSE()) {
            sEntityMgr.RemoveNPC();    // this is for loaded npc count.
            m_npcs.erase(pSE->GetID());
            pSE->GetSelf()->Delete();
        } else if (pSE->IsProbeSE()) {
            sEntityMgr.RemoveProbe(itr->first);
        }

        sItemFactory.RemoveItem(itr->first);
        m_ticEntities.erase(itr->first);
        itr = m_entities.erase(itr);
        sBubbleMgr.Remove(pSE);
        SafeDelete(pSE);
    }

    for (auto &cur : m_deleteLater)
        SafeDelete(cur.second);

    for (auto& cur : m_npcWarpInMap)
        SafeDelete(cur.second);

    // save items, then remove from system inventory, item factory and decrement item count
    m_solarSystemRef->GetMyInventory()->Unload();
    _log(PHYSICS__MESSAGE, "SystemManager::UnloadSystem() - map count after unload: %zu npcs, %zu entities, %zu statics.", \
                m_npcs.size(), m_entities.size(), m_staticEntities.size());

    // at this point, these lists should be clear
    m_npcs.clear();
    m_clients.clear();
    m_entities.clear();
    m_deleteLater.clear();
    m_ticEntities.clear();
    m_npcWarpInMap.clear();
    m_staticEntities.clear();

    // remove solar system item from ItemFactory
    sItemFactory.RemoveItem(m_data.systemID);
    m_loaded = false;
}

void SystemManager::ClearStressWarps() {
    for (auto itr = m_npcWarpInMap.begin(); itr != m_npcWarpInMap.end(); ) {
        NPC* pNPC = itr->second;
        if ((pNPC != nullptr) && (pNPC->GetSpawnMgr() == nullptr)) {
            // add to system to complete data creation before deletion
            AddNPC(pNPC);
            itr = m_npcWarpInMap.erase(itr);
            // SafeDelete(pNPC) happens in StressTestMgr::Clear() loop, or delete here if not yet in fleet.entities
        } else {
            ++itr;
        }
    }
}
bool SystemManager::LoadSystemStatics() {
    std::vector<DBSpaceEntity> entities;

    if (!SystemDB::LoadSystemStaticEntities(m_data.systemID, entities)) {
        sLog.Error( "SystemManager::LoadSystemStatics()", "Unable to load celestial entities during boot of %s(%u).", m_data.name.c_str(), m_data.systemID);
        return false;
    }

    SpaceEntity* pSE = nullptr;
    for (auto &cur : entities) {
        switch (cur.groupID) {
            case EVEDB::invGroups::Station: {
                /** @todo (Allan) outposts are group::station - may need to hack this */
                /*  types 12242 - 22298 in group 15 are outposts */
                /*  types 29323 - 29390 in group 15 are wrecked stations */
                StationItemRef itemRef = sItemFactory.GetStationRef(cur.itemID);
                StationSE *pSSE = new StationSE(itemRef, *(GetServiceMgr()), this);
                sEntityMgr.AddStation(cur.itemID, itemRef);
                pSE = pSSE;
            } break;
            case EVEDB::invGroups::Asteroid_Belt: {
                CelestialObjectRef itemRef = sItemFactory.GetCelestialRef(cur.itemID);
                BeltSE *pBSE = new BeltSE(itemRef, *(GetServiceMgr()), this);
                pBSE->SetBeltMgr(m_beltMgr);
                ++m_beltCount;
                pSE = pBSE;
            } break;
            case EVEDB::invGroups::Stargate: {
                CelestialObjectRef itemRef = sItemFactory.GetCelestialRef(cur.itemID);
                itemRef->SetAttribute(AttrRadius, cur.radius, false);
                StargateSE *pSSE = new StargateSE(itemRef, *(GetServiceMgr()), this);
                m_gateMap.insert(std::pair<uint32, SpaceEntity*>(cur.itemID, pSSE));
                ++m_gateCount;
                pSE = pSSE;
            } break;
            case EVEDB::invGroups::Planet: {
                CelestialObjectRef itemRef = sItemFactory.GetCelestialRef(cur.itemID);
                itemRef->SetAttribute(AttrRadius, cur.radius, false);
                PlanetSE *pPSE = new PlanetSE(itemRef, *(GetServiceMgr()), this);
                m_planetMap.insert(std::pair<uint32, SpaceEntity*>(cur.itemID, pPSE));
                pSE = pPSE;
            } break;
            case EVEDB::invGroups::Moon: {
                CelestialObjectRef itemRef = sItemFactory.GetCelestialRef(cur.itemID);
                itemRef->SetAttribute(AttrRadius, cur.radius, false);
                MoonSE *pMSE = new MoonSE(itemRef, *(GetServiceMgr()), this);
                m_moonMap.insert(std::pair<uint32, SpaceEntity*>(cur.itemID, pMSE));
                pSE = pMSE;
            } break;
            case EVEDB::invGroups::Sun: {    // suns dont have anything special, so they are generic SSEs
                CelestialObjectRef itemRef = sItemFactory.GetCelestialRef(cur.itemID);
                itemRef->SetAttribute(AttrRadius, cur.radius, false);
                StaticSpaceEntity *pSSE = new StaticSpaceEntity(itemRef, *(GetServiceMgr()), this);
                pSE = pSSE;
            } break;
            default: {
                sLog.Error( "SystemManager::LoadSystemStatics()", "create static entity called for unhandled item %u (grp: %u, type %u)", cur.itemID, cur.groupID, cur.typeID);
                continue;
            }
        }
        if (pSE == nullptr) {
            sLog.Error( "SystemManager::LoadSystemStatics()", "Failed to create entity for item %u (grp: %u, type %u)", cur.itemID, cur.groupID, cur.typeID);
            continue;
        }
        if (pSE->IsGateSE() or pSE->IsStationSE())
            sBubbleMgr.Add(pSE);
        if (pSE->IsBeltSE()) {
            sBubbleMgr.Add(pSE);
            m_beltVector.push_back(cur.itemID);
        }
        if (!pSE->LoadExtras())
            _log(INV__WARNING, "SystemManager::LoadSystemStatics() - Failed to load additional data for entity %u. Continuing.", cur.itemID);

        m_entities.emplace(cur.itemID, pSE);
        m_staticEntities.emplace(cur.itemID, pSE);
        AddItemToInventory(pSE->GetSelf());
    }

    _log(SERVER__INIT, "SystemManager::LoadSystemStatics() - %zu Static System entities loaded for %s (%u)", entities.size(), m_data.name.c_str(), m_data.systemID);
    return true;
}

bool SystemManager::LoadSystemDynamics() {
    std::vector<DBSystemDynamicEntity> entityData;
    if (!SystemDB::LoadSystemDynamicEntities(m_data.systemID, entityData)) {
        sLog.Error( "SystemManager::LoadSystemDynamics()", "Unable to load dynamic entities during boot of %s(%u).", m_data.name.c_str(), m_data.systemID);
        return false;
    }

    SpaceEntity* pSE = nullptr;
    for (auto &cur : entityData) {
        pSE = sEntityFactory.BuildEntity(*this, cur);
        if (pSE == nullptr) {
            sLog.Error( "SystemManager::LoadSystemDynamics()", "Failed to create entity for item %u (grp: %u, type %u)",
                                cur.itemID, cur.groupID, cur.typeID);
            continue;
        }
        _log(ITEM__TRACE, "SystemManager::LoadSystemDynamics() - Loaded dynamic entity %u of type %u for %s(%u)", \
                    cur.itemID, cur.typeID, m_data.name.c_str(), m_data.systemID);
        if (pSE->GetPosition().isZero())
            pSE->SetPosition(sMapData.GetRandPointOnPlanet(m_data.systemID));
            //pSE->SetPosition(sMapData.GetRandPointOnMoon(m_data.systemID));
        AddEntity(pSE);
    }
    _log(SERVER__INIT, "SystemManager::LoadSystemDynamics - %zu Dynamic System entities loaded for %s(%u)", entityData.size(), m_data.name.c_str(),m_data.systemID);

    return true;
}

bool SystemManager::LoadPlayerDynamics() {
    std::vector<DBSystemDynamicEntity> entityData;
    if (!SystemDB::LoadPlayerDynamicEntities(m_data.systemID, entityData)) {
        sLog.Error( "SystemManager::LoadPlayerDynamics()", "Unable to load player dynamic entities in %s(%u).", m_data.name.c_str(), m_data.systemID);
        return false;
    }

    SpaceEntity* pSE = nullptr;
    for (auto &cur : entityData) {
        pSE = sEntityFactory.BuildEntity(*this, cur);
        if (pSE == nullptr) {
            sLog.Error( "SystemManager::LoadPlayerDynamics()", "Failed to create entity for item %u (grp: %u, type %u)", cur.itemID, cur.groupID, cur.typeID);
            continue;
        }
        _log(ITEM__TRACE, "SystemManager::LoadPlayerDynamics() - Loaded dynamic entity %u of type %u for %s(%u)", \
                    cur.itemID, cur.typeID, m_data.name.c_str(),m_data.systemID);
        if (pSE->GetPosition().isZero())
            pSE->SetPosition(sMapData.GetRandPointOnMoon(m_data.systemID));
            //pSE->SetPosition(sMapData.GetRandPointOnPlanet(m_data.systemID));
        AddEntity(pSE);
    }
    _log(SERVER__INIT, "SystemManager::LoadPlayerDynamics() - %zu Dynamic Player entities loaded for %s(%u)", \
                entityData.size(), m_data.name.c_str(),m_data.systemID);

    return true;
}

bool SystemManager::BuildDynamicEntity(const DBSystemDynamicEntity& data, uint32 launcherID/*0*/) {
    SpaceEntity* pSE = sEntityFactory.BuildEntity(*this, data);
    if (pSE == nullptr) {
        sLog.Error( "SystemManager::BuildDynamicEntity()", "Failed to create entity for item %u (grp: %u, type %u)", data.itemID, data.groupID, data.typeID);
        return false;
    }

    _log(ITEM__TRACE, "SystemManager::BuildDynamicEntity() - Created dynamic entity %u of type %u for %s(%u)", \
                data.itemID, data.typeID, m_data.name.c_str(),m_data.systemID);

    // this is only used for wrecks...
    if (launcherID) {
        WreckSE* pWE = pSE->GetWreckSE();
        if (pWE == nullptr) {
            AddEntity(pSE);
            return true;
        }
        pWE->SetDead();
        pWE->SetLaunchedByID(launcherID);
        if (IsCharacterID(data.ownerID)) {
            Client* pClient = sEntityMgr.FindClientByCharID(data.ownerID);
            if ((pClient != nullptr) and (pClient->InFleet()))
                pWE->SetFleetID(pClient->GetFleetID());
        }

        // set wreck speed based on killed object data
        SpaceEntity* lSE = GetSE(launcherID);
        if (lSE != nullptr) {
            pWE->GetMoveData()->SetTrollData(lSE->GetMoveData());
        }
    }

    AddEntity(pSE);
    return true;
}

void SystemManager::AddClient(Client* pClient, bool count/*false*/, bool jump/*false*/) {
    //called from Client::MoveToLocation() on login and when changing systems
    if (pClient == nullptr)
        return;
    if (m_clients.find(pClient->GetCharacterID()) == m_clients.end()) {
        m_clients.emplace(pClient->GetCharacterID(), pClient);
        _log(PLAYER__TRACE, "%s(%u): Added to system manager for %s(%u) - %zu clients now in system. count %s", \
                    pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID, m_clients.size(), count?"true":"false");
    } else {
        // error for player already in client map
        _log(PLAYER__ERROR, "%s(%u): Already in player map for %s(%u)", \
            pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID);
    }

    m_activityTime = 0;

    if (count) {
        ++m_players;
        _log(PLAYER__INFO, "%s(%u): Added to player count for %s(%u) - new count: %u", \
                pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID, m_players);
    }
    if (jump) {
        //add jump in this system
        MapDB::AddJump(m_data.systemID);

        _log(PLAYER__INFO, "%s(%u): Add Jump to %s(%u)", \
        pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID);

        uint16 stamp = sEntityMgr.GetStamp();
        std::map<uint32, uint8>::iterator itr = m_jumpMap.find(stamp);
        if (itr != m_jumpMap.end()) {
            ++(itr->second);
        } else {
            m_jumpMap.emplace(stamp, 1);
        }
    }
}

void SystemManager::RemoveClient(Client* pClient, bool count/*false*/, bool jump/*false*/) {
    //called from Client::~Client() and Client::MoveToLocation() when changing systems
    if (pClient == nullptr)
        return;
    m_clients.erase(pClient->GetCharacterID());
    _log(PLAYER__TRACE, "%s(%u): Removed from system manager for %s(%u) - %zu clients still in system.", \
            pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID, m_clients.size());

    if (count) {
        --m_players;
        if (m_players < 1)
            m_clients.clear();  // redundant but safe

        _log(PLAYER__INFO, "%s(%u): Removed from player count for %s(%u) - new count: %u", \
                pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID, m_players);
    }
    if (jump) {
        //add jump in this system
        MapDB::AddJump(m_data.systemID);

        _log(PLAYER__INFO, "%s(%u): Add Jump to %s(%u)", \
                pClient->GetName(), pClient->GetCharacterID(), m_data.name.c_str(), m_data.systemID);

        uint16 stamp = sEntityMgr.GetStamp();
        std::map<uint32, uint8>::iterator itr = m_jumpMap.find(stamp);
        if (itr != m_jumpMap.end()) {
            ++(itr->second);
        } else {
            m_jumpMap.emplace(stamp, 1);
        }
    }
}

void SystemManager::SetDockCount(Client* pClient, bool docked/*false*/)
{
    if (docked) {
        ++m_docked;
    } else {
        --m_docked;
    }

    if (m_players > sEntityMgr.GetPlayerCount())
        GetPlayerCount();
    if (m_docked > m_players)
        GetDockedCount();

    MapDB::UpdatePilotCount(m_data.systemID, m_docked, (m_players - m_docked));

    _log(PLAYER__INFO, "%s(%u): %s docked count for %s(%u) - new count: %u", \
            pClient->GetName(), pClient->GetCharacterID(), docked ? "Added to" : "Removed from",  m_data.name.c_str(), m_data.systemID, m_docked);
}

void SystemManager::AddNPC(NPC* pNPC) {
    if ( pNPC == nullptr)
        return;
    uint32 itemID = pNPC->GetID();
    if (m_npcs.find(itemID) != m_npcs.end()) {
        _log(ITEM__WARNING, "%s(%u): Called AddNPC(), but they're already in %s(%u).  Check bubble.", pNPC->GetName(), itemID, m_data.name.c_str(), m_data.systemID);
    } else {
        m_npcs.emplace(itemID, pNPC);
    }

    _log(NPC__TRACE, "%s(%u): Added to system manager for %s(%u)", pNPC->GetName(), pNPC->GetID(), m_data.name.c_str(), m_data.systemID);
    AddEntity(pNPC, false);
    sEntityMgr.AddNPC();
}

void SystemManager::RemoveNPC(NPC* pNPC) {
    if ( pNPC == nullptr)
        return;
    auto itr = m_npcs.find(pNPC->GetID());
    if (itr != m_npcs.end())
        m_npcs.erase(itr);

    _log(NPC__TRACE, "%s(%u): Removed from system manager for %s(%u)", pNPC->GetName(), pNPC->GetID(), m_data.name.c_str(), m_data.systemID);
    RemoveEntity(pNPC);
    sEntityMgr.RemoveNPC();    // this is for loaded npc count.
    pNPC->RemoveNPC();   // this deletes NPC from DB.  NPC's dont jump, so no reason to remove from system unless killed
}

void SystemManager::AddEntity(SpaceEntity* pSE, bool addSignal/*true*/) {
    if (pSE == nullptr)
        return;
    uint32 itemID(pSE->GetID());
    if (m_entities.find(itemID) != m_entities.end()) {
        _log(ITEM__WARNING, "%s(%u): Called AddEntity(), but they're already in %s(%u).  Check bubble.", pSE->GetName(), itemID, m_data.name.c_str(), m_data.systemID);
        return;
    }

    _log(ITEM__TRACE, "%s(%u): Added to system manager for %s(%u)", pSE->GetName(), itemID, m_data.name.c_str(), m_data.systemID);
    m_entities.emplace(itemID, pSE);

    if ((pSE->IsCOSE())
    or  (pSE->isGlobal())) {
        m_staticEntities.emplace(itemID, pSE);
        if (pSE->IsOperSE())
            m_ticEntities.emplace(itemID, pSE);
        if (m_loaded)   // only update when system is already loaded
            SendStaticBall(pSE);
    } else if (pSE->IsProbeSE()) {
        // probes are now running sub-hz tics, so dont add to proc list.
        sEntityMgr.AddProbe(itemID, pSE->GetProbeSE());
    } else if (!IsStaticItem(itemID)) {
        // *most* dynamic items need proc tics.  add to proc list
        m_entityChanged = true;
        m_ticEntities.emplace(itemID, pSE);
    } else {
        addSignal = false;
    }

    // check for and map any sbu

    // Add Entity's Item Ref to Solar System Dynamic Inventory:
    m_solarSystemRef->AddItemToInventory(pSE->GetSelf());

    sBubbleMgr.Add(pSE);
    // add item to our AnomalyMgr
    if (addSignal)
        m_anomMgr->AddSignal(pSE);
}

void SystemManager::AddTicEntity(SpaceEntity* pSE) {
    m_entityChanged = true;
    m_ticEntities.emplace(pSE->GetID(), pSE);
}

void SystemManager::RemoveEntity(SpaceEntity* pSE) {
    if (pSE == nullptr)
        return;
    sBubbleMgr.Remove(pSE);
    // Remove Entity's Item Ref from Solar System Dynamic Inventory:
    RemoveItemFromInventory(pSE->GetSelf());
    // remove entity from our maps
    uint32 itemID = pSE->GetID();
    m_entityChanged = true;
    m_entities.erase(itemID);
    m_ticEntities.erase(itemID);
    m_staticEntities.erase(itemID);

    // remove from anomaly map, if exists
    m_anomMgr->RemoveSignal(itemID);
}

void SystemManager::RemoveTicEntity(SpaceEntity* pSE) {
    m_entityChanged = true;
    m_ticEntities.erase(pSE->GetID());
}

void SystemManager::AddMarker(SpaceEntity* pSE, bool sendBall/*false*/, bool addSignal/*false*/) {
    if (pSE == nullptr)
        return;

    m_entities.emplace(pSE->GetID(), pSE);
    sBubbleMgr.Add(pSE);
    if (addSignal)
        m_anomMgr->AddSignal(pSE);
    if (sendBall) {
        // modified from SendStaticBall()
        if (m_clients.empty())
            return;

        Buffer* destinyBuffer = new Buffer();
        //create AddBalls header
        Destiny::AddBall_header head = {};
            head.packet_type = 1;   // 0 = full state   1 = balls
            head.stamp = sEntityMgr.GetStamp();
        destinyBuffer->Append( head );

        AddBalls2 addballs2;
            addballs2.stateStamp = m_ticStamp;
            addballs2.extraBallData = new PyList();

        PyTuple* balls = new PyTuple(2);
            balls->SetItem(0, pSE->MakeSlimItem());
            balls->SetItem(1, pSE->MakeDamageState());
        addballs2.extraBallData->AddItem(balls);

        pSE->EncodeStateData(*destinyBuffer);

        addballs2.state = new PyBuffer(&destinyBuffer); //consumed
        SafeDelete( destinyBuffer );

        if (is_log_enabled(DESTINY__BALL_DUMP))
            addballs2.Dump( DESTINY__BALL_DUMP, "    " );
        //send the update
        PyTuple* up = addballs2.Encode();
        for (auto &cur : m_clients) {
            PyIncRef(up);
            cur.second->QueueDestinyUpdate(&up, true);
        }
    }
}


void SystemManager::AddBounty(uint32 charID, BountyData& data)
{
    /*
struct BountyData {     // this is coming from rat killed.
    uint32 fromID;
    uint32 toID;
    double amount;
    uint8 refTypeID;
    uint16 fromKey;
    uint16 toKey;
    std::string reason;  this can stay blank for now.  populate during PayBounties
}; */
    _log(CLIENT__TEXT, "AddBounty called for charID %u in system %s(%u).", charID, m_data.name.c_str(), m_data.systemID);
    std::map<uint32, BountyData>::iterator itr = m_bountyMap.find(charID);
    if (itr != m_bountyMap.end()) {
        itr->second.amount += data.amount;
        std::map<uint32, RatDataMap>::iterator rItr = m_ratMap.find(charID);
        if (rItr != m_ratMap.end()) {
            RatDataMap::iterator it = rItr->second.begin();
            if (it == rItr->second.end()){
                RatDataMap vec;
                vec.emplace(data.fromID, 1);
                rItr->second = vec;
            } else {
                ++(it->second);
            }
        } else {
            RatDataMap vec;
            vec.emplace(data.fromID, 1);
            m_ratMap.emplace(charID, vec);
        }
    } else {
        m_bountyMap.emplace(charID, data);
        RatDataMap vec;
        vec.emplace(data.fromID, 1);
        m_ratMap.emplace(charID, vec);
    }
}

void SystemManager::PayBounties()
{
    _log(CLIENT__TEXT, "PayBounties called for system %s(%u).", m_data.name.c_str(), m_data.systemID);
    int8 count = 0;
        /* recDescNpcBountyList = 'NBL'                <-- descrives a full list of [typeID: qty]
         * recDescNpcBountyListTruncated = 'NBLT'      <-- describes a truncated list
recDescription = 'DESC'
recDescNpcBountyList = 'NBL'
recDescNpcBountyListTruncated = 'NBLT'
recStoreItems = 'STOREITEMS'
         */

    /** @todo  this isnt right...which is why it's not working.
     * see code in client/script/ui/shared/neocom/wallet.py for more info.  (lots to look over. no time tonite.)
     * more data....
     *
     *   ["description" => <92:         << jnlRef:CorpBountyTax?
            - 1630077495                << total bounties paid on this timer
            - 325275.0                  << corp taxes taken?
            NBL:                        << see above
                11030: 2
                11935: 1
                23323: 1
                23332: 2
                23340: 2
            > [WStr]]
     *
     *
     *
     */
    for (auto &cur : m_bountyMap) {
        std::string reason = "NBLT: "; //this needs to be populated as [NBL(T): type:amt, type:amt, ... ] to get proper shit in client
        std::map<uint32, RatDataMap>::iterator itr = m_ratMap.find(cur.first);
        if (itr != m_ratMap.end()) {
            count = itr->second.size();
            for (auto &cur : itr->second) {
                reason += std::to_string(cur.first);
                reason += ":";
                reason += std::to_string(cur.second);
                if (count > 1)
                    reason += ",";
                --count;
            }
            // will have to figure out how to *correctly* limit this data to count<20 or so...
        } //else {
            reason += ",...";    // this will show as "truncated" in client
        //}
            AccountService::TransferFunds(corpCONCORD, cur.first, cur.second.amount, std::move(reason), Journal::EntryType::BountyPrizes, m_data.systemID);
    }
    m_ratMap.clear();
    m_bountyMap.clear();
}

void SystemManager::DoSpawnForBubble(SystemBubble* pBubble, uint8 type/*normal*/) {
    if (!m_spawnMgr->IsInitialized())
        return;

    if (m_beltCount < 1)
        return;

    if (is_log_enabled(SPAWN__MESSAGE))
        _log(SPAWN__MESSAGE, "Spawn called for bubble %u(%u) in %s(%u)[%.4f], region %u.", \
            pBubble->GetID(), sBubbleMgr.GetBeltID(pBubble->GetID()), m_data.name.c_str(), \
            m_data.systemID, m_data.security, m_data.regionID);

    uint8 error = 0;
    switch (type) {
        case Bubble::Type::Normal: {
            // we're still not spawning anything in normal bubbles
            error = Bubble::Error::NotAllowed;
        } break;
        case Bubble::Type::Ice:
        case Bubble::Type::Belt: {
            // asteroid belts share active rats
            if (m_activeRatSpawns < m_beltCount) {
                error = m_spawnMgr->DoSpawnForBubble(pBubble);
            }
        } break;
        case Bubble::Type::Gate: {
            if (m_activeGateSpawns < m_gateCount) {
                error = m_spawnMgr->DoSpawnForBubble(pBubble);
            }
        } break;
        case Bubble::Type::Anomaly:
        case Bubble::Type::Mission:
        case Bubble::Type::Incursion:
        case Bubble::Type::Escalation: {
            error = m_spawnMgr->DoSpawnForBubble(pBubble);
        } break;
    }

    if (error == Bubble::Error::None) {
        m_ratBubbles.emplace(pBubble->GetID(), pBubble);
        if (is_log_enabled(SPAWN__TRACE))
            _log(SPAWN__TRACE, "SystemManager::DoSpawnForBubble() completed for bubble %u in %s(%u).  %u/%u active belt/gate spawns.", \
                        pBubble->GetID(), m_data.name.c_str(), m_data.systemID, m_activeRatSpawns, m_activeGateSpawns);
    } else if (is_log_enabled(SPAWN__TRACE)) {
        std::string msg = "Error: ";
        switch (error) {
            case Bubble::Error::BubbleNull: {
                msg += "Bubble Null";
            } break;
            case Bubble::Error::BeltDisabled: {
                msg += "Belt Spawns Disabled";
            } break;
            case Bubble::Error::RoamingDisabled: {
                msg += "Roaming Spawns Disabled";
            } break;
            case Bubble::Error::StaticDisabled: {
                msg += "Static Spawns Disabled";
            } break;
            case Bubble::Error::Spawned: {
                msg += "Belt Already Spawned";
            } break;
            case Bubble::Error::PrepFail: {
                msg += "Spawn Prep Fail";
            } break;
            case Bubble::Error::NotAllowed: {
                msg += "Spawn Not Allowed in this Bubble";
            } break;
            default: {
                msg += "Undefined";
            } break;
        }
        _log(SPAWN__TRACE, "SystemManager::DoSpawnForBubble() returned false for bubble %u.  %s", \
                pBubble->GetID(), msg.c_str());
    }
}

void SystemManager::MakeMissile(MoveData* mData) {
    // just in case...
    if (!mData->GetMySE()->IsMissileSE())
        return;

    SpaceEntity* pTargetSE = mData->GetTargetSE();
    Missile* pMissile = mData->GetMySE()->GetMissileSE();
    Vector3d targetVec = pTargetSE->GetPosition() - pMissile->GetPosition();
    double distance = targetVec.Length();
    float missileSpeed = pMissile->GetSelf()->GetAttribute(AttrMaxVelocity).get_float();
    // this isnt right for defenders intercepting another missile...
    float travelTime = (distance / missileSpeed);
    if (travelTime < 1.0f) {
        // min 1s
        pMissile->SetHitTimer(EvE::Timer::Second);
    } else {
        // if this is a defender missile, update timer for combined missiles' speed  (this may not be checked in <missile> code)
        pMissile->SetHitTimer(static_cast<uint32>(std::ceil(travelTime)) * EvE::Timer::Second);
    }

    // expand normal to avoid dupe sqrt since we have dist already
    const double invDist = 1.0 / distance;
    Vector3d head = targetVec * invDist;
    mData->SetHeading(head);
    /* set move variables for max velocity */
    mData->SetASF(1.0f);
    mData->SetUSF(1.0f);
    mData->SetMyVelocity(head * missileSpeed);
    mData->SetBallMode(Ball::Mode::MISSILE);
    mData->SetTicStamp(m_ticStamp);

    AddEntity(pMissile, false); // we are not adding missiles to anomaly map

    // tell target a missile has been launched at them.. (defender missile trigger for ship, tower, pos, npc, others?)
    if (pMissile->GetSelf()->typeID() != EVEDB::invTypes::DefenderI)  // but only if it's NOT a defender missile  (their target is another missile)
        pTargetSE->MissileLaunched(pMissile);

    // add data to StatisticMgr
    if (pMissile->GetLauncherSE()->IsNPCSE()) {
        sStatMgr.Increment(Stat::pcMissiles);  //npcMissiles currently not tracked
    } else if (pMissile->GetLauncherSE()->IsShipSE()) {
        sStatMgr.Increment(Stat::pcMissiles);
    }

    std::vector<PyTuple*> updates;
    SetBallSpeed sbs;
        sbs.entityID = pMissile->GetID();
        sbs.speed = missileSpeed;
    updates.push_back(sbs.Encode());
    Rsp_LaunchMissile launchMissile;
        launchMissile.missileID = pMissile->GetID();
        launchMissile.targetID = pTargetSE->GetID();
        launchMissile.shipID = pMissile->GetLauncherID();
        launchMissile.start = 1;
        launchMissile.active = 1;
    updates.push_back(launchMissile.Encode());
    SendDestinyUpdates(pMissile, updates); //consumed
}

// not used
void SystemManager::GetSpawnBubbles(SpawnBubbleMap &bubbleMap) {
    if (is_log_enabled(SPAWN__MESSAGE))
        _log(SPAWN__MESSAGE, "SystemManager::GetSpawnBubbles() - called for %s(%u)", m_data.name.c_str(), m_data.systemID);
    for (auto &cur : m_ratBubbles)
        bubbleMap.emplace(cur.first, cur.second);
}

void SystemManager::RemoveSpawnBubble(SystemBubble* pBubble) {
    if (pBubble->IsBelt()) {
        --m_activeRatSpawns;
    } else if (pBubble->IsGate()) {
        --m_activeGateSpawns;
    }

    m_ratBubbles.erase(pBubble->GetID());

    if (is_log_enabled(SPAWN__MESSAGE))
        _log(SPAWN__MESSAGE, "SystemManager::RemoveSpawnBubble() - called for bubble %u in %s(%u).  %u belt and %u gate spawns remain.", \
                pBubble->GetID(), m_data.name.c_str(), m_data.systemID, m_activeRatSpawns, m_activeGateSpawns);
}

uint32 SystemManager::GetRandBeltID() {
    return m_beltVector.at(MakeRandomUInt(0, m_beltCount - 1));
}

void SystemManager::SendStaticBall(SpaceEntity* pSE)
{
    if (m_clients.empty())
        return;

    if (is_log_enabled(DESTINY__MESSAGE)) {
        if (pSE->SysBubble() != nullptr) { //Don't attempt to log if bubble is null (ie, on static structure initial launch)
            Vector3d delta =  pSE->SysBubble()->GetCenter() - pSE->GetPosition();
            double distance = delta.Length();
            _log(DESTINY__MESSAGE, "SystemManager::SendStaticBall() - Adding static entity %s(%u) to bubble %u.  Dist to center: %.2f", \
                    pSE->GetName(), pSE->GetID(), pSE->SysBubble()->GetID(), distance);
        }
    }

    Buffer* destinyBuffer = new Buffer();
    //create AddBalls header
    Destiny::AddBall_header head = {};
        head.packet_type = 1;   // 0 = full state   1 = balls
        head.stamp = m_ticStamp;
    destinyBuffer->Append( head );

    AddBalls2 addballs2;
    addballs2.stateStamp = m_ticStamp;
    addballs2.extraBallData = new PyList();

    if (pSE->IsContainerSE()) {
        addballs2.extraBallData->AddItem(pSE->MakeSlimItem());
    } else {
        PyTuple* balls = new PyTuple(2);
        balls->SetItem(0, pSE->MakeSlimItem());
        balls->SetItem(1, pSE->MakeDamageState());
        addballs2.extraBallData->AddItem(balls);
    }

    if (addballs2.extraBallData->size() < 1) {
        SafeDelete( destinyBuffer );
        return;
    }

    pSE->EncodeStateData(*destinyBuffer);
    addballs2.state = new PyBuffer(&destinyBuffer); //consumed

    if (is_log_enabled(DESTINY__BALL_DUMP))
        addballs2.Dump( DESTINY__BALL_DUMP, "    " );
    //send the update
    PyTuple* rsp = addballs2.Encode();
    // does this need to be incremented?  the others do...
    for (auto &cur : m_clients) {
        PyIncRef(rsp);
        cur.second->QueueDestinyUpdate(&rsp, true);
    }

    //cleanup
    SafeDelete(destinyBuffer);
}

void SystemManager::AddItemToInventory(InventoryItemRef iRef) {
    m_solarSystemRef->AddItemToInventory( iRef );
}

void SystemManager::RemoveItemFromInventory(InventoryItemRef iRef) {
    // just in case this is called from elsewhere (which it may be), make sure we remove entity from our map.
    auto itr = m_entities.find(iRef->itemID());
    if (itr != m_entities.end()) {
        _log(ITEM__TRACE, "%s(%u): Removed from system manager for %s(%u)", \
                iRef->name(), iRef->itemID(), m_data.name.c_str(), m_data.systemID);
        m_entities.erase(itr);
    } else {
        _log(ITEM__WARNING, "%s(%u): Called RemoveEntity(), but they weren\'t found in system manager for %s(%u)", \
                iRef->name(), iRef->itemID(), m_data.name.c_str(), m_data.systemID);
    }

    m_solarSystemRef->RemoveItemFromInventory( iRef );
}

SpaceEntity* SystemManager::GetSE(uint32 entityID) const {
    std::map<uint32, SpaceEntity*>::const_iterator itr = m_entities.find(entityID);
    if (itr == m_entities.end())
        return nullptr;
    return itr->second;
}

NPC* SystemManager::GetNPCSE(uint32 entityID) const {
    std::map<uint32, NPC*>::const_iterator itr = m_npcs.find(entityID);
    if (itr == m_npcs.end())
        return nullptr;
    return itr->second;
}

ShipItemRef SystemManager::GetShipFromInventory(uint32 shipID) {
    return ShipItemRef::StaticCast( m_solarSystemRef->GetMyInventory()->GetByID( shipID ) );
}

CargoContainerRef SystemManager::GetContainerFromInventory(uint32 contID) {
    return CargoContainerRef::StaticCast( m_solarSystemRef->GetMyInventory()->GetByID( contID ) );
}

StationItemRef SystemManager::GetStationFromInventory(uint32 stationID) {
    return StationItemRef::StaticCast( m_solarSystemRef->GetMyInventory()->GetByID( stationID ) );
}

PlanetSE* SystemManager::GetPlanet(uint32 planetID) {
    std::map<uint32, SpaceEntity*>::iterator itr = m_planetMap.find(planetID);
    if (itr != m_planetMap.end())
        return itr->second->GetPlanetSE();
    return nullptr;
}

uint32 SystemManager::GetClosestPlanetID(const Vector3d& myPos) {
    std::map<double, SpaceEntity*> sorted;
    Vector3d delta;
    double dist;
    for (auto &cur : m_planetMap) {
        delta = cur.second->GetPosition() - myPos;
        dist = delta.Length();
        sorted.emplace(dist, cur.second);
    }

    return sorted.begin()->second->GetID();
}

PlanetSE* SystemManager::GetClosestPlanetSE(const Vector3d& myPos) {
    std::map<double, SpaceEntity*> sorted;
    Vector3d delta;
    double dist;
    for (auto &cur : m_planetMap) {
        delta = cur.second->GetPosition() - myPos;
        dist = delta.Length();
        sorted.emplace(dist, cur.second);
    }

    return sorted.begin()->second->GetPlanetSE();
}

StargateSE* SystemManager::GetClosestGateSE(const Vector3d& myPos) {
    std::map<double, SpaceEntity*> sorted;
    Vector3d delta;
    double dist;
    for (auto &cur : m_gateMap) {
        delta = cur.second->GetPosition() - myPos;
        dist = delta.Length();
        sorted.emplace(dist, cur.second);
    }

    return sorted.begin()->second->GetGateSE();
}

MoonSE* SystemManager::GetClosestMoonSE(const Vector3d& myPos) {
    std::map<double, SpaceEntity*> sorted;
    Vector3d delta;
    double dist;
    for (auto &cur : m_moonMap) {
        delta = cur.second->GetPosition() - myPos;
        dist = delta.Length();
        sorted.emplace(dist, cur.second);
    }

    return sorted.begin()->second->GetMoonSE();
}

void SystemManager::GetClientList(std::vector< Client* >& cVec) {
    for (auto &cur : m_clients)
        cVec.push_back(cur.second);
}

SpaceEntity* SystemManager::GetEntityByID(uint32 itemID) {
    // only used by Cmd_Inventory()
    if (m_entities.find(itemID) == m_entities.end())
        return nullptr;

    return m_entities.find(itemID)->second;
}

void SystemManager::DScan(int64 range, const Vector3d& position, std::vector<SpaceEntity*>& vector )
{
    /** @todo finish this for correct dscan entity reporting
     * all ships (not cloaked)
     * all celestials
     * all structures
     * wrecks
     * drones
     * probes (core and combat only, i think)
     * spheres and bubbles (ewar shit)
     * some npcs ('normal' like rats dont show)
     * clouds(groups 227 & 711) and asteroids are coded in client but not included here (yet)
     *   group 227 only shown if role_mod or role_gml
     *
     * may not be in this version, but check for "scan inhibitor" POS module; ships in it are invis to dscan
     * AttrDScanImmune is from rhea expansion.  may be able to implement here.
     */

    //  TO CHECK...do scan settings alter this or is entirely client-side?
    Vector3d delta;
    double dist;
    for (auto &cur : m_entities) {
        // these dont show on dscan
        if (IsTempItem(cur.first))
            continue;
        if (IsAsteroidID(cur.first))
            if (!sConfig.server.AsteroidsOnDScan)
                continue;
        if (IsNPC(cur.first))
            continue;
        if (cur.second->IsDeployableSE())       // not sure if this is right or not
            continue;
        if (cur.second->IsShipSE()) {
            if (cur.second->GetGroupID() == EVEDB::invGroups::CovertOps)
                continue;
            if (cur.second->GetGroupID() == EVEDB::invGroups::CombatRecon)
                continue;
        }/*
        if (cur.second->DestinyMgr() != nullptr)
            if (cur.second->GetMoveData()->IsCloaked())
                continue;*/
        // made it this far.  add item to scan list
        delta = cur.second->GetPosition() - position;
        dist = delta.Length();
        if (dist < range)
            vector.push_back(cur.second);
    }
}

PyRep* SystemManager::GetCurrentEntities() {
    /*  return list of dict
     * itemID, typeID, catID, name, pos[x,y,z]
     *
     * already have statics, so add players, empty ships, pos', npcs, drones  (anything that requires a tic)
     */

    PyList* list = new PyList();
    for (auto &cur : m_ticEntities) {
        PyDict* dict = new PyDict();
            dict->SetItemString("itemID", new PyInt(cur.first));
            dict->SetItemString("ownerName", new PyString(sDataMgr.GetOwnerName(cur.second->GetOwnerID())));
            dict->SetItemString("typeID", new PyInt(cur.second->GetTypeID()));
            dict->SetItemString("catID", new PyInt(cur.second->GetCategoryID()));
            dict->SetItemString("name", new PyString(cur.second->GetName()));
            dict->SetItemString("x", new PyLong(cur.second->x()));
            dict->SetItemString("y", new PyLong(cur.second->y()));
            dict->SetItemString("z", new PyLong(cur.second->z()));
        list->AddItem(dict);
    }
    return list;
}

void SystemManager::GetAllEntities(std::vector< CosmicSignature >& vector) {
    /** @todo this will need to put entity's sigID into anomaly map for Scan::WarpTo object */
    /** @todo this should be updated/current/correct in system's AnomalyMgr.  try to get data from there for this list  */
    for (auto &cur : m_ticEntities) {
        CosmicSignature sig = CosmicSignature();
        sig.bubbleID = 0;
        sig.dungeonType = Dungeon::Type::Anomaly;
        sig.ownerID = cur.second->GetOwnerID();
        sig.sigID = sEntityMgr.GetAnomalyID();         // result.id
        sig.sigItemID = cur.first;
        sig.sigStrength = 0.9f; // these arent warpable yet
        sig.systemID = m_data.systemID;
        sig.position = cur.second->GetPosition();
        sig.sigGroupID = cur.second->GetGroupID();      // result.groupID
        sig.sigTypeID = cur.second->GetTypeID();        // result.typeID
        // if scanGroupID is anom or sig, use scanAttributeID to determine site type (in client code)
        // scanGroupID must be one of the 5 groups coded in client (sig, anom, ship, drone, structure)
        // scanGroupID of sig and anom are cached on client side
        switch (cur.second->GetCategoryID()) {
            case EVEDB::invCategories::Drone:
            case EVEDB::invCategories::Charge: { // probes, missiles (at time of scan), and ??
                sig.scanAttributeID = AttrScanStrengthDronesProbes;   // result.strengthAttributeID
                sig.scanGroupID = Scanning::Group::DroneOrProbe;
            } break;
            case EVEDB::invCategories::Orbitals:
            case EVEDB::invCategories::Structure:
            case EVEDB::invCategories::StructureUpgrade:
            case EVEDB::invCategories::SovereigntyStructure: {
                sig.scanAttributeID = AttrScanStrengthStructures;   // result.strengthAttributeID
                sig.scanGroupID = Scanning::Group::Structure;
            } break;
            case EVEDB::invCategories::Ship: {
                sig.scanAttributeID = AttrScanStrengthShips;   // result.strengthAttributeID
                sig.scanGroupID = Scanning::Group::Ship;
            } break;
            case EVEDB::invCategories::Entity: {
                sig.scanAttributeID = AttrScanStrengthSignatures;       // result.strengthAttributeID
                sig.scanGroupID = Scanning::Group::Signature;    // Scrap(1) is for filter only
                sig.sigName = cur.second->GetName(); // result.DungeonName  -  only used when scanGroupID is sig or anom
            } break;
            case EVEDB::invCategories::Asteroid:
            case EVEDB::invCategories::Celestial:
            case EVEDB::invCategories::Deployable: // mobile warp disruptor
            default: {
                sig.scanAttributeID = AttrScanAllStrength;     // result.strengthAttributeID (Unknown)
                sig.scanGroupID = Scanning::Group::Anomaly; // Celestial(64) is only for filter
                sig.sigName = cur.second->GetName(); // result.DungeonName  -  only used when scanGroupID is sig or anom
            } break;
        }
        vector.push_back(sig);
    }
}


//  time related methods to manipulate hour/24hour map data
void SystemManager::UpdateData() {
    MapDB::UpdatePilotCount(m_data.systemID, m_docked, (m_players - m_docked));

    uint16 jumps = 0;
    uint16 stamp = sEntityMgr.GetStamp() - 60;
    std::map<uint32, uint8>::iterator itr = m_jumpMap.begin();
    while (itr != m_jumpMap.end()) {
        if (itr->first < stamp) {
            itr = m_jumpMap.erase(itr);
            continue;
        } else {
            jumps += itr->second;
            ++itr;
        }
    }

    // this is jumps/hour data
    //MapDB::UpdateJumps(m_data.systemID, jumps);

    // if system and jumpmap are both empty, set activity time for unload timer
    if (m_activityTime == 0)
        if (m_clients.empty())
            if (m_jumpMap.empty())
                m_activityTime = sEntityMgr.GetStamp() - 50;

    // this needs work....current profile shows ~2s time on current code
    ManipulateTimeData();
}

void SystemManager::ResetAsteroids() {
    // player command to remove all asteroids in a system (roid reset)
    m_beltMgr->ClearAll(true);
    /*
    std::map<uint32, SpaceEntity*>::iterator itr = m_entities.begin();
    SpaceEntity* pSE = nullptr;
    while (itr != m_entities.begin()) {
        if (IsAsteroidID(itr->first)) {
            pSE = itr->second;
            sBubbleMgr.Remove(pSE);
            //RemoveItemFromInventory(pSE->GetSelf());
            pSE->GetSelf()->Delete();
            itr = m_entities.erase(itr);
        } else {
            ++itr;
        }
    }
    m_entityChanged = true;
    */
}

void SystemManager::SpawnCivilian() {
    /*  check for pirate spawn:  (for later)
if pirate=true, create an actual faction npc to warp to anom/sig (will have to disable auto-attack for this)
else send data to civMgr
    */
}

void SystemManager::RemoveCiv(Civilian* pCiv) {
    auto it = std::find(m_civilians.begin(), m_civilians.end(), pCiv);
    if (it != m_civilians.end()) {
        std::iter_swap(it, m_civilians.end() - 1);
        SafeDelete(m_civilians.back());
        m_civilians.pop_back();
    }
}

void SystemManager::GetCivPath(SpaceEntity* pOrig, SpaceEntity* pDest) {
    // method to get travel points for Civilian ships using system objects (gates/stations)
}

Vector3d SystemManager::GetStrongHold(uint32 factionID) {
    // this will return the bubble center of the anomaly/signature if the given faction if exists
    return NULL_ORIGIN;
}



void SystemManager::UpdateContainerFleetID(uint32 ownerID, uint32 fleetID) {
    // this shouldnt hit very often, but may have a ton of objects to update...
    for (auto &cur : m_ticEntities) {
        if (cur.second->IsContainerSE() or cur.second->IsWreckSE()) {
            if (cur.second->GetOwnerID() == ownerID) {
                cur.second->SetFleetID(fleetID);
                //TODO:  this doesnt work right
                cur.second->MakeSlimItemChange();
            }
        }
    }
}


// not sure how to do this one yet...
void SystemManager::ManipulateTimeData()
{
    int64 timeNow = GetFileTimeNow();
    timeNow += EvE::Time::Hour;

    //if (m_killData.killsDateTime < timeNow)

    // disabled for now...crazy profile times from this....
    /** @todo ...
     * 10:40:07 W   Profile Manager: Long Profile Time on key DB, time 1960.498ms.  <<-- !!!  2 sec???
     * backtrace() returned 11 addresses
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN3EvE10traceStackEv+0x27) [0x1185e22]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN8Profiler7AddTimeEhd+0x100) [0xadcb7a]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN6DBcore14DoQuery_lockedER7DBerrorPKcib+0x313) [0x117d0fb]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN6DBcore8RunQueryER7DBerrorPKcz+0x106) [0x117ca60]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN5MapDB14UpdateKillDataEjR14SystemKillData+0x11d) [0xd96d05]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN13SystemManager18ManipulateTimeDataEv+0x41) [0xf865af]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN13SystemManager10UpdateDataEv+0x17e) [0xf863be]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN10EntityMgr7ProcessEv+0x5e6) [0xabfcc2]
     *
     * 10:50:08 W   Profile Manager: Long Profile Time on key DB, time 2135.552ms.
     * backtrace() returned 11 addresses
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN3EvE10traceStackEv+0x27) [0x1185e22]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN8Profiler7AddTimeEhd+0x100) [0xadcb7a]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN6DBcore14DoQuery_lockedER7DBerrorPKcib+0x313) [0x117d0fb]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN6DBcore8RunQueryER7DBerrorPKcz+0x106) [0x117ca60]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN5MapDB14UpdateKillDataEjR14SystemKillData+0x11d) [0xd96d05]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN13SystemManager18ManipulateTimeDataEv+0x41) [0xf865af]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN13SystemManager10UpdateDataEv+0x17e) [0xf863be]
     * /srv/games/eve/Alasiya-EvE/bin/eve-server(_ZN10EntityMgr7ProcessEv+0x5e6) [0xabfcc2]
     *
     */

    //MapDB::UpdateKillData(m_data.systemID, m_killData);
}

void SystemManager::GetDockedCount()
{
    m_docked = 0;
    for (auto &cur : m_clients)
        if (cur.second->IsDocked())
            ++m_docked;
}

void SystemManager::GetPlayerCount()
{
    // nothing here yet.  wip
}

/*
    uint16 killsHour;
    uint16 kills24Hour;
    uint16 factionKills;
    uint16 factionKills24Hour;
    uint16 podKillsHour;
    uint16 podKills24Hour;

    int64 killsDateTime;
    int64 kills24DateTime;
    int64 factionDateTime;
    int64 faction24DateTime;
    int64 podDateTime;
    int64 pod24DateTime;
    */

/* relocated ex-destiny methods and calls */

void SystemManager::CreateShipMarker(SpaceEntity* pSE) {
    // create jetcan to visualize movement
    std::string str = pSE->GetName();
    str += " ";
    str += sDataMgr.GetBallModeName(pSE->GetMoveData()->GetBallMode());
    str += " " + std::to_string(pSE->GetMoveData()->GetTicStamp() - m_ticStamp);
    MarkPoint(pSE, str, str);
}

void SystemManager::MarkPoint(SpaceEntity* pSE, std::string& name, std::string& desc, bool orbit/*false*/) {
    // create jetcan to visualize point in space
    ItemData idata(23, ownerSystem, pSE->GetLocationID(), flagAutoFit, name.c_str(), pSE->GetPosition(), desc.c_str());
    CargoContainerRef cRef = CargoContainerRef::StaticCast(InventoryItem::SpawnTemp(idata));
    if (cRef.get() == nullptr) {
        _log(DESTINY__WARNING, "MarkPoint() could not create Item for %s (%s)", name.c_str(), desc.c_str());
        return;
    }

    // create new container
    FactionData data = FactionData();
    ContainerSE* cSE = new ContainerSE(cRef, m_services, this, data);
    if (cSE == nullptr) {
        _log(DESTINY__WARNING, "MarkPoint() could not create SE for %s (%s)", name.c_str(), desc.c_str());
        return;
    }
    cRef->SetMySE(cSE);
    cSE->AnchorContainer();
    AddMarker(cSE);
    m_shipMarkers.emplace(cRef->itemID(), cSE);
}

void SystemManager::RemoveAllMarkers() {
    RemoveShipMarkers();
}

void SystemManager::RemoveShipMarkers() {
    SpaceEntity* pSE = nullptr;
    for (auto &cur : m_shipMarkers) {
        pSE = cur.second;
        if (pSE == nullptr)
            continue;
        pSE->Delete();
        SafeDelete(pSE);
    }
    m_shipMarkers.clear();
}

/* update and event queue methods */
void SystemManager::SendDestinyUpdates(SpaceEntity* mySE, std::vector<PyTuple*>& updates, bool self_only/*false*/) const {
    // this check shouldnt be needed...
    if ((mySE == nullptr) or !m_loaded) {
        for (auto &cur : updates)
            PySafeDecRef(cur);
        return;
    }
    if (self_only) {
        if (!mySE->HasPilot()) {
            // this entity is NOT a player ship...change to BubbleCast (or silently fail)
            if (mySE->SysBubble() != nullptr) {
                if (is_log_enabled(DESTINY__UPDATES))
                    _log( DESTINY__UPDATES, "[%u] DM::SendUpdates() - BubbleCasting %zu DestinyUpdates as Self-Only to bubbleID %u from %s(%u)", \
                            m_ticStamp, updates.size(), mySE->SysBubble()->GetID(), mySE->GetName(), mySE->GetID() );
                mySE->SysBubble()->BubblecastUpdate(updates, "DestinyUpdates");
            } else {
                for (auto &cur : updates)
                    PySafeDecRef(cur);
            }
            return;
        }
        if (is_log_enabled(PLAYER__MESSAGE))
            _log(PLAYER__MESSAGE, "[%u] DM::SendUpdates() called as 'self_only' for %s(%i)", \
                    m_ticStamp, mySE->GetPilot()->GetName(), mySE->GetPilot()->GetCharacterID());

        for (auto& cur : updates) {
            PyIncRef(cur);
            mySE->GetPilot()->QueueDestinyUpdate(&cur);
        }
    } else if (mySE->IsOperSE()) { //These are global entities, so we have to send update to all bubbles in a system
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SendUpdates() - BubbleCasting Structure DestinyUpdates in %s from %s(%u)", \
                    m_ticStamp, GetName(), mySE->GetName(), mySE->GetID());

        //Get all clients in our system
        for (auto const& cur : m_clients)
            if (cur.second->IsInSpace())
                cur.second->QueueDestinyUpdates(updates);
    } else if (mySE->SysBubble() != nullptr) {
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SendUpdates() - BubbleCasting %zu DestinyUpdates to bubbleID %u from %s(%u)", \
                    m_ticStamp, updates.size(), mySE->SysBubble()->GetID(),   \
                    (mySE->HasPilot()?mySE->GetPilot()->GetName():mySE->GetName()), \
                    (mySE->HasPilot()?mySE->GetPilot()->GetCharID():mySE->GetID()) );
        mySE->SysBubble()->BubblecastUpdate(updates, "DestinyUpdates");
    } else {
        _log(DESTINY__WARNING, "[%u] DM::SendUpdates() - Cannot BubbleCast %zu DestinyUpdates; entity (%u) is not in any bubble. (mySE->SysBubble() == nullptr)", \
                m_ticStamp, updates.size(), mySE->GetID() );
        for (auto &cur : updates)
            PySafeDecRef(cur);
        if (sConfig.debug.IsTestServer)
            EvE::traceStack();
    }
}

void SystemManager::SendSingleEvent(SpaceEntity* mySE, PyTuple** ev, bool self_only/*false*/) const {
    // this check shouldnt be needed...
    if ((mySE == nullptr) or !m_loaded) {
        PySafeDecRef(*ev);
        return;
    }
    if (self_only) {
        if (!mySE->HasPilot()) {
            // this entity is NOT a player ship...change to BubbleCast (or silently fail)
            if (mySE->SysBubble() != nullptr) {
                if (is_log_enabled(DESTINY__UPDATES))
                    _log( DESTINY__UPDATES, "[%u] DM::SingleEvent() - Self-Only to bubbleID %u from %s(%u)", \
                            m_ticStamp, mySE->SysBubble()->GetID(), mySE->GetName(), mySE->GetID() );
                mySE->SysBubble()->BubblecastEvent(ev, "DestinyEvent");
            }
            return;
        }
        if (is_log_enabled(PLAYER__MESSAGE))
            _log(PLAYER__MESSAGE, "[%u] DM::SingleEvent() - Self-Only' for %s(%i)", \
                    m_ticStamp, mySE->GetPilot()->GetName(), mySE->GetPilot()->GetCharacterID());

        mySE->GetPilot()->QueueDestinyEvent(ev);
    } else if (mySE->IsOperSE()) { //These are global entities, so we have to send update to all players in a system
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SingleEvent() - BubbleCasting Structure DestinyEvent in %s from %s(%u)", \
                    m_ticStamp, mySE->SystemMgr()->GetName(), mySE->GetName(), mySE->GetID());

        //Get all clients in our system
        for (auto const& cur : m_clients)
            if (cur.second->IsInSpace()) {
                PyIncRef(*ev);
                cur.second->QueueDestinyEvent(ev);
            }
    } else if (mySE->SysBubble() != nullptr) {
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SingleEvent() to bubbleID %u from %s(%u)", \
                    m_ticStamp, mySE->SysBubble()->GetID(),   \
                    (mySE->HasPilot()?mySE->GetPilot()->GetName():mySE->GetName()),\
                    (mySE->HasPilot()?mySE->GetPilot()->GetCharID():mySE->GetID()) );
        mySE->SysBubble()->BubblecastEvent(ev, "Single DestinyEvent" );
    } else {
        _log(DESTINY__WARNING, "[%u] DM::SingleEvent() - Cannot BubbleCast: entity %s(%u) is not in any bubble. (mySE->SysBubble() == nullptr)", \
                m_ticStamp, mySE->GetName(), mySE->GetID() );
        if (sConfig.debug.IsTestServer)
            EvE::traceStack();
    }
}

void SystemManager::SendSingleUpdate(SpaceEntity* mySE, PyTuple **up, bool self_only/*false*/) const {
    // this check shouldnt be needed...
    if ((mySE == nullptr) or !m_loaded)
        return;
    if (self_only) {
        if (!mySE->HasPilot()) {
            // this entity is NOT a player ship...change to BubbleCast (or silently fail)
            if (mySE->SysBubble() != nullptr) {
                if (is_log_enabled(DESTINY__UPDATES))
                    _log( DESTINY__UPDATES, "[%u] DM::SingleUpdate() Self-Only to bubbleID %u from %s(%u)", \
                            m_ticStamp, mySE->SysBubble()->GetID(), mySE->GetName(), mySE->GetID() );
                mySE->SysBubble()->BubblecastUpdate(up, "Single Self-Only DestinyUpdate");
            }
            return;
        }
        if (is_log_enabled(PLAYER__MESSAGE))
            _log(PLAYER__MESSAGE, "[%u] DM::SingleUpdate() Self-Only' for %s(%i)", \
                    m_ticStamp, mySE->GetPilot()->GetName(), mySE->GetPilot()->GetCharacterID());

        mySE->GetPilot()->QueueDestinyUpdate(up);
    } else if (mySE->IsOperSE()) { //These are global entities, so we have to send update to all players in a system
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SingleUpdate() - BubbleCasting Structure DestinyUpdate in %s from %s(%u)", \
                    m_ticStamp, mySE->SystemMgr()->GetName(), mySE->GetName(), mySE->GetID());

        //Get all clients in our system
        std::vector<Client*> cv;
        mySE->SystemMgr()->GetClientList(cv);
        for (auto const& player : cv)
            if (player->IsInSpace()) {
                //PyIncRef(*up);
                player->QueueDestinyUpdate(up);
            }
    } else if (mySE->SysBubble() != nullptr) {
        if (is_log_enabled(DESTINY__UPDATES))
            _log(DESTINY__UPDATES, "[%u] DM::SingleUpdate() to bubbleID %u from %s(%u)", \
                    m_ticStamp, mySE->SysBubble()->GetID(),   \
                    (mySE->HasPilot()?mySE->GetPilot()->GetName():mySE->GetName()),\
                    (mySE->HasPilot()?mySE->GetPilot()->GetCharID():mySE->GetID()) );
        mySE->SysBubble()->BubblecastUpdate(up, "Single DestinyUpdate" );
    } else {
        _log(DESTINY__WARNING, "[%u] DM::SingleUpdate() - Cannot BubbleCast: entity %s(%u) is not in any bubble. (mySE->SysBubble() == nullptr)", \
                m_ticStamp, mySE->GetName(), mySE->GetID() );
        if (sConfig.debug.IsTestServer)
            EvE::traceStack();
    }
}

// helper functions for SendGFX calls
void SystemManager::SendJumpOut(SpaceEntity* mySE) const {
    if (mySE == nullptr)
        return;
    SendGFX10(mySE, "effects.JumpOut", mySE->GetID());
}

void SystemManager::SendJettisonPacket(SpaceEntity* mySE) const {
    if (mySE == nullptr)
        return;
    SendGFX10(mySE, "effects.Jettison");
}

void SystemManager::SendGateActivity(SpaceEntity* mySE) const {
    if (mySE == nullptr)
        return;
    SendGFX10(mySE, "effects.GateActivity");
}

void SystemManager::SendJumpOutWormhole(SpaceEntity* mySE) const {
    if (mySE == nullptr)
        return;
    /** @todo  this should also send otherTypeID - data is u/k at this time */
    SendGFX10(mySE, "effects.JumpOutWormhole", mySE->GetID());
}

void SystemManager::SendWormholeActivity(SpaceEntity* mySE) const {
    if (mySE == nullptr)
        return;
    SendGFX10(mySE, "effects.WormholeActivity");
}

void SystemManager::SendJumpOutEffect(SpaceEntity* mySE, std::string JumpEffect, uint32 shipID) const {
    SendGFX10(mySE, JumpEffect);
    /*
     *    sLog.Error("SendGFX", "SendJumpOutEffect - fix this");
     *    OnSpecialFX14 effect;
     *        effect.entityID = mySE->GetID();
     *        effect.targetID = new PyInt(shipID);
     *        effect.guid = "effects.JumpDriveOut";   // JumpDriveInBO
     *        effect.isOffensive = 0;
     *        effect.start = 1;
     *        effect.active = 1;
     *        effect.duration = 5000;
     *        effect.repeat = 0;
     *        effect.startTime = GetFileTimeNow();
     *        effect.otherTypeID= 0;
     *        effect.graphicInfo = 0;
     *    PyTuple *up(effect.Encode());
     *    SendSingleUpdate(mySE, &up);
     */
}

void SystemManager::SendJumpInEffect(SpaceEntity* mySE, std::string JumpEffect) const {
    SendGFX10(mySE, JumpEffect);
    /*
     *    sLog.Error("SendGFX", "SendJumpInEffect - fix this");
     *    OnSpecialFX14 effect;
     *        effect.guid = "effects.JumpDriveIn";
     *        effect.entityID = mySE->GetID();
     *        effect.isOffensive = 0;
     *        effect.start = 1;
     *        effect.active = 1;
     *        effect.duration = 2000;
     *        effect.repeat = 0;
     *        effect.startTime = GetFileTimeNow();
     *        effect.targetID = new PyInt(mySE->GetID());
     *    PyTuple *up(effect.Encode());
     *    SendSingleUpdate(mySE, &up);
     */
}

// GFX method for space effects

// only used by UpdateShip calls
void SystemManager::SendBallInteractive(SpaceEntity* mySE, bool set/*false*/) const {
    // interactive means "ship has pilot"
    // NOTE:  updating here should also update balldata
    SetBallInteractive sbi;
        sbi.entityID = mySE->GetID();
        sbi.interactive = set;
    PyTuple* up = sbi.Encode();
    SendSingleUpdate(mySE, &up);
}

void SystemManager::SendTerminalExplosion(SpaceEntity* mySE, uint32 shipID, uint32 bubbleID, bool isGlobal/*false*/) const {
    //exploders = [ x[1][1][0] for x in state if x[1][0] == 'TerminalExplosion' ]
    /*
     *                  [PyTuple 2 items]                         x
     *                    [PyInt 62609]                           x[0]
     *                    [PyTuple 2 items]                       x[1]
     *                      [PyString "TerminalExplosion"]        x[1][0]
     *                      [PyTuple 3 items]                     x[1][1]
     *                        [PyIntegerVar 9000000000001190702]  x[1][1][0]
     *                        [PyInt 39]
     *                        [PyBool False]
     */
    //send an explosion special effects update...
    TerminalExplosion du;
    du.shipID = shipID;
    du.bubbleID = bubbleID;
    du.ballIsGlobal = isGlobal;
    PyTuple* up = du.Encode();
    SendSingleEvent(mySE, &up);
}

// TODO:  FIXME:  update these two SendGFX* to use se and movedata as needed
// update this to use start/stop and repeat=0
// may have to switch this to gfx14 to enable other vars...
void SystemManager::SendGFX10(SpaceEntity* mySE, std::string guid, int32 targetID/*0*/, int32 otherTypeID/*0*/) const {
    // verify there is someone to send this to before we create it
    if (mySE == nullptr)
        return;
    if (!mySE->HasPilot() and !mySE->SysBubble()->HasPlayers())
        return;

    OnSpecialFX10 effect;
        effect.entityID = mySE->GetID();
        effect.targetID = (targetID == 0 ? PyStatic.NewNone() : new PyInt(targetID));
        effect.otherTypeID = (otherTypeID == 0 ? PyStatic.NewNone() : new PyInt(otherTypeID));
        effect.area = PyStatic.mtList();
        effect.guid = std::move(guid);
        effect.isOffensive = 0;
        effect.start = 1;
        effect.active = 0;
    PyTuple *up = effect.Encode();
    if (is_log_enabled(EFFECTS__DUMP))
        up->Dump(EFFECTS__DUMP, "");
    SendSingleUpdate(mySE, &up);
}

// def OnSpecialFX(shipID, moduleID, moduleTypeID, targetID, otherTypeID, area, guid, isOffensive, start, active, duration = -1, repeat = None, startTime = None, graphicInfo = None):
// GFX method for graphics effects
void SystemManager::SendGFX14(SpaceEntity* mySE, int32 moduleID, int32 moduleTypeID, int32 targetID,
                               int32 chargeTypeID, std::string guid, bool isOffensive, bool start,
                               bool isActive, int32 duration, int32 repeat, int64 startTime/*0*/,
                               int32 graphicInfo/*0*/, Client* pClient/*nullptr*/) const
{
    // verify there is someone to send this to before we create it
    if (mySE == nullptr)
        return;
    if (!mySE->HasPilot() and !mySE->SysBubble()->HasPlayers())
        return;

    OnSpecialFX14 effect;
        effect.entityID = mySE->GetID();
        effect.moduleID = moduleID;             // npc UID for npc's
        effect.moduleTypeID = moduleTypeID;     // npc typeID for npc's
        effect.targetID = (targetID == 0 ? PyStatic.NewNone() : new PyInt(targetID));
        effect.otherTypeID = (chargeTypeID == 0 ? PyStatic.NewNone() : new PyInt(chargeTypeID));
        effect.area = PyStatic.mtList();
        /** --- POPULATING THE AREA FIELD ---
        PyList* areaBounds = new PyList();
        // Element 0: Primitive Type (1.0 = Sphere, 2.0 = Cylinder, 3.0 = Cone, 4.0 = Box/Cube)
        areaBounds->AddItem(new PyFloat(1.0f));
        // Element 1: Spatial Radius Constraint (e.g., 50000.0f meters)
        areaBounds->AddItem(new PyFloat(effectRadius));
        effect.area = areaBounds;
        */
        effect.guid = std::move(guid);
        effect.isOffensive = isOffensive;       // bool
        effect.start = start;                   // int bool
        effect.active = isActive;               // int bool
        effect.duration = duration;             // in ms
        effect.repeat = repeat;
        effect.startTime = (startTime > 0 ? startTime : GetFileTimeNow());
        effect.graphicInfo = (graphicInfo == 0 ? PyStatic.NewNone() : new PyInt(graphicInfo));
    PyTuple *up = effect.Encode();
    if (mySE->IsNPCSE() and is_log_enabled(EFFECTS__DUMP_NPC)) {
        up->Dump(EFFECTS__DUMP_NPC, "");
    } else if (is_log_enabled(EFFECTS__DUMP)) {
        up->Dump(EFFECTS__DUMP, "");
    }
    if (pClient == nullptr) {
        SendSingleUpdate(mySE, &up);
    } else {
        // this is to update new ship in bubble with active gfx
        pClient->QueueDestinyUpdate(&up);
    }
}

// this sends current state data of this solar system to requesting player (using player's shipSE)
void SystemManager::SendBallPark(SpaceEntity* mySE) const {
    if (mySE == nullptr or !mySE->HasPilot())
        return;

    if (is_log_enabled(DESTINY__MESSAGE))
        _log(DESTINY__MESSAGE, "DM::SendSetState() Called for Ship:%s(%u) Pilot:%s(%u)", \
            mySE->GetName(), mySE->GetID(), mySE->GetPilot()->GetName(), mySE->GetPilot()->GetCharacterID());

    BallParkData into;
    into.stamp = m_ticStamp;
    into.ego = mySE->GetID();

    //using namespace Destiny;
    Buffer* stateBuffer = new Buffer();

    Destiny::AddBall_header head = {};
        head.packet_type = 0;   // 0 = full state   1 = balls
        head.stamp = into.stamp;
    stateBuffer->Append(head);

    // use map as it automagically orders by itemID
    std::map<uint32, SpaceEntity*> visibleEntities;

    // get all static entities for this system
    for (auto &cur : m_staticEntities)
        visibleEntities.emplace(cur.first, cur.second);

    // add our ship
    std::map<uint32, SpaceEntity*>::const_iterator itr = m_ticEntities.find(into.ego);
    if (itr != m_ticEntities.end())
        visibleEntities.emplace(itr->first, itr->second);

    // query our current bubble to get all dynamic, visible entities
    mySE->SysBubble()->GetEntities(visibleEntities);

    into.slims = new PyList();
    into.effectStates = new PyList();
    into.allianceBridges = new PyList();
    //activeBeacon and activeBridge data found in fleetSvc.py

    //go through all visible entities and gather the info we need...
    for (auto &cur : visibleEntities) {
        if (!cur.second->IsMissileSE() and !cur.second->IsFieldSE())
            into.damageState.emplace(cur.first, cur.second->MakeDamageState());

        into.slims->AddItem( new PyObject("foo.SlimItem", cur.second->MakeSlimItem()));

        //append the state binary data...
        cur.second->EncodeStateData(*stateBuffer);

        // get tower effect state (if applicable)
        if (cur.second->IsTowerSE())
            cur.second->GetTowerSE()->GetEffectState(*(into.effectStates));

        /**  @todo (allan)  this needs more work.  should be done same as damageState.  28.2.16
         *        //ss.aggressors is for players undocking/jumping with aggression (uses GetCriminalTimeStamps)  ** see notes in Client::GetAggressors()
         *        if (cur.second->HasPilot() and cur.second->HasAggression())
         *            ss.aggressors[ cur.first ] = cur.second->GetAggressors());
         */

        /** @todo (allan)  to be written   -jumpbridges is a PyList */
        //  if (cur.second->IsJumpBridgeSE)
        //ss.allianceBridges -- jumpbridges et al.
        //  [for shipID, toSolarsystemID, toBeaconID in bag.allianceBridges:]
    }

    into.ballState = new PyBuffer(&stateBuffer);
    into.droneState = mySE->SysBubble()->GetDroneState();

    /* SolarSystem info.  this avoids the old way of a DB hit for every call.  */
    PyPackedRow* row = new PyPackedRow(sDataMgr.CreateHeader());
        row->SetFieldC("itemID",        new PyLong(m_data.systemID));
        row->SetFieldC("typeID",        PyStatic.NewFive());
        row->SetFieldC("ownerID",       PyStatic.NewOne());  // should this be owning factionID?  yes
        row->SetFieldC("locationID",    new PyInt(m_data.constellationID));
        row->SetFieldC("flagID",        PyStatic.NewZero());
        row->SetFieldC("quantity",      PyStatic.NewNegOne());
        row->SetFieldC("groupID",       PyStatic.NewFive());
        row->SetFieldC("categoryID",    PyStatic.NewTwo());
        row->SetFieldC("customInfo",    new PyString(""));
    into.solItem = row;

    if (is_log_enabled(DESTINY__SETSTATE)) {
        _log( DESTINY__SETSTATE, "Current State of %s", m_data.name.c_str() );
        into.Dump( DESTINY__SETSTATE, "    " );
    }

    if (is_log_enabled(DESTINY__SETSTATE_DECODE)) {
        _log( DESTINY__SETSTATE_DECODE, "    Decoded:" );
        Destiny::DumpUpdate( DESTINY__SETSTATE_DECODE, &(into.ballState->content())[0], (uint32)into.ballState->content().size());
    }

    PyTuple* state = into.Encode();
    //setstate should be alone and immediate.  send directly
    mySE->GetPilot()->QueueDestinyUpdate(&state, false, true);   // consumed
    mySE->GetPilot()->SetStateSent(true);
}
