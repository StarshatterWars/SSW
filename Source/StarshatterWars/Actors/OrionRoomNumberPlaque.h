#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionRoomNumberPlaque.generated.h"

class UMaterialInterface;
class UStaticMeshComponent;
class UTextRenderComponent;

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionRoomNumberPlaque : public AActor
{
    GENERATED_BODY()

public:
    AOrionRoomNumberPlaque();

    static FVector GetPlaqueScale() { return FVector(2.8, .09, .315); }
    static constexpr float PlaqueTextSize = 17.f;
    void OnConstruction(const FTransform& Transform) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Room Number")
    FText RoomNumber;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Room Number")
    FColor LetterColor = FColor(230, 238, 245);

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Room Number")
    TObjectPtr<UMaterialInterface> PanelMaterial;

private:
    UPROPERTY(VisibleAnywhere, Category = "Room Number")
    TObjectPtr<UStaticMeshComponent> PlaqueMesh;

    UPROPERTY(VisibleAnywhere, Category = "Room Number")
    TObjectPtr<UTextRenderComponent> NumberText;
};
