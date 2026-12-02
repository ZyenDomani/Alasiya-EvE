/**
 * NPCAI.h
 *      this is the base class for all npc-type ai classes
 *
 * @Author:     Allan
 * @AI Version: 1.71
 * @Date:       24Nov26
 */

#pragma once

#include "system/SpaceEntity.h"

class Client;
class Missile;
class NPC;
class Timer;

class NPCAI {
public:
    struct State {
        enum : int8 {
            Invalid      = -1,
            Passive      = 0,  // non-combat NPCs: no targeting, no weapons
            Delay        = 1,  // chasing with MWD activation delay active
            Wandering    = 2,  // idle orbit around wreck/asteroid
            Idle         = 3,  // scanning for targets
            Chasing      = 4,  // target outside attack range: full MWD speed
            Following    = 5,  // between optimal and falloff: closing while firing
            Engaged      = 6,  // inside optimal/fly range: orbiting and firing
            Assisting    = 7,  // responding to ally signal
            Fleeing      = 8,  // running away at max speed before warp-out
            Signaling    = 9,  // calling for reinforcements
            WarpOut      = 10, // warping out of bubble
            WarpFollow   = 11, // following warping target (CONCORD/advanced)
            RandomWander = 12
        };
    };

    struct ModuleSlot {
        ModuleSlot(uint16 typeID, uint16 chargeID=0) : cycleTimer(0) { moduleTypeID = typeID; chargeTypeID = chargeID; }
        SpaceEntity*    targetSE        = nullptr;
        int64           startTime       = 0;
        Timer           cycleTimer;
        int32           durationMs      = 5000;
        float           appliedModifier = 0.0f;
        uint16          moduleTypeID    = 0;
        uint16          chargeTypeID    = 0;
        bool            active          = false;
    };

    NPCAI() = delete;
    explicit NPCAI(NPC* who);
    NPCAI(const NPCAI& oth) = delete;
    NPCAI(NPCAI&& oth) noexcept = default;
    NPCAI& operator=(const NPCAI& oth) = delete;
    NPCAI& operator=(NPCAI&& oth) noexcept = default;
    virtual ~NPCAI() = default;

    virtual void        Init();
    virtual void        Process();

    virtual void        Target(SpaceEntity* pTargetSE);
    virtual void        Targeted(SpaceEntity* pSE);
    virtual void        TargetLost(SpaceEntity* pSE);
    virtual void        TargetWarping(SpaceEntity* pSE);
    virtual void        ReportDamage(uint8 type = 0, SpaceEntity* pSourceSE = nullptr);
    virtual void        ShipArrived(Client* pClient);

    void                DisableRepTimers(bool shield = true, bool armor = true);

    /* Public getters (TurretMath / Telemetry) */
    bool                IsIdle() const                  { return (m_state == State::Idle); }
    bool                IsFighting() const;
    double              GetTrackingSpeed() const        { return m_trackingSpeed; }
    uint16              GetSize() const                 { return m_size; }
    uint16              GetMaxSpeed() const             { return m_maxSpeed; }
    uint16              GetCruiseSpeed() const          { return m_cruiseSpeed; }
    int8                GetState() const                { return m_state; }

    /* GFX & WarpOut helpers */
    void                SendGFX(uint16 gfxID, bool start=false, Client* pClient = nullptr);
    void                SetWarpout()                    { m_state = State::WarpOut; }
    void                DisableWarpOutTimer()           { m_warpOutTimer.Disable(); }
    void                WarpOutComplete();

    void                LaunchMissile(uint16 typeID, SpaceEntity* pTargetSE);
    void                MissileLaunched(Missile* pMissile);

    /* StressTestMgr hooks */
    bool                IsStress() const                { return (m_stress > 0); }
    uint8               GetStressMode() const           { return m_stress; }
    void                SetStress(uint8 set);
    void                SetMode(uint8 mode, SpaceEntity* pTargetSE = nullptr);
    void                SetRandom();

protected:
    /* Overridable state-machine hooks for RatAI / SwarmAI / SentryAI / ConcordAI / SleeperAI */
    virtual void        SetIdle();
    virtual void        WarpOut();
    virtual void        DoAction();
    virtual void        SetWander();
    // running away....use m_maxSpeed then warp away when out of range (does this make sense??)
    virtual void        SetFleeing(SpaceEntity* pTargetSE);
    virtual void        ClearTarget(SpaceEntity* pTargetSE);
    // calling for help..use m_orbitSpeed *2 to speed tank while calling for reinforcements
    virtual void        SetSignaling(SpaceEntity* pTargetSE);
    virtual void        CheckDistance(SpaceEntity* pTargetSE);
    virtual void        PickTarget();
    virtual void        ChangeSpeed();
    // Method to broadcast misc tidbits to local channel of all players in bubble
    virtual void        BcastLocal(uint8 state);
    // method to tether npc to bubble to avoid excessive kiting and extreme distance wandering
    virtual void        CheckHomePoint();

    /* Combat movement & weapon execution */
    // target within npc sight range. range 4+  use m_maxSpeed to get within falloff
    virtual void        SetChasing(SpaceEntity* pTargetSE);
    // between optimal and falloff.  range 3   try to get closer, but still orbiting and attacking
    virtual void        SetFollowing(SpaceEntity* pTargetSE);
    // actively fighting (in orbit).  range 2  use m_orbitSpeed.
    virtual void        SetEngaged(SpaceEntity* pTargetSE);
    // only for using lasers
    virtual void        ShootTarget();
    // only for modules (not pewpew or missiles)
    void                EffectTarget();

    virtual void        UseModule();

    void                ProcessTackle(uint16 fxID, ModuleSlot& slot);
    void                ProcessRemoteRepair(uint16 fxID, ModuleSlot& slot);
    void                ProcessEwar(uint16 fxID, ModuleSlot& slot);

    bool                isValidTarget();

    void                ClearAllTimers();
    void                SetActionTimers();
    void                SetAttackTimers();
    void                ClearAttackTimers();

    uint16              GetTargetingTime() const;
    const char*         GetStateName(int8 stateID) const;
    const char*         GetSizeName() const;

    /* Advanced AI helpers */
    void                SwitchTarget();
    void                Guard(SpaceEntity* pTargetSE);
    void                Assist(SpaceEntity* pTargetSE);
    SpaceEntity*        FindSecondaryTarget();
    float               AggroModifiers(SpaceEntity* pTargetSE);
    SpaceEntity*        EvaluateThreats();
    void                ExecuteCombatMovement(SpaceEntity* pPlayerTarget);

protected:
    NPC*                myNPC;
    SpaceEntity*        m_actionTarget;
    SpaceEntity*        m_attackTarget;
    InventoryItemRef    m_self;

    std::vector<TypeEffects> m_effectMap;
    std::unordered_map<int16, ModuleSlot>   m_moduleMap;             // fxID, moduledata

    Vector3d            m_homePoint;

    int64               m_attackTime;
    int64               m_actionTime;
    int64               m_chaseTimeEnd;

    // ranges
    double              m_flyRange;
    double              m_flyRangeSq;
    double              m_missileRange;
    /*
     * Tier    Turret NPC Formula      Missile NPC Formula     Behavior
     * 5 (Sight)
     *        max(dbSight, chase + optimal)   max(dbSight, chase * 1.15)      Locks target; drops aggro beyond this unless locked/shot.
     * 4 (Chase / MWD)
     *        optimal + (2 * falloff) maxMissileRange (vel * time)    Burns MWD/AB to get inside max flight envelope.
     * 3 (Attack / Brake)
     *        optimal + falloff       maxMissileRange * 0.85  Cuts MWD/AB and launches missiles (Action::Attack) with buffer for target movement.
     * 2 (Optimal)
     *        AttrMaxRange    maxMissileRange * 0.70  Guaranteed hit envelope even against kiting targets.
     * 1 (Orbit Floor)
     *        AttrEntityFlyRange (clamped <= optimal) AttrEntityFlyRange (clamped <= maxMissileRange * 0.80)  Orbits at comfortable standoff (10–25+ km) firing missiles.
     */

    int32               m_actionSpeed;
    int32               m_attackSpeed;
    int32               m_armorRepairDuration;
    int32               m_shieldBoosterDuration;
    int32               m_attackDelayMin;
    int32               m_attackDelayMax;
    int32               m_missileLaunchSpeed;
    int32               m_chaseDelayMs;
    int32               m_chaseDurationMs;

    Timer               m_actionTimer;                  // action timer - module use, not lazors
    Timer               m_attackTimer;                  // main attack (lazer, tackle, ewar, etc)
    Timer               m_missileTimer;                 // missile attack
    Timer               m_shieldBoosterTimer;           // sebo
    Timer               m_armorRepairTimer;             // repper
    Timer               m_beginFindTarget;              // main targeting timer (used as delay after warp-in)
    Timer               m_warpOutTimer;                 // as stated
    Timer               m_retargetTimer;                // comfort breaker (allow npcs to change targets)

    float               m_sigRadModifier;
    float               m_switchTargChance;
    float               m_trackingSpeed;
    float               m_damageMultiplier;
    float               m_defenderChance;
    float               m_armorRepairDelayChance;
    float               m_shieldBoosterDelayChance;
    float               m_chaseDelayChance;
    float               m_chaseDurationChance;

    uint16              m_size;
    uint16              m_effectID;
    uint16              m_maxSpeed;                     // mwd speed
    uint16              m_cruiseSpeed;                  // normal and orbit speed
    uint16              m_chargeID;
    uint16              m_turretID;
    uint16              m_missileID;

    int8                m_state;
    int8                m_maxLockedTargets;
    uint8               m_stress;

    bool                m_useSigRadius;
    bool                m_useSecondTarget;
    bool                m_useTargSwitching;
};
