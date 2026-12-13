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
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
    friend class SOrionPinballPlayfield;
    friend class FOrionPinballTest;
    bool SelectTable(APlayerController& Player);
    void MountPlayfield(const FTransform& Transform);
    void ToggleZoom();
    void Step(double Dt);

    UPROPERTY(Transient)
    TObjectPtr<class UWidgetComponent> TableScreen;
    TWeakObjectPtr<AActor> PreviousView;
    bool bZoomed = false;
    void Launch();
    void Nudge(FVector2D Impulse);
    double NudgeHeat = 0.;
    bool bTilted = false;
    bool bPaused = false;
    void ResetBall();
    void StartGame();
    void HitTarget(int32 Index);
    void Drain();
    FString BallStatus() const;
    double SaveSeconds=0.;
    double SkillSeconds=0.;
    int32 Bonus=0;
    int32 Multiplier=1;
    int32 LastBonus=0;
    bool bSaved=false;
    bool bExtraBall=false;
    int32 CleanSorties=0;
    double AceSeconds=0.;
    bool bAce=false;
    FVector2D FlipperTip(int32 Side) const;

    UPROPERTY()
    TSoftObjectPtr<class UTexture2D> BoardTexture;

    UPROPERTY(Transient)
    TObjectPtr<class UTexture2D> ActiveBoard;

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
