#include "../StarshatterWarsCharacter.h"

#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Camera/CameraTypes.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "../OrionCharacterMovement.h"

void AStarshatterWarsCharacter::SwitchOrionShoulder()
{
    if (bUseOrionWalkCamera && !bOrionFirstPerson && Controller && !Controller->IsLookInputIgnored() && GetActivePoseAction().IsNone())
        OrionShoulder = OrionShoulder > 0.f ? -35.f : 35.f;
}

void AStarshatterWarsCharacter::ZoomOrionIn()
{
    if (bUseOrionWalkCamera && !bOrionFirstPerson && Controller && !Controller->IsLookInputIgnored() && GetActivePoseAction().IsNone())
        OrionZoomDistance = FMath::Max(125.f, OrionZoomDistance - 25.f);
}

void AStarshatterWarsCharacter::ZoomOrionOut()
{
    if (bUseOrionWalkCamera && !bOrionFirstPerson && Controller && !Controller->IsLookInputIgnored() && GetActivePoseAction().IsNone())
        OrionZoomDistance = FMath::Min(400.f, OrionZoomDistance + 25.f);
}

void AStarshatterWarsCharacter::BeginOrionRearView()
{
    bOrionRearView = bUseOrionWalkCamera && !bOrionFirstPerson && Controller && !Controller->IsLookInputIgnored() && GetActivePoseAction().IsNone();
}

void AStarshatterWarsCharacter::EndOrionRearView()
{
    bOrionRearView = false;
}

void AStarshatterWarsCharacter::ToggleOrionPerspective()
{
    SetOrionFirstPerson(!bOrionFirstPerson);
}

void AStarshatterWarsCharacter::SetOrionFirstPerson(bool bEnabled)
{
    if (!bUseOrionWalkCamera)
        return;

    EndOrionRearView();
    OrionFollowPivot.Reset();
    bOrionFirstPerson = bEnabled;
    OrionCameraClearFraction = 1.0;
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
        Movement->SetCameraRelativeStrafing(bEnabled || bOrionThirdPersonStrafe);
    if (!bEnabled)
        SetOrionCloseView(false);
}

bool AStarshatterWarsCharacter::UsesOrionFirstPersonView() const
{
    return bUseOrionWalkCamera && bOrionFirstPerson && FollowCamera->IsActive() && !IsSleeping()
        && GetActivePoseAction().IsNone();
}

FVector AStarshatterWarsCharacter::GetPawnViewLocation() const
{
    if (!UsesOrionFirstPersonView())
        return Super::GetPawnViewLocation();

    // A stable eye point inside the swept capsule. An animated MetaHuman head
    // can lean beyond the capsule during turns or while stepping up.
    const auto* Capsule = GetCapsuleComponent();
    const double Clearance = FMath::Max(0.0, Capsule->GetScaledCapsuleHalfHeight() - 9.0);
    const double Height = FMath::Clamp(static_cast<double>(BaseEyeHeight), -Clearance, Clearance);
    return Capsule->GetComponentLocation() + GetActorUpVector() * Height;
}

bool AStarshatterWarsCharacter::BuildOrionFirstPersonView(FMinimalViewInfo& View)
{
    if (!UsesOrionFirstPersonView())
        return false;

    View.Location = GetPawnViewLocation();
    View.Rotation = CameraBoom->GetTargetRotation() + FreeLookOffset;
    View.Rotation.Roll += OrionLean * 9.;
    View.Location += GetActorRightVector() * (OrionLean * 15.);
    View.FOV = 90.f;
    View.PerspectiveNearClipPlane = 3.f;
    return true;
}

void AStarshatterWarsCharacter::ToggleOrionPrecisionWalk()
{
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()); bUseOrionWalkCamera && Movement)
        Movement->SetPrecisionWalk(!Movement->IsPrecisionWalk());
}

void AStarshatterWarsCharacter::BeginOrionSprint()
{
    if (!bOrionProne) bOrionSprintHeld = true;
}

void AStarshatterWarsCharacter::EndOrionSprint()
{
    bOrionSprintHeld = false;
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
        Movement->SetSprintInput(false);
}

void AStarshatterWarsCharacter::AdjustPaceUp()
{
    if (bUseOrionWalkCamera && !IsMoveInputIgnored())
        if (auto* Move = Cast<UOrionCharacterMovement>(GetCharacterMovement())) Move->StepPace(1);
}
void AStarshatterWarsCharacter::AdjustPaceDown()
{
    if (bUseOrionWalkCamera && !IsMoveInputIgnored())
        if (auto* Move = Cast<UOrionCharacterMovement>(GetCharacterMovement())) Move->StepPace(-1);
}
void AStarshatterWarsCharacter::ToggleSprintLatch()
{
    if (bOrionProne || IsMoveInputIgnored() || !GetActivePoseAction().IsNone()) return;
    bSprintLatch = !bSprintLatch;
    if (!bSprintLatch) EndOrionSprint();
}

void AStarshatterWarsCharacter::ResetGroundInput()
{
    bSprintLatch = bCrouchLatch = bFreeLook = bOrionRearView = false;
    StopOrionCrouch();
    EndOrionSprint();
    FreeLookOffset = FRotator::ZeroRotator;
    OrionLean = 0.f;
    OrionDeckMotion.bReady = false;
}

void AStarshatterWarsCharacter::UpdateGroundView(float DeltaTime)
{
    auto* PC = Cast<APlayerController>(Controller);
    const bool bAllowed = PC && !PC->IsLookInputIgnored() && GetActivePoseAction().IsNone() && !IsOrionActionMenuOpen();
    bFreeLook = bAllowed && PC->IsInputKeyDown(EKeys::LeftAlt);
    if (!bFreeLook) FreeLookOffset = FMath::RInterpTo(FreeLookOffset, FRotator::ZeroRotator, DeltaTime, 16.f);
    const float Input = bAllowed && !bOrionProne ?
        float(PC->IsInputKeyDown(EKeys::C)) - float(PC->IsInputKeyDown(EKeys::Z)) : 0.f;
    // Lean stays inside the capsule. Deck reactions are visual only.
    const float Reaction = bAllowed && !bOrionProne && OrionDeckMotion.bReady && GetCharacterMovement()->IsMovingOnGround()
        ? FMath::Clamp(float(-OrionDeckMotion.SideLoad / 4000.), -.22f, .22f) : 0.f;
    OrionLean = FMath::FInterpTo(OrionLean, FMath::Clamp(Input + Reaction, -1.f, 1.f), DeltaTime, 12.f);
}
