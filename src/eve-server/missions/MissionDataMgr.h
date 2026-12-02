
 /**
  * @name MissionDataMgr.h
  *   memory object caching system for managing and saving ingame data specific to missions
  *
  * @Author:        Allan
  * @date:      24 June 2018
  *
  */


#ifndef _EVE_SERVER_MISSION_DATAMANAGER_H__
#define _EVE_SERVER_MISSION_DATAMANAGER_H__


#include "../eve-server.h"
#include "missions/MissionDB.h"


class MissionDataMgr
: public Singleton< MissionDataMgr >
{
public:
    MissionDataMgr();
    ~MissionDataMgr();

    int                 Initialize();

    void                Clear();
    void                Close()                         { Clear(); }

    void                CreateStatusPage();

    void                Process();

    void                AddMissionOffer(uint32 charID, Mission::Offer& data);
    void                UpdateMissionData(uint32 charID, Mission::Offer& data);
    void                RemoveMissionOffer(uint32 charID, Mission::Offer& data);
    void                LoadMissionOffers(uint32 charID, std::vector<Mission::Offer>& data);
    void                LoadAgentOffers(const uint32 agentID, std::map<uint32, Mission::Offer>& data);
    // this clears offer data before populating
    void                CreateMissionOffer(uint8 typeID, uint8 level, uint8 raceID, bool important, Mission::Offer& data);

    std::string         GetTypeName(uint8 typeID);
    std::string         GetTypeLabel(uint8 typeID);

    PyString*           GetKillRes()                    { PyIncRef(KillPNG); return KillPNG; }
    PyString*           GetMiningRes()                  { PyIncRef(MiningPNG); return MiningPNG; }
    PyString*           GetCourierRes()                 { PyIncRef(CourierPNG); return CourierPNG; }
    PyString*           GetTalkPNG()                    { PyIncRef(TalkPNG); return TalkPNG; }
    PyString*           GetSmashPNG()                   { PyIncRef(SmashPNG); return SmashPNG; }
    PyString*           GetInteractPNG()                { PyIncRef(InteractPNG); return InteractPNG; }

protected:
    void                Populate();

private:
    //  mission png resources...
    PyString* InteractPNG;
    PyString* CourierPNG;
    PyString* MiningPNG;
    PyString* KillPNG;
    PyString* TalkPNG;
    PyString* SmashPNG;

    std::map<std::string, uint32> m_names;
    std::multimap<uint32, Mission::Offer> m_offers;       // charID/data     current mission offers by charID
    std::multimap<uint32, Mission::Offer> m_aoffers;      // agentID/data    current mission offers by agentID
    std::multimap<uint32, Mission::Offer> m_xoffers;      // charID/data     expired/completed offers by charID
    std::multimap<uint8, Mission::Data::Courier> m_courier;        // level/data
    std::multimap<uint8, Mission::Data::Courier> m_courierImp;     // level/data
    std::multimap<uint8, Mission::Data::Courier> m_mining;         // level/data
    std::multimap<uint8, Mission::Data::Generic> m_encounter;      // level/data
    std::multimap<uint8, Mission::Data::Generic> m_encounterImp;   // level/data
    std::multimap<uint8, Mission::Data::Generic> m_missions;       // level/data
    std::multimap<uint8, Mission::Data::Generic> m_missionsImp;    // level/data
};

//Singleton
#define sMissionDataMgr \
( MissionDataMgr::get() )


#endif  // _EVE_SERVER_MISSION_DATAMANAGER_H__
