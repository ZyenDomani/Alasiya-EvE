/*
 * SystemCommands.cpp
 *   this file is commands related to an item's creation/deletion and location/position
 *
 */

#include "../eve-server.h"

#include "Client.h"
#include "ConsoleCommands.h"
#include "StressTestMgr.h"
#include "npc/NPC.h"
#include "npc/NPCAI.h"
#include "admin/AllCommands.h"
#include "admin/CommandDB.h"
#include "inventory/AttributeEnum.h"
#include "inventory/InventoryDB.h"
#include "inventory/InventoryItem.h"
#include "manufacturing/Blueprint.h"
#include "map/MapConnections.h"
#include "map/MapData.h"
#include "npc/Drone.h"
#include "system/Damage.h"
#include "system/SystemManager.h"
#include "system/SystemBubble.h"
#include "system/cosmicMgrs/BeltMgr.h"
#include "admin/CommandHelper.h"
#include "tables/invGroups.h"
#include "tables/invCategories.h"

PyResult Command_goto(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (args.argCount() != 4
        || !args.isNumber(1)
        || !args.isNumber(2)
        || !args.isNumber(3))
    {
        throw CustomError("Correct Usage: /goto [x coord] [y coor] [z coord]");
    }

    Vector3d p(atoll(args.arg(1).c_str()),
             atoll(args.arg(2).c_str()),
             atoll(args.arg(3).c_str()));

    pClient->MoveToPosition(p);
    return new PyString("Goto successful.");
}

PyResult Command_translocate(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    return Command_tr(pClient,db,services,args);
}

/*   hardcoded menu translocates in client
 * ('/tr me ' + str(mapItem.itemID),)   << mapItem
 * ('/tr me ' + str(charID),)           << charItem
 * ('/tr me ' + str(itemID),)           << slimItem
 *
 * ('/tr me last')                      << last Station
 * ('/tr me %s' % stationID)
 * ('/tr me offset=randvec(100au)')     << hop (x,y,z)
 * ('/tr me home')                      << home station
 * ('/tr %d' % solarSystemID)
 * ('/tr %d' % locationID)
 * ('/tr me me offset=%d,%d,%d' % (int(v.x), int(v.y), int(v.z)))
 * ('/tr %d me noblock' % charID)       << used to group-move all players in <chat>
 */
/* {'messageKey': 'LocationNameInvalid', 'dataID': 17882829, 'suppressable': False, 'bodyID': 259279, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1112}
 * {'messageKey': 'LocationNameInvalidBannedWord', 'dataID': 17882832, 'suppressable': False, 'bodyID': 259280, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1113}
 * {'messageKey': 'LocationNameInvalidFirstChar', 'dataID': 17882835, 'suppressable': False, 'bodyID': 259281, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1114}
 * {'messageKey': 'LocationNameInvalidLastChar', 'dataID': 17882838, 'suppressable': False, 'bodyID': 259282, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1115}
 * {'messageKey': 'LocationNameInvalidMaxLength', 'dataID': 17882841, 'suppressable': False, 'bodyID': 259283, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1116}
 * {'messageKey': 'LocationNameInvalidMaxSpaces', 'dataID': 17882844, 'suppressable': False, 'bodyID': 259284, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1117}
 * {'messageKey': 'LocationNameInvalidMinLength', 'dataID': 17882847, 'suppressable': False, 'bodyID': 259285, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1118}
 * {'messageKey': 'LocationNameInvalidSomeChar', 'dataID': 17882850, 'suppressable': False, 'bodyID': 259286, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1119}
 * {'messageKey': 'LocationNameInvalidTaken', 'dataID': 17882853, 'suppressable': False, 'bodyID': 259287, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 1120}
 */
/** @todo this is a good start, but will need a bit more logic to idiot-proof and finish  */
PyResult Command_tr(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    // i dont expect this to be used very often, so a bit of bloat is acceptable

    if (pClient == nullptr) // should never hit,
        throw CustomError("Translocate: Invalid Caller - Client sent NULL.");

    if (args.argCount() < 2)
        throw CustomError("Translocate: Missing Arguments (use '.tr help' for usage)");

    Client* pOtherClient(nullptr);
    const char* Help = "help";  // many uses.  avoid creating temp objects for every test
    bool me = false, item = false, player = false, fleet = false;
    Vector3d pt(NULL_ORIGIN);
    int locationID = 0, myLocationID = pClient->GetLocationID();

    if (args.argCount() == 2) { // single arg - help, locationID, {invalid}
        if (args.isNumber(1)) {
            // tr <me> to locationID
            locationID = atoi(args.arg(1).c_str());
        } else if (strcmp(args.arg(1).c_str(), Help) == 0) {
            //  {.tr help}  will display the following list of options in notification window
            std::ostringstream str; // for 'help' printing
            str << ".tr [required first arg] [optional second arg] [optional third arg] [optional fourth arg]<br>"; //120
            str << "1st arg = help|me|fleet|player name|shipID|itemID|locationID<br>"; //45
            str << "2nd arg = help|me|fleet|home|last|shipID|itemID|locationID|x coord|moon|planet<br>";  //85
            str << "3rd arg = me|fleet|home|last|shipID|itemID|locationID|y coords|moon|planet <br>"; //80
            str << "4th arg = fleet|home|last|shipID|itemID|locationID|z coords|moon|planet <br>"; //77
            str << "typical use is .tr locationID<br>";  //35
            str << "<br>As there are too many options to explain in this msg, a full usage list can be found on our forums.<br>";  //105
            int size = 500;
            char reply[size];
            snprintf(reply, size, str.str().c_str());
            pClient->SendInfoModalMsg(reply);
            return nullptr;
        } else if (strcmp(args.arg(1).c_str(), "dungeon") == 0) {
            // send player (and ship) to random place in current system to work on dungeon editing
            pt = sMapData.GetRandPointInSystem(pClient->GetSystemID());
            locationID = myLocationID;
        } else {
            // tr <me> to <locationName>?
            // this hits db directly, so test for possible sql injection code
            for (const auto &cur : badCharsSearch)
                if (EvE::icontains(args.arg(1), cur))
                    throw CustomError("Location contains invalid characters");
            locationID = db->GetSolarSystem(args.arg(1).c_str());
            if (!IsSolarSystemID(locationID)) {
                locationID = db->GetStation(args.arg(1).c_str());
                if (!IsStationID(locationID))
                    throw CustomError("Translocate: Name Argument is neither SolarSystem nor StationName");
            }
        }
    } else if (args.argCount() == 3) {  // 2 args - me, player, ship, item, fleet, {invalid} : help, home, last, ship, location, moon, planet, {invalid}
        // test for 'help' command
        if ((strcmp(args.arg(1).c_str(), Help) == 0)
        or (strcmp(args.arg(2).c_str(), Help) == 0))
            throw CustomError("Translocate: Invalid Arguments - 'help' not available for this command.");

            // decode first arg  -- me, shipID, charID, playerName, itemID {invalid}
        if (args.isNumber(1)) {     // charID, shipID, {invalid}
            int objectID = atoi(args.arg(1).c_str());
            if (IsCharacterID(objectID)) {
                pOtherClient = sEntityMgr.FindClientByCharID(objectID);
            } else if (IsPlayerItem(objectID)) {
                // get object's ownerID...this is rather powerful.
                InventoryItemRef iRef = sItemFactory.GetItemRef(objectID);
                if (iRef.get() == nullptr)
                    throw CustomError("Translocate: Invalid Arguments - target object was not found.");
                pOtherClient = sEntityMgr.FindClientByCharID(iRef->ownerID());
            } else if (IsNPC(objectID)) {
                throw CustomError("Translocate: Invalid Object - You really wanna relocate an NPC?");
            } else
                throw CustomError("Translocate: Invalid Object - %i is neither a character nor a ship", objectID);
        } else if (strcmp(args.arg(1).c_str(), "me") == 0) {
            // tr <me> to ?
            //  pClient doesnt change.  do nothing here
            me = true;
        } else if (strcmp(args.arg(1).c_str(), "ship") == 0) {
            // tr <ship|ship owner> to ?
            item = true;
        } else if (strcmp(args.arg(1).c_str(), "item") == 0) {
            // tr me to item
            item = true;
        } else if (strcmp(args.arg(1).c_str(), "fleet") == 0) {
            // tr <my fleet> to ?
            fleet = true;
            // not sure how im gonna do this one yet....
            if (!pClient->InFleet())
                throw CustomError("Translocate: Fleet Move - You are not in a fleet.");
            throw CustomError("Translocate: Fleet Move - This command is currently incomplete.");
        } else {
            // check for player name
            pOtherClient = sEntityMgr.FindClientByName(args.arg(1).c_str());
            if (pOtherClient == nullptr)
                throw CustomError("Translocate: Bad Name - %s is not online or is not a valid player name", args.arg(1).c_str());
        }
        // decode second arg    -- me, fleet, home, last, location, moon, planet, {invalid}
        if (args.isNumber(2)) {
            // tr <me|ship|player|fleet> to <locationID>
            locationID = atoi(args.arg(2).c_str());
        } else if (strcmp(args.arg(2).c_str(), "me") == 0) {
            // tr <me|ship|player|fleet> to me
            //  pClient doesnt change.  do nothing here
            me = true;
            locationID = myLocationID;  // this wont do anything if used as ".tr me me"
        } else if (strcmp(args.arg(2).c_str(), "home") == 0) {
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet 'home'...yet.");
            locationID = pClient->GetCloneStationID();
        } else if (strcmp(args.arg(2).c_str(), "ship") == 0) {
            // tr <me|ship|player|fleet> to <ship|ship owner>
            if (item)
                throw CustomError("Translocate: Ship Move - You cannot tr one ship to another ship...yet.");
            item = true;
        } else if (strcmp(args.arg(2).c_str(), "last") == 0) {
            // last station <me|player> was docked in
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet to last docked station...yet.");
            // if called with <player name>, <charID>, or <shipID>, then uses that char's (or owner's) last docked station
            if (pOtherClient != nullptr)
                locationID = pOtherClient->GetDockStationID();
            else
                locationID = pClient->GetDockStationID();
        } else if (strcmp(args.arg(2).c_str(), "moon") == 0) {
            // random moon in <me|player> current system
            pt = sMapData.GetRandPointOnMoon(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete");
        } else if (strcmp(args.arg(2).c_str(), "planet") == 0) {
            // random planet in <me|player> current system
            pt = sMapData.GetRandPointOnPlanet(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete");
        } else {
            if (me) {
                // tr me to <locationName>?
                // this hits db directly, so test for possible sql injection code
                for (const auto &cur : badCharsSearch)
                    if (EvE::icontains(args.arg(1), cur))
                        throw CustomError("Location contains invalid characters");
                locationID = db->GetSolarSystem(args.arg(1).c_str());
                if (!sDataMgr.IsSolarSystem(locationID)) {
                    locationID = db->GetStation(args.arg(1).c_str());
                    if (!sDataMgr.IsStation(locationID))
                        throw CustomError("Translocate: Name Argument is neither SolarSystem nor StationName");
                }
            } else {
                // what are we missing?
                throw CustomError("Translocate: Missing Arguments");
            }
        }
    } else if (args.argCount() == 4) { // 3 args - me, player, ship,  coords, {invalid} : me, home, last, location, {invalid} : last, moon, planet, {invalid}
        // test for 'help' command
        if ((strcmp(args.arg(1).c_str(), Help) == 0)
        or (strcmp(args.arg(2).c_str(), Help) == 0)
        or (strcmp(args.arg(3).c_str(), Help) == 0))
            throw CustomError("Translocate: Invalid Arguments - 'help' not available for this command.");

        // check for coords
        if ((args.isNumber(1))
        and (args.isNumber(2))
        and (args.isNumber(3)))
            throw CustomError("Translocate: Coords in current system - Use '.goto {x,y,z}' instead of this.");

        // decode first arg  -- me, shipID, charID, playerName, {invalid}
        if (args.isNumber(1)) {
            int objectID = atoi(args.arg(1).c_str());
            if (IsCharacterID(objectID)) {
                pOtherClient = sEntityMgr.FindClientByCharID(objectID);
            } else if (IsPlayerItem(objectID)) {
                // get object's ownerID
                pOtherClient = sEntityMgr.FindClientByCharID(objectID);
            } else
                throw CustomError("Translocate: Invalid Object - %i is neither a character nor a ship", objectID);
        } else if (strcmp(args.arg(1).c_str(), "me") == 0) {
            // tr <me> to ?
            //  pClient doesnt change.  do nothing here
            me = true;
        } else if (strcmp(args.arg(1).c_str(), "fleet") == 0) {
            // tr <my fleet> to ?
            fleet = true;
        } else {
            // this is either player name or invalid arg
            throw CustomError("Translocate: Invalid Arguments - searching by player name is incomplete at this time.");
        }

        // decode second arg    -- me, fleet, home, last, location, moon, planet, {invalid}
        if (args.isNumber(2)) {
            locationID = atoi(args.arg(2).c_str());
        } else if (strcmp(args.arg(2).c_str(), "fleet") == 0) {
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet to 'fleet'.");
            // tr <my|player> fleet to last, moon, planet, {invalid}
            fleet = true;
        } else if (strcmp(args.arg(2).c_str(), "me") == 0) {
            // tr <player|fleet> to me
            me = true;
            locationID = myLocationID;
        } else if (strcmp(args.arg(2).c_str(), "ship") == 0) {
            // tr <me|ship|player|fleet> to <ship|ship owner>
            if (item)
                throw CustomError("Translocate: Ship Move - You cannot tr one ship to another ship...yet.");
            item = true;
        } else if (strcmp(args.arg(2).c_str(), "home") == 0) {
            // tr <player|fleet> to <my|players> home
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet 'home'...yet.");
            locationID = pClient->GetCloneStationID();
        } else if (strcmp(args.arg(2).c_str(), "last") == 0) {
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet to last docked station...yet.");
            //  tr <player> me last -- tr <player> to my last docked station
            // last station client was docked in
            // if called with <player name> then uses that char's last station
            if (pOtherClient != nullptr)
                locationID = pOtherClient->GetDockStationID();
            else
                locationID = pClient->GetDockStationID();
        } else if (strcmp(args.arg(2).c_str(), "moon") == 0) {
            // random moon in client current system
            pt = sMapData.GetRandPointOnMoon(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete"));
        } else if (strcmp(args.arg(2).c_str(), "planet") == 0) {
            // random planet in client current system
            pt = sMapData.GetRandPointOnPlanet(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete"));
        } else {
            // what are we missing?
            throw CustomError("Translocate: Invalid Arguments");
        }

        // decode third arg     - last, moon, planet, {invalid}
        if (args.isNumber(3)) {
            // sending destination as itemID?
            locationID = atoi(args.arg(2).c_str());
        } else if (strcmp(args.arg(3).c_str(), "last") == 0) {
            if (fleet)
                throw CustomError("Translocate: Fleet Move - You cannot tr a fleet to last docked station...yet.");
            //  tr <player> me last -- tr <player> to my last docked station
            // last station client was docked in
            // if called with <player name> then uses that char's last station
            if (pOtherClient != nullptr)
                locationID = pOtherClient->GetDockStationID();
            else
                locationID = pClient->GetDockStationID();
        } else if (strcmp(args.arg(3).c_str(), "moon") == 0) {
            // random moon in client current system
            pt = sMapData.GetRandPointOnMoon(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete"));
        } else if (strcmp(args.arg(3).c_str(), "planet") == 0) {
            // random planet in client current system
            pt = sMapData.GetRandPointOnPlanet(pOtherClient == nullptr ? pClient->GetSystemID() : pOtherClient->GetSystemID());
            //throw CustomError("Translocate: This option is Incomplete"));
        } else {
            // what are we missing?
            throw CustomError("Translocate: Invalid Arguments");
        }

    } else if (args.argCount() == 5) { // 4 args - me, player, ship,  coords, {invalid} : me, home, last, location, {invalid} : moon, planet, {invalid}
        // test for 'help' command
        if ((strcmp(args.arg(1).c_str(), Help) == 0)
        or (strcmp(args.arg(2).c_str(), Help) == 0)
        or (strcmp(args.arg(3).c_str(), Help) == 0)
        or (strcmp(args.arg(4).c_str(), Help) == 0))
            throw CustomError("Translocate: Invalid Arguments - 'help' not available for this command.");

        // check for coords
        if ((args.isNumber(1))
        and (args.isNumber(2))
        and (args.isNumber(3))
        and (args.isNumber(4))) {
            // pClient is caller, args are systemID and coords (assumed)
            locationID = atoi(args.arg(1).c_str());
            if (!sDataMgr.IsSolarSystem(locationID))
                throw CustomError("Translocate: Invalid Arguments - locationID %u is not a SolarSystemID.", locationID);
            pt = Vector3d(atoi(args.arg(2).c_str()), atoi(args.arg(3).c_str()), atoi(args.arg(4).c_str()));

            pClient->JumpOutEffect(locationID);
            pClient->MoveToLocation(locationID, pt);
            pClient->JumpInEffect();

            return nullptr;
        }

        throw CustomError("Translocate: 4 args - This command is currently incomplete.");
    } else if (args.argCount() == 6) { // 5 args - me, player, ship, {invalid} : me, home, last, location,  coords, {invalid} : moon, planet, {invalid}
        // test for 'help' command
        if ((strcmp(args.arg(1).c_str(), Help) == 0)
        or (strcmp(args.arg(2).c_str(), Help) == 0)
        or (strcmp(args.arg(3).c_str(), Help) == 0)
        or (strcmp(args.arg(4).c_str(), Help) == 0)
        or (strcmp(args.arg(5).c_str(), Help) == 0))
            throw CustomError("Translocate: Invalid Arguments - 'help' not available for this command.");

        throw CustomError("Translocate: 5 args - This command is currently incomplete.");
    } else {
        throw CustomError("Translocate: Too Many Arguments");
    }

    if (fleet) {
        // this will take a lil bit of doing....
        throw CustomError("Translocate: Fleet Move - This command is currently incomplete.");
    }

//  need to test locationID here to verify its valid.

    if (!IsValidLocationID(locationID))
        throw CustomError("Translocate: Invalid Location %i", locationID);

    if (IsPlayerItem(locationID)) {
        // locationID is sent as player item.  this can be any celestial object, ship, pos, jetcan, wreck, etc.
        // this will take a lil bit of doing to get booleans right.
        InventoryItemRef iRef = sItemFactory.GetItemRef(locationID);
        if (item) { // tr to ship/item location
            pt = iRef->position();
            locationID = iRef->locationID();
        } else { // tr to ship/item owner location
            Client* pClient2 = sEntityMgr.FindClientByCharID(iRef->ownerID());
            if (pClient2 == nullptr) {
                pt = iRef->position();
                locationID = iRef->locationID();
            } else if (pClient2->IsDocked()) {
                pt = NULL_ORIGIN;
                locationID = pClient2->GetLocationID();
            } else {
                pt = pClient2->GetShipSE()->GetPosition();
                pt.MakeRandomPointOnSphere(100 + pClient->GetShipSE()->GetRadius() + pClient2->GetShipSE()->GetRadius());
                locationID = pClient2->GetSystemID();
            }
        }
    }

    /** @todo this needs to reset client bp/systemData for new system, if applicable */
    if (pOtherClient != nullptr) {
        pOtherClient->JumpOutEffect(pOtherClient->GetLocationID());
        pOtherClient->MoveToLocation(locationID, pt);
        pOtherClient->JumpInEffect();
    } else {
        pClient->JumpOutEffect(myLocationID);
        pClient->MoveToLocation(locationID, pt);
        pClient->JumpInEffect();
    }
    return nullptr;
}

static PyResult generic_createitem(Client* pClient, CommandDB *db, PyServiceMgr *services, const Seperator &args) {
    int typeID = -1;
    if (args.isNumber(1)) {
        typeID = atoi(args.arg(1).c_str());
    } else {
        // this hits db directly, so test for possible sql injection code
        for (const auto &cur : badCharsSearch)
            if (EvE::icontains(args.arg(1), cur))
                throw CustomError("Name contains invalid characters");
        std::map<uint32_t, std::string> matches;
        if (!db->ItemSearch(args.arg(1).c_str(), matches))
            throw CustomError("Item not found");

        if (matches.size() > 1) {
            auto c = matches.begin();
            auto e = matches.end();
            for (; c != e; c++) {
                _log(COMMAND__MESSAGE, "Got match: %s\n", c->second.c_str());

                // POSIX standard btw
                if (strcasecmp(c->second.c_str(), args.arg(1).c_str()) == 0)
                    typeID = c->first;
            }
            if (typeID == -1)
                throw CustomError("Item name is ambiguous.  Please use a full item name");

        } else if (matches.size() == 1) {
            auto cur = matches.begin();
            _log(COMMAND__MESSAGE,
                 "ItemSearch returned type: \"%s\" given \"%s\"\n",
                 cur->second.c_str(), args.arg(1).c_str());
            typeID = cur->first;
        }
    }
    if (typeID == -1)
        throw CustomError("Unable to find valid type to create");

    if (typeID < 34)
        throw CustomError("Invalid Type ID.");

    int qty = 1;
    if (2 < args.argCount()) {
        if (args.isNumber(2))
            qty = atoi(args.arg(2).c_str());
    }

    _log(COMMAND__MESSAGE, "Create %s %u times", args.arg(1).c_str(), qty);

    //create into their cargo hold unless they are docked in a station,
    //then stick it in their hangar instead.
    uint32 locationID = 0;
    EVEItemFlags flag;
    if (pClient->IsInSpace()) {
        locationID = pClient->GetShipID();
        flag = flagCargoHold;
    } else {
        locationID = pClient->GetStationID();
        flag = flagHangar;
    }

    ItemData idata(
        typeID,
        pClient->GetCharacterID(),
                   locTemp, //temp location
                   flag,
                   qty
    );

    InventoryItemRef iRef = sItemFactory.SpawnItem(idata);
    if (iRef.get() == nullptr)
        throw CustomError("Unable to create item of type %s.", args.arg(1).c_str());

    //Move to location
    if (pClient->IsInSpace())
        pClient->GetShip()->AddItemByFlag(flag, iRef);
    else
        iRef->Move(locationID, flag, true);

    iRef->SaveItem();

    return new PyInt(iRef.get()->itemID());
}

PyResult Command_create(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    if (args.argCount() < 2) {
        throw CustomError("Correct Usage: /create [typeID|\"Type Name\"] [qty] [where]");
    }
    return generic_createitem(pClient, db, services, args);
}

PyResult Command_createitem(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    if (args.argCount() < 2) {
        throw CustomError("Correct Usage: /createitem [typeID|\"Type Name\"] [qty] [where]");
    }
    return generic_createitem(pClient, db, services, args);
}


PyResult Command_kill(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (args.argCount() == 2) {
        if (!args.isNumber(1)) {
            throw CustomError("Argument 1 should be a character ID");
        }
        int entity = atoi(args.arg(1).c_str());

        InventoryItemRef itemRef = sItemFactory.GetShipRef(entity);
        if (itemRef.get() == NULL)
            throw CustomError("/kill NOT supported on non-ship types at this time");

        SpaceEntity* shipEntity = pClient->SystemMgr()->GetSE(entity);
        if (shipEntity == nullptr) {
            sLog.Error("GMCommands - Command_kill()", "Cannot process this object, aborting kill: %s [%u]", itemRef->name(), itemRef->itemID());
            throw CustomError("/kill cannot process this object");
        } else {
            pClient->SystemMgr()->RemoveEntity(shipEntity);
            if (shipEntity->IsNPCSE()) {
                NPC* npcEntity = shipEntity->GetNPCSE();
                Damage fatal_blow(pClient->GetShipSE(),true);
                npcEntity->Killed(fatal_blow);
                delete npcEntity;
            } else {
                Damage fatal_blow(pClient->GetShipSE(),true);
                shipEntity->Killed(fatal_blow);
                itemRef->Delete();
            }
        }
    } else
        throw CustomError("Correct Usage: /kill <entityID>");

    return nullptr;
}

PyResult Command_killallnpcs(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");
    if (args.argCount() != 1)
        throw CustomError("Correct Usage: /killallnpcs");
    if (pClient->GetShipSE() == nullptr)
        throw CustomError("ShipSE invalid.");
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        throw CustomError("SysBubble invalid.");

    std::map< uint32, SpaceEntity* > entityVec;
    pClient->GetShipSE()->SysBubble()->GetEntities(entityVec);
    for (auto& cur : entityVec) {
        if (cur.second == nullptr)
            continue;
        if (cur.second->IsNPCSE()) {
            Damage fatal_blow(pClient->GetShipSE(),true);
            cur.second->GetNPCSE()->Killed(fatal_blow);
        }
    }

    return nullptr;
}

PyResult Command_unspawn(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
#define DEFAULT_RANGE 500000
    if (!pClient->IsInSpace()) {
        throw CustomError("You must be in space to unspawn things.");
    }

    if (pClient->GetShipSE() == nullptr) {
            throw CustomError("/unspawn failed. You don't appear to have a ship?");
    }
    int target_index = cmd_find_nth_noneq(args, 1);
    uint32 target = 0;
    if (target_index > 0) {
        if (!args.isNumber(target_index)) {
            throw CustomError("/unspawn called with non number");
        }
        target = atoi(args.arg(target_index).c_str());
    }

    std::string range_str = cmd_parse_eq_arg(args, "range=");
    std::string only_str = cmd_parse_eq_arg(args, "only=");

    codelog(COMMAND__ERROR, "unspawn got: %s %s %u",
            range_str.c_str(), only_str.c_str(), target);

    uint32 range = DEFAULT_RANGE;

    if (range_str.size() > 0) {
        if (!IsNumber(range_str)) {
            throw CustomError("/unspawn with range=x must be a number");
        }
        range = atoi(range_str.c_str());
    }

    if ((range != DEFAULT_RANGE or
            only_str.size() > 0) and
            target != 0) {
            throw CustomError("/unspawn cannot be called with an explicit target and either range= or only=");
    }

    if (target != 0) {
        InventoryItemRef iRef = sItemFactory.GetItemRef(target);
        SpaceEntity *sys_entity = pClient->SystemMgr()->GetSE(target);
        if (sys_entity == nullptr) {
            throw CustomError("/unspawn failed.  Item %u not found.", target);
        }

        pClient->SystemMgr()->RemoveEntity(sys_entity);
        iRef->Delete();
        codelog(COMMAND__MESSAGE, "/unspawn called with single target successful");
        return PyStatic.NewTrue();
    }

    if (only_str.size() == 0) {
        throw CustomError("/unspawn usage:<br>  /unspawn [itemID]<br>/unspawn only=category|group<br>If using only the default range is 10k.  You can set this by adding range=x in meters");
    }

    bool is_category_match = false;
    bool is_group_match = false;
    uint16 match_id = 0;

    if (strcmp(only_str.c_str(), "categoryDrone") == 0) {
        match_id = EVEDB::invCategories::Drone;
        is_category_match = true;
    } else if (strcmp(only_str.c_str(), "groupWreck") == 0) {
        match_id = EVEDB::invGroups::Wreck;
        is_group_match = true;
    } else {
        throw CustomError("only='%s' not a supported group or category", only_str.c_str());
    }

    SystemBubble *pBubble = pClient->GetShipSE()->SysBubble();
    if (pBubble == nullptr) {
        throw CustomError("/unspawn failed.  You don't appear to be in a bubble.  Try /update");
    }

    Vector3d player_pos = pClient->GetShipSE()->GetPosition();
    Vector3d delta;
    std::map< uint32, SpaceEntity* > entMap;
    pBubble->GetEntities(entMap);
    for (auto& cur : entMap) {
        if (is_group_match and match_id != cur.second->GetGroupID()) {
            codelog(COMMAND__ERROR, "m: g%d c%d skipping match_id %u groupID %u",
                    is_group_match, is_category_match, match_id, cur.second->GetGroupID());
            continue;
        }
        if (is_category_match and match_id != cur.second->GetCategoryID()) {
            codelog(COMMAND__ERROR, "m: g%d c%d skipping match_id %u categoryID %u",
                    is_group_match, is_category_match, match_id, cur.second->GetGroupID());
            continue;
        }

        delta = cur.second->GetPosition() - player_pos;
        double dist = delta.Length();
        if (dist > range)
            continue;

        cur.second->Delete();
    }

#undef DEFAULT_RANGE

    return PyStatic.NewTrue();
}

PyResult Command_location(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");/*
    if (pClient->GetShipSE()->DestinyMgr() == nullptr)
        pClient->SetDestiny(NULL_ORIGIN);*/
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());

    SystemBubble *pBubble = pClient->GetShipSE()->SysBubble();
    if (pBubble == nullptr) {
        sBubbleMgr.Add(pClient->GetShipSE());
        pBubble = pClient->GetShipSE()->SysBubble();
    }
    uint16 bubble = pBubble->GetID();

    // todo: fix me
    const Vector3d &loc = pClient->GetShipSE()->GetPosition();
    const Vector3d &vel = pClient->GetShipSE()->GetVelocity();

    char reply[140];
    snprintf(reply, 140,
             "SystemID: %u  BubbleID: %u<br>"
             "x: %.2f<br>"
             "y: %.2f<br>"
             "z: %.2f<br>"
             "speed: %.1f",
             pClient->GetSystemID(), bubble,
             loc.x, loc.y, loc.z,
             vel.Length()
    );

    pClient->SendInfoModalMsg(reply);

    return new PyString(reply);
}

PyResult Command_syncloc(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");/*
    if (pClient->GetShipSE()->DestinyMgr() == nullptr)
        pClient->SetDestiny(NULL_ORIGIN);*/
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());
    if (pClient->IsSessionChange()) {
        pClient->SendInfoModalMsg("Session Change Active.  Wait %u seconds before issuing another command.",
                                  pClient->GetSessionChangeTime());
        return new PyString("SessionChange Active.  Request Denied.");
    }

    //pClient->GetShipSE()->DestinyMgr()->SetPosition(pClient->GetShipSE()->GetPosition(), true);
    pClient->SetSessionTimer();

    return new PyString("Position synchronized.");
}

PyResult Command_syncpos(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");/*
    if (pClient->GetShipSE()->DestinyMgr() == nullptr)
        pClient->SetDestiny(NULL_ORIGIN);*/
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());
    if (pClient->IsSessionChange()) {
        pClient->SendInfoModalMsg("Session Change Active.  Wait %u seconds before issuing another command.",
                                  pClient->GetSessionChangeTime());
        return new PyString("SessionChange Active.  Request Denied.");
    }

    pClient->GetShipSE()->SysBubble()->SyncPos();
    pClient->SetSessionTimer();

    return new PyString("All Positions synchronized.");
}

PyResult Command_update(Client* pClient, CommandDB *db, PyServiceMgr *services, const Seperator &args) {
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");
    ShipSE* pShipSE = pClient->GetShipSE();
    if (pShipSE->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());
    if (pClient->IsSessionChange()) {
        pClient->SendInfoModalMsg("Session Change Active.  Wait %u seconds before issuing another command.",
                                  pClient->GetSessionChangeTime());
        return new PyString("SessionChange Active.  Request Denied.");
    }

    SystemBubble *pBubble = pShipSE->SysBubble();
    if (pBubble == nullptr) {
        sBubbleMgr.Add(pShipSE);
        pBubble = pShipSE->SysBubble();
    }
    pBubble->SendAddBalls(pShipSE);

    pClient->SetStateSent(false);
    pShipSE->SystemMgr()->SendBallPark(pShipSE);
    pClient->SetSessionTimer();
    return new PyString("Update sent.");
}

PyResult Command_sendstate(Client* pClient, CommandDB *db, PyServiceMgr *services, const Seperator &args) {
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");
    ShipSE* pShipSE = pClient->GetShipSE();
    if (pShipSE->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());
    if (pClient->IsSessionChange()) {
        pClient->SendInfoModalMsg("Session Change Active.  Wait %u seconds before issuing another command.",
                                  pClient->GetSessionChangeTime());
        return new PyString("SessionChange Active.  Request Denied.");
    }

    pClient->SetStateSent(false);
    pShipSE->SystemMgr()->SendBallPark(pShipSE);
    pClient->SetSessionTimer();
    return new PyString("Update sent.");
}

PyResult Command_addball(Client* pClient, CommandDB *db, PyServiceMgr *services, const Seperator &args) {
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");/*
    if (pClient->GetShipSE()->DestinyMgr() == nullptr)
        pClient->SetDestiny(NULL_ORIGIN);*/
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());

    SystemBubble *pBubble = pClient->GetShipSE()->SysBubble();
    if (pBubble == nullptr) {
        sBubbleMgr.Add(pClient->GetShipSE());
        pBubble = pClient->GetShipSE()->SysBubble();
    }
    pBubble->SendAddBalls(pClient->GetShipSE());

    return new PyString("Update sent.");
}

PyResult Command_addball2(Client* pClient, CommandDB *db, PyServiceMgr *services, const Seperator &args) {
    if (!pClient->IsInSpace())
        throw CustomError("You're not in space.");/*
    if (pClient->GetShipSE()->DestinyMgr() == nullptr)
        pClient->SetDestiny(NULL_ORIGIN);*/
    if (pClient->GetShipSE()->SysBubble() == nullptr)
        pClient->EnterSystem(pClient->GetSystemID());

    SystemBubble *pBubble = pClient->GetShipSE()->SysBubble();
    if (pBubble == nullptr) {
        sBubbleMgr.Add(pClient->GetShipSE());
        pBubble = pClient->GetShipSE()->SysBubble();
    }
    pBubble->SendAddBalls2(pClient->GetShipSE());

    return new PyString("Update sent.");
}

PyResult Command_cloak(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args)
{
    if (args.argCount() == 1) {
        if (pClient->IsInSpace()) {/*
            if (pClient->GetShipSE()->GetMoveData()->IsCloaked()) {
                pClient->GetShipSE()->DestinyMgr()->UnCloak();
            } else {
                pClient->GetShipSE()->DestinyMgr()->Cloak();
            }*/
        } else {
            throw CustomError("ERROR!  You must be in space to cloak!");
        }
    } else {
        throw CustomError("Correct Usage: /cloak");
    }

    return nullptr;
}

PyResult Command_hop(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    /*22:49:01 W GMCommands: Command_hop(): This command passes args.argCount() = 1.
     * sm.RemoteSvc('slash').SlashCmd('/hop %s' % distance)
     */
    return nullptr;
}

//13:54:11 W GMCommands: Command_sov(): This command passes args.argCount() = 3.
PyResult Command_sov(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    sLog.Warning("GMCommands: Command_sov()", "This command passes args.argCount() = %zu.", args.argCount());
    /*
     *  ' /sov complete ' + str(itemID)
     */
    /*
     * 16:40:32 [CmdDump]   Call Arguments:
     * 16:40:32 [CmdDump]       Tuple: 1 elements
     * 16:40:32 [CmdDump]         [ 0] String: '/sov complete 140035963'
     */
    return nullptr;
}

//13:54:11 W GMCommands: Command_pos(): This command passes args.argCount() = 3.
PyResult Command_pos(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    sLog.Warning("GMCommands: Command_pos()", "This command passes args.argCount() = %zu.", args.argCount());

    /*
     * ' /pos online ' + str(itemID)
     * ' /pos unanchor ' + str(itemID)
     * ' /pos anchor ' + str(itemID)
     * ' /pos offline ' + str(itemID)
     * ' /pos fuel [itemID]
     */

    /*
     * 16:39:26 [CmdDump]   Call Arguments:
     * 16:39:26 [CmdDump]       Tuple: 1 elements
     * 16:39:26 [CmdDump]         [ 0] String: '/pos offline 140035963'
     */
    return nullptr;
}

PyResult Command_stresstest(Client* pClient, CommandDB* db, PyServiceMgr* services, const Seperator& args) {
    if (pClient == nullptr) // should never hit,
        throw CustomError("StressTest: Invalid Caller - Client sent NULL.");

    if (args.argCount() < 2)
        throw CustomError("StressTest: Missing Arguments (use '.stresstest help' for usage)");

    if (args.argCount() > 4)
        throw CustomError("StressTest: Too Many Arguments");

    Vector3d pt(NULL_ORIGIN);
    SystemManager* pSysMgr = pClient->SystemMgr();
    // eventually we can change this to use random belt or make bubble
    if (pClient->GetShipSE() == nullptr)
        throw CustomError("StressTest: You must be in space.");

    SystemBubble* pBubble = pClient->GetShipSE()->SysBubble();
    if (pBubble == nullptr)
        throw CustomError("StressTest: You are not in an active bubble.");

/*  design notes:
 *      .stresstest spawn <npc|ship> <count> [typeid] [spread]
 *      .stresstest mode <idle|orbit|swarm|warp|combat|follow|random>
 *      .stresstest status
 *      .stresstest clear [all]
 *      .stresstest ttl <minutes>
 */

    if (args.isNumber(1)) {
        throw CustomError("StressTest: Invalid - number as first Argument");
    } else if (strcmp(args.arg(1).c_str(), "help") == 0) {
        //  {.tr help}  will display the following list of options in notification window
        std::ostringstream str; // for 'help' printing
        str << "StressTest Command Processor - Help File<br>"; //120
        str << ".stresstest <help|spawn|mode|status|clear|ttl><br>"; //120
        str << " spawn <count> [factionID]<br>";  //85
        str << " mode <idle|orbit|swarm|warp|combat|follow|random><br>"; //80
        str << " wrecks <on|off|toggle><br>";
        str << " clear <all><br>"; //77
        str << " ttl <minutes><br>"; //77
        str << " battle <fleet count> <ships per fleet><br>";
        str << "typical use is .stresstest spawn 10<br>";  //35
        str << "NOTE: all commands should be lower-case.<br>"; //77
        str << "NOTE2: large fleets should use <alt><shift>x to turn off brackets.<br>"; //77
        int size = 500;
        char reply[size];
        snprintf(reply, size, str.str().c_str());
        pClient->SendInfoModalMsg(reply);
        return nullptr;
    } else if (strcmp(args.arg(1).c_str(), "ttl") == 0) {
        uint32 ttl = 0;
        if (args.isNumber(2)) {
            ttl = atoi(args.arg(2).c_str());
        } else {
            throw CustomError("StressTest: <ttl> should be a number.");
        }
        sStressTest.SetTTL(ttl);
        pClient->SendNotifyMsg("StressTest: TTL set to %u minutes.", ttl);
    } else if (strcmp(args.arg(1).c_str(), "wrecks") == 0) {
        bool wrecks = sConfig.server.StressWrecks;
        if (args.argCount() > 2) {
            if (strcmp(args.arg(2).c_str(), "on") == 0) {
                wrecks = true;
            } else if (strcmp(args.arg(2).c_str(), "off") == 0) {
                wrecks = false;
            } else if (strcmp(args.arg(2).c_str(), "toggle") == 0) {
                wrecks = !wrecks;
            } else {
                pClient->SendNotifyMsg("StressTest: Invalid wrecks arg.");
                wrecks = false;
            }
        } else {
            wrecks = !wrecks;
        }
        sConfig.server.StressWrecks = wrecks;
        pClient->SendNotifyMsg("StressTest: Wreck creation %s.", wrecks ? "enabled":"disabled");
        return nullptr;
    } else if (strcmp(args.arg(1).c_str(), "battle") == 0) {
        uint8 ships = 0;
        uint8 fleets = 0;
        // start with highest and fall thru for remaining args
        switch (args.argCount()) {
            case 4:  {
                if (args.isNumber(3)) {
                    // eventually this will be a faction, either id or name
                    ships = atoi(args.arg(3).c_str());
                } else {
                    throw CustomError("StressTest: <ships per fleet> should be a number.");
                }
            }
            case 3:  {
                if (args.isNumber(2)) {
                    fleets = atoi(args.arg(2).c_str());
                } else {
                    throw CustomError("StressTest: <fleet count> should be a number.");
                }
            } break;
            default: {
                throw CustomError("StressTest: Missing Arguments (use '.stresstest help' for usage)");
            } break;
        }
        sStressTest.Battle(pSysMgr, pBubble, fleets, ships);
        pClient->SendNotifyMsg("StressTest: Note: Battle may take up to 45 seconds for all fleets to arrive and engage.");
        return nullptr;
    } else if (strcmp(args.arg(1).c_str(), "status") == 0) {
        sStressTest.Status(pClient);
        return nullptr;
    } else if (strcmp(args.arg(1).c_str(), "clear") == 0) {
        if (args.argCount() > 2 && strcmp(args.arg(2).c_str(), "all") == 0) {
            sStressTest.ClearAll();
            pClient->SendNotifyMsg("StressTest: All fleets cleared universe-wide.");
        } else {
            sStressTest.Clear(pBubble->GetID());
            pClient->SendNotifyMsg("StressTest: Cleared fleet in bubble %u.", pBubble->GetID());
        }
    } else if (strcmp(args.arg(1).c_str(), "spawn") == 0) {
        // test for all possible args for 'spawn'
        uint32 factionID = 0;
        uint8 count = 0;
        // start with highest and fall thru for remaining args
        switch (args.argCount()) {
            case 4:  {
                if (args.isNumber(3)) {
                    // eventually this will be a faction, either id or name
                    factionID = atoi(args.arg(3).c_str());
                    if (!IsFactionID(factionID))
                        throw CustomError("StressTest: <factionID> should be a factionID (500001-500022).");
                } else {
                    throw CustomError("StressTest: <factionID> should be a number.");
                }
            }
            case 3:  {
                if (args.isNumber(2)) {
                    count = atoi(args.arg(2).c_str());
                } else {
                    throw CustomError("StressTest: <count> should be a number.");
                }
            } break;
            default: {
                throw CustomError("StressTest: Missing Arguments (use '.stresstest help' for usage)");
            } break;
        }
        sStressTest.Spawn(pSysMgr, pBubble, count, factionID);
        pClient->SendNotifyMsg("StressTest: Spawned %u ships.", count);
    } else if (strcmp(args.arg(1).c_str(), "mode") == 0) {
        // set mode for all stress fleets  <idle|orbit|swarm|warp|combat|follow|random>
        if (strcmp(args.arg(2).c_str(), "idle") == 0) {
            // this mode doesnt require a target
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Idle);
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Idle.");
        } else if (strcmp(args.arg(2).c_str(), "orbit") == 0) {
            // this mode doesnt require a target
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Orbit);
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Orbit.");
        } else if (strcmp(args.arg(2).c_str(), "swarm") == 0) {
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Swarm, pClient->GetShipSE());
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Swarm.");
        } else if (strcmp(args.arg(2).c_str(), "warp") == 0) {
            // this mode doesnt require a target
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Warp);
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Warp.");
        } else if (strcmp(args.arg(2).c_str(), "combat") == 0) {
            // this mode doesnt require a target
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Combat);
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Combat.");
        } else if (strcmp(args.arg(2).c_str(), "follow") == 0) {
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Follow, pClient->GetShipSE());
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Follow.");
        } else if (strcmp(args.arg(2).c_str(), "random") == 0) {
            sStressTest.SetMode(pBubble->GetID(), StressTestMgr::Mode::Random, pClient->GetShipSE());
            pClient->SendNotifyMsg("StressTest: Fleet Mode set to Random.");
        } else {
            throw CustomError("StressTest: Missing Arguments (use '.stresstest help' for usage)");
        }
    }

    return nullptr;
}
