#pragma once
#include "CoreMinimal.h"
#include "ShipActor.h"
#include "FighterActor.generated.h"

class ANpcPilotActor;

class UStaticMeshComponent;
class UChildActorComponent;
class UFighterLandingGearComponent;

namespace SSWFighterScale
{
    // Remove the former fourfold presentation scale from Orion's aircraft.
    inline constexpr double LegacyToCarrier = 0.25;
}

/** Authoring data only; coordinates are unscaled ship-local (forward, right, up). */
USTRUCT(BlueprintType)
struct FFighterLandingGearDefinition
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Landing Gear") bool bEnabled = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Landing Gear") FVector RetractedPosition = FVector::ZeroVector;
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Landing Gear") FVector ExtendedPosition = FVector::ZeroVector;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Landing Gear") FString Model;
    FFighterLandingGearDefinition() = default;
    FFighterLandingGearDefinition(const TCHAR* InModel, const FVector& Start, const FVector& End)
        : RetractedPosition(Start), ExtendedPosition(End), Model(InModel) {}
};

/** Shared fighter presentation. Legacy Ship/LandingGear remain the flight and gear authority. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AFighterActor : public AShipActor
{
    GENERATED_BODY()
public:
    AFighterActor();
    void SetCockpitViewActive(bool Active) { bCockpitViewActive = Active; }
    bool IsCockpitViewActive() const { return bCockpitViewActive; }
    void UseNetworkChaseView();
    bool HasBoardingCanopy() const;
    virtual FTransform GetBoardingLadderAnchor() const;
    virtual FVector GetBoardingPlatformLocation() const;
    virtual FVector GetBoardingCockpitSeat() const;
    virtual bool IsBoardingLadderApproach(const FVector& Feet, const FVector& TravelDirection) const;
    virtual bool UsesBuiltInLadder() const { return false; }
    virtual bool SupportsBoardingLadder() const { return !bNetworkChaseView; }
    void DeployBoardingLadder(bool Deploy);
    bool HasReadyLadder() const;
    TWeakObjectPtr<UStaticMeshComponent> PortableLadder;
    float GetBoardingCanopyFraction() const { return BoardingCanopyFraction; }
    virtual float GetVisualGearDeployment(float Deployment) const { return Deployment; }
    void SetBoardingCanopy(float OpenFraction);
    bool bCockpitViewActive = false;
    bool bNetworkChaseView = false;
    // Shuttles reuse a cockpit assembly without the Falcon-specific canopy alignment.
    bool bUseAuthoredCockpitMount = false;
    // Assign meshes and relative transforms directly in each fighter Blueprint.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Meshes") TObjectPtr<UStaticMeshComponent> LeftGear;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Meshes") TObjectPtr<UStaticMeshComponent> RightGear;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Meshes") TObjectPtr<UStaticMeshComponent> NoseGear;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Meshes") TObjectPtr<UStaticMeshComponent> Cockpit;

    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void BindRuntimeShip(Ship* InShip) override;
    virtual void Tick(float DeltaTime) override;
    const ANpcPilotActor* GetAssignedNpcPilot() const;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Components") TObjectPtr<USceneComponent> FighterCockpitRoot;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Components") TObjectPtr<USceneComponent> FighterLandingGearRoot;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Components") TObjectPtr<USceneComponent> FighterLaunchRoot;
    /** Select this native component and set Child Actor Class to your cockpit BP. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Cockpit") TObjectPtr<UChildActorComponent> CockpitComponent;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Cockpit") FString AuthoredCockpitModel;
    /** Legacy source metadata, not an additional UE scale multiplier. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Cockpit") float AuthoredCockpitScale = 1;
    /** Imported FalconPit origin correction in fighter-local units; does not move the simulation bridge. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Cockpit")
    FVector FalconCockpitVisualOffset = FVector(-59.61085f, -0.036505f, -4.81578f);
    /** Exactly one native child-actor component per nested .def gear entry. */
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Landing Gear") TArray<TObjectPtr<UFighterLandingGearComponent>> LandingGearActors;
    /** Optional class overrides for compatibility; empty entries preserve component-level BP classes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Landing Gear") TArray<TSubclassOf<AActor>> LandingGearBlueprintClasses;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category="Fighter|Landing Gear") TArray<FFighterLandingGearDefinition> GearDefinitions;
    /** Editor/unbound-actor preview only. Bound ships always use the legacy deployment fraction. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Fighter|Landing Gear", meta=(ClampMin="0", ClampMax="1")) float PreviewGearDeployment = 0;
    UFUNCTION(BlueprintPure, Category="Fighter|Landing Gear") float GetLandingGearDeployment() const;
    /** Compatibility entry point: synchronizes native components without creating markers or slots. */
    UFUNCTION(BlueprintCallable, Category="Fighter|Landing Gear") void SynchronizeLandingGearMarkers();
protected:
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") TObjectPtr<UStaticMesh> BoardingFixedHull;
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") TObjectPtr<UStaticMesh> BoardingCanopyMesh;
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") TObjectPtr<UStaticMesh> BoardingInteriorMesh;
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") FVector BoardingCanopyPivot = FVector::ZeroVector;
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") FVector BoardingCanopyAxis = FVector::XAxisVector;
    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") float BoardingCanopyAngle = 0.f;
    float BoardingCanopyFraction = 0.f;

    UPROPERTY(EditDefaultsOnly, Category="Fighter|Canopy") FVector BoardingCanopySlide = FVector::ZeroVector;
    /** Called once in each concrete native constructor with its authored definitions. */
    void InitializeNativeFighterAttachments(const TCHAR* CockpitModel, float CockpitScale,
        const FVector& CockpitPosition, const TArray<FFighterLandingGearDefinition>& Definitions);
    void UpdateLandingGearPresentation(bool bForce = false);
    void ConfigureCockpitBlueprint();
    void UpdateCockpitPresentation();
    virtual bool ShowsParkedCabin() const { return false; }
    int32 LastReportedGearState = INDEX_NONE;

private:
    TOptional<bool> PresentedCockpitVisibility;
    double CockpitHullScale = 0.0;
    float PresentedGearDeployment = -1.0f;
    uint8 PresentedGearVisibility = 0;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    UPROPERTY(Transient) TObjectPtr<ANpcPilotActor> AssignedNpcPilot;
    void UpdateNpcPilot();
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> MovingCanopy;
    UPROPERTY(Transient) TObjectPtr<UStaticMesh> ClosedHull;
    UPROPERTY(Transient) TObjectPtr<UStaticMeshComponent> ExteriorInterior;
};
