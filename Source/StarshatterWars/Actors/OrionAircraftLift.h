#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionAircraftLift.generated.h"

class USpotLightComponent;
class UStaticMeshComponent;

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionAircraftLift : public AActor
{
    GENERATED_BODY()

public:
    AOrionAircraftLift();
    void Tick(float DeltaSeconds) override;

    UFUNCTION(BlueprintCallable, Category="Aircraft Lift")
    bool RequestLanding(bool bUpper);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Aircraft Lift", meta=(ClampMin="1.0"))
    float TravelCentimeters = 3462.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Aircraft Lift", meta=(ClampMin="1.0"))
    float SpeedCentimeters = 450.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Aircraft Lift")
    bool bPreviewCycle = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Aircraft Lift")
    TObjectPtr<UStaticMeshComponent> Platform;

protected:
    void BeginPlay() override;

private:
    enum class EPhase : uint8 { Docked, Raising, Traveling, Lowering };

    void UpdateGuards();
    void UpdateBeacons(float DeltaSeconds);
    void SchedulePreview();

    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> Guards;

    UPROPERTY()
    TArray<TObjectPtr<USpotLightComponent>> Beacons;

    EPhase Phase = EPhase::Docked;
    FTimerHandle PreviewTimer;
    float DockedGuardFraction = 0.f;
    float BeaconYaw = 0.f;
    bool bAtUpper = true;
    bool bTargetUpper = true;
};
