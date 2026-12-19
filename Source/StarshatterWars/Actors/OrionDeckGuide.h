#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionDeckGuide.generated.h"

class SOrionDirectory;
class UOrionLaunchBayComponent;
class UInstancedStaticMeshComponent;

UCLASS()
class STARSHATTERWARS_API UOrionDeckGuide final : public UActorComponent
{
    GENERATED_BODY()
public:
    void Toggle();
    void Cancel();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    friend class SOrionDirectory;
    friend class FOrionGuideTest;
    struct FStop { FString Label; FVector2D Point; int32 Deck; bool bGuide = true; };
    struct FSection
    {
        FString Name;
        FVector2D Min, Max;
        TArray<int32> Members;
    };
    struct FPlan
    {
        TArray<FStop> Rooms;
        TArray<TArray<FVector2D>> Hull, Corridors;
        TArray<FBox2D> Bounds, Sealed;
        TArray<FVector2D> Catwalk;
        TArray<FSection> Sections;
    };
    TArray<FPlan> Plans;
    TArray<FStop> Access;
    TOptional<FStop> Goal;
    TWeakObjectPtr<UOrionLaunchBayComponent> Bay;
    TWeakObjectPtr<class APlayerController> Player;
    TSharedPtr<SOrionDirectory> Map;
    FString LastInstruction;
    FTimerHandle Timer;
    bool bOldCursor = false;
    UPROPERTY(Transient)
    TObjectPtr<UInstancedStaticMeshComponent> Arrows;
    FVector LastLocation = FVector::ZeroVector;
    bool ReadPlans();
    FVector LocalFeet() const;
    int32 DeckAt(const FVector& P) const;
    FStop NextStop(int32 Deck, FVector2D Position) const;
    void Start(const FStop& Stop);
    void Update();
    void CloseMap();
};
