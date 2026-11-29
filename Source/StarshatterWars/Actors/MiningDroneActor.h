#pragma once
#include "GameFramework/Actor.h"
#include "MiningDroneActor.generated.h"
UCLASS()
class STARSHATTERWARS_API AMiningDroneActor : public AActor
{
    GENERATED_BODY()
public:
    AMiningDroneActor();
    void UpdateVisual(FVector Position,FVector Heading,bool Mining,FVector BeamEnd,double UnitsPerMeter,
        FName Mineral,FName Crystal);
    void Tick(float DeltaSeconds) override;
private:
    void EndPlay(const EEndPlayReason::Type Reason) override;
    UPROPERTY() TObjectPtr<class AMiningBeamActor> ActiveBeam;
    UPROPERTY() TObjectPtr<class UStaticMeshComponent> Body;
    UPROPERTY() TObjectPtr<class UStaticMeshComponent> Arms;
    FVector Destination=FVector::ZeroVector;
    FVector BeamTarget=FVector::ZeroVector;
    FName BeamMineral;
    FName BeamCrystal;
    double PresentationUnitsPerMeter=1.0;
    bool bFirstPosition=true;
    bool bMining=false;
};
