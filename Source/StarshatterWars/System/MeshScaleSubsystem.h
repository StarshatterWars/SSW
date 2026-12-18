#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Components/SceneComponent.h"
#include "MeshScaleSubsystem.generated.h"

class UInstancedStaticMeshComponent;

UCLASS()
class UMeshScaleSubsystem final : public UWorldSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void OnWorldBeginPlay(UWorld& World) override;
    virtual void Deinitialize() override;
private:
    FDelegateHandle Spawn;
    bool bCorrecting=false;
    void CheckMesh(USceneComponent*,EUpdateTransformFlags,ETeleportType);
    void CheckInstance(UInstancedStaticMeshComponent*,int32);
    void Watch(UActorComponent*);
    void WatchActor(AActor*);
    void WatchLevel(ULevel*,UWorld*);
};
