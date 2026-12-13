#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCorridorPanel.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;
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
    virtual void Destroyed() override;

    void InstallDoor();
    AActor* GetInstalledDoor() const { return SpawnedDoor.Get(); }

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
    bool bHasDoubleDoor = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings")
    bool bNormallyOpen = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings")
    bool bHasWindow = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings",
        meta = (EditCondition = "bHasDoor || bHasDoubleDoor"))
    TSubclassOf<AActor> DoorType;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings",
        meta = (EditCondition = "bHasDoor || bHasDoubleDoor", MakeEditWidget = true))
    FTransform DoorMount;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Openings",
        meta = (EditCondition = "bHasDoor || bHasDoubleDoor"))
    FText DoorLabel;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Pictures")
    bool bHasPicture = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Orion Corridor|Pictures",
        meta = (EditCondition = "bHasPicture"))
    TObjectPtr<UStaticMesh> PictureType;


private:
    UPROPERTY(Transient)
    TObjectPtr<AActor> SpawnedDoor;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UStaticMeshComponent>> DoorPlaqueMeshes;

    UPROPERTY(Transient)
    TArray<TObjectPtr<UTextRenderComponent>> DoorPlaqueLabels;

    void ApplyPanelSettings();
    void UpdateDoorPlaques();
};
