/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         SimShot.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Laser and Missile class
*/

#pragma once

#include "Types.h"
#include "SimObject.h"
#include "Color.h"

// Minimal Unreal include for FVector (replaces Point/Vec3):
#include "Math/Vector.h"
#include "Math/Color.h"    // FColor

// +--------------------------------------------------------------------+

class Camera;
class Weapon;
class Ship;
class SimSystem;      // renamed from System to avoid Unreal conflicts
class WeaponDesign;
class UAudioComponent;
class SimScene;
class ABeamWeaponActor;

// +--------------------------------------------------------------------+

class SimShot : public SimObject, public SimObserver
{
public:
    SimShot* AsShot() override { return this; }
	static const char* TYPENAME() { return "SimShot"; }

	SimShot(const FVector& pos, const Camera& cam, WeaponDesign* design, const Ship* ship = 0);
	virtual ~SimShot();

	virtual void       SeekTarget(SimObject* target, SimSystem* sub = 0);
	virtual void       ExecFrame(double factor);
	static void        Initialize();
	static void        Close();

	virtual void       Activate(SimScene& scene);

    void SetSourceWeapon(const Weapon* InWeapon) { source_weapon = InWeapon; }
    const Weapon* GetSourceWeapon() const { return source_weapon; }
    void AssignInterceptor(SimShot* Incoming);
    bool TryIntercept();
    void NoteScreen(int Side, uint8 Stage)
    {
        if (Side > 0 && Side < int(UE_ARRAY_COUNT(ScreenStage)) && Stage > ScreenStage[Side]) ScreenStage[Side] = Stage;
    }
    const char* ScreenOutcome(int Side) const;
    void ReportScreenImpact(Ship* Victim) const;
    bool HasDefenseCover(int Iff) const { return DefenseIFF == Iff && DefenseHold > 0.f; }
    // A pending traverse is a preference, never a reservation of the kill.
    bool OtherStationTracking(int Iff, int Hull, int Slot) const
    {
        return TrackSeconds > 0.f && TrackIFF == Iff && (TrackHull != Hull || TrackSlot != Slot);
    }
    void TrackForDefense(int Iff, int Hull, int Slot)
    {
        if (OtherStationTracking(Iff,Hull,Slot)) return;
        TrackSeconds = .10f;
        TrackIFF = Iff;
        TrackHull = Hull;
        TrackSlot = Slot;
    }
    void SetBoltAssistTarget(Ship* Target);
    void BeginRackRelease(const FVector& CarrierVelocity, const FVector& CarrierUp);
    bool IsReleasingFromRack() const { return RackReleaseRemaining > 0.0; }
	const Ship* Owner()        const { return owner; }
    double MiningStepSeconds() const { return BeamDamageSeconds; }
    void SetMiningContact(bool bContact, FName Mineral = NAME_None) { bMiningContact=bContact; MiningContactMineral=bContact?Mineral:NAME_None; }
    bool HasMiningContact() const { return bMiningContact; }
    FName GetMiningContactMineral() const { return MiningContactMineral; }
    FName GetMiningCrystal() const { return MiningCrystal; }
    bool SetMiningCrystal(FName Crystal);
	double             Damage()       const;
	int                ShotType()     const { return type; }
	virtual SimObject* GetTarget()    const;
    SimObject* SeekerAssignment() const;
    bool HasSeekerAssignment(const Ship* Target) const;

	virtual bool       IsPrimary()    const { return primary; }
	virtual bool       IsDrone()      const { return false; }
	virtual bool       IsDecoy()      const { return false; }
	virtual bool       IsProbe()      const { return false; }
	virtual bool       IsMissile()    const { return !primary; }
	virtual bool       IsArmed()      const { return armed; }
	virtual bool       IsBeam()       const { return beam; }
	virtual bool       IsFlak()       const;
	virtual bool       IsHostileTo(const SimObject* o) const;

	bool               HitTarget()    const { return hit_target; }
	void               SetHitTarget(bool h) { hit_target = h; }

	virtual bool       IsTracking(Ship* tgt) const;
	virtual double     PCS()          const { return 0; }
	virtual double     ACS()          const { return 0; }
	virtual int        GetIFF()       const;
	virtual FColor	   MarkerColor()  const;

	const FVector&		GetOrigin()       const { return origin; }
	float               GetCharge()       const { return charge; }
	void                SetCharge(float c);
	double				GetLength()       const;
	void				SetFuse(double seconds);

	void               SetBeamPoints(const FVector& from, const FVector& to);
	void               BindBeamActor(class ABeamWeaponActor* Actor);
	class ABeamWeaponActor* GetBeamActor() const { return BeamActor; }
	virtual void       Disarm();
	virtual void       Destroy();

	void              SetLife(int seconds) { life = seconds; }

	const WeaponDesign* GetDesign()      const { return design; }
	const char*		   GetDesignName()   const;
	int                GetEta()       const { return eta; }
	void               SetEta(int t) { eta = (short)t; }

	double             AltitudeMSL()  const;
	double             AltitudeAGL()  const;

	// SimObserver interface:
	virtual bool         Update(SimObject* obj);
	virtual const char* GetObserverName() const;

	int operator == (const SimShot& s) const { return id == s.id; }

protected:
    FVector GetSoundWorldLocation(const FVector& Point) const;
	const Ship* owner;
    double BeamDamageSeconds=0; // Actual simulation step; Game::FrameTime is a port stub.
    const Weapon* source_weapon = nullptr; // Non-owning presentation identity only.
    FName MiningCrystal, MiningContactMineral;
    bool bMiningContact = false;
    double RackReleaseRemaining = 0.0;
    SimShot* InterceptTarget=nullptr;
    // Simulation seconds until an in-flight defensive round should have arrived.
    uint8 ScreenStage[5]{};
    float DefenseHold = 0.f;
    float TrackSeconds = 0.f;
    int TrackIFF = 0, TrackHull = 0, TrackSlot = 0;
    int DefenseIFF = -1;
    Ship* BoltAssistTarget = nullptr;
    void SteerAssistedBolt(double Seconds);

	int                type;
	float              base_damage;
	float              charge;
	float              offset;
	float              altitude_agl;
	short              eta;
	BYTE               iff_code;
	bool               first_frame;
	bool               primary;
	bool               beam;
	class ABeamWeaponActor* BeamActor = nullptr;
	bool               armed;
	bool               hit_target;

	TWeakObjectPtr<UAudioComponent> BeamAudio;
	WeaponDesign* design;

	// for beam weapons:
	FVector            origin;
};
