#include "OrionPilotRetargetAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "Actors/OrionPilotWardrobeComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "SSWCharacterActor.h"
#include "StarshatterWarsCharacter.h"
#include "Hyper/OrionMoverComponent.h"
#include "TwoBoneIK.h"
#include "AnimNodes/AnimNode_RetargetPoseFromMesh.h"

namespace
{
    struct FOrionStrideLeg
    {
        FBoneReference Thigh;
        FBoneReference Calf;
        FBoneReference Foot;

        void CacheBones(const FBoneContainer& Bones)
        {
            Thigh.Initialize(Bones);
            Calf.Initialize(Bones);
            Foot.Initialize(Bones);
        }

        void Warp(FCSPose<FCompactPose>& Pose, const FBoneContainer& Bones,
                  const FVector& Direction, double StrideScale, double HipShift) const
        {
            if (!Thigh.IsValidToEvaluate(Bones) || !Calf.IsValidToEvaluate(Bones) ||
                !Foot.IsValidToEvaluate(Bones))
                return;

            const FCompactPoseBoneIndex HipIndex = Thigh.GetCompactPoseIndex(Bones);
            const FCompactPoseBoneIndex KneeIndex = Calf.GetCompactPoseIndex(Bones);
            const FCompactPoseBoneIndex AnkleIndex = Foot.GetCompactPoseIndex(Bones);
            FTransform Hip = Pose.GetComponentSpaceTransform(HipIndex);
            FTransform Knee = Pose.GetComponentSpaceTransform(KneeIndex);
            FTransform Ankle = Pose.GetComponentSpaceTransform(AnkleIndex);
            const double Span = FVector::DotProduct(Ankle.GetLocation() - Hip.GetLocation(), Direction);
            const double Shift = FMath::Clamp(Span * (StrideScale - 1.0), -10.0, 10.0);
            const FVector Goal = Ankle.GetLocation() + Shift * Direction - FVector::UpVector * HipShift;
            const FQuat FootRotation = Ankle.GetRotation();
            AnimationCore::SolveTwoBoneIK(Hip, Knee, Ankle, Knee.GetLocation(), Goal, false, 1.0, 1.0);
            Ankle.SetRotation(FootRotation);

            const FBoneTransform Solution[] = {
                FBoneTransform(HipIndex, Hip), FBoneTransform(KneeIndex, Knee), FBoneTransform(AnkleIndex, Ankle)
            };
            Pose.LocalBlendCSBoneTransforms(Solution, 1.f);
        }
    };

    struct FOrionPilotAnimProxy : FAnimInstanceProxy
    {
        explicit FOrionPilotAnimProxy(UAnimInstance* Instance)
            : FAnimInstanceProxy(Instance)
        {
            Retarget.RetargetFrom = ERetargetSourceMode::CustomSkeletalMeshComponent;
        }

        void Initialize(UAnimInstance* Instance) override
        {
            FAnimInstanceProxy::Initialize(Instance);
            const FAnimationInitializeContext Context(this);
            Retarget.Initialize_AnyThread(Context);
        }

        void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override
        {
            FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
            Retarget.PreUpdate(Instance);
            const auto* PilotAnim = CastChecked<UOrionPilotRetargetAnimInstance>(Instance);
            const UWorld* World = Instance->GetWorld();
            ReachClip = PilotAnim->GetPanelReachClip();
            bReachBothArms = PilotAnim->UsesBothReachArms();
            ReachTime = World ? World->GetTimeSeconds() - PilotAnim->GetPanelReachStart() : 0.0;
            const bool bReachActive = ReachClip && ReachTime >= 0.0 && ReachTime < ReachClip->GetPlayLength();
            if (!bReachActive)
                ReachClip = nullptr;

            const USkeletalMeshComponent* Source = Retarget.SourceMeshComponent.Get();
            const auto* Walker = Source ? Cast<ASSWCharacterActor>(Source->GetOwner()) : nullptr;
            const auto* Movement = Walker ? Walker->GetCharacterMovement() : nullptr;
            const auto* LocalPilot = Cast<AStarshatterWarsCharacter>(Walker);
            Lean = LocalPilot && GetSkelMeshComponent() ? LocalPilot->GetOrionLean() : 0.f;
            if (!FMath::IsNearlyZero(Lean))
                LeanAxis = GetSkelMeshComponent()->GetComponentTransform().InverseTransformVectorNoScale(LocalPilot->GetActorForwardVector());
            const auto* Wardrobe = Walker ? Walker->FindComponentByClass<UOrionPilotWardrobeComponent>() : nullptr;
            const bool bAllowLayer = Walker && Walker->GetActivePoseAction().IsNone();
            const bool bWristWhileSeated = Walker && bReachBothArms && Walker->GetActivePoseAction() == TEXT("Sit");
            if (!bAllowLayer && !bWristWhileSeated)
                ReachClip = nullptr;
            ReachTarget.Reset();
            if (ReachClip && PilotAnim->GetPanelReachPoint().IsSet())
                if (const auto* Body = GetSkelMeshComponent())
                    ReachTarget = Body->GetComponentTransform().InverseTransformPosition(
                        PilotAnim->GetPanelReachPoint().GetValue());
            const bool bCarrying = bAllowLayer && !(ReachClip && bReachBothArms) && Wardrobe &&
                Wardrobe->GetHelmetState() == EOrionPilotHelmetState::Carried;
            CarryWeight = FMath::FInterpConstantTo(CarryWeight, bCarrying ? 1.f : 0.f, DeltaSeconds, 5.f);
            if (bCarrying && GetSkelMeshComponent())
            {
                const FTransform& Body = GetSkelMeshComponent()->GetComponentTransform();
                CarryForward = Body.InverseTransformVectorNoScale(Walker->GetActorForwardVector());
                CarryRight = Body.InverseTransformVectorNoScale(Walker->GetActorRightVector());
                CarryUp = Body.InverseTransformVectorNoScale(Walker->GetActorUpVector());
            }
            if (!Movement || !Walker->GetActivePoseAction().IsNone() ||
                !Movement->IsMovingOnGround() || DeltaSeconds <= UE_SMALL_NUMBER)
            {
                WalkFilterAlpha = 0.;
                DeckMotion.bReady = false;
                StrideScale = 1.0;
                AnimationSpeed = 0.0;
                return;
            }

            const FVector Location = Walker->GetActorLocation();
            const FVector Velocity = Walker->GetVelocity();
            const double Speed = Velocity.Size2D();
            const auto* Mover = Walker->FindComponentByClass<UOrionMoverComponent>();
            WalkFilterAlpha = Speed > 45. && Speed < 220. && !(Mover ? Mover->IsCrouching() : Movement->IsCrouching()) &&
                Movement->GetMaxSpeed() <= 200.f ? 1. - FMath::Exp(-5. * DeltaSeconds) : 0.;
            const auto* Pilot = Cast<AStarshatterWarsCharacter>(Walker);
            const double MeasuredDistance = DeckMotion.Sample(*Walker,
                Pilot ? Location - Pilot->GetOrionBeltOffset() : Location, DeltaSeconds);
            const double NominalDistance = Speed * DeltaSeconds;
            // Limit correction on teleports and moving bases. A filtered gait speed lets
            // the leg reach catch up to measured movement during starts and stops.
            AnimationSpeed = FMath::FInterpTo(AnimationSpeed, Speed, DeltaSeconds, 10.f);
            StrideScale = 1.0;
            if (Speed > 35.0 && AnimationSpeed > 35.0 &&
                MeasuredDistance <= (NominalDistance + 2.0) * 1.6)
            {
                const double GaitDistance = AnimationSpeed * DeltaSeconds;
                StrideScale = FMath::Clamp(MeasuredDistance / GaitDistance, .78, 1.22);
                if (const USkeletalMeshComponent* Target = GetSkelMeshComponent())
                    StrideDirection = Target->GetComponentTransform()
                        .InverseTransformVectorNoScale(Velocity.GetSafeNormal2D()).GetSafeNormal();
            }
        }

        void CacheBones() override
        {
            FAnimInstanceProxy::CacheBones();
            const FAnimationCacheBonesContext Context(this);
            Retarget.CacheBones_AnyThread(Context);
            const FBoneContainer& Bones = GetRequiredBones();
            Spine.Initialize(Bones);
            for (auto& Leg : Legs)
                Leg.CacheBones(Bones);
            for (FBoneReference& Bone : CarryBones)
                Bone.Initialize(Bones);

            const auto CacheArm = [&Bones](FBoneReference& Clavicle, TArray<FCompactPoseBoneIndex>& Arm)
            {
                Arm.Reset();
                Clavicle.Initialize(Bones);
                if (!Clavicle.IsValidToEvaluate(Bones))
                    return;

                const FCompactPoseBoneIndex Root = Clavicle.GetCompactPoseIndex(Bones);
                for (int32 Bone = 0; Bone < Bones.GetCompactPoseNumBones(); ++Bone)
                {
                    const FCompactPoseBoneIndex Index(Bone);
                    for (auto Parent = Index; Parent.GetInt() != INDEX_NONE; Parent = Bones.GetParentBoneIndex(Parent))
                    {
                        if (Parent == Root)
                        {
                            Arm.Add(Index);
                            break;
                        }
                    }
                }
            };
            CacheArm(RightClavicle, ReachBones);
            CacheArm(LeftClavicle, LeftReachBones);
            for (FBoneReference& Bone : ContactBones)
                Bone.Initialize(Bones);
        }

        void UpdateAnimationNode(const FAnimationUpdateContext& Context) override
        {
            Retarget.Update_AnyThread(Context);
        }

        bool Evaluate(FPoseContext& Output) override
        {
            Retarget.Evaluate_AnyThread(Output);
            if (ReachClip && !ReachBones.IsEmpty())
            {
                FPoseContext Press(Output);
                FAnimationPoseData PressData(Press);
                const double Length = ReachClip->GetPlayLength();
                ReachClip->GetAnimationPose(PressData, FAnimExtractContext(ReachTime));
                const double BlendIn = bReachBothArms ? FMath::Min(.10, Length * .3) : .12;
                const double BlendOut = bReachBothArms ? FMath::Min(.13, Length * .35) : .20;
                const float Weight = static_cast<float>(FMath::Min(
                    FMath::SmoothStep(0.0, BlendIn, ReachTime),
                    1.0 - FMath::SmoothStep(FMath::Max(BlendIn, Length - BlendOut), Length, ReachTime)));
                const auto BlendArm = [&Output, &Press, Weight](const TArray<FCompactPoseBoneIndex>& Arm)
                {
                    for (const auto Bone : Arm)
                    {
                        FTransform& Base = Output.Pose[Bone];
                        Base.SetRotation(FQuat::Slerp(Base.GetRotation(), Press.Pose[Bone].GetRotation(), Weight));
                    }
                };
                BlendArm(ReachBones);
                if (bReachBothArms)
                    BlendArm(LeftReachBones);
            }

            if (WalkFilterAlpha <= 0.)
                WalkHeight.Reset();
            if (!FMath::IsNearlyZero(Lean) || WalkFilterAlpha > 0. || FMath::Abs(StrideScale - 1.0) > .015 || CarryWeight > UE_SMALL_NUMBER || ReachTarget.IsSet())
            {
                FCSPose<FCompactPose> ComponentPose;
                ComponentPose.InitPose(Output.Pose);
                const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
                double HipShift = 0.;
                // Damp the two vertical peaks of each walk cycle. Keep the ankle
                // targets at their authored height when solving the knees.
                if (WalkFilterAlpha > 0. && CarryBones[3].IsValidToEvaluate(Bones))
                {
                    const auto Index = CarryBones[3].GetCompactPoseIndex(Bones);
                    FTransform Pelvis = ComponentPose.GetComponentSpaceTransform(Index);
                    const double Z = Pelvis.GetLocation().Z;
                    WalkHeight = FMath::Lerp(WalkHeight.Get(Z), Z, WalkFilterAlpha);
                    HipShift = FMath::Clamp(WalkHeight.GetValue() - Z, -2.5, 2.5);
                    Pelvis.AddToTranslation(FVector::UpVector * HipShift);
                    const FBoneTransform Adjusted[] = {FBoneTransform(Index, Pelvis)};
                    ComponentPose.LocalBlendCSBoneTransforms(Adjusted, 1.f);
                }
                if (FMath::Abs(StrideScale - 1.0) > .015 || FMath::Abs(HipShift) > UE_SMALL_NUMBER)
                    for (const auto& Leg : Legs)
                        Leg.Warp(ComponentPose, Bones, StrideDirection, StrideScale, HipShift);
                if (!FMath::IsNearlyZero(Lean) && Spine.IsValidToEvaluate(Bones))
                {
                    const auto Index = Spine.GetCompactPoseIndex(Bones);
                    FTransform Upper = ComponentPose.GetComponentSpaceTransform(Index);
                    Upper.SetRotation(FQuat(LeanAxis, FMath::DegreesToRadians(-13.f * Lean)) * Upper.GetRotation());
                    const FBoneTransform Adjusted[] = {FBoneTransform(Index, Upper)};
                    ComponentPose.LocalBlendCSBoneTransforms(Adjusted, 1.f);
                }
                ApplyHelmetCarry(ComponentPose, Output.Pose.GetBoneContainer());
                ApplyPanelContact(ComponentPose, Output.Pose.GetBoneContainer());
                FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(ComponentPose, Output.Pose);
            }
            return true;
        }

        void ApplyPanelContact(FCSPose<FCompactPose>& Pose, const FBoneContainer& Bones) const
        {
            if (!ReachClip || !ReachTarget.IsSet())
                return;
            for (const FBoneReference& Bone : ContactBones)
                if (!Bone.IsValidToEvaluate(Bones))
                    return;

            const auto ShoulderIndex = ContactBones[0].GetCompactPoseIndex(Bones);
            const auto ElbowIndex = ContactBones[1].GetCompactPoseIndex(Bones);
            const auto HandIndex = ContactBones[2].GetCompactPoseIndex(Bones);
            const auto FingerIndex = ContactBones[3].GetCompactPoseIndex(Bones);
            FTransform Shoulder = Pose.GetComponentSpaceTransform(ShoulderIndex);
            FTransform Elbow = Pose.GetComponentSpaceTransform(ElbowIndex);
            FTransform Hand = Pose.GetComponentSpaceTransform(HandIndex);
            const FVector Finger = Pose.GetComponentSpaceTransform(FingerIndex).GetLocation();
            const FVector Goal = ReachTarget.GetValue() + Hand.GetLocation() - Finger;
            const FQuat WristRotation = Hand.GetRotation();
            const FVector Pole = Elbow.GetLocation();
            AnimationCore::SolveTwoBoneIK(Shoulder, Elbow, Hand, Pole, Goal, false, 1.0, 1.0);
            Hand.SetRotation(WristRotation);
            const FBoneTransform Arm[] = {
                {ShoulderIndex, Shoulder}, {ElbowIndex, Elbow}, {HandIndex, Hand}
            };
            const double End = ReachClip->GetPlayLength();
            const float Weight = static_cast<float>(FMath::Min(
                FMath::SmoothStep(.06, .26, ReachTime), 1.0 - FMath::SmoothStep(End - .20, End, ReachTime)));
            Pose.LocalBlendCSBoneTransforms(Arm, Weight);
        }

        void ApplyHelmetCarry(FCSPose<FCompactPose>& Pose, const FBoneContainer& Bones) const
        {
            if (CarryWeight <= UE_SMALL_NUMBER)
                return;
            for (const FBoneReference& Bone : CarryBones)
                if (!Bone.IsValidToEvaluate(Bones))
                    return;

            const auto ShoulderIndex = CarryBones[0].GetCompactPoseIndex(Bones);
            const auto ElbowIndex = CarryBones[1].GetCompactPoseIndex(Bones);
            const auto HandIndex = CarryBones[2].GetCompactPoseIndex(Bones);
            const auto PelvisIndex = CarryBones[3].GetCompactPoseIndex(Bones);
            FTransform Shoulder = Pose.GetComponentSpaceTransform(ShoulderIndex);
            FTransform Elbow = Pose.GetComponentSpaceTransform(ElbowIndex);
            FTransform Hand = Pose.GetComponentSpaceTransform(HandIndex);
            const FVector Pelvis = Pose.GetComponentSpaceTransform(PelvisIndex).GetLocation();
            const FVector Goal = Pelvis + 22.0 * CarryForward - 24.0 * CarryRight + 12.0 * CarryUp;
            const FVector Pole = Shoulder.GetLocation() - 32.0 * CarryRight - 23.0 * CarryUp;
            AnimationCore::SolveTwoBoneIK(Shoulder, Elbow, Hand, Pole, Goal, false, 1.0, 1.0);
            const FBoneTransform Arm[] = {
                {ShoulderIndex, Shoulder}, {ElbowIndex, Elbow}, {HandIndex, Hand}
            };
            Pose.LocalBlendCSBoneTransforms(Arm, CarryWeight);
        }

        TOptional<FVector> ReachTarget;
        FBoneReference ContactBones[4] = {
            FBoneReference(TEXT("upperarm_r")), FBoneReference(TEXT("lowerarm_r")),
            FBoneReference(TEXT("hand_r")), FBoneReference(TEXT("index_03_r"))
        };
        const UAnimSequence* ReachClip = nullptr;
        double ReachTime = 0.0;
        bool bReachBothArms = false;
        FBoneReference LeftClavicle{TEXT("clavicle_l")};
        TArray<FCompactPoseBoneIndex> LeftReachBones;
        FBoneReference RightClavicle{TEXT("clavicle_r")};
        TArray<FCompactPoseBoneIndex> ReachBones;
        FBoneReference CarryBones[4] = {
            FBoneReference(TEXT("upperarm_l")), FBoneReference(TEXT("lowerarm_l")),
            FBoneReference(TEXT("hand_l")), FBoneReference(TEXT("pelvis"))
        };
        FVector CarryForward = FVector::ForwardVector;
        FVector CarryRight = FVector::RightVector;
        FVector CarryUp = FVector::UpVector;
        float CarryWeight = 0.f;
        FAnimNode_RetargetPoseFromMesh Retarget;
        FOrionStrideLeg Legs[2] = {
            { FBoneReference(TEXT("thigh_l")), FBoneReference(TEXT("calf_l")), FBoneReference(TEXT("foot_l")) },
            { FBoneReference(TEXT("thigh_r")), FBoneReference(TEXT("calf_r")), FBoneReference(TEXT("foot_r")) }
        };
        float Lean = 0.f;
        FVector LeanAxis = FVector::ForwardVector;
        FBoneReference Spine = FBoneReference(TEXT("spine_02"));
        FOrionDeckMotion DeckMotion;
        FVector StrideDirection = FVector::ForwardVector;
        double AnimationSpeed = 0.0;
        TOptional<double> WalkHeight;
        double WalkFilterAlpha = 0.;
        double StrideScale = 1.0;
    };
}

void UOrionPilotRetargetAnimInstance::SetRetargetSource(USkeletalMeshComponent* Source, UIKRetargeter* Retargeter)
{
    RetargetAsset = Retargeter;
    auto& Proxy = GetProxyOnGameThread<FOrionPilotAnimProxy>();
    Proxy.Retarget.SourceMeshComponent = Source;
    Proxy.Retarget.IKRetargeterAsset = RetargetAsset;
}

bool UOrionPilotRetargetAnimInstance::StartPanelReach(UAnimSequence* Animation, TOptional<FVector> Point, bool bUseBothArms)
{
    const USkeletalMesh* Body = GetSkelMeshComponent() ? GetSkelMeshComponent()->GetSkeletalMeshAsset() : nullptr;
    if (!Animation || !Body || !GetWorld() || Animation->GetSkeleton() != Body->GetSkeleton())
        return false;

    PanelReachClip = Animation;
    bPanelReachBothArms = bUseBothArms;
    PanelReachPoint = Point;
    PanelReachStart = GetWorld()->GetTimeSeconds();
    return true;
}

FAnimInstanceProxy* UOrionPilotRetargetAnimInstance::CreateAnimInstanceProxy()
{
    return new FOrionPilotAnimProxy(this);
}

void UOrionPilotRetargetAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy)
{
    delete Proxy;
}
