#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "AfterglowDance.generated.h"

UCLASS(Transient)
class UAfterglowDance : public UAnimInstance
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="Afterglow")
    static void EquipMicrophone(USkeletalMeshComponent* Performer);
    UFUNCTION(BlueprintPure, Category="Afterglow")
    static FVector StagePosition(float Seconds, int32 Singer);
    float SongTime = 0.f;
    int32 SingerIndex = 0;
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    virtual void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;
#if WITH_EDITOR
    UFUNCTION(BlueprintCallable, Category="Afterglow")
    static void SampleConcertPose(USkeletalMeshComponent* Mesh, float Seconds, int32 Singer);
#endif
};
