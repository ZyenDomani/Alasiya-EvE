/**
 * StressTestMgr.cpp
 *      this class is for stress-testing server processing using temp NPC ships
 *      it will also enable verification of npc systems (creation, positioning, movement and ai logic/methods)
 *  this manager will:
 *      use temporary itemIDs upon creation to avoid saves and other db hits.  this keeps db out of test
 *      create and maintain up to 2000 ships over multiple bubbles, either random points or belts/gates
 *      switch fleet's mode based on command (orbit, swarm, warp, combat, follow, random)
 *      handle all fleet movement and directions
 *      remove all fleet ships on command (clear)
 *      use existing class methods for all movement and combat (including new bump mechanics)
 *
 * @Author:     Allan
 * @Version:    0.83
 * @AI Version: 0.57
 * @Date:       20Nov26
 */

#include <fstream>
#include <cstdio>
#include <iomanip>

#include "Client.h"
#include "Profiler.h"
#include "StressTestMgr.h"
#include "system/BallPark.h"
#include "system/SystemBubble.h"
#include "system/SystemManager.h"

StressTestMgr::StressTestMgr() {
    WriteStatusHtml();
}

StressTestMgr::~StressTestMgr() {
    m_fleets.clear();
    WriteStatusHtml();
}

void StressTestMgr::Process() {
    if (m_fleets.empty())
        return;

    for (auto itr = m_fleets.begin(); itr != m_fleets.end(); ) {
        StressFleet& fleet = itr->second;

        // Check TTL expiration if enabled
        if (fleet.ttlTimer.Enabled() && fleet.ttlTimer.Check(false)) {
            ClearFleet(fleet);
            itr = m_fleets.erase(itr);
            continue;
        }

        if (fleet.battleTimer.Enabled() and fleet.battleTimer.Check(false)) {
            fleet.battleTimer.Disable();
            SetMode(itr->first, Mode::Combat);
        }

        // Prune dead ships (O(1) swap-and-pop) and tally active count
        size_t totalLive = 0;
        for (auto& gPair : fleet.groups) {
            auto& vec = gPair.second.entities;
            for (size_t i = 0; i < vec.size(); ) {
                if (vec[i] == nullptr || vec[i]->IsDead()) {
                    ++gPair.second.losses;
                    vec[i] = vec.back();
                    vec.pop_back();

                    if (fleet.reinforce && fleet.pSystem != nullptr) {
                        // Spawn a random replacement rat for this faction and warp onto grid
                        SpawnReinforcement(fleet, gPair.second, itr->first);
                    }
                } else {
                    ++i;
                }
            }
            totalLive += vec.size();
        }

        if (totalLive == 0 || fleet.mode == Mode::Idle) {
            ++itr;
            continue;
        }

        // Process ~10% of the fleet per 1Hz tick to avoid single-frame spikes
        const size_t batchSize = std::max<size_t>(1, totalLive / 10);
        ProcessFleetBatch(fleet, batchSize);

        ++itr;
    }

    // Refresh HTML dashboard every 5 seconds while fleets are active
    if (m_htmlTimer.Check())
        WriteStatusHtml();
}

void StressTestMgr::Battle(SystemManager* pSystem, SystemBubble* pBubble, uint8 fleets/*3*/, uint8 ships/*30*/) {
    if ((pSystem == nullptr) or (pBubble == nullptr) or (fleets < 2) or (ships == 0))
        return;

    StressFleet& fleet = m_fleets[pBubble->GetID()];

    // Top up any existing faction groups that are below <ships>
    for (auto& cur : fleet.groups) {
        StressGroup& group = cur.second;
        group.mode = Mode::Combat;
        const uint8 curSize = static_cast<uint8>(group.entities.size());
        if (curSize >= ships)
            continue;
        Spawn(pSystem, pBubble, ships - curSize, group.factionID);
    }

    const uint8 maxFactions = static_cast<uint16>(sizeof(kBattleFactions) / sizeof(kBattleFactions[0]));
    if (fleets > maxFactions)
        fleets = maxFactions;

    const uint32 numPool = sizeof(kBattleFactions) / sizeof(kBattleFactions[0]);

    uint16 attempts = 0;
    while (fleet.groups.size() < fleets && attempts < 32) {
        ++attempts;
        const uint32 candFaction = kBattleFactions[MakeRandomUInt(0, numPool - 1)];
        if (fleet.groups.find(candFaction) != fleet.groups.end())
            continue; // already in this battle—pick a distinct opposing faction

        Spawn(pSystem, pBubble, ships, candFaction);
    }

    fleet.battleTimer.Start(60 * EvE::Timer::Second);
}

void StressTestMgr::Spawn(SystemManager* pSystem, SystemBubble* pBubble, uint8 count, uint32 factionID) {
    if ((pSystem == nullptr) or (pBubble == nullptr))
        return; // continue

    if (!IsFactionID(factionID))
        factionID = sDataMgr.GetRandomRatFactionID();
    if (count < 1)
        count = 100;

    const uint32 corpID = sDataMgr.GetFactionCorp(factionID);
    FactionData data;
        data.allianceID    = factionID;
        data.corporationID = corpID;
        data.factionID     = factionID;
        data.ownerID       = corpID;

    const Vector3d centerPt = pBubble->GetCenter();

    // Create or append to this bubble's StressFleet
    StressFleet& fleet = m_fleets[pBubble->GetID()];
    fleet.pSystem     = pSystem;
    fleet.systemID    = pSystem->GetID();
    fleet.bubbleID    = pBubble->GetID();
    fleet.anchorPoint = centerPt;
    fleet.startTime   = GetFileTimeNow();
    fleet.isNPC       = true;

    StressGroup& group = fleet.groups[factionID];
    group.factionID = factionID;
    group.mode = fleet.mode;
    group.entities.reserve(group.entities.size() + count);

    for (uint16 i = 0; i < count; ++i) {
        uint16 spawnTypeID = sDataMgr.GetRandFactionRat(factionID);

        // Scatter landing points around bubble center
        Vector3d destPt = centerPt;
        destPt.MakeRandomPointOnSphereLayer(25000, 50000);

        NPC* pNPC = SpawnNPC(pSystem, pBubble, destPt, spawnTypeID, data, true);
        if (pNPC != nullptr) {
            pNPC->GetAI()->SetStress(Mode::Idle);
            group.entities.push_back(pNPC);
            ++group.spawnedCount;
        }
    }

    // update status page with new fleet data
    WriteStatusHtml();
    // start status update timer
    m_htmlTimer.Start(5 * EvE::Timer::Second);
}

NPC* StressTestMgr::SpawnNPC(SystemManager* pSystem, SystemBubble* pBubble, const Vector3d& spawnPt,
                             uint16 typeID, FactionData& data, bool warpIn/*false*/)
{
    if ((pSystem == nullptr) or (pBubble == nullptr))
        return nullptr;

    Vector3d startPos = spawnPt;
    if (warpIn) {
        // Offset 1.0 AU away along a random unit vector so the fleet warps onto the grid
        Vector3d dir(MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f), MakeRandomFloat(-1.0f, 1.0f));
        dir.Normalize();
        startPos += (dir * ONE_AU_IN_METERS);
    }

    ItemData idata(typeID, data.ownerID, pSystem->GetID(), flagAutoFit, "", startPos, "StressNPC");
    InventoryItemRef iRef = sItemFactory.SpawnTempItem(idata);
    if (iRef.get() == nullptr) {
        sLog.Error("StressTestMgr", "SpawnNPC: Failed to spawn temp item for typeID %u.", typeID);
        return nullptr;
    }

    NPC* pNPC = new NPC(iRef, *(pSystem->GetServiceMgr()), pSystem, data);
    if (pNPC == nullptr)
        return nullptr;

    if (!pNPC->Load()) {
        sLog.Error("StressTestMgr", "SpawnNPC: Failed to load NPC data for typeID %u.", typeID);
        SafeDelete(pNPC);
        return nullptr;
    }

    if (warpIn and (pBubble != nullptr)) {
        if (!pNPC->WarpTo(pBubble, spawnPt, (MakeRandomInt(-5, 10) * 1000))) {
            SafeDelete(pNPC);
            return nullptr;
        }
    } else {
        pSystem->AddNPC(pNPC);
    }

    return pNPC;
}

SpaceEntity* StressTestMgr::GetEnemyTarget(uint32 bubbleID, uint32 myFactionID) const
{
    auto fItr = m_fleets.find(bubbleID);
    if (fItr == m_fleets.end())
        return nullptr;

    const StressFleet& fleet = fItr->second;
    std::vector<const std::vector<SpaceEntity*>*> enemyPools;
    enemyPools.reserve(fleet.groups.size());

    for (const auto& gPair : fleet.groups) {
        if (gPair.first != myFactionID && !gPair.second.entities.empty()) {
            enemyPools.push_back(&gPair.second.entities);
        }
    }

    if (enemyPools.empty())
        return nullptr;

    const auto& pool = *enemyPools[MakeRandomUInt(0, static_cast<uint32>(enemyPools.size() - 1))];
    const size_t sz = pool.size();

    // Fast random probe (up to 8 attempts)
    for (size_t attempt = 0; attempt < 8; ++attempt) {
        SpaceEntity* pCandidate = pool[MakeRandomUInt(0, static_cast<uint32>(sz - 1))];
        if (pCandidate != nullptr && !pCandidate->IsDead() && pCandidate->SysBubble() != nullptr) {
            return pCandidate;
        }
    }

    // Linear fallback when most of the opposing group is already dead
    for (SpaceEntity* pCandidate : pool) {
        if (pCandidate != nullptr && !pCandidate->IsDead() && pCandidate->SysBubble() != nullptr) {
            return pCandidate;
        }
    }

    return nullptr;
}

void StressTestMgr::SetTTL(uint32 time) {
    for (auto itr = m_fleets.begin(); itr != m_fleets.end(); ) {
        StressFleet& fleet = itr->second;
        fleet.ttlTimer.Start(time * EvE::Time::Second);
    }
}

void StressTestMgr::ClearFleet(StressFleet& fleet) {
    if (fleet.pSystem != nullptr)
        fleet.pSystem->ClearStressWarps();

    // Pass 1: Disengage AI & target locks while all pointers are still valid
    for (auto& gPair : fleet.groups) {
        for (SpaceEntity* pSE : gPair.second.entities) {
            if (pSE == nullptr)
                continue;
            if (pSE->IsNPCSE())
                pSE->GetNPCSE()->GetAI()->SetMode(Mode::Idle);
            if (pSE->TargetMgr() != nullptr)
                pSE->TargetMgr()->ClearTargets();
        }
    }

    // Pass 2: Unregister from SystemManager / BubbleManager & delete
    for (auto& gPair : fleet.groups) {
        for (SpaceEntity* pSE : gPair.second.entities) {
            if (pSE == nullptr)
                continue;
            if (fleet.pSystem != nullptr and pSE->IsNPCSE()) {
                fleet.pSystem->RemoveNPC(static_cast<NPC*>(pSE));
            } else {
                pSE->Delete();
            }
            SafeDelete(pSE);
        }
        gPair.second.entities.clear();
    }
    fleet.groups.clear();
}

// .stresstest clear (Current Bubble or Current System):
//      • Clears only the active test fleet in the GM's current bubble (pClient->GetShipSE()->SysBubble()->GetID())—or if the GM isn't in an active test bubble, clears all test fleets in pClient->SystemMgr().
void StressTestMgr::Clear(uint32 bubbleID) {
    auto itr = m_fleets.find(bubbleID);
    if (itr == m_fleets.end())
        return;

    ClearFleet(itr->second);
    m_fleets.erase(itr);

    WriteStatusHtml();
    // refresh dashboard to show remaining active fleets
    m_htmlTimer.Disable();
}

void StressTestMgr::ClearAll() {
    for (auto& pair : m_fleets)
        ClearFleet(pair.second);

    m_fleets.clear();
    // refresh dashboard to show 0 active fleets
    WriteStatusHtml();
    m_htmlTimer.Disable();
}

/*
void StressTestMgr::SetMode(uint32 bubbleID, uint8 mode, SpaceEntity* pAnchorSE)
{
    if (bubbleID == 0) {
        for (auto& fPair : m_fleets) {
            SetFleetMode(fPair.second, mode, pAnchorSE);
        }
    } else {
        auto itr = m_fleets.find(bubbleID);
        if (itr != m_fleets.end()) {
            SetFleetMode(itr->second, mode, pAnchorSE);
        }
    }

    WriteStatusHtml();
    m_htmlTimer.Disable();
}*/

uint8 StressTestMgr::GetMode(uint32 bubbleID) {
    auto itr = m_fleets.find(bubbleID);
    if (itr == m_fleets.end())
        return Mode::Invalid;

    StressFleet& fleet = itr->second;
    return fleet.mode;
}

void StressTestMgr::SetMode(uint32 bubbleID, uint8 mode, SpaceEntity* pAnchorSE /*nullptr*/) {
    auto itr = m_fleets.find(bubbleID);
    if (itr == m_fleets.end())
        return;

    StressFleet& fleet = itr->second;
    fleet.mode   = mode;
    fleet.cursor = 0;

    if (fleet.groups.empty())
        return;

    if (pAnchorSE == nullptr) {
        // anchor wasnt sent.  find live ship in this bubble
        auto itr = fleet.groups.begin();
        StressGroup& group = itr->second;
        for (uint32 attempt = 0; attempt < group.entities.size(); ++attempt) {
            SpaceEntity* pCanidate = group.entities[MakeRandomUInt(0, static_cast<uint32>(group.entities.size() - 1))];
            if ((pCanidate != nullptr) and (!pCanidate->IsDead()) and (pCanidate->SysBubble() != nullptr)) {
                pAnchorSE = pCanidate;
                break;
            }
        }

        if (pAnchorSE == nullptr) {
            // anchor still wasnt sent.  fall back to ?
            SystemBubble* pBubble = sBubbleMgr.FindBubbleByID(bubbleID);
            if (pBubble != nullptr)
                pAnchorSE = pBubble->GetRandomEntity();
        }
    }

    fleet.anchorPoint = pAnchorSE->GetPosition();

    if (mode == Mode::Idle) {
        for (auto& gPair : fleet.groups) {
            gPair.second.mode = mode;
            for (SpaceEntity* pSE : gPair.second.entities) {
                if (pSE != nullptr && pSE->GetMoveData() != nullptr and (pSE->SysBubble() != nullptr)) {
                    NPC* pNPC = pSE->GetNPCSE();
                    if ((pNPC != nullptr))
                        pNPC->GetAI()->SetMode(mode);
                }
            }
        }
        WriteStatusHtml();
        m_htmlTimer.Disable();
        return;
    }

    for (auto& gPair : fleet.groups) {
        StressGroup& group = gPair.second;
        group.mode = mode;

        for (size_t i = 0; i < group.entities.size(); ++i) {
            SpaceEntity* pSE = group.entities[i];
            if (pSE == nullptr || pSE->IsDead())
                continue;

            NPC* pNPC = pSE->GetNPCSE();
            if (pNPC == nullptr)
                continue;

            uint8 eMode = mode;
            if (mode == Mode::Random)
                eMode = static_cast<uint8>(MakeRandomUInt(Mode::Orbit, Mode::Follow));

            SpaceEntity* pTargetSE = pAnchorSE;
            if ((eMode == Mode::Combat) or (eMode == Mode::Orbit)) {
                pTargetSE = GetEnemyTarget(bubbleID, group.factionID);
            } else if (eMode == Mode::Follow) {
                // this will set given target to first npc, then each subsequent will follow the previous
                pTargetSE = (i > 0) ? group.entities[i - 1] : pAnchorSE;
                if ((pTargetSE == pAnchorSE) and pTargetSE->IsNPCSE()) {
                    pTargetSE->GetNPCSE()->GetAI()->SetRandom();
                    continue;
                }
            }

            pNPC->GetAI()->SetMode(eMode, pTargetSE);
        }
    }

    // Activate status update timer and update status page
    m_htmlTimer.Start(5 * EvE::Timer::Second);
    WriteStatusHtml();
}

void StressTestMgr::SpawnReinforcement(StressFleet& fleet, StressGroup& group, uint32 bubbleID) {
    SystemManager* pSystem = fleet.pSystem;
    if (pSystem == nullptr)
        return;

    SystemBubble* pBubble = sBubbleMgr.FindBubbleByID(bubbleID);
    if (pBubble == nullptr)
        return;

    const uint32 factionID = group.factionID;
    const uint32 corpID    = sDataMgr.GetFactionCorp(factionID);

    FactionData data;
    data.allianceID    = factionID;
    data.corporationID = corpID;
    data.factionID     = factionID;
    data.ownerID       = corpID;

    Vector3d destPt = fleet.anchorPoint;
    destPt.MakeRandomPointOnSphereLayer(2500.0, 15000.0);

    const uint16 spawnTypeID = sDataMgr.GetRandFactionRat(factionID);
    NPC* pNPC = SpawnNPC(pSystem, pBubble, destPt, spawnTypeID, data, true);
    if (pNPC != nullptr) {
        if (!pNPC->Load()) {
            pNPC->Delete();
            return;
        }

        pNPC->GetAI()->SetStress(Mode::Idle);
        group.entities.push_back(pNPC);
        //++group.spawnedCount;
        ++group.reinforcements;
    }
}

void StressTestMgr::ProcessFleetBatch(StressFleet& fleet, size_t batchSize) {
    if (fleet.pSystem == nullptr || fleet.groups.empty() || fleet.mode == Mode::Idle)
        return;

    std::vector<StressGroup*> activeGroups;
    activeGroups.reserve(fleet.groups.size());
    size_t totalEntities = 0;
    for (auto& gPair : fleet.groups) {
        if (!gPair.second.entities.empty()) {
            activeGroups.push_back(&gPair.second);
            totalEntities += gPair.second.entities.size();
        }
    }

    if (totalEntities == 0)
        return;

    if (fleet.cursor >= totalEntities)
        fleet.cursor = 0;

    SystemBubble* pBubble = sBubbleMgr.FindBubbleByID(fleet.bubbleID);
    SpaceEntity* pAnchorSE = (pBubble != nullptr) ? pBubble->GetRandomEntity() : nullptr;

    for (size_t step = 0; step < batchSize; ++step) {
        size_t idx = (fleet.cursor + step) % totalEntities;

        StressGroup* pMyGroup = nullptr;
        SpaceEntity* pSE      = nullptr;
        for (StressGroup* pGrp : activeGroups) {
            if (idx < pGrp->entities.size()) {
                pMyGroup = pGrp;
                pSE      = pGrp->entities[idx];
                break;
            }
            idx -= pGrp->entities.size();
        }

        if (pSE == nullptr || pSE->IsDead() || pSE->SysBubble() == nullptr || !pSE->IsNPCSE())
            continue;

        MoveData* mData = pSE->GetMoveData();
        if (mData == nullptr || mData->GetBallMode() == Ball::Mode::WARP)
            continue;

        NPC* pNPC = static_cast<NPC*>(pSE);
        NPCAI* pAI = pNPC->GetAI();
        if (pAI == nullptr)
            continue;

        // 200 km leash: prevent any test ship from drifting outside the 250 km bubble and spawning stray bubbles
        const Vector3d delta = pSE->GetPosition() - fleet.anchorPoint;
        if (delta.LengthSq() > 40000000000.0) {
            mData->SetTargetPoint(fleet.anchorPoint);
            BallPark::GotoPoint(mData);
            // this will need to update it's ai
            continue;
        }

        uint8 activeMode = fleet.mode;
        if (activeMode == Mode::Random)
            activeMode = static_cast<uint8>(MakeRandomUInt(Mode::Orbit, Mode::Combat));

        switch (activeMode) {
            case Mode::Orbit:
            case Mode::Swarm: {
                // Re-issue Orbit/Swarm only if the ship halted or lost its anchor
                if (!mData->IsMoving() || mData->GetTargetSE() == nullptr)
                    pAI->SetMode(activeMode, pAnchorSE);
            } break;

            case Mode::Follow: {
                if (!mData->IsMoving() || mData->GetTargetSE() == nullptr) {
                    SpaceEntity* pLead = (pAnchorSE != nullptr && pAnchorSE != pSE) ? pAnchorSE : nullptr;
                    pAI->SetMode(Mode::Follow, pLead);
                }
            } break;

            case Mode::Warp: {
                // Grid-local closed-form reposition warp within the active test bubble (30km - 120km)
                pAI->SetMode(Mode::Warp, nullptr);
            } break;

            case Mode::Combat: {
                if (activeGroups.size() < 2)
                    break;

                // Only pick a new target if this ship currently has no locked/locking target
                if (pNPC->TargetMgr()->HasNoTargets()) {
                    SpaceEntity* pEnemy = GetEnemyTarget(fleet.bubbleID, pMyGroup->factionID);
                    if (pEnemy != nullptr)
                        pAI->SetMode(Mode::Combat, pEnemy);
                }
            } break;
        }
    }

    fleet.cursor = static_cast<uint32>((fleet.cursor + batchSize) % totalEntities);
}

void StressTestMgr::Status(Client* pClient) {
    WriteStatusHtml();
    pClient->SendInfoModalMsg(
        "<b>Alasiya-EvE StressTest Dashboard Ready</b><br><br>"
        "Click below to open in the In-Game Browser:<br>"
        "<a href=\"http://192.168.1.3/stressdata.html\">Open StressTest Live Monitor</a><br>"
        "<a href=\"http://192.168.1.3/staticdata.html\">Open StaticData Report</a><br>"
        "<a href=\"http://192.168.1.3/missiondata.html\">Open MissionData Report</a>"
    );
}

void StressTestMgr::WriteStatusHtml() {
    const std::string finalPath = sConfig.files.StressHtmlPath; // e.g. "/var/www/html/stresstest.html"
    if (finalPath.empty())
        return;

    const std::string tmpPath = finalPath + ".tmp";
    std::ofstream out(tmpPath.c_str(), std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        sLog.Error("StressTestMgr", "WriteStatusHtml: Unable to open %s for writing.", tmpPath.c_str());
        return;
    }

    // Collect and sort active fleets by (systemID, bubbleID)
    std::vector<const StressFleet*> sortedFleets;
    sortedFleets.reserve(m_fleets.size());
    for (const auto& pair : m_fleets)
        sortedFleets.push_back(&pair.second);

    std::sort(sortedFleets.begin(), sortedFleets.end(),
              [](const StressFleet* a, const StressFleet* b) {
                  if (a->systemID != b->systemID)
                      return a->systemID < b->systemID;
                  return a->bubbleID < b->bubbleID;
              });

    out << std::fixed << std::setprecision(2) << "<!DOCTYPE html><html><head><meta charset='utf-8'>\n"
    << "<meta http-equiv='refresh' content='5'>\n"
    << "<title>Alasiya-EvE StressTest Monitor</title>\n"
    << "<style>\n"
    << "body{background:#0b0e11;color:#cfd8dc;font-family:Consolas,monospace;font-size:12px;margin:12px;}\n"
    << "h2{color:#4fc3f7;border-bottom:1px solid #263238;padding-bottom:4px;margin:10px 0 6px;}\n"
    << "table{width:100%;border-collapse:collapse;margin-bottom:14px;}\n"
    << "th{background:#161d24;color:#81d4fa;text-align:left;padding:6px;border:1px solid #263238;}\n"
    << "td{padding:5px 6px;border:1px solid #1c252c;}\n"
    << "tr:nth-child(even){background:#10151a;}\n"
    << ".win{color:#66bb6a;font-weight:bold;} .warn{color:#ffa726;} .bad{color:#ef5350;}\n"
    << "</style></head><body>\n";

    // Top Profiler Telemetry Banner
    out << "<h2>Alasiya-EvE :: StressTest Live Monitor</h2>\n"
    << "<table><tr>\n"
    << "<th>Active Bubbles</th><th>EntityMgr Avg/Hi</th><th>SystemMgr Avg/Hi</th>"
    << "<th>Bubbles Avg/Hi</th><th>BallPark Avg/Hi</th><th>NPC AI Avg/Hi</th>"
    << "</tr><tr>\n"
    << "<td>" << sortedFleets.size() << "</td>\n"
    << "<td>" << sProfiler.GetAvg(Profile::Type::entityS) << " / " << sProfiler.GetHi(Profile::Type::entityS) << " us</td>\n"
    << "<td>" << sProfiler.GetAvg(Profile::Type::system)  << " / " << sProfiler.GetHi(Profile::Type::system)  << " us</td>\n"
    << "<td>" << sProfiler.GetAvg(Profile::Type::bubbles) << " / " << sProfiler.GetHi(Profile::Type::bubbles) << " us</td>\n"
    << "<td>" << sProfiler.GetAvg(Profile::Type::destiny) << " / " << sProfiler.GetHi(Profile::Type::destiny) << " us</td>\n"
    << "<td>" << sProfiler.GetAvg(Profile::Type::npc)     << " / " << sProfiler.GetHi(Profile::Type::npc)     << " us</td>\n"
    << "</tr></table>\n";

    // Active Theaters Sorted by systemID : bubbleID
    out << "<h2>Active Test Bubbles (Sorted by SystemID : BubbleID)</h2>\n"
    << "<table><tr>\n"
    << "<th>System : Bubble</th><th>System Name</th><th>Mode</th><th>Entity Type</th>"
    << "<th>Live / Spawned</th><th>Pending Warp-Ins</th><th>Wrecks</th><th>Uptime</th>"
    << "</tr>\n";

    const int64 now = GetFileTimeNow();
    for (const StressFleet* pFleet : sortedFleets) {
        uint32 liveTotal = 0;
        uint32 spawnedTotal = 0;
        for (const auto& gPair : pFleet->groups) {
            liveTotal    += static_cast<uint32>(gPair.second.entities.size());
            spawnedTotal += gPair.second.spawnedCount;
        }

        uint32 wreckCount = 0;
        SystemBubble* pBubble = sBubbleMgr.FindBubbleByID(pFleet->bubbleID);
        if (pBubble != nullptr) {
            std::map<uint32, SpaceEntity*> dynMap;
            pBubble->GetEntities(dynMap);
            for (const auto& ePair : dynMap) {
                if (ePair.second != nullptr && ePair.second->IsWreckSE())
                    ++wreckCount;
            }
        }

        const uint32 pendingWarps = (pFleet->pSystem != nullptr) ? pFleet->pSystem->GetPendingWarpCount() : 0;
        const int64 elapsedSec = (now - pFleet->startTime) / EvE::Time::Second;
        const char* sysName = (pFleet->pSystem != nullptr) ? pFleet->pSystem->GetName() : "Unknown";

        out << "<tr>"
        << "<td>" << pFleet->systemID << " : " << pFleet->bubbleID << "</td>"
        << "<td>" << sysName << "</td>"
        << "<td>" << GetModeName(pFleet->mode) << "</td>"
        << "<td>" << (pFleet->isNPC ? "NPC" : "ShipSE") << "</td>"
        << "<td>" << liveTotal << " / " << spawnedTotal << "</td>"
        << "<td>" << pendingWarps << "</td>"
        << "<td>" << wreckCount << "</td>"
        << "<td>" << elapsedSec << "s</td>"
        << "</tr>\n";
    }
    out << "</table>\n";

    // Live Fleet Telemetry & AI State Breakdown
    out << "<h2>Live Fleet Telemetry (AI States, Targeting, Movement &amp; Ball::Mode)</h2>\n"
    << "<table><tr>\n"
    << "<th>System : Bubble</th><th>Engaged / Chasing / Idle</th><th>Locked Targets</th>"
    << "<th>Moving / Halted</th><th>Avg Speed</th><th>BallModes (Orbit / Follow / Warp / Stop)</th>"
    << "</tr>\n";

    for (const StressFleet* pFleet : sortedFleets) {
        uint32 aiIdle = 0, aiChasing = 0, aiEngaged = 0;
        uint32 lockedCount = 0, movingCount = 0, haltedCount = 0;
        uint32 modeOrbit = 0, modeFollow = 0, modeWarp = 0, modeStop = 0;
        double totalSpeed = 0.0;
        uint32 aliveShips = 0;

        for (const auto& gPair : pFleet->groups) {
            for (SpaceEntity* pSE : gPair.second.entities) {
                if (pSE == nullptr || pSE->IsDead() || pSE->SysBubble() == nullptr)
                    continue;

                ++aliveShips;
                if (pSE->TargetMgr() != nullptr && !pSE->TargetMgr()->HasNoTargets())
                    ++lockedCount;

                const MoveData* mData = pSE->GetMoveData();
                if (mData != nullptr) {
                    const double spd = mData->GetVelocity().Length();
                    totalSpeed += spd;
                    if (spd > 1.0) ++movingCount;
                    else           ++haltedCount;

                    switch (mData->GetBallMode()) {
                        case Ball::Mode::ORBIT:  ++modeOrbit;  break;
                        case Ball::Mode::FOLLOW: ++modeFollow; break;
                        case Ball::Mode::WARP:   ++modeWarp;   break;
                        case Ball::Mode::STOP:   ++modeStop;   break;
                        default: break;
                    }
                }

                const NPC* pNPC = pSE->GetNPCSE();
                if (pNPC != nullptr && pNPC->GetAI() != nullptr) {
                    switch (pNPC->GetAI()->GetState()) {
                        case NPCAI::State::Engaged:   ++aiEngaged; break;
                        case NPCAI::State::Chasing:
                        case NPCAI::State::Following:
                        case NPCAI::State::Delay:     ++aiChasing; break;
                        case NPCAI::State::Idle:
                        case NPCAI::State::Wandering: ++aiIdle;    break;
                        default: break;
                    }
                }
            }
        }

        const double avgSpeed = (aliveShips > 0) ? (totalSpeed / aliveShips) : 0.0;
        out << "<tr>"
        << "<td>" << pFleet->systemID << " : " << pFleet->bubbleID << "</td>"
        << "<td><span class='win'>" << aiEngaged << "</span> / <span class='warn'>" << aiChasing << "</span> / " << aiIdle << "</td>"
        << "<td>" << lockedCount << " / " << aliveShips << "</td>"
        << "<td>" << movingCount << " / " << haltedCount << "</td>"
        << "<td>" << avgSpeed << " m/s</td>"
        << "<td>" << modeOrbit << " / " << modeFollow << " / " << modeWarp << " / " << modeStop << "</td>"
        << "</tr>\n";
    }
    out << "</table>\n";

    // Faction Combat Breakdown
    out << "<h2>Faction Group Breakdown &amp; Combat Metrics</h2>"
    << "<table><tr>"
    << "<th>System : Bubble</th><th>Faction</th><th>Group Mode</th>"
    << "<th>Live / Spawned</th><th>Kills</th><th>Losses</th><th>Reinforcements</th><th>Shots</th><th>Missiles</th><th>Status</th>"
    << "</tr>\n";

    for (const StressFleet* pFleet : sortedFleets) {
        // Determine leading (or tied) faction(s) by highest (kills - losses) count in this bubble
        uint32 leadFactionID = 0;
        int32 highScore = INT32_MIN;
        uint8 leaders = 0;
        bool combat = (pFleet->mode == Mode::Combat);
        if (combat and (pFleet->groups.size() > 1)) {
            for (const auto& gPair : pFleet->groups) {
                // score each faction by (kills - losses)
                const StressGroup& group = gPair.second;
                if (group.entities.empty() or (group.kills < 1))
                    continue;

                const int32 curScore = group.kills - group.losses;
                // compare scores to determine 'winning' faction
                if (curScore > highScore) {
                    highScore = curScore;
                    leaders = 1;
                } else if (curScore == highScore) {
                    ++leaders;
                }
            }
        }

        for (const auto& gPair : pFleet->groups) {
            const StressGroup& group = gPair.second;
            const int32 curScore = group.kills - group.losses;
            const bool isTop = (combat and (leaders > 0) and !group.entities.empty() and (group.kills >= 1) and (curScore == highScore));
            const bool isTied = (isTop and (leaders > 1));

            out << "<tr>\n"
            << "<td>" << pFleet->systemID << " : " << pFleet->bubbleID << "</td>"
            << "<td>" << sDataMgr.GetFactionName(group.factionID) << "</td>"
            << "<td>" << GetModeName(group.mode) << "</td>"
            << "<td>" << group.entities.size() << " / " << group.spawnedCount << "</td>"
            << "<td>" << group.kills << "</td>"
            << "<td>" << group.losses << "</td>"
            << "<td>" << group.reinforcements << "</td>"
            << "<td>" << group.shotsFired << "</td>"
            << "<td>" << group.missilesFired << "</td>"
            << "<td class='" << (isTied ? "warn" : (isTop ? "win" : "")) << "'>";

            if (!combat) {
                out << "WAITING";
            } else if (group.entities.empty()) {
                out << "WIPED";
            } else if (isTied) {
                out << "TIED (" << std::to_string(highScore) << ")";
            } else if (isTop) {
                out << "LEADING (" << std::to_string(highScore) << ")";
            } else {
                out << "ACTIVE";
            }

            out << "</td></tr>\n";
        }
    }

    out << "</table></body></html>\n";
    out.close();

    std::rename(tmpPath.c_str(), finalPath.c_str());
}

std::string StressTestMgr::GetModeName(uint8 mode) {
    switch (mode) {
        case 1:  return "Idle";   //Idle
        case 2:  return "Orbit";  //Orbit
        case 3:  return "Swarm";  //Swarm
        case 4:  return "Warp";   //Warp
        case 5:  return "Combat"; //Combat
        case 6:  return "Follow"; //Follow
        case 7:  return "Random"; //Random
        default: return "Invalid";
    }
}
