#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "OrionIslandElevator.generated.h"

class ACharacter;
class UBoxComponent;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTextRenderComponent;

USTRUCT()
struct FOrionLiftPart
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Elevator") TObjectPtr<UStaticMesh> Mesh;
    UPROPERTY(EditAnywhere, Category = "Elevator") TObjectPtr<UMaterialInterface> Material;
    UPROPERTY(EditAnywhere, Category = "Elevator") FTransform Transform;
    UPROPERTY(EditAnywhere, Category = "Elevator") bool bCollision = false;
};

USTRUCT(BlueprintType)
struct FOrionLiftStop
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Elevator") int32 Deck = 0;
    UPROPERTY(EditAnywhere, Category = "Elevator") float Height = 0.f;
};

USTRUCT()
struct FOrionLiftPlacement
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, Category = "Elevator") FTransform Transform;
    UPROPERTY(EditAnywhere, Category = "Elevator") float Travel = 0.f;
    UPROPERTY(EditAnywhere, Category = "Elevator") float Speed = 270.f;
    UPROPERTY(EditAnywhere, Category = "Elevator") TArray<FOrionLiftPart> Mechanism;
    UPROPERTY(EditAnywhere, Category = "Elevator") TArray<FOrionLiftPart> Cabin;
    UPROPERTY(EditAnywhere, Category = "Elevator") TArray<FOrionLiftStop> Stops;
    UPROPERTY(EditAnywhere, Category = "Elevator") FText CabinName;
};

UCLASS()
class STARSHATTERWARS_API AOrionIslandElevator : public AActor
{
    GENERATED_BODY()

public:
    AOrionIslandElevator();
    void Tick(float DeltaSeconds) override;
    void Configure(const FOrionLiftPlacement& Placement);
    virtual bool CallFromLanding(const ACharacter& Character, bool bExecute = true);

protected:
    void BeginPlay() override;
    virtual float GetDestinationHeight() const;
    virtual void UpdateLandingGates();
    virtual bool UsesAutomaticBoarding() const { return true; }
    bool IsIdle() const { return Phase == EPhase::Idle; }
    bool IsTraveling() const { return Phase == EPhase::Traveling; }
    void MoveTo(bool bUpper);
    void AddControlPanel(USceneComponent* Parent, const FVector& Center, const FVector2D& Size);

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

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UTextRenderComponent> LowerCallLabel;

    UPROPERTY(VisibleAnywhere, Category = "Elevator")
    TObjectPtr<UTextRenderComponent> UpperCallLabel;

    UPROPERTY(EditAnywhere, Category = "Elevator", meta = (ClampMin = "1.0"))
    float TravelCentimeters = 460.0f;

    UPROPERTY(EditAnywhere, Category = "Elevator", meta = (ClampMin = "1.0"))
    float SpeedCentimeters = 140.0f;

    UFUNCTION()
    void OnPawnEntered(UPrimitiveComponent* Zone, AActor* Other, UPrimitiveComponent* OtherComponent,
                       int32 BodyIndex, bool bFromSweep, const FHitResult& Hit);

    void StartBoardedRide();
    void UpdateCabinDoors();

private:
    TWeakObjectPtr<ACharacter> BoardingCharacter;
    FTimerHandle BoardingTimer;
    enum class EPhase { Idle, Closing, Traveling, Opening };
    EPhase Phase = EPhase::Idle;
    float DoorOpenFraction = 1.0f;
    bool bAtUpper = false;
    bool bTargetUpper = false;
};
