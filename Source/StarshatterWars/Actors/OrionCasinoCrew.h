#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OrionCasinoCrew.generated.h"

UCLASS()
class UOrionCasinoCrew : public UActorComponent
{
    GENERATED_BODY()
    struct FSeat
    {
        TWeakObjectPtr<AActor> Guest;
        TWeakObjectPtr<class USkeletalMeshComponent> Driver;
        double Next = 0;
        int32 Step = 0;
    };
    FSeat Seats[3];
    FTimerHandle Timer;
public:
    double BankSide=1;
private:
    void UpdateSeats();
    void ClearSeats();
    void Seat(int32 Index, double Side);
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
};
