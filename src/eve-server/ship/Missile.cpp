/*
    ------------------------------------------------------------------------------------
    LICENSE:
    ------------------------------------------------------------------------------------
    This file is part of EVEmu: EVE Online Server Emulator
    Copyright 2006 - 2016 The EVEmu Team
    Copyright 2016 - 2026 Alasiya-EvE by Allan
    For the latest implementation status visit http://eve.alasiya.net/?p=op_status
    ------------------------------------------------------------------------------------
    This program is free software; you can redistribute it and/or modify it under
    the terms of the GNU Lesser General Public License as published by the Free Software
    Foundation; either version 2 of the License, or (at your option) any later
    version.

    This program is distributed in the hope that it will be useful, but WITHOUT
    ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for more details.

    You should have received a copy of the GNU Lesser General Public License along with
    this program; if not, write to the Free Software Foundation, Inc., 59 Temple
    Place - Suite 330, Boston, MA 02111-1307, USA, or go to
    http://www.gnu.org/copyleft/lesser.txt.
    ------------------------------------------------------------------------------------
    Author:     Allan
*/

#include "../eve-server.h"

#include "Client.h"
#include "EVEServerConfig.h"
#include "Profiler.h"
#include "character/Character.h"
#include "inventory/AttributeEnum.h"
#include "system/SystemBubble.h"
#include "ship/Missile.h"
#include "ship/Ship.h"
#include "ship/modules/GenericModule.h"
#include "system/Damage.h"

Missile::Missile( InventoryItemRef self, PyServiceMgr& services, SystemManager* pSystem, InventoryItemRef modRef, SpaceEntity* tSE, SpaceEntity* pSE, GenericModule* pMod)
: DynamicSpaceEntity(self, services, pSystem),
  m_fromSE(pSE),
  m_modRef(modRef),
  m_hitTimer(0),
  m_lifeTimer(0),
  m_alive(true),
  m_damageMod(1),
  m_hullHP(self->GetAttribute(AttrHP).get_uint32())
{
    m_warID = pSE->GetWarFactionID();
    m_allyID = pSE->GetAllianceID();
    m_corpID = pSE->GetCorporationID();

    double flightTime = self->GetAttribute(AttrExplosionDelay).get_float();

    // missile skills do not apply correctly in fx processor.  not sure why yet.
    if (pSE->HasPilot()) {
        m_ownerID = pSE->GetPilot()->GetCharID();
        Character* pChar = pSE->GetPilot()->GetChar().get();
        flightTime *= (1 + (0.1f * (pChar->GetSkillLevel(EvESkill::MissileBombardment, true)))); // 10% increase in flightTime

        self->MultiplyAttribute(AttrMaxVelocity, (1 + (0.1f * (pChar->GetSkillLevel(EvESkill::MissileProjection, true))))); // 10% increase in velocity
        self->MultiplyAttribute(AttrAoeCloudSize, (1 - (0.05f * (pChar->GetSkillLevel(EvESkill::GuidedMissilePrecision, true)))));  //  5% decrease in exp radius
        self->MultiplyAttribute(AttrAoeVelocity, (1 + (0.1f * (pChar->GetSkillLevel(EvESkill::TargetNavigationPrediction, true)))));  // 10% increase in exp velocity

        m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::WarheadUpgrades, true)))); // 5% increase in damage (upped from 2%)
        switch (m_self->groupID()) {
            case EVEDB::invGroups::Light_Missile:
            case EVEDB::invGroups::FoF_Light_Missile:
            case EVEDB::invGroups::Advanced_Light_Missile: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::LightMissiles, true)))); // 5% increase in damage
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Light_Missile)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::LightMissileSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Heavy_Missile:
            case EVEDB::invGroups::FoF_Heavy_Missile:
            case EVEDB::invGroups::Advanced_Heavy_Missile: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::HeavyMissiles, true)))); // 5% increase in damage
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Heavy_Missile)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::HeavyMissileSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Cruise_Missile:
            case EVEDB::invGroups::FoF_Cruise_Missile:
            case EVEDB::invGroups::Advanced_Cruise_Missile: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::CruiseMissiles, true)))); // 5% increase in
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Cruise_Missile)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::CruiseMissileSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Torpedo:
            case EVEDB::invGroups::Advanced_Torpedo: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::Torpedoes, true)))); // 5% increase in damage
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Torpedo)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::TorpedoSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Rocket:
            case EVEDB::invGroups::Advanced_Rocket: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::Rockets, true)))); // 5% increase in damage
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Rocket)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::RocketSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Defender_Missile: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::DefenderMissiles, true)))); // 5% increase in damage
            } break;
            case EVEDB::invGroups::Assault_Missile:
            case EVEDB::invGroups::Advanced_Assault_Missile: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::HeavyAssaultMissiles, true)))); // 5% increase in damage
                if (m_self->groupID() == EVEDB::invGroups::Advanced_Assault_Missile)
                    m_damageMod *= (1 + (0.03f * (pChar->GetSkillLevel(EvESkill::HeavyAssaultMissileSpecialization, true)))); // 3% increase in damage
            } break;
            case EVEDB::invGroups::Citadel_Cruise: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::CitadelCruiseMissiles, true)))); // 5% increase in damage
            } break;
            case EVEDB::invGroups::Citadel_Torpedo: {
                m_damageMod *= (1 + (0.05f * (pChar->GetSkillLevel(EvESkill::CitadelTorpedoes, true)))); // 5% increase in damage
            } break;
        }

        /** @todo update this when rack overloading is implemented... */
        if (IsOverloaded())
            m_damageMod *= (1 + self->GetAttribute(AttrOverloadDamageModifier).get_float());

        // if linked, update appropriate attributes
        if (pMod != nullptr)
            if (pMod->IsLinked()) {
                uint8 mod = m_fromSE->GetShipSE()->GetShipItemRef()->GetLinkedCount(pMod);
                m_damageMod *= mod;
                flightTime *= mod;
                m_hullHP *= mod;
            }

    } else if (pSE->IsNPCSE()) {
        m_ownerID = pSE->GetID();
        flightTime *= 1.2f; //sConfig.rates.missileTimeNPC;
    }
    // are there any others that launch missiles?

    // modify missile based on launcher/npc attribs
    if (m_modRef->HasAttribute(AttrMissileEntityVelocityMultiplier))
        self->MultiplyAttribute(AttrMaxVelocity, m_modRef->GetAttribute(AttrMissileEntityVelocityMultiplier));
    if (m_modRef->HasAttribute(AttrMissileEntityFlightTimeMultiplier))    // this may be wrong
        self->MultiplyAttribute(AttrExplosionDelay, m_modRef->GetAttribute(AttrMissileEntityFlightTimeMultiplier));
    if (m_modRef->HasAttribute(AttrMissileEntityAoeVelocityMultiplier))
        self->MultiplyAttribute(AttrAoeVelocity, m_modRef->GetAttribute(AttrMissileEntityAoeVelocityMultiplier));
    if (m_modRef->HasAttribute(AttrMissileEntityAoeCloudSizeMultiplier))
        self->MultiplyAttribute(AttrAoeCloudSize, m_modRef->GetAttribute(AttrMissileEntityAoeCloudSizeMultiplier));
    if (m_modRef->HasAttribute(AttrMissileEntityAoeFalloffMultiplier))
        self->MultiplyAttribute(AttrAoeFalloff, m_modRef->GetAttribute(AttrMissileEntityAoeFalloffMultiplier));

    flightTime *= sConfig.rates.missileTime;

    m_lifeTimer.Start(flightTime);
    CreateMoveData();
    m_moveData->SetTargetSE(tSE);
    //_log(DAMAGE__MESSAGE, "Created Missile object for %s (%u)", self.get()->name(), self.get()->itemID());
}

void Missile::Process() {
    const double profileStartTime = (sConfig.debug.UseProfiling ? GetProfileTime() : 0.0);
    if (m_hitTimer.Check(false)) {
        m_hitTimer.Disable();
        HitTarget();
    }
    if (m_lifeTimer.Check(false)) {
        EndOfLife();
    } else if (!m_alive) {
        Delete();
    }

    if (sConfig.debug.UseProfiling)
        sProfiler.AddTime(Profile::Type::missile, GetProfileTime() - profileStartTime);
}

void Missile::EncodeStateData(Buffer& into) {
    SpaceEntity* pTargetSE = m_moveData->GetTargetSE();
    if ((pTargetSE == nullptr) or  pTargetSE->IsDead()) {
        EndOfLife();
        return;
    }
    MoveData* mData = GetMoveData();
    using namespace Destiny;
    BallHeader head = BallHeader();
        head.entityID = GetID();
        head.mode = Ball::Mode::MISSILE;
        head.radius = GetRadius();
        head.posX = x();
        head.posY = y();
        head.posZ = z();
        head.flags = Ball::Flag::IsFree;
    into.Append(head);
    MassSector mass = MassSector();
        mass.mass = m_self->mass();
        mass.cloak = 0;
        mass.harmonic = m_harmonic;
        mass.corporationID = m_corpID;
        mass.allianceID = (IsAllianceID(m_allyID) ? m_allyID : -1);
    into.Append(mass);
    const Vector3d& velocity = mData->GetVelocity();
    DataSector data = DataSector();
        data.velX = velocity.x;
        data.velY = velocity.y;
        data.velZ = velocity.z;
        data.maxSpeed = mData->GetMaxSpeed();
        data.speedfraction = mData->GetSpeedFraction();
        data.inertia = m_self->GetAttribute(AttrInertiaMod).get_float();
    into.Append(data);
    MISSILE_Struct miss;
        miss.ownerID = m_ownerID;
        miss.formationID = -1;
        miss.effectStamp = mData->GetTicStamp();
        miss.targetID = mData->GetTargetSE()->GetID();
        miss.followRange = mData->GetDesiredDistance();
        miss.x = x();
        miss.y = y();
        miss.z = z();
    into.Append(miss);

    _log(SE__DESTINY, "Missile::EncodeStateData(): %s id:%lli, mode:%u, flags:0x%X", GetName(), head.entityID, head.mode, head.flags);
}

PyDict* Missile::MakeSlimItem() {
    _log(SE__SLIMITEM, "MakeSlimItem for Missile %u", m_self->itemID());
    PyDict *slim = new PyDict();
        slim->SetItemString("itemID",                   new PyLong(m_self->itemID()));
        slim->SetItemString("typeID",                   new PyInt(m_self->typeID()));
        slim->SetItemString("groupID",                  new PyInt(m_self->groupID()));
        slim->SetItemString("categoryID",               new PyInt(m_self->categoryID()));
        slim->SetItemString("name",                     new PyString(m_self->itemName()));
        slim->SetItemString("sourceModuleID",           new PyInt(m_modRef->itemID()));
        slim->SetItemString("corpID",                   IsCorpID(m_corpID) ? new PyInt(m_corpID) : PyStatic.NewNone());
        slim->SetItemString("allianceID",               IsAllianceID(m_allyID) ? new PyInt(m_allyID) : PyStatic.NewNone());
        slim->SetItemString("warFactionID",             IsFactionID(m_warID) ? new PyInt(m_warID) : PyStatic.NewNone());
        slim->SetItemString("securityStatus",           new PyFloat(0/*pChar->GetSecurityRating()*/)); /** @todo (allan) fix this */
        slim->SetItemString("ownerID",                  new PyInt(m_ownerID)); // this is corp ID??
        slim->SetItemString("numLaunchers",             PyStatic.NewOne());  /** @todo (allan) fix this */
        slim->SetItemString("nameID",                   PyGetNameID());
    return(slim);
}

void Missile::MakeDamageState(DoDestinyDamageState &into) {
    into.shield = 1;
    into.recharge = 10000;
    into.timestamp = GetFileTimeNow();
    into.armor = 1;
    into.structure = 1.0f - (m_self->GetAttribute(AttrDamage).get_float() / m_self->GetAttribute(AttrHP).get_float());
}

void Missile::HitTarget() {
    SpaceEntity* pTargetSE = m_moveData->GetTargetSE();
    if ((pTargetSE == nullptr) or  pTargetSE->IsDead())
        return;
    // check for defender missile and blow up target missile when it hits
    if (m_self->typeID() == EVEDB::invTypes::DefenderI) {
        m_system->SendTerminalExplosion(this, pTargetSE->GetID(), m_bubble->GetID());
        pTargetSE->GetMissileSE()->EndOfLife();
        m_alive = false;
        return;
    }

    // Create Damage object:
    Damage d(m_fromSE, m_modRef, m_self);

    /*  this is damage formula for missiles
     * Damage = D * MIN(1, Sr/Er, (Ev/V * Sr/Er)^(ln(DRF) / ln(DRS)) )
     *
     * D = base damage of the missile,
     * Sr = signature radius of the target,
     * Er = Explosion radius of the missile,
     * Ev = Explosion Velocity of the missile,
     * V = velocity of the target ship,
     * DRF = damage reduction factor of the missile.
     * DRS = damage reduction sensitivity of the missile.
     * MIN being a function that chooses the lower of the given vaules,
     * ln is natural logarithm.
     */
    double Sr = pTargetSE->GetSelf()->GetAttribute(AttrSignatureRadius).get_float();    // this is a default number, based on itemtype
    double Er = m_self->GetAttribute(AttrAoeCloudSize).get_float(); // Explosion Radius
    double Ev = m_self->GetAttribute(AttrAoeVelocity).get_float(); // Explosion Velocity
    double DRF = m_self->GetAttribute(AttrAoeDamageReductionFactor).get_float(); // Damage Reduction Factor
    double DRS = m_self->GetAttribute(AttrAoeDamageReductionSensitivity).get_float(); // Damage Reduction Sensitivity

    Vector3d Vel = pTargetSE->GetVelocity();
    double V = Vel.Length();
    if (V <= 0.0)
        V = 1.0;

    // Fix: Correct CCP exponent math using hardcoded ln(5) denominator multiplied by DRS
    double v1 = Sr/Er;
    double exponent = (std::log(DRF) / std::log(5.0)) * DRS;
    double v2 = std::pow(((Ev / V) * v1), exponent);

    // apply damage modifier from char skills, if applicable
    d *= m_damageMod;
    // Fix: Clamp the multiplier to a maximum of 1.0 so damage never exceeds 100% base
    double damageMultiplier = EvE::min1(EvE::min1(v1, v2), 1.0);
    d *= damageMultiplier;

    pTargetSE->ApplyDamage(d);
    m_alive = false;
}

void Missile::EndOfLife() {
    m_alive = false;
    Delete();
}

void Missile::Delete() {
    //  cleanup here
    if (m_alive)
        return;
    // do we need to do anything else here?
    SpaceEntity::Delete();
}

PyRep* Missile::PyGetNameID() {
    // TODO:  fixme
    // this will return a python return type (PyRep) of the missile's nameID based on missile type...eventually
    return PyStatic.NewZero();
}
