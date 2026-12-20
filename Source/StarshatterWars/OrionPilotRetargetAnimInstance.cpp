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

            if (PlantDt > 0.f || !FMath::IsNearlyZero(Lean) || CarryWeight > UE_SMALL_NUMBER || ReachTarget.IsSet())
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

        // Capture UObject state on the game thread. The animation worker only
        // reads the value copy and solves in the same deck/lift frame as Mover.
        void UpdateFootPlant(const AStarshatterWarsCharacter* Pilot, float Dt)
        {
            PlantDt = 0.f;
#if WITH_DEV_AUTOMATION_TESTS
            static const bool bMeasure = FParse::Param(FCommandLine::Get(),TEXT("OrionDeckProbe"));
            bMeasurePlants=bMeasure;
#endif
            const auto* Body = GetSkelMeshComponent();
            const auto* Mover = Pilot && Pilot->IsLocallyControlled() ?
                Pilot->FindComponentByClass<UOrionMoverComponent>() : nullptr;
            if (!Body || !Mover || !Mover->IsOnGround() || Mover->IsCrouching() ||
                Pilot->IsOrionProne() || Dt <= UE_SMALL_NUMBER || Dt > .1f)
            {
                Ground.bReady = false;
                bHavePose = false;
                Support = INDEX_NONE;
                return;
            }
            const auto OldBase = Ground.Base;
            const bool bWasReady = Ground.bReady;
            const FTransform& BodyWorld = Body->GetComponentTransform();
            const FVector Origin = BodyWorld.GetLocation() - Pilot->GetOrionBeltOffset();
            Ground.Sample(*Pilot, Origin, Dt);
            FQuat Frame = FQuat::Identity;
            if (const auto* Base = Cast<USceneComponent>(Ground.Base.Get()))
                Frame = Base->GetComponentQuat();
            if (!Ground.Bone.IsNone() || !bWasReady || OldBase != Ground.Base ||
                FVector::DistSquared(Ground.Last, BodyDeck.GetTranslation()) > FMath::Square(100.))
            {
                bHavePose = false;
                Support = INDEX_NONE;
            }
            if (!Ground.Bone.IsNone()) return;
            BodyDeck = FTransform(Frame.Inverse()*BodyWorld.GetRotation(),Ground.Last,BodyWorld.GetScale3D());
            GroundSpeed = Pilot->GetVelocity().Size2D();
            PlantDt = Dt;
        }

        void ApplyFootPlant(FCSPose<FCompactPose>& Pose, const FBoneContainer& Bones)
        {
            if (PlantDt <= 0.f) return;
            for (const auto& Bone : SupportLeg)
                if (!Bone.IsValidToEvaluate(Bones)) { bHavePose=false; Support=INDEX_NONE; return; }
            FVector Raw[2];
            double Drift[2];
            for (int32 Side=0; Side<2; ++Side)
            {
                const auto Index = SupportLeg[3*Side+2].GetCompactPoseIndex(Bones);
                Raw[Side] = BodyDeck.TransformPosition(Pose.GetComponentSpaceTransform(Index).GetTranslation());
                Drift[Side] = FVector::Dist2D(Raw[Side],Previous[Side]);
            }
            const double Low = FMath::Min(Raw[0].Z,Raw[1].Z);
            const bool bTurning = bHavePose && BodyDeck.GetRotation().AngularDistance(PreviousRotation) > PlantDt*.12;
            const bool bMoving = GroundSpeed > 1. || bTurning;
            Quiet = bMoving ? 0. : Quiet+PlantDt;
            // Use uncorrected contacts to detect swing, so the IK result
            // cannot keep a foot pinned after it should have lifted.
            const double Limit = (40. + .48*GroundSpeed)*PlantDt;
            if (Support != INDEX_NONE)
            {
                Hold += PlantDt;
                if (Raw[Support].Z-Low > 5. || Drift[Support] > Limit*1.65 ||
                    Hold > .48 || Quiet > .18 ||
                    FVector::DistSquared2D(Anchor,Raw[Support]) > 18.*18.)
                    Support=INDEX_NONE;
            }
            if (Support==INDEX_NONE && bHavePose && bMoving)
            {
                const int32 Side = Drift[0]+(Raw[0].Z-Low)*.8 <= Drift[1]+(Raw[1].Z-Low)*.8 ? 0 : 1;
                if (Raw[Side].Z-Low < 2.5 && Drift[Side] <= Limit)
                {
                    Anchor=Previous[Side];
                    Support=Side;
                    Hold=PlantDt;
                }
            }
            Previous[0]=Raw[0];
            Previous[1]=Raw[1];
            PreviousRotation=BodyDeck.GetRotation();
            bHavePose=true;
            if (Support==INDEX_NONE) return;

            const int32 Start=Support*3;
            const auto Hip = SupportLeg[Start].GetCompactPoseIndex(Bones);
            const auto Knee = SupportLeg[Start+1].GetCompactPoseIndex(Bones);
            const auto Ankle = SupportLeg[Start+2].GetCompactPoseIndex(Bones);
            FTransform Upper = Pose.GetComponentSpaceTransform(Hip);
            FTransform Lower = Pose.GetComponentSpaceTransform(Knee);
            FTransform Foot = Pose.GetComponentSpaceTransform(Ankle);
            FVector Correction=Anchor-Raw[Support];
            Correction.Z=0.;
            const double Weight=(1.-FMath::SmoothStep(1.5,5.,Raw[Support].Z-Low)) *
                (1.-FMath::SmoothStep(.32,.48,Hold)) * (1.-FMath::SmoothStep(.05,.18,Quiet)) *
                (1.-FMath::SmoothStep(10.,18.,Correction.Size())) *
                (1.-FMath::SmoothStep(Limit,Limit*1.65,Drift[Support]));
            if (Weight<.001 || Correction.IsNearlyZero(.01)) return;
            const FVector Goal=Foot.GetTranslation()+BodyDeck.InverseTransformVector(Correction*Weight);
            const FVector Pole = Lower.GetTranslation() * 2. - (Upper.GetTranslation() + Foot.GetTranslation()) * .5;
            const FQuat Rotation = Foot.GetRotation();
            AnimationCore::SolveTwoBoneIK(Upper, Lower, Foot, Pole, Goal, false, 1., 1.);
            Foot.SetRotation(Rotation);
            const FBoneTransform Leg[] = {{Hip, Upper}, {Knee, Lower}, {Ankle, Foot}};
            Pose.LocalBlendCSBoneTransforms(Leg, 1.f);
#if WITH_DEV_AUTOMATION_TESTS
            if (bMeasurePlants && Weight>.9)
            {
                ++Measured[Support];
                if (bTurning)
                {
                    ++Turns;
                    TurnRaw+=Correction.Size2D();
                    TurnSolved+=FVector::Dist2D(Anchor,BodyDeck.TransformPosition(Foot.GetTranslation()));
                }
                RawError+=Correction.Size2D();
                SolvedError+=FVector::Dist2D(Anchor, BodyDeck.TransformPosition(Foot.GetTranslation()));
                if ((Measured[0]+Measured[1])%64==0)
                    UE_LOG(LogTemp,Display,TEXT("OrionPlant L=%d R=%d turns=%d raw_cm=%.1f solved_cm=%.1f turn_raw_cm=%.1f turn_solved_cm=%.1f"),
                        Measured[0],Measured[1],Turns,RawError,SolvedError,TurnRaw,TurnSolved);
            }
#endif
        }

        FBoneReference SupportLeg[6] = { FBoneReference(TEXT("thigh_l")),
            FBoneReference(TEXT("calf_l")), FBoneReference(TEXT("foot_l")),
            FBoneReference(TEXT("thigh_r")), FBoneReference(TEXT("calf_r")), FBoneReference(TEXT("foot_r")) };
#if WITH_DEV_AUTOMATION_TESTS
        bool bMeasurePlants=false;
        int32 Measured[2]={}, Turns=0;
        double RawError=0., SolvedError=0., TurnRaw=0., TurnSolved=0.;
#endif
        FOrionDeckMotion Ground;
        FTransform BodyDeck = FTransform::Identity;
        FQuat PreviousRotation = FQuat::Identity;
        FVector Previous[2] = {FVector::ZeroVector,FVector::ZeroVector};
        FVector Anchor = FVector::ZeroVector;
        int32 Support = INDEX_NONE;
        float PlantDt = 0.f;
        double Hold = 0., Quiet = 1., GroundSpeed = 0.;
        bool bHavePose = false;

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
