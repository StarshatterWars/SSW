/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    SUBSYSTEM:    Stars.exe
    FILE:         Explosion.cpp
    AUTHOR:       Carlos Bott

    ORIGINAL AUTHOR AND STUDIO:
    John DiCamillo / Destroyer Studios LLC

    OVERVIEW
    ========
    Simulation events for Unreal explosion effects
*/

#include "Explosion.h"

#include "CameraManager.h"
#include "Ship.h"
#include "Sim.h"

namespace
{
    uint64 NextExplosionPresentationSerial = 0;
    TArray<FExplosionPresentation> ExplosionPresentationEvents;
}

Explosion::Explosion(EExplosionType InType, const FVector& InPos, const FVector& InVel,
    float InExplosionScale, float InParticleScale, SimRegion*, SimObject* InSource)
    : SimObject("Explosion", ESimObject::EXPLOSION)
    , PresentationSerial(++NextExplosionPresentationSerial)
    , PresentationExplosionScale(InExplosionScale)
    , PresentationParticleScale(InParticleScale)
    , type(InType)
    , source(InSource)
    , mount_rel(FVector::ZeroVector)
{
    Observe(source);
    MoveTo(InPos);
    velocity = InVel;
    drag = 0.3f;
    life = InType == EExplosionType::QUANTUM_FLASH ? 1.1 : 0.0;
    if (source)
    {
        const Camera& Cam = source->GetCam();
        const FVector Offset = InPos - source->GetLocation();
        mount_rel = FVector(FVector::DotProduct(Offset, Cam.vrt()),
            FVector::DotProduct(Offset, Cam.vup()), FVector::DotProduct(Offset, Cam.vpn()));
    }
}


FExplosionPresentation Explosion::GetPresentation() const
{
 FExplosionPresentation P;P.Serial=PresentationSerial;P.Type=type;P.Location=GetLocation();
 P.ExplosionScale=PresentationExplosionScale;P.ParticleScale=PresentationParticleScale;P.Lifetime=GetLife();P.Region=GetRegion();
 Sim* S=Sim::GetSim();Ship* Player=S?S->GetPlayerShip():nullptr;
 P.bHidden=Player && source==Player && CameraManager::GetCameraMode()==CameraManager::MODE_COCKPIT && !Player->IsDying();
 return P;
}
TArray<FExplosionPresentation> Explosion::ConsumePresentationEvents(){TArray<FExplosionPresentation> Result=MoveTemp(ExplosionPresentationEvents);ExplosionPresentationEvents.Reset();return Result;}
void Explosion::QueueMuzzleFlash(const FVector& Position,const FVector& Direction,float FlashScale,SimRegion* Region,const Ship* Shooter,const FString& FlashId)
{
 if(FlashScale<=0)return;
 FExplosionPresentation P;P.Serial=++NextExplosionPresentationSerial;P.Location=Position;P.Direction=Direction;
 P.ExplosionScale=P.ParticleScale=FlashScale;P.Region=Region;P.bMuzzleFlash=true;P.Shooter=Shooter;P.FlashId=FlashId;
 ExplosionPresentationEvents.Add(P);
}
void Explosion::QueueMissileContact(const FVector& Position, SimRegion* Region, bool Shield)
{
    FExplosionPresentation P;
    P.Serial=++NextExplosionPresentationSerial;
    P.Type=EExplosionType::SHOT_BLAST;
    P.ContactSurface=Shield ? EExplosionType::SHIELD_FLASH : EExplosionType::HULL_FLASH;
    P.Location=Position;
    P.Region=Region;
    P.ExplosionScale=20.f;
    ExplosionPresentationEvents.Add(P);
}
void Explosion::QueuePresentationEvent() const{ExplosionPresentationEvents.Add(GetPresentation());}
void Explosion::ClearPresentationEvents(){ExplosionPresentationEvents.Reset();}


// +--------------------------------------------------------------------+

Explosion::~Explosion() = default;

// +--------------------------------------------------------------------+

bool
Explosion::Update(SimObject* obj)
{
    if (obj == source) {
        source = 0;

        if (life < 0 || life > 4)
            life = 4;
    }

    return SimObserver::Update(obj);
}

const char*
Explosion::GetObserverName() const
{
    static char NameBuffer[128];

    if (source && source->GetName()) {
        // UE-safe formatting, no __FILE__/__LINE__, no wide chars
        snprintf(NameBuffer, sizeof(NameBuffer),
            "Explosion(%s)", source->GetName());
    }
    else {
        snprintf(NameBuffer, sizeof(NameBuffer), "Explosion");
    }

    return NameBuffer;
}








// +--------------------------------------------------------------------+

void Explosion::ExecFrame(double DeltaSeconds)
{
    if (source)
    {
        const Camera& Cam = source->GetCam();
        MoveTo(source->GetLocation() + mount_rel.X * Cam.vrt()
            + mount_rel.Y * Cam.vup() + mount_rel.Z * Cam.vpn());
    }
    life -= DeltaSeconds;
    if (source && source->GetLife() == 0) life = 0;
}
