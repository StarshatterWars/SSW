#include "SSWCharacterActor.h"

#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/CharacterMovementComponent.h"

bool ASSWCharacterActor::BeginPoseAction(FName Action, UAnimSequence* Animation,
                                         const FTransform& MeshAnchor, bool bLoop)
{
    auto* Body = GetMesh();
    auto* Movement = GetCharacterMovement();
    if (Action.IsNone() || !ActivePoseAction.IsNone() || !Animation || !Body->GetSkeletalMeshAsset()
        || Animation->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton())
        return false;

    ActivePoseAction = Action;
    SavedMeshTransform = Body->GetRelativeTransform();
    SavedMovementMode = Movement->MovementMode;
    SavedCustomMovementMode = Movement->CustomMovementMode;
    SavedAnimationMode = Body->GetAnimationMode();
    Movement->StopMovementImmediately();
    Movement->DisableMovement();
    // The pawn capsule and camera stay on the clear floor beside the prop.
    Body->SetWorldLocationAndRotation(MeshAnchor.GetLocation(), MeshAnchor.GetRotation());
    Body->PlayAnimation(Animation, bLoop);
    return true;
}

void ASSWCharacterActor::EndPoseAction()
{
    if (ActivePoseAction.IsNone())
        return;

    ActivePoseAction = NAME_None;
    GetMesh()->SetRelativeTransform(SavedMeshTransform);
    GetMesh()->SetAnimationMode(static_cast<EAnimationMode::Type>(SavedAnimationMode));
    GetCharacterMovement()->SetMovementMode(static_cast<EMovementMode>(SavedMovementMode),
                                             SavedCustomMovementMode);
}

void ASSWCharacterActor::UnPossessed()
{
    EndPoseAction();
    Super::UnPossessed();
}
