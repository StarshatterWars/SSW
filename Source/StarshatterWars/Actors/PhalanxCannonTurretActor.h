#pragma once
#include "TurretActor.h"
#include "PhalanxCannonTurretActor.generated.h"
UCLASS(Blueprintable)
class STARSHATTERWARS_API APhalanxCannonTurretActor : public ATurretActor
{
    GENERATED_BODY()
public:
    APhalanxCannonTurretActor();
    virtual void OnConstruction(const FTransform& Transform) override;
    static void NotifyRelease(const Ship& OwnerShip, const Weapon& Mount, int32 Index);
    void UpdateSlides();
    static double Stroke(double Age);
private:
    UPROPERTY() TObjectPtr<UStaticMesh> Housing;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> Slides[2];
    double Release[2] = {-1.,-1.};
    FVector Rest[2];
    bool Moving = false;
};
