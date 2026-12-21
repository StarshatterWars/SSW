/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         SimContact.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Sensor Contact class
*/

#pragma once

#include "Types.h"
#include "SimObject.h"
#include "SimSystem.h"

#include "Math/Vector.h" // FVector

// +--------------------------------------------------------------------+

class Ship;
class SimShot;

class SimContact : public SimObserver
{
	friend class Sensor;

public:
	static const char* TYPENAME() { return "SimContact"; }

	SimContact();
	SimContact(Ship* s, float p, float a);
	SimContact(SimShot* s, float p, float a);
	virtual ~SimContact();

	int operator == (const SimContact& c) const;

	int ObservedId = 0; // Survives destruction notification for loss reporting.
    Ship*    GetShip()   const { return ship; }
	SimShot* GetShot()   const { return shot; }
	FVector Location() const;
    uint32 ObservationTime() const { return time; }
    FVector LastMeasurement() const { return loc; }
    FVector EstimatedVelocity() const { return velocity; }
    double Uncertainty() const;
    bool HasFix() const;
    static FVector BearingEstimate(FVector Origin, FVector Point);
    static double MaskReturn(double Return, double Range, int Decoys);
    static double ErrorRadius(double Initial, double Seconds);

	double   PasReturn() const { return ChannelReturn(d_pas, passiveTime); }
	double   ActReturn() const { return ChannelReturn(d_act, activeTime); }
	bool     PasLock()   const;
	bool     ActLock()   const;
	double   Age()       const;
	bool     IsProbed()  const { return probe; }

	DWORD    AcquisitionTime() const { return acquire_time; }

	int      GetIFF(const Ship* observer) const;
	void     GetBearing(const Ship* observer, double& az, double& el, double& r) const;
	double   Range(const Ship* observer, double limit = 75e3) const;

	bool     InFront(const Ship* observer) const;
	bool     Threat(const Ship* observer)  const;
	bool     Visible(const Ship* observer) const;

	void     Reset();
    void     Merge(SimContact* c);
	void     ClearTrack();
	void     UpdateTrack();
    static double Freshness(uint32 Now, uint32 Observed, double Lifetime);
    bool ConsumeObservation() { const bool Result = pending; pending = false; return Result; }
	int      TrackLength() const { return ntrack; }
	FVector  TrackPoint(int i) const;

	virtual bool         Update(SimObject* obj);
	virtual const char* GetObserverName() const;

private:
	Ship* ship = nullptr;
	SimShot* shot = nullptr;
	FVector  loc = FVector::ZeroVector;

	DWORD    acquire_time = 0;
	DWORD    time = 0;
    FVector velocity = FVector::ZeroVector;
    double error = 0.;
    uint32 activeTime = 0, passiveTime = 0;
    double ChannelReturn(float Strength, uint32 Stamp) const;
    bool pending = false;
    bool sampled = false;
    void AppendHistory();
    friend class FSSWOpsTracking;
    friend class FSSWOpsUncertainty;
    friend class FSSWOpsRetarget;

	FVector* track = nullptr;
	int      ntrack = 0;
	DWORD    track_time = 0;

	float    d_pas = 0.0f;  // power output
	float    d_act = 0.0f;  // mass, size
	bool     probe = false; // scanned by probe
};
