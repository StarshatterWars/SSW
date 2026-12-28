#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MissileActor.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;

/** Missile visual shared by carried stores and independent simulation shots. */
UCLASS(Blueprintable, BlueprintType)
class STARSHATTERWARS_API AMissileActor : public AActor
{
    GENERATED_BODY()
public:
    AMissileActor();

    /** Release a world-spawned flight actor; SimShot owns movement and lifetime. */
    UFUNCTION(BlueprintCallable, Category="Missile")
    void BeginSimulationFlight(bool bIgnited = true);
    void IgniteSimulationTrail();
    void SelectFlightBody(const class AEagleShipActor* Eagle,double UnitsPerMeter);
private:
    UPROPERTY(Transient) TObjectPtr<UStaticMesh> StandardBody;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> CompactBody;
public:
    void SetSimulationExhaust(bool bBurning,bool bPaused,float TimeDilation);

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="Missile")
    bool bInFlight = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Missile")
    TObjectPtr<USceneComponent> MissileRoot;

    /** Small engine exhaust, inherited by each missile Blueprint. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Missile|Trail")
    TObjectPtr<UNiagaraComponent> TrailComponent;

    /** Disable to position the trail manually in the Blueprint. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Missile|Trail")
    bool bAutoPositionTrail = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Missile|Trail")
    bool bEnableTrail = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Missile|Trail")
    bool bUseNativeExhaust = true;
    UPROPERTY() TObjectPtr<UNiagaraSystem> NativeTrailSystem;

    /** Imported stock missile meshes point along +Y; actor/simulation forward is +X.
     * Disable for a custom Blueprint that deliberately manages its own visual frame. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Missile|Mesh")
    bool bAlignImportedMeshForward = true;

    virtual void OnConstruction(const FTransform& Transform) override;

protected:
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UPROPERTY(Transient)
    TObjectPtr<UStaticMeshComponent> ThrusterDetail;

    void AlignImportedMeshes();
    void UpdateThrusterDetail();
    void PositionTrail();
};
