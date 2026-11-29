#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionIslandElevator.generated.h"

class ACharacter;
class UBoxComponent;
class UStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API AOrionIslandElevator : public AActor
{
    GENERATED_BODY()

public:
    AOrionIslandElevator();
    void Tick(float DeltaSeconds) override;

protected:
    void BeginPlay() override;

private:
    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UStaticMeshComponent> Platform;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UStaticMeshComponent> UpperGate;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UStaticMeshComponent> LowerGate;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UStaticMeshComponent> CabinDoorPort;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UStaticMeshComponent> CabinDoorStarboard;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UBoxComponent> Boarding;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UBoxComponent> LowerCall;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UBoxComponent> UpperCall;

    UPROPERTY(EditAnywhere, Category = "Elevator", meta = (ClampMin = "1.0"))
    float TravelCentimeters = 460.0f;

    UPROPERTY(EditAnywhere, Category = "Elevator", meta = (ClampMin = "1.0"))
    float SpeedCentimeters = 140.0f;

    UFUNCTION()
    void OnPawnEntered(UPrimitiveComponent* Zone, AActor* Other, UPrimitiveComponent* OtherComponent,
                       int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);

    void StartBoardedRide();
    void MoveTo(bool bUpper);
    void UpdateLandingGates();
    void UpdateCabinDoors();

    TWeakObjectPtr<ACharacter> BoardingCharacter;
    FTimerHandle BoardingTimer;
    enum class EPhase { Idle, Closing, Traveling, Opening };
    EPhase Phase = EPhase::Idle;
    float DoorOpenFraction = 1.0f;
    bool bAtUpper = false;
    bool bTargetUpper = false;
};
