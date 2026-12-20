#include "OrionDutyCrew.h"
#include "OrionPilotWardrobeComponent.h"
#include "Engine/StaticMesh.h"
#include "NpcPilotCharacter.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "Misc/PackageName.h"

OrionDutyCrew::FCommandOutfit::FCommandOutfit(EBridgeKit Kit, bool bFemale, int32 Rank)
{
    Grade = Rank;
    bMarakan = Kit == EBridgeKit::Marakan;
    const FString Body = bFemale ? TEXT("Zuri") : TEXT("Pilot");
    const FString Faction = Kit == EBridgeKit::Marakan ? TEXT("Marakan") : TEXT("Alliance");
    const auto Path = [](const FString& Name)
    {
        return FSoftObjectPath(TEXT("/Game/OrionWardrobe/FlightSuits/") + Name + TEXT(".") + Name);
    };
    const FString Prefix = FString(bMarakan ? TEXT("SKM_Marakan_") : TEXT("SKM_")) + Body;
    Plate = Path(Prefix + TEXT("_NamePlate"));
    if (Rank >= 0 && Rank <= 10)
        Pins = Path(Prefix + FString::Printf(TEXT("_Rank%X"), static_cast<uint32>(Rank)));
    Suit = Path(TEXT("SKM_") + Body + TEXT("_Duty"));
    Boots = Path(TEXT("SKM_") + Body + TEXT("_DutyBoots"));
    Material = Path(TEXT("MI_") + Faction + TEXT("_") + Body + TEXT("_Command"));
}

void OrionDutyCrew::ApplyDutySkin(USkeletalMeshComponent* Body)
{
    // The Fab body mask leaves only exposed skin. Use the wearer's own baked textures.
    const FString SkinPath = FPackageName::GetLongPackagePath(Body->GetSkeletalMeshAsset()->GetOutermost()->GetName())
        + TEXT("/Baked/T_Body_");
    auto* Skin = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/OrionWardrobe/Equipment/M_OrionDutySkin"));
    auto* Albedo = LoadObject<UTexture2D>(nullptr, *(SkinPath + TEXT("BC")));
    auto* Normal = LoadObject<UTexture2D>(nullptr, *(SkinPath + TEXT("N")));
    if (Skin && Albedo && Normal)
    {
        auto* Instance = Body->CreateDynamicMaterialInstance(0, Skin);
        Instance->SetTextureParameterValue(TEXT("DutyBC"), Albedo);
        Instance->SetTextureParameterValue(TEXT("DutyN"), Normal);
    }
    Body->SetVisibility(true);
}

static USkeletalMeshComponent* DressStationCrew(AActor& Actor, bool bGreen, const OrionDutyCrew::FCommandOutfit* Command, const TCHAR* CrewName = nullptr)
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

    const TCHAR* Names[] = {Command ? TEXT("Command") : TEXT("Shirt_Combat"), Command ? TEXT("CommandRank") : TEXT("Pants_Cargo"), TEXT("OrionDutyBoots"), TEXT("NamePlate")};
    USkeletalMesh* Meshes[4] = {};
    UMaterialInterface* Materials[4] = {};
    if (Command)
    {
        Meshes[0] = Cast<USkeletalMesh>(Command->Suit.ResolveObject());
        if (Command->Pins.IsValid())
        {
            Meshes[1] = Cast<USkeletalMesh>(Command->Pins.ResolveObject());
            if (!Meshes[1] || Meshes[1]->GetSkeleton()!=Body->GetSkeletalMeshAsset()->GetSkeleton()) return nullptr;
        }
        if (Command->Plate.IsValid())
        {
            Meshes[3] = Cast<USkeletalMesh>(Command->Plate.ResolveObject());
            if (!Meshes[3] || Meshes[3]->GetSkeleton()!=Body->GetSkeletalMeshAsset()->GetSkeleton()) return nullptr;
        }
        Meshes[2] = Cast<USkeletalMesh>(Command->Boots.ResolveObject());
        Materials[0] = Cast<UMaterialInterface>(Command->Material.ResolveObject());
        if (!Meshes[0] || !Meshes[2] || !Materials[0] ||
            Meshes[0]->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton() ||
            Meshes[2]->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton())
            return nullptr;
    }
    else for (int32 I = 0; I < 3; ++I)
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
    OrionDutyCrew::ApplyDutySkin(Body);
    if (auto* Tape = FindObjectFast<USceneComponent>(&Actor, TEXT("PilotNameTape")))
        Tape->SetVisibility(false);
    for (int32 I = 0; I < 4; ++I)
    {
        if (!Meshes[I]) continue;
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
        if (I == 3 && CrewName) Materials[I] = OrionDutyCrew::Engrave(&Actor, Garment->GetMaterial(0), Command->Grade, CrewName, Command->bMarakan);
        if (Materials[I]) Garment->SetMaterial(0, Materials[I]);
    }
    return Body;
}

USkeletalMeshComponent* OrionDutyCrew::Dress(AActor& Actor, bool bGreen)
{
    return DressStationCrew(Actor, bGreen, nullptr);
}

static USkeletalMeshComponent* DressForBay(AActor& Person, OrionDeckRoles::EJob Job)
{
    auto* Body = FindObjectFast<USkeletalMeshComponent>(&Person, TEXT("Body"));
    auto* Face = FindObjectFast<USkeletalMeshComponent>(&Person, TEXT("Face"));
    if (!Body || !Face) return nullptr;
    const FString Path = TEXT("/Game/OrionWardrobe/Equipment/");
    auto* Suit = LoadObject<USkeletalMesh>(nullptr, *(Path + TEXT("SKM_OrionFlightArmorBody")));
    auto* Boots = LoadObject<USkeletalMesh>(nullptr, *(Path + TEXT("SKM_OrionFlightBoots")));
    auto* Helmet = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/OrionWardrobe/FlightSuits/SM_Pilot_PressureHelmet.SM_Pilot_PressureHelmet"));
    auto* Material = LoadObject<UMaterialInterface>(nullptr,
        *(Path + TEXT("M_OrionFlightArmor") + OrionDeckRoles::For(Job).Colour));
    auto* Liner = LoadObject<UMaterialInterface>(nullptr, *(Path + TEXT("M_OrionFlightArmorBlack")));
    if (!Material || !Suit || !Boots || !Helmet || !Liner) return nullptr;
    // The modular shell leaves the waist and joints open over the MetaHuman body.
    for (int32 Slot = 0; Slot < Body->GetNumMaterials(); ++Slot)
        Body->SetMaterial(Slot, Liner);
    Body->SetVisibility(true);
    auto* Gear = NewObject<UOrionPilotWardrobeComponent>(&Person);
    Person.AddInstanceComponent(Gear);
    Gear->RegisterComponent();
    Gear->BindPoseSource(Body);
    if (!Gear->SetGarment(EOrionPilotGarment::FlightArmor, Suit) ||
        !Gear->SetGarment(EOrionPilotGarment::Boots, Boots) ||
        !Gear->SetWornHelmetMesh(Helmet, Face)) return nullptr;
    Gear->SetGarmentMaterial(EOrionPilotGarment::FlightArmor, Material);
    TInlineComponentArray<USkeletalMeshComponent*> Parts(&Person);
    for (auto* Part : Parts)
        if (Part->GetSkeletalMeshAsset() && Part->GetSkeletalMeshAsset()->GetName().EndsWith(TEXT("_Outfits")))
            Part->SetVisibility(false);
    if (auto* Tape = FindObjectFast<USceneComponent>(&Person, TEXT("PilotNameTape")))
        Tape->SetVisibility(false);
    return Body;
}

USkeletalMeshComponent* OrionDutyCrew::Staff(USceneComponent& Frame, const FTransform& Local,
    const TCHAR* Name, const TCHAR* Pack, TOptional<OrionDeckRoles::EJob> Job, const FCommandOutfit* Command)
{
    auto* Type = LoadClass<ANpcPilotCharacter>(nullptr, *FString::Printf(
        TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_%s/BP_MH_OrionPilot_%s.BP_MH_OrionPilot_%s_C"), Name, Name, Name));
    auto* Source = !Pack ? LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/Mannequins/Meshes/SKM_Manny_Simple")) :
        LoadObject<USkeletalMesh>(nullptr, *FString::Printf(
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
    auto* Body = Driver ? (Job ? DressForBay(*Person, Job.GetValue()) : DressStationCrew(*Person, false, Command, Name)) : nullptr;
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
