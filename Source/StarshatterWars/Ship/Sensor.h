/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Sensor.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios LLC

	OVERVIEW
	========
	Integrated (Passive and Active) Sensor Package class
*/

#pragma once

#include "Types.h"
#include "SimObject.h"
#include "SimSystem.h"
#include "Geometry.h"
#include "List.h"
#include "GameStructs.h"
#include "GameStructs_System.h"

// Minimal Unreal includes (required by API surface):
#include "Math/Vector.h" // FVector

// +--------------------------------------------------------------------+

class SimShot;
class SimContact;
class SimElement;
class Ship;

// +--------------------------------------------------------------------+

class Sensor : public SimSystem, public SimObserver
{
public:
	Sensor();
	Sensor(const Sensor& rhs);
	virtual ~Sensor();

	virtual void       ExecFrame(double seconds);
	virtual SimObject* LockTarget(ESimObject obj_type = ESimObject::SHIP,
		bool closest = false,
		bool hostile = false,
		SimElement* target_element = nullptr);
	virtual SimObject* LockTarget(SimObject* candidate);
	virtual bool       IsTracking(SimObject* tgt);
	virtual void       DoEMCON(int emcon);

	virtual void       ClearAllContacts();
    List<SimContact>& LocalPicture() { return contacts; }
    static bool SharesPicture(int Level) { return Level >= 2; }
    static bool PublishReport(SimContact& Local, List<SimContact>& Shared, int Level);
    // One broad sweep per 100 ms bucket, phase offset by ship identity.
    bool SweepDue(uint32 Now, uint32 Identity, bool Immediate)
    {
        const uint32 Bucket = (Now + (Identity * 37u) % 100u) / 100u;
        if (!Immediate && bSwept && Bucket == LastSweep) return false;
        bSwept = true;
        LastSweep = Bucket;
        return true;
    }

	virtual ESensorMode  GetMode() const { return mode; }
	virtual void       SetMode(ESensorMode m);
	
	virtual double     GetBeamLimit() const;
	virtual double     GetBeamRange() const;
	virtual void       IncreaseRange();
	virtual void       DecreaseRange();
	virtual void       AddRange(double r);

	SimContact* FindContact(Ship* s);
	SimContact* FindContact(SimShot* s);

	// borrow this sensor for missile seeker
	SimObject* AcquirePassiveTargetForMissile();
	SimObject* AcquireActiveTargetForMissile();

	static ESensorMode GetNextSensorMode(ESensorMode Mode);

	void SetShip(Ship* s) { if (ship != s) { ClearAllContacts(); ship = s; } }
	Ship* GetShip() const { return ship; }

	// SimObserver:
	virtual bool        Update(SimObject* obj);
	virtual const char* GetObserverName() const;

protected:
    uint32 LastSweep = 0;
    bool bSwept = false;
	void              ProcessContact(Ship* contact, double az1, double az2);
	void              ProcessContact(SimShot* contact, double az1, double az2);

	ESensorMode       mode;
	int               nsettings;
	int               range_index;
	float             range_settings[8];
	SimObject* target;
	Ship* ship = nullptr;

	List<SimContact>     contacts;
};
