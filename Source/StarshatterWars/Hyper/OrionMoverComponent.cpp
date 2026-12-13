#include "OrionMoverComponent.h"

#include "../OrionCharacterMovement.h"
#include "../StarshatterWarsCharacter.h"
#include "Backends/MoverStandaloneLiaison.h"
#include "DefaultMovementSet/Settings/CommonLegacyMovementSettings.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MoverDataModelTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
TAutoConsoleVariable<int32> OrionMoverEnabled(TEXT("ssw.Orion.Mover"), 0,
    TEXT("Use the native Mover backend for local Orion on-foot movement."));
}

UOrionMoverComponent::UOrionMoverComponent()
{
    BackendClass = UMoverStandaloneLiaisonComponent::StaticClass();
}

void UOrionMoverComponent::BeginPlay()
{
    Super::BeginPlay();
    OnPostFinalize.AddDynamic(this, &UOrionMoverComponent::MirrorCharacterState);
}

void UOrionMoverComponent::ProduceInput(int32 DeltaTimeMS, FMoverInputCmdContext* Cmd)
{
    Super::ProduceInput(DeltaTimeMS, Cmd);
    auto* Pilot = Cast<AStarshatterWarsCharacter>(GetOwner());
    if (!Pilot || !Cmd)
        return;

    auto& Inputs = Cmd->InputCollection.FindOrAddMutableDataByType<FCharacterDefaultInputs>();
    const FVector Direction = Pilot->ConsumeMovementInputVector().GetClampedToMaxSize(1.0);
    Inputs.SetMoveInput(EMoveInputType::DirectionalIntent, Direction);
    Inputs.ControlRotation = Pilot->GetControlRotation();

    const auto* Movement = Pilot->GetCharacterMovement();
    Inputs.OrientationIntent = Movement->bUseControllerDesiredRotation
        ? Inputs.ControlRotation.Vector().GetSafeNormal2D() : Direction.GetSafeNormal2D();
    Inputs.bIsJumpPressed = Pilot->bPressedJump;
    Inputs.bIsJumpJustPressed = Inputs.bIsJumpPressed && !bPreviousJump;
    bPreviousJump = Inputs.bIsJumpPressed;

    if (auto* Settings = FindSharedSettings_Mutable<UCommonLegacyMovementSettings>())
    {
        Settings->MaxSpeed = Movement->GetMaxSpeed();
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
    Movement->SetMovementMode(bGrounded ? MOVE_Walking : MOVE_Falling);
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
        OrionMover->DestroyComponent();
        OrionMover = nullptr;
        GetCharacterMovement()->SetComponentTickEnabled(true);
    }
}

void AStarshatterWarsCharacter::StartOrionCrouch()
{
    if (!bUseOrionWalkCamera || !IsLocallyControlled() || IsMoveInputIgnored() || !GetActivePoseAction().IsNone())
        return;
    bOrionCrouchHeld = true;
    if (OrionMover)
    {
        OrionMover->Crouch();
        return;
    }

    GetCharacterMovement()->GetNavAgentPropertiesRef().bCanCrouch = true;
    GetCharacterMovement()->SetCrouchedHalfHeight(55.f);
    Crouch();
}

void AStarshatterWarsCharacter::StopOrionCrouch()
{
    if (!bOrionCrouchHeld)
        return;
    bOrionCrouchHeld = false;
    if (OrionMover)
        OrionMover->UnCrouch();
    else
        UnCrouch();
}