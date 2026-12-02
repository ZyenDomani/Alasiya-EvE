
 /**
  * @name MissionDataMgr.cpp
  *   memory object caching system for managing and saving ingame data specific to missions
  *
  * @Author:        Allan
  * @date:      24 June 2018
  * @update:    02 March 2025
  *
  * @note:  MemMgmt data:
  *     no leaks with 0 clients - 12Mar23
  */

#include <fstream>
#include <cstdio>
#include <iomanip>

#include "../EVEServerConfig.h"

#include "Client.h"
#include "EntityMgr.h"
#include "agents/Agent.h"
#include "agents/AgentMgrService.h"
#include "database/EVEDBUtils.h"
#include "missions/MissionDataMgr.h"
#include "inventory/ItemFactory.h"

MissionDataMgr::MissionDataMgr()
 : KillPNG(nullptr),
 MiningPNG(nullptr),
 CourierPNG(nullptr)
{
}

MissionDataMgr::~MissionDataMgr() {
    PyDecRef(KillPNG);
    PyDecRef(TalkPNG);
    PyDecRef(SmashPNG);
    PyDecRef(MiningPNG);
    PyDecRef(CourierPNG);
    PyDecRef(InteractPNG);
}

void MissionDataMgr::Clear() {
    for (auto &cur : m_offers) {
        PyRep* pbmk = cur.second.bookmarks;
        cur.second.bookmarks = nullptr;
        PySafeDecRef(pbmk);
    }
    for (auto &cur : m_xoffers) {
        PyRep* pbmk = cur.second.bookmarks;
        cur.second.bookmarks = nullptr;
        PySafeDecRef(pbmk);
    }

    m_names.clear();
    m_offers.clear();
    m_mining.clear();
    m_courier.clear();
    m_xoffers.clear();
    m_missions.clear();
}

int MissionDataMgr::Initialize() {
    sLog.Blue("   MissionDataMgr", "Mission Data Manager Initialized.");
    Populate();
    CreateStatusPage();
    return 1;
}

void MissionDataMgr::CreateStatusPage()
{
    const std::string finalPath = sConfig.files.MissionHtmlPath;
    const std::string tmpPath   = finalPath + ".tmp";

    std::ofstream out(tmpPath.c_str(), std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        sLog.Error("MissionDataMgr", "CreateStatusPage: Unable to open %s for writing.", tmpPath.c_str());
        return;
    }

    auto getTypeName = [](uint8 t) -> const char* {
        switch (t) {
            case Mission::Type::Tutorial:   return "Tutorial";
            case Mission::Type::Encounter:  return "Encounter";
            case Mission::Type::Courier:    return "Courier";
            case Mission::Type::Trade:      return "Trade";
            case Mission::Type::Mining:     return "Mining";
            case Mission::Type::Research:   return "Research";
            case Mission::Type::Data:       return "Data";
            case Mission::Type::Storyline:  return "Storyline";
            case Mission::Type::Cosmos:     return "Cosmos";
            case Mission::Type::Arc:        return "Epic Arc";
            case Mission::Type::Anomic:     return "Anomic";
            case Mission::Type::Burner:     return "Burner";
            case Mission::Type::Circle:     return "Circle";
            case Mission::Type::Career:     return "Career";
            default:                        return "Invalid";
        }
    };

    auto getStateName = [](uint8 s) -> const char* {
        switch (s) {
            case Mission::State::Allocated: return "Allocated";
            case Mission::State::Offered:   return "Offered";
            case Mission::State::Accepted:  return "Accepted";
            case Mission::State::Failed:    return "Failed";
            case Mission::State::Completed: return "Completed";
            case Mission::State::Rejected:  return "Rejected";
            case Mission::State::Defered:   return "Defered";
            case Mission::State::Expired:   return "Expired";
            default:                        return "Unknown";
        }
    };

    out << "<!DOCTYPE html><html><head><meta charset='utf-8'>\n"
        << "<title>Alasiya-EvE MissionDataMgr Report</title>\n"
        << "<style>\n"
        << "body{background:#0b0e11;color:#cfd8dc;font-family:Consolas,monospace;font-size:12px;margin:14px;}\n"
        << "h2{color:#4fc3f7;border-bottom:1px solid #263238;padding-bottom:4px;}\n"
        << "table{width:100%;border-collapse:collapse;margin-bottom:16px;}\n"
        << "th{background:#161d24;color:#81d4fa;text-align:left;padding:6px;border:1px solid #263238;}\n"
        << "td{padding:5px 6px;border:1px solid #1c252c;}\n"
        << "tr:nth-child(even){background:#10151a;}\n"
        << ".tot{background:#161d24 !important;font-weight:bold;color:#81d4fa;}\n"
        << "</style></head><body>\n";

    // Table 1: Loaded Static Mission Matrix (Level 1..5)
    out << "<h2>Alasiya-EvE :: Loaded Static Missions)</h2>\n"
        << "<table><tr>\n"
        << "<th>Level</th><th>Courier</th><th>Courier Imp</th><th>Mining</th>"
        << "<th>Encounter</th><th>Encounter Imp</th><th>Generic</th><th>Generic Imp</th><th>Row Total</th>"
        << "</tr>\n";

    size_t colTotals[7] = { 0, 0, 0, 0, 0, 0, 0 };
    for (uint8 lvl = 1; lvl <= 5; ++lvl) {
        const size_t c0 = m_courier.count(lvl);
        const size_t c1 = m_courierImp.count(lvl);
        const size_t c2 = m_mining.count(lvl);
        const size_t c3 = m_encounter.count(lvl);
        const size_t c4 = m_encounterImp.count(lvl);
        const size_t c5 = m_missions.count(lvl);
        const size_t c6 = m_missionsImp.count(lvl);
        const size_t rowSum = c0 + c1 + c2 + c3 + c4 + c5 + c6;

        colTotals[0] += c0; colTotals[1] += c1; colTotals[2] += c2;
        colTotals[3] += c3; colTotals[4] += c4; colTotals[5] += c5; colTotals[6] += c6;

        out << "<tr><td>Level " << static_cast<uint32>(lvl) << "</td>"
            << "<td>" << c0 << "</td><td>" << c1 << "</td><td>" << c2 << "</td>"
            << "<td>" << c3 << "</td><td>" << c4 << "</td><td>" << c5 << "</td>"
            << "<td>" << c6 << "</td><td><b>" << rowSum << "</b></td></tr>\n";
    }

    const size_t grandTotal = colTotals[0] + colTotals[1] + colTotals[2] + colTotals[3]
                            + colTotals[4] + colTotals[5] + colTotals[6];
    out << "<tr class='tot'><td>TOTAL</td>"
        << "<td>" << colTotals[0] << "</td><td>" << colTotals[1] << "</td><td>" << colTotals[2] << "</td>"
        << "<td>" << colTotals[3] << "</td><td>" << colTotals[4] << "</td><td>" << colTotals[5] << "</td>"
        << "<td>" << colTotals[6] << "</td><td>" << grandTotal << "</td></tr></table>\n";

    // Table 2: Breakdown by Mission::Type (1..14) Across Levels 1..5
    uint32 typeLevels[15][6] = { {0} }; // [typeID 0..14][level 1..5, 0 = total]
    auto tallyMission = [&typeLevels](uint8 lvl, uint8 tID) {
        const uint8 t = (tID <= 14) ? tID : 0;
        if (lvl >= 1 && lvl <= 5) {
            ++typeLevels[t][lvl];
            ++typeLevels[t][0];
        }
    };

    for (const auto& p : m_courier)      tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_courierImp)   tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_mining)       tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_encounter)    tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_encounterImp) tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_missions)     tallyMission(p.first, p.second.typeID);
    for (const auto& p : m_missionsImp)  tallyMission(p.first, p.second.typeID);

    out << "<h2>Loaded Missions by Type &amp; Level</h2>\n"
        << "<table><tr><th>Type ID</th><th>Mission Type</th><th>L1</th><th>L2</th><th>L3</th><th>L4</th><th>L5</th><th>Total</th></tr>\n";

    for (uint8 t = 1; t <= 14; ++t) {
        out << "<tr><td>" << static_cast<uint32>(t) << "</td><td>" << getTypeName(t) << "</td>"
            << "<td>" << typeLevels[t][1] << "</td><td>" << typeLevels[t][2] << "</td>"
            << "<td>" << typeLevels[t][3] << "</td><td>" << typeLevels[t][4] << "</td>"
            << "<td>" << typeLevels[t][5] << "</td><td><b>" << typeLevels[t][0] << "</b></td></tr>\n";
    }
    out << "</table>\n";

    // Table 3: Live Runtime Offer Summary & Active Offers
    out << "<h2>Runtime Offer Tracking (Active: " << m_offers.size()
        << " | Agent Index: " << m_aoffers.size()
        << " | Expired/Completed: " << m_xoffers.size() << ")</h2>\n";

    if (!m_offers.empty()) {
        out << "<table><tr><th>Char ID</th><th>Agent ID</th><th>Mission ID</th><th>Name</th><th>Type</th><th>State</th><th>ISK Reward</th><th>LP</th></tr>\n";
        for (const auto& oPair : m_offers) {
            const Mission::Offer& off = oPair.second;
            out << "<tr><td>" << off.characterID << "</td><td>" << off.agentID << "</td>"
                << "<td>" << off.missionID << "</td><td>" << off.name << "</td>"
                << "<td>" << getTypeName(off.typeID) << "</td><td>" << getStateName(off.stateID) << "</td>"
                << "<td>" << off.rewardISK << "</td><td>" << off.rewardLP << "</td></tr>\n";
        }
        out << "</table>\n";
    }

    out << "</body></html>";
    out.close();

    std::rename(tmpPath.c_str(), finalPath.c_str());
}

// called every 15m from EntityMgr::Process()
void MissionDataMgr::Process() {
    // process open offers every 15m
    Agent* pAgent(nullptr);
    Client* pClient(nullptr);
    std::multimap<uint32, Mission::Offer>::iterator itr = m_offers.begin();
    while (itr != m_offers.end()) {
        if (itr->second.stateID < Mission::State::Failed) {
            if (itr->second.expiryTime < GetFileTimeNow()) {
                pAgent = sEntityMgr.GetAgent(itr->second.agentID);
                pClient = sEntityMgr.FindClientByCharID(itr->first);
                // notify client if they are online.  eventually we'll send mail also
                if (itr->second.stateID == Mission::State::Accepted) {
                    pAgent->SendMissionUpdate(pClient, "failed");
                    itr->second.stateID = Mission::State::Failed;
                    if (itr->second.courierTypeID) {
                        // remove item from player's possession
                        if (pClient != nullptr) {
                            pClient->RemoveMissionItem(itr->second.courierTypeID, itr->second.courierAmount);
                        } else {
                            MissionDB::RemoveMissionItem(itr->first, itr->second.courierTypeID, itr->second.courierAmount);
                        }
                    }
                } else if (itr->second.stateID == Mission::State::Offered) {
                    pAgent->SendMissionUpdate(pClient, "offer_expired");
                    itr->second.stateID = Mission::State::Expired;
                }
                std::multimap<uint32, Mission::Offer>::iterator itr2 = m_aoffers.find(itr->second.agentID);
                if (itr2 != m_aoffers.end())
                    m_aoffers.erase(itr2);
                m_xoffers.emplace(itr->first, itr->second);
                pAgent->RemoveOffer(itr->first);
                MissionDB::UpdateMissionOffer(itr->second);
                itr = m_offers.erase(itr);
            } else {
                ++itr;
            }
        } else {
            ++itr;
        }
    }
}

void MissionDataMgr::Populate() {
    double start = GetTimeMSeconds();
    double begin = GetTimeMSeconds();

    InteractPNG = new PyString("<img src='res:/UI/netres/mission_content/agent_interaction.png' align=center hspace=4 vspace=4>");
    CourierPNG = new PyString("<img src='res:/UI/netres/mission_content/couriermission.png' align=center hspace=4 vspace=4>");
    MiningPNG = new PyString("<img src='res:/UI/netres/mission_content/miningmission.png' align=center hspace=4 vspace=4>");
    KillPNG = new PyString("<img src='res:/UI/netres/mission_content/killmission.png' align=center hspace=4 vspace=4>");
    TalkPNG = new PyString("<img src='res:/UI/netres/mission_content/agent_talkto.png' align=center hspace=4 vspace=4>");
    SmashPNG = new PyString("<img src='res:/UI/netres/mission_content/smash_and_grab.png' align=center hspace=4 vspace=4>");
    /*  not sure if these are used/needed....
    PNG = new PyString("<img src='res:/UI/netres/mission_content/arc_amarr.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/arc_caldari.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/arc_gallente.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/arc_minmatar.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/arc_npe.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/blood_stained.png' align=center hspace=4 vspace=4>");
    PNG = new PyString("<img src='res:/UI/netres/mission_content/angels_and_artifacts.png' align=center hspace=4 vspace=4>");
    */

    sLog.Cyan("   MissionDataMgr", "Loading Mission Data.  Loaded counts are '#normal(#important)'.");

    DBQueryResult* res = new DBQueryResult();
    DBResultRow row;

    MissionDB::LoadCourierData(*res);
    while (res->GetRow(row)) {
        //SELECT q.id, q.briefingID, q.name, q.level, q.typeID, q.important, q.storyline, q.itemTypeID, q.itemQty, it.volume,
        //q.rewardItemID, q.rewardItemQty, q.bonusTime, q.raceID" FROM qstCourier
        Mission::Data::Courier data = Mission::Data::Courier();
        data.missionID          = row.GetUInt(0);
        data.briefingID         = row.GetUInt(1);
        data.name               = row.GetText(2);
        data.level              = row.GetUInt8(3);
        data.typeID             = row.GetUInt8(4);
        data.important          = row.GetBool(5);
        data.storyline          = row.GetBool(6);
        data.itemTypeID         = row.GetUInt(7);
        data.itemQty            = row.GetUInt(8);
        data.itemVolume         = row.GetFloat(9);
        data.rewardItemID       = row.GetUInt(10);
        data.rewardItemQty      = row.GetUInt(11);
        data.bonusTime          = row.GetUInt(12);
        data.raceID             = row.GetUInt8(13);
        if (data.important) {
            m_courierImp.emplace(row.GetUInt8(3), data);
        } else {
            m_courier.emplace(row.GetUInt8(3), data);
        }
    }
    sLog.Cyan("   MissionDataMgr", "%zu(%zu) Courier Mission Data Sets loaded in %.3fms.", \
            m_courier.size(), m_courierImp.size(),(GetTimeMSeconds() - start));

    //res->Reset();
    start = GetTimeMSeconds();
    MissionDB::LoadMiningData(*res);
    while (res->GetRow(row)) {
        //SELECT q.id, q.briefingID, q.name, q.level, q.typeID, q.itemTypeID, q.itemQty, it.volume,
        //q.rewardItemID, q.rewardItemQty, q.bonusTime FROM qstMining
        Mission::Data::Courier data = Mission::Data::Courier();
        data.missionID          = row.GetUInt(0);
        data.briefingID         = row.GetUInt(1);
        data.name               = row.GetText(2);
        data.level              = row.GetUInt8(3);
        data.typeID             = row.GetUInt8(4);
        data.itemTypeID         = row.GetUInt(5);
        data.itemQty            = row.GetUInt(6);
        data.itemVolume         = row.GetFloat(7);
        data.rewardItemID       = row.GetUInt(8);
        data.rewardItemQty      = row.GetUInt(9);
        data.bonusTime          = row.GetUInt(10);
        m_mining.emplace(row.GetUInt8(3), data);
    }
    sLog.Cyan("   MissionDataMgr", "%zu Mining Mission Data Sets loaded in %.3fms.", \
            m_mining.size(), (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    MissionDB::LoadEncounterData(*res);
    while (res->GetRow(row)) {
        //SELECT id, briefingID, name, level, typeID, important, storyline, raceID, constellationID, corporationID,
        // dungeonID, rewardItemID, rewardItemQty, bonusTime FROM agtMission
        Mission::Data::Generic data = Mission::Data::Generic();
        data.missionID          = row.GetUInt(0);
        data.briefingID         = row.GetUInt(1);
        data.name               = row.GetText(2);
        data.level              = row.GetUInt8(3);
        data.typeID             = row.GetUInt8(4);
        data.important          = row.GetBool(5);
        data.storyLine          = row.GetBool(6);
        if (data.important) {
            m_encounterImp.emplace(row.GetUInt8(3), data);
        } else {
            m_encounter.emplace(row.GetUInt8(3), data);
        }
    }
    sLog.Cyan("   MissionDataMgr", "%zu(%zu) Encounter Mission Data Sets loaded in %.3fms.", \
            m_encounter.size(), m_encounterImp.size(), (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Career Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Research Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Anomic Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Data Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Trade Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0 Burner Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0(0) Storyline Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    start = GetTimeMSeconds();
    sLog.Cyan("   MissionDataMgr", "0(0) MultiPart Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    //start = GetTimeMSeconds();
    //sLog.Cyan("   MissionDataMgr", "0(0) Cosmos Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    //start = GetTimeMSeconds();
    //sLog.Cyan("   MissionDataMgr", "0(0) Arc Mission Data Sets loaded in %.3fms.", (GetTimeMSeconds() - start));

    //res->Reset();
    start = GetTimeMSeconds();
    MissionDB::LoadMissionData(*res);
    while (res->GetRow(row)) {
        //SELECT id, briefingID, name, level, typeID, important, storyline, raceID, constellationID, corporationID,
        // dungeonID, rewardItemID, rewardItemQty, bonusTime FROM agtMission
        Mission::Data::Generic data     = Mission::Data::Generic();
        data.missionID                  = row.GetUInt(0);
        data.briefingID                 = row.GetUInt(1);
        data.name                       = row.GetText(2);
        data.level                      = row.GetUInt8(3);
        data.typeID                     = row.GetUInt8(4);
        data.important                  = row.GetBool(5);
        data.storyLine                  = row.GetBool(6);
        if (data.important) {
            m_missionsImp.emplace(row.GetUInt8(3), data);
        } else {
            m_missions.emplace(row.GetUInt8(3), data);
        }
    }
    sLog.Cyan("   MissionDataMgr", "%zu(%zu) Unsorted Mission Data Sets loaded in %.3fms.", \
            m_missions.size(), m_missionsImp.size(), (GetTimeMSeconds() - start));

    //res->Reset();
    start = GetTimeMSeconds();
    MissionDB::LoadOpenOffers(*res);
    while (res->GetRow(row)) {
        //SELECT acceptFee, agentID, characterID, courierAmount, courierTypeID, courierItemVolume, dateAccepted, dateIssued, destinationID, destinationTypeID, destinationOwnerID, destinationSystemID,
        // expiryTime, important, storyline, missionID, briefingID, name, offerID, originID, originOwnerID, originSystemID, remoteCompletable, remoteOfferable,
        // rewardISK, rewardItemID, rewardItemQty, rewardLP, bonusISK, bonusTime, stateID, typeID, dungeonLocationID, dungeonSolarSystemID FROM agtOffers
        Mission::Offer offer            = Mission::Offer();
        offer.acceptFee                 = row.GetUInt(0);
        offer.agentID                   = row.GetUInt(1);
        offer.characterID               = row.GetUInt(2);
        offer.courierAmount             = row.GetUInt(3);
        offer.courierTypeID             = row.GetUInt(4);
        offer.courierItemVolume         = row.GetFloat(5);
        offer.dateAccepted              = row.GetInt64(6);
        offer.dateIssued                = row.GetInt64(7);
        offer.destinationID             = row.GetUInt(8);
        offer.destinationTypeID         = row.GetUInt(9);
        offer.destinationOwnerID        = row.GetUInt(10);
        offer.destinationSystemID       = row.GetUInt(11);
        offer.expiryTime                = row.GetInt64(12);
        offer.important                 = row.GetBool(13);
        offer.storyline                 = row.GetBool(14);
        offer.missionID                 = row.GetUInt(15);
        offer.briefingID                = row.GetUInt(16);
        offer.name                      = row.GetText(17);
        offer.offerID                   = row.GetUInt(18);
        offer.originID                  = row.GetUInt(19);
        offer.originOwnerID             = row.GetUInt(20);
        offer.originSystemID            = row.GetUInt(21);
        offer.remoteCompletable         = row.GetBool(22);
        offer.remoteOfferable           = row.GetBool(23);
        offer.rewardISK                 = row.GetUInt(24);
        offer.rewardItemID              = row.GetUInt(25);
        offer.rewardItemQty             = row.GetUInt(26);
        offer.rewardLP                  = row.GetUInt(27);
        offer.bonusISK                  = row.GetUInt(28);
        offer.bonusTime                 = row.GetUInt(29);
        offer.stateID                   = row.GetUInt8(30);
        offer.typeID                    = row.GetUInt8(31);
        offer.dungeonLocationID         = row.GetUInt(32);
        offer.dungeonSolarSystemID      = row.GetUInt(33);
        // will need to determine how to store/retrieve bookmarks as a list of dicts here
        offer.bookmarks                 = new PyList();
        m_offers.emplace(row.GetUInt(2), offer);
        m_aoffers.emplace(row.GetUInt(1), offer);    // do we really want dupe data here?  yes.  need offer by char and by agent
    }
    sLog.Cyan("   MissionDataMgr", "%zu Open Mission Offers loaded in %.3fms.", m_offers.size(), (GetTimeMSeconds() - start));

    //res->Reset();
    start = GetTimeMSeconds();
    // config switch to allow loading/displaying of expired/completed mission offers
    if (sConfig.mission.LoadOldMissions)
        MissionDB::LoadClosedOffers(*res);
    while (res->GetRow(row)) {
        //TODO: determine if these are used.  if so, complete data population
        //SELECT agentID, characterID, courierAmount, courierTypeID, dateAccepted, dateCompleted, dateIssued, destinationID, expiryTime, important, storyline, missionID, name,
        // offerID, originID, rewardISK, rewardItemID, rewardItemQty, rewardLP, stateID, typeID FROM agtOffers
        Mission::Offer offer            = Mission::Offer();
        offer.agentID                   = row.GetUInt(0);
        offer.characterID               = row.GetUInt(1);
        offer.courierAmount             = row.GetUInt(2);
        offer.courierTypeID             = row.GetUInt(3);
        offer.dateAccepted              = row.GetInt64(4);
        offer.dateCompleted             = row.GetInt64(5);
        offer.dateIssued                = row.GetInt64(6);
        offer.destinationID             = row.GetUInt(7);
        offer.expiryTime                = row.GetInt64(8);
        offer.important                 = row.GetBool(9);
        offer.storyline                 = row.GetBool(10);
        offer.missionID                 = row.GetUInt(11);
        offer.name                      = row.GetText(12);
        offer.offerID                   = row.GetUInt(13);
        offer.originID                  = row.GetUInt(14);
        offer.rewardISK                 = row.GetUInt(15);
        offer.rewardItemID              = row.GetUInt(16);
        offer.rewardItemQty             = row.GetUInt(17);
        offer.rewardLP                  = row.GetUInt(18);
        offer.stateID                   = row.GetUInt8(19);
        offer.typeID                    = row.GetUInt8(20);
        offer.bookmarks                 = new PyList(); //invalid offers will not have bms
        m_xoffers.emplace(row.GetUInt(2), offer);
    }
    sLog.Cyan("   MissionDataMgr", "%zu Closed Mission Offers loaded in %.3fms.", m_xoffers.size(), (GetTimeMSeconds() - start));

    // cleanup
    SafeDelete(res);
    sLog.Cyan("   MissionDataMgr", "Mission Data loaded in %.3fms.", (GetTimeMSeconds() - begin));
}

void MissionDataMgr::AddMissionOffer(uint32 charID, Mission::Offer& data)
{
    m_offers.emplace(charID, data);
    m_aoffers.emplace(data.agentID, data);
}

void MissionDataMgr::RemoveMissionOffer(uint32 charID, Mission::Offer& data)
{
    auto itr = m_offers.equal_range(charID);
    for (auto it = itr.first; it != itr.second; ++it)
        if (it->second.agentID == data.agentID) {
            m_offers.erase(it);
            break;
        }

    itr = m_aoffers.equal_range(data.agentID);
    for (auto it = itr.first; it != itr.second; ++it)
        if (it->second.characterID == charID) {
            m_aoffers.erase(it);
            break;
        }
}

void MissionDataMgr::LoadAgentOffers(const uint32 agentID, std::map< uint32, Mission::Offer >& data)
{
    auto itr = m_aoffers.equal_range(agentID);
    for (auto it = itr.first; it != itr.second; ++it)
        data[it->second.characterID] = (it->second);
}

void MissionDataMgr::LoadMissionOffers(uint32 charID, std::vector<Mission::Offer>& data)
{
    auto itr = m_offers.equal_range(charID);
    for (auto it = itr.first; it != itr.second; ++it)
        data.push_back(it->second);

    // config switch to allow loading/displaying of expired/completed mission offers
    // not completely working yet.....AgentMgrService::Handle_GetMyJournalDetails() will need work to implement this.
    if (sConfig.mission.LoadOldMissions) {
        auto itr = m_xoffers.equal_range(charID);
        for (auto it = itr.first; it != itr.second; ++it)
            data.push_back(it->second);
    }
}

void MissionDataMgr::CreateMissionOffer(uint8 typeID, uint8 level, uint8 raceID, bool important, Mission::Offer& data)
{
    // variable mission data based on agent, init to 0 here.
    data = Mission::Offer();
    data.stateID                = Mission::State::Allocated;
    data.dateIssued             = GetFileTimeNow();

    switch (typeID) {
        case Mission::Type::Courier: {
            Mission::Data::Courier cData = Mission::Data::Courier();
            std::vector<Mission::Data::Courier> cVec;
            if (important) {
                auto range = m_courierImp.equal_range(level);
                for (auto it = range.first; it != range.second; ++it) {
                    if (it->second.raceID == 0) {
                        cVec.push_back(it->second);
                    } else if (it->second.raceID == raceID) {
                        cVec.push_back(it->second);
                    }
                }
            } else {
                auto range = m_courier.equal_range(level);
                for (auto it = range.first; it != range.second; ++it) {
                    if (it->second.raceID == 0) {
                        cVec.push_back(it->second);
                    } else if (it->second.raceID == raceID) {
                        cVec.push_back(it->second);
                    }
                }
            }

            // pick random mission from group
            cData = cVec[MakeRandomUInt(0, (cVec.size() - 1))];
            data.name               = cData.name;
            data.typeID             = cData.typeID;
            data.bonusTime          = cData.bonusTime;
            data.important          = cData.important;
            data.storyline          = cData.storyline;
            data.missionID          = cData.missionID;
            data.briefingID         = cData.briefingID;
            data.rewardItemID       = cData.rewardItemID;
            data.rewardItemQty      = cData.rewardItemQty;
            data.courierTypeID      = cData.itemTypeID;
            data.courierAmount      = cData.itemQty;
            data.courierItemVolume  = cData.itemVolume;
        } break;
        case Mission::Type::Mining: {
            Mission::Data::Courier cData = Mission::Data::Courier();
            std::vector<Mission::Data::Courier> cVec;
            auto itr = m_mining.equal_range(level);
            for (auto it = itr.first; it != itr.second; ++it) {
                if (it->second.raceID == 0) {
                    cVec.push_back(it->second);
                } else if (it->second.raceID == raceID) {
                    cVec.push_back(it->second);
                }
            }

            // pick random mission from group
            cData = cVec[MakeRandomUInt(0, (cVec.size() - 1))];
            data.name               = cData.name;
            data.typeID             = cData.typeID;
            data.bonusTime          = cData.bonusTime;
            data.important          = cData.important;
            data.storyline          = cData.storyline;
            data.missionID          = cData.missionID;
            data.briefingID         = cData.briefingID;
            data.rewardItemID       = cData.rewardItemID;
            data.rewardItemQty      = cData.rewardItemQty;
            data.courierTypeID      = cData.itemTypeID;
            data.courierAmount      = cData.itemQty;
            data.courierItemVolume  = cData.itemVolume;
        } break;
        case Mission::Type::Tutorial: {
            // maybe use these for career agents
        } break;
        case Mission::Type::Encounter: {
        } break;
        case Mission::Type::Trade: {
        } break;
        case Mission::Type::Research: {
        } break;
        case Mission::Type::Data: {
        } break;
        case Mission::Type::Storyline: {
        } break;
        case Mission::Type::Cosmos: {
        } break;
        case Mission::Type::Arc: {
        } break;
        case Mission::Type::Anomic: {
        } break;
    }

    // create and save bookmarks for this offer.... not sure how yet.
    data.bookmarks              = new PyList();

    _log(AGENT__DEBUG, "Created %s level %u %s offer - '%s'", (important?"an important":"a"), level, GetTypeName(data.typeID).c_str(), data.name.c_str());
}


std::string MissionDataMgr::GetTypeName(uint8 typeID) {
    switch (typeID) {
        case Mission::Type::Tutorial:          return "Tutorial";
        case Mission::Type::Encounter:         return "Encounter";
        case Mission::Type::Courier:           return "Courier";
        case Mission::Type::Trade:             return "Trade";
        case Mission::Type::Mining:            return "Mining";
        case Mission::Type::Research:          return "Research";
        case Mission::Type::Data:              return "Data";
        case Mission::Type::Storyline:         return "Storyline";
        case Mission::Type::Cosmos:            return "Cosmos";
        case Mission::Type::Arc:               return "Arc";
        case Mission::Type::Anomic:            return "Anomic";
        case Mission::Type::Burner:            return "Burner";
        default:                return "Invalid";
    }
}

std::string MissionDataMgr::GetTypeLabel(uint8 typeID) {
    switch (typeID) {
        case Mission::Type::Tutorial:          return "UI/Agents/MissionTypes/Tutorial";
        case Mission::Type::Encounter:         return "UI/Agents/MissionTypes/Encounter";
        case Mission::Type::Courier:           return "UI/Agents/MissionTypes/Courier";
        case Mission::Type::Trade:             return "UI/Agents/MissionTypes/Trade";
        case Mission::Type::Mining:            return "UI/Agents/MissionTypes/Mining";
        case Mission::Type::Research:          return "UI/Agents/MissionTypes/Research";
        case Mission::Type::Data:              return "UI/Agents/MissionTypes/Data";
        case Mission::Type::Storyline:         return "UI/Agents/MissionTypes/Storyline";
        case Mission::Type::Cosmos:            return "UI/Agents/MissionTypes/Cosmos";
        case Mission::Type::Arc:               return "UI/Agents/MissionTypes/EpicArc";
        case Mission::Type::Anomic:            return "UI/Agents/MissionTypes/Anomic";
        case Mission::Type::Burner:            return "UI/Agents/MissionTypes/Burner";
        default:                return "Invalid";
    }
}

void MissionDataMgr::UpdateMissionData(uint32 charID, Mission::Offer& data) {
    auto itr = m_offers.equal_range(charID);
    for (auto it = itr.first; it != itr.second; ++it)
        if (it->second.agentID == data.agentID) {
            it->second = data;
            break;
        }

    itr = m_aoffers.equal_range(data.agentID);
    for (auto it = itr.first; it != itr.second; ++it)
        if (it->second.characterID == charID) {
            it->second = data;
            break;
        }
}
