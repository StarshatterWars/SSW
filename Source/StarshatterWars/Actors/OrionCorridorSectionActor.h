#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionCorridorSectionActor.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInterface;

UENUM(BlueprintType)
enum class EOrionCorridorAlert : uint8
{
    Normal,
    Yellow,
    Red
};

USTRUCT(BlueprintType)
struct FOrionCorridorSection
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    FName SectionId;

    UPROPERTY(EditAnywhere, Category = "Corridor")
    FTransform Transform;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor", meta = (ClampMin = "100"))
    float Length = 500.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor", meta = (ClampMin = "110"))
    float Width = 300.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor", meta = (ClampMin = "230"))
    float Height = 325.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    bool bUseExistingStructure = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    TObjectPtr<UMaterialInterface> StructureMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    TObjectPtr<UMaterialInterface> CeilingMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    TObjectPtr<UMaterialInterface> NormalGuide;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    TObjectPtr<UMaterialInterface> YellowGuide;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    TObjectPtr<UMaterialInterface> RedGuide;
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionCorridorSectionActor : public AActor
{
    GENERATED_BODY()

public:
    AOrionCorridorSectionActor();
    void OnConstruction(const FTransform& Transform) override;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Corridor")
    FOrionCorridorSection Section;

    UFUNCTION(BlueprintCallable, Category = "Orion|Corridor")
    void SetDeckGuideAlert(EOrionCorridorAlert Alert);

    UFUNCTION(BlueprintCallable, CallInEditor, Category = "Orion|Corridor")
    void RebuildSection();

private:
    UPROPERTY(VisibleAnywhere, Category = "Corridor")
    TObjectPtr<UInstancedStaticMeshComponent> DeckAndWalls;

    UPROPERTY(VisibleAnywhere, Category = "Corridor")
    TObjectPtr<UInstancedStaticMeshComponent> Ceiling;

    UPROPERTY(VisibleAnywhere, Category = "Corridor")
    TObjectPtr<UInstancedStaticMeshComponent> DeckGuides;
};
