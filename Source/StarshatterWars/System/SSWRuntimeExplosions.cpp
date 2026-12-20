#include "SSWRuntimeSubsystem.h"
#include "ExplosionActor.h"
#include "ShotBlastExplosionActor.h"
#include "MuzzleFlashExplosionActor.h"
#include "BoltVisualPoolSubsystem.h"
#include "ShipActor.h"
#include "Ship.h"
#include "WeaponPresentationFrame.h"
#include "Explosion.h"
#include "Sim.h"
#include "SimRegion.h"
#include "Engine/World.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace
{
void ReleaseExplosionVisual(AExplosionActor& Actor, UBoltVisualPoolSubsystem* Pool)
{
 if (Pool && UBoltVisualPoolSubsystem::Supports(Actor.GetClass())) Pool->Release(&Actor);
 else Actor.Destroy();
}
}

void USSWRuntimeSubsystem::ClearExplosionVisuals()
{
 auto* Pool = GetWorld() ? GetWorld()->GetSubsystem<UBoltVisualPoolSubsystem>() : nullptr;
 for (auto& Entry : ExplosionVisuals)
  if (AExplosionActor* Actor = Entry.Value.Get()) ReleaseExplosionVisual(*Actor, Pool);
 ExplosionVisuals.Empty();ExplosionVisualRegion=nullptr;Explosion::ClearPresentationEvents();
}
void USSWRuntimeSubsystem::SyncExplosionClock()
{
 for(auto& P:ExplosionVisuals)if(auto* A=P.Value.Get())A->SetPresentationClock(bPaused,TimeCompression);
}
void USSWRuntimeSubsystem::UpdateExplosionVisuals(double Seconds, bool bPresentationPaused)
{
 TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ExplosionVisuals);
 auto Events=Explosion::ConsumePresentationEvents();
 UWorld* World = GetWorld();
 SimRegion* Region=SimInstance?SimInstance->GetActiveRegion():nullptr;
 if(!World || !Region || !MissionPresentationBuilder.IsValid()){ClearExplosionVisuals();return;}
 auto* Pool = World->GetSubsystem<UBoltVisualPoolSubsystem>();
 if (ExplosionVisualRegion != Region)
 {
  for (auto& Entry : ExplosionVisuals)
   if (AExplosionActor* Actor = Entry.Value.Get()) ReleaseExplosionVisual(*Actor, Pool);
  ExplosionVisuals.Empty();
  ExplosionVisualRegion = Region;
 }
 TMap<uint64,FExplosionPresentation> Current;TSet<uint64> Live;
 for(auto& E:Events)if(E.Region==Region)Current.Add(E.Serial,E);
 auto& Explosions=Region->GetExplosions();
 for(int I=0;I<Explosions.size();++I)if(auto* E=Explosions[I]){
  const auto State=E->GetPresentation();Current.Add(State.Serial,State);Live.Add(State.Serial);
 }
 for(const auto& P:Current){
  auto* Actor=ExplosionVisuals.FindRef(P.Key).Get();const auto& State=P.Value;
  if(!Actor){
   UClass* Class=State.bMuzzleFlash?AMuzzleFlashExplosionActor::MuzzleClass().Get():AExplosionActor::VisualClass(State.Type).Get();if(!Class)continue;
   const FVector Position = GetVisualLocationForRegion(Region, State.Location);
   if (Pool && State.Lifetime >= 0 && UBoltVisualPoolSubsystem::Supports(Class))
    Actor = Cast<AExplosionActor>(Pool->AcquireProjectile(Class, Position, FRotator::ZeroRotator));
   else
   {
    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Actor = World->SpawnActor<AExplosionActor>(Class, Position, FRotator::ZeroRotator, Params);
   }
   if(!Actor)continue;
   // Quantum's billboard and particle system share the ship-sized envelope.
   const bool bQuantum = State.Type == EExplosionType::QUANTUM_FLASH;
   Actor->SetActorScale3D(Actor->GetActorScale3D()*GetPresentationUnitsPerMeter(Region)*(bQuantum ? State.ExplosionScale : 1.f));
   const float DisplayScale=(bQuantum ? 1.f : State.ExplosionScale)*(State.bMuzzleFlash?AMuzzleFlashExplosionActor::PresentationSize:1.f);
   if(auto* M=Cast<AMuzzleFlashExplosionActor>(Actor))
   {
    // Billboard extents are world units; they do not inherit the actor scale.
    M->SetFlashAppearance(State.FlashId,DisplayScale * GetPresentationUnitsPerMeter(Region));
   }
   if (auto* Blast = Cast<AShotBlastExplosionActor>(Actor))
       Blast->StartFlash(DisplayScale, GetPresentationUnitsPerMeter(Region), State.ContactSurface);
   ExplosionVisuals.Add(P.Key,Actor);Actor->PlayExplosion(DisplayScale,State.ParticleScale,State.Lifetime);
  }
  if(Live.Contains(P.Key))Actor->SyncSimulationLifetime(State.Lifetime);
  Actor->SetPresentationClock(bPresentationPaused,TimeCompression);
  Actor->SetActorLocation(GetVisualLocationForRegion(Region,State.Location));Actor->SetActorHiddenInGame(State.bHidden);
  if(State.bMuzzleFlash){
   const FVector Forward=ConvertLegacyShipLocationToUE(State.Direction).GetSafeNormal();
   if(!Forward.IsNearlyZero())Actor->SetActorRotation(Forward.Rotation());
   // Resolve the shooter only after validating the non-owning simulation pointer.
   const Ship* Shooter=State.Shooter;
   if(Shooter && Region->GetShips().contains(Shooter))
   {
    if (AShipActor* Visual = Shooter->GetNativePresentation(); IsValid(Visual) &&
        Visual->GetWorld() == GetWorld() && !Visual->IsActorBeingDestroyed() && Actor->GetAttachParentActor() != Visual)
     Actor->AttachToActor(Visual, FAttachmentTransformRules::KeepWorldTransform);
   }
  }
 }
 for(auto It=ExplosionVisuals.CreateIterator();It;++It){
  auto* A=It.Value().Get();
  if(!A){It.RemoveCurrent();continue;}
  if (!bPresentationPaused && !Current.Contains(It.Key()))
   if (auto* Blast = Cast<AShotBlastExplosionActor>(A)) Blast->FadeFlash(Seconds);
  const bool bEnded = A->IsPersistentPresentation() && !Live.Contains(It.Key());
  if (bEnded || (!Current.Contains(It.Key()) && A->AdvancePresentation(Seconds, false)))
  {
   ReleaseExplosionVisual(*A, Pool);
   It.RemoveCurrent();
  }
 }
}
