/**
 * Wormhole.h
 *      this is the class for wormholes
 *
 * @Author:     Allan
 * @Version:    0.51
 * @Date:       9Dec26
 */

#pragma once


#include "PyService.h"
#include "system/Celestial.h"

class WormHoleSvc
: public PyService
{
public:
    // default c'tor
    WormHoleSvc() =delete;
    // main c'tor
    WormHoleSvc(PyServiceMgr *mgr);
    // copy c'tor
    WormHoleSvc(const WormHoleSvc& oth) =delete;
    // move c'tor
    WormHoleSvc(WormHoleSvc&& oth) noexcept =default;
    // copy assignment
    WormHoleSvc& operator=(const WormHoleSvc& oth) =delete;
    // move assignment
    WormHoleSvc& operator=(WormHoleSvc&& oth) =default;
    // d'tor
    virtual ~WormHoleSvc();

protected:
    class Dispatcher;
    Dispatcher *const m_dispatch;

    //WormholeDB m_db;
    PyCallable_DECL_CALL(WormholeJump);
};

class WormholeSE : public CelestialSE {
public:
    // default c'tor
    WormholeSE() =delete;
    // main c'tor
    WormholeSE(CelestialObjectRef self, PyServiceMgr& services, SystemManager* system);
    // copy c'tor
    WormholeSE(const WormholeSE& oth) =delete;
    // move c'tor
    WormholeSE(WormholeSE&& oth) noexcept =default;
    // copy assignment
    WormholeSE& operator=(const WormholeSE& oth) =delete;
    // move assignment
    WormholeSE& operator=(WormholeSE&& oth) =default;
    // d'tor
    virtual ~WormholeSE()                               { /* Do nothing here */ }

    /* class type pointer querys. */
    virtual const char*         GetSEType()             { return "Wormhole SE"; }
    virtual WormholeSE*          GetWormholeSE()        { return this; }
    /* class type tests. */
    /* Base */
    virtual bool                IsWormholeSE()          { return true; }

    /* SpaceEntity interface */
    virtual void                EncodeStateData(Buffer& into);

    virtual PyDict*             MakeSlimItem();

    void                        AddJump()               { ++m_count; }

// we have ~27 unused wh-named attribs we can use here for number-type data.  this will drastically cut down on member objects
private:
    int64   m_expiryDate;
    float   m_wormholeSize;
    uint16  m_count;
    uint16  m_dunSpawnID;
    uint16  m_nebulaType;
    int8    m_wormholeAge;

    //m_destSystemID, m_destWormholeID / WormholeSE* m_pairedWH, m_remainingMass, m_maxJumpMass, m_expiryTime, m_count, m_wormholeAge, m_wormholeSize, m_nebulaType

};

namespace WormHole {
    struct Class {
        enum {
            Unknown1    = 0,
            Unknown2    = 1,
            Unknown3    = 2,
            Unknown4    = 3,
            Dangerous1  = 4,
            Dangerous2  = 5,
            Deadly      = 6,
            HiSec       = 7,
            LoSec       = 8,
            NullSec     = 9
        };
    };

    struct Age {
        enum {
            New = 0,
            Adolescent = 1,
            Decaying = 2,
            Closing = 3
        };
    };

    struct Size {
        // these are fuzzy logic (x/10)
        enum {
            Full = 10,
            Reduced = 5,
            Disrupted = 1
        };
    };
}

/**
                wormholeClasses = {
                 0: 'UI/Wormholes/Classes/Space',
                 1: 'UI/Wormholes/Classes/UnknownSpace',
                 2: 'UI/Wormholes/Classes/UnknownSpace',
                 3: 'UI/Wormholes/Classes/UnknownSpace',
                 4: 'UI/Wormholes/Classes/UnknownSpace',
                 5: 'UI/Wormholes/Classes/DeepUnknownSpace',
                 6: 'UI/Wormholes/Classes/DeepUnknownSpace',
                 7: 'UI/Wormholes/Classes/HighSecuritySpace',
                 8: 'UI/Wormholes/Classes/LowSecuritySpace',
                 9: 'UI/Wormholes/Classes/NullSecuritySpace'}



            if invtype.groupID == const.groupWormhole:
                desc2 = ''
                slimItem = sm.StartService('michelle').GetItem(itemID)
                if slimItem:
                    wormholeClasses = {0: 'UI/Wormholes/Classes/UnknownSpaceDescription',
                     1: 'UI/Wormholes/Classes/UnknownSpaceDescription',
                     2: 'UI/Wormholes/Classes/UnknownSpaceDescription',
                     3: 'UI/Wormholes/Classes/UnknownSpaceDescription',
                     4: 'UI/Wormholes/Classes/DangerousUnknownSpaceDescription',
                     5: 'UI/Wormholes/Classes/DangerousUnknownSpaceDescription',
                     6: 'UI/Wormholes/Classes/DeadlyUnknownSpaceDescription',
                     7: 'UI/Wormholes/Classes/HighSecuritySpaceDescription',
                     8: 'UI/Wormholes/Classes/LowSecuritySpaceDescription',
                     9: 'UI/Wormholes/Classes/NullSecuritySpaceDescription'}
                    wClass = localization.GetByLabel(wormholeClasses.get(slimItem.otherSolarSystemClass))
                    if slimItem.wormholeAge >= 3:
                        wAge = localization.GetByLabel('UI/InfoWindow/WormholeAgeAboutToClose')
                    elif slimItem.wormholeAge >= 2:
                        wAge = localization.GetByLabel('UI/InfoWindow/WormholeAgeReachingTheEnd')
                    elif slimItem.wormholeAge >= 1:
                        wAge = localization.GetByLabel('UI/InfoWindow/WormholeAgeStartedDecaying')
                    elif slimItem.wormholeAge >= 0:
                        desc2 += localization.GetByLabel('UI/InfoWindow/WormholeAgeNew') + '<br>'
                        wAge = localization.GetByLabel('UI/InfoWindow/WormholeAgeNew')
                    else:
                        wAge = ''
                    if slimItem.wormholeSize < 0.5:
                        remaining = localization.GetByLabel('UI/InfoWindow/WormholeSizeStabilityCriticallyDisrupted')
                    elif slimItem.wormholeSize < 1:
                        remaining = localization.GetByLabel('UI/InfoWindow/WormholeSizeStabilityReduced')
                    else:
                        remaining = localization.GetByLabel('UI/InfoWindow/WormholeSizeNotDisrupted')
                    desc = localization.GetByLabel('UI/InfoWindow/WormholeDescription', wormholeName=desc, wormholeClass=wClass, wormholeAge=wAge, remaining=remaining)



                 */