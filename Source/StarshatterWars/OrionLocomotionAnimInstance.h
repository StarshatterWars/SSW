#pragma once

#include "Animation/AnimInstance.h"
#include "OrionLocomotionAnimInstance.generated.h"

class UAnimSequence;
class UPoseSearchDatabase;
class UMoverTrajectoryPredictor;
class USkeletalMeshComponent;

UCLASS(Transient)
class UOrionLocomotionAnimInstance : public UAnimInstance
{
    GENERATED_BODY()

public:
    static bool Install(USkeletalMeshComponent& Mesh);

protected:
    void NativeInitializeAnimation() override;
    FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;

private:
    friend struct FOrionLocomotionProxy;
    UPROPERTY(Transient) TArray<TObjectPtr<UAnimSequence>> Clips;
    UPROPERTY(Transient) TObjectPtr<UAnimSequence> SidearmAimPose;
    UPROPERTY(Transient) TObjectPtr<UPoseSearchDatabase> LocomotionDatabase;
    UPROPERTY(Transient) TObjectPtr<UMoverTrajectoryPredictor> MoverTrajectoryPredictor;
};

