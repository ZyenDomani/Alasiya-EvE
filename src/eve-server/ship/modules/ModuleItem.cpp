
 /**
  * @name ModuleItem.cpp
  *   module item class
  * @Author:         Allan
  * @date:   20 June 2019
  */


#include "eve-server.h"

#include "Client.h"
#include "EntityMgr.h"
#include "ship/modules/ModuleItem.h"
#include "GenericModule.h"

ModuleItem::ModuleItem(uint32 _modID, const ItemType& _type, const ItemData& _data)
: InventoryItem(_modID, _type, _data),
m_Module(nullptr)
{
    _log(ITEM__TRACE, "Created ModuleItem for %s(%u).", name(), itemID());
}

ModuleItemRef ModuleItem::Load( uint32 modID) {
    return InventoryItem::Load<ModuleItem>(modID);
}

ModuleItemRef ModuleItem::Spawn( ItemData &data) {
    uint32 modID = InventoryItem::CreateItemID(data);
    if (modID == 0)
        return ModuleItemRef(nullptr);

    ModuleItemRef modRef = ModuleItem::Load(modID);
    if (modRef.get() == nullptr) {
        // make error msg here for failure to load module?
        return ModuleItemRef(nullptr);
    }

    modRef->SaveItem();
    return modRef;
}

bool ModuleItem::_Load() {
    Client* pClient = sItemFactory.GetUsingClient();
    // test for character creation (which throws errors here and isnt really needed)
    if ((pClient != nullptr) and pClient->IsCharCreation())
        return true;

    // load attributes
    if (!InventoryItem::_Load())
        return false;

    return true;
}

void ModuleItem::SetOnline(bool online/*false*/, bool isRig/*false*/) {
    _log(MODULE__DEBUG, "ModuleItem::SetOnline() - set module %s(%u) to %s", \
                    name(), m_itemID, (online ? "Online" : "Offline"));

    Client* pClient = sEntityMgr.FindClientByCharID(ownerID());
    if (pClient == nullptr) {
        _log(MODULE__WARNING, "ModuleItem::SetOnline() - No client object found using m_ownerID (%u) for module %s(%u)", \
                    ownerID(), name(), m_itemID);
        return;
    }

    if (!isRig)   // rigs DO NOT get isOnline attrib set.
        SetAttribute(AttrOnline, (online?1:0), !pClient->IsDocked());

    if (pClient->IsDocked() or pClient->IsLogin())
        return;
    if ((pClient->GetShipSE() != nullptr) and (m_Module->GetShipRef()->IsUnDocking()))
        return;

    GodmaEnvironment ge;
        ge.selfID = m_itemID;
        ge.charID = ownerID();
        ge.shipID = pClient->GetShipID();
        ge.target = PyStatic.NewNone();
        ge.subLoc = PyStatic.NewNone();
        ge.area = new PyList();
        ge.effectID = 16;
    OnGodmaShipEffect shipEff;
        shipEff.itemID = ge.selfID;
        shipEff.effectID = ge.effectID;
        shipEff.timeNow = GetFileTimeNow();
        shipEff.start = online;
        shipEff.active = online;
        shipEff.environment = ge.Encode();
        shipEff.startTime = shipEff.timeNow;
        shipEff.duration = 0;
        shipEff.repeat = (online ? PyStatic.NewOne() : PyStatic.NewZero());
        shipEff.randomSeed = PyStatic.NewNone();
        shipEff.error = PyStatic.NewNone();
    PyList* events = new PyList();
        events->AddItem(shipEff.Encode());
    Notify_OnMultiEvent multi;
        multi.events = events;
    PyTuple* tmp = multi.Encode();
    pClient->SendNotification("OnMultiEvent", "clientID", &tmp);
}
