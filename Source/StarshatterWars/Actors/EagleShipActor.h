#pragma once

#include "CoreMinimal.h"
#include "FighterActor.h"
#include "EagleShipActor.generated.h"

// Structural/model defaults from Eagle.def. Simulation remains data-driven.
UCLASS(Blueprintable)
class STARSHATTERWARS_API AEagleShipActor : public AFighterActor
{
    GENERATED_BODY()
public:
    AEagleShipActor();
    UStaticMesh* RackModel(FName Name) const { return RackModels.FindRef(Name).Get(); }
    static double FitScale(const FVector& Size)
    {
        return Size.GetMin()>UE_SMALL_NUMBER ? FMath::Min3(1.,2.75/Size.X,.4625/FMath::Max(Size.Y,Size.Z)) : 1.;
    }
    void FitCarriedStore(USceneComponent& Rail,AActor& Store) const;
private:
    UPROPERTY() TMap<FName,TObjectPtr<UStaticMesh>> RackModels;
public:
    virtual void OnConstruction(const FTransform& Transform) override;
protected:
    void ApplyEagleDefaults();
    void ApplyEagleFixedPoints();
protected:
    virtual void ApplyAuthoredAttachmentDefaults() override;
};
