#include "SSWCharacterActor.h"

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "TimerManager.h"

#include "OrionCharacterMovement.h"

ASSWCharacterActor::ASSWCharacterActor(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UOrionCharacterMovement>(CharacterMovementComponentName))
{
}

void ASSWCharacterActor::BeginPlay()
{
    Super::BeginPlay();
    if (!OutfitTintMaterialSlot.IsNone())
    {
        TInlineComponentArray<UMeshComponent*> Meshes(this);
        for (UMeshComponent* OutfitComponent : Meshes)
            ApplyOutfitTint(OutfitComponent);
    }
}

bool ASSWCharacterActor::ApplyOutfitTint(UMeshComponent* GarmentMesh) const
{
    return GarmentMesh && ApplyOutfitTintToMesh(*GarmentMesh, OutfitTint);
}

bool ASSWCharacterActor::ApplyOutfitTintToMesh(UMeshComponent& Garment, FLinearColor Tint) const
{
    if (OutfitTintParameter.IsNone())
        return false;

    const bool bSpecificSlot = !OutfitTintMaterialSlot.IsNone();
    const int32 Slot = bSpecificSlot ? Garment.GetMaterialIndex(OutfitTintMaterialSlot) : 0;
    if (Slot == INDEX_NONE)
        return false;

    bool bApplied = false;
    const int32 End = bSpecificSlot ? Slot + 1 : Garment.GetNumMaterials();
    const FHashedMaterialParameterInfo Parameter(OutfitTintParameter);
    for (int32 Index = Slot; Index < End; ++Index)
    {
        UMaterialInterface* Material = Garment.GetMaterial(Index);
        FLinearColor Previous;
        if (!Material || !Material->GetVectorParameterValue(Parameter, Previous))
            continue;

        auto* Instance = Cast<UMaterialInstanceDynamic>(Material);
        if (!Instance)
            Instance = Garment.CreateDynamicMaterialInstance(Index);
        if (Instance)
        {
            Instance->SetVectorParameterValue(OutfitTintParameter, Tint);
            bApplied = true;
        }
    }
    return bApplied;
}

bool ASSWCharacterActor::TryPlayAnimationAction(FName Action, UAnimSequence* Animation, bool bSeated)
{
    auto* Body = GetMesh();
    const USkeletalMesh* BodyMesh = Body->GetSkeletalMeshAsset();
    if (Action.IsNone() || !Animation || !BodyMesh || Animation->GetPlayLength() <= 0.f
        || Animation->GetSkeleton() != BodyMesh->GetSkeleton()
        || GetWorldTimerManager().IsTimerActive(AnimationActionTimer))
        return false;

    if (bSeated)
    {
        if (ActivePoseAction != TEXT("Sit") || !ActivePoseAnimation)
            return false;
        Body->PlayAnimation(Animation, false);
        GetWorldTimerManager().SetTimer(AnimationActionTimer, FTimerDelegate::CreateWeakLambda(this, [this]
        {
            if (ActivePoseAction == TEXT("Sit") && ActivePoseAnimation)
                GetMesh()->PlayAnimation(ActivePoseAnimation, false);
        }), Animation->GetPlayLength(), false);
        return true;
    }

    if (!GetCharacterMovement()->IsMovingOnGround()
        || !BeginPoseAction(Action, Animation, Body->GetComponentTransform()))
        return false;
    GetWorldTimerManager().SetTimer(AnimationActionTimer, this, &ASSWCharacterActor::EndPoseAction,
        Animation->GetPlayLength(), false);
    return true;
}

bool ASSWCharacterActor::BeginPoseAction(FName Action, UAnimSequence* Animation,
                                         const FTransform& MeshAnchor, bool bLoop, float StartTime)
{
    auto* Body = GetMesh();
    auto* Movement = GetCharacterMovement();
    if (Action.IsNone() || !ActivePoseAction.IsNone() || !Animation || !Body->GetSkeletalMeshAsset()
        || Animation->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton())
        return false;

    CancelEmote();
    ActivePoseAction = Action;
    ActivePoseAnimation = Animation;
    SavedMeshTransform = Body->GetRelativeTransform();
    SavedMovementMode = Movement->MovementMode;
    SavedCustomMovementMode = Movement->CustomMovementMode;
    SavedAnimationMode = Body->GetAnimationMode();
    Movement->StopMovementImmediately();
    Movement->DisableMovement();
    // The pawn capsule and camera stay on the clear floor beside the prop.
    Body->SetWorldLocationAndRotation(MeshAnchor.GetLocation(), MeshAnchor.GetRotation(), false, nullptr, ETeleportType::TeleportPhysics);
    Body->PlayAnimation(Animation, bLoop && Action != TEXT("Sleep"));
    if (StartTime > 0.f)
        if (auto* Player = Body->GetSingleNodeInstance())
            Player->SetPosition(FMath::Min(StartTime, Animation->GetPlayLength()), false);
    return true;
}

void ASSWCharacterActor::EndPoseAction()
{
    GetWorldTimerManager().ClearTimer(AnimationActionTimer);
    if (ActivePoseAction.IsNone())
        return;

    ActivePoseAction = NAME_None;
    ActivePoseAnimation = nullptr;
    GetMesh()->SetRelativeTransform(SavedMeshTransform);
    GetMesh()->SetAnimationMode(static_cast<EAnimationMode::Type>(SavedAnimationMode));
    GetCharacterMovement()->SetMovementMode(static_cast<EMovementMode>(SavedMovementMode),
                                             SavedCustomMovementMode);
}

void ASSWCharacterActor::UnPossessed()
{
    CancelEmote();
    EndPoseAction();
    Super::UnPossessed();
}

bool ASSWCharacterActor::TryPlayEmote(FName EmoteId)
{
    if (EmoteId.IsNone() || !ActiveEmote.IsNone() || !ActivePoseAction.IsNone()
        || !GetCharacterMovement()->IsMovingOnGround())
        return false;

    const auto* Emote = Emotes.FindByPredicate([EmoteId](const FStarshatterEmote& Entry)
    {
        return Entry.Id == EmoteId;
    });
    auto* AnimInstance = GetMesh()->GetAnimInstance();
    const auto* Body = GetMesh()->GetSkeletalMeshAsset();
    if (!Emote || !Emote->Montage || !AnimInstance || !Body
        || Emote->Montage->GetSkeleton() != Body->GetSkeleton()
        || AnimInstance->IsAnyMontagePlaying())
        return false;

    if (AnimInstance->Montage_Play(Emote->Montage) <= 0.f)
        return false;

    ActiveEmote = EmoteId;
    ActiveEmoteMontage = Emote->Montage;
    FOnMontageEnded OnEnded;
    OnEnded.BindUObject(this, &ASSWCharacterActor::HandleEmoteEnded);
    AnimInstance->Montage_SetEndDelegate(OnEnded, ActiveEmoteMontage);
    OnEmoteChanged.Broadcast(EmoteId, true);
    return true;
}

void ASSWCharacterActor::CancelEmote()
{
    if (!ActiveEmoteMontage)
        return;

    const FName Cancelled = ActiveEmote;
    UAnimMontage* Montage = ActiveEmoteMontage;
    ActiveEmote = NAME_None;
    ActiveEmoteMontage = nullptr;
    if (auto* AnimInstance = GetMesh()->GetAnimInstance())
        AnimInstance->Montage_Stop(.15f, Montage);

    OnEmoteChanged.Broadcast(Cancelled, false);
}

void ASSWCharacterActor::HandleEmoteEnded(UAnimMontage* Montage, bool)
{
    if (Montage != ActiveEmoteMontage)
        return;

    const FName Finished = ActiveEmote;
    ActiveEmote = NAME_None;
    ActiveEmoteMontage = nullptr;
    OnEmoteChanged.Broadcast(Finished, false);
}

void ASSWCharacterActor::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(AnimationActionTimer);
    CancelEmote();
    Super::EndPlay(Reason);
}
