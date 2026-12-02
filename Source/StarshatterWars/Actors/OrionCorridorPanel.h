#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCorridorPanel.generated.h"

class UMaterialInterface;
class UStaticMesh;

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionCorridorPanel : public AActor
{
    GENERATED_BODY()

public:
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void PostInitializeComponents() override;
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor")
    TObjectPtr<UMaterialInterface> StripeMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor")
    bool bShowDeckIndicator = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor",
        meta = (MultiLine = true, EditCondition = "bShowDeckIndicator"))
    FText DeckIndicatorText;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings")
    bool bHasDoor = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings")
    bool bHasWindow = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings",
        meta = (EditCondition = "bHasDoor"))
    TSubclassOf<AActor> DoorType;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings",
        meta = (EditCondition = "bHasDoor", MakeEditWidget = true))
    FTransform DoorMount;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Pictures")
    bool bHasPicture = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Pictures",
        meta = (EditCondition = "bHasPicture"))
    TObjectPtr<UStaticMesh> PictureType;


private:
    UPROPERTY(Transient)
    TObjectPtr<AActor> SpawnedDoor;

    void ApplyPanelSettings();
};
