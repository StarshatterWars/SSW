#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionLaunchFloorPanels.generated.h"

class UInstancedStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API AOrionLaunchFloorPanels : public AActor
{
    GENERATED_BODY()

public:
    AOrionLaunchFloorPanels();

private:
    UPROPERTY(VisibleAnywhere, Category = "Launch Deck")
    TObjectPtr<UInstancedStaticMeshComponent> Panels;
};
