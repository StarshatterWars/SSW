#pragma once
#include "CarrierActor.h"
#include "MentorCarrierActor.generated.h"

/** Straight-through training carrier with two side turnouts and powered transfer shutters. */
UCLASS()
class STARSHATTERWARS_API AMentorCarrierActor : public ACarrierActor
{
    GENERATED_BODY()
public:
    AMentorCarrierActor();
    virtual void Tick(float DeltaTime) override;
protected:
    void FitDoors(bool bWide);
private:
    UPROPERTY()
    TArray<TObjectPtr<UStaticMeshComponent>> Leaves;
    FVector Closed[6]{};
    FVector Slide[6]{};
    float Open[6]{};
    float Hold[6]{};
};

UCLASS()
class STARSHATTERWARS_API AVarkeshCarrierActor : public AMentorCarrierActor
{
    GENERATED_BODY()
public:
    AVarkeshCarrierActor();
};
