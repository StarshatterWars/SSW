#include "OrionLocomotionAnimInstance.h"
#include "OrionCharacterMovement.h"
#include "StarshatterWarsCharacter.h"
#include "Hyper/OrionMoverComponent.h"
#include "MoverPoseSearchTrajectoryPredictor.h"

#include "Animation/AnimInstanceProxy.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "PoseSearch/PoseSearchTrajectoryLibrary.h"
#include "Animation/AnimationPoseData.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace
{
    UAnimSequence* LoadHyperGait(const TCHAR* Name)
    {
        return LoadObject<UAnimSequence>(nullptr, *FString::Printf(
            TEXT("/Game/Orion/Movement/Gaits/AS_Hyper_%s.AS_Hyper_%s"), Name, Name));
    }

    enum EOrionClip
    {
        WalkForward, WalkRight, WalkBackward, WalkLeft,
        JogForward, JogRight, JogBackward, JogLeft,
        Idle, TurnLeft, TurnRight, TurnLeftWide, TurnRightWide, JumpStart, JumpApex, FallLoop, Land, SprintForward,
        CrouchIdle, CrouchForward, CrouchRight, CrouchBackward, CrouchLeft, CrouchEntry, CrouchExit, Prone, ClipCount
    };

    const FName OrionLocomotionSlot(TEXT("DefaultSlot"));

    UAnimSequence* LoadOrionLocomotionClip(const TCHAR* Name)
    {
        return LoadObject<UAnimSequence>(nullptr, *FString::Printf(
            TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_%s.MM_Unarmed_%s"),
            Name, Name));
    }
}

struct FOrionLocomotionProxy : FAnimInstanceProxy
{
    explicit FOrionLocomotionProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

    void Initialize(UAnimInstance* Instance) override
    {
        FAnimInstanceProxy::Initialize(Instance);
        RegisterSlotNodeWithAnimInstance(OrionLocomotionSlot);
        PoseHistory.Initialize_AnyThread(12, .04f);
    }

    void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override
    {
        FAnimInstanceProxy::PreUpdate(Instance, DeltaSeconds);
        const auto* Character = Cast<ACharacter>(Instance->TryGetPawnOwner());
        if (!Character)
            return;

        auto* Movement = Character->GetCharacterMovement();
        const FVector Velocity = Character->GetVelocity();
        const auto* Locomotion = CastChecked<UOrionLocomotionAnimInstance>(Instance);
        const auto* Pilot = Cast<AStarshatterWarsCharacter>(Character);
        const bool bSidearmAim = Pilot && Pilot->IsOrionAimingSidearm() && Movement->IsMovingOnGround();
        AimWeight = FMath::FInterpConstantTo(AimWeight, bSidearmAim ? 1.f : 0.f, DeltaSeconds, 9.f);
        AimPitch = FMath::Clamp(FRotator::NormalizeAxis(Character->GetControlRotation().Pitch), -65.0, 65.0);
        if (const USkeletalMeshComponent* Mesh = Instance->GetSkelMeshComponent())
            AimPitchAxis = Mesh->GetComponentTransform().InverseTransformVectorNoScale(Character->GetActorRightVector());
        Database = Locomotion->LocomotionDatabase;
        auto* Mover = Character->FindComponentByClass<UOrionMoverComponent>();
        const bool bCrouching = Mover ? Mover->IsCrouching() : Movement->IsCrouching();
        // The shared pose database includes running clips. Never let a search
        // replace the walk loop or the dedicated forward sprint.
        const double GroundSpeed = Velocity.Size2D();
        ProneWeight = FMath::FInterpConstantTo(ProneWeight, Pilot && Pilot->IsOrionProne() ? 1.f : 0.f, DeltaSeconds, 2.5f);
        bLowering = bCrouching;
        CrouchAmount = FMath::FInterpConstantTo(CrouchAmount, bCrouching ? 1.f : 0.f, DeltaSeconds, 3.5f);
        // Hyper's authored crouch walks travel 300 cm/s before root translation is removed.
        if (CrouchAmount > 0.f)
            CrouchTime += DeltaSeconds * GroundSpeed / 300.;
        else
            CrouchTime = 0.;
        // A steady stride must never be replaced by a new pose-search time.
        // Reserve motion matching for planted changes of direction during a jog.
        const FVector Desired = Mover ? Character->GetLastMovementInputVector() : Movement->GetCurrentAcceleration();
        const bool bPivot = !Desired.IsNearlyZero() &&
            FVector::DotProduct(Desired.GetSafeNormal2D(), Velocity.GetSafeNormal2D()) < .5;
        bSearchGroundPose = bPivot && Database && Movement->IsMovingOnGround() && !bCrouching &&
            GroundSpeed > 250.0 && GroundSpeed < 490.0 && Movement->GetMaxSpeed() > 250.f &&
            Movement->GetMaxSpeed() < 490.f;
        if (Database)
        {
            FTransformTrajectory Prediction;
            if (Mover)
            {
                Locomotion->MoverTrajectoryPredictor->Setup(Mover);
                UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectoryWithPredictor(
                    TScriptInterface<IPoseSearchTrajectoryPredictorInterface>(Locomotion->MoverTrajectoryPredictor.Get()),
                    DeltaSeconds, Trajectory, TrajectoryControllerYaw, Prediction);
            }
            else
            {
                Locomotion->MoverTrajectoryPredictor->Setup(nullptr);
                UPoseSearchTrajectoryLibrary::PoseSearchGenerateTransformTrajectory(Instance, TrajectorySettings,
                    DeltaSeconds, Trajectory, TrajectoryControllerYaw, Prediction);
            }
            PoseHistory.SetTrajectory(Prediction);
        }
        const float Yaw = static_cast<float>(Character->GetActorRotation().Yaw);
        const FRotator Facing(0.0, Yaw, 0.0);
        const FVector Local = Facing.UnrotateVector(Velocity);
        const FVector Acceleration = Facing.UnrotateVector(Mover
            ? Character->GetLastMovementInputVector().GetClampedToMaxSize(1.) * Movement->GetMaxAcceleration()
            : Movement->GetCurrentAcceleration());
        // Anticipate a direction change near rest using the movement component's acceleration.
        const FVector Direction = (Local + Acceleration.GetClampedToMaxSize(1500) * .035).GetSafeNormal2D();
        const FVector DesiredVelocity = Direction * Local.Size2D();
        // Avoid a phase jump after a long frame. The simulation has already
        // advanced, so never accumulate delayed animation steps.
        const double GaitDt = FMath::Clamp(double(DeltaSeconds), 0., 1. / 15.);
        LocalVelocity = FMath::Lerp(LocalVelocity, DesiredVelocity, 1. - FMath::Exp(-16. * GaitDt));
        // Limit the change in pose weight on abrupt walk/run switches. Keep
        // phase distance and sampled poses on the same blend during the switch.
        const float DesiredJog = float(FMath::SmoothStep(175., 370., LocalVelocity.Size2D()));
        JogWeight = FMath::FInterpConstantTo(JogWeight, DesiredJog, float(GaitDt), 6.f);
        // Keep directional smoothing, but don't let it delay the first stride.
        // Match the walk blend to acceleration and keep the softer stop.
        const bool bMoving = GroundSpeed > 1.;
        // Start a forward walk at the left support pose nearest the idle stance.
        // Hyper Walk_F starts about 21 cm ahead of that planted foot.
        // When the camera turns before the capsule, forward input can look lateral
        // in actor space for the first movement update.
        if (bMoving && MoveWeight == 0.f && GroundSpeed <= 175. &&
            (Direction.X > .9 || (Mover && FVector::DotProduct(Velocity.GetSafeNormal2D(),
                FRotator(0., Character->GetControlRotation().Yaw, 0.).Vector()) > .9)) &&
            !Movement->IsFalling() && !bWasFalling && !bCrouching)
            Phase = Pilot ? Pilot->OrionWalkDeparturePhase(Velocity.GetSafeNormal2D()) : 21. / 823.85;
        MoveWeight = FMath::FInterpConstantTo(MoveWeight, bMoving ? 1.f : 0.f,
            static_cast<float>(GaitDt), bMoving ? 12.f : 6.f);
        const float TurnDelta = bInitialized ? FMath::FindDeltaAngleDegrees(LastYaw, Yaw) : 0.f;
        LastYaw = Yaw;
        bInitialized = true;

        if (Movement->IsFalling())
        {
            AirTime = bWasFalling ? AirTime + DeltaSeconds : 0.f;
            if (!bWasFalling)
                bJumped = Velocity.Z > 0;
            SpecialClip = bJumped && Velocity.Z > 100 ? JumpStart
                : bJumped && Velocity.Z > -100 ? JumpApex : FallLoop;
            if (SpecialClip == FallLoop)
                if (auto* OrionMovement = Cast<UOrionCharacterMovement>(Movement);
                    OrionMovement && OrionMovement->GetGroundDistance() < 26.f)
                    SpecialClip = Land;
            SpecialTime = SpecialClip == FallLoop ? AirTime : SpecialClip == Land ? 0.0 : AirTime * .5;
            SpecialWeight = FMath::Min(1.f, SpecialWeight + DeltaSeconds * 10.f);
        }
        else if (bWasFalling)
        {
            SpecialClip = Land;
            SpecialTime = 0;
            SpecialWeight = 1;
        }
        else
        {
            SpecialTime += DeltaSeconds;
            if (!bMoving && LocalVelocity.SizeSquared2D() < 900 && FMath::Abs(TurnDelta) > DeltaSeconds * 105.f && SpecialWeight < .05f)
            {
                const float RemainingYaw = static_cast<float>(FMath::FindDeltaAngleDegrees(
                    static_cast<double>(Yaw), Character->GetControlRotation().Yaw));
                const bool bWide = FMath::Abs(RemainingYaw) > 125.f;
                SpecialClip = TurnDelta < 0 ? (bWide ? TurnLeftWide : TurnLeft)
                                            : (bWide ? TurnRightWide : TurnRight);
                SpecialTime = 0;
                SpecialWeight = 1;
            }
            if (bMoving && SpecialClip >= TurnLeft && SpecialClip <= TurnRightWide)
                SpecialWeight = FMath::Min(SpecialWeight, 1.f - MoveWeight);
            const auto& Assets = CastChecked<UOrionLocomotionAnimInstance>(Instance)->Clips;
            if (Assets.IsValidIndex(SpecialClip) && Assets[SpecialClip])
                SpecialWeight = FMath::Min(SpecialWeight, static_cast<float>(FMath::Clamp(
                    (Assets[SpecialClip]->GetPlayLength() - SpecialTime) / .18, 0.0, 1.0)));
        }
        bWasFalling = Movement->IsFalling();

        const double Speed = LocalVelocity.Size2D();
        // Full-loop distances (cm) measured before removing Hyper's root travel.
        // One shared normalized phase keeps each direction aligned through blends.
        if (Speed > 1.)
        {
            const double Forward = LocalVelocity.X / Speed;
            const double WalkSpan = FMath::Lerp(685.89, Forward >= 0. ? 823.85 : 623.06, FMath::Abs(Forward));
            const double RunSpan = FMath::Lerp(853.04, Forward >= 0. ? 1287.29 : 792.97, FMath::Abs(Forward));
            const double FastSpan = FMath::Lerp(RunSpan, 1441.76,
                FMath::SmoothStep(.55, .95, Forward) * FMath::SmoothStep(450., 650., Speed));
            const double Span = FMath::Lerp(WalkSpan, FastSpan, double(JogWeight));
            Phase = FMath::Fmod(Phase + GaitDt * GroundSpeed / Span, 1.);
        }
        IdleTime += DeltaSeconds;
    }

    void UpdateAnimationNode(const FAnimationUpdateContext& Context) override
    {
        FAnimInstanceProxy::UpdateAnimationNode(Context);
        float SlotWeight = 0, SourceWeight = 0, TotalWeight = 0;
        GetSlotWeight(OrionLocomotionSlot, SlotWeight, SourceWeight, TotalWeight);
        UpdateSlotNodeWeight(OrionLocomotionSlot, SlotWeight, 1.f);
    }

    bool Evaluate(FPoseContext& Output) override
    {
        const auto& Assets = CastChecked<UOrionLocomotionAnimInstance>(GetAnimInstanceObject())->Clips;
        Output.ResetToRefPose();
        if (Assets.Num() != ClipCount || !Assets[Idle])
            return true;

        const auto Sample = [&Assets](int32 Index, double Time, bool bLoop, FPoseContext& Pose)
        {
            UAnimSequence* Clip = Assets[Index];
            if (!Clip)
                Clip = Assets[Idle];
            const double Length = Clip->GetPlayLength();
            const double Position = bLoop ? FMath::Fmod(Time * Length, Length) : FMath::Min(Time, Length);
            FAnimationPoseData Data(Pose);
            Clip->GetAnimationPose(Data, FAnimExtractContext(Position));
        };
        const auto Blend = [](FPoseContext& Pose, FPoseContext& Other, float OtherWeight)
        {
            FAnimationPoseData Source(Pose);
            FAnimationPoseData Addition(Other);
            FAnimationRuntime::BlendTwoPosesTogetherInPlace(Source, Addition, 1.f - OtherWeight);
        };

        const double Speed = LocalVelocity.Size2D();
        Sample(Idle, IdleTime / Assets[Idle]->GetPlayLength(), true, Output);
        if (Speed > 1.0)
        {
            const double Heading = FMath::Atan2(LocalVelocity.Y, LocalVelocity.X);
            const double Sector = FMath::Fmod(Heading / (UE_DOUBLE_PI / 2.0) + 4.0, 4.0);
            const int32 First = FMath::FloorToInt(Sector);
            const int32 Next = (First + 1) % 4;
            const float DirectionWeight = static_cast<float>(Sector - First);

            FPoseContext Walk(Output), Jog(Output), Side(Output);
            Sample(WalkForward + First, Phase, true, Walk);
            Sample(WalkForward + Next, Phase, true, Side);
            Blend(Walk, Side, DirectionWeight);
            if (JogWeight > 0.f)
            {
                Sample(JogForward + First, Phase, true, Jog);
                Sample(JogForward + Next, Phase, true, Side);
                Blend(Jog, Side, DirectionWeight);
                if (Speed > 450.0 && LocalVelocity.X > 0.0 && Assets[SprintForward])
                {
                    FPoseContext Sprint(Output);
                    Sample(SprintForward, Phase, true, Sprint);
                    const double Forward = FMath::SmoothStep(.55, .95, LocalVelocity.X / Speed);
                    Blend(Jog, Sprint, float(Forward * FMath::SmoothStep(450.0, 650.0, Speed)));
                }
                Blend(Walk, Jog, JogWeight);
            }
            Blend(Output, Walk, MoveWeight);
        }

        UpdateMatchedPose(Output);
        if (MatchedClip && MatchWeight > ZERO_ANIMWEIGHT_THRESH)
        {
            FPoseContext Matched(Output);
            FAnimationPoseData MatchedData(Matched);
            MatchedClip->GetAnimationPose(MatchedData, FAnimExtractContext(MatchedTime, true));
            Blend(Output, Matched, MatchWeight);
        }

        if (SpecialWeight > 0.f && Assets[SpecialClip])
        {
            FPoseContext Special(Output);
            Sample(SpecialClip, SpecialTime, SpecialClip == FallLoop, Special);
            Blend(Output, Special, SpecialWeight);
        }

        if (CrouchAmount > 0.f && Assets[CrouchIdle])
        {
            FPoseContext Low(Output);
            const int32 Transition = bLowering ? CrouchEntry : CrouchExit;
            if (CrouchAmount < 1.f && Assets[Transition])
            {
                const float Position = bLowering ? CrouchAmount : 1.f - CrouchAmount;
                Sample(Transition, Position * Assets[Transition]->GetPlayLength(), false, Low);
            }
            else
                Sample(CrouchIdle, IdleTime / Assets[CrouchIdle]->GetPlayLength(), true, Low);

            if (Speed > 1.)
            {
                const double Sector = FMath::Fmod(FMath::Atan2(LocalVelocity.Y, LocalVelocity.X) / (UE_DOUBLE_PI / 2.) + 4., 4.);
                const int32 Index = FMath::FloorToInt(Sector);
                const auto SampleStep = [&](int32 Direction, FPoseContext& Pose)
                {
                    const int32 Clip = CrouchForward + Direction;
                    if (Assets[Clip])
                        Sample(Clip, CrouchTime / Assets[Clip]->GetPlayLength(), true, Pose);
                    else
                        Sample(CrouchIdle, 0., true, Pose);
                };
                FPoseContext Step(Output), Side(Output);
                SampleStep(Index, Step);
                SampleStep((Index + 1) % 4, Side);
                Blend(Step, Side, float(Sector - Index));
                Blend(Low, Step, float(FMath::SmoothStep(4., 75., Speed)));
            }
            Blend(Output, Low, CrouchAmount);
        }

        if (ProneWeight > 0.f && Assets[Prone])
        {
            FPoseContext Ground(Output);
            Sample(Prone, IdleTime / Assets[Prone]->GetPlayLength(), true, Ground);
            // The retargeted belly loop faces opposite the locomotion set.
            auto& GroundRoot = Ground.Pose[FCompactPoseBoneIndex(0)];
            GroundRoot.SetRotation(FQuat(FVector::UpVector, UE_PI) * GroundRoot.GetRotation());
            GroundRoot.AddToTranslation(FVector(0., 0., 5.));
            Blend(Output, Ground, ProneWeight);
        }

        if (Database && Database->Schema)
        {
            const USkeleton* SourceSkeleton = Output.Pose.GetBoneContainer().GetSkeletonAsset();
            if (SourceSkeleton)
            {
                TArray<FBoneIndexType> HistoryBones;
                for (const FBoneReference& Bone : Database->Schema->GetBoneReferences(Database->Schema->GetDefaultRole()))
                {
                    const int32 Index = SourceSkeleton->GetReferenceSkeleton().FindBoneIndex(Bone.BoneName);
                    if (Index != INDEX_NONE)
                        HistoryBones.AddUnique(static_cast<FBoneIndexType>(Index));
                }

                FCSPose<FCompactPose> ComponentSpace;
                ComponentSpace.InitPose(Output.Pose);
                UE::PoseSearch::FComponentSpacePoseProvider Provider(ComponentSpace);
                const bool bInitialize = PoseHistory.IsEmpty();
                PoseHistory.EvaluateComponentSpace_AnyThread(GetDeltaSeconds(), Provider, false,
                    0.f, 0.f, 0.f, bInitialize, bInitialize, HistoryBones);
            }
        }

        float SlotWeight = 0, SourceWeight = 0, TotalWeight = 0;
        GetSlotWeight(OrionLocomotionSlot, SlotWeight, SourceWeight, TotalWeight);
        if (SlotWeight > ZERO_ANIMWEIGHT_THRESH)
        {
            FPoseContext Slot(Output);
            FAnimationPoseData Source(Output);
            FAnimationPoseData Result(Slot);
            SlotEvaluatePose(OrionLocomotionSlot, Source, SourceWeight, Result, SlotWeight, TotalWeight);
            Output = Slot;
        }
        else if (AimWeight > ZERO_ANIMWEIGHT_THRESH)
        {
            ApplySidearmAim(Output);
        }
        return true;
    }

    void ApplySidearmAim(FPoseContext& Output) const
    {
        const auto* Pose = CastChecked<UOrionLocomotionAnimInstance>(GetAnimInstanceObject())->SidearmAimPose.Get();
        const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
        if (!Pose || Pose->GetSkeleton() != Bones.GetSkeletonAsset())
            return;

        FPoseContext Aim(Output);
        FAnimationPoseData AimData(Aim);
        Pose->GetAnimationPose(AimData, FAnimExtractContext(0.0));
        const auto& ReferenceBones = Bones.GetReferenceSkeleton();
        const int32 Chest = ReferenceBones.FindBoneIndex(TEXT("spine_03"));
        if (Chest == INDEX_NONE)
            return;
        const FCompactPoseBoneIndex UpperBody = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Chest));
        if (UpperBody.GetInt() == INDEX_NONE)
            return;
        for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
        {
            if (Bone != UpperBody && !ReferenceBones.BoneIsChildOf(Bones.MakeMeshPoseIndex(Bone).GetInt(), Chest))
                continue;
            const FQuat Rotation = FQuat::Slerp(Output.Pose[Bone].GetRotation(),
                Aim.Pose[Bone].GetRotation(), AimWeight).GetNormalized();
            Output.Pose[Bone].SetRotation(Rotation);
        }

        FCSPose<FCompactPose> ComponentPose;
        ComponentPose.InitPose(Output.Pose);
        const FQuat Parent = ComponentPose.GetComponentSpaceTransform(Bones.GetParentBoneIndex(UpperBody)).GetRotation();
        const FQuat Pitch(Parent.UnrotateVector(AimPitchAxis).GetSafeNormal(),
            FMath::DegreesToRadians(-AimPitch * AimWeight));
        Output.Pose[UpperBody].SetRotation((Pitch * Output.Pose[UpperBody].GetRotation()).GetNormalized());
    }

    void UpdateMatchedPose(FPoseContext& Output)
    {
        const float DeltaSeconds = GetDeltaSeconds();
        SecondsUntilSearch -= DeltaSeconds;
        if (MatchedClip)
        {
            const float Length = MatchedClip->GetPlayLength();
            MatchedTime = bMatchedLoop && Length > 0.f
                ? FMath::Fmod(MatchedTime + DeltaSeconds, Length) : FMath::Min(MatchedTime + DeltaSeconds, Length);
        }

        if (!MatchedClip && bSearchGroundPose && SecondsUntilSearch <= 0.f && !PoseHistory.IsEmpty())
        {
            SecondsUntilSearch = .10f;
            const UObject* Contexts[] = {Output.GetAnimInstanceObject()};
            const UE::PoseSearch::FRole Roles[] = {Database->Schema->GetDefaultRole()};
            const UE::PoseSearch::IPoseHistory* Histories[] = {&PoseHistory};
            const UObject* Databases[] = {Database};
            FPoseSearchContinuingProperties Continuing;
            Continuing.PlayingAsset = MatchedClip;
            Continuing.PlayingAssetAccumulatedTime = MatchedTime;
            Continuing.PlayingAssetDatabase = Database;
            const UE::PoseSearch::FSearchResult Match = UPoseSearchLibrary::MotionMatch(
                Contexts, Roles, Histories, Databases, Continuing, FPoseSearchFutureProperties(), FPoseSearchEvent());
            if (Match.IsValid() && Match.IsAssetTimeValid() && !Match.bIsContinuingPoseSearch)
            {
                if (const auto* Sequence = Cast<UAnimSequence>(Match.GetCurrentResultAnimationAsset()))
                {
                    const bool bNewClip = MatchedClip != Sequence;
                    MatchedClip = Sequence;
                    // Keep the loop phase through small differences in successive matches.
                    if (bNewClip)
                        MatchedTime = Match.GetAssetTime();
                    const auto* IndexedAsset = Match.GetSearchIndexAsset();
                    bMatchedLoop = IndexedAsset && IndexedAsset->IsLooping();
                    if (bNewClip)
                        MatchWeight = 0.f;
                }
            }
        }

        const float TargetWeight = bSearchGroundPose && MatchedClip ? 1.f : 0.f;
        MatchWeight = FMath::FInterpConstantTo(MatchWeight, TargetWeight, DeltaSeconds, 8.f);
        if (TargetWeight == 0.f && MatchWeight <= 0.f)
            MatchedClip = nullptr;
    }

    const UPoseSearchDatabase* Database = nullptr;
    const UAnimSequence* MatchedClip = nullptr;
    UE::PoseSearch::FPoseHistory PoseHistory;
    FPoseSearchTrajectoryData TrajectorySettings;
    FTransformTrajectory Trajectory;
    float TrajectoryControllerYaw = 0.f;
    float MatchedTime = 0.f;
    float MatchWeight = 0.f;
    float AimWeight = 0.f;
    double AimPitch = 0.0;
    FVector AimPitchAxis = FVector::RightVector;
    float SecondsUntilSearch = 0.f;
    bool bSearchGroundPose = false;
    bool bMatchedLoop = false;

    FVector LocalVelocity = FVector::ZeroVector;
    double CrouchTime = 0.;
    float CrouchAmount = 0.f;
    float ProneWeight = 0.f;
    bool bLowering = false;
    double IdleTime = 0.0;
    float MoveWeight = 0.f;
    float JogWeight = 0.f;
    double Phase = 0.0;
    double AirTime = 0.0;
    double SpecialTime = 0.0;
    float SpecialWeight = 0.f;
    float LastYaw = 0.f;
    int32 SpecialClip = Idle;
    bool bInitialized = false;
    bool bJumped = false;
    bool bWasFalling = false;
};

bool UOrionLocomotionAnimInstance::Install(USkeletalMeshComponent& Mesh)
{
    if (!Mesh.GetSkeletalMeshAsset())
        return false;
    if (Mesh.GetAnimClass() == StaticClass())
        return true;

    const UAnimSequence* Walk = LoadHyperGait(TEXT("Walk_F"));
    const UAnimSequence* IdleClip = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Characters/Mannequins/Animations/Manny/MM_Idle.MM_Idle"));
    if (!Walk || !IdleClip || Mesh.GetSkeletalMeshAsset()->GetSkeleton() != IdleClip->GetSkeleton())
        return false;

    Mesh.SetAnimInstanceClass(StaticClass());
    return true;
}

void UOrionLocomotionAnimInstance::NativeInitializeAnimation()
{
    Super::NativeInitializeAnimation();
    Clips.Reset();
    MoverTrajectoryPredictor = NewObject<UMoverTrajectoryPredictor>(this);
    SidearmAimPose = LoadObject<UAnimSequence>(nullptr,
        TEXT("/Game/Models/Orion/Equipment/Animations/A_OrionPPGAim.A_OrionPPGAim"));
    LocomotionDatabase = LoadObject<UPoseSearchDatabase>(nullptr,
        TEXT("/Game/Orion/Movement/PSD_OrionLocomotion.PSD_OrionLocomotion"));
    if (LocomotionDatabase && !LocomotionDatabase->Schema)
        LocomotionDatabase = nullptr;
    for (const TCHAR* Name : {TEXT("Walk_F"), TEXT("Walk_RR"), TEXT("Walk_B"), TEXT("Walk_LL"),
                              TEXT("Run_F"), TEXT("Run_RR"), TEXT("Run_B"), TEXT("Run_LL")})
        Clips.Add(LoadHyperGait(Name));
    Clips.Add(LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Characters/Mannequins/Animations/Manny/MM_Idle.MM_Idle")));
    for (const TCHAR* Name : {TEXT("TurnLeft_90"), TEXT("TurnRight_90"), TEXT("TurnLeft_180"), TEXT("TurnRight_180"), TEXT("Jump_Start"),
                              TEXT("Jump_Apex"), TEXT("Jump_Fall_Loop"), TEXT("Jump_Fall_Land")})
        Clips.Add(LoadOrionLocomotionClip(Name));
    Clips.Add(LoadHyperGait(TEXT("Sprint_F")));
    for (const TCHAR* Name : {TEXT("Crouch_Idle"), TEXT("Crouch_Walk_Fwd"), TEXT("Crouch_Walk_Right"),
        TEXT("Crouch_Walk_Bwd"), TEXT("Crouch_Walk_Left"), TEXT("Crouch_Entry"), TEXT("Crouch_Exit"), TEXT("Prone")})
        Clips.Add(LoadOrionLocomotionClip(Name));
}

FAnimInstanceProxy* UOrionLocomotionAnimInstance::CreateAnimInstanceProxy()
{
    return new FOrionLocomotionProxy(this);
}

void UOrionLocomotionAnimInstance::DestroyAnimInstanceProxy(FAnimInstanceProxy* Proxy)
{
    delete Proxy;
}

