#include "OrionPilotRetargetAnimInstance.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimationPoseData.h"
#include "Animation/AnimSequence.h"
#include "Actors/OrionPilotWardrobeComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "BonePose.h"
#include "Components/SkeletalMeshComponent.h"
#include "SSWCharacterActor.h"
#include "StarshatterWarsCharacter.h"
#include "TwoBoneIK.h"
#include "Hyper/OrionMoverComponent.h"
#include "AnimNodes/AnimNode_RetargetPoseFromMesh.h"

namespace
{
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
            const auto* LocalPilot = Cast<AStarshatterWarsCharacter>(Walker);
            Lean = LocalPilot && GetSkelMeshComponent() ? LocalPilot->GetOrionLean() : 0.f;
            if (!FMath::IsNearlyZero(Lean))
                LeanAxis = GetSkelMeshComponent()->GetComponentTransform().InverseTransformVectorNoScale(LocalPilot->GetActorForwardVector());
            const auto* Wardrobe = Walker ? Walker->FindComponentByClass<UOrionPilotWardrobeComponent>() : nullptr;
            const bool bAllowLayer = Walker && Walker->GetActivePoseAction().IsNone();
            UpdateFootPlant(bAllowLayer ? LocalPilot : nullptr, DeltaSeconds);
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
        }

        void CacheBones() override
        {
            FAnimInstanceProxy::CacheBones();
            const FAnimationCacheBonesContext Context(this);
            Retarget.CacheBones_AnyThread(Context);
            const FBoneContainer& Bones = GetRequiredBones();
            Spine.Initialize(Bones);
            for (FBoneReference& Bone : SupportLeg)
                Bone.Initialize(Bones);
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

            if (PlantWeight > 0.f || !FMath::IsNearlyZero(Lean) || CarryWeight > UE_SMALL_NUMBER || ReachTarget.IsSet())
            {
                FCSPose<FCompactPose> ComponentPose;
                ComponentPose.InitPose(Output.Pose);
                const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
                if (!FMath::IsNearlyZero(Lean) && Spine.IsValidToEvaluate(Bones))
                {
                    const auto Index = Spine.GetCompactPoseIndex(Bones);
                    FTransform Upper = ComponentPose.GetComponentSpaceTransform(Index);
                    Upper.SetRotation(FQuat(LeanAxis, FMath::DegreesToRadians(-13.f * Lean)) * Upper.GetRotation());
                    const FBoneTransform Adjusted[] = {FBoneTransform(Index, Upper)};
                    ComponentPose.LocalBlendCSBoneTransforms(Adjusted, 1.f);
                }
                ApplyHelmetCarry(ComponentPose, Output.Pose.GetBoneContainer());
                ApplyFootPlant(ComponentPose, Bones);
                ApplyPanelContact(ComponentPose, Output.Pose.GetBoneContainer());
                FCSPose<FCompactPose>::ConvertComponentPosesToLocalPosesSafe(ComponentPose, Output.Pose);
            }
            return true;
        }

        // Hyper Walk_F uses left support on departure. Hold the last idle contact
        // through the capsule turn, then blend out before the foot swings.
        void UpdateFootPlant(const AStarshatterWarsCharacter* Pilot, float Dt)
        {
            PlantWeight = 0.f;
            const auto* Body = GetSkelMeshComponent();
            const auto* Mover = Pilot && Pilot->IsLocallyControlled() ?
                Pilot->FindComponentByClass<UOrionMoverComponent>() : nullptr;
            if (!Body || !Mover || !Mover->IsOnGround() || Mover->IsCrouching() ||
                Pilot->IsOrionProne() || Dt > .1f)
            {
                bAtRest = false;
                PlantTime = 1.f;
                return;
            }
            const FVector Velocity = Pilot->GetVelocity();
            const double Speed = Velocity.Size2D();
            if (Speed <= 1.)
            {
                Anchor = Body->GetSocketLocation(TEXT("foot_l"));
                bAtRest = true;
                PlantTime = 1.f;
                return;
            }
            if (bAtRest)
            {
                bAtRest = false;
                const FVector Forward = FRotator(0., Pilot->GetControlRotation().Yaw, 0.).Vector();
                // Straight starts already match the idle stance. Only constrain
                // the leg when the turn displaced its contact along the new path.
                const FVector Travel = Velocity.GetSafeNormal2D();
                const double Lead = FVector::DotProduct(Anchor - Pilot->GetActorLocation(), Travel);
                if (FVector::DotProduct(Travel, Forward) > .9 && Lead < 17. && Lead > -12.)
                    PlantTime = 0.f;
            }
            if (PlantTime >= .42f) return;
            PlantTime += Dt;
            if (Speed > 200. || FVector::DistSquared2D(Anchor, Pilot->GetActorLocation()) > FMath::Square(80.))
            {
                PlantTime = 1.f;
                return;
            }
            PlantTarget = Body->GetComponentTransform().InverseTransformPosition(Anchor);
            PlantWeight = (1.f - FMath::SmoothStep(.20f, .42f, PlantTime)) *
                (1.f - FMath::SmoothStep(155.f, 200.f, float(Speed)));
        }

        void ApplyFootPlant(FCSPose<FCompactPose>& Pose, const FBoneContainer& Bones) const
        {
            if (PlantWeight <= 0.f) return;
            for (const auto& Bone : SupportLeg)
                if (!Bone.IsValidToEvaluate(Bones)) return;
            const auto Hip = SupportLeg[0].GetCompactPoseIndex(Bones);
            const auto Knee = SupportLeg[1].GetCompactPoseIndex(Bones);
            const auto Ankle = SupportLeg[2].GetCompactPoseIndex(Bones);
            FTransform Upper = Pose.GetComponentSpaceTransform(Hip);
            FTransform Lower = Pose.GetComponentSpaceTransform(Knee);
            FTransform Foot = Pose.GetComponentSpaceTransform(Ankle);
            FVector Correction = PlantTarget - Foot.GetTranslation();
            Correction.Z = 0.;
            const FVector Goal = Foot.GetTranslation() + Correction.GetClampedToMaxSize(32.) * PlantWeight;
            const FVector Pole = Lower.GetTranslation() * 2. - (Upper.GetTranslation() + Foot.GetTranslation()) * .5;
            const FQuat Rotation = Foot.GetRotation();
            AnimationCore::SolveTwoBoneIK(Upper, Lower, Foot, Pole, Goal, false, 1., 1.);
            Foot.SetRotation(Rotation);
            const FBoneTransform Leg[] = {{Hip, Upper}, {Knee, Lower}, {Ankle, Foot}};
            Pose.LocalBlendCSBoneTransforms(Leg, 1.f);
        }

        FBoneReference SupportLeg[3] = { FBoneReference(TEXT("thigh_l")),
            FBoneReference(TEXT("calf_l")), FBoneReference(TEXT("foot_l")) };
        FVector Anchor = FVector::ZeroVector;
        FVector PlantTarget = FVector::ZeroVector;
        float PlantTime = 1.f;
        float PlantWeight = 0.f;
        bool bAtRest = false;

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
        float Lean = 0.f;
        FVector LeanAxis = FVector::ForwardVector;
        FBoneReference Spine = FBoneReference(TEXT("spine_02"));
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
