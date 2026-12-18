#include "OrionMoverComponent.h"
#include "PersonnelSlidingDoor.h"

#include "../OrionCharacterMovement.h"
#include "../StarshatterWarsCharacter.h"
#include "Backends/MoverStandaloneLiaison.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Engine/World.h"
#include "Components/CapsuleComponent.h"
#include "MovementMode.h"
#include "DefaultMovementSet/Settings/StanceSettings.h"
#include "DefaultMovementSet/LayeredMoves/BasicLayeredMoves.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "MoverDataModelTypes.h"
#include "MoverSimulationTypes.h"
#include "MoveLibrary/BasedMovementUtils.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
constexpr float OrionLowHalfHeight = 75.f;
TAutoConsoleVariable<int32> OrionMoverEnabled(TEXT("ssw.Orion.Mover"), 1,
    TEXT("Use the native Mover backend for local Orion on-foot movement."));
}

UOrionMoverComponent::UOrionMoverComponent()
{
    BackendClass = UMoverStandaloneLiaisonComponent::StaticClass();
    // The stance modifier needs a shared settings instance to resize the capsule.
    if (auto* Walking = MovementModes.FindRef(DefaultModeNames::Walking).Get())
        Walking->SharedSettingsClasses.AddUnique(UStanceSettings::StaticClass());
}

void UOrionMoverComponent::BeginPlay()
{
    Super::BeginPlay();
    // The moving crouch is taller than the crouched idle. Reserve clearance
    // for the animated head and keep the eye inside that shape.
    if (auto* Stance = FindSharedSettings_Mutable<UStanceSettings>())
    {
        Stance->CrouchHalfHeight = OrionLowHalfHeight;
        Stance->CrouchedEyeHeight = 29.f;
        Stance->CrouchingMaxSpeed = 125.f;
    }
    OnPostFinalize.AddDynamic(this, &UOrionMoverComponent::MirrorCharacterState);
}

void UOrionMoverComponent::OnPostSimulate(const FMoverTimeStep& TimeStep, const FMoverTickStartData& Start, FMoverTickEndData& End)
{
    Super::OnPostSimulate(TimeStep, Start, End);
    ApplyDeckCarry(TimeStep, End);
}

void UOrionMoverComponent::ApplyDeckCarry(const FMoverTimeStep& TimeStep, FMoverTickEndData& End)
{
    // Write directly to the state that the standalone liaison will cache.
    FMoverSyncState& Sync = End.SyncState;
    if (!IsInGameThread() || Sync.MovementMode != DefaultModeNames::Walking || TimeStep.StepMs <= 0.f)
        return;
    auto* Pilot = Cast<AStarshatterWarsCharacter>(GetOwner());
    auto* State = Sync.SyncStateCollection.FindMutableDataByType<FMoverDefaultSyncState>();
    if (!Pilot || !State)
        return;

    // Carry even a stationary rider. Record only the swept displacement in
    // Mover's output so the next step starts here without adding gait velocity.
    const FVector Before = Pilot->GetActorLocation();
    Pilot->MoveWithOrionBelt(TimeStep.StepMs * .001f);
    const FVector Delta = Pilot->GetActorLocation() - Before;
    if (!Delta.IsNearlyZero())
    {
        // WalkingMode preserves the last contact point for an idle rider on
        // a moving base. Advance that anchor too, or based movement undoes
        // the entire belt step when it reconciles with the carrier.
        if (auto* Board = State->GetMovementBase() ? GetSimBlackboard_Mutable() : nullptr)
        {
            FRelativeBaseInfo Base;
            if (Board->TryGet(CommonBlackboard::LastFoundDynamicMovementBase, Base) &&
                Base.MovementBase.Get() == State->GetMovementBase() &&
                Base.BoneName == State->GetMovementBaseBoneName())
            {
                Base.ContactLocalPosition += Base.Rotation.UnrotateVector(Delta);
                Board->Set(CommonBlackboard::LastFoundDynamicMovementBase, Base);
            }
        }
        End.MovementEndState.bEndedWithNoChanges = false;
        State->SetTransforms_WorldSpace(State->GetLocation_WorldSpace() + Delta,
            State->GetOrientation_WorldSpace(), State->GetVelocity_WorldSpace(),
            State->GetAngularVelocityDegrees_WorldSpace(), State->GetMovementBase(), State->GetMovementBaseBoneName());
    }
}

void UOrionMoverComponent::ProduceInput(int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
    Super::ProduceInput(DeltaTimeMS, Cmd);
    auto* Pilot = Cast<AStarshatterWarsCharacter>(GetOwner());
    if (!Pilot || !Cmd)
        return;

    auto& Inputs = Cmd->InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
    FVector Direction = Pilot->ConsumeMovementInputVector().GetClampedToMaxSize(1.0);
    if (Pilot->IsOrionProne()) Direction = FVector::ZeroVector;
    if (IsFlying())
    {
        // A fitted pack follows view pitch. Never carry flight into a change of outfit.
        if (!Pilot->ActorHasTag(TEXT("JetpackEquipped")))
            QueueNextMode(DefaultModeNames::Falling);
        const FRotator View = Pilot->GetControlRotation();
        const FVector Forward = FRotator(0., View.Yaw, 0.).Vector();
        Direction += (View.Vector() - Forward) * FVector::DotProduct(Direction, Forward);
    }
    Inputs.SetMoveInput(EMoveInputType::DirectionalIntent, Direction);
    Inputs.ControlRotation = Pilot->GetControlRotation();

    const auto* Movement = Pilot->GetCharacterMovement();
    Inputs.OrientationIntent = Movement->bUseControllerDesiredRotation
        ? Inputs.ControlRotation.Vector().GetSafeNormal2D() : Direction.GetSafeNormal2D();
    if (Pilot->IsOrionProne()) Inputs.OrientationIntent = FVector::ZeroVector;
    Inputs.bIsJumpPressed = Pilot->bPressedJump && !Pilot->IsOrionProne();
    Inputs.bIsJumpJustPressed = Inputs.bIsJumpPressed && !bPreviousJump;
    bPreviousJump = Inputs.bIsJumpPressed;

    if (auto* Settings = FindSharedSettings_Mutable<UCommonLegacyMovementSettings>())
    {
        Settings->MaxSpeed = IsCrouching() ? FMath::Min(125.f, Movement->GetMaxSpeed()) : Movement->GetMaxSpeed();
        Settings->Acceleration = Movement->GetMaxAcceleration();
        Settings->Deceleration = Movement->BrakingDecelerationWalking;
        Settings->JumpUpwardsSpeed = Movement->JumpZVelocity;
    }
}

void UOrionMoverComponent::MirrorCharacterState(const FMoverSyncState&, const FMoverAuxStateContext&)
{
    auto* Pilot = Cast<AStarshatterWarsCharacter>(GetOwner());
    if (!Pilot)
        return;

    // Seats, lifts, camera and vitals still query the character movement state.
    auto* Movement = Pilot->GetCharacterMovement();
    FHitResult FloorHit;
    const bool bGrounded = IsOnGround();
    const bool bHasFloor = bGrounded && TryGetFloorCheckHitResult(FloorHit);
    if (bHasFloor && Movement->IsFalling())
        static_cast<ACharacter*>(Pilot)->Landed(FloorHit);
    Movement->Velocity = GetVelocity();
    Movement->SetMovementMode(IsFlying() ? MOVE_Flying : bGrounded ? MOVE_Walking : MOVE_Falling);
    Movement->UpdateComponentVelocity();
    UPrimitiveComponent* Base = GetMovementBase();
    if (!Base && bHasFloor)
        Base = FloorHit.GetComponent();
    FMovementBaseInterfaceData BasedSurface(Base);
    Pilot->SetBase(&BasedSurface, GetMovementBaseBoneName());
}

void AStarshatterWarsCharacter::UpdateOrionMover()
{
    const bool bEnabled = OrionMoverEnabled.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("OrionMover"));
    const bool bEligible = bEnabled && bUseOrionWalkCamera && GetWorld()->IsGameWorld()
        && IsPlayerControlled() && IsLocallyControlled() && GetNetMode() == NM_Standalone
        && GetActivePoseAction().IsNone() && GetCharacterMovement()->MovementMode != MOVE_None;
    if (!bEligible)
    {
        StopOrionMover();
        return;
    }

    if (!OrionMover && GetCharacterMovement()->IsMovingOnGround())
    {
        OrionMover = NewObject<UOrionMoverComponent>(this, NAME_None, RF_Transient);
        OrionMover->RegisterComponent();
        if (bOrionCrouchHeld)
            OrionMover->Crouch();
        GetCharacterMovement()->SetComponentTickEnabled(false);
    }
}

void AStarshatterWarsCharacter::StopOrionMover()
{
    if (OrionMover)
    {
        // UE 5.8 clears its backend reference in EndPlay, before UninitializeComponent
        // can tear down the standalone simulation. Stop its ticks before the blackboard goes away.
        if (auto* Backend = FindComponentByClass<UMoverStandaloneLiaisonComponent>();
            Backend && Backend->GetOuter() == OrionMover.Get())
            Backend->DestroyComponent();
        OrionMover->DestroyComponent();
        OrionMover = nullptr;
        GetCharacterMovement()->SetComponentTickEnabled(true);
    }
}

void AStarshatterWarsCharacter::ToggleOrionJetpack()
{
    if (!OrionMover || IsMoveInputIgnored() || !GetActivePoseAction().IsNone() || OrionMover->IsCrouching())
        return;
    if (!OrionMover->IsFlying() && !ActorHasTag(TEXT("JetpackEquipped")))
    {
        if (auto* PC = Cast<APlayerController>(GetController()))
            PC->ClientMessage(TEXT("No jetpack equipped."));
        return;
    }
    OrionMover->QueueNextMode(OrionMover->IsFlying() ? DefaultModeNames::Falling : DefaultModeNames::Flying);
}

void AStarshatterWarsCharacter::DodgeOrion()
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    const auto* PC = Cast<APlayerController>(GetController());
    if (PC && (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift))
        && !IsMoveInputIgnored() && GetActivePoseAction().IsNone())
    {
        auto* Door = Cast<APersonnelSlidingDoor>(ResolveOrionCabinInteraction());
        if (Door && !Door->EntryFeedback(*this).IsEmpty())
            return;
    }
#endif
    if (!OrionMover || !OrionMover->IsOnGround() || IsMoveInputIgnored() || OrionMover->IsCrouching() ||
        !GetActivePoseAction().IsNone() || GetWorld()->GetTimeSeconds() < OrionNextDodgeTime)
        return;
    FVector Direction = GetLastMovementInputVector().GetSafeNormal2D();
    if (Direction.IsNearlyZero())
        Direction = -GetActorForwardVector().GetSafeNormal2D();
    auto Step = MakeShared<FLayeredMove_LinearVelocity>();
    Step->Velocity = Direction * 620.;
    Step->DurationMs = 240.f;
    Step->MixMode = EMoveMixMode::OverrideVelocity;
    OrionMover->QueueLayeredMove(Step);
    OrionNextDodgeTime = GetWorld()->GetTimeSeconds() + .85;
}

void AStarshatterWarsCharacter::StartOrionCrouch()
{
    if (bOrionProne || !bUseOrionWalkCamera || !IsLocallyControlled() || IsMoveInputIgnored() || !GetActivePoseAction().IsNone())
        return;
    bOrionCrouchHeld = true;
    if (OrionMover)
    {
        OrionMover->Crouch();
        return;
    }

    GetCharacterMovement()->GetNavAgentPropertiesRef().bCanCrouch = true;
    GetCharacterMovement()->SetCrouchedHalfHeight(OrionLowHalfHeight);
    Crouch();
}

void AStarshatterWarsCharacter::StopOrionCrouch()
{
    if (bCrouchLatch || !bOrionCrouchHeld)
        return;
    bOrionCrouchHeld = false;
    if (OrionMover)
        OrionMover->UnCrouch();
    else
        UnCrouch();
}
void AStarshatterWarsCharacter::ToggleCrouchLatch()
{
    if (bOrionProne || IsMoveInputIgnored() || !GetActivePoseAction().IsNone()) return;
    bCrouchLatch = !bCrouchLatch;
    if (bCrouchLatch) StartOrionCrouch();
    else StopOrionCrouch();
}

void AStarshatterWarsCharacter::ToggleOrionProne()
{
    if (!OrionMover || !OrionMover->IsOnGround() || IsMoveInputIgnored() || !GetActivePoseAction().IsNone()) return;
    auto* Settings = OrionMover->FindSharedSettings_Mutable<UStanceSettings>();
    if (!Settings) return;
    const auto* Capsule = GetCapsuleComponent();
    const FVector Feet = GetActorLocation() - FVector::UpVector * Capsule->GetScaledCapsuleHalfHeight();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionProneClearance), false, this);
    if (bOrionProne)
    {
        const auto* DefaultCapsule = GetClass()->GetDefaultObject<ACharacter>()->GetCapsuleComponent();
        const float Half = DefaultCapsule->GetUnscaledCapsuleHalfHeight();
        if (GetWorld()->OverlapBlockingTestByChannel(Feet + FVector::UpVector * Half, FQuat::Identity,
            Capsule->GetCollisionObjectType(), FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(),Half), Query)) return;
        bOrionProne = false;
        Settings->CrouchHalfHeight = OrionLowHalfHeight;
        Settings->CrouchedEyeHeight = 29.f;
        OrionMover->UnCrouch();
        return;
    }
    if (OrionMover->IsCrouching() || bOrionCrouchHeld || GetVelocity().Size2D() > 5.) return;
    if (GetWorld()->OverlapBlockingTestByChannel(Feet + FVector::UpVector * 43., GetActorQuat(),
        Capsule->GetCollisionObjectType(), FCollisionShape::MakeBox(FVector(108,45,40)), Query)) return;
    Settings->CrouchHalfHeight = FMath::Max(45.f, Capsule->GetUnscaledCapsuleRadius());
    Settings->CrouchedEyeHeight = -13.f;
    bOrionProne = true;
    bSprintLatch = false;
    EndOrionSprint();
    OrionMover->Crouch();
}

// Mover owns the capsule and its velocity. Use the same physical contact for
// gait without replaying carrier motion or treating each floor tile as a lift.
double FOrionDeckMotion::Sample(const ACharacter& Walker, const FVector& Position, float Seconds)
{
    auto* Object = Walker.GetMovementBaseObject();
    const FName ContactBone = Walker.GetBasedMovement().BoneName;
    if (ContactBone.IsNone())
        if (auto* Component = Cast<USceneComponent>(Object))
            return SampleContact(Component, Position, Walker.GetActorRightVector(), Seconds);

    PreviousSupport.Reset();
    ShipFrame.Reset();
    SupportFrame.Reset();
    FVector Origin;
    FQuat Rotation;
    const auto* Support = Walker.GetMovementBaseInterfaceData();
    const bool bBased = Object && Support &&
        MovementBaseUtility::GetMovementBaseTransform(Support, ContactBone, Origin, Rotation);
    return Measure(bBased ? Object : nullptr, ContactBone,
        bBased ? FTransform(Rotation, Origin) : FTransform::Identity,
        Position, Walker.GetActorRightVector(), Seconds);
}

double FOrionDeckMotion::SampleContact(USceneComponent* Contact, const FVector& Position,
    const FVector& Right, double Dt)
{
    if (!Contact)
    {
        PreviousSupport.Reset();
        SupportFrame.Reset();
        ShipFrame.Reset();
        return Measure(nullptr,NAME_None,FTransform::Identity,Position,Right,Dt);
    }
    if (Contact != PreviousSupport.Get() || !SupportFrame.IsValid() || ShipFrame.IsStale())
    {
        USceneComponent* Lift = nullptr;
        USceneComponent* Ship = nullptr;
        for (auto* Parent = Contact; Parent; Parent = Parent->GetAttachParent())
        {
            if (Parent->ComponentHasTag(TEXT("OrionLiftFrame"))) Lift = Parent;
            if (Parent->ComponentHasTag(TEXT("OrionShipFrame"))) { Ship = Parent; break; }
        }
        auto* Next = Ship ? (Lift ? Lift : Ship) : Contact;
        auto* Old = SupportFrame.Get();
        // Crossing the cab threshold is a contact change on the same vessel.
        // Express the previous footprint in the new frame at this instant.
        if (bReady && Ship && Ship == ShipFrame.Get() && Old && Old != Next && Base.Get()==Old)
        {
            const FVector Foot = Old->GetComponentTransform().TransformPositionNoScale(Last);
            Last = Next->GetComponentTransform().InverseTransformPositionNoScale(Foot);
            Base = Next;
            bHaveVelocity = false;
        }
        PreviousSupport = Contact;
        ShipFrame = Ship;
        SupportFrame = Next;
    }
    auto* Frame = SupportFrame.Get();
    return Measure(Frame, NAME_None, Frame->GetComponentTransform(), Position, Right, Dt);
}
