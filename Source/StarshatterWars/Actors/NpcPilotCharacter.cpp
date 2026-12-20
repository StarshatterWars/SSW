#include "NpcPilotCharacter.h"
#include "OrionDuty.h"
#include "OrionArmorVariants.h"
#include "OrionNameTape.h"
#include "OrionDutyCrew.h"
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

namespace
{
    // Mateo's assembled flight outfit includes a fixed helmet. Keep the original
    // body and face drivers and replace only the outfit for his podium appearance.
    bool FitPodiumSuit(ANpcPilotCharacter& Pilot, USkeletalMeshComponent& Body)
    {
        const bool Red = Pilot.ActorHasTag(TEXT("Briefing.Marakan"));
        const auto Empire = Red ? EEMPIRE_NAME::Marakan : EEMPIRE_NAME::Terellian;
        using namespace OrionArmorVariants;
        USkeletalMesh* Pieces[] = {
            FlightAsset<USkeletalMesh>(Red ? TEXT("SKM_Marakan_Pilot_Flight") : TEXT("SKM_Alliance_Pilot_Flight")),
            FlightAsset<USkeletalMesh>(TEXT("SKM_Pilot_Boots")),
            FlightAsset<USkeletalMesh>(TEXT("SKM_Pilot_Gloves"))
        };
        auto* Finish = FlightAsset<UMaterialInterface>(FlightMaterial(Empire,false));
        if (!Finish) return false;
        for (const auto* Piece : Pieces)
            if (!Piece || Piece->GetSkeleton()!=Body.GetSkeletalMeshAsset()->GetSkeleton()) return false;
        for (auto* Piece : Pieces)
        {
            auto* Part = NewObject<USkeletalMeshComponent>(&Pilot);
            Pilot.AddInstanceComponent(Part);
            Part->SetupAttachment(&Body);
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Part->SetSkeletalMeshAsset(Piece);
            if (Piece==Pieces[0]) Part->SetMaterial(0,Finish);
            Part->SetLeaderPoseComponent(&Body);
            Part->RegisterComponent();
        }
        const auto FitInsignia = [&](const TCHAR* Asset, UMaterialInterface* Material)
        {
            auto* Cloth = FlightAsset<USkeletalMesh>(Asset);
            if (!Cloth || !Material || Cloth->GetSkeleton()!=Body.GetSkeletalMeshAsset()->GetSkeleton()) return false;
            auto* Part = NewObject<USkeletalMeshComponent>(&Pilot);
            Pilot.AddInstanceComponent(Part);
            Part->SetupAttachment(&Body);
            Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Part->SetSkeletalMeshAsset(Cloth);
            Part->SetMaterial(0,Material);
            Part->SetLeaderPoseComponent(&Body);
            Part->RegisterComponent();
            return true;
        };
        const FString Label = ResolveOrionNpcPilotName(Pilot.Callsign).ToString();
        auto* Tape = FlightAsset<UMaterialInterface>(TEXT("MI_NameTape"));
        const bool Named = FitInsignia(Red ? TEXT("SKM_Pilot_NameTape") : TEXT("SKM_Alliance_Pilot_NameTape"),
            PrintOrionNameTape(&Pilot,Tape,Label));
        const FString Badge = SquadronMaterial(ResolveOrionNpcSquadron(Pilot.Callsign),Empire);
        const bool Patched = !Badge.IsEmpty() && FitInsignia(Red ? TEXT("SKM_Pilot_Squadron") : TEXT("SKM_Alliance_Pilot_Squadron"),
            FlightAsset<UMaterialInterface>(Badge));
        UE_LOG(LogTemp,Display,TEXT("Podium insignia %s tape=%d patch=%d"),*Pilot.Callsign.ToString(),Named,Patched);
        Body.VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Body.SetVisibility(false);
        return true;
    }
}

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
    if (ActorHasTag(TEXT("Briefing.Presenter")))
    {
        if (bFullFlightSuit)
        {
            for (auto* Part : Meshes)
                if (Part->GetSkeletalMeshAsset() && Part->GetSkeletalMeshAsset()->GetFName()==TEXT("MH_OrionPilot_Mateo_Outfits"))
                {
                    Part->SetVisibility(false);
                    Part->SetHiddenInGame(true);
                }
            if (!FitPodiumSuit(*this,Body)) OrionDutyCrew::Dress(*this,false);
        }
        TInlineComponentArray<USceneComponent*> Parts;
        GetComponents(Parts,true);
        for (auto* Part : Parts)
        {
            if (Part->GetName().Contains(TEXT("Helmet")))
            {
                Part->SetHiddenInGame(true);
                Part->SetVisibility(false);
            }
            else if (bFullFlightSuit && OrionPilotAppearance::IsScalpHair(*Part))
            {
                Part->SetHiddenInGame(false);
                Part->SetVisibility(true);
            }
        }
        UE_LOG(LogTemp,Display,TEXT("Orion podium presenter %s helmet off, replaced combined outfit=%d"), *Callsign.ToString(), bFullFlightSuit);
    }
    else if (bFullFlightSuit)
    {
        // The assembled flight helmet hides the scalp outside briefings.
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

    // A world-space text label slides across the chest in the briefing camera.
    if (ActorHasTag(TEXT("Briefing.Presenter"))) return;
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
