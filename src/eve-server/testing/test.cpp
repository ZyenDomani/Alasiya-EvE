
 /**
  * @name test.cpp
  *   Code for testing miscellaneous items in Alasiya EvE
  *
  * @Author:        Allan
  * @date:          19 August 2020
  *
  */

#include "iostream"

#include "../eve-server.h"
#include "../../eve-core/math/Trig.h"

#include "Client.h"
#include "StaticDataMgr.h"
#include "effects/EffectsDataMgr.h"
#include "inventory/InventoryItem.h"
#include "npc/NPC.h"
#include "npc/NPCAI.h"
#include "system/SpaceEntity.h"
#include "system/SystemManager.h"
#include "testing/test.h"

void testing::posTest(Client* pClient) {
    SpaceEntity* mySE(pClient->GetShipSE());

    sLog.Warning("\ttesting","Test competed (did nothing)");
}

void testing::UpdateCharOwners() {
    // characters should be in eveStaticOwners data...they werent, but are added now.
    // this is fix to add existing chars to data
    DBQueryResult res;
    DBResultRow row;
    DBerror err;
    std::string safename;
    sDatabase.RunQuery(res,"SELECT characterID, characterName, typeID FROM chrCharacters");
    while (res.GetRow(row)) {
        sDatabase.DoEscapeString(safename, row.GetText(1));
        sDatabase.RunQuery(err,
            "INSERT INTO eveStaticOwners (ownerID,ownerName,typeID)"
            " VALUES (%u, '%s', %u)",
                row.GetUInt(0), safename.c_str(), row.GetUInt(2));
    }
}
void testing::CharAttribTest() {
    /* this is for testing and setting default character attributes
     * it will need names, Base, Ancestry.Bonus, BL.Bonus
     */

    DBQueryResult res, res2, res3, res4;
    DBResultRow row, row2, row3, row4;

    // ancestryID is unique.  get it first.  (42)
    sDatabase.RunQuery(res,
    "SELECT ancestryID, ancestryName, bloodlineID, perception, willpower, charisma, memory, intelligence "
    " FROM chrAncestries");

    while (res.GetRow(row)) {
        attrTestData data = attrTestData();
        data.ancestryID = row.GetUInt8(0);   // unique
        data.ancestryName = row.GetText(1);
        data.bloodlineID = row.GetUInt8(2);
        data.aPerception = row.GetUInt8(3);
        data.aWillpower = row.GetUInt8(4);
        data.aCharisma = row.GetUInt8(5);
        data.aMemory = row.GetUInt8(6);
        data.aIntelligence = row.GetUInt8(7);

        // bloodline is based on ancestry  (14)
        sDatabase.RunQuery(res2,
        "SELECT bloodlineName, raceID, perception, willpower, charisma, memory, intelligence"
        " FROM chrBloodlines"
        " WHERE bloodlineID = %u", row.GetUInt8(2));
        res2.GetRow(row2);

        data.bloodlineName = row2.GetText(0);
        data.raceID = row2.GetUInt8(1);
        data.bPerception = row2.GetUInt8(2);
        data.bWillpower = row2.GetUInt8(3);
        data.bCharisma = row2.GetUInt8(4);
        data.bMemory = row2.GetUInt8(5);
        data.bIntelligence = row2.GetUInt8(6);

        sDatabase.RunQuery(res3, "SELECT typeID FROM bloodlineTypes WHERE bloodlineID = %u", row.GetUInt8(2));
        res3.GetRow(row3);

        const ItemType *iType = sItemFactory.GetType(row3.GetUInt(0));

        data.typeName = iType->name();
        data.cPerception = iType->GetAttribute(AttrPerception).get_uint32();
        data.cWillpower = iType->GetAttribute(AttrWillpower).get_uint32();
        data.cCharisma = iType->GetAttribute(AttrCharisma).get_uint32();
        data.cMemory = iType->GetAttribute(AttrMemory).get_uint32();
        data.cIntelligence = iType->GetAttribute(AttrIntelligence).get_uint32();

        data.tPerception = data.aPerception + data.bPerception + data.cPerception;
        data.tWillpower = data.aWillpower + data.bWillpower + data.cWillpower;
        data.tCharisma = data.aCharisma + data.bCharisma + data.cCharisma;
        data.tMemory = data.aMemory + data.bMemory + data.cMemory;
        data.tIntelligence = data.aIntelligence + data.bIntelligence + data.cIntelligence;

        m_attribTest[row.GetUInt8(0)] = data;
    }

    sLog.Green("Character Base Attributes", "%u Ancestry ID's registered.", m_attribTest.size());
    for (auto& cur : m_attribTest) {
        sLog.Blue("Character ", "%s", sDataMgr.GetRaceName(cur.second.raceID));
        sLog.Yellow("        ", "Per: %u, Wil: %u, Cha: %u, Mem: %u, Int: %u", \
                cur.second.tPerception, cur.second.tWillpower, cur.second.tCharisma, \
                cur.second.tMemory, cur.second.tIntelligence);


        sLog.Blue("          ", "Ancestry: %s", cur.second.ancestryName.c_str());
        sLog.Yellow("        ", "Per: %u, Wil: %u, Cha: %u, Mem: %u, Int: %u", \
                cur.second.aPerception, cur.second.aWillpower, cur.second.aCharisma, \
                cur.second.aMemory, cur.second.aIntelligence);


        sLog.Blue("          ", "Bloodline: %s", cur.second.bloodlineName.c_str());
        sLog.Yellow("        ", "Per: %u, Wil: %u, Cha: %u, Mem: %u, Int: %u", \
                cur.second.bPerception, cur.second.bWillpower, cur.second.bCharisma, \
                cur.second.bMemory, cur.second.bIntelligence);
    }
}

void testing::GetSkills() {

    std::map<uint32, uint8> startingSkills;
    //  Base Skills
    CharacterDB::GetBaseSkills(startingSkills); //9
    for (auto cur : startingSkills)
        sLog.Green("Base: ", "%u:%u (%s)", cur.first, cur.second, sDataMgr.GetTypeName(cur.first));

    //  Race Skills
    startingSkills.clear();
    CharacterDB::GetSkillsByRace(1, startingSkills); //32
    for (auto skill : startingSkills)
        sLog.Green("Race: ", "%s: %u:%u (%s)", sDataMgr.GetRaceName(1), skill.first, skill.second, sDataMgr.GetTypeName(skill.first));
    startingSkills.clear();
    CharacterDB::GetSkillsByRace(2, startingSkills); //32
    for (auto skill : startingSkills)
        sLog.Green("Race: ", "%s: %u:%u (%s)", sDataMgr.GetRaceName(2), skill.first, skill.second, sDataMgr.GetTypeName(skill.first));
    startingSkills.clear();
    CharacterDB::GetSkillsByRace(4, startingSkills); //32
    for (auto skill : startingSkills)
        sLog.Green("Race: ", "%s: %u:%u (%s)", sDataMgr.GetRaceName(4), skill.first, skill.second, sDataMgr.GetTypeName(skill.first));
    startingSkills.clear();
    CharacterDB::GetSkillsByRace(8, startingSkills); //32
    for (auto skill : startingSkills)
        sLog.Green("Race: ", "%s: %u:%u (%s)", sDataMgr.GetRaceName(8), skill.first, skill.second, sDataMgr.GetTypeName(skill.first));

    DBQueryResult res;
    sDatabase.RunQuery(res, "SELECT raceID, careerID, careerName FROM careers WHERE raceID < 10"); //15
    DBResultRow row;
    while (res.GetRow(row)) {
        //  Career Skills
        startingSkills.clear();
        CharacterDB::GetSkillsByCareer(row.GetUInt(1), startingSkills); //162
        for (auto skill : startingSkills)
            sLog.Green("Career: ", "%s/%s(%u): %u:%u (%s)", sDataMgr.GetRaceName(row.GetUInt(0)), \
            row.GetText(2), row.GetUInt(1), skill.first, skill.second, sDataMgr.GetTypeName(skill.first));
    }
}

void testing::RunDroneAttribs() {
    // get drone movement attribs and calculate agility and friends

    double start(GetTimeUSeconds());
    // get drone ids from db  138 total
    std::vector<InventoryItemRef> droneRefs;
    DBQueryResult res;
    sDatabase.RunQuery(res, "SELECT typeID FROM invTypes WHERE groupID IN (SELECT groupID  FROM invGroups WHERE categoryID = 18)");
    DBResultRow row, row2;
    while (res.GetRow(row)) {
        ItemData data = ItemData();
        data.ownerID = 1;
        data.locationID = locTemp;
        data.quantity = 1;
        data.flag = flagAutoFit;
        data.customInfo = "Drone Test";
        data.typeID = row.GetUInt(0);
        InventoryItemRef iRef = sItemFactory.SpawnTempItem(data);
        if (iRef.get() != nullptr)
            if (iRef->type().published())
                droneRefs.push_back(iRef);
    }

    double mass(0.0), inertiaMod(0.0), agility(0.0), alignTime(0.0), turnPct(0.0), accelTime(0.0);
    // loop thru drone refs and perform math as directed
    for (auto& cur : droneRefs) {
        sLog.Yellow("   ", "%s(%u) [%s]:  AttrMaxVelocity: %u, AttrEntityCruiseSpeed: %u", \
                cur->name(), cur->typeID(), cur->type().groupName().c_str(), cur->GetAttribute(AttrMaxVelocity).get_uint32(), \
                cur->GetAttribute(AttrEntityCruiseSpeed).get_uint32());

        /*
        sLog.Yellow("   ", "%s(%u) [%s]:  AttrMaxRange: %u, AttrOrbitRange: %u, AttrEntityAttackRange: %u, AttrFalloff: %u, AttrEntityChaseMaxDistance: %u, AttrProximityRange: %u", \
                cur->name(), cur->typeID(), cur->type().groupName().c_str(), cur->GetAttribute(AttrMaxRange).get_uint32(), \
                cur->GetAttribute(AttrOrbitRange).get_uint32(), cur->GetAttribute(AttrEntityAttackRange).get_uint32(), \
                cur->GetAttribute(AttrFalloff).get_uint32(), cur->GetAttribute(AttrEntityChaseMaxDistance).get_uint32(), \
                cur->GetAttribute(AttrProximityRange).get_uint32());
        */
        /*
        mass = cur->mass();
        inertiaMod = cur->GetAttribute(AttrInertiaMod).get_double();
        agility = mass * inertiaMod / 1000000;
        alignTime = 1.386294 * agility;
        turnPct = 1.0f / alignTime;
        accelTime = (-log(ASF_CHECK) * agility);

        // print out data
        sLog.Yellow("   ", "%s:  mass: %.3f, inertiaMod: %.3f, agility: %.3f, alignTime: %.3f, turnPct: %.3f, accelTime: %.3f ", \
                cur->name(), mass, inertiaMod, agility, alignTime, turnPct, accelTime);
                */
    }

    sLog.Cyan("dronetest runtime", "%u items processed in %.5fus", (uint8)droneRefs.size(), GetTimeUSeconds() - start);
}

// 5Feb25
/*
 * dev server:
13:43:32 G   Alasiya's EvEMu: NumberTest in progress:
13:43:32 C f runtime:   1448.979us
13:43:32 C d runtime:   1564.844us
13:43:32 C i runtime:   953.450us
13:43:32 C u runtime:   750.381us
13:43:32 C b runtime:   851.686us


speed order fastest -> slowest
uint32 -> int64 -> int32 -> float -> double

UPDATE::  this is wrong...it's having to cast everything before applying math
*/
void testing::NumberTest() {
    // time ops with diff variable types.  30k iterations
    float f = 0.01f, ft = 0.0f;
    double d = 0.01, dt = 0.0;
    int i = 0, it = 0;
    uint32 u = 0, ut = 0;
    int64 b = 0, bt = 0;

    uint32 run = 0;

    double start(GetProfileTime());
    while (run < 30000) {
        f += 5.0f;
        f *= 15.0f;
        f /= 3.0f;

        ft = f;
        ft += f / 6.0f;
        ft = f * 8.0f / 30.0f;
        ft *= 184.0f;
        ++run;
    }
    sLog.Cyan("f runtime", "  %.3fus", GetProfileTime() - start);

    run = 0;
    start = GetProfileTime();
    while (run < 30000) {
        d += 5.0;
        d *= 15.0;
        d /= 3.0;

        dt = d;
        dt += d / 6.0;
        dt = d * 8.0 / 30.0;
        dt *= 184.0;
        ++run;
    }
    sLog.Cyan("d runtime", "  %.3fus", GetProfileTime() - start);

    run = 0;
    start = GetProfileTime();
    while (run < 30000) {
        i += 5;
        i *= 15;
        i /= 3;

        it = i;
        it += i / 6;
        it = i * 8 / 30;
        it *= 184;
        ++run;
    }
    sLog.Cyan("i runtime", "  %.3fus", GetProfileTime() - start);

    run = 0;
    start = GetProfileTime();
    while (run < 30000) {
        u += 5;
        u *= 15;
        u /= 3;

        ut = u;
        ut += u / 6;
        ut = u * 8 / 30;
        ut *= 184;
        ++run;
    }
    sLog.Cyan("u runtime", "  %.3fus", GetProfileTime() - start);

    run = 0;
    start = GetProfileTime();
    while (run < 30000) {
        b += 5LL;
        b *= 15LL;
        b /= 3LL;

        bt = b;
        bt += b / 6LL;
        bt = b * 8LL / 30LL;
        bt *= 184LL;
        ++run;
    }
    sLog.Cyan("b runtime", "  %.3fus", GetProfileTime() - start);

}


void testing::GetAgentPics() {
    /* after not finding agent pictures and not wanting to keep hitting live,
     *  i am tryin this....dl the pics from live once and store them on my server for disto
     *  there's 10977 agents.  this may take a minute...(update: took 2.3h)
     *
     * http://images.evetech.net/Character/<charID>_64.jpg
     */

    std::vector<uint32> agentIDs;
    DBQueryResult res;
    DBResultRow row;
    sDatabase.RunQuery(res, "SELECT agentID FROM agtAgents");
    while (res.GetRow(row)) {
        //SELECT agentID, locationID FROM agtAgents
        agentIDs.push_back(row.GetInt(0));
    }

    for (auto& cur : agentIDs) {
        std::cout << "wget http://images.evetech.net/Character/" << cur << "_256.jpg -P /srv/games/eve/Alasiya-EvE/image_cache/Agent/" << std::endl;
    }
}

void testing::FixDungeonGroupData() {
    std::vector<uint16> typeIDs;
    DBerror err;
    DBQueryResult res;
    DBResultRow row;
    /*
    sDatabase.RunQuery(res, "SELECT itemTypeID FROM dunGroupData");
    while (res.GetRow(row)) {
        Inv::TypeData data = Inv::TypeData();
        sDataMgr.GetType(row.GetInt(0), data);
        sDatabase.RunQuery(err, "UPDATE dunGroupData SET itemName='%s',itemGroupID=%u  WHERE itemTypeID=%u",
            data.name.c_str(), data.groupID, data.id);
    }
*/
    sDatabase.RunQuery(res, "SELECT dunGroupID, itemGroupID FROM dunGroupData");
    while (res.GetRow(row)) {
        std::string name;
        if (row.GetInt(0) > 1000) {
            name = sDataMgr.GetGroupName(row.GetInt(1));
        } else if ((row.GetInt(0) > 619) and (row.GetInt(0) < 700)) {
            name = sDataMgr.GetGroupName(row.GetInt(1));
        } else {
            name = GetDungeonGroupName(row.GetInt(0));
        }
        std::string safename;
        sDatabase.DoEscapeString(safename, name);

        sDatabase.RunQuery(err, "UPDATE dunGroupData SET groupName='%s' WHERE dunGroupID=%u",
            name.c_str(), row.GetInt(0));
    }

}

const char* testing::GetDungeonGroupName(uint16 grpID) {
    return "none";
}

/*
 *    templateID = (sig.dungeonType * 10000) + (sec * 1000) + (type * 100) + (level * 10) + factionID;
 *
 *    uint8 factionID   = templateID % 10;
 *    uint8 level       = templateID / 10 % 10;
 *    uint8 type        = templateID / 100 % 10;
 *    uint8 sec         = templateID / 1000 % 10;
 *    uint8 dungeonType = templateID / 10000 % 10;
 */
void testing::UpdateDungeons() {
    DBerror err;
    DBQueryResult res;
    DBResultRow row;
    uint8 typeID = 0;
    uint32 factionID = 0;
    uint8 archetypeID = 0;
    sDatabase.RunQuery(res, "SELECT templateID, templateName, dunRoomID FROM dunTemplates");
    while (res.GetRow(row)) {
        std::string name = row.GetText(1);
        std::string safename;
        sDatabase.DoEscapeString(safename, name);

        factionID = row.GetInt(0) % 10;
        typeID = row.GetInt(0) / 100 % 10;
        archetypeID = row.GetInt(0) / 10000 % 10;

        switch (factionID) {
            // A = site - 1:mission, 2:grav, 3:mag, 4:radar, 5:ladar, 6:ded, 7:anomaly, 8:unrated, 9:escalation
            // E = faction - 0=code defined, 1=Serpentis, 2=Angel, 3=Blood, 4=Guristas, 5=Sansha, 6=Drones
            case 1:  factionID = Faction::Serpentis;  break;
            case 2:  factionID = Faction::Angel;  break;
            case 3:  factionID = Faction::BloodRaider;  break;
            case 4:  factionID = Faction::Guristas;  break;
            case 5:  factionID = Faction::Sanshas;  break;
            case 6:  factionID = Faction::Unknown;  break;
        }

        sDatabase.RunQuery(err, "INSERT INTO dunDungeons("
            "dungeonID, dungeonName, dungeonStatus, dungeonNameID, factionID, archetypeID, dungeonTemplateID) "
            " VALUES (%u,'%s',2,null,%u,%u,%u)",
                           row.GetInt(0), safename.c_str(), factionID, archetypeID, row.GetInt(0));

        //insert room into dunRooms table
        sDatabase.RunQuery(err, "INSERT INTO dunRooms(dungeonID, roomID, roomOrdinal, roomName)"
        " VALUES (%u, %u, 1, '%s')", row.GetInt(0), row.GetInt(2), safename.c_str());
    }


    sLog.Cyan("UpdateDungeons", " completed");
}


// methods to update turret ids on npcs (fix for more broke ccp shit, but coincides with my npc rewrites)
/*  notes while writing....
 * get npc  (roid, mission, deadspace, incursion, sleeper)
 * spawn npc to access data
 * run thru my turret selector
 * save turretID to dgmattribs (245) for the npc
 * check existing turretid before save? sure, why not?
 *
 */

// get factions
static const uint32 kBattleFactions[] = {
    Faction::Guristas,     Faction::Angel,       Faction::Sanshas,     Faction::Serpentis,
    Faction::Sleeper,      Faction::BloodRaider, Faction::RogueDrone,  Faction::Syndicate,
    Faction::MordusLegion, Faction::Society,     Faction::Caldari,     Faction::Minmatar,
    Faction::Amarr,        Faction::Gallente,    Faction::Jove,        Faction::CONCORD,
    Faction::Ammatar,      Faction::Khanid,      Faction::InterBus,    Faction::ORE,
    Faction::Thukker,      Faction::SistersOfEVE
};

void testing::RunNpcTurretUpdate(Client* pClient, PyServiceMgr* services) {
    SystemManager* pSystem = pClient->SystemMgr();
    std::vector< uint16 > typeIDs;
    uint16 count = 0, errors = 0;

    for (const uint32 factionID : kBattleFactions) {
        typeIDs.clear();
        // get typeids per faction
        sDataMgr.GetAllFactionRats(factionID, typeIDs);

        // create each typeid
        const uint32 corpID    = sDataMgr.GetFactionCorp(factionID);
        FactionData data;
        data.allianceID    = factionID;
        data.corporationID = corpID;
        data.factionID     = factionID;
        data.ownerID       = corpID;

        for (const uint16 typeID : typeIDs) {
            ItemData idata(typeID, data.ownerID, pSystem->GetID(), flagAutoFit, "", NULL_ORIGIN, "DataUpdateNPC");
            InventoryItemRef iRef = sItemFactory.SpawnTempItem(idata);
            if (iRef.get() == nullptr) {
                sLog.Error("DataUpdateNPC", "SpawnNPC: Failed to spawn temp item for typeID %u.", typeID);
                ++errors;
                continue;
            }
            // get default attrib data
            int16 orgTurretID = iRef->GetAttribute(245).get_int16();
            const ItemType* iType = sItemFactory.GetType(orgTurretID);

            // print/compare data
            const uint16 oldFxID = iRef->type().GetDefaultEffect();
            if (iType == nullptr) {
                sLog.Yellow("DataUpdateNPC", "%s(%u) db id is None(%u) using %s", \
                iRef->name(), iRef->itemID(), orgTurretID, sFxDataMgr.GetEffectName(oldFxID).c_str());
            } else {
                sLog.Green("DataUpdateNPC", "%s(%u) db id is %s(%u) using %s", \
                iRef->name(), iRef->itemID(), iType->name().c_str(), orgTurretID, sFxDataMgr.GetEffectName(oldFxID).c_str());
            }

            // create npc for each type to init data
            NPC* pNPC = new NPC(iRef, *services, pSystem, data);
            if (pNPC == nullptr) {
                ++errors;
                continue;
            }

            if (!pNPC->Load()) {
                sLog.Error("DataUpdateNPC", "SpawnNPC: Failed to load NPC data for typeID %u.", typeID);
                SafeDelete(pNPC);
                ++errors;
                continue;
            }

            const uint16 newTurretID = pNPC->GetAI()->GetTurretID();
            if (newTurretID == 0) {
                SafeDelete(pNPC);
                ++errors;
                continue;
            }

            const uint16 newFxID = pNPC->GetAI()->GetFxID();
            sLog.Error("DataUpdateNPC", "%s(%u) updated to %s(%u) with %s", pNPC->GetName(), pNPC->GetID(), \
                        sDataMgr.GetTypeName(newTurretID), newTurretID, sFxDataMgr.GetEffectName(newFxID).c_str());

            // save updated data
            DBerror err;
            sDatabase.RunQuery(err, "DELETE FROM dgmTypeAttributes WHERE typeID = %u AND attributeID = 245",
                               iRef->typeID());

            sDatabase.RunQuery(err, "INSERT INTO dgmTypeAttributes (typeID, attributeID, valueInt, valueFloat)"
                                    " VALUES (%u, 245, %u, NULL)",
                               iRef->typeID(), newTurretID);

            sDatabase.RunQuery(err, "DELETE FROM dgmTypeEffects WHERE typeID = %u AND effectID = %u",
                               iRef->typeID(), oldFxID);

            sDatabase.RunQuery(err, "INSERT INTO dgmTypeEffects (typeID, effectID, isDefault)"
                                    " VALUES (%u, %u, 1)",
                               iRef->typeID(), newFxID);
            ++count;
            SafeDelete(pNPC);
        }
    }

    // fin
    sLog.Blue("DataUpdateNPC", "%u typeIDs updated with new gfx data!  %u errors during the run.", count, errors);
}

