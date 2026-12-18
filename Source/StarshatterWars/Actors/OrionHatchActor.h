#pragma once

#include "PersonnelSlidingDoor.h"
#include "OrionCorridorSectionActor.h"
#include "OrionHatchActor.generated.h"

class UTextRenderComponent;

UENUM(BlueprintType)
enum class EOrionHatchType : uint8
{
    Single,
    Double,
    Bulkhead
};

UCLASS(Blueprintable)
class STARSHATTERWARS_API AOrionHatchActor : public APersonnelSlidingDoor
{
    GENERATED_BODY()

public:
    AOrionHatchActor();
    static AOrionHatchActor* InstallAtOpening(AActor& Owner, const FTransform& CenterMount,
        const FVector& ShipLocalCenter, EOrionHatchType Type, double ClearWidth, double ClearHeight,
        bool bNormallyOpen);
    virtual void OnConstruction(const FTransform& Transform) override;

    UFUNCTION(BlueprintCallable, Category = "Orion|Hatch")
    void SetPositionCode(const FText& Code);
    void SetRoomLabel(const FText& Label);
    static void FitInsert(UTextRenderComponent& Text, EOrionHatchType Type, double Side, const FText& Label);

    UFUNCTION(BlueprintCallable, Category = "Orion|Hatch")
    void SetHatchAlert(EOrionCorridorAlert Alert);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Hatch")
    EOrionHatchType HatchType = EOrionHatchType::Single;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Hatch")
    FText PositionCode;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Orion|Hatch",
        meta = (ClampMin = "0", ClampMax = "14", ToolTip = "Zero takes the deck from the position code."))
    int32 DeckNumber = 0;

private:
    virtual void BeginPlay() override;
    void ApplyHatch();
    FText RoomLabel;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Hatch")
    TObjectPtr<UStaticMeshComponent> HatchFrame;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Hatch")
    TObjectPtr<UStaticMeshComponent> HullCollar;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Hatch")
    TObjectPtr<UStaticMeshComponent> PositionSignBoxes;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Hatch")
    TObjectPtr<UTextRenderComponent> FrontCode;

    UPROPERTY(VisibleAnywhere, Category = "Orion|Hatch")
    TObjectPtr<UTextRenderComponent> RearCode;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> Frames;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> RightLeaves;

    UPROPERTY()
    TArray<TObjectPtr<UStaticMesh>> LeftLeaves;
};
