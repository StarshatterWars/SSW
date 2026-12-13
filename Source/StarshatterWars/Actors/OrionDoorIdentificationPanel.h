#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionDoorIdentificationPanel.generated.h"

class APawn;
class APlayerController;
class UMaterialInterface;
class UStaticMeshComponent;
class UTextRenderComponent;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOrionDoorCodeEntered, const FString&, Digits);

/** Editable squadron nameplate or four-character access readout. */
UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionDoorIdentificationPanel : public AActor
{
    GENERATED_BODY()

public:
    AOrionDoorIdentificationPanel();
    virtual void OnConstruction(const FTransform& Transform) override;

    UPROPERTY(EditAnywhere, Category = "Orion Panel")
    FText PrimaryLine;

    UPROPERTY(EditAnywhere, Category = "Orion Panel")
    FText SecondaryLine;

    UPROPERTY(EditAnywhere, Category = "Orion Panel")
    TObjectPtr<UMaterialInterface> SquadronPatchMaterial;

    UPROPERTY(EditAnywhere, Category = "Orion Panel")
    bool bAccessReadout = false;

    /** Display the digits supplied by a door interaction. Empty positions show dashes. */
    UFUNCTION(BlueprintCallable, Category = "Orion Panel")
    void SetEnteredDigits(const FString& Digits);

    UFUNCTION(BlueprintCallable, Category = "Orion Panel")
    void PressDigit(int32 Digit);

    bool ConfigureSidearmSafe(const FString& BerthNumber);
    bool ConfigureBerthAccess(class APersonnelSlidingDoor& Door, const FString& BerthNumber);
    void SetBerthIdentity(const FText& Name, const FText& Callsign, const FText& Number);

    UPROPERTY(BlueprintAssignable, Category = "Orion Panel")
    FOrionDoorCodeEntered OnCodeEntered;

    bool TryPressAimedKey(APawn& Pawn, const APlayerController& Player, bool bExecute = true);

protected:
    void BeginPlay() override;

private:
    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<UStaticMeshComponent> Housing;

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<UStaticMeshComponent> Emblem;

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<UTextRenderComponent> Primary;

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<UTextRenderComponent> Secondary;

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<UTextRenderComponent> Readout;

    UPROPERTY()
    TObjectPtr<UTextRenderComponent> BerthNumber;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> Keys;

    UPROPERTY()
    TArray<TObjectPtr<UTextRenderComponent>> KeyLabels;

    friend class FOrionPlayerBerthTest;
    bool bSidearmSafe = false;
    void EnterDigit(int32 Digit, APawn* Pawn);
    void RefreshReadout();

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<class UOrionKeypadLockComponent> KeypadLock;
    void ApplyDarkHousing(bool bGlowSideStrips);
    TWeakObjectPtr<class APersonnelSlidingDoor> ControlledDoor;
};
