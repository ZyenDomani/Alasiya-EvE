/*
 * POD_continers.h
 *
 *    -allan  1Aug16
 */

#ifndef _EVEMU_POD_CONTAINERS_H_
#define _EVEMU_POD_CONTAINERS_H_

#include "eve-server.h"


/** @todo most of these need their own namespace
 *     currently moving to specific eve-common/EVE_xxxx.h files
 */

/* POD structure for certificate data */
struct CharCerts {
    int64 grantDate;
    uint32 certificateID;
    uint8 visibilityFlags;
};
typedef std::map<uint16, CharCerts> CertMap;

/* POD structure for account data */
struct AccountData {
    std::string name = "none";
    std::string hash = "none";
    std::string password = "none";
    std::string last_login = "none";
    int64 role=0;
    int32 id=0;
    int32 visits=0;
    uint32 clientID=0;
    uint8 type=0;
    bool online;
    bool banned;
};

/* POD structure for character data */
struct CharacterData {
    std::string name = "none";
    std::string title = "none";
    std::string description = "none";
    int64 loginTime=0;
    int64 createDateTime=0;
    uint32 accountID=0;
    uint32 shipID=0;
    uint32 capsuleID=0;
    uint32 logonMinutes=0;
    uint32 locationID=0;
    uint32 stationID=0;
    uint32 solarSystemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint32 ancestryID=0;
    uint32 careerID=0;
    uint32 schoolID=0;
    uint32 careerSpecialityID=0;
    uint32 skillPoints=0;
    float bounty=0.0f;
    float balance=0.0f;
    float aurBalance=0.0f;
    float securityRating=0.0f;
    uint16 typeID=0;
    uint8 flag=0;
    uint8 bloodlineID=0;
    uint8 raceID=0;
    bool gender;
};

/* POD structure for corp data */
struct CorpData {
    std::string name = "none";
    std::string ticker = "none";
    int64 startDateTime=0;
    int64 corpRole=0;
    int64 rolesAtAll=0;
    int64 rolesAtBase=0;
    int64 rolesAtHQ=0;
    int64 rolesAtOther=0;
    int64 grantableRoles=0;
    int64 grantableRolesAtBase=0;
    int64 grantableRolesAtHQ=0;
    int64 grantableRolesAtOther=0;
    int32 allianceID=0;
    int32 warFactionID=0;
    uint32 corporationID=0;
    uint32 corpHQ=0;
    uint32 baseID=0;
    float taxRate=0.0f;
    float secRating=0.0f;
    int16 corpAccountKey=0;
};

/* POD structure for fleet data    -allan 31Jul14 */
struct CharFleetData {
    int64 joinTime=0;
    int32 fleetID=0;
    int32 wingID=0;
    int32 squadID=0;
    int8 job=0;
    int8 role=0;
    int8 booster=0;
};

/* POD structure for bounty timer data  */
struct BountyData {
    std::string reason = "none";
    uint32 fromID=0;
    uint32 toID=0;
    uint16 fromKey=0;
    uint16 toKey=0;
    float amount=0.0f;
    uint8 refTypeID=0;
};


/* POD structure for kill data  -allan 01May16 */
struct KillData {
    std::string killBlob = "none";
    int64 killTime=0;
    double finalSecurityStatus=0.0;
    int32 finalAllianceID=0;
    int32 victimAllianceID=0;
    int32 victimFactionID=0;
    int32 finalFactionID=0;
    uint32 solarSystemID=0;
    uint32 victimCharacterID=0;
    uint32 victimCorporationID=0;
    uint32 victimDamageTaken=0;
    uint32 finalCharacterID=0;
    uint32 finalCorporationID=0;
    uint32 finalDamageDone=0;
    uint32 moonID=0;
    uint16 victimShipTypeID=0;
    uint16 finalShipTypeID=0;
    uint16 finalWeaponTypeID=0;
};

/* POD structure for spawn faction groups */
struct RatFactionGroups {  // notes for me while creating/writing/testing
    uint16 groupID=0;     // item groupID
    uint8 shipClass=0;      // shipClass as defined in Spawn::Class
};

/* POD structure for spawn classes */
struct RatSpawnClass { // notes for me while creating/writing/testing
    std::string desc; // defined ship counts
    uint8 type=0;     // this is spawn type.  Spawn::Type 1 - 10
    uint8 sub=0;      // this is spawn subtype.  ship grouping.  varies.  enables loop for random pick. no notes
    uint8 f=0;        // frigate
    uint8 af=0;       // advanced frigate
    uint8 d=0;        // destroyer
    uint8 c=0;        // cruiser
    uint8 ac=0;       // advanced cruiser
    uint8 bc=0;       // battlecruiser
    uint8 bs=0;       // battleship
    uint8 h=0;        // hauler
    uint8 o=0;        // officer - swarm for rogue drones
    uint8 cf=0;       // commander frigate
    //uint8 acf;      // advanced commander frigate
    uint8 cd=0;       // commander destroyer
    uint8 cc=0;       // commander cruiser
    uint8 cbc=0;      // commander battlecruiser
    uint8 cbs=0;      // commander battleship
};

/* POD structure for loot groups */
struct LootGroup {
    //uint32 groupID;
    uint16 lootGroupID=0;
    float dropChance=0.0f;
};

/* POD structure for loot types */
struct LootType {
    uint32 minQuantity=0;
    uint32 maxQuantity=0;
    uint16 lootGroupID=0;
    uint16 typeID=0;
    float dropChance=0.0f;
    uint8 metaLevel=0;
};

/* POD structure for possible loot drops */
struct LootList {
    uint16 typeID=0;
    uint32 minDrop=0;
    uint32 maxDrop=0;
};

struct LootItem {
    uint16 typeID;
    uint16 minQuantity;
    uint16 maxQuantity;
    size_t weight;
};

struct LootPool {
    std::string poolType;
    std::vector<LootItem> items;
    uint32 poolID;
    float calculatedDropChance;
    bool rollAll;
};

// Memory-cached runtime profile
struct LootProfile {
    std::vector<LootPool> assignedPools;
    uint32 profileID;
};

/* POD structure for statistic data */
struct StatisticData {
    uint32 pcShots=0;
    uint32 pcMissiles=0;
    double pcBounties=0;
    double npcBounties=0;
    double oreMined=0;
    double iskMarket=0;
    uint16 span=0;        // 45.5d in minutes (max)
    uint16 shipsSalvaged=0;
    uint16 probesLaunched=0;
    uint16 sitesScanned=0;
    uint16 ramJobs=0;
    bool changed=false;
};


/* POD structure for static items. */
struct StaticData {
    Vector3d position = NULL_ORIGIN;
    uint32 itemID=0;
    uint32 systemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint16 typeID=0;
    float radius=0.0f;
};


/* POD structure for sovereignty */
struct SovereigntyData {
    int64 claimTime=0;
    uint32 claimID=0;
    uint32 solarSystemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint32 corporationID=0;
    uint32 allianceID=0;
    uint32 claimStructureID=0;
    uint32 hubID=0;
    uint32 beaconID=0;
    uint32 jammerID=0;
    uint8 contested=0;
    uint8 stationCount=0;
    uint8 militaryPoints=0;
    uint8 industrialPoints=0;
};

/* Tags for sov multi-index container */
struct SovDataBySolarSystem {};
struct SovDataByConstellation {};
struct SovDataByRegion {};
struct SovDataByAlliance {};
struct SovDataByClaim {};

/* POD structure for stations. */
struct StationData {
    std::string name="";
    std::string description="";
    Vector3d position = NULL_ORIGIN;
    Vector3d dockEntry = NULL_ORIGIN;
    Vector3d dockPosition = NULL_ORIGIN;
    Vector3d dockOrientation = NULL_ORIGIN;
    int64 serviceMask=0;
    int32 officeRentalFee=0;
    uint32 stationID=0;
    uint32 corporationID=0;
    uint32 maxShipVolumeDockable=0;
    uint32 systemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint32 orbitID=0;
    float radius=0.0f;
    float security=0.0f;
    float dockingCostPerVolume=0.0f;
    float reprocessingEfficiency=0.0f;
    float reprocessingStationsTake=0.0f;
    uint16 typeID=0;
    uint16 graphicID=0;
    uint16 descriptionID=0;
    uint16 hangarGraphicID=0;
    uint16 dockingBayGraphicID=0;
    uint16 reprocessingHangarFlag=0;
    uint8 officeSlots=0;
    uint8 operationID=0;
    bool conquerable;
};

/* POD structure for corp office data */
// this is used by multiple systems.  keep here instead of in corpData.h
struct OfficeData {
    std::string ticker="";
    std::string name="";
    int64 rentalFee=0;
    int64 expiryTime=0;
    uint32 officeID=0;
    uint32 folderID=0;
    uint32 stationID=0;
    uint32 corporationID=0;
    uint16 typeID=0;
    bool lockDown;
};

/* POD structure for loading dynamic items */
struct OwnerData {
    uint32 ownerID=0;
    uint32 corpID=0;
    uint32 locID=0;
};

/* POD structure for container faction data */
struct FactionData {
    uint32 ownerID=0;
    uint32 corporationID=0;
    int32 allianceID=0;
    int32 factionID=0;
};

/* structure for loading static system items */
struct DBSpaceEntity {
    double radius=0.0;
    uint32 itemID=0;
    uint16 typeID=0;
    uint16 groupID=0;
};

struct DBSystemDynamicEntity {
    std::string itemName = "none";
    Vector3d position = NULL_ORIGIN;
    uint32 itemID=0;
    uint32 ownerID=0;
    uint32 corporationID=0;
    uint32 planetID=0;
    int32 allianceID=0;
    int32 factionID=0;
    uint16 typeID=0;
    uint16 groupID=0;
    uint8 categoryID=0;
};

struct DBVector3dEntity {
    Vector3d position = NULL_ORIGIN;
    double radius=0.0;
    uint32 itemID=0;
    uint8 idx=0;
};

/* POD structure for decoded probe data */
struct ProbeData {
    Vector3d dest = NULL_ORIGIN;
    int64 expiry=0;
    float scanRange=0.0f;
    uint8 state=0;
    uint8 rangeStep=0;
};


#endif  // _EVEMU_POD_CONTAINERS_H_