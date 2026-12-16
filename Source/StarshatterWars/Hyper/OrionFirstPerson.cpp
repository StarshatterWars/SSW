#include "../StarshatterWarsCharacter.h"

#include "Camera/CameraComponent.h"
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
    View.Rotation = CameraBoom->GetTargetRotation();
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
    bOrionSprintHeld = true;
}

void AStarshatterWarsCharacter::EndOrionSprint()
{
    bOrionSprintHeld = false;
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
        Movement->SetSprintInput(false);
}
