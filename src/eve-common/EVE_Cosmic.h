/*
 * EVE_Cosmic.h
 *
 *    -allan  21Jul26
 */

#pragma once


#include "../eve-server/eve-server.h"


/* POD structure for asteroid */
struct AsteroidData {
    std::string itemName = "none";
    Vector3d position = NULL_ORIGIN;
    double quantity=0.0;
    double radius=0.0;
    uint32 itemID=0;
    uint32 systemID=0;
    uint32 beltID=0;
    uint16 typeID=0;
};

namespace BeltLayout {
    enum {
        HalfCircle          = 0,
        WeirdDiagonal       = 1,
        OddSlant            = 2,
        WTF_UFO             = 3,
        ElevatedArc         = 4,
        SphericalCloud      = 5,
        TripleHelixVortex   = 6, // YOUR HOLY GRAIL DESIGN! #1
        GravitationalOrbit  = 7  // YOUR HOLY GRAIL DESIGN! #2
    };
}

 /* POD structure for asteroid distribution methods by group */
struct OreTypeChance {
    uint16 typeID=0;
    float chance=0.0f;
};

/* POD structure for cosmic signatures/anomalies */
struct CosmicSignature {
    std::string sigID="";          // this is unique xxx-nnn id displayed in scanner.  can be other values
    std::string sigName="";        // site name if scanGroupID is sig or anom and certainty > 0.75
    Vector3d position=NULL_ORIGIN;
    uint32 ownerID=0;
    uint32 systemID=0;
    uint32 sigItemID=0;           // itemID of this entry
    float sigStrength=0.0f;
    uint16 bubbleID=0;            // internal for .siglist command
    // typeID of signal
    uint16 sigTypeID=0;           // type name if scanGroupID is not sig or anom and certainty > 0.75
    // groupID of signal
    uint16 sigGroupID=0;          // group name if scanGroupID is not sig or anom and certainty > 0.25
    // groupID of signature...must be one of sig, anom, ship, drone, structure
    uint16 scanGroupID=0;         // ship,drone and structure uses sigGroupID for group name
    uint16 scanAttributeID=0;     // group naming data if scanGroupID is anom or sig and certainty > 0.25
    int8 dungeonType=0;          // internal for creation checks
};

/* POD structure for systems. */
struct SystemData {
    std::string name="";
    std::string securityClass="";
    int64 radius=0;
    uint32 systemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint32 factionID=0;
    float security=0.0f;
};

/* POD structure for solarsystem item. */
struct SolarSystemData {
    std::string name="";
    std::string securityClass="";
    Vector3d position = NULL_ORIGIN;
    Vector3d minPosition = NULL_ORIGIN;
    Vector3d maxPosition = NULL_ORIGIN;
    int64 radius=0;
    uint32 systemID=0;
    uint32 constellationID=0;
    uint32 regionID=0;
    uint32 factionID=0;
    uint32 sunTypeID=0;
    float security=0.0f;
    float luminosity=0.0f;
    bool border=false;
    bool fringe=false;
    bool corridor=false;
    bool hub=false;
    bool international=false;
    bool region=false;
    bool constellation=false;
};
struct SystemKillData {
    int64 killsDateTime=0;
    int64 kills24DateTime=0;
    int64 factionDateTime=0;
    int64 faction24DateTime=0;
    int64 podDateTime=0;
    int64 pod24DateTime=0;

    uint16 killsHour=0;
    uint16 kills24Hour=0;
    uint16 factionKills=0;
    uint16 factionKills24Hour=0;
    uint16 podKillsHour=0;
    uint16 podKills24Hour=0;
};
