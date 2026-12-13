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

    void SetBerthIdentity(const FText& Name, const FText& Callsign, const FText& Number);

    UPROPERTY(BlueprintAssignable, Category = "Orion Panel")
    FOrionDoorCodeEntered OnCodeEntered;

    bool TryPressAimedKey(const APawn& Pawn, const APlayerController& Player);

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

    void RefreshReadout();

    UPROPERTY(VisibleAnywhere, Category = "Orion Panel")
    TObjectPtr<class UOrionKeypadLockComponent> KeypadLock;
};
