#pragma once
#include "FighterActor.h"
#include "Styling/SlateBrush.h"
#include "ZodiacShipActor.generated.h"
class UBoxComponent;
class UMaterialInstanceDynamic;
class ANpcPilotCharacter;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UWidgetComponent;

UENUM(BlueprintType)
enum class EZodiacCabinFit : uint8
{
    LCA,
    SWACS,
    Ambulance,
    Mining,
    Cargo
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AZodiacShipActor : public AFighterActor
{
    GENERATED_BODY()
public:
    AZodiacShipActor();
    virtual bool SupportsBoardingLadder() const override { return false; }
    void OnConstruction(const FTransform& Transform) override;
    void Tick(float DeltaTime) override;
    void Destroyed() override;
    void BindRuntimeShip(Ship* InShip) override;
    bool HasRearBoarding() const;
    void ConfigureInspectionBerth();
    bool CanOperateRearRamp() const;
    bool IsRearRampRequestedOpen() const { return bRampRequestedOpen; }
    bool IsRearRampOpen() const { return RampProgress >= 1.f && bRampRequestedOpen; }
    bool IsSwivelFacingFlight() const { return SeatProgress >= 1.f; }
    bool RequestRearRamp(bool bOpen);
    void SetSwivelFacingFlight(bool bForward) { bSeatFacingFlight = bForward; }
    FVector GetRearRampApproach() const;
    FTransform GetPilotSeatAnchor() const;
    bool SetCinematicFlightDeck(bool bEnabled);
    FTransform GetCinematicFlightDeckView() const;

    UPROPERTY(EditAnywhere, Category="Zodiac|Preview")
    bool bPreviewRearRampOpen = false;
    UPROPERTY(EditAnywhere, Category="Zodiac|Preview")
    EZodiacCabinFit PreviewCabinFit = EZodiacCabinFit::LCA;

protected:
    virtual void ApplyAuthoredAttachmentDefaults() override;
    bool ShouldFitMainEnginePortsToHull() const override;
    bool ShowsParkedCabin() const override;

private:
    void UpdateCabinMechanisms();
    void ApplyCabinFit(EZodiacCabinFit Fit);
    void ApplyRoleLivery(EZodiacCabinFit Fit);
    double ResolveRampPitch() const;

    UPROPERTY() TObjectPtr<UStaticMeshComponent> RearRamp;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> RampExtension;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> SwivelSeat;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> CabinMissionFit;
    UPROPERTY() TObjectPtr<UBoxComponent> RampFloor;
    UPROPERTY() TObjectPtr<UBoxComponent> ExtensionFloor;
    UPROPERTY() TArray<TObjectPtr<UBoxComponent>> CabinFloors;
    UPROPERTY() TObjectPtr<UBoxComponent> RampBarrier;
    UPROPERTY() TObjectPtr<class UPointLightComponent> PatrolLight;
    bool bPolicePatrol = false;
    UPROPERTY() TObjectPtr<class UPointLightComponent> BoardingLight;
    UPROPERTY() TObjectPtr<class UPointLightComponent> FlightDeckLight;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> CinematicCopilotSeat;
    UPROPERTY() TObjectPtr<USceneCaptureComponent2D> ForwardViewCamera;
    UPROPERTY(Transient) TObjectPtr<UWidgetComponent> ForwardViewMonitor;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> PressureLiner;
    UPROPERTY(Transient) TObjectPtr<UTextureRenderTarget2D> ForwardViewTexture;
    UPROPERTY(Transient) TArray<TObjectPtr<ANpcPilotCharacter>> CinematicCrew;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> RoleLivery;
    FSlateBrush ForwardViewBrush;
    float TimeSinceForwardCapture = 0.f;

    float RampProgress = 0.f;
    float SeatProgress = 1.f;
    double RampPitch = 125.;
    bool bRampRequestedOpen = false;
    bool bSeatFacingFlight = true;
    bool bInspectionBerth = false;
    bool bCinematicFlightDeck = false;
};
