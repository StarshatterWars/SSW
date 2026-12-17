#pragma once
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "AfterglowStage.generated.h"

class UMaterialInstanceDynamic;
class USpotLightComponent;
class UAudioComponent;
class USkeletalMeshComponent;
class USoundWave;
struct FStreamableHandle;

UCLASS()
class UAfterglowStage : public UActorComponent
{
    GENERATED_BODY()
public:
    void SetStage(const FVector& Top);
    void EndPlay(const EEndPlayReason::Type Reason) override;
    static TArray<FSoftObjectPath> PerformanceAssets();
    static int32 CueCount();
private:
    FVector StageTop = FVector::ZeroVector;
    FTimerHandle Proximity;
    TSharedPtr<FStreamableHandle> Pending;
    TSharedPtr<FStreamableHandle> WarmPerformance;
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Song;
    UPROPERTY(Transient) TArray<TObjectPtr<USkeletalMeshComponent>> CastMembers;
    UPROPERTY(Transient) TArray<TObjectPtr<USpotLightComponent>> StageLights;
    UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> Bands;
    void BuildBackdrop();
    void SetBandColors(float Time, float Beat, float Chorus);
    float LastFrame = -1.f;
    bool bPlayed = false;
    void CheckAudience();
    void Perform();
    void Leave();
    void OnAudio(const UAudioComponent*, const USoundWave*, float Percent);
};
