#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCorridorPanel.generated.h"

class UMaterialInterface;

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionCorridorPanel : public AActor
{
    GENERATED_BODY()

public:
    virtual void OnConstruction(const FTransform& Transform) override;
    virtual void PostInitializeComponents() override;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor")
    TObjectPtr<UMaterialInterface> StripeMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor")
    bool bShowDeckIndicator = false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion Corridor",
        meta = (MultiLine = true, EditCondition = "bShowDeckIndicator"))
    FText DeckIndicatorText;

private:
    void ApplyPanelSettings();
};
