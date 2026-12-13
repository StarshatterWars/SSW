#pragma once

#include "Animation/AnimInstance.h"
#include "OrionPilotRetargetAnimInstance.generated.h"

class UIKRetargeter;
class UAnimSequence;
class USkeletalMeshComponent;

UCLASS(Transient)
class UOrionPilotRetargetAnimInstance : public UAnimInstance
{
    GENERATED_BODY()

public:
    void SetRetargetSource(USkeletalMeshComponent* Source, UIKRetargeter* Retargeter);
    bool StartPanelReach(UAnimSequence* Animation, TOptional<FVector> Point = {}, bool bUseBothArms = false);
    const TOptional<FVector>& GetPanelReachPoint() const { return PanelReachPoint; }
    const UAnimSequence* GetPanelReachClip() const { return PanelReachClip.Get(); }
    bool UsesBothReachArms() const { return bPanelReachBothArms; }
    double GetPanelReachStart() const { return PanelReachStart; }

protected:
    FAnimInstanceProxy* CreateAnimInstanceProxy() override;
    void DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy) override;

private:
    UPROPERTY(Transient)
    TObjectPtr<UIKRetargeter> RetargetAsset;

    UPROPERTY(Transient)
    TObjectPtr<UAnimSequence> PanelReachClip;

    double PanelReachStart = 0.0;
    bool bPanelReachBothArms = false;
    TOptional<FVector> PanelReachPoint;
};
