#include "NpcPilotCharacter.h"
#include "OrionDuty.h"
#include "../Util/OrionPilotAppearance.h"
#include "../OrionLocomotionAnimInstance.h"
#include "../OrionPilotRetargetAnimInstance.h"
#include "Retargeter/IKRetargeter.h"
#include "Engine/SkeletalMesh.h"
#include "Components/CapsuleComponent.h"

#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "OrionSortieBoard.h"

ANpcPilotCharacter::ANpcPilotCharacter()
{
    auto* Posting = CreateDefaultSubobject<UOrionDuty>(TEXT("PilotDuty"));
    Posting->Department = TEXT("Flight");
    Posting->Rank = 1;
    AutoPossessPlayer = EAutoReceiveInput::Disabled;
    AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
}

void ANpcPilotCharacter::BeginPlay()
{
    Super::BeginPlay();
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(this);
    USkeletalMeshComponent** BodyPart = Meshes.FindByPredicate([](const USkeletalMeshComponent* Part)
    {
        return Part->GetFName() == TEXT("Body") && Part->GetSkeletalMeshAsset();
    });
    if (!BodyPart)
    {
        UOrionLocomotionAnimInstance::Install(*GetMesh());
        return;
    }

    USkeletalMeshComponent& Body = **BodyPart;
    const bool bFullFlightSuit = Meshes.ContainsByPredicate([](const USkeletalMeshComponent* Part)
    {
        const USkeletalMesh* Mesh = Part->GetSkeletalMeshAsset();
        return Mesh && Mesh->GetFName() == TEXT("MH_OrionPilot_Mateo_Outfits") &&
            Part->IsVisible() && !Part->bHiddenInGame;
    });
    if (bFullFlightSuit)
    {
        // Mateo's NPC outfit includes the helmet. NPC briefing actors bypass
        // the player wardrobe, so suppress the scalp groom here as well.
        TInlineComponentArray<USceneComponent*> Parts;
        GetComponents(Parts, true);
        for (USceneComponent* Part : Parts)
        {
            if (OrionPilotAppearance::IsScalpHair(*Part))
            {
                Part->SetHiddenInGame(true);
                Part->SetVisibility(false);
                UE_LOG(LogTemp, Display, TEXT("Orion helmet hid Mateo scalp %s"), *Part->GetName());
            }
        }
        // Harbor's suit includes the gloves and boots. Keep the underlying
        // body driving the costume and separate face without drawing its skin.
        Body.VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Body.SetVisibility(false);
    }

    if (PresentationAnimation && Body.GetSkeletalMeshAsset()->GetSkeleton() == PresentationAnimation->GetSkeleton())
        Body.PlayAnimation(PresentationAnimation, true);
    else if (&Body == GetMesh())
        UOrionLocomotionAnimInstance::Install(Body);
    else if (!UOrionLocomotionAnimInstance::Install(Body))
    {
        static const TSoftObjectPtr<USkeletalMesh> Manny(FSoftObjectPath(
            TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny.SKM_Manny")));
        static const TSoftObjectPtr<UIKRetargeter> Retarget(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Animation/RTG_OrionMannyToPilot.RTG_OrionMannyToPilot")));
        auto* DriverMesh = Manny.LoadSynchronous();
        auto* Retargeter = Retarget.LoadSynchronous();
        if (DriverMesh && Retargeter)
        {
            auto* Driver = NewObject<USkeletalMeshComponent>(this, TEXT("OrionLocomotionDriver"));
            AddInstanceComponent(Driver);
            Driver->SetupAttachment(GetCapsuleComponent());
            Driver->SetSkeletalMeshAsset(DriverMesh);
            Driver->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Driver->SetVisibility(false);
            Driver->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            Driver->RegisterComponent();
            if (UOrionLocomotionAnimInstance::Install(*Driver))
            {
                Body.AddTickPrerequisiteComponent(Driver);
                Body.SetAnimInstanceClass(UOrionPilotRetargetAnimInstance::StaticClass());
                if (auto* Anim = Cast<UOrionPilotRetargetAnimInstance>(Body.GetAnimInstance()))
                    Anim->SetRetargetSource(Driver, Retargeter);
            }
        }
    }

    const FText Name = ResolveOrionNpcPilotName(Callsign);
    static const FName ChestBone(TEXT("spine_05"));
    if (Name.IsEmpty() || Body.GetBoneIndex(ChestBone) == INDEX_NONE)
        return;

    const FVector ChestPosition = Body.GetSocketTransform(ChestBone, RTS_Component).GetLocation();
    const FTransform TapeTransform(FRotator(0, 90, 0), ChestPosition + FVector(-9, 17, -3));
    auto* NameTape = NewObject<UTextRenderComponent>(this, TEXT("PilotNameTape"));
    AddInstanceComponent(NameTape);
    NameTape->SetupAttachment(&Body, ChestBone);
    NameTape->SetHorizontalAlignment(EHTA_Center);
    NameTape->SetVerticalAlignment(EVRTA_TextCenter);
    NameTape->SetWorldSize(2.8f);
    NameTape->SetTextRenderColor(FColor(216, 224, 225));
    NameTape->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    NameTape->SetText(Name);
    NameTape->RegisterComponent();
    NameTape->SetWorldTransform(TapeTransform * Body.GetComponentTransform());
}
