#include "OrionDutyCrew.h"
#include "NpcPilotCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Misc/PackageName.h"

USkeletalMeshComponent* OrionDutyCrew::Dress(AActor& Actor, bool bGreen)
{
    TInlineComponentArray<USkeletalMeshComponent*> Parts(&Actor);
    auto** Found = Parts.FindByPredicate([](const USkeletalMeshComponent* Part)
    {
        return Part->GetFName() == TEXT("Body") && Part->GetSkeletalMeshAsset();
    });
    if (!Found) return nullptr;
    auto* Body = *Found;
    const TCHAR* Colour = bGreen ? TEXT("Green") : TEXT("Blue");
    const FString Equipment = TEXT("/Game/OrionWardrobe/Equipment/");

    const TCHAR* Names[] = {TEXT("Shirt_Combat"), TEXT("Pants_Cargo"), TEXT("OrionDutyBoots")};
    USkeletalMesh* Meshes[3];
    UMaterialInterface* Materials[3] = {};
    for (int32 I = 0; I < 3; ++I)
    {
        const FString Path = I == 0 ? Equipment + TEXT("SKM_OrionCrewShirt") :
            I == 1 ? Equipment + TEXT("SKM_OrionCrewPants") : Equipment + TEXT("SKM_OrionDutyBoots");
        Meshes[I] = LoadObject<USkeletalMesh>(nullptr, *Path);
        if (!Meshes[I]) return nullptr;
        if (I == 2) continue;
        Materials[I] = LoadObject<UMaterialInterface>(nullptr,
            *(Equipment + TEXT("M_Orion_") + Names[I] + TEXT("_") + Colour));
        if (!Materials[I]) return nullptr;
    }
    for (auto* Part : Parts)
        if (Part->GetSkeletalMeshAsset() && Part->GetSkeletalMeshAsset()->GetName().EndsWith(TEXT("_Outfits")))
            Part->SetVisibility(false);
    // The Fab body mask leaves only exposed skin. Use the wearer's own baked textures.
    const FString SkinPath = FPackageName::GetLongPackagePath(Body->GetSkeletalMeshAsset()->GetOutermost()->GetName())
        + TEXT("/Baked/T_Body_");
    auto* Skin = LoadObject<UMaterialInterface>(nullptr, *(Equipment + TEXT("M_OrionDutySkin")));
    auto* Albedo = LoadObject<UTexture2D>(nullptr, *(SkinPath + TEXT("BC")));
    auto* Normal = LoadObject<UTexture2D>(nullptr, *(SkinPath + TEXT("N")));
    if (Skin && Albedo && Normal)
    {
        auto* Instance = Body->CreateDynamicMaterialInstance(0, Skin);
        Instance->SetTextureParameterValue(TEXT("DutyBC"), Albedo);
        Instance->SetTextureParameterValue(TEXT("DutyN"), Normal);
    }
    Body->SetVisibility(true);
    if (auto* Tape = FindObjectFast<USceneComponent>(&Actor, TEXT("PilotNameTape")))
        Tape->SetVisibility(false);
    for (int32 I = 0; I < 3; ++I)
    {
        const FName Label(*(FString(TEXT("Crew_")) + Names[I]));
        auto* Garment = FindObjectFast<USkeletalMeshComponent>(&Actor, Label);
        if (!Garment)
        {
            Garment = NewObject<USkeletalMeshComponent>(&Actor, Label);
            Actor.AddInstanceComponent(Garment);
            Garment->SetupAttachment(Body);
            Garment->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Garment->SetSkeletalMeshAsset(Meshes[I]);
            Garment->SetLeaderPoseComponent(Body);
            Garment->RegisterComponent();
        }
        if (Materials[I]) Garment->SetMaterial(0, Materials[I]);
    }
    return Body;
}

USkeletalMeshComponent* OrionDutyCrew::Staff(USceneComponent& Frame, const FTransform& Local,
    const TCHAR* Name, const TCHAR* Pack, bool bGreen)
{
    auto* Type = LoadClass<ANpcPilotCharacter>(nullptr, *FString::Printf(
        TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s.BP_MH_OrionPilot_%s_C"), Name, Name, Name));
    auto* Source = LoadObject<USkeletalMesh>(nullptr, *FString::Printf(
        TEXT("/Game/%s/Demo/Characters/Mannequins/Meshes/SKM_Manny_Simple"), Pack));
    if (!Type || !Source) return nullptr;

    const FTransform Pose = Local * Frame.GetComponentTransform();
    FActorSpawnParameters Params;
    Params.Owner = Frame.GetOwner();
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bDeferConstruction = true;
    auto* Person = Frame.GetWorld()->SpawnActor<ANpcPilotCharacter>(Type, Pose, Params);
    if (!Person) return nullptr;
    Person->AutoPossessAI = EAutoPossessAI::Disabled;
    Person->SetActorEnableCollision(false);
    Person->FinishSpawning(Pose);
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
    if (Frame.GetWorld()->WorldType == EWorldType::EditorPreview && !Person->HasActorBegunPlay())
        Person->DispatchBeginPlay();
#endif
    Person->GetCharacterMovement()->DisableMovement();
    Person->GetCharacterMovement()->SetComponentTickEnabled(false);
    Person->AttachToComponent(&Frame, FAttachmentTransformRules::KeepWorldTransform);
    Person->SetActorRelativeTransform(Local, false, nullptr, ETeleportType::TeleportPhysics);
    auto* Driver = FindObjectFast<USkeletalMeshComponent>(Person, TEXT("OrionLocomotionDriver"));
    auto* Body = Driver ? Dress(*Person, bGreen) : nullptr;
    if (Body)
    {
        // Authored station marks are feet, +X forward. Manny's clips face +Y.
        const FTransform BodyInActor = Body->GetComponentTransform().GetRelativeTransform(Person->GetActorTransform());
        const FTransform Facing(FRotator(0, -90, 0));
        Person->SetActorRelativeTransform(BodyInActor.Inverse() * Facing * Local, false, nullptr, ETeleportType::TeleportPhysics);
        Driver->SetSkeletalMeshAsset(Source);
        return Driver;
    }
    Person->Destroy();
    return nullptr;
}
