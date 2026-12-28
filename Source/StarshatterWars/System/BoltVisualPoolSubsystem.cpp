#include "BoltVisualPoolSubsystem.h"
#include "BoltWeaponActor.h"
#include "BeamWeaponActor.h"
#include "MissileActor.h"
#include "MuzzleFlashExplosionActor.h"
#include "Particles/ParticleSystemComponent.h"
#include "Engine/World.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "DynamicRHI.h"
#include "Components/AudioComponent.h"
#include "HAL/IConsoleManager.h"
namespace
{
TAutoConsoleVariable<int32> CVarBoltVisualPooling(TEXT("ssw.BoltVisualPooling"),1,
    TEXT("Reuse dormant client bolt visuals. Native shots and damage remain unchanged."));
}
bool UBoltVisualPoolSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    return !IsRunningDedicatedServer() && Super::ShouldCreateSubsystem(Outer);
}
void UBoltVisualPoolSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
    Super::OnWorldBeginPlay(InWorld);
    if (GUsingNullRHI || !InWorld.IsGameWorld() || InWorld.GetNetMode() == NM_DedicatedServer)
        return;

    // Carrier free mode can simulate weapons outside the mission loadout.
    // Retain every core variant across transitions and pool eviction in this world.
    for (const TCHAR* Variant : {TEXT("Blue"), TEXT("Green"), TEXT("OrangeYellow"), TEXT("Red")})
    {
        const FString Path = FString::Printf(TEXT("/Game/Effects/Weapons/NS_SSW_Bolt_%s.NS_SSW_Bolt_%s"), Variant, Variant);
        if (auto* System = LoadObject<UNiagaraSystem>(nullptr, *Path))
        {
            System->EnsureFullyLoaded();
            BoltSystems.Add(FName(Variant), System);
        }
    }
#if WITH_EDITOR
    // LoadObject alone leaves editor Niagara scripts pending until the first shot.
    // Cooked clients already have compiled scripts.
    for (const auto& Entry : BoltSystems)
        Entry.Value->WaitForCompilationComplete(false, false);
#endif
    UE_LOG(LogTemp, Display, TEXT("Bolt pool preloaded %d core systems"), BoltSystems.Num());
}

ABoltWeaponActor* UBoltVisualPoolSubsystem::Acquire(TSubclassOf<ABoltWeaponActor> Class,const FVector& Position,const FRotator& Rotation)
{
    return Cast<ABoltWeaponActor>(AcquireProjectile(Class.Get(), Position, Rotation));
}

bool UBoltVisualPoolSubsystem::Supports(const UClass* Class)
{
    if (!Class) return false;
    if (Class->IsChildOf(ABoltWeaponActor::StaticClass()) ||
        Class->IsChildOf(ABeamWeaponActor::StaticClass()) || Class->IsChildOf(AMissileActor::StaticClass()) ||
        Class->IsChildOf(AMuzzleFlashExplosionActor::StaticClass()))
        return true;
    if (!Class->IsChildOf(AExplosionActor::StaticClass())) return false;

    switch (Class->GetDefaultObject<AExplosionActor>()->ExplosionType)
    {
    case EExplosionType::SHIELD_FLASH:
    case EExplosionType::HULL_FLASH:
    case EExplosionType::BEAM_FLASH:
    case EExplosionType::SHOT_BLAST:
        return true;
    default:
        return false;
    }
}

AActor* UBoltVisualPoolSubsystem::AcquireProjectile(UClass* Class, const FVector& Position, const FRotator& Rotation)
{
    auto* World = GetWorld();
    if (!World || !Supports(Class))
        return nullptr;
    AActor* Actor = nullptr;
    if(CVarBoltVisualPooling.GetValueOnGameThread()!=0)
        if(auto* Bucket=Buckets.Find(Class))
            while(!Bucket->Idle.IsEmpty() && !Actor)
            {
                auto* Candidate=Bucket->Idle.Pop(EAllowShrinking::No).Get();
                IdleActors.Remove(Candidate);--IdleCount;
                if(IsValid(Candidate) && Candidate->GetWorld()==World) Actor=Candidate;
            }
    if(Actor) ++ReuseCount;
    else
    {
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags|=RF_Transient;
        Spawn.OverrideLevel=World->PersistentLevel;
        Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Actor = World->SpawnActor<AActor>(Class, Position, Rotation, Spawn);
        if (Actor && !Actor->IsA<ABoltWeaponActor>())
            AuthoredScales.Add(Actor, Actor->GetActorScale3D());
        if(Actor) ++SpawnCount;
    }
    if(Actor)
    {
        if (const FVector* Scale = AuthoredScales.Find(Actor))
            Actor->SetActorScale3D(*Scale);
        Actor->SetActorHiddenInGame(false);
        Actor->SetLifeSpan(0);Actor->SetActorEnableCollision(false);
        Actor->SetActorLocationAndRotation(Position,Rotation,false,nullptr,ETeleportType::TeleportPhysics);
        // BeginSimulationFlight remains the caller's activation boundary.
    }
    return Actor;
}
void UBoltVisualPoolSubsystem::Prime(UClass* Class, int32 Count)
{
    if (!Supports(Class) || CVarBoltVisualPooling.GetValueOnGameThread() == 0)
        return;

    const auto* Bucket = Buckets.Find(Class);
    const int32 Existing = Bucket ? Bucket->Idle.Num() : 0;
    if (Existing >= Count)
        return;

    const int32 Capacity = FMath::Min3(Count, MaximumIdlePerClass, MaximumIdleTotal - IdleCount + Existing);
    TArray<AActor*, TInlineAllocator<16>> Prepared;
    for (int32 Index = 0; Index < Capacity; ++Index)
        if (AActor* Actor = AcquireProjectile(Class, FVector::ZeroVector, FRotator::ZeroRotator))
            Prepared.Add(Actor);
    for (AActor* Actor : Prepared)
        Release(Actor);
}

void UBoltVisualPoolSubsystem::Release(AActor* Actor)
{
    if(!IsValid(Actor) || IdleActors.Contains(Actor)) return;
    auto* World=GetWorld();
    if(!World || World->bIsTearingDown || Actor->GetWorld()!=World || !Supports(Actor->GetClass()) ||
        CVarBoltVisualPooling.GetValueOnGameThread()==0)
    {
        AuthoredScales.Remove(Actor);
        Actor->Destroy();
        return;
    }
    auto& Bucket=Buckets.FindOrAdd(Actor->GetClass());
    if(IdleCount>=MaximumIdleTotal || Bucket.Idle.Num()>=MaximumIdlePerClass)
    {
        AuthoredScales.Remove(Actor);
        Actor->Destroy();
        return;
    }
    if (auto* Missile = Cast<AMissileActor>(Actor))
    {
        Missile->SetSimulationExhaust(false, false, 1.f);
        Missile->SelectFlightBody(nullptr,1.);
    }
    if (auto* Flash = Cast<AExplosionActor>(Actor))
    {
        Flash->SetPresentationClock(false, 1.f);
        Flash->ParticleEffect->DeactivateSystem();
        Flash->ParticleEffect->ResetParticles();
    }
    Actor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    Actor->SetLifeSpan(0);Actor->SetActorTickEnabled(false);
    Actor->SetActorEnableCollision(false);Actor->SetActorHiddenInGame(true);
    Actor->SetOwner(nullptr);Actor->SetInstigator(nullptr);
    TArray<UNiagaraComponent*> Effects;Actor->GetComponents(Effects);
    for(auto* Effect:Effects) if(Effect) Effect->DeactivateImmediate();
    TArray<UAudioComponent*> Audio;Actor->GetComponents(Audio);
    for(auto* Sound:Audio) if(Sound) Sound->Stop();
    Bucket.Idle.Add(Actor);IdleActors.Add(Actor);++IdleCount;
}
void UBoltVisualPoolSubsystem::Deinitialize()
{
    for(auto& Pair:Buckets)
        for(const auto& Pointer:Pair.Value.Idle) if(auto* Actor=Pointer.Get();IsValid(Actor)) Actor->Destroy();
    BoltSystems.Reset();
    Buckets.Empty();IdleActors.Empty();AuthoredScales.Empty();IdleCount=0;
    Super::Deinitialize();
}
