/**
 * Wormhole.cpp
 *      this is the class for wormholes
 *
 * @Author:     Allan
 * @Version:    0.51
 * @Date:       9Dec26
 */


#include "../eve-server.h"

#include "PyServiceCD.h"
#include "StaticDataMgr.h"
#include "system/Celestial.h"
#include "system/SystemManager.h"
#include "system/Wormhole.h"



PyCallable_Make_InnerDispatcher(WormHoleSvc)

WormHoleSvc::WormHoleSvc(PyServiceMgr *mgr)
: PyService(mgr, "wormholeMgr"),
  m_dispatch(new Dispatcher(this))
{
    _SetCallDispatcher(m_dispatch);

    PyCallable_REG_CALL(WormHoleSvc, WormholeJump);
}

WormHoleSvc::~WormHoleSvc() {
    delete m_dispatch;
}

/*{'messageKey': 'CantEnterWormholeGlobalCriminalFlag', 'dataID': 17877563, 'suppressable': False, 'bodyID': 257299, 'messageType': 'info', 'urlAudio': '', 'urlIcon': '', 'titleID': 257298, 'messageID': 2844}
 * {'messageKey': 'CantEnterWormholeWhileCloaked', 'dataID': 17877181, 'suppressable': False, 'bodyID': 257153, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 2783}
 * {'messageKey': 'CantEnterWormholeWhileModuleActive', 'dataID': 17877772, 'suppressable': False, 'bodyID': 257379, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 2784}
 * {'messageKey': 'CantOnlineSovInWormhole', 'dataID': 17877461, 'suppressable': False, 'bodyID': 257260, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 2935}
 * {'messageKey': 'CantTargetWhileEnteringWormhole', 'dataID': 17877231, 'suppressable': False, 'bodyID': 257172, 'messageType': 'notify', 'urlAudio': '', 'urlIcon': '', 'titleID': None, 'messageID': 2798}
 *
 *
 *
 */
PyResult WormHoleSvc::Handle_WormholeJump( PyCallArgs& call ) {
  /**
      sm.RemoteSvc('wormholeMgr').WormholeJump, itemID)
      */
  sLog.White("WormHoleSvc", "Handle_WormholeJump() size=%zu", call.tuple->size() );
  if (is_log_enabled(SERVICE__CALL_DUMP))
    call.Dump(SERVICE__CALL_DUMP);

    //call.client->WormholeJump();

    /* return error msg from this call, if applicable, else nodeid and timestamp */
    return new PyLong(GetFileTimeNow());
}


// verify this is using temp ids (we're not saving wormhole data/w-space)
WormholeSE::WormholeSE(CelestialObjectRef self, PyServiceMgr& services, SystemManager* system)
: CelestialSE(self, services, system)
{

// change this to an Init() method and use repurposed attribs.
    m_count = 0;
    m_wormholeAge = WormHole::Age::Adolescent;
    m_wormholeSize = (WormHole::Size::Full / 10);
    // just guessing here....
    m_expiryDate = GetFileTimeNow() + EvE::Time::Day;
    m_nebulaType = 11785;  // data found in eveGraphics table.  yes.  11781 - 11786 (class 1-6)  -3715 doesnt work
    // no clue what this is...may not be used.  seen 33, 263, 27 in logs
    m_dunSpawnID = 0;
}

void WormholeSE::EncodeStateData(Buffer& into)
{
    using namespace Destiny;
    BallHeader head = BallHeader();
        head.entityID = m_self->itemID();
        head.mode = Ball::Mode::STOP;
        head.radius = m_self->radius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = 0;
    into.Append(head);
    MassSector mass = MassSector();
        mass.mass = 10000000000;    // as seen in packets
        mass.cloak = 0;
        mass.harmonic = m_harmonic;
        mass.corporationID = -1;    // sleeper (or rogue drone)  nm...that's 'owner', not corp
        mass.allianceID = -1;
    into.Append(mass);
    STOP_Struct main;
        main.formationID = -1;
    into.Append(main);
    _log(SE__DESTINY, "WormholeSE::EncodeStateData(): %s - id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

PyDict* WormholeSE::MakeSlimItem()
{
    _log(SE__SLIMITEM, "MakeSlimItem for WormholeSE %s(%u)", GetName(), m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",                   new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",                   new PyInt(m_self->typeID()));
        slim->SetItemString("ownerID",                  new PyInt(m_ownerID));
        // this should be destination system (j-system)
        slim->SetItemString("otherSolarSystemClass",    new PyInt(sDataMgr.GetWHSystemClass(m_system->GetID())));
        slim->SetItemString("wormholeSize",             new PyFloat(m_wormholeSize));
        slim->SetItemString("wormholeAge",              new PyInt(m_wormholeAge));
        slim->SetItemString("count",                    new PyInt(m_count));   //ships jumped thru?
        slim->SetItemString("dunSpawnID",               new PyInt(m_dunSpawnID));
        slim->SetItemString("nebulaType",               new PyInt(m_nebulaType));
    return slim;
}

/*
eve\client\script\environment\spaceObject\wormhole.py
eve\client\script\ui\services\infosvc.py:3005:
*/

//                  ----------  wormhole data sent thru "AddBalls2" packet
/*
                              [PyString "AddBalls2"]
                              [PyTuple 1 items]
                                [PyTuple 3 items]
                                  [Destiny Header]
                                    [PacketType: 1]
                                    [Stamp: 956]
                                  [Ball]
                                    [Name: ]
                                    [FormationId: 255]
                                    [Header]
                                      [ItemId: 9000000000000023045]
                                      [Mode: Stop (2)]
                                      [Flags: 0 (0)]
                                      [Radius: 3000]
                                      [Location: (344357570320, -691652812800, 102847488000)]
                                    [ExtraHeader]
                                      [AllianceId: -1]
                                      [CorporationId: -1]
                                      [CloakMode: 0]
                                      [Harmonic: NaN]
                                      [Mass: 10000000000]

                                  [PyList 2 items]
                                    [PyDict 9 kvp]
                                      [PyString "itemID"]
                                      [PyIntegerVar 9000000000000023045]
                                      [PyString "typeID"]
                                      [PyInt 30584]
                                      [PyString "otherSolarSystemClass"]
                                      [PyInt 3]
                                      [PyString "wormholeSize"]
                                      [PyFloat 1]
                                      [PyString "wormholeAge"]
                                      [PyInt 1]
                                      [PyString "count"]
                                      [PyInt 1]
                                      [PyString "dunSpawnID"]
                                      [PyInt 92]
                                      [PyString "ownerID"]
                                      [PyInt 500021]
                                      [PyString "nebulaType"]
                                      [PyInt 253]
                                    [PyDict 4 kvp]
                                      [PyString "itemID"]
                                      [PyIntegerVar 9000000000000016526]
                                      [PyString "typeID"]
                                      [PyInt 19728]
                                      [PyString "dungeonDataID"]
                                      [PyInt 2990651]
                                      [PyString "ownerID"]
                                      [PyInt 500021]

            --------- destiny update
              [PyTuple 2 items]
                [PyList 3 items]
                  [PyTuple 2 items]
                    [PyInt 1019]
                    [PyTuple 2 items]
                      [PyString "Stop"]
                      [PyTuple 1 items]
                        [PyIntegerVar 1002332228246]
                  [PyTuple 2 items]
                    [PyInt 1019]
                    [PyTuple 2 items]
                      [PyString "OnSpecialFX"]
                      [PyTuple 10 items]
                        [PyIntegerVar 1002332228246]
                        [PyNone]
                        [PyNone]
                        [PyIntegerVar 9000000000000023045]
                        [PyInt 3]
                        [PyList 0 items]
                        [PyString "effects.JumpOutWormhole"]
                        [PyInt 0]
                        [PyInt 1]
                        [PyInt 0]
                  [PyTuple 2 items]
                    [PyInt 1019]
                    [PyTuple 2 items]
                      [PyString "OnSlimItemChange"]
                      [PyTuple 2 items]
                        [PyIntegerVar 9000000000000023045]
                        [PyObjectData Name: foo.SlimItem]
                          [PyDict 9 kvp]
                            [PyString "itemID"]
                            [PyIntegerVar 9000000000000023045]
                            [PyString "typeID"]
                            [PyInt 30584]
                            [PyString "otherSolarSystemClass"]
                            [PyInt 3]
                            [PyString "wormholeSize"]
                            [PyFloat 1]
                            [PyString "wormholeAge"]
                            [PyInt 1]
                            [PyString "count"]
                            [PyInt 2]
                            [PyString "dunSpawnID"]
                            [PyInt 92]
                            [PyString "ownerID"]
                            [PyInt 500021]
                            [PyString "nebulaType"]
                            [PyInt 253]
                [PyBool False]


                              [PyString "AddBalls2"]
                              [PyTuple 1 items]
                                [PyTuple 2 items]
                                  [Destiny Header]
                                    [PacketType: 1]
                                    [Stamp: 101]
                                  [Ball]
                                    [Name: ]
                                    [FormationId: 255]
                                    [Header]
                                      [ItemId: 9000000000000002761]
                                      [Mode: Stop (2)]
                                      [Flags: 0 (0)]
                                      [Radius: 0]
                                      [Location: (-333869998080, -308698767360, -359913185280)]
                                    [ExtraHeader]
                                      [AllianceId: -1]
                                      [CorporationId: -1]
                                      [CloakMode: 0]
                                      [Harmonic: NaN]
                                      [Mass: 10000000000]
                                  [Ball]
                                    [Name: ]
                                    [FormationId: 255]
                                    [Header]
                                      [ItemId: 9000000000000002762]
                                      [Mode: Stop (2)]
                                      [Flags: 0 (0)]
                                      [Radius: 3000]
                                      [Location: (-333869988080, -308698767360, -359913185280)]
                                    [ExtraHeader]
                                      [AllianceId: -1]
                                      [CorporationId: -1]
                                      [CloakMode: 0]
                                      [Harmonic: NaN]
                                      [Mass: 10000000000]

                                  [PyList 2 items]
                                    [PyDict 4 kvp]
                                      [PyString "itemID"]
                                      [PyIntegerVar 9000000000000002761]
                                      [PyString "typeID"]
                                      [PyInt 19728]
                                      [PyString "dungeonDataID"]
                                      [PyInt 2990735]
                                      [PyString "ownerID"]
                                      [PyInt 500021]
                                    [PyDict 9 kvp]
                                      [PyString "itemID"]
                                      [PyIntegerVar 9000000000000002762]
                                      [PyString "typeID"]
                                      [PyInt 30831]
                                      [PyString "otherSolarSystemClass"]
                                      [PyInt 9]
                                      [PyString "wormholeSize"]
                                      [PyFloat 1]
                                      [PyString "wormholeAge"]
                                      [PyInt 1]
                                      [PyString "count"]
                                      [PyInt 2]
                                      [PyString "dunSpawnID"]
                                      [PyInt 27]
                                      [PyString "ownerID"]
                                      [PyInt 500021]
                                      [PyString "nebulaType"]
                                      [PyInt 16]
                [PyBool True]
                [PyList 3 items]
                  [PyTuple 7 items]
                    [PyString "OnModuleAttributeChange"]
                    [PyInt 1661059544]
                    [PyIntegerVar 1002332228246]
                    [PyInt 482]
                    [PyIntegerVar 129527558924601978]
                    [PyFloat 385.95]
                    [PyFloat 249]
                  [PyTuple 7 items]
                    [PyString "OnModuleAttributeChange"]
                    [PyInt 1661059544]
                    [PyIntegerVar 1002332228246]
                    [PyInt 55]
                    [PyIntegerVar 129527558924603383]
                    [PyFloat 163476.5625]
                    [PyFloat 105468.75]
                  [PyTuple 2 items]
                    [PyString "OnSystemEffectStarted"]
                    [PyList 1 items]
                      [PyInt 30881]
                                   */


/*   location is both region and system.
 * mapLocationWormholeClasses
 * Column  Type    Null    Default     Comments
 * locationID    int(11) No
 * wormholeClassID     tinyint(3)  Yes     NULL
 */