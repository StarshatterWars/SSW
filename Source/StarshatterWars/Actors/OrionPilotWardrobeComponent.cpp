#include "OrionPilotWardrobeComponent.h"

#include "Components/SkeletalMeshComponent.h"
#include "AnimationRuntime.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/Actor.h"
#include "OrionPilotAppearance.h"

void UOrionPilotWardrobeComponent::BindPoseSource(USkeletalMeshComponent* Body)
{
    if (PoseSource == Body)
        return;

    for (const auto& Garment : Garments)
        Garment.Value->DestroyComponent();
    Garments.Reset();
    RestoreScalpHair();
    if (CarriedHelmet)
    {
        CarriedHelmet->DestroyComponent();
        CarriedHelmet = nullptr;
    }
    if (WornHelmet)
    {
        WornHelmet->DestroyComponent();
        WornHelmet = nullptr;
    }
    PoseSource = Body;
    HelmetState = EOrionPilotHelmetState::Stowed;
}

bool UOrionPilotWardrobeComponent::SetGarment(EOrionPilotGarment Slot, USkeletalMesh* Mesh)
{
    if (!Mesh)
    {
        TObjectPtr<USkeletalMeshComponent> Removed;
        if (Garments.RemoveAndCopyValue(Slot, Removed))
            Removed->DestroyComponent();
        if (Slot == EOrionPilotGarment::Helmet && HelmetState == EOrionPilotHelmetState::Worn)
            SetHelmetState(EOrionPilotHelmetState::Stowed);
        return true;
    }

    USkeletalMesh* BodyMesh = IsValid(PoseSource) ? PoseSource->GetSkeletalMeshAsset() : nullptr;
    if (!BodyMesh || !BodyMesh->GetSkeleton() || BodyMesh->GetSkeleton() != Mesh->GetSkeleton() || !GetOwner())
        return false;

    auto& Part = Garments.FindOrAdd(Slot);
    if (!Part)
    {
        Part = NewObject<USkeletalMeshComponent>(GetOwner());
        Part->SetupAttachment(PoseSource);
        Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Part->SetSkeletalMeshAsset(Mesh);
        Part->SetLeaderPoseComponent(PoseSource);
        Part->RegisterComponent();
    }
    else
    {
        Part->SetSkeletalMeshAsset(Mesh);
        Part->SetLeaderPoseComponent(PoseSource, true);
    }
    UpdateHelmetVisibility();
    return true;
}

void UOrionPilotWardrobeComponent::SetGarmentMaterial(EOrionPilotGarment Slot, UMaterialInterface* Material)
{
    if (auto* Part = Garments.Find(Slot))
        (*Part)->SetMaterial(0, Material);
}

bool UOrionPilotWardrobeComponent::SetWornHelmetMesh(UStaticMesh* Mesh, USkeletalMeshComponent* Face)
{
    constexpr const TCHAR* HeadBone = TEXT("head");
    const auto* FaceMesh = Face ? Face->GetSkeletalMeshAsset() : nullptr;
    const int32 BoneIndex = FaceMesh ? FaceMesh->GetRefSkeleton().FindBoneIndex(HeadBone) : INDEX_NONE;
    if (!Mesh || BoneIndex == INDEX_NONE || !GetOwner())
        return false;

    if (!WornHelmet)
    {
        WornHelmet = NewObject<UStaticMeshComponent>(GetOwner());
        WornHelmet->SetupAttachment(Face, HeadBone);
        WornHelmet->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        WornHelmet->SetStaticMesh(Mesh);
        // The fitted shell was exported in the face mesh's component space.
        // Convert it to head-bone space so face animation moves it rigidly.
        WornHelmet->SetRelativeTransform(FAnimationRuntime::GetComponentSpaceTransformRefPose(
            FaceMesh->GetRefSkeleton(), BoneIndex).Inverse());
        WornHelmet->RegisterComponent();
    }
    return SetHelmetState(EOrionPilotHelmetState::Worn);
}

bool UOrionPilotWardrobeComponent::SetHelmetState(EOrionPilotHelmetState State)
{
    if (State == EOrionPilotHelmetState::Worn && !WornHelmet && !Garments.Contains(EOrionPilotGarment::Helmet))
        return false;

    if (State == EOrionPilotHelmetState::Carried)
    {
        if (!IsValid(PoseSource) || !CarryHelmetMesh || !PoseSource->DoesSocketExist(CarrySocket) || !GetOwner())
            return false;

        if (!CarriedHelmet)
        {
            CarriedHelmet = NewObject<UStaticMeshComponent>(GetOwner());
            CarriedHelmet->SetupAttachment(PoseSource, CarrySocket);
            CarriedHelmet->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            CarriedHelmet->SetStaticMesh(CarryHelmetMesh);
            CarriedHelmet->SetRelativeTransform(CarryOffset);
            CarriedHelmet->RegisterComponent();
        }
        else
        {
            CarriedHelmet->AttachToComponent(PoseSource, FAttachmentTransformRules::KeepRelativeTransform, CarrySocket);
            CarriedHelmet->SetStaticMesh(CarryHelmetMesh);
            CarriedHelmet->SetRelativeTransform(CarryOffset);
        }
    }

    HelmetState = State;
    UpdateHelmetVisibility();
    return true;
}

void UOrionPilotWardrobeComponent::UpdateHelmetVisibility()
{
    if (const auto* Helmet = Garments.Find(EOrionPilotGarment::Helmet))
        (*Helmet)->SetVisibility(HelmetState == EOrionPilotHelmetState::Worn);
    if (WornHelmet)
        WornHelmet->SetVisibility(HelmetState == EOrionPilotHelmetState::Worn);
    if (CarriedHelmet)
        CarriedHelmet->SetVisibility(HelmetState == EOrionPilotHelmetState::Carried);

    if (HelmetState != EOrionPilotHelmetState::Worn)
    {
        RestoreScalpHair();
        return;
    }

    if (AActor* Appearance = IsValid(PoseSource) ? PoseSource->GetOwner() : nullptr)
    {
        TInlineComponentArray<USceneComponent*> Components;
        Appearance->GetComponents(Components, true);
        for (USceneComponent* Component : Components)
        {
            if (Component->IsVisible() && OrionPilotAppearance::IsScalpHair(*Component))
            {
                HiddenScalpHair.AddUnique(Component);
                Component->SetVisibility(false);
            }
        }
    }
}

void UOrionPilotWardrobeComponent::RestoreScalpHair()
{
    for (const auto& Entry : HiddenScalpHair)
        if (USceneComponent* Component = Entry.Get())
            Component->SetVisibility(true);
    HiddenScalpHair.Reset();
}

void UOrionPilotWardrobeComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    BindPoseSource(nullptr);
    Super::EndPlay(EndPlayReason);
}
