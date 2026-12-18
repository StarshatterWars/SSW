#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BoltVisualPoolSubsystem.generated.h"
class ABoltWeaponActor;
class UNiagaraSystem;
USTRUCT()
struct FBoltVisualPoolBucket
{
    GENERATED_BODY()
    UPROPERTY() TArray<TObjectPtr<AActor>> Idle;
};
/** Presentation only. Native SimShot ownership and damage never enter the pool. */
UCLASS()
class STARSHATTERWARS_API UBoltVisualPoolSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
    virtual void OnWorldBeginPlay(UWorld& InWorld) override;
    virtual void Deinitialize() override;
    UNiagaraSystem* FindBoltSystem(FName Variant) const { return BoltSystems.FindRef(Variant).Get(); }
    ABoltWeaponActor* Acquire(TSubclassOf<ABoltWeaponActor> Class,const FVector& Position,const FRotator& Rotation);
    AActor* AcquireProjectile(UClass* Class, const FVector& Position, const FRotator& Rotation);
    void Release(AActor* Actor);
    void Prime(UClass* Class, int32 Count);
    static bool Supports(const UClass* Class);
    int32 GetIdleCount() const{return IdleCount;}
    uint64 GetSpawnCount() const{return SpawnCount;}
    uint64 GetReuseCount() const{return ReuseCount;}
private:
    UPROPERTY(Transient) TMap<FName,TObjectPtr<UNiagaraSystem>> BoltSystems;
    UPROPERTY(Transient) TMap<TObjectPtr<UClass>,FBoltVisualPoolBucket> Buckets;
    UPROPERTY(Transient) TSet<TObjectPtr<AActor>> IdleActors;
    TMap<TWeakObjectPtr<AActor>, FVector> AuthoredScales;
    int32 IdleCount=0;
    uint64 SpawnCount=0,ReuseCount=0;
    static constexpr int32 MaximumIdlePerClass=32;
    static constexpr int32 MaximumIdleTotal=256;
};
