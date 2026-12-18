/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         SimObject.h
	AUTHOR:       Carlos Bott
	ORIGINAL:     John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Simulation Object and Observer classes
*/
#pragma once
#include "Types.h"
#include "Physical.h"
#include "List.h"

// +--------------------------------------------------------------------+
// Forward declarations (keep header light)

class UTexture2D;

class Sim;
class SimRegion;
class SimObserver;
class SimScene;

// +--------------------------------------------------------------------+

class SimObject : public Physical
{
	friend class SimRegion;

public:
    // Native simulation types are not UObjects. Match Unreal's no-RTTI modules.
    virtual class Ship* AsShip() { return nullptr; }
    virtual class SimShot* AsShot() { return nullptr; }
    virtual class Asteroid* AsAsteroid() { return nullptr; }
    static Ship* ToShip(SimObject* Object) { return Object ? Object->AsShip() : nullptr; }
	static const char* TYPENAME() { return "SimObject"; }

	SimObject() : region(0), objid(0), active(0), notifying(0) {}
	SimObject(const char* n, ESimObject t = ESimObject::NONE) : Physical(n, t), region(0), objid(0), active(0), notifying(0) {}
	virtual ~SimObject();

	virtual SimRegion*	 GetRegion()                 const { return region; }
	virtual void         SetRegion(SimRegion* rgn) { region = rgn; }

	virtual void         Notify();
	virtual void         Register(SimObserver* obs);
	virtual void         Unregister(SimObserver* obs);

	virtual void         Activate(SimScene& scene);
	virtual void         Deactivate(SimScene& scene);

	virtual DWORD        GetObjID() const { return objid; }
	virtual void         SetObjID(DWORD oid) { objid = oid; }

	virtual bool         IsHostileTo(const SimObject* o) const
	{
		return false;
	}

protected:
	SimRegion* region;
	List<SimObserver>    observers;
	DWORD                objid;
	bool                 active;
	bool                 notifying;
};

// +--------------------------------------------------------------------+

class SimObserver
{
public:
	static const char* TYPENAME() { return "SimObserver"; }

	virtual ~SimObserver();

	int operator == (const SimObserver& o) const { return this == &o; }

	virtual bool			Update(SimObject* obj);
	virtual const char*		GetObserverName() const;

	virtual void			Observe(SimObject* obj);
	virtual void			Ignore(SimObject* obj);

protected:
	List<SimObject>			observe_list;
};

