#pragma once

#include "Components/ActorComponent.h"
#include "OrionCrewPatrolComponent.generated.h"

class APawn;
class USceneComponent;

enum class EOrionCrewRoute : uint8
{
    Deck11,
    Deck12,
    EndStairs
};

UCLASS()
class UOrionCrewPatrolComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UOrionCrewPatrolComponent();
    static APawn* Spawn(USceneComponent& DeckFrame, UClass& CharacterClass, double Side, EOrionCrewRoute Duty);

private:
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* TickFunction) override;

    TWeakObjectPtr<USceneComponent> Frame;
    TArray<FVector> Route;
    bool bRehearsing = false;
    int32 Stop = 1;
    int32 Direction = 1;
    float Wait = 0.f;
    float DutySeconds = 3.f;
    int32 Post = 0;
    FName CurrentDuty;
};
