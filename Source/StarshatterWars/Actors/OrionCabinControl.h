#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCabinControl.generated.h"

class ACharacter;
class UNiagaraComponent;
class USoundBase;
class UStaticMesh;
class UStaticMeshComponent;
class UMaterialInterface;
class UPointLightComponent;

enum class EOrionCabinControl : uint8
{
    Toilet,
    Sink,
    Shower,
    Lights
};

UCLASS()
class AOrionCabinControl : public AActor
{
    GENERATED_BODY()

public:
    AOrionCabinControl();
    void Configure(EOrionCabinControl InFixture);
    void ConfigureToilet(UStaticMeshComponent& Toilet);
    void ConfigureLights(const TArray<UStaticMeshComponent*>& Fixtures, const TArray<TObjectPtr<UPointLightComponent>>& RoomLights);
    static bool SetRoomLightsFor(const ACharacter& Walker, bool bOn);
    bool IsLightSwitch() const { return Fixture == EOrionCabinControl::Lights; }
    bool AreLightsOn() const { return bLightsOn; }
    bool IsWaterRunning() const { return bWaterRunning; }
    bool IsSink() const { return Fixture == EOrionCabinControl::Sink; }
    bool IsShower() const { return Fixture == EOrionCabinControl::Shower; }
    bool CanUse(const ACharacter& Character, double& DistanceSquared) const;
    void Use();

private:
    UPROPERTY()
    TObjectPtr<UNiagaraComponent> Water;

    UPROPERTY()
    TObjectPtr<USoundBase> FlushSound;

    UPROPERTY()
    TObjectPtr<USoundBase> WaterOn;

    UPROPERTY()
    TObjectPtr<USoundBase> WaterOff;

    UPROPERTY()
    TObjectPtr<UStaticMeshComponent> SwitchButton;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> LightOn;

    UPROPERTY()
    TObjectPtr<UMaterialInterface> LightOff;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> CabinLights;

    UPROPERTY()
    TArray<TObjectPtr<UPointLightComponent>> CabinPointLights;

    UPROPERTY()
    TObjectPtr<UStaticMesh> ClosedToiletMesh;

    UPROPERTY()
    TObjectPtr<UStaticMesh> OpenToiletMesh;

    UPROPERTY()
    TWeakObjectPtr<UStaticMeshComponent> ToiletMesh;

    bool bLightsOn = true;
    EOrionCabinControl Fixture = EOrionCabinControl::Toilet;
    bool bWaterRunning = false;
    FTimerHandle StopTimer;
    void StopWater();
};
