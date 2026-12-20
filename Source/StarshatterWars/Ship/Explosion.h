/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         Explosion.h
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC

    OVERVIEW
    ========
    Simulation events for Unreal explosion effects
*/

#pragma once

#include "Types.h"
#include "SimObject.h"

// Minimal Unreal include for FVector:
#include "Math/Vector.h"
#include "GameStructs_System.h"

// +--------------------------------------------------------------------+

class SimRegion;
class Ship;

// +--------------------------------------------------------------------+

struct FExplosionPresentation
{
 EExplosionType ContactSurface=EExplosionType::NONE;
 uint64 Serial=0;EExplosionType Type=EExplosionType::NONE;
 FVector Location=FVector::ZeroVector;
 float ExplosionScale=1,ParticleScale=1,Lifetime=0;
 SimRegion* Region=nullptr;bool bHidden=false;
 FString FlashId;bool bMuzzleFlash=false;const Ship* Shooter=nullptr;FVector Direction=FVector::ForwardVector;
};

class Explosion : public SimObject,
    public SimObserver
{
public:
    static const char* TYPENAME() { return "Explosion"; }

    Explosion(EExplosionType type,
        const FVector& pos,
        const FVector& vel,
        float exp_scale,
        float part_scale,
        SimRegion* rgn = 0,
        SimObject* source = 0);

    virtual ~Explosion();

    virtual void      ExecFrame(double seconds);

    FExplosionPresentation GetPresentation() const;
    static TArray<FExplosionPresentation> ConsumePresentationEvents();
    static void ClearPresentationEvents();
    void QueuePresentationEvent() const;
    static void QueueMissileContact(const FVector& Position, SimRegion* Region, bool Shield);
    static void QueueMuzzleFlash(const FVector& Position,const FVector& Direction,float FlashScale,SimRegion* Region,const Ship* Shooter,const FString& FlashId=FString());

    // SimObserver interface:
    virtual bool         Update(SimObject* obj);
    virtual const char* GetObserverName() const;

protected:
    uint64 PresentationSerial=0;
    float PresentationExplosionScale=1,PresentationParticleScale=1;
    EExplosionType               type;

    SimObject* source;
    FVector           mount_rel;
};
