#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PinballMachineActor.generated.h"

class SWidget;
class APlayerController;
class UGameViewportClient;

UCLASS()
class STARSHATTERWARS_API APinballMachineActor : public AActor
{
    GENERATED_BODY()

public:
    APinballMachineActor();
    bool Open(APlayerController* Player);
    void Close();
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class SOrionPinballPlayfield;
    friend class FOrionPinballTest;
    void Step(double Dt);
    void Launch();
    void ResetBall();
    void StartGame();
    void HitTarget(int32 Index);
    FVector2D FlipperTip(int32 Side) const;

    TSharedPtr<SWidget> Screen;
    TWeakObjectPtr<APlayerController> Controller;
    TWeakObjectPtr<UGameViewportClient> Viewport;
    bool bPreviousCursor = false;
    bool bInPlay = false;
    bool bCharging = false;
    bool bEnteredField = false;
    bool bFlipper[2] = {};
    double FlipperTravel[2] = {};
    bool bTargetHit[3] = {};
    double Charge = 0;
    double Accumulator = 0;
    FVector2D Ball;
    FVector2D Velocity;
    int32 Balls = 3;
    int32 Score = 0;
    int32 BestScore = 0;
    int32 Sorties = 0;
};
