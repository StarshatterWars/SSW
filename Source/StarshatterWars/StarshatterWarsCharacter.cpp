// Copyright Epic Games, Inc. All Rights Reserved.

#include "StarshatterWarsCharacter.h"
#include "SimElement.h"
#include "Misc/PackageName.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Mission/MissionUIStyle.h"
#include "HyperDamageComponent.h"
#include "Engine/Engine.h"
#include "HAL/PlatformMemoryHelpers.h"
#include "UObject/GarbageCollection.h"
#include "HyperHealthComponent.h"
#include "OrionPilotAppearance.h"
#include "TimerManager.h"
#include "OrionCharacterMovement.h"
#include "OrionLocomotionAnimInstance.h"
#include "FighterActor.h"
#include "SSWLadder.h"
#include "ZodiacShipActor.h"
#include "Actors/OrionMovingWalkway.h"
#include "Actors/OrionLaunchBayComponent.h"
#include "Actors/OrionDeckGuide.h"
#include "Util/SSWColorGrade.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimMontage.h"
#include "Animation/AnimSequence.h"
#include "Actors/OrionDoorIdentificationPanel.h"
#include "Actors/OrionCabinControl.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MissionBriefingDlg.h"
#include "OrionIslandElevator.h"
#include "OrionLiftActor.h"
#include "OrionCabinetDoorActor.h"
#include "PersonnelSlidingDoor.h"
#include "FlightPanelStyle.h"
#include "MissionUIStyle.h"
#include "OrionBedActor.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/ChildActorComponent.h"
#include "Components/TextRenderComponent.h"
#include "Materials/MaterialInterface.h"
#include "OrionPilotRetargetAnimInstance.h"
#include "OrionPilotWardrobeComponent.h"
#include "OrionArmorVariants.h"
#include "OrionNameTape.h"
#include "OrionDutyCrew.h"
#include "Game/AwardInfoRegistry.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionAnimationMenu.h"
#include "Actors/OrionWatch.h"
#include "Hyper/OrionMoverComponent.h"
#include "Retargeter/IKRetargeter.h"
#include "OrionShipActor.h"
#include "OrionReadyRoomTerminal.h"
#include "Actors/OrionRangeTarget.h"
#include "Actors/PinballMachineActor.h"
#include "Actors/OrionCasino.h"
#include "Actors/NPCTongitsActor.h"
#include "OrionTongitsPanel.h"
#include "Actors/OrionRangeScore.h"
#include "Ship.h"
#include "Sim.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Engine/LocalPlayer.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Engine/GameViewportClient.h"
#include "Util/PerformanceCapture.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "GameFramework/Controller.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputActionValue.h"

DEFINE_LOG_CATEGORY(LogTemplateCharacter);

namespace
{
    UAnimSequence* LoadOrionGaitClip(bool bStop, bool bJog);

    void BuildOrionWristControls(AActor& Pilot, USkeletalMeshComponent& Body)
    {
        const FName Wrist(TEXT("hand_l"));
        if (!Body.DoesSocketExist(Wrist))
            return;

        auto* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        auto* Housing = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Models/Orion/LaunchBay/TransferDoors/M_LaunchTransfer_OrionBlueGunmetalArmor.M_LaunchTransfer_OrionBlueGunmetalArmor"));
        auto* Lens = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Models/Orion/Corridors/M_OrionCeilingLens_Emissive.M_OrionCeilingLens_Emissive"));
        auto* Key = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Models/Orion/Hatches/M_OrionBrushedTitanium.M_OrionBrushedTitanium"));
        if (!Mesh || !Housing || !Lens || !Key)
            return;

        const auto AddPart = [&](FName Name, const FVector& Offset, const FVector& Size, UMaterialInterface* Material)
        {
            auto* Part = NewObject<UStaticMeshComponent>(&Pilot, Name);
            Part->SetupAttachment(&Body, Wrist);
            Part->SetStaticMesh(Mesh);
            Part->SetMaterial(0, Material);
            Part->SetCollisionProfileName(TEXT("NoCollision"));
            Part->SetCastShadow(false);
            Part->SetRelativeLocation(Offset);
            Part->SetRelativeScale3D(Size / 100.0);
            Pilot.AddInstanceComponent(Part);
            Part->RegisterComponent();
        };
        AddPart(TEXT("InformationWristHousing"), FVector(-5, 0, 5), FVector(8, 6, 2), Housing);
        AddPart(TEXT("InformationWristScreen"), FVector(-5.5, 0, 6.1), FVector(5, 4.5, 0.3), Lens);
        AddPart(TEXT("InformationWristTapKey"), FVector(-2, 0, 6.1), FVector(1, 3, 0.5), Key);
    }
}

UMaterialInterface* PrintOrionNameTape(UObject* Owner, UMaterialInterface* Material, const FString& Label, bool Plate, bool Black, bool Vinyl)
{
    if (Material && !Label.IsEmpty() && !IsRunningDedicatedServer())
    {
        // One texture per equipped tape. The skinned UVs carry the ink with the cloth.
        auto* Target = UKismetRenderingLibrary::CreateRenderTarget2D(Owner, Plate ? 1536 : 512, Plate ? 128 : 168,
            ETextureRenderTargetFormat::RTF_RGBA8, Vinyl ? FLinearColor::Black : Black ? FLinearColor(.021f,.017f,.019f) : Plate ? FLinearColor(.94f,.52f,.105f) : FLinearColor(.005f,.006f,.008f), false);
        if (!Target) return Material;
        Target->UpdateResourceImmediate(true);
        UCanvas* Canvas = nullptr;
        FVector2D Size;
        FDrawToRenderTargetContext Context;
        UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(Owner, Target, Canvas, Size, Context);
        if (Canvas)
        {
            if (!Plate && !Vinyl)
            {
                const FLinearColor Thread(.14f,.14f,.13f);
                for (float X=14; X<496; X+=14)
                    for (float Y : {11.f,157.f})
                        Canvas->K2_DrawLine({X,Y},{X+8,Y},2,Thread);
                for (float Y=17; Y<153; Y+=14)
                    for (float X : {11.f,501.f})
                        Canvas->K2_DrawLine({X,Y},{X,Y+8},2,Thread);
            }
            struct FOrionTapePrint : FCanvasTextItem
            {
                using FCanvasTextItem::FCanvasTextItem;
                FVector2D Extent() const { return GetTextSize(1.f); }
            };
            FOrionTapePrint Ink(FVector2D::ZeroVector, FText::FromString(Plate ? Label : Label.ToUpper()),
                MissionUIStyle::GetSerpentineFont(64), Vinyl ? FLinearColor::White : Plate ? FLinearColor(.031f,.016f,.004f) : FLinearColor(.81f,.79f,.68f));
            const FVector2D Bounds = Ink.Extent();
            const double Fit = FMath::Min((Plate ? 408. : 450.) / FMath::Max(1.,Bounds.X),(Plate ? 88. : Vinyl ? 96. : 110.) / FMath::Max(1.,Bounds.Y));
            Ink.Scale = FVector2D(Fit,Fit);
            if (Plate)
            {
                Size.X /= 3.;
                const FLinearColor Edge=Black ? FLinearColor(.005f,.003f,.002f) : FLinearColor(1.f,.82f,.38f);
                for (double X : {32.,480.})
                    Canvas->K2_DrawLine({X-6.,77.},{X+6.,51.},4,Edge);
                const FVector2D Center=(Size-Bounds*Fit)*.5;
                Ink.Position=Center+FVector2D(0.,2.);
                Ink.SetColor(Edge);
                Canvas->DrawItem(Ink);
                Ink.SetColor(Black ? FLinearColor(.91f,.64f,.35f) : FLinearColor(.031f,.016f,.004f));
                Ink.Position=Center;
            }
            else if (Vinyl)
            {
                // Rear helmet UVs span 6 cm vertically. Two pale cat eyes share
                // the callsign mask, leaving the lower 120 pixels for the name.
                for (double CenterX : {Size.X * .35, Size.X * .65})
                    Canvas->K2_DrawLine({CenterX - 36., 24.}, {CenterX + 36., 24.}, 22.f, FLinearColor::White);
                Ink.Position = (Size - Bounds*Fit)*.5 + FVector2D(0.,24.);
            }
            else Ink.Position = (Size - Bounds*Fit)*.5;
            Canvas->DrawItem(Ink);
        }
        UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(Owner, Context);
        auto* Printed = UMaterialInstanceDynamic::Create(Material,Owner);
        Printed->SetTextureParameterValue(TEXT("Fabric"),Target);
        if (Vinyl) Printed->SetScalarParameterValue(TEXT("Lettering"), 1.f);
        Material = Printed;
    }
    return Material;
}

UMaterialInterface* OrionDutyCrew::Engrave(UObject* Owner, UMaterialInterface* Metal, int32 Grade, const FString& Name, bool bMarakan)
{
    const FString Abbreviation = UAwardInfoRegistry::RankAbrv(Grade, bMarakan ? EEMPIRE_NAME::Marakan : EEMPIRE_NAME::Terellian);
    return PrintOrionNameTape(Owner, Metal, (Abbreviation.ToUpper()+TEXT(" ")+Name.TrimStartAndEnd()).TrimStartAndEnd(), true, bMarakan);
}

bool AStarshatterWarsCharacter::SetOrionPilotInsignia(const FText& PilotName, const FText& Rank, FName Squadron)
{
    OrionInsigniaName = PilotName;
    OrionInsigniaRank = Rank;
    OrionInsigniaSquadron = Squadron;
    const auto* Roster = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const bool Marakan = Roster && Roster->GetPlayerInfo().Empire==static_cast<int32>(EEMPIRE_NAME::Marakan);
    if (AppliedOrionClothing==OrionArmorVariants::CommandDress && PilotWardrobe)
    {
        if (!Roster) return false;
        const auto& Info = Roster->GetPlayerInfo();
        auto* Metal = OrionArmorVariants::FlightAsset<UMaterialInterface>(Marakan ? TEXT("MI_MarakanRankMetal") : TEXT("MI_RankMetal"));
        if (!Metal) return false;
        PilotWardrobe->SetGarmentMaterial(EOrionPilotGarment::NameTape,
            OrionDutyCrew::Engrave(this, Metal, Info.Rank, PilotName.IsEmpty() ? Info.Name : PilotName.ToString(), Marakan));
        return true;
    }
    if (AppliedOrionClothing==OrionArmorVariants::FlightSuit && PilotWardrobe)
    {
        const bool Female = Roster && Roster->GetPlayerInfo().PilotSex==TEXT("F");
        FName Unit = Squadron.IsNone() && Roster ? FName(*Roster->GetPlayerInfo().Squadron) : Squadron;
        if (Squadron.IsNone())
            if (auto* Craft=Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr)
                if (Craft->GetElement() && Craft->GetElement()->GetSquadron().length())
                    Unit=FName(UTF8_TO_TCHAR(Craft->GetElement()->GetSquadron().data()));
        const auto Empire = Roster ? static_cast<EEMPIRE_NAME>(Roster->GetPlayerInfo().Empire) : EEMPIRE_NAME::Terellian;
        const FString PatchName = OrionArmorVariants::SquadronMaterial(Unit, Empire);
        const FString Prefix = Empire == EEMPIRE_NAME::Terellian ? TEXT("SKM_Alliance_") : TEXT("SKM_");
        auto* Tape = OrionArmorVariants::FlightAsset<USkeletalMesh>(Prefix + (Female ? TEXT("Zuri_NameTape") : TEXT("Pilot_NameTape")));
        if (!Tape || !PilotWardrobe->SetGarment(EOrionPilotGarment::NameTape, Tape)) return false;
        FString Label = PilotName.ToString().TrimStartAndEnd();
        if (Label.IsEmpty() && Roster) Label = Roster->GetPlayerInfo().Name.TrimStartAndEnd();
        auto* Cloth = OrionArmorVariants::FlightAsset<UMaterialInterface>(TEXT("MI_NameTape"));
        if (!Cloth) return false;
        PilotWardrobe->SetGarmentMaterial(EOrionPilotGarment::NameTape, PrintOrionNameTape(this, Cloth, Label));
        if (PatchName.IsEmpty())
            return PilotWardrobe->SetGarment(EOrionPilotGarment::SquadronPatch,nullptr);

        auto* Disc=OrionArmorVariants::FlightAsset<USkeletalMesh>(Prefix + (Female ? TEXT("Zuri_Squadron") : TEXT("Pilot_Squadron")));
        auto* Patch=OrionArmorVariants::FlightAsset<UMaterialInterface>(PatchName);
        if (!Disc || !Patch || !PilotWardrobe->SetGarment(EOrionPilotGarment::SquadronPatch,Disc)) return false;
        PilotWardrobe->SetGarmentMaterial(EOrionPilotGarment::SquadronPatch,Patch);
        return true;
    }
    UpdateOrionDutyJumpsuitTint();
    const auto* Appearance = OrionPilotAppearance.Get();
    AActor* Pilot = Appearance ? Appearance->GetChildActor() : nullptr;
    if (!Pilot)
        return false;

    TInlineComponentArray<USceneComponent*> Parts(Pilot);
    const auto FindAnchor = [&Parts](FName Tag) -> USceneComponent*
    {
        for (USceneComponent* Part : Parts)
            if (Part->ComponentHasTag(Tag))
                return Part;
        return nullptr;
    };

    const auto PrepareAnchor = [FindAnchor, Pilot, this](FName Tag, FName Bone, const FVector& Offset, const FRotator& Facing)
        -> USceneComponent*
    {
        USceneComponent* Anchor = FindAnchor(Tag);
        if (!Anchor && PilotSleepBody && PilotSleepBody->GetOwner() == Pilot &&
            PilotSleepBody->GetBoneIndex(Bone) != INDEX_NONE)
        {
            Anchor = NewObject<USceneComponent>(Pilot, Tag);
            Pilot->AddInstanceComponent(Anchor);
            Anchor->ComponentTags.Add(Tag);
            Anchor->SetupAttachment(PilotSleepBody);
            Anchor->RegisterComponent();
        }
        auto* Body = Anchor ? Cast<USkeletalMeshComponent>(Anchor->GetAttachParent()) : nullptr;
        if (!Body || Body->GetBoneIndex(Bone) == INDEX_NONE)
            return nullptr;

        const FVector LocalPosition = Body->GetSocketTransform(Bone, RTS_Component).GetLocation() + Offset;
        const FTransform Frame(Facing, LocalPosition);
        Anchor->SetWorldTransform(Frame * Body->GetComponentTransform());
        Anchor->AttachToComponent(Body, FAttachmentTransformRules::KeepWorldTransform, Bone);
        return Anchor;
    };

    const auto AddText = [Pilot](USceneComponent* Anchor, FName Id, const FText& Text)
    {
        if (!Anchor)
            return false;
        auto* Label = FindObjectFast<UTextRenderComponent>(Pilot, Id);
        if (!Label)
        {
            Label = NewObject<UTextRenderComponent>(Pilot, Id);
            Pilot->AddInstanceComponent(Label);
            Label->SetupAttachment(Anchor);
            Label->SetHorizontalAlignment(EHTA_Center);
            Label->SetVerticalAlignment(EVRTA_TextCenter);
            Label->SetWorldSize(2.8f);
            Label->SetTextRenderColor(FColor(216, 224, 225));
            Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Label->RegisterComponent();
        }
        Label->SetText(Text);
        return true;
    };

    static const TSoftObjectPtr<UStaticMesh> Plane(FSoftObjectPath(TEXT("/Engine/BasicShapes/Plane.Plane")));
    UStaticMesh* PatchPlane = Plane.LoadSynchronous();
    const auto AddPatch = [Pilot, PatchPlane](USceneComponent* Anchor, FName Id, const TCHAR* MaterialId)
    {
        if (!Anchor || !PatchPlane || !MaterialId)
            return false;
        const FString MaterialPath = FString::Printf(TEXT("/Game/OrionWardrobe/Insignia/M_%s_Patch.M_%s_Patch"),
            MaterialId, MaterialId);
        UMaterialInterface* Material = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(MaterialPath)).LoadSynchronous();
        if (!Material)
            return false;
        auto* Patch = FindObjectFast<UStaticMeshComponent>(Pilot, Id);
        if (!Patch)
        {
            Patch = NewObject<UStaticMeshComponent>(Pilot, Id);
            Pilot->AddInstanceComponent(Patch);
            Patch->SetupAttachment(Anchor);
            Patch->SetRelativeScale3D(FVector(.092, .092, .092));
            Patch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Patch->SetCastShadow(false);
            Patch->SetStaticMesh(PatchPlane);
            Patch->RegisterComponent();
        }
        Patch->SetMaterial(0, Material);
        return true;
    };

    const bool bName = AddText(PrepareAnchor(TEXT("NameTapeAnchor"), TEXT("spine_05"), FVector(-9, 17, -3), FRotator(0, 90, 0)),
        TEXT("PilotNameTape"), PilotName);
    const bool bRank = AddText(PrepareAnchor(TEXT("RankAnchor"), TEXT("spine_05"), FVector(9, 17, -3), FRotator(0, 90, 0)),
        TEXT("PilotRank"), Rank);
    if (Marakan) return bName && bRank;
    const bool bAlliance = AddPatch(PrepareAnchor(TEXT("TerellianPatchAnchor"), TEXT("upperarm_l"),
        FVector(10, 3, -8), FRotator(-90, 0, 0)), TEXT("PilotAlliancePatch"), TEXT("Terellian_Alliance"));
    const TMap<FName, const TCHAR*> SquadronPatches = {
        {TEXT("Stallions"), TEXT("Stallions")}, {TEXT("Avengers"), TEXT("Avengers")},
        {TEXT("Warbirds"), TEXT("Warbirds")}, {TEXT("Starlifters"), TEXT("Starlifters")}
    };
    const TCHAR* const* SquadronAsset = SquadronPatches.Find(Squadron);
    const bool bSquadron = AddPatch(PrepareAnchor(TEXT("SquadronPatchAnchor"), TEXT("upperarm_r"),
        FVector(-10, 3, -8), FRotator(90, 0, 0)), TEXT("PilotSquadronPatch"),
        SquadronAsset ? *SquadronAsset : TEXT("CV6_Orion"));
    return bName && bRank && bAlliance && bSquadron;
}

void AStarshatterWarsCharacter::ToggleOrionAnimationMenu()
{
    ToggleOrionRadialMenu(false);
}

void AStarshatterWarsCharacter::ToggleOrionEquipmentMenu()
{
    ToggleOrionRadialMenu(true);
}

void AStarshatterWarsCharacter::ToggleOrionRadialMenu(bool bEquipment)
{
    if (WatchPanel.IsValid() && WatchPanel->IsInViewport()) return;
    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController())
        return;
    if (OrionAnimationMenu && OrionAnimationMenu->IsInViewport())
    {
        const bool bSameWheel = OrionAnimationMenu->IsEquipmentWheel() == bEquipment;
        OrionAnimationMenu->Close();
        if (bSameWheel)
            return;
    }
    if (PC->bShowMouseCursor || (bEquipment ? !CanChooseOrionCarryItem()
        : (!GetActivePoseAction().IsNone() && GetActivePoseAction() != TEXT("Sit"))))
        return;
    StopOrionGroundAim();
    OrionAnimationMenu = CreateWidget<UOrionAnimationMenu>(PC);
    if (OrionAnimationMenu)
        OrionAnimationMenu->Open(bEquipment);
}

bool AStarshatterWarsCharacter::UseOrionCrewAppearance()
{
    UOrionLocomotionAnimInstance::Install(*GetMesh());
    return ApplyOrionPilotOutfit(true);
}

bool AStarshatterWarsCharacter::UseOrionPilotAppearance()
{
    UOrionLocomotionAnimInstance::Install(*GetMesh());
    return ApplyOrionPilotOutfit(false);
}

bool AStarshatterWarsCharacter::RestoreOrionPilotOutfit()
{
    return ApplyOrionPilotOutfit(false);
}

bool AStarshatterWarsCharacter::ChangeOrionPilotOutfit(bool bDutyJumpsuit)
{
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!IsLocallyControlled() || !GetActivePoseAction().IsNone() || !Players || !Players->HasLoaded())
        return false;

    auto& Profile = Players->GetMutablePlayerInfo();
    const bool bPrevious = Profile.bOrionDutyJumpsuit;
    if (!ApplyOrionPilotOutfit(bDutyJumpsuit))
        return false;
    if (bPrevious == bDutyJumpsuit)
        return true;

    Profile.bOrionDutyJumpsuit = bDutyJumpsuit;
    if (Players->SaveActivePlayerProgress())
        return true;

    Profile.bOrionDutyJumpsuit = bPrevious;
    ApplyOrionPilotOutfit(bPrevious);
    return false;
}

void AStarshatterWarsCharacter::UpdateOrionDutyJumpsuitTint()
{
    AActor* Pilot = OrionPilotAppearance ? OrionPilotAppearance->GetChildActor() : nullptr;
    if (!bWearingOrionDutyJumpsuit || !Pilot)
        return;

    static const TMap<FName, FLinearColor> SquadronColors = {
        {TEXT("Stallions"), FLinearColor(.54f, .63f, .38f)},
        {TEXT("Warbirds"), FLinearColor(.60f, .62f, .63f)},
        {TEXT("Avengers"), FLinearColor(.39f, .51f, .65f)},
        {TEXT("Starlifters"), FLinearColor(.61f, .47f, .34f)}
    };
    const FLinearColor* SquadronTint = SquadronColors.Find(OrionInsigniaSquadron);
    const FLinearColor Tint = SquadronTint ? *SquadronTint : FLinearColor(.22f, .23f, .24f);
    TInlineComponentArray<UMeshComponent*> OutfitMeshes(Pilot);
    for (UMeshComponent* OutfitMesh : OutfitMeshes)
        ApplyOutfitTintToMesh(*OutfitMesh, Tint);
}

namespace
{
    USkeletalMesh* LoadOrionEquipment(const TCHAR* Name)
    {
        return LoadObject<USkeletalMesh>(nullptr, *FString::Printf(
            TEXT("/Game/OrionWardrobe/Equipment/%s.%s"), Name, Name));
    }
}

bool AStarshatterWarsCharacter::SetOrionWardrobeBoots(bool bWear)
{
    if (!HasOrionPilotBody() || bWearingOrionBaseLayer)
        return false;
    if (!bWear)
        return CanRemoveOrionWardrobeBoots() && PilotWardrobe->SetGarment(EOrionPilotGarment::Boots, nullptr);

    if (AppliedOrionClothing==OrionArmorVariants::CommandDress)
    {
        auto* BootsMesh=OrionArmorVariants::FlightAsset<USkeletalMesh>(
            AppliedSex==TEXT("F") ? TEXT("SKM_Zuri_DutyBoots") : TEXT("SKM_Pilot_DutyBoots"));
        return BootsMesh && PilotWardrobe->SetGarment(EOrionPilotGarment::Boots,BootsMesh);
    }
    if (AppliedOrionClothing==OrionArmorVariants::FlightSuit)
    {
        const auto* Roster=GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
        auto* Shoes=OrionArmorVariants::FlightAsset<USkeletalMesh>(
            Roster && Roster->GetPlayerInfo().PilotSex==TEXT("F") ? TEXT("SKM_Zuri_Boots") : TEXT("SKM_Pilot_Boots"));
        return Shoes && PilotWardrobe->SetGarment(EOrionPilotGarment::Boots,Shoes);
    }
    auto* Boots = LoadOrionEquipment(bWearingOrionDutyJumpsuit
        ? TEXT("SKM_OrionDutyBoots") : TEXT("SKM_OrionFlightBoots"));
    return Boots && PilotWardrobe->SetGarment(EOrionPilotGarment::Boots, Boots);
}

bool AStarshatterWarsCharacter::SetOrionWardrobeHelmet(bool bWear)
{
    if (!HasOrionPilotBody() || bWearingOrionBaseLayer)
        return false;
    auto* Appearance = OrionPilotAppearance ? OrionPilotAppearance->GetChildActor() : nullptr;
    const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const FOrionPilotFaceHair DefaultStyle;
    const auto& Style = Players ? Players->GetPlayerInfo().PilotFaceHair : DefaultStyle;
    if (!bWear)
    {
        if (!PilotWardrobe->SetHelmetState(EOrionPilotHelmetState::Stowed))
            return false;
        if (Appearance)
            OrionPilotAppearance::ApplyFaceHair(*Appearance, Style);
        return true;
    }

    const bool Red = Players && Players->GetPlayerInfo().Empire==static_cast<int32>(EEMPIRE_NAME::Marakan);
    const bool Female = Players && Players->GetPlayerInfo().PilotSex==TEXT("F");
    auto* Helmet = OrionArmorVariants::FlightAsset<UStaticMesh>(
        FString(Red ? TEXT("SM_Marakan_") : TEXT("SM_")) +
        (Female ? TEXT("Zuri_PressureHelmet") : TEXT("Pilot_PressureHelmet")));
    if (!Helmet || !Appearance)
        return false;

    TInlineComponentArray<USkeletalMeshComponent*> Parts(Appearance);
    for (USkeletalMeshComponent* Part : Parts)
        if (const auto* PartMesh = Part->GetSkeletalMeshAsset();
            PartMesh && PartMesh->GetName().EndsWith(TEXT("_FaceMesh")))
        {
            if (!PilotWardrobe->SetWornHelmetMesh(Helmet, Part))
                return false;
            // The UV panels follow the shell and are shared by both helmet sizes.
            for (USceneComponent* Child : Part->GetAttachChildren())
            {
                auto* Shell = Cast<UStaticMeshComponent>(Child);
                if (!Shell || Shell->GetStaticMesh() != Helmet) continue;
                using namespace OrionArmorVariants;
                const auto* Profile = Players ? &Players->GetPlayerInfo() : nullptr;
                FString Call = Profile ? Profile->Callsign.TrimStartAndEnd() : FString();
#if !UE_BUILD_SHIPPING
                if (!OrionMovieCallsign().IsEmpty()) Call = OrionMovieCallsign();
#endif
                FName Unit = OrionInsigniaSquadron.IsNone() && Profile
                    ? FName(*Profile->Squadron) : OrionInsigniaSquadron;
                Ship* Craft = Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr;
                if (Craft && Craft->GetElement() && Craft->GetElement()->GetSquadron().length())
                    Unit = FName(UTF8_TO_TCHAR(Craft->GetElement()->GetSquadron().data()));
                const FString Badge = SquadronMaterial(Unit, Red ? EEMPIRE_NAME::Marakan : Profile
                    ? static_cast<EEMPIRE_NAME>(Profile->Empire) : EEMPIRE_NAME::Terellian);
                Ship* Home = Craft ? Craft->GetCarrier() : nullptr;
                const FString Carrier = Home ? FString(UTF8_TO_TCHAR(Home->GetName())) : FString();
                const FString Crest = Carrier.Equals(TEXT("Orion"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Orion") :
                    Carrier.Equals(TEXT("Archon"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Archon") :
                    Carrier.Equals(TEXT("Manticore"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Manticore") :
                    Carrier.Equals(TEXT("Mentor"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Mentor") :
                    Carrier.Equals(TEXT("Varkesh"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Varkesh") :
                    Carrier.Equals(TEXT("Orison"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_Orison") :
                    Carrier.Equals(TEXT("Tir Varen"), ESearchCase::IgnoreCase) ? TEXT("MI_Carrier_TirVaren") : TEXT("");
                const auto Paint = [Shell](FName Slot, UMaterialInterface* Finish)
                {
                    const int32 Index = Shell->GetMaterialIndex(Slot);
                    if (Index != INDEX_NONE) Shell->SetMaterial(Index, Finish);
                };
                auto* PaintBase = FlightAsset<UMaterialInterface>(TEXT("M_HelmetPaint"));
                const auto Emblem = [Shell, PaintBase](const FString& Source, bool Roundel) -> UMaterialInterface*
                {
                    if (!PaintBase || Source.IsEmpty()) return nullptr;
                    auto* Patch = OrionArmorVariants::FlightAsset<UMaterialInterface>(Source);
                    UTexture* Design = nullptr;
                    if (!Patch || !Patch->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Fabric")), Design) || !Design)
                        return nullptr;
                    auto* PaintLayer = UMaterialInstanceDynamic::Create(PaintBase, Shell);
                    PaintLayer->SetTextureParameterValue(TEXT("Fabric"), Design);
                    PaintLayer->SetScalarParameterValue(TEXT("Roundel"), Roundel ? 1.f : 0.f);
                    return PaintLayer;
                };
                Paint(TEXT("Squadron"), Emblem(Badge, true));
                Paint(TEXT("Carrier"), Emblem(Crest, false));
                Paint(TEXT("Callsign"), Call.IsEmpty() ? nullptr :
                    PrintOrionNameTape(this, PaintBase, Call.ToUpper(), false, false, true));
                UE_LOG(LogTemp, Display, TEXT("[Orion] Helmet callsign=%d squadron=%s carrier=%s"), !Call.IsEmpty(), *Badge, *Carrier);
            }
            OrionPilotAppearance::ApplyFaceHair(*Appearance, Style, true);
            return true;
        }
    return false;
}

bool AStarshatterWarsCharacter::EquipOrionArmorVariant(FName Variant)
{
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!IsLocallyControlled() || !GetActivePoseAction().IsNone() || !Players || !Players->HasLoaded())
        return false;

    auto& Profile = Players->GetMutablePlayerInfo();
    if (Variant==OrionArmorVariants::CommandDress || OrionArmorVariants::ActiveUniform(Profile)==OrionArmorVariants::CommandDress) return false;
    if (!Variant.IsNone() && Variant!=OrionArmorVariants::FlightSuit && (!Profile.OwnedClothing.Contains(Variant) || !OrionArmorVariants::IsAvailable(Variant)))
        return false;

    const FName Previous = Profile.EquippedArmorVariant;
    const bool bPreviousDuty = Profile.bOrionDutyJumpsuit;
    Profile.EquippedArmorVariant = Variant;
    Profile.bOrionDutyJumpsuit = false;
    if (!ApplyOrionPilotOutfit(false) || !Players->SaveActivePlayerProgress())
    {
        Profile.EquippedArmorVariant = Previous;
        Profile.bOrionDutyJumpsuit = bPreviousDuty;
        ApplyOrionPilotOutfit(bPreviousDuty);
        return false;
    }
    return true;
}

bool AStarshatterWarsCharacter::ChangeOrionPilotToBaseLayer()
{
    return IsLocallyControlled() && GetActivePoseAction().IsNone() && ApplyOrionPilotOutfit(false, true);
}

bool AStarshatterWarsCharacter::ApplyOrionPilotOutfit(bool bDutyJumpsuit, bool bBaseLayer)
{
    const auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    FName Clothing;
    if (!bDutyJumpsuit && !bBaseLayer && Players)
    {
        const auto& Profile = Players->GetPlayerInfo();
        Clothing = OrionArmorVariants::ActiveUniform(Profile);
    }

    const bool Command = Clothing==OrionArmorVariants::CommandDress;
    const bool Fitted = Command || Clothing==OrionArmorVariants::FlightSuit;
    const auto* Fit = Fitted && Players ? &Players->GetPlayerInfo() : nullptr;
    const bool SameFit = !Fit || (AppliedEmpire==Fit->Empire && AppliedSex==Fit->PilotSex && AppliedBodyPreset==Fit->PilotBodyPreset && (!Command || AppliedGrade==Fit->Rank));
    if (SameFit && IsValid(PilotSleepBody) && bWearingOrionDutyJumpsuit == bDutyJumpsuit && bWearingOrionBaseLayer == bBaseLayer && AppliedOrionClothing == Clothing)
        return true;

    const auto* ClothingPack = OrionArmorVariants::FindPack(Clothing);

    static const TSoftClassPtr<AActor> PilotClass(FSoftObjectPath(
        TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot/BP_MH_OrionPilot.BP_MH_OrionPilot_C")));
    static const TSoftClassPtr<AActor> DutyClass(FSoftObjectPath(
        TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilotUtility/BP_MH_OrionPilotUtility.BP_MH_OrionPilotUtility_C")));
    static const TSoftObjectPtr<UIKRetargeter> RetargeterAsset(FSoftObjectPath(
        TEXT("/Game/OrionWardrobe/Animation/RTG_OrionMannyToPilot.RTG_OrionMannyToPilot")));
    const FS_PlayerGameInfo* Profile = Players ? &Players->GetPlayerInfo() : nullptr;
    const bool Flight=Clothing==OrionArmorVariants::FlightSuit;
    const bool FemaleFlight=Fitted && Profile && Profile->PilotSex==TEXT("F");
    USkeletalMesh* Suit=nullptr;
    USkeletalMesh* Shoes=nullptr;
    USkeletalMesh* Gloves=nullptr;
    UMaterialInterface* Finish=nullptr;
    USkeletalMesh* Pins=nullptr;
    USkeletalMesh* Plate=nullptr;
    if (Command)
    {
        using namespace OrionDutyCrew;
        const bool Red = static_cast<EEMPIRE_NAME>(Profile->Empire)==EEMPIRE_NAME::Marakan;
        const FCommandOutfit Kit(Red ? EBridgeKit::Marakan : EBridgeKit::Alliance, FemaleFlight, Profile->Rank);
        Suit=Cast<USkeletalMesh>(Kit.Suit.TryLoad());
        Shoes=Cast<USkeletalMesh>(Kit.Boots.TryLoad());
        Finish=Cast<UMaterialInterface>(Kit.Material.TryLoad());
        if (Kit.Pins.IsValid()) Pins=Cast<USkeletalMesh>(Kit.Pins.TryLoad());
        if (Kit.Plate.IsValid()) Plate=Cast<USkeletalMesh>(Kit.Plate.TryLoad());
        if (!Suit || !Shoes || !Finish || (Kit.Pins.IsValid() && !Pins) || !Plate) return false;
    }
    else if (Flight)
    {
        const auto FlightEmpire=Profile ? static_cast<EEMPIRE_NAME>(Profile->Empire) : EEMPIRE_NAME::Terellian;
        const bool Marakan=FlightEmpire==EEMPIRE_NAME::Marakan || FlightEmpire==EEMPIRE_NAME::Dantari || FlightEmpire==EEMPIRE_NAME::Pirate;
        const FString Size=FemaleFlight ? TEXT("Zuri") : TEXT("Pilot");
        const FString Prefix=Marakan ? TEXT("SKM_Marakan_") : TEXT("SKM_Alliance_");
        Suit=OrionArmorVariants::FlightAsset<USkeletalMesh>(Prefix+Size+TEXT("_Flight"));
        Shoes=OrionArmorVariants::FlightAsset<USkeletalMesh>(TEXT("SKM_")+Size+TEXT("_Boots"));
        Gloves=OrionArmorVariants::FlightAsset<USkeletalMesh>(TEXT("SKM_")+Size+TEXT("_Gloves"));
        Finish=OrionArmorVariants::FlightAsset<UMaterialInterface>(
            OrionArmorVariants::FlightMaterial(FlightEmpire,FemaleFlight));
        if (!Suit || !Shoes || !Gloves || !Finish) return false;
    }
    FName BasePreset = Profile ? Profile->PilotBodyPreset : NAME_None;
    // A shared garment size must not replace the selected face and hair.
    const bool UsePreset = Fitted && !BasePreset.IsNone() && OrionPilotAppearance::BodyPresets(FemaleFlight).Contains(BasePreset);
    UClass* BaseAppearance = (bBaseLayer || UsePreset) ? OrionPilotAppearance::BaseBodyClass(BasePreset).TryLoadClass<AActor>() : nullptr;
    if (bBaseLayer && !BaseAppearance && !BasePreset.IsNone())
    {
        BasePreset = NAME_None;
        BaseAppearance = OrionPilotAppearance::BaseBodyClass(BasePreset).TryLoadClass<AActor>();
    }
    const bool UseSelectedBody = bBaseLayer || (UsePreset && BaseAppearance);
    UClass* AppearanceClass = UseSelectedBody ? BaseAppearance : FemaleFlight ? LoadClass<AActor>(nullptr,TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_Zuri/BP_MH_OrionPilot_Zuri.BP_MH_OrionPilot_Zuri_C"))
        : ClothingPack ? OrionArmorVariants::LoadPackAppearance(*ClothingPack)
        : (bDutyJumpsuit ? DutyClass : PilotClass).LoadSynchronous();
    const FName BodyName = UseSelectedBody ? FName(*FString::Printf(TEXT("SKM_%s_BodyMesh"), *OrionPilotAppearance::BaseBodyName(BasePreset)))
        : FemaleFlight ? FName(TEXT("SKM_MH_OrionPilot_Zuri_BodyMesh"))
        : ClothingPack ? FName(*FString::Printf(TEXT("SKM_%s_BodyMesh"), ClothingPack->PilotName))
        : FName(bDutyJumpsuit ? TEXT("SKM_MH_OrionPilotUtility_BodyMesh") : TEXT("SKM_MH_OrionPilot_BodyMesh"));
    UIKRetargeter* Retargeter = RetargeterAsset.LoadSynchronous();
    USkeletalMeshComponent* SourceMesh = GetMesh();
    if (!AppearanceClass || !Retargeter || !SourceMesh || !SourceMesh->GetSkeletalMeshAsset())
        return false;

    auto* Appearance = NewObject<UChildActorComponent>(this, OrionPilotAppearance ? NAME_None : FName(TEXT("OrionPilotAppearance")));
    Appearance->SetupAttachment(SourceMesh);
    if (Profile)
        Appearance->SetRelativeScale3D(OrionPilotAppearance::Scale(Profile->PilotBodyHeight, Profile->PilotBodyBuild));
    Appearance->SetChildActorClass(AppearanceClass);
    Appearance->RegisterComponent();

    AActor* Pilot = Appearance->GetChildActor();
    USkeletalMeshComponent* PilotBody = nullptr;
    if (Pilot)
    {
        Pilot->SetActorEnableCollision(false);
        if (Fitted)
            if (auto* OldTape = FindObjectFast<USceneComponent>(Pilot, TEXT("PilotNameTape")))
                OldTape->SetVisibility(false);
        // Some assembled MetaHumans are Characters. The owning pawn alone drives motion.
        if (ACharacter* Model = Cast<ACharacter>(Pilot))
        {
            if (auto* Movement = Model->GetCharacterMovement())
            {
                Movement->DisableMovement();
                Movement->Deactivate();
            }
            Model->SetActorRelativeTransform(FTransform::Identity);
        }
        if (Profile)
            OrionPilotAppearance::ApplyFaceHair(*Pilot, Profile->PilotFaceHair);
        TInlineComponentArray<USkeletalMeshComponent*> Parts(Pilot);
        for (USkeletalMeshComponent* Part : Parts)
        {
            const USkeletalMesh* PartMesh = Part->GetSkeletalMeshAsset();
            if (PartMesh && PartMesh->GetFName() == BodyName)
            {
                PilotBody = Part;
                break;
            }
        }
    }

    if (PilotBody)
    {
        if (Fitted)
        {
            // Preserve the preset actor's face and grooms. Drive the garment
            // with the exact reference body used to skin and bake the climb.
            if (Flight && UseSelectedBody)
            {
                const TCHAR* DriverPath = FemaleFlight
                    ? TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot_Zuri/Body/SKM_MH_OrionPilot_Zuri_BodyMesh.SKM_MH_OrionPilot_Zuri_BodyMesh")
                    : TEXT("/Game/OrionWardrobe/Assembled/MH_OrionPilot/Body/SKM_MH_OrionPilot_BodyMesh.SKM_MH_OrionPilot_BodyMesh");
                if (auto* Driver = LoadObject<USkeletalMesh>(nullptr, DriverPath);
                    Driver && Driver->GetSkeleton() == PilotBody->GetSkeletalMeshAsset()->GetSkeleton())
                    PilotBody->SetSkeletalMeshAsset(Driver);
            }
            const auto* FittingSkeleton=PilotBody->GetSkeletalMeshAsset()->GetSkeleton();
            if (Suit->GetSkeleton()!=FittingSkeleton || Shoes->GetSkeleton()!=FittingSkeleton ||
                (Gloves && Gloves->GetSkeleton()!=FittingSkeleton) || (Pins && Pins->GetSkeleton()!=FittingSkeleton) ||
                (Plate && Plate->GetSkeleton()!=FittingSkeleton))
            {
                Appearance->DestroyComponent();
                return false;
            }
        }
        PilotBody->AddTickPrerequisiteComponent(SourceMesh);
        // The face copies neck and head bones from the retargeted body.
        // Keep both on the same frame even when only the armor is visible.
        PilotBody->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        PilotBody->bEnableUpdateRateOptimizations = false;
        for (USkeletalMeshComponent* Part : TInlineComponentArray<USkeletalMeshComponent*>(Pilot))
        {
            if (Part != PilotBody && (Part->GetFName() == TEXT("Face") ||
                (Part->GetSkeletalMeshAsset() && Part->GetSkeletalMeshAsset()->GetName().EndsWith(TEXT("_FaceMesh")))))
            {
                Part->AddTickPrerequisiteComponent(PilotBody);
                Part->bEnableUpdateRateOptimizations = false;
                Part->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            }
        }
        PilotBody->SetAnimInstanceClass(UOrionPilotRetargetAnimInstance::StaticClass());
        if (auto* Anim = Cast<UOrionPilotRetargetAnimInstance>(PilotBody->GetAnimInstance()))
        {
            Anim->SetRetargetSource(SourceMesh, Retargeter);
            SourceMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
            SourceMesh->SetVisibility(false);
            PilotSleepBody = PilotBody;
            auto EquipmentToRemount = MoveTemp(MountedEquipment);
            MountedEquipment.Reset();
            for (const auto& Entry : EquipmentToRemount)
            {
                if (auto* Equipment = Entry.Component.Get())
                    AttachEquipment(Equipment, Entry.Mount, Entry.Offset);
            }

            if (IsLocallyControlled() && !bBaseLayer)
                BuildOrionWristControls(*Pilot, *PilotBody);
            PilotWardrobe->BindPoseSource(PilotBody);
            PilotSleepRetargeter = Retargeter;
            if (OrionPilotAppearance)
                OrionPilotAppearance->DestroyComponent();
            OrionPilotAppearance = Appearance;
            if (!OutfitTintMaterialSlot.IsNone())
            {
                TInlineComponentArray<UMeshComponent*> OutfitMeshes(Pilot);
                for (UMeshComponent* OutfitMesh : OutfitMeshes)
                    ApplyOutfitTint(OutfitMesh);
            }
            bWearingOrionDutyJumpsuit = bDutyJumpsuit;
            bWearingOrionBaseLayer = bBaseLayer;
            AppliedOrionClothing = Clothing;
            if (Fit)
            {
                AppliedEmpire=Fit->Empire;
                AppliedSex=Fit->PilotSex;
                AppliedBodyPreset=Fit->PilotBodyPreset;
                AppliedGrade=Fit->Rank;
            }
            if (bDutyJumpsuit)
                SetOrionWardrobeBoots(true);
            else if (auto* Armor = Fitted ? Suit : LoadOrionEquipment(TEXT("SKM_OrionFlightArmorBody"));
                !bBaseLayer && !ClothingPack && Armor && PilotWardrobe->SetGarment(EOrionPilotGarment::FlightArmor, Armor))
            {
                // The modular armor replaces the original combined outfit.
                TInlineComponentArray<UMeshComponent*> Parts(Pilot);
                for (UMeshComponent* Part : Parts)
                {
                    const auto* SkeletalPart = Cast<USkeletalMeshComponent>(Part);
                    const auto* OriginalMesh = SkeletalPart ? SkeletalPart->GetSkeletalMeshAsset() : nullptr;
                    const bool bOriginalArmor = OriginalMesh && (OriginalMesh->GetFName() == TEXT("MH_OrionPilot_Outfits") || (Fitted && OriginalMesh->GetName().EndsWith(TEXT("_Outfits"))));
                    if (((FemaleFlight || UseSelectedBody) && SkeletalPart && Part->GetFName()!=TEXT("Face") && OriginalMesh && !OriginalMesh->GetName().EndsWith(TEXT("_FaceMesh"))) ||
                        bOriginalArmor || Part->GetClass()->GetFName() == TEXT("ChaosClothComponent"))
                        Part->SetVisibility(false);
                }
                if (Command)
                {
                    OrionDutyCrew::ApplyDutySkin(PilotBody);
                    if (Pins) PilotWardrobe->SetGarment(EOrionPilotGarment::Jacket,Pins);
                    if (Plate) PilotWardrobe->SetGarment(EOrionPilotGarment::NameTape,Plate);
                }
                SetOrionWardrobeBoots(true);
                if (Flight) PilotWardrobe->SetGarment(EOrionPilotGarment::Gloves,Gloves);
                if (Fitted)
                    PilotWardrobe->SetGarmentMaterial(EOrionPilotGarment::FlightArmor,Finish);
                else if (!Clothing.IsNone())
                    PilotWardrobe->SetGarmentMaterial(EOrionPilotGarment::FlightArmor, OrionArmorVariants::LoadMaterial(Clothing));
            }
            if (OrionInsigniaName.IsEmpty())
                UpdateOrionDutyJumpsuitTint();
            if (Fitted || !OrionInsigniaName.IsEmpty())
                SetOrionPilotInsignia(OrionInsigniaName, OrionInsigniaRank, OrionInsigniaSquadron);
            return true;
        }
    }

    Appearance->DestroyComponent();
    return false;
}

bool AStarshatterWarsCharacter::BeginPoseAction(FName Action, UAnimSequence* Animation,
    const FTransform& MeshAnchor, bool bLoop, float StartTime)
{
    const bool bSleeping = Action == TEXT("Sleep");
    // Hold the measured side-lying frame without advancing to the sequence boundary.
    constexpr float SleepFrame = .95f;
    const float PoseTime = bSleeping && Animation ? Animation->GetPlayLength() * SleepFrame : StartTime;
    FTransform PoseAnchor = MeshAnchor;
    if (bSleeping && PilotSleepBody)
    {
        PoseAnchor.ConcatenateRotation(FQuat(FVector::UpVector, -UE_HALF_PI));
        const FVector Across = PoseAnchor.GetRotation().GetRightVector();
        const double AisleSide = FVector::DotProduct(GetActorLocation() - MeshAnchor.GetLocation(), Across);
        PoseAnchor.AddToTranslation(Across * (AisleSide < 0.0 ? -15.0 : 15.0)
            - PoseAnchor.GetRotation().GetForwardVector() * 10.0 - FVector::UpVector * 21.0);
    }
    if (bOrionProne) return false;
    ResetGroundInput();
    StopOrionMover();
    StopOrionGaitTransition();
    if (!Super::BeginPoseAction(Action, Animation, PoseAnchor, bLoop, PoseTime))
        return false;

    if (bSleeping)
    {
        if (PilotSleepBody)
            ApplyOrionPilotOutfit(false, true);
        ShowOrionInteraction(INVTEXT("[E] Get up"), 0.0);
        SleepCameraFocus = MeshAnchor.GetLocation() + FVector(0, 0, 24);
        if (auto* Player = GetMesh()->GetSingleNodeInstance())
            Player->SetPlaying(false);
    }

    if (bSleeping && PilotSleepBody)
    {
        static const TSoftObjectPtr<UAnimSequence> NativeSleep(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Animation/MH_SSW_A_LaySide_Bed.MH_SSW_A_LaySide_Bed")));
        static const TSoftObjectPtr<UAnimSequence> BaseSleep(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Animation/MH_Base_SSW_A_LaySide_Bed.MH_Base_SSW_A_LaySide_Bed")));
        if (auto* PilotClip = (bWearingOrionBaseLayer ? BaseSleep : NativeSleep).LoadSynchronous();
            PilotClip && PilotSleepBody->GetSkeletalMeshAsset()->GetSkeleton() == PilotClip->GetSkeleton())
        {
            PilotSleepBody->PlayAnimation(PilotClip, false);
            if (auto* Player = PilotSleepBody->GetSingleNodeInstance())
            {
                Player->SetPosition(PilotClip->GetPlayLength() * SleepFrame, false);
                Player->SetPlaying(false);
                PilotSleepBody->TickAnimation(0.f, false);
                PilotSleepBody->RefreshBoneTransforms();
            }
        }
        for (USkeletalMeshComponent* Part : TInlineComponentArray<USkeletalMeshComponent*>(PilotSleepBody->GetOwner()))
        {
            if (Part->GetFName() == TEXT("Face"))
            {
                Part->AddTickPrerequisiteComponent(PilotSleepBody);
                Part->TickAnimation(0.f, false);
                Part->RefreshBoneTransforms();
            }
            if (const USkeletalMesh* Garment = Part->GetSkeletalMeshAsset();
                Garment && Garment->HasActiveClothingAssets() && !Part->IsClothingSimulationSuspended())
            {
                Part->ForceClothNextUpdateTeleportAndReset();
                Part->SuspendClothingSimulation();
                SuspendedSleepCloth.Add(Part);
            }
        }
    }
    return true;
}

void AStarshatterWarsCharacter::RestoreBoardingLODs()
{
    for (const auto& SavedLOD : BoardingLODs)
        if (USkeletalMeshComponent* Part = SavedLOD.Key.Get())
            Part->SetForcedLOD(SavedLOD.Value);
    BoardingLODs.Reset();
    LadderFace.Reset();
    LadderClips.Reset();
}

void AStarshatterWarsCharacter::EndPoseAction()
{
    RestoreBoardingLODs();
    const bool bSleeping = IsSleeping();
    const bool bBoarding = GetActivePoseAction() == TEXT("BoardFighter") || GetActivePoseAction() == TEXT("MaintenanceLadder");
    BoardingAircraft.Reset();
    ActiveShaft.Reset();
    bDescendingLadder = false;
    HideOrionInteraction();
    Super::EndPoseAction();
    if (bSleeping)
    {
        RestoreOrionStandingView(GetControlRotation());
    }
    if ((bSleeping || bBoarding) && PilotSleepBody && PilotSleepBody->GetSingleNodeInstance())
    {
        PilotSleepBody->SetAnimInstanceClass(UOrionPilotRetargetAnimInstance::StaticClass());
        if (auto* Anim = Cast<UOrionPilotRetargetAnimInstance>(PilotSleepBody->GetAnimInstance()))
            Anim->SetRetargetSource(GetMesh(), PilotSleepRetargeter);
    }
    for (const auto& Part : SuspendedSleepCloth)
        if (Part.IsValid())
        {
            Part->ForceClothNextUpdateTeleportAndReset();
            Part->ResumeClothingSimulation();
        }
    SuspendedSleepCloth.Reset();
}

//////////////////////////////////////////////////////////////////////////
// AStarshatterWarsCharacter

AStarshatterWarsCharacter::AStarshatterWarsCharacter(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    PilotWardrobe = CreateDefaultSubobject<UOrionPilotWardrobeComponent>(TEXT("PilotWardrobe"));
    HyperHealth = CreateDefaultSubobject<UHyperHealthComponent>(TEXT("HyperHealth"));
    HyperDamage = CreateDefaultSubobject<UHyperDamageComponent>(TEXT("HyperDamage"));
    InitializeHyperOverlayAssets();
	// Set size for collision capsule
	GetCapsuleComponent()->InitCapsuleSize(42.f, 96.0f);
		
	// Don't rotate when the controller rotates. Let that just affect the camera.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	// Configure character movement
	GetCharacterMovement()->bOrientRotationToMovement = true; // Character moves in the direction of input...	
	GetCharacterMovement()->RotationRate = FRotator(0.0f, 500.0f, 0.0f); // ...at this rotation rate

	// Note: For faster iteration times these variables, and many more, can be tweaked in the Character Blueprint
	// instead of recompiling to adjust them
	GetCharacterMovement()->JumpZVelocity = 700.f;
	GetCharacterMovement()->AirControl = 0.35f;
	GetCharacterMovement()->MaxWalkSpeed = 500.f;
	GetCharacterMovement()->MinAnalogWalkSpeed = 20.f;
	GetCharacterMovement()->BrakingDecelerationWalking = 2000.f;
	GetCharacterMovement()->BrakingDecelerationFalling = 1500.0f;

	// Create a camera boom (pulls in towards the player if there is a collision)
	CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
	CameraBoom->SetupAttachment(RootComponent);
	CameraBoom->TargetArmLength = 400.0f; // The camera follows at this distance behind the character	
	CameraBoom->bUsePawnControlRotation = true; // Rotate the arm based on the controller

	// Create a follow camera
	FollowCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FollowCamera"));
	FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName); // Attach the camera to the end of the boom and let the boom adjust to match the controller orientation
	FollowCamera->bUsePawnControlRotation = false; // Camera does notxrotate relative to arm

	// Note: The skeletal mesh and anim blueprint references on the Mesh component (inherited from Character) 
	// are set in the derived blueprint asset named ThirdPersonCharacter (to avoid direct content references in C++)
}

void AStarshatterWarsCharacter::ConfigureOrionWalkCamera()
{
    bUseOrionWalkCamera = true;
    // A 62.5 cm jump at standard gravity. Mover reads this setting each step.
    GetCharacterMovement()->JumpZVelocity = 350.f;
    InitializeOrionHealthProfile();
    if (!GetWorldTimerManager().IsTimerActive(OrionVitalsTimer))
        GetWorldTimerManager().SetTimer(OrionVitalsTimer, this, &AStarshatterWarsCharacter::UpdateOrionVitals, 1.f, true);
    bOrionThirdPersonStrafe = UOrionLocomotionAnimInstance::Install(*GetMesh());
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()))
    {
        Movement->EnableHyperGaits();
        Movement->SetCameraRelativeStrafing(bOrionThirdPersonStrafe || bOrionFirstPerson);
    }
    // The on-foot camera sees the close corridor fixtures and pale cladding.
    FollowCamera->PostProcessBlendWeight = 1.f;
    FollowCamera->PostProcessSettings.bOverride_AutoExposureBias = true;
    FollowCamera->PostProcessSettings.AutoExposureBias = SSWColorGrade::OrionCameraExposureBias;
    FollowCamera->PostProcessSettings.bOverride_MotionBlurAmount = true;
    FollowCamera->PostProcessSettings.MotionBlurAmount = 0.f;
    FollowCamera->PostProcessSettings.bOverride_DepthOfFieldFocalDistance = true;
    FollowCamera->PostProcessSettings.DepthOfFieldFocalDistance = 0.f;
    FollowCamera->PostProcessSettings.bOverride_DepthOfFieldScale = true;
    FollowCamera->PostProcessSettings.DepthOfFieldScale = 0.f;
    SSWColorGrade::ApplyOrionInterior(FollowCamera->PostProcessSettings);
    if (OrionGaitClips.IsEmpty())
    {
        for (const bool bJog : {false, true})
            for (const bool bStop : {false, true})
                OrionGaitClips.Add(LoadOrionGaitClip(bStop, bJog));
    }
    OrionFollowPivot.Reset();
    OrionCameraClearFraction = 1.0;
    CameraBoom->TargetArmLength = 200.f;
    CameraBoom->ProbeChannel = ECC_GameTraceChannel1;
    CameraBoom->TargetOffset = FVector(0, 0, 80);
    CameraBoom->SocketOffset = FVector::ZeroVector;
    CameraBoom->ProbeSize = 12.f;
    // Walking resolves collision in CalcCamera. The boom handles it during sleep.
    CameraBoom->bDoCollisionTest = false;
    CameraBoom->bEnableCameraLag = false;
}

void AStarshatterWarsCharacter::RestoreOrionStandingView(const FRotator& PreferredView)
{
    AOrionCabinControl::SetRoomLightsFor(*this, true);
    OrionFollowPivot.Reset();
    OrionCameraClearFraction = 1.0;

    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !GetWorld())
        return;

    FRotator View(FMath::ClampAngle(PreferredView.Pitch, -15., 15.), PreferredView.Yaw, 0.);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionRestoreView), false, this);
    if (const auto* Appearance = OrionPilotAppearance.Get())
        if (const AActor* Pilot = Appearance->GetChildActor())
            Query.AddIgnoredActor(Pilot);

    // A saved stance can be clear while its view points straight into a bunk or bulkhead.
    const FVector Eye = GetPawnViewLocation();
    constexpr double ClearDistance = 145.;
    const auto Clearance = [&](const FRotator& Direction)
    {
        const FVector End = Eye + Direction.Vector() * ClearDistance;
        const FCollisionShape Probe = FCollisionShape::MakeSphere(6.);
        double Distance = ClearDistance;
        for (const ECollisionChannel Channel : {CameraBoom->ProbeChannel.GetValue(), ECC_Visibility})
        {
            FHitResult Hit;
            if (GetWorld()->SweepSingleByChannel(Hit, Eye, End, FQuat::Identity, Channel, Probe, Query))
                Distance = FMath::Min(Distance, static_cast<double>(Hit.Distance));
        }
        return Distance;
    };

    if (double Best = Clearance(View); Best < ClearDistance)
    {
        const double SavedYaw = View.Yaw;
        for (const double Offset : {0., 45., -45., 90., -90., 135., -135., 180.})
        {
            const FRotator Candidate(0., SavedYaw + Offset, 0.);
            const double Distance = Clearance(Candidate);
            if (Distance > Best)
            {
                Best = Distance;
                View = Candidate;
            }
            if (Best >= ClearDistance)
                break;
        }
    }
    PC->SetControlRotation(View);
}

void AStarshatterWarsCharacter::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
    Super::CalcCamera(DeltaTime, OutResult);
    if (IsSleeping() && FollowCamera->IsActive())
    {
        SetOrionCloseView(false);
        // Start in the standing capsule on the open side of the bunk, clear of its canopy.
        const FVector Safe = GetCapsuleComponent()->GetComponentLocation();
        FVector Aisle = Safe - SleepCameraFocus;
        Aisle.Z = 0.0;
        Aisle = Aisle.GetSafeNormal(UE_SMALL_NUMBER, -GetActorForwardVector());
        constexpr double Distance = 250.0;
        const FVector Desired = SleepCameraFocus + Aisle * Distance + FVector(0, 0, 40);
        FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionSleepCamera), false, this);
        if (const auto* Appearance = OrionPilotAppearance.Get())
        {
            if (const AActor* Pilot = Appearance->GetChildActor())
                Params.AddIgnoredActor(Pilot);
        }
        FHitResult Hit;
        const bool bBlocked = GetWorld()->SweepSingleByChannel(Hit, Safe, Desired, FQuat::Identity,
            CameraBoom->ProbeChannel, FCollisionShape::MakeSphere(CameraBoom->ProbeSize), Params);
        OutResult.Location = bBlocked ? Hit.Location : Desired;
        OutResult.Rotation = (SleepCameraFocus - OutResult.Location).Rotation();
        OutResult.FOV = 85.f;
        OutResult.PerspectiveNearClipPlane = 4.f;
        return;
    }
    if (!bUseOrionWalkCamera || !FollowCamera->IsActive())
    {
        SetOrionCloseView(false);
        return;
    }

    FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionWalkCamera), false, this);
    if (const auto* Appearance = OrionPilotAppearance.Get())
        if (const AActor* Pilot = Appearance->GetChildActor())
            Params.AddIgnoredActor(Pilot);

    // The raised spring pivot can already be above a thin overhead. Check the
    // final view from inside the capsule, including lean and first-person views.
    const auto ConstrainView = [&]()
    {
        const FVector Start = GetCapsuleComponent()->GetComponentLocation();
        const FVector Ray = OutResult.Location - Start;
        const double Length = Ray.Size();
        if (Length < UE_SMALL_NUMBER) return;
        const auto Probe = FCollisionShape::MakeSphere(CameraBoom->ProbeSize);
        double Limit = 1.;
        for (const ECollisionChannel Channel : {CameraBoom->ProbeChannel.GetValue(), ECC_Camera, ECC_Visibility})
        {
            FHitResult Obstacle;
            if (GetWorld()->SweepSingleByChannel(Obstacle, Start, OutResult.Location, FQuat::Identity,
                Channel, Probe, Params) && !Obstacle.bStartPenetrating)
                Limit = FMath::Min(Limit, FMath::Max(0., Obstacle.Time - 2. / Length));
        }
        OutResult.Location = Start + Ray * Limit;
    };

    if (BuildOrionFirstPersonView(OutResult))
    {
        if (!ApplyOrionSightView(DeltaTime, OutResult))
            SetOrionCloseView(true);
        ConstrainView();
        return;
    }

    FRotator Aim = CameraBoom->GetTargetRotation() + FreeLookOffset;
    Aim.Roll += OrionLean * 4.;
    const FName Pose = GetActivePoseAction();
    const AFighterActor* Climb = BoardingAircraft.Get();
    if (bOrionRearView && Pose.IsNone() && Controller && !Controller->IsLookInputIgnored())
        Aim.Yaw = FRotator::NormalizeAxis(Aim.Yaw + 180.0);
    CameraBoom->TargetArmLength = FMath::FInterpTo(CameraBoom->TargetArmLength,
        Pose.IsNone() ? OrionZoomDistance : ((Climb || ActiveShaft.IsValid()) ? 310.f : 200.f), DeltaTime, 18.f);
    const float TargetWeight = Pose == TEXT("Sit") || Pose == TEXT("SquadronBriefing") ? 1.f : 0.f;
    CameraBoom->SocketOffset.Y = FMath::FInterpTo(CameraBoom->SocketOffset.Y,
        Pose.IsNone() ? double(OrionShoulder) : 0., double(DeltaTime), 18.);
    OrionSeatedCameraWeight = FMath::FInterpConstantTo(OrionSeatedCameraWeight, TargetWeight, DeltaTime, 2.5f);
    const double Seated = FMath::SmoothStep(0.f, 1.f, OrionSeatedCameraWeight);
    const bool bLow = OrionMover ? OrionMover->IsCrouching() : GetCharacterMovement()->IsCrouching();
    FVector Pivot = CameraBoom->GetComponentLocation() + CameraBoom->TargetOffset
        - FVector::UpVector * (26.0 * Seated + (bOrionProne ? 65. : bLow ? 30.0 : 0.0)) + GetActorRightVector() * (OrionLean * 15.);
    // Follow the ladder while the collision capsule stays on the deck.
    if (Climb)
    {
        Pivot.Z += LadderAnchorPosition.Z - Climb->GetBoardingLadderAnchor().GetLocation().Z;
    }
    else if (ActiveShaft.IsValid())
    {
        Pivot += LadderAnchorPosition - (bDescendingLadder ? ActiveShaft->Route().Landing : ActiveShaft->BottomExit());
    }
    // Hyper follows at 18/s. Smooth only horizontal motion, before sweeping
    // the camera, and snap immediately after a teleport or a pose change.
    if (OrionFollowPivot.IsSet() && Pose.IsNone() && DeltaTime > 0.f &&
        FVector::DistSquared(Pivot, OrionFollowPivot.GetValue()) < FMath::Square(100.0))
    {
        const FVector Lag = (OrionFollowPivot.GetValue() - Pivot).GetSafeNormal2D()
            * FMath::Min(35.0, FVector::Dist2D(OrionFollowPivot.GetValue(), Pivot) * FMath::Exp(-18.f * DeltaTime));
        Pivot += Lag;
    }
    OrionFollowPivot = Pivot;
    // Give steep views extra room above the pilot, without moving the aim.
    const double Overhead = FMath::GetMappedRangeValueClamped(
        FVector2D(0.0, 65.0), FVector2D(0.0, 26.0), FMath::Abs(Aim.Pitch));
    const FVector Desired = Pivot + Aim.RotateVector(
        FVector(-CameraBoom->TargetArmLength + 65.0 * Seated, 0, Overhead) + CameraBoom->SocketOffset);

    // Cast from inside the capsule and near the aim line. This avoids a
    // trace origin in the wall when the camera is pointed steeply up or down.
    const UCapsuleComponent* Capsule = GetCapsuleComponent();
    FVector Safe = Capsule->GetComponentLocation();
    FVector ClosestOnAim;
    FMath::PointDistToLine(Safe, Aim.Vector(), Desired, ClosestOnAim);
    constexpr double WallClearance = 2.0;
    const double SafeHeight = FMath::Max(0.0, Capsule->GetScaledCapsuleHalfHeight()
        - CameraBoom->ProbeSize - WallClearance);
    Safe.Z = FMath::Clamp(ClosestOnAim.Z, Safe.Z - SafeHeight, Safe.Z + SafeHeight);

    const FVector Arm = Desired - Safe;
    const double ArmLength = Arm.Length();
    if (ArmLength <= UE_SMALL_NUMBER)
        return;

    FHitResult Hit;
    const bool bHardBlocked = GetWorld()->SweepSingleByChannel(Hit, Safe, Desired, FQuat::Identity,
        CameraBoom->ProbeChannel, FCollisionShape::MakeSphere(CameraBoom->ProbeSize), Params);
    const double HardLimit = bHardBlocked
        ? FMath::Clamp(Hit.Time - WallClearance / ArmLength, 0.0, 1.0) : 1.0;

    // Side and vertical probes warn of an approaching corner. They only
    // shorten the arm and have limited influence in narrow corridors.
    double PredictiveLimit = 1.0;
    const FVector Right = FRotationMatrix(Aim).GetUnitAxis(EAxis::Y);
    const FVector Up = FRotationMatrix(Aim).GetUnitAxis(EAxis::Z);
    const FVector ProbeRays[] = {
        Arm.RotateAngleAxis(16.0, Up), Arm.RotateAngleAxis(-16.0, Up),
        Arm.RotateAngleAxis(14.0, Right), Arm.RotateAngleAxis(-14.0, Right)
    };
    for (const FVector& Ray : ProbeRays)
    {
        if (GetWorld()->LineTraceSingleByChannel(Hit, Safe, Safe + Ray, CameraBoom->ProbeChannel, Params))
            PredictiveLimit = FMath::Min(PredictiveLimit, FMath::Lerp(0.64, 1.0, Hit.Time));
    }

    const double TargetFraction = FMath::Min(HardLimit, PredictiveLimit);
    const double BlendTime = TargetFraction < OrionCameraClearFraction ? 0.10 : 0.18;
    const double Alpha = FMath::Clamp(DeltaTime / BlendTime, 0.0, 1.0);
    OrionCameraClearFraction = FMath::Min(HardLimit,
        FMath::Lerp(OrionCameraClearFraction, TargetFraction, Alpha));
    OutResult.Location = Safe + Arm * OrionCameraClearFraction;
    OutResult.Rotation = Aim;
    OutResult.FOV = 90.f;
    // Keep the near-plane corners inside the swept sphere at corridor FOVs.
    OutResult.PerspectiveNearClipPlane = 4.f;
    const double CloseThreshold = OrionCloseViewHiddenActors.IsEmpty() ? 90.0 : 115.0;
    const bool bSight = ApplyOrionSightView(DeltaTime, OutResult);
    ConstrainView();
    if (!bSight)
        SetOrionCloseView(FVector::DistSquared(Pivot, OutResult.Location) < FMath::Square(CloseThreshold));
}

void AStarshatterWarsCharacter::SetOrionCloseView(bool bEnabled, bool bShowCarryItem)
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!bEnabled || PC != OrionCloseViewController.Get() || bShowCarryItem != bOrionCloseViewShowsCarryItem)
    {
        if (auto* Previous = OrionCloseViewController.Get())
        {
            for (const auto& Hidden : OrionCloseViewHiddenActors)
            {
                if (AActor* Actor = Hidden.Get())
                    Previous->HiddenActors.RemoveSingle(Actor);
            }
            for (const auto& Hidden : OrionCloseViewHiddenParts)
                Previous->HiddenPrimitiveComponents.RemoveSingle(Hidden);
        }
        OrionCloseViewHiddenActors.Reset();
        OrionCloseViewHiddenParts.Reset();
        OrionCloseViewController.Reset();
    }
    if (!bEnabled || !PC || !PC->IsLocalController())
        return;

    // Only hide the pilot in the local player's scene view.
    OrionCloseViewController = PC;
    bOrionCloseViewShowsCarryItem = bShowCarryItem;
    const auto Hide = [this, PC](AActor* Actor)
    {
        if (Actor && !PC->HiddenActors.Contains(Actor))
        {
            PC->HiddenActors.Add(Actor);
            OrionCloseViewHiddenActors.Add(Actor);
        }
    };
    if (bShowCarryItem)
    {
        for (UPrimitiveComponent* Part : TInlineComponentArray<UPrimitiveComponent*>(this))
        {
            if (Part != OrionCarryItem && !PC->HiddenPrimitiveComponents.Contains(Part))
            {
                PC->HiddenPrimitiveComponents.Add(Part);
                OrionCloseViewHiddenParts.Add(Part);
            }
        }
    }
    else
        Hide(this);
    if (const auto* Appearance = OrionPilotAppearance.Get())
        Hide(Appearance->GetChildActor());
}

namespace
{
    // Only postpone starting a routine pass. Forced collections and pending
    // incremental work must still run, even when the player never stops.
    void ScheduleOrionCollection()
    {
        if (!GEngine || IsIncrementalPurgePending() || IsIncrementalReachabilityAnalysisPending())
            return;
        const double Interval = GEngine->GetTimeBetweenGarbageCollectionPasses();
        const double Now = FPlatformTime::Seconds();
        const double Age = Now - GetLastGCTime();
        if (Interval < 30. || Age < Interval - 2. || Age >= Interval + 20.)
            return;

        // Shared by local players on the game thread. Avoid polling the OS every frame.
        static double NextCheck = 0.;
        static bool bHasHeadroom = false;
        if (Now >= NextCheck)
        {
            const auto Memory = PlatformMemoryHelpers::GetFrameMemoryStats();
            bHasHeadroom = Memory.AvailablePhysical > 2048ull * 1024 * 1024 &&
                Memory.AvailablePhysical > Memory.TotalPhysical / 10;
            NextCheck = Now + .25;
        }
        if (bHasHeadroom)
            GEngine->DelayGarbageCollection();
    }

    const FName OrionDistanceCurve(TEXT("Distance"));

    UAnimSequence* LoadOrionGaitClip(bool bStop, bool bJog)
    {
        static const TSoftObjectPtr<UAnimSequence> Clips[2][2] = {
            {
                TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_Walk_Fwd_Start.MM_Unarmed_Walk_Fwd_Start"))),
                TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_Walk_Fwd_Stop.MM_Unarmed_Walk_Fwd_Stop")))
            },
            {
                TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_Jog_Fwd_Start.MM_Unarmed_Jog_Fwd_Start"))),
                TSoftObjectPtr<UAnimSequence>(FSoftObjectPath(TEXT("/Game/Characters/Heroes/Mannequin/Animations/Locomotion/Unarmed/MM_Unarmed_Jog_Fwd_Stop.MM_Unarmed_Jog_Fwd_Stop")))
            }
        };
        return Clips[bJog][bStop].LoadSynchronous();
    }

    float FindOrionDistanceCurveTime(const UAnimSequence& Clip, float Distance, float End)
    {
        float Low = 0.f;
        for (int32 Iteration = 0; Iteration < 12; ++Iteration)
        {
            const float Middle = (Low + End) * .5f;
            if (Clip.EvaluateCurveData(OrionDistanceCurve, FAnimExtractContext(Middle)) < Distance)
                Low = Middle;
            else
                End = Middle;
        }
        return (Low + End) * .5f;
    }
}

double AStarshatterWarsCharacter::OrionWalkDeparturePhase(const FVector& TravelDirection) const
{
    // Hyper Walk_F's first contact is 41 cm ahead of the capsule. Match
    // the phase to the visible idle ankle projected onto the new heading.
    if (!HasOrionPilotBody()) return 21. / 823.85;
    static const FName Foot(TEXT("foot_l"));
    const FVector Offset = PilotSleepBody->GetSocketLocation(Foot) - GetActorLocation();
    const double Lead = FVector::DotProduct(Offset, TravelDirection);
    if (Lead >= 17. || Lead <= -12.) return 21. / 823.85;
    return FMath::Clamp(41. - Lead, 21., 45.) / 823.85;
}

void AStarshatterWarsCharacter::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    UpdateOrionMover();
    if (bUseOrionWalkCamera && IsLocallyControlled())
    {
        if (GetVelocity().SizeSquared2D() > 1. && GetWorld()->IsGameWorld())
            ScheduleOrionCollection();
        UpdateGroundView(DeltaTime);
        UpdateOrionTraversal(DeltaTime);
        UpdateLadderClimb(DeltaTime);
        UpdateZodiacSeating();
        UpdateOrionGait(DeltaTime);
        UpdateOrionInteraction();
    }
}

bool AStarshatterWarsCharacter::TryAutoBoardFighter(const FVector& TravelDirection)
{
    if (!bUseOrionWalkCamera || !IsLocallyControlled() || IsMoveInputIgnored()
        || OrionActionMenu.IsValid() || !GetActivePoseAction().IsNone()
        || !GetCharacterMovement()->IsMovingOnGround())
        return false;

    Sim* Simulation = Sim::GetSim();
    Ship* Fighter = Simulation ? Simulation->GetPlayerShip() : nullptr;
    auto* Aircraft = Fighter ? Cast<AFighterActor>(Fighter->GetNativePresentation()) : nullptr;
    if (!Aircraft || !Aircraft->HasReadyLadder())
        return false;

    const FVector LadderFoot = Aircraft->GetBoardingLadderAnchor().GetLocation();
    const FVector CapsuleFeet = GetActorLocation() - GetActorUpVector() * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    if (!Aircraft->IsBoardingLadderApproach(CapsuleFeet, TravelDirection))
        return false;

    Ship* Carrier = Fighter->GetCarrier();
    auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    if (!Orion || !Orion->TryBoardFighter(*Fighter, GetActorLocation(), false))
        return false;

    FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionBoardingApproach), false, this);
    FHitResult Hit;
    const FVector Contact = LadderFoot + GetActorUpVector() * 70.0;
    if (GetWorld()->LineTraceSingleByChannel(Hit, GetActorLocation(), Contact, ECC_Pawn, Query)
        && Hit.GetActor() != Aircraft)
        return false;

    if (!BeginLadderClimb(Aircraft))
        return false;

    HideOrionInteraction();
    return true;
}

bool AStarshatterWarsCharacter::BeginLadderClimb(AFighterActor* Aircraft, ASSWMaintenanceLadder* Shaft, bool Down)
{
    if (BoardingAircraft.IsValid() || ActiveShaft.IsValid() || (!!Aircraft == !!Shaft)) return false;
    if (Aircraft && !Aircraft->HasReadyLadder()) return false;
    const FSSWLadderRoute Path = Shaft ? Shaft->Route() : FSSWLadderRoute{Aircraft->GetBoardingLadderAnchor(),
        Aircraft->GetBoardingPlatformLocation(),Aircraft->GetBoardingCockpitSeat(),.9/6.5};
    if (!Path.IsValid()) return false;
    if (Aircraft)
    {
        const FVector Delta = Path.Foot.GetLocation()-GetActorLocation();
        FHitResult Hit;
        if (Delta.SizeSquared2D()>FMath::Square(155.) || FVector::DotProduct(Delta,Path.Foot.GetUnitAxis(EAxis::X)) < -5. ||
            (GetWorld()->LineTraceSingleByChannel(Hit,GetActorLocation(),Path.Foot.GetLocation()+FVector::UpVector*70.,
                ECC_Pawn,FCollisionQueryParams(SCENE_QUERY_STAT(LadderMount),false,this)) && Hit.GetActor()!=Aircraft))
            return false;
    }

    // Each direction has its own entry, repeating steps and exit, on both rigs.
    TArray<TObjectPtr<UAnimSequence>> Clips;
    for (const TCHAR* Rig : { TEXT("MM"), TEXT("MH") })
    {
        for (const TCHAR* Part : { TEXT("Enter"), TEXT("Loop"), TEXT("Exit") })
        {
            const FString Name = FString::Printf(TEXT("%s_OrionLadder_%s_%s"), Rig,
                Down ? TEXT("Down") : TEXT("Up"), Part);
            const FString Asset = TEXT("/Game/OrionWardrobe/Animation/Ladder/") + Name + TEXT(".") + Name;
            auto* Sequence = LoadObject<UAnimSequence>(nullptr, *Asset);
            if (!Sequence || Sequence->GetPlayLength() <= 0.f) return false;
            Clips.Add(Sequence);
        }
    }
    UAnimSequence* Clip = Clips[0].Get();
    UAnimSequence* NativeClimb = HasOrionPilotBody() && PilotSleepBody->GetSkeletalMeshAsset() &&
        PilotSleepBody->GetSkeletalMeshAsset()->GetSkeleton() == Clips[3]->GetSkeleton() ? Clips[3].Get() : nullptr;
    // The anchor points into the rungs. Preserve the skeletal mesh's local
    // facing offset, just as when the pilot walks straight toward the ladder.
    FTransform Anchor = Path.Foot;
    if (Down) Anchor.SetLocation(Path.Landing);
    Anchor.SetRotation(Anchor.GetRotation() * GetMesh()->GetRelativeRotation().Quaternion());
    if (!Clip || !BeginPoseAction(Shaft ? TEXT("MaintenanceLadder") : TEXT("BoardFighter"), Clip, Anchor, false, 0.f))
        return false;

    if (Aircraft && OrionCarryItem && !bOrionCarryItemHolstered)
        SetOrionCarryItemHolstered(true);

    // Gear may have changed since the briefing.
    if (Aircraft && PilotWardrobe && PilotWardrobe->GetHelmetState() != EOrionPilotHelmetState::Worn)
        SetOrionWardrobeHelmet(true);

    if (NativeClimb)
    {
        // Keep corrective bones available to the armour during the close-up.
        auto KeepFullPose = [this](USkeletalMeshComponent* Part)
        {
            BoardingLODs.Emplace(Part, Part->GetForcedLOD());
            Part->SetForcedLOD(1);
        };
        KeepFullPose(PilotSleepBody.Get());
        for (USkeletalMeshComponent* Part : TInlineComponentArray<USkeletalMeshComponent*>(PilotSleepBody->GetOwner()))
        {
            if (Part->GetFName() == TEXT("Face") || (Part->GetSkeletalMeshAsset() &&
                Part->GetSkeletalMeshAsset()->GetName().EndsWith(TEXT("_FaceMesh"))))
            {
                LadderFace = Part;
                break;
            }
        }
        for (USceneComponent* Child : PilotSleepBody->GetAttachChildren())
            if (auto* Part = Cast<USkeletalMeshComponent>(Child);
                Part && Part->LeaderPoseComponent.Get() == PilotSleepBody.Get())
                KeepFullPose(Part);
        PilotSleepBody->PlayAnimation(NativeClimb,false);
        PilotSleepBody->TickAnimation(0.f, false);
        PilotSleepBody->RefreshBoneTransforms();
        UE_LOG(LogTemp,Display,TEXT("[Orion] Boarding with native pilot climb"));
    }
    BoardingAircraft = Aircraft;
    ActiveShaft = Shaft;
    bDescendingLadder = Down;
    LadderClips = MoveTemp(Clips);
    LadderAnchorPosition = Down ? Path.Landing : Path.Foot.GetLocation();
    const double Rise = Path.Landing.Z - Path.Foot.GetLocation().Z;
    LadderLoops = FMath::Max(0, FMath::RoundToInt((Rise - (Down ? 170.3 : 166.4)) / (Down ? 65.9 : 61.8)));
    LadderClimbTime = 0.f;
    LadderClimbDuration = LadderClips[0]->GetPlayLength() + LadderLoops * LadderClips[1]->GetPlayLength()
        + LadderClips[2]->GetPlayLength() + (Aircraft ? .65f : 0.f);
    UE_LOG(LogTemp,Display,TEXT("[Orion] Ladder kit down=%d loops=%d duration=%.2f"), Down,LadderLoops,LadderClimbDuration);
    UpdateLadderClimb(0.f);
    return true;
}

void AStarshatterWarsCharacter::UpdateLadderClimb(float DeltaTime)
{
    if (GetActivePoseAction() != TEXT("BoardFighter") && GetActivePoseAction() != TEXT("MaintenanceLadder")) return;
    AFighterActor* Aircraft = BoardingAircraft.Get();
    ASSWMaintenanceLadder* Shaft = ActiveShaft.Get();
    if (!Aircraft && !Shaft) { EndPoseAction(); return; }
    const FSSWLadderRoute Path = Shaft ? Shaft->Route() : FSSWLadderRoute{Aircraft->GetBoardingLadderAnchor(),
        Aircraft->GetBoardingPlatformLocation(),Aircraft->GetBoardingCockpitSeat(),.9/6.5};
    if (!Path.IsValid() || (Aircraft && !Aircraft->HasReadyLadder())) { EndPoseAction(); return; }
    LadderClimbTime = FMath::Min(LadderClimbTime + DeltaTime, LadderClimbDuration);
    if (LadderClips.Num()!=6) { EndPoseAction(); return; }
    const double EntrySeconds = LadderClips[0]->GetPlayLength();
    const double LoopSeconds = LadderClips[1]->GetPlayLength();
    const double ExitAt = EntrySeconds + LadderLoops * LoopSeconds;
    const double ExitSeconds = LadderClips[2]->GetPlayLength();
    const double Time = LadderClimbTime;
    const int32 Segment = Time < EntrySeconds ? 0 : Time >= ExitAt ? LadderLoops+1 :
        1 + FMath::FloorToInt((Time - EntrySeconds)/LoopSeconds);
    const int32 Part = Segment == 0 ? 0 : Segment > LadderLoops ? 2 : 1;
    const double ClipStart = Part == 0 ? 0. : Part == 2 ? ExitAt : EntrySeconds+(Segment-1)*LoopSeconds;
    UAnimSequence* Driver = LadderClips[Part];
    const double LocalTime = FMath::Clamp(Time-ClipStart,0.,double(Driver->GetPlayLength()));
    const auto Sample = [&](USkeletalMeshComponent* PartMesh, UAnimSequence* Sequence)
    {
        // Reuse the instance across repeated rungs. Reinitialising the
        // animation here briefly publishes a reference pose to followers.
        if (auto* Player = PartMesh->GetSingleNodeInstance())
        {
            if (Player->GetCurrentAsset() != Sequence)
                Player->SetAnimationAsset(Sequence, false);
            Player->SetPlaying(false);
            Player->SetPosition(float(LocalTime),false);
            PartMesh->TickAnimation(0.f,false);
            PartMesh->RefreshBoneTransforms();
        }
    };
    Sample(GetMesh(),Driver);
    if (HasOrionPilotBody() && PilotSleepBody->GetSingleNodeInstance())
    {
        Sample(PilotSleepBody.Get(),LadderClips[Part+3]);
        // CopyPose normally runs on the component tick. Manual sampling
        // also needs the face and its attached helmet on this exact frame.
        if (auto* FaceMesh = LadderFace.Get())
        {
            FaceMesh->TickAnimation(0.f,false);
            FaceMesh->RefreshBoneTransforms();
        }
    }
    const FVector Foot = Path.Foot.GetLocation();
    const FVector Platform = Path.Landing;
    const FVector Forward = Path.Foot.GetUnitAxis(EAxis::X);
    const double Rake = Path.Rake;
    const FAnimExtractContext Context(LocalTime);
    const double RiseAlpha = FMath::Clamp(double(Driver->EvaluateCurveData(TEXT("OrionLadderRise"),Context)),0.,1.);
    const double Reach = FMath::Clamp(double(Driver->EvaluateCurveData(TEXT("OrionLadderReach"),Context)),0.,1.);
    const double TopRise = bDescendingLadder ? 149.5 : 145.8;
    const double BottomRise = bDescendingLadder ? 20.8 : 20.6;
    const double Pitch = bDescendingLadder ? 65.9 : 61.8;
    const double Travel = TopRise + BottomRise + LadderLoops*Pitch;
    const double Before = Part==0 ? 0. : (bDescendingLadder ? TopRise : BottomRise)+(Segment-1)*Pitch;
    const bool AtTop = Part==(bDescendingLadder ? 0 : 2);
    const double Distance = Before + RiseAlpha*(Part==1 ? Pitch : AtTop ? TopRise : BottomRise);
    const double Height = (Platform.Z-Foot.Z)*(bDescendingLadder ? 1.-Distance/Travel : Distance/Travel);
    const double Step = AtTop ? (bDescendingLadder ? 1.-Reach : Reach) : 0.;
    const double Seat = Aircraft ? FMath::SmoothStep(ExitAt+ExitSeconds, ExitAt+ExitSeconds+.65, Time) : 0.;
    const FVector Rail = Foot + Forward * (Height*Rake-36.) + FVector::UpVector*Height;
    const FVector Lip(Platform.X,Platform.Y,Rail.Z);
    FVector ClimbPosition = FMath::Lerp(FMath::Lerp(Rail,Lip,Step),Path.Exit,Seat);
    LadderAnchorPosition = ClimbPosition;

    // Route curves own travel. Remove the baked pelvis translation once.
    // Keep a small weight shift without letting lateral root motion cross a rail.
    USkeletalMeshComponent* Body = HasOrionPilotBody() ? PilotSleepBody.Get() : GetMesh();
    static const FName Pelvis(TEXT("pelvis"));
    if (Body->GetBoneIndex(Pelvis) != INDEX_NONE)
    {
        const FVector Hips = Body->GetSocketLocation(Pelvis) - GetMesh()->GetComponentLocation();
        const FVector Side = Path.Foot.GetUnitAxis(EAxis::Y);
        const double Lateral = FVector::DotProduct(Hips, Side);
        ClimbPosition -= Side * (Lateral - FMath::Clamp(Lateral, -3., 3.));
        ClimbPosition -= Forward * FVector::DotProduct(Hips, Forward);
        ClimbPosition.Z -= Hips.Z - 97.;

        // Protect both knees and the toe boxes until they clear the lip.
        // Move the complete pose, keeping the authored knee and elbow bends.
        static const FName Legs[] = { TEXT("calf_l"), TEXT("calf_r"), TEXT("foot_l"),
            TEXT("foot_r"), TEXT("ball_l"), TEXT("ball_r") };
        double PushBack = 0.;
        double Lift = 0.;
        for (const FName& Bone : Legs)
        {
            if (Body->GetBoneIndex(Bone) == INDEX_NONE)
                continue;
            const FVector Joint = ClimbPosition + (Body->GetSocketLocation(Bone) - GetMesh()->GetComponentLocation());
            const double Clearance = Platform.Z + 7. - Joint.Z;
            Lift = FMath::Max(Lift, Clearance);
            if (Clearance > 0.)
                PushBack = FMath::Max(PushBack, FVector::DotProduct(Joint - Foot, Forward)
                    - Rake * (Joint.Z - Foot.Z) + 8.);
        }
        ClimbPosition -= Forward * PushBack * (1. - Step);
        ClimbPosition.Z += Lift * FMath::SmoothStep(.22, .58, Step) * (1. - Seat);
    }
    GetMesh()->SetWorldLocation(ClimbPosition);
    if (LadderClimbTime < LadderClimbDuration)
        return;

    if (Shaft)
    {
        FText Reason;
        const bool Clear = Shaft->CanTraverse(*this,bDescendingLadder,Reason);
        const FVector End = (bDescendingLadder ? Shaft->BottomExit() : Platform) +
            FVector::UpVector * (GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+2.);
        EndPoseAction();
        if (Clear) SetActorLocation(End,false,nullptr,ETeleportType::TeleportPhysics);
        else ShowOrionInteraction(Reason);
        return;
    }
    Ship* Fighter = Aircraft->GetRuntimeShip();
    Ship* Carrier = Fighter ? Fighter->GetCarrier() : nullptr;
    auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    RestoreBoardingLODs();
    const bool bCompleted = Orion && Orion->TryBoardFighter(*Fighter, GetActorLocation());
    BoardingAircraft.Reset();
    if (bCompleted)
        bBoardedOrionFighter = true;
    else
        EndPoseAction();
}

void AStarshatterWarsCharacter::UpdateZodiacSeating()
{
    if (GetActivePoseAction() != TEXT("ZodiacSeat"))
    {
        if (auto* Zodiac = SeatedZodiac.Get(); Zodiac && Zodiac->IsRearRampOpen())
            Zodiac->SetSwivelFacingFlight(false);
        SeatedZodiac.Reset();
        return;
    }
    AZodiacShipActor* Zodiac = SeatedZodiac.Get();
    if (!Zodiac || !Zodiac->CanOperateRearRamp())
    {
        EndPoseAction();
        return;
    }

    const FTransform Seat = Zodiac->GetPilotSeatAnchor();
    GetMesh()->SetWorldLocationAndRotation(Seat.GetLocation(), Seat.GetRotation());
    if (!Zodiac->IsSwivelFacingFlight() || bBoardedOrionFighter)
        return;
    Sim* Simulation = Sim::GetSim();
    Ship* Craft = Zodiac->GetRuntimeShip();
    Ship* Carrier = Craft ? Craft->GetCarrier() : nullptr;
    auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    if (Simulation && Simulation->GetPlayerShip() == Craft && Orion)
        bBoardedOrionFighter = Orion->TryBoardFighter(*Craft, GetActorLocation());
}

void AStarshatterWarsCharacter::StopOrionGaitTransition()
{
    if (OrionGaitMontage)
        if (UAnimInstance* Anim = GetMesh()->GetAnimInstance())
            Anim->Montage_Stop(.10f, OrionGaitMontage);
    OrionGaitMontage = nullptr;
    OrionGaitClip = nullptr;
}

void AStarshatterWarsCharacter::UpdateOrionGait(float DeltaTime)
{
    UCharacterMovementComponent* Movement = GetCharacterMovement();
    UAnimInstance* Anim = GetMesh()->GetAnimInstance();
    // Mover already eases through idle, walking, jogging and sprinting.
    // Its input can be consumed on a different tick than this montage driver.
    if (OrionMover || !Movement->IsMovingOnGround() || Movement->IsCrouching() ||
        !GetActivePoseAction().IsNone() || !Anim ||
        (!OrionGaitMontage && Anim->IsAnyMontagePlaying()))
    {
        StopOrionGaitTransition();
        OrionDeckMotion.bReady = false;
        bOrionGaitTracking = false;
        bOrionGaitStarted = false;
        return;
    }

    const FVector Current = GetActorLocation() - OrionBeltOffset;
    const double Speed = GetVelocity().Size2D();
    const bool bHasInput = OrionMover ? !GetLastMovementInputVector().IsNearlyZero()
        : Movement->GetCurrentAcceleration().SizeSquared2D() > 100.0;
    const double Moved = OrionDeckMotion.Sample(*this, Current, DeltaTime);
    if (!bOrionGaitTracking)
    {
        bOrionGaitTracking = true;
        bOrionGaitHadInput = bHasInput;
        return;
    }

    const bool bReleasedInput = !bHasInput && bOrionGaitHadInput;
    bOrionGaitHadInput = bHasInput;
    if (!bHasInput && Speed < 35.0)
        bOrionGaitStarted = false;

    const bool bMovingForward = FVector::DotProduct(GetVelocity().GetSafeNormal2D(),
        GetActorForwardVector().GetSafeNormal2D()) > .75;
    const bool bStart = bHasInput && !bOrionGaitStarted && Speed > 35.0 && bMovingForward;
    const bool bStop = bReleasedInput && Speed >= 45.0 && bMovingForward;
    if (bStart || bStop)
    {
        StopOrionGaitTransition();
        if (bStart)
            bOrionGaitStarted = true;
        bOrionGaitStopping = bStop;
        const bool bJog = bHasInput ? Movement->GetMaxSpeed() > 325.f : Speed > 245.0;
        UAnimSequence* Clip = OrionGaitClips[bJog * 2 + bOrionGaitStopping];
        if (!Clip || !Clip->HasCurveData(OrionDistanceCurve, false) || Clip->HasRootMotion())
            return;

        OrionGaitMontage = Anim->PlaySlotAnimationAsDynamicMontage(
            Clip, TEXT("DefaultSlot"), .08f, .10f, .02f);
        if (!OrionGaitMontage)
            return;
        OrionGaitClip = Clip;
        OrionGaitDistance = 0.0;
        OrionGaitElapsed = 0.f;
        UE_LOG(LogTemplateCharacter, Verbose, TEXT("Orion distance-matched gait: %s"), *Clip->GetName());
    }

    if (!OrionGaitMontage || !OrionGaitClip)
        return;

    OrionGaitElapsed += DeltaTime;
    OrionGaitDistance += FMath::Min(Moved, Speed * DeltaTime + 3.0);
    const float EndTime = FMath::Max(0.f, OrionGaitClip->GetPlayLength() - .04f);
    const float First = OrionGaitClip->EvaluateCurveData(OrionDistanceCurve, FAnimExtractContext(0.0));
    const float Last = OrionGaitClip->EvaluateCurveData(OrionDistanceCurve, FAnimExtractContext(EndTime));
    const double Braking = FMath::Max(1.0, static_cast<double>(Movement->GetMaxBrakingDeceleration()));
    const double Distance = bOrionGaitStopping ? Last - Speed * Speed / (2.0 * Braking) : First + OrionGaitDistance;
    const float TargetTime = FindOrionDistanceCurveTime(*OrionGaitClip,
        static_cast<float>(FMath::Clamp(Distance, static_cast<double>(First), static_cast<double>(Last))), EndTime);
    const float Position = FMath::Min(EndTime, Anim->Montage_GetPosition(OrionGaitMontage));
    const float NextTime = FMath::Clamp(TargetTime, Position, FMath::Min(EndTime, Position + DeltaTime * 2.0f));
    Anim->Montage_SetPosition(OrionGaitMontage, NextTime);
    if (NextTime >= EndTime - .015f || OrionGaitElapsed > OrionGaitClip->GetPlayLength() + .25f)
        StopOrionGaitTransition();
}

void AStarshatterWarsCharacter::ToggleOrionFrameTimings()
{
    if (OrionFrameTimings.IsValid())
    {
        HideOrionFrameTimings();
        return;
    }
    const auto* PC = Cast<APlayerController>(GetController());
    ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
    UGameViewportClient* Viewport = LocalPlayer ? LocalPlayer->ViewportClient : nullptr;
    if (!Viewport)
        return;

    OrionFrameTimingsPlayer = LocalPlayer;
    OrionFrameTimings = SNew(SBox)
        .HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0, 20, 20, 0))
        .Visibility(EVisibility::HitTestInvisible)
        [
            SNew(SBorder).Padding(8.f).BorderBackgroundColor(FLinearColor(0.03f, 0.06f, 0.09f, 0.9f))
            [
                SNew(STextBlock).Text_Lambda([Last = -1.0, Cached = FText::GetEmpty()]() mutable
                {
                    const double Now = FPlatformTime::Seconds();
                    if (Now - Last >= .25)
                    {
                        const auto Timings = SSWPerformanceCapture::ReadFrameTimings();
                        const FString Gpu = Timings.GpuMs > 0.0
                            ? FString::Printf(TEXT("%.1f ms"), Timings.GpuMs) : TEXT("unavailable");
                        Cached = FText::FromString(FString::Printf(
                            TEXT("Frame %.1f ms   Game %.1f ms   Render %.1f ms   GPU %s"),
                            Timings.FrameMs, Timings.GameMs, Timings.RenderMs, *Gpu));
                        Last = Now;
                    }
                    return Cached;
                })
            ]
        ];
    Viewport->AddViewportWidgetForPlayer(LocalPlayer, OrionFrameTimings.ToSharedRef(), 90);
}

void AStarshatterWarsCharacter::HideOrionFrameTimings()
{
    if (ULocalPlayer* LocalPlayer = OrionFrameTimingsPlayer.Get())
        if (OrionFrameTimings.IsValid() && LocalPlayer->ViewportClient)
            LocalPlayer->ViewportClient->RemoveViewportWidgetForPlayer(LocalPlayer, OrionFrameTimings.ToSharedRef());
    OrionFrameTimings.Reset();
    OrionFrameTimingsPlayer.Reset();
}

AActor* AStarshatterWarsCharacter::ResolveOrionCabinInteraction() const
{
    AActor* Best = nullptr;
    double BestDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionCabinControl> It(GetWorld()); It; ++It)
    {
        double Distance = 0.0;
        if (It->CanUse(*this, Distance) && Distance < BestDistance)
        {
            Best = *It;
            BestDistance = Distance;
        }
    }
    if (Best)
        return Best;

    const auto ConsiderDoor = [this, &Best, &BestDistance](auto* Door)
    {
        double Distance = 0.0;
        if (Door->CanInteract(*this, Distance) && Distance < BestDistance)
        {
            Best = Door;
            BestDistance = Distance;
        }
    };
    for (TActorIterator<AOrionCabinetDoorActor> It(GetWorld()); It; ++It)
        ConsiderDoor(*It);
    for (TActorIterator<APersonnelSlidingDoor> It(GetWorld()); It; ++It)
        ConsiderDoor(*It);
    return Best;
}

void AStarshatterWarsCharacter::UpdateOrionInteraction()
{
    if (WatchPanel.IsValid() && WatchPanel->IsInViewport()) return;
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    const auto* PC = Cast<APlayerController>(GetController());
    if (PC && PC->WasInputKeyJustPressed(EKeys::X) &&
        (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift))
        && !OrionCasinoGame.IsValid() && !TongitsPanel.IsValid() && GetActivePoseAction().IsNone())
    {
        if (auto* Hatch = Cast<APersonnelSlidingDoor>(ResolveOrionCabinInteraction()))
        {
            if (Hatch->DebugEntry(*this))
            {
                ShowOrionInteraction(INVTEXT("Command override â€¢ single passage"));
                return;
            }
        }
    }
#endif
    const double Now = FPlatformTime::Seconds();
    const bool bTimedFeedback = OrionInteractionWidget.IsValid()
        && OrionInteractionExpiry < TNumericLimits<double>::Max();
    if (bTimedFeedback && Now < OrionInteractionExpiry)
        return;
    if (bTimedFeedback)
        HideOrionInteraction();
    if (OrionCasinoGame.IsValid() || TongitsPanel.IsValid() || !GetActivePoseAction().IsNone() || Now < NextOrionFocusCheck)
        return;
    NextOrionFocusCheck = Now + .12;

    if (OrionActionMenu.IsValid())
        return;

    TArray<FOrionAction> Choices;
    ResolveOrionInteraction(false, &Choices);
    const FText Prompt = Choices.Num() > 1 ? INVTEXT("[E] Choose action")
        : Choices.IsEmpty() ? FText::GetEmpty() : Choices[0].Label;
    if (Prompt.IsEmpty())
        HideOrionInteraction();
    else
        ShowOrionInteraction(Prompt, 0.0);
}

void AStarshatterWarsCharacter::ShowOrionInteraction(const FText& Text, double Duration)
{
    const auto* PC = Cast<APlayerController>(GetController());
    ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
    UGameViewportClient* Viewport = LocalPlayer ? LocalPlayer->ViewportClient : nullptr;
    if (!bUseOrionWalkCamera || !Viewport)
        return;

    // Aboard ship the flight HUD is hidden. Reuse its information panel
    // geometry, glass and caption font without sending a ship radio message.
    const bool bDenied = Text.ToString().StartsWith(TEXT("ACCESS DENIED"));
    if (OrionInteractionText.ToString().StartsWith(TEXT("ACCESS DENIED")) != bDenied)
        HideOrionInteraction();
    OrionInteractionText = Text;
    OrionInteractionExpiry = Duration > 0.0 ? FPlatformTime::Seconds() + Duration : TNumericLimits<double>::Max();
    if (OrionInteractionWidget.IsValid())
        return;

    OrionInteractionPlayer = LocalPlayer;
    const TWeakObjectPtr<AStarshatterWarsCharacter> Character(this);
    if (bDenied)
    {
        OrionInteractionWidget = SNew(SBox)
            .HAlign(HAlign_Center).VAlign(VAlign_Bottom).Visibility(EVisibility::HitTestInvisible)
            [
                SNew(SBox).WidthOverride(FlightPanelStyle::CenterPanelWidth).HeightOverride(124.f)
                [
                    SNew(SBorder).BorderImage(&FlightPanelStyle::Glass()).Padding(12.f)
                    .VAlign(VAlign_Center)
                    [
                        SNew(STextBlock).AutoWrapText(true).Font(MissionUIStyle::GetCaptionFont(12))
                        .Text_Lambda([Character]() {
                            return Character.IsValid() ? Character->OrionInteractionText : FText::GetEmpty();
                        })
                    ]
                ]
            ];
        Viewport->AddViewportWidgetForPlayer(LocalPlayer, OrionInteractionWidget.ToSharedRef(), 95);
        return;
    }
    OrionInteractionWidget = SNew(SBox)
        .HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, 0, 96))
        .Visibility(EVisibility::HitTestInvisible)
        [
            SNew(SBorder).Padding(FMargin(8.f, 3.f))
            .BorderBackgroundColor(FLinearColor(.035f, .055f, .075f, .92f))
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [
                    SNew(SBorder)
                    .Visibility_Lambda([Character]()
                    {
                        return Character.IsValid() && Character->OrionInteractionText.ToString().StartsWith(TEXT("[E] "))
                            ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
                    })
                    .Padding(FMargin(4.f, 1.f))
                    .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                    .BorderBackgroundColor(FLinearColor(.9f, .93f, .96f))
                    [
                        SNew(STextBlock)
                        .Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
                        .ColorAndOpacity(FSlateColor(FLinearColor(.04f, .06f, .08f)))
                        .Text(INVTEXT("E"))
                    ]
                ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(5.f, 0.f, 0.f, 0.f)
                [
                    SNew(STextBlock)
                    .Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
                    .Text_Lambda([Character]()
                    {
                        if (!Character.IsValid())
                            return FText::GetEmpty();

                        const FText& Text = Character->OrionInteractionText;
                        const FString Label = Text.ToString();
                        return Label.StartsWith(TEXT("[E] ")) ? FText::FromString(Label.RightChop(4)) : Text;
                    })
                ]
            ]
        ];
    Viewport->AddViewportWidgetForPlayer(LocalPlayer, OrionInteractionWidget.ToSharedRef(), 95);
}

void AStarshatterWarsCharacter::HideOrionInteraction()
{
    if (ULocalPlayer* LocalPlayer = OrionInteractionPlayer.Get())
        if (OrionInteractionWidget.IsValid() && LocalPlayer->ViewportClient)
            LocalPlayer->ViewportClient->RemoveViewportWidgetForPlayer(LocalPlayer, OrionInteractionWidget.ToSharedRef());
    OrionInteractionWidget.Reset();
    OrionInteractionPlayer.Reset();
}

void AStarshatterWarsCharacter::EndPlay(const EEndPlayReason::Type Reason)
{
    if (WatchPanel.IsValid()) WatchPanel->RemoveFromParent();
    if (OrionAnimationMenu)
        OrionAnimationMenu->Close();
    GetWorldTimerManager().ClearTimer(OrionVitalsTimer);
    SaveOrionHealthProfile();
    HideHyperConditionOverlay();
    CloseOrionActionMenu();
    CloseTongitsTable();
    if (OrionCasinoGame.IsValid()) OrionCasinoGame->Leave();
    if (APinballMachineActor* Machine = OrionPinball.Get())
        Machine->Close();
    HideOrionInteraction();
    StopOrionGaitTransition();
    HideOrionFrameTimings();
    SetOrionCloseView(false);
    Super::EndPlay(Reason);
}

bool AStarshatterWarsCharacter::AttachEquipment(USceneComponent* Equipment, ESSWEquipmentMount Mount,
    const FTransform& Offset)
{
    if (!IsValid(Equipment) || Offset.ContainsNaN())
        return false;

    FName Socket;
    FName Bone;
    switch (Mount)
    {
    case ESSWEquipmentMount::RightHand:
        Socket = TEXT("weapon_r");
        Bone = TEXT("hand_r");
        break;
    case ESSWEquipmentMount::LeftHand:
        Socket = TEXT("weapon_l");
        Bone = TEXT("hand_l");
        break;
    case ESSWEquipmentMount::Back:
        Socket = TEXT("weapon_back");
        Bone = TEXT("spine_05");
        break;
    case ESSWEquipmentMount::Chest:
        Socket = TEXT("equipment_chest");
        Bone = TEXT("spine_04");
        break;
    case ESSWEquipmentMount::LeftThigh:
        Socket = TEXT("equipment_thigh_l");
        Bone = TEXT("thigh_l");
        break;
    case ESSWEquipmentMount::RightThigh:
        Socket = TEXT("equipment_thigh_r");
        Bone = TEXT("thigh_r");
        break;
    case ESSWEquipmentMount::Hip:
        Socket = TEXT("weapon_hip");
        Bone = TEXT("pelvis");
        break;
    default:
        return false;
    }

    for (USkeletalMeshComponent* Body : {PilotSleepBody.Get(), GetMesh()})
    {
        if (!IsValid(Body))
            continue;
        const FName Anchor = Body->DoesSocketExist(Socket) ? Socket : Bone;
        if (!Body->DoesSocketExist(Anchor) ||
            !Equipment->AttachToComponent(Body, FAttachmentTransformRules::SnapToTargetNotIncludingScale, Anchor))
            continue;

        Equipment->SetRelativeLocationAndRotation(Offset.GetLocation(), Offset.GetRotation());
        MountedEquipment.RemoveAll([&](const FMountedEquipment& Entry)
        {
            return !Entry.Component.IsValid() || Entry.Component.Get() == Equipment;
        });
        MountedEquipment.Add({Equipment, Mount, Offset});
        return true;
    }
    return false;
}

void AStarshatterWarsCharacter::ApplyOrionBeltMovement(float DeltaSeconds, FVector, FVector)
{
    if (!OrionMover)
        MoveWithOrionBelt(DeltaSeconds);
}

void AStarshatterWarsCharacter::MoveWithOrionBelt(float DeltaSeconds)
{
    auto* Movement = GetCharacterMovement();
    if (!Movement || !Movement->UpdatedComponent || !Movement->IsMovingOnGround() ||
        GetLocalRole() == ROLE_SimulatedProxy || !GetActivePoseAction().IsNone())
        return;

    const FVector Before = GetActorLocation();
    FVector Offset = FVector::ZeroVector;
    const USceneComponent* Base = Cast<UPrimitiveComponent>(GetMovementBaseObject());
    while (Base && !Base->IsA<UOrionLaunchBayComponent>())
        Base = Base->GetAttachParent();
    if (const auto* Bay = Cast<UOrionLaunchBayComponent>(Base))
    {
        Offset = Bay->DeckCarryAt(Before, DeltaSeconds);
    }
    else
    {
        // Standalone walkways and the first step before Mover binds a deck.
        TArray<FOverlapResult> Nearby;
        GetWorld()->OverlapMultiByObjectType(Nearby, Before, FQuat::Identity,
            FCollisionObjectQueryParams(ECC_WorldDynamic), FCollisionShape::MakeSphere(2.f),
            FCollisionQueryParams(SCENE_QUERY_STAT(OrionRiderZone), false, this));
        for (const FOverlapResult& Result : Nearby)
            if (const auto* Belt = Cast<AOrionMovingWalkway>(Result.GetActor()))
            {
                Offset = Belt->GetRiderOffset(Before, DeltaSeconds);
                if (!Offset.IsNearlyZero()) break;
            }
    }
    if (Offset.IsNearlyZero()) return;
    FHitResult Hit;
    Movement->SafeMoveUpdatedComponent(Offset, Movement->UpdatedComponent->GetComponentQuat(), true, Hit);
    OrionBeltOffset += GetActorLocation() - Before;
}

void AStarshatterWarsCharacter::BeginPlay()
{
    Super::BeginPlay();
    OnCharacterMovementUpdated.AddUniqueDynamic(this, &AStarshatterWarsCharacter::ApplyOrionBeltMovement);
}

//////////////////////////////////////////////////////////////////////////
// Input

void AStarshatterWarsCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
    if (!GetWorldTimerManager().IsTimerActive(OrionVitalsTimer))
        GetWorldTimerManager().SetTimer(OrionVitalsTimer, this, &AStarshatterWarsCharacter::UpdateOrionVitals, 1.f, true);
    auto* Guide = FindComponentByClass<UOrionDeckGuide>();
    if (!Guide)
    {
        Guide = NewObject<UOrionDeckGuide>(this);
        Guide->RegisterComponent();
    }
    PlayerInputComponent->BindKey(EKeys::M, IE_Pressed, Guide, &UOrionDeckGuide::Toggle);
	PlayerInputComponent->BindKey(FInputChord(EKeys::F10), IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionFrameTimings);
	PlayerInputComponent->BindKey(FInputChord(EKeys::L), IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionAnimationMenu);
	PlayerInputComponent->BindKey(EKeys::E, IE_Pressed, this, &AStarshatterWarsCharacter::UseReadyRoomTerminal);
    PlayerInputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AStarshatterWarsCharacter::FireOrionGroundShot).bConsumeInput = false;
    PlayerInputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &AStarshatterWarsCharacter::StartOrionGroundAim).bConsumeInput = false;
    PlayerInputComponent->BindKey(EKeys::RightMouseButton, IE_Released, this, &AStarshatterWarsCharacter::StopOrionGroundAim).bConsumeInput = false;
    PlayerInputComponent->BindKey(EKeys::P, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionProne);
    PlayerInputComponent->BindKey(EKeys::RightControl, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleCrouchLatch);
    PlayerInputComponent->BindKey(EKeys::RightShift, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleSprintLatch);
    PlayerInputComponent->BindKey(EKeys::Equals, IE_Pressed, this, &AStarshatterWarsCharacter::AdjustPaceUp);
    PlayerInputComponent->BindKey(EKeys::Hyphen, IE_Pressed, this, &AStarshatterWarsCharacter::AdjustPaceDown);
    PlayerInputComponent->BindKey(EKeys::Q, IE_Pressed, this, &AStarshatterWarsCharacter::SwitchOrionShoulder);
    PlayerInputComponent->BindKey(EKeys::B, IE_Pressed, this, &AStarshatterWarsCharacter::BeginOrionRearView);
    PlayerInputComponent->BindKey(EKeys::B, IE_Released, this, &AStarshatterWarsCharacter::EndOrionRearView);
    PlayerInputComponent->BindKey(EKeys::F, IE_Pressed, this, &AStarshatterWarsCharacter::UseReadyRoomTerminal);
    PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Left, IE_Pressed, this, &AStarshatterWarsCharacter::UseReadyRoomTerminal);
    PlayerInputComponent->BindKey(EKeys::Gamepad_Special_Right, IE_Pressed, this, &AStarshatterWarsCharacter::ExitWalkthrough);
    PlayerInputComponent->BindKey(EKeys::Gamepad_FaceButton_Right, IE_Pressed, this, &AStarshatterWarsCharacter::DodgeOrion);
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    PlayerInputComponent->BindKey(FInputChord(EKeys::X, true, false, false, false), IE_Pressed,
        this, &AStarshatterWarsCharacter::DodgeOrion);
#endif
    PlayerInputComponent->BindKey(EKeys::X, IE_Pressed, this, &AStarshatterWarsCharacter::DodgeOrion);
    PlayerInputComponent->BindKey(EKeys::J, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionJetpack);
    PlayerInputComponent->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &AStarshatterWarsCharacter::ZoomOrionIn).bConsumeInput = false;
    PlayerInputComponent->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &AStarshatterWarsCharacter::ZoomOrionOut).bConsumeInput = false;
    PlayerInputComponent->BindKey(EKeys::MiddleMouseButton, IE_Pressed, this, &AStarshatterWarsCharacter::BeginOrionRearView);
    PlayerInputComponent->BindKey(EKeys::MiddleMouseButton, IE_Released, this, &AStarshatterWarsCharacter::EndOrionRearView);
    PlayerInputComponent->BindKey(EKeys::Gamepad_LeftThumbstick, IE_Pressed, this, &AStarshatterWarsCharacter::StartOrionCrouch);
    PlayerInputComponent->BindKey(EKeys::Gamepad_LeftThumbstick, IE_Released, this, &AStarshatterWarsCharacter::StopOrionCrouch);
    PlayerInputComponent->BindKey(EKeys::LeftControl, IE_Pressed, this, &AStarshatterWarsCharacter::StartOrionCrouch);
    PlayerInputComponent->BindKey(EKeys::LeftControl, IE_Released, this, &AStarshatterWarsCharacter::StopOrionCrouch);
    PlayerInputComponent->BindKey(EKeys::H, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionCarryItem);
    PlayerInputComponent->BindKey(EKeys::G, IE_Pressed, this, &AStarshatterWarsCharacter::ToggleOrionEquipmentMenu);
	PlayerInputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AStarshatterWarsCharacter::ExitWalkthrough);
	// Add Input Mapping Context
	if (APlayerController* PlayerController = Cast<APlayerController>(GetController()))
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PlayerController->GetLocalPlayer()))
		{
            // Register the authored mapping directly. Duplicating a migrated IMC
            // can discard its original move/look/jump mappings during PostLoad.
            if (!DefaultMappingContext)
                DefaultMappingContext = LoadObject<UInputMappingContext>(nullptr,
                    TEXT("/Game/ThirdPerson/Input/IMC_Default.IMC_Default"));
            if (DefaultMappingContext)
                Subsystem->AddMappingContext(DefaultMappingContext, 1199);
            ActiveMappingContext = NewObject<UInputMappingContext>(this);
            OrionInformationAction = NewObject<UInputAction>(this);
            ActiveMappingContext->MapKey(OrionInformationAction, EKeys::I);
            OrionPerspectiveAction = NewObject<UInputAction>(this);
            OrionPrecisionWalkAction = NewObject<UInputAction>(this);
            OrionSprintAction = NewObject<UInputAction>(this);
            ActiveMappingContext->MapKey(OrionPerspectiveAction, EKeys::V);
            ActiveMappingContext->MapKey(OrionPerspectiveAction, EKeys::Gamepad_Special_Left);
            ActiveMappingContext->MapKey(OrionPrecisionWalkAction, EKeys::CapsLock);
            ActiveMappingContext->MapKey(OrionSprintAction, EKeys::LeftShift);
            ActiveMappingContext->MapKey(OrionSprintAction, EKeys::Gamepad_RightThumbstick);
            Subsystem->AddMappingContext(ActiveMappingContext, 1200);
		}
	}
	
	// Set up action bindings
	if (UEnhancedInputComponent* EnhancedInputComponent = Cast<UEnhancedInputComponent>(PlayerInputComponent)) {
        if (OrionInformationAction)
            EnhancedInputComponent->BindAction(OrionInformationAction, ETriggerEvent::Started,
                this, &AStarshatterWarsCharacter::ToggleOrionInformation);

        if (OrionPerspectiveAction)
            EnhancedInputComponent->BindAction(OrionPerspectiveAction, ETriggerEvent::Started,
                this, &AStarshatterWarsCharacter::ToggleOrionPerspective);
        if (OrionPrecisionWalkAction)
            EnhancedInputComponent->BindAction(OrionPrecisionWalkAction, ETriggerEvent::Started,
                this, &AStarshatterWarsCharacter::ToggleOrionPrecisionWalk);
        if (OrionSprintAction)
        {
            EnhancedInputComponent->BindAction(OrionSprintAction, ETriggerEvent::Started, this, &AStarshatterWarsCharacter::BeginOrionSprint);
            EnhancedInputComponent->BindAction(OrionSprintAction, ETriggerEvent::Completed, this, &AStarshatterWarsCharacter::EndOrionSprint);
            EnhancedInputComponent->BindAction(OrionSprintAction, ETriggerEvent::Canceled, this, &AStarshatterWarsCharacter::EndOrionSprint);
        }

		// Jumping
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Started, this, &AStarshatterWarsCharacter::JumpOrTraverse);
		EnhancedInputComponent->BindAction(JumpAction, ETriggerEvent::Completed, this, &ACharacter::StopJumping);

		// Moving
		EnhancedInputComponent->BindAction(MoveAction, ETriggerEvent::Triggered, this, &AStarshatterWarsCharacter::Move);

		// Looking
		EnhancedInputComponent->BindAction(LookAction, ETriggerEvent::Triggered, this, &AStarshatterWarsCharacter::Look);
	}
	else
	{
		UE_LOG(LogTemplateCharacter, Error, TEXT("'%s' Failed to find an Enhanced Input component! This template is built to use the Enhanced Input system. If you intend to use the legacy system, then you will need to update this C++ file."), *GetNameSafe(this));
	}
}

void AStarshatterWarsCharacter::RemoveGroundInputMapping()
{
	if (APlayerController* PC = Cast<APlayerController>(GetController()))
		if (auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
        {
            if (ActiveMappingContext)
            {
                Input->RemoveMappingContext(ActiveMappingContext);
                if (DefaultMappingContext) Input->RemoveMappingContext(DefaultMappingContext);
            }
        }
	ActiveMappingContext = nullptr;
}

void AStarshatterWarsCharacter::UnPossessed()
{
    if (auto* Guide = FindComponentByClass<UOrionDeckGuide>()) Guide->Cancel();
    if (OrionAnimationMenu)
        OrionAnimationMenu->Close();
    SaveOrionHealthProfile();
    HideHyperConditionOverlay();
    CloseOrionActionMenu();
    HideOrionInteraction();
    ResetGroundInput();
    SetOrionCloseView(false);
    HideOrionFrameTimings();
    StopOrionGaitTransition();
    RemoveGroundInputMapping();
	Super::UnPossessed();
}

void AStarshatterWarsCharacter::NotifyHit(UPrimitiveComponent* MyComp, AActor* Other,
    UPrimitiveComponent* OtherComp, bool bSelfMoved, FVector HitLocation, FVector HitNormal,
    FVector NormalImpulse, const FHitResult& Hit)
{
    Super::NotifyHit(MyComp, Other, OtherComp, bSelfMoved, HitLocation, HitNormal, NormalImpulse, Hit);
    if (!IsLocallyControlled() || MyComp != GetCapsuleComponent() || !OtherComp ||
        !Hit.bBlockingHit || FMath::Abs(HitNormal.Z) > .6 || LastWalkBlockLog + 1.0 > GetWorld()->GetTimeSeconds())
        return;
    LastWalkBlockLog = GetWorld()->GetTimeSeconds();
    const auto* HitMesh = Cast<UStaticMeshComponent>(OtherComp);
    UE_LOG(LogTemplateCharacter, Display, TEXT("[WalkBlock] actor=%s part=%s mesh=%s instance=%d walker=%s hit_local=%s normal=%s"),
        *GetNameSafe(Other), *OtherComp->GetName(), *GetNameSafe(HitMesh ? HitMesh->GetStaticMesh().Get() : nullptr),
        Hit.Item, *GetActorLocation().ToString(),
        *OtherComp->GetComponentTransform().InverseTransformPosition(HitLocation).ToString(), *HitNormal.ToString());
}

void AStarshatterWarsCharacter::Move(const FInputActionValue& Value)
{
	// input is a Vector2D
    if (bOrionProne) return;
    const FVector2D MovementVector = Value.Get<FVector2D>();
    if (auto* Movement = Cast<UOrionCharacterMovement>(GetCharacterMovement()); bUseOrionWalkCamera && Movement)
        Movement->SetSprintInput((bOrionSprintHeld || bSprintLatch) && MovementVector.Y > .6f && GetActivePoseAction().IsNone());

	if (Controller != nullptr)
	{
		// find out which way is forward
		const FRotator Rotation = Controller->GetControlRotation();
		const FRotator YawRotation(0, Rotation.Yaw, 0);

		// get forward vector
		const FVector ForwardDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::X);
	
		// get right vector 
		const FVector RightDirection = FRotationMatrix(YawRotation).GetUnitAxis(EAxis::Y);

        if (MovementVector.Y > 0.6f && !bOrionSprintHeld && !bSprintLatch
            && TryAutoBoardFighter((ForwardDirection * MovementVector.Y + RightDirection * MovementVector.X).GetSafeNormal2D()))
            return;

		// add movement 
		AddMovementInput(ForwardDirection, MovementVector.Y);
		AddMovementInput(RightDirection, MovementVector.X);
	}
}

void AStarshatterWarsCharacter::Look(const FInputActionValue& Value)
{
	// input is a Vector2D
	FVector2D LookAxisVector = Value.Get<FVector2D>();
    if (bUseOrionWalkCamera && bFreeLook)
    {
        FreeLookOffset.Yaw = FMath::Clamp(FreeLookOffset.Yaw + LookAxisVector.X, -110., 110.);
        FreeLookOffset.Pitch = FMath::Clamp(FreeLookOffset.Pitch - LookAxisVector.Y, -55., 55.);
        return;
    }

	if (Controller != nullptr)
	{
		// add yaw and pitch input to controller
		AddControllerYawInput(LookAxisVector.X);
		AddControllerPitchInput(LookAxisVector.Y);
	}
}

AOrionPoseAnchorActor* AStarshatterWarsCharacter::FindOrionPoseAnchor() const
{
    auto* Movement = GetCharacterMovement();
    auto* Body = GetMesh();
    if (!Movement->IsMovingOnGround() || !Body->GetSkeletalMeshAsset())
        return nullptr;

    AOrionPoseAnchorActor* Nearest = nullptr;
    double MaxDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionPoseAnchorActor> It(GetWorld()); It; ++It)
    {
        const FVector Delta = It->GetActorLocation() - GetActorLocation();
        if (!It->PoseAnimation || It->PoseAnimation->GetSkeleton() != Body->GetSkeletalMeshAsset()->GetSkeleton()
            || FMath::Abs(Delta.Z) > 130.0
            || Delta.SizeSquared2D() >= FMath::Min(MaxDistance, FMath::Square(static_cast<double>(It->InteractionDistance))))
            continue;

        const FVector Eye = GetActorLocation() + FVector(0, 0, 55);
        const FVector BedSide(It->GetActorLocation().X, It->GetActorLocation().Y, Eye.Z);
        const FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionPoseAccess), false, this);
        if (GetWorld()->LineTraceTestByChannel(Eye, BedSide, ECC_GameTraceChannel1, Params)
            || GetWorld()->LineTraceTestByChannel(Eye, BedSide, ECC_Visibility, Params))
            continue;

        MaxDistance = Delta.SizeSquared2D();
        Nearest = *It;
    }
    return Nearest;
}

bool AStarshatterWarsCharacter::UseOrionPoseAnchor(AOrionPoseAnchorActor& Anchor)
{
    if (!BeginPoseAction(Anchor.PoseAction, Anchor.PoseAnimation, Anchor.GetActorTransform()))
        return false;

    if (auto* Seat = Cast<AChairActor>(&Anchor); Seat && IsValid(Seat->LinkedTerminal))
        if (auto* Player = Cast<APlayerController>(GetController()))
            Seat->LinkedTerminal->Activate(*Player, true);

    return true;
}

bool AStarshatterWarsCharacter::PlayOrionPanelReach()
{
    return StartOrionPanelReach({});
}

bool AStarshatterWarsCharacter::PlayOrionPanelReachAt(FVector Point)
{
    if (!HasOrionPilotBody() || !PilotSleepBody->DoesSocketExist(TEXT("index_03_r")) ||
        FVector::DistSquared(PilotSleepBody->GetSocketLocation(TEXT("upperarm_r")), Point) > FMath::Square(78.0))
        return false;
    return StartOrionPanelReach(Point, EPanelGesture::Keypad);
}

bool AStarshatterWarsCharacter::HasOrionPanelContact(FVector Point) const
{
    return HasOrionPilotBody() && PilotSleepBody->DoesSocketExist(TEXT("index_03_r")) &&
        FVector::DistSquared(PilotSleepBody->GetSocketLocation(TEXT("index_03_r")), Point) <= FMath::Square(5.0);
}

bool AStarshatterWarsCharacter::StartOrionPanelReach(TOptional<FVector> Point, EPanelGesture Gesture)
{
    if (!bUseOrionWalkCamera || !PilotSleepBody || !GetActivePoseAction().IsNone())
        return false;

    auto* Anim = Cast<UOrionPilotRetargetAnimInstance>(PilotSleepBody->GetAnimInstance());
    if (!Anim)
        return false;

    // Retargeted MetaHuman clips use the same right-arm layer and contact IK
    // as the original button press. Keep the press as a compatibility fallback.
    const TCHAR* Asset = nullptr;
    switch (Gesture)
    {
    case EPanelGesture::Keypad: Asset = TEXT("/Game/OrionWardrobe/Animation/MH_Orion_Keypad_Clicks.MH_Orion_Keypad_Clicks"); break;
    case EPanelGesture::On: Asset = TEXT("/Game/OrionWardrobe/Animation/MH_Orion_Toggle_Switch_on.MH_Orion_Toggle_Switch_on"); break;
    case EPanelGesture::Off: Asset = TEXT("/Game/OrionWardrobe/Animation/MH_Orion_Toggle_Switch_off.MH_Orion_Toggle_Switch_off"); break;
    case EPanelGesture::Rotate: Asset = TEXT("/Game/OrionWardrobe/Animation/MH_Orion_Knob_Rotate.MH_Orion_Knob_Rotate"); break;
    default: break;
    }
    if (Asset && Anim->StartPanelReach(LoadObject<UAnimSequence>(nullptr, Asset), Point))
        return true;
    static const TSoftObjectPtr<UAnimSequence> ReachClip(FSoftObjectPath(
        TEXT("/Game/OrionWardrobe/Animation/MH_MM_Orion_ButtonPushing.MH_MM_Orion_ButtonPushing")));
    return Anim->StartPanelReach(ReachClip.LoadSynchronous(), Point);
}

AActor* AStarshatterWarsCharacter::FindRecGameProp(FName MeshName) const
{
    auto* Player = Cast<APlayerController>(GetController());
    UWorld* World = GetWorld();
    if (!Player || !Player->IsLocalController() || !World)
        return nullptr;

    FVector View;
    FRotator Facing;
    Player->GetPlayerViewPoint(View, Facing);
    FHitResult Hit;
    const FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionRecGame), false, this);
    if (!World->LineTraceSingleByChannel(Hit, View, View + Facing.Vector() * 550.f, ECC_Visibility, Query))
        return nullptr;

    const auto* PropMesh = Cast<UStaticMeshComponent>(Hit.GetComponent());
    if (!PropMesh || !PropMesh->GetStaticMesh() || PropMesh->GetStaticMesh()->GetFName() != MeshName ||
        FVector::DistSquared(GetActorLocation(), Hit.ImpactPoint) > FMath::Square(240.))
        return nullptr;
    return Hit.GetActor();
}

bool AStarshatterWarsCharacter::OpenPinballCabinet(const AActor& Cabinet)
{
    APinballMachineActor* Machine = OrionPinball.Get();
    if (!Machine)
    {
        FActorSpawnParameters Spawn;
        Spawn.Owner = this;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        Machine = GetWorld()->SpawnActor<APinballMachineActor>(APinballMachineActor::StaticClass(), Cabinet.GetActorTransform(), Spawn);
        OrionPinball = Machine;
    }

    if (Machine && Machine->Open(Cast<APlayerController>(GetController())))
    {
        HideOrionInteraction();
        return true;
    }
    return false;
}

void AStarshatterWarsCharacter::OpenTongitsTable(bool bHandbook)
{
    auto* Player = Cast<APlayerController>(GetController());
    ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
    if (!Local || !Local->ViewportClient || TongitsPanel.IsValid())
        return;

    if (GetNetMode() != NM_Standalone) return;
    for (int32 Index = 0; !bHandbook && Index < 2; ++Index)
    {
        auto* Crew = GetWorld()->SpawnActor<ANPCTongitsActor>();
        if (!Crew || !Crew->Join(Index + 1))
        {
            if (Crew) Crew->Destroy();
            CloseTongitsTable();
            return;
        }
        Crew->SetOwner(this);
        TongitsCrew[Index] = Crew;
    }
    TongitsController = Player;
    TongitsViewport = Local->ViewportClient;
    bTongitsPreviousCursor = Player->bShowMouseCursor;
    HideOrionInteraction();
    TongitsPanel = bHandbook ? MakeOrionMWRHandbook(FSimpleDelegate::CreateUObject(this, &AStarshatterWarsCharacter::CloseTongitsTable)) : MakeOrionTongitsPanel(FSimpleDelegate::CreateUObject(this, &AStarshatterWarsCharacter::CloseTongitsTable), TongitsCrew[0].Get(), TongitsCrew[1].Get());
    Local->ViewportClient->AddViewportWidgetContent(TongitsPanel.ToSharedRef(), 1100);
    FInputModeUIOnly Mode;
    Mode.SetWidgetToFocus(TongitsPanel);
    Player->SetInputMode(Mode);
    Player->bShowMouseCursor = true;
}

void AStarshatterWarsCharacter::CloseTongitsTable()
{
    for (auto& Crew : TongitsCrew)
    {
        if (Crew.IsValid()) Crew->Destroy();
        Crew.Reset();
    }
    TSharedPtr<SWidget> Closing = MoveTemp(TongitsPanel);
    if (!Closing)
        return;

    if (auto* Viewport = TongitsViewport.Get())
        Viewport->RemoveViewportWidgetContent(Closing.ToSharedRef());
    if (auto* Player = TongitsController.Get())
    {
        Player->SetInputMode(FInputModeGameOnly());
        Player->bShowMouseCursor = bTongitsPreviousCursor;
    }
    TongitsController.Reset();
    TongitsViewport.Reset();
}

void AStarshatterWarsCharacter::UseReadyRoomTerminal()
{
    if (GetActivePoseAction() == TEXT("BoardFighter") || GetActivePoseAction() == TEXT("MaintenanceLadder"))
        return;
    if (WatchPanel.IsValid() && WatchPanel->IsInViewport()) return;
    if (OrionCasinoGame.IsValid() || TongitsPanel.IsValid()) return;
    if (OrionActionMenu.IsValid())
    {
        CloseOrionActionMenu();
        return;
    }

    TArray<FOrionAction> Choices;
    ResolveOrionInteraction(false, &Choices);
    if (Choices.Num() > 1)
        ShowOrionActionMenu(Choices);
    else if (!Choices.IsEmpty())
        ResolveOrionInteraction(true, nullptr, Choices[0].Action);
    else if (auto* Simulation = Sim::GetSim())
        if (auto* Fighter = Simulation->GetPlayerShip())
            if (auto* Aircraft = Cast<AFighterActor>(Fighter->GetNativePresentation()); Aircraft && Aircraft->SupportsBoardingLadder())
                if (FVector::DistSquared(GetActorLocation(), Aircraft->GetBoardingLadderAnchor().GetLocation()) <= FMath::Square(1200.0))
                {
                    auto* Carrier = Fighter->GetCarrier();
                    auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
                    ShowOrionInteraction(Orion && Orion->IsAwaitingFighterBoarding(*Fighter)
                        ? INVTEXT("Move closer to the boarding ladder")
                        : INVTEXT("The fighter is not ready for boarding"));
                }
}

namespace
{
class SOrionBerthActionMenu : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionBerthActionMenu) {}
        SLATE_DEFAULT_SLOT(FArguments, Content)
        SLATE_ARGUMENT(TArray<TSharedRef<SButton>>, Actions)
        SLATE_EVENT(FSimpleDelegate, OnDismiss)
    SLATE_END_ARGS()

    void Construct(const FArguments& Arguments)
    {
        Buttons = Arguments._Actions;
        Dismiss = Arguments._OnDismiss;
        ChildSlot[Arguments._Content.Widget];
    }

    FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent& Event) override
    {
        if (Event.GetKey() == EKeys::Escape || Event.GetKey() == EKeys::E ||
            Event.GetKey() == EKeys::F || Event.GetKey() == EKeys::Gamepad_FaceButton_Left)
        {
            Dismiss.ExecuteIfBound();
            return FReply::Handled();
        }

        if (Event.GetKey() != EKeys::Tab || Buttons.IsEmpty())
            return FReply::Unhandled();

        return Cycle(Event.GetUserIndex(), Event.IsShiftDown());
    }

    FReply OnMouseWheel(const FGeometry&, const FPointerEvent& Event) override
    {
        return Cycle(Event.GetUserIndex(), Event.GetWheelDelta() < 0.f);
    }

    FReply Cycle(int32 User, bool bReverse)
    {
        if (Buttons.IsEmpty()) return FReply::Unhandled();
        const auto Focused = FSlateApplication::Get().GetUserFocusedWidget(User);
        const int32 Current = Buttons.IndexOfByPredicate([&](const TSharedRef<SButton>& Button)
        {
            return &Button.Get() == Focused.Get();
        });
        const int32 Next = Current == INDEX_NONE
            ? (bReverse ? Buttons.Num() - 1 : 0)
            : (Current + Buttons.Num() + (bReverse ? -1 : 1)) % Buttons.Num();
        FSlateApplication::Get().SetUserFocus(User, Buttons[Next], EFocusCause::Navigation);
        return FReply::Handled();
    }

private:
    TArray<TSharedRef<SButton>> Buttons;
    FSimpleDelegate Dismiss;
};
}

void AStarshatterWarsCharacter::ShowOrionActionMenu(const TArray<FOrionAction>& Choices)
{
    auto* PC = Cast<APlayerController>(GetController());
    ULocalPlayer* LocalPlayer = PC ? PC->GetLocalPlayer() : nullptr;
    UGameViewportClient* Viewport = LocalPlayer ? LocalPlayer->ViewportClient : nullptr;
    if (!Viewport)
        return;

    HideOrionInteraction();
    const TWeakObjectPtr<AStarshatterWarsCharacter> Character(this);
    const TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
    TArray<TSharedRef<SButton>> Buttons;
    for (const FOrionAction& Choice : Choices)
    {
        const auto Button = SNew(SButton)
            .ContentPadding(FMargin(8.f, 3.f))
            .OnClicked_Lambda([Character, Action = Choice.Action]()
            {
                if (Character.IsValid())
                {
                    Character->CloseOrionActionMenu();
                    Character->ResolveOrionInteraction(true, nullptr, Action);
                }
                return FReply::Handled();
            })
            [
                SNew(STextBlock)
                .Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
                .Text(FText::FromString(Choice.Label.ToString().RightChop(4)))
            ];
        Buttons.Add(Button);
        Rows->AddSlot().AutoHeight().Padding(0.f, 2.f)[Button];
    }

    OrionActionMenu = SNew(SOrionBerthActionMenu)
        .Visibility(EVisibility::SelfHitTestInvisible)
        .Actions(Buttons)
        .OnDismiss(FSimpleDelegate::CreateUObject(this, &AStarshatterWarsCharacter::CloseOrionActionMenu))
        [
            SNew(SBox)
            .Visibility(EVisibility::SelfHitTestInvisible)
            .HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, 0, 96))
            [
                SNew(SBorder).Padding(5.f)
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        Rows
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(4.f, 5.f, 4.f, 2.f)
                    [
                        SNew(STextBlock)
                        .Visibility(EVisibility::HitTestInvisible)
                        .Font(FCoreStyle::GetDefaultFontStyle("Regular", 9))
                        .Text(INVTEXT("Tab / Shift+Tab: Cycle   Enter: Select"))
                    ]
                ]
            ]
        ];
    Viewport->AddViewportWidgetContent(OrionActionMenu.ToSharedRef(), 1000);
    OrionActionMenuController = PC;
    bOrionPreviousCursor = PC->bShowMouseCursor;
    PC->bShowMouseCursor = true;
    PC->SetIgnoreLookInput(true);
    PC->SetIgnoreMoveInput(true);
    FInputModeGameAndUI Mode;
    if (!Buttons.IsEmpty())
        Mode.SetWidgetToFocus(Buttons[0]);
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    Mode.SetHideCursorDuringCapture(false);
    PC->SetInputMode(Mode);
}

void AStarshatterWarsCharacter::CloseOrionActionMenu()
{
    if (!OrionActionMenu.IsValid())
        return;

    if (auto* PC = OrionActionMenuController.Get())
    {
        if (ULocalPlayer* LocalPlayer = PC->GetLocalPlayer(); LocalPlayer && LocalPlayer->ViewportClient)
            LocalPlayer->ViewportClient->RemoveViewportWidgetContent(OrionActionMenu.ToSharedRef());
        PC->bShowMouseCursor = bOrionPreviousCursor;
        PC->SetIgnoreLookInput(false);
        PC->SetIgnoreMoveInput(false);
        FInputModeGameAndUI Mode;
        if (ULocalPlayer* LocalPlayer = PC->GetLocalPlayer(); LocalPlayer && LocalPlayer->ViewportClient)
            Mode.SetWidgetToFocus(LocalPlayer->ViewportClient->GetGameViewportWidget());
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Mode.SetHideCursorDuringCapture(false);
        PC->SetInputMode(Mode);
    }
    OrionActionMenu.Reset();
    OrionActionMenuController.Reset();
}

FText AStarshatterWarsCharacter::ResolveOrionInteraction(bool bExecute, TArray<FOrionAction>* Choices, EOrionAction Selection)
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController())
        return {};

    const auto Matches = [Selection](EOrionAction Action)
    {
        return Selection == EOrionAction::Any || Selection == Action;
    };
    const auto Offer = [Choices](EOrionAction Action, const FText& Label)
    {
        if (Choices)
            Choices->Add({Action, Label});
        return Choices == nullptr;
    };

    if (GetActivePoseAction() == TEXT("BoardFighter") || GetActivePoseAction() == TEXT("MaintenanceLadder"))
        return {};

    if (Matches(EOrionAction::EndPose) && !GetActivePoseAction().IsNone())
    {
        const bool bSleeping = IsSleeping();
        const bool bSeated = GetActivePoseAction() == TEXT("Sit") || GetActivePoseAction() == TEXT("ZodiacSeat");
        if (bExecute)
        {
            EndPoseAction();
            if (bSleeping && !IsOrionPilotDressed())
                ShowOrionInteraction(INVTEXT("Use the cabin wardrobe to get dressed before leaving."), 5.0);
            else if (bSleeping || bSeated)
                ShowOrionInteraction(bSleeping ? INVTEXT("Out of bed") : INVTEXT("Standing"));
        }
        const FText Label = bSleeping ? INVTEXT("[E] Get up") : INVTEXT("[E] Stand up");
        Offer(EOrionAction::EndPose, Label);
        return Label;
    }

    if (Matches(EOrionAction::Watch))
    {
        int32 Circuit = INDEX_NONE;
        if (auto* Bay = UOrionWatch::Locate(*this, Circuit))
        {
            const FText Label = Circuit==2 ? INVTEXT("[E] Flight deck cameras") : Circuit ? INVTEXT("[E] Bridge watch cameras") : INVTEXT("[E] GROPOS security cameras");
            if (bExecute)
            {
                if (!UOrionWatch::Authorized(*this, Circuit))
                    ShowOrionInteraction(Circuit ? INVTEXT("Requires Command duty and rank 2 or above")
                        : INVTEXT("Requires Security duty and rank 2 or above"), 3.);
                else
                {
                    HideOrionInteraction();
                    WatchPanel = CreateWidget<UOrionWatch>(PC);
                    if (WatchPanel.IsValid()) WatchPanel->Open(*Bay,Circuit);
                }
            }
            if (Offer(EOrionAction::Watch,Label)) return Label;
        }
    }

    if (Matches(EOrionAction::MWRHandbook) && FindRecGameProp(TEXT("SM_OrionMWRHandbook")))
    {
        const FText Label=INVTEXT("[E] View How to Play");
        if (bExecute) OpenTongitsTable(true);
        Offer(EOrionAction::MWRHandbook,Label);
        return Label;
    }

    if (Matches(EOrionAction::Casino))
    {
        FTransform Mount;
        if (const auto* Station = AOrionCasino::Target(*PC, Mount))
        {
            const FText Label = FText::FromString(FString::Printf(TEXT("[E] Play %s"), Station->Title()));
            if (bExecute && !OrionCasinoGame.IsValid())
            {
                FActorSpawnParameters Args;
                Args.Owner = this;
                Args.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                if (auto* Game = GetWorld()->SpawnActor<AOrionCasino>(Station->GetClass(), Mount, Args))
                {
                    if (Game->Open(*PC))
                    {
                        OrionCasinoGame = Game;
                        HideOrionInteraction();
                    }
                    else Game->Destroy();
                }
            }
            Offer(EOrionAction::Casino, Label);
            return Label;
        }
    }

    if (Matches(EOrionAction::Tongits) && FindRecGameProp(TEXT("SM_Poker_Table")))
    {
        const FText Label = INVTEXT("[E] Play Tongits");
        if (bExecute)
            OpenTongitsTable();
        Offer(EOrionAction::Tongits, Label);
        return Label;
    }

    if (Matches(EOrionAction::Pinball))
    {
        if (const AActor* Cabinet = FindRecGameProp(TEXT("SM_Pinball_Machine")))
        {
            const FText Label = INVTEXT("[E] Play Quantum Drive");
            if (bExecute)
                OpenPinballCabinet(*Cabinet);
            Offer(EOrionAction::Pinball, Label);
            return Label;
        }
    }

    if (Matches(EOrionAction::ZodiacRamp) || Matches(EOrionAction::ZodiacSeat))
    {
        AZodiacShipActor* Nearest = nullptr;
        EOrionAction Action = EOrionAction::Any;
        double BestDistance = FMath::Square(240.);
        const FVector Feet = GetActorLocation() - GetActorUpVector() * GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        for (TActorIterator<AZodiacShipActor> It(GetWorld()); It; ++It)
        {
            if (!It->CanOperateRearRamp())
                continue;
            const auto Consider = [&](EOrionAction Candidate, const FVector& Point)
            {
                const double Distance = FVector::DistSquared(Feet, Point);
                if (Distance < BestDistance)
                {
                    BestDistance = Distance;
                    Action = Candidate;
                    Nearest = *It;
                }
            };
            if (Matches(EOrionAction::ZodiacRamp))
                Consider(EOrionAction::ZodiacRamp, It->GetRearRampApproach());
            if (Matches(EOrionAction::ZodiacSeat) && It->IsRearRampOpen())
                Consider(EOrionAction::ZodiacSeat, It->GetPilotSeatAnchor().GetLocation());
        }
        if (Nearest && Action == EOrionAction::ZodiacRamp)
        {
            const bool bOpen = !Nearest->IsRearRampRequestedOpen();
            const FText Label = bOpen ? INVTEXT("[E] Lower Zodiac ramp") : INVTEXT("[E] Raise Zodiac ramp");
            if (bExecute && !Nearest->RequestRearRamp(bOpen))
                ShowOrionInteraction(INVTEXT("The Zodiac ramp needs clear deck space"));
            if (Offer(Action, Label))
                return Label;
        }
        if (Nearest && Action == EOrionAction::ZodiacSeat)
        {
            const FText Label = INVTEXT("[E] Take Zodiac pilot seat");
            if (bExecute)
            {
                static const TSoftObjectPtr<UAnimSequence> SeatedClip(FSoftObjectPath(
                    TEXT("/Game/ThirdPerson/Animations/Orion/Pilots/MM_Orion_SittingTalking.MM_Orion_SittingTalking")));
                UAnimSequence* Clip = SeatedClip.LoadSynchronous();
                if (BeginPoseAction(TEXT("ZodiacSeat"), Clip, Nearest->GetPilotSeatAnchor(), false, .25f))
                {
                    if (auto* Player = GetMesh()->GetSingleNodeInstance())
                        Player->SetPlaying(false);
                    SeatedZodiac = Nearest;
                    Nearest->SetSwivelFacingFlight(true);
                }
                else
                    ShowOrionInteraction(INVTEXT("Unable to take the Zodiac pilot seat"));
            }
            if (Offer(Action, Label))
                return Label;
        }
    }

    if (Matches(EOrionAction::Board) && ActorHasTag(TEXT("GroundBriefing")))
    {
        TArray<UUserWidget*> Screens;
        UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
        for (UUserWidget* Screen : Screens)
            if (auto* Briefing = Cast<UMissionBriefingDlg>(Screen); Briefing && Briefing->TryLeaveGroundBriefing(*this, bExecute))
            {
                const FText Label = INVTEXT("[E] Proceed to assigned fighter");
                Offer(EOrionAction::Board, Label);
                return Label;
            }
    }

    if (Matches(EOrionAction::Board))
    if (Sim* Simulation = Sim::GetSim())
        if (Ship* Fighter = Simulation->GetPlayerShip())
            if (Ship* Carrier = Fighter->GetCarrier())
                if (auto* Orion = Cast<AOrionShipActor>(Carrier->GetNativePresentation());
                    Orion && !Cast<AZodiacShipActor>(Fighter->GetNativePresentation())
                    && Orion->TryBoardFighter(*Fighter, GetActorLocation(), false))
                {
                    if (bExecute)
                    {
                        if (auto* Aircraft = Cast<AFighterActor>(Fighter->GetNativePresentation()))
                        {
                            if (!BeginLadderClimb(Aircraft))
                                ShowOrionInteraction(INVTEXT("Unable to start the boarding animation"));
                            else
                                HideOrionInteraction();
                        }
                        else
                            bBoardedOrionFighter = Orion->TryBoardFighter(*Fighter, GetActorLocation());
                    }
                    const FText Label = INVTEXT("[E] Board fighter");
                    Offer(EOrionAction::Board, Label);
                    return Label;
                }

    if (Matches(EOrionAction::Ladder) && GetActivePoseAction().IsNone())
    {
        ASSWMaintenanceLadder* Best = nullptr;
        bool Down = false;
        double Nearest = TNumericLimits<double>::Max();
        for (TActorIterator<ASSWMaintenanceLadder> It(GetWorld()); It; ++It)
        {
            bool FromTop;
            double Distance;
            if (It->NearEnd(*this,FromTop,Distance) && Distance < Nearest)
            {
                Best = *It;
                Down = FromTop;
                Nearest = Distance;
            }
        }
        if (Best)
        {
            const FText Label = Down ? INVTEXT("[E] Climb down") : INVTEXT("[E] Climb up");
            Offer(EOrionAction::Ladder,Label);
            if (bExecute)
            {
                FText Reason;
                if (!Best->CanTraverse(*this,Down,Reason)) ShowOrionInteraction(Reason);
                else if (!BeginLadderClimb(nullptr,Best,Down)) ShowOrionInteraction(INVTEXT("Unable to climb"));
            }
            return Label;
        }
    }

    if (Matches(EOrionAction::RangeRetrieval))
    {
        FVector ViewLocation;
        FRotator ViewRotation;
        PC->GetPlayerViewPoint(ViewLocation, ViewRotation);
        FHitResult ButtonHit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionRangeButton), false, this);
        constexpr double Reach = 250.0;
        const FVector EyeLocation = GetPawnViewLocation();
        const FVector ViewDirection = ViewRotation.Vector();
        const double TraceDistance = FVector::Dist(ViewLocation, EyeLocation) + Reach;
        const FVector TraceEnd = ViewLocation + ViewDirection * TraceDistance;
        if (GetWorld()->LineTraceSingleByChannel(ButtonHit, ViewLocation, TraceEnd, ECC_Visibility, Query)
            && FVector::DistSquared(ButtonHit.ImpactPoint, EyeLocation) <= FMath::Square(Reach))
        {
            auto* Button = Cast<AOrionRangeRetrievalButton>(ButtonHit.GetActor());
            if (Button && Button->CanPress())
            {
                if (bExecute)
                    Button->Press();
                const FText Label = INVTEXT("[E] Move range target");
                if (Offer(EOrionAction::RangeRetrieval, Label))
                    return Label;
            }
        }
    }

    if (Matches(EOrionAction::RangeRound))
    {
        if (auto* Lane = AOrionRangeScore::FindFiringLane(*this); Lane && Lane->IsComplete())
        {
            const bool bClaim = Lane->HasUnclaimedScore();
            if (bExecute)
            {
                if (bClaim && !Lane->RedeemRound())
                    ShowOrionInteraction(INVTEXT("Could not save range round"));
                else if (!bClaim)
                    Lane->ResetScore();
            }
            const FText Label = bClaim ? INVTEXT("[E] Record range round") : INVTEXT("[E] Start new round");
            if (Offer(EOrionAction::RangeRound, Label))
                return Label;
        }
    }

    if (Matches(EOrionAction::SelectDeck))
    for (TActorIterator<AOrionLiftActor> It(GetWorld()); It; ++It)
        if (It->TryPressAimedDeck(*PC, bExecute))
        {
            const FText Label = INVTEXT("[E] Select deck");
            if (Offer(EOrionAction::SelectDeck, Label))
                return Label;
            break;
        }

    if (Matches(EOrionAction::Keypad))
    for (TActorIterator<AOrionDoorIdentificationPanel> It(GetWorld()); It; ++It)
        if (It->TryPressAimedKey(*this, *PC, bExecute))
        {
            const FText Label = INVTEXT("[E] Press key");
            if (Offer(EOrionAction::Keypad, Label))
                return Label;
            break;
        }

    if (Matches(EOrionAction::BedControl))
    for (TActorIterator<AOrionBedActor> It(GetWorld()); It; ++It)
        if (It->TryPressTemperatureButton(*this, *PC, bExecute))
        {
            if (bExecute)
                PlayOrionPanelReach();
            const FText Label = INVTEXT("[E] Use bed control");
            if (Offer(EOrionAction::BedControl, Label))
                return Label;
            break;
        }

    if (Matches(EOrionAction::Cabin))
    if (AActor* Target = ResolveOrionCabinInteraction())
    {
        if (auto* Fixture = Cast<AOrionCabinControl>(Target))
        {
            FText Prompt = INVTEXT("[E] Use fixture");
            if (Fixture->IsLightSwitch())
                Prompt = Fixture->AreLightsOn() ? INVTEXT("[E] Turn lights off") : INVTEXT("[E] Turn lights on");
            if (bExecute)
            {
                if (Fixture->IsLightSwitch())
                    StartOrionPanelReach({}, Fixture->AreLightsOn() ? EPanelGesture::Off : EPanelGesture::On);
                else if (Fixture->IsShower() || Fixture->IsSink())
                    StartOrionPanelReach({}, EPanelGesture::Rotate);
                Fixture->Use();
                if (Fixture->IsShower() && Fixture->IsWaterRunning())
                    OrionWetness = 1.f;
                if (Fixture->IsLightSwitch())
                    ShowOrionInteraction(Fixture->AreLightsOn() ? INVTEXT("Cabin lights on") : INVTEXT("Cabin lights off"));
            }
            if (Offer(EOrionAction::Cabin, Prompt))
                return Prompt;
        }
        else
        {
            auto* SlidingDoor = Cast<APersonnelSlidingDoor>(Target);
            auto* HingedDoor = Cast<AOrionCabinetDoorActor>(Target);
            if (HingedDoor && HingedDoor->IsWardrobe() && GetActivePoseAction().IsNone())
            {
                const FText Label = INVTEXT("[E] Use wardrobe");
                if (bExecute)
                {
                    TArray<UUserWidget*> Screens;
                    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
                    for (UUserWidget* Screen : Screens)
                        if (auto* Briefing = Cast<UMissionBriefingDlg>(Screen); Briefing && Briefing->OpenOrionWardrobe(*this))
                            break;
                }
                if (Choices)
                {
                    Choices->Reset();
                    Choices->Add({EOrionAction::Cabin, Label});
                }
                return Label;
            }
            else
            {
                if (SlidingDoor && !SlidingDoor->IsOpeningOrOpen())
                {
                    const FText Message = SlidingDoor->EntryFeedback(*this);
                    if (!Message.IsEmpty())
                    {
                        if (bExecute) ShowOrionInteraction(Message, 2.5);
                        if (Offer(EOrionAction::Cabin, Message)) return Message;
                        return FText::GetEmpty();
                    }
                }
                const bool bOpen = SlidingDoor ? SlidingDoor->IsOpeningOrOpen() : HingedDoor && HingedDoor->IsOpeningOrOpen();
                if (bExecute)
                {
                    if (SlidingDoor)
                    {
                        StartOrionPanelReach({}, EPanelGesture::Keypad);
                        SlidingDoor->ToggleDoor();
                    }
                    else if (HingedDoor)
                        HingedDoor->ToggleDoor();
                    ShowOrionInteraction(bOpen ? INVTEXT("Closing door") : INVTEXT("Opening door"));
                }
                const FText Label = bOpen ? INVTEXT("[E] Close door") : INVTEXT("[E] Open door");
                if (Offer(EOrionAction::Cabin, Label))
                    return Label;
            }
        }
    }

    if (Matches(EOrionAction::BeginPose))
    if (auto* Anchor = FindOrionPoseAnchor(); Anchor && (!bExecute || UseOrionPoseAnchor(*Anchor)))
    {
        const bool bSeat = Anchor->PoseAction == TEXT("Sit");
        if (bExecute && bSeat)
            ShowOrionInteraction(INVTEXT("[E] Stand up"), 0.0);
        const FText Label = bSeat ? INVTEXT("[E] Sit down") : INVTEXT("[E] Use berth");
        if (Offer(EOrionAction::BeginPose, Label))
            return Label;
    }

    if (Matches(EOrionAction::CallLift))
    for (TActorIterator<AOrionIslandElevator> It(GetWorld()); It; ++It)
        if (It->CallFromLanding(*this, bExecute))
        {
            if (bExecute) StartOrionPanelReach({}, EPanelGesture::Keypad);
            const FText Label = INVTEXT("[E] Call lift");
            if (Offer(EOrionAction::CallLift, Label))
                return Label;
            break;
        }

    if (!Matches(EOrionAction::Console))
        return {};

    AOrionReadyRoomTerminal* Nearest = nullptr;
    double BestDistance = TNumericLimits<double>::Max();
    for (TActorIterator<AOrionReadyRoomTerminal> It(GetWorld()); It; ++It)
    {
        if (It->bDisplayOnly || !It->IsInRange(*this))
            continue;
        const double Distance = FVector::DistSquared(GetActorLocation(), It->GetActorLocation());
        if (Distance < BestDistance)
        {
            Nearest = *It;
            BestDistance = Distance;
        }
    }
    if (!Nearest)
        return {};

    if (bExecute && Nearest->Activate(*PC))
        ShowOrionInteraction(INVTEXT("Console opened"));
    const FText Label = INVTEXT("[E] Use console");
    Offer(EOrionAction::Console, Label);
    return Label;
}

void AStarshatterWarsCharacter::ToggleOrionInformation()
{
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController() || OrionActionMenu.IsValid())
        return;

    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->ToggleOrionInformation(*PC))
        {
            if (Briefing->IsOrionInformationOpen() && IsValid(PilotSleepBody))
                if (auto* Anim = Cast<UOrionPilotRetargetAnimInstance>(PilotSleepBody->GetAnimInstance()))
                {
                    static const TSoftObjectPtr<UAnimSequence> WristTap(FSoftObjectPath(
                        TEXT("/Game/OrionWardrobe/Animation/MH_MM_Orion_WristTap.MH_MM_Orion_WristTap")));
                    Anim->StartPanelReach(WristTap.LoadSynchronous(), {}, true);
                }
            return;
        }
}

void AStarshatterWarsCharacter::ExitWalkthrough()
{
    if (OrionActionMenu.IsValid())
    {
        CloseOrionActionMenu();
        return;
    }
    auto* PC = Cast<APlayerController>(GetController());
    if (!PC || !PC->IsLocalController())
        return;

    TArray<UUserWidget*> Screens;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Screens, UMissionBriefingDlg::StaticClass(), false);
    for (UUserWidget* Widget : Screens)
    {
        if (auto* Briefing = Cast<UMissionBriefingDlg>(Widget); Briefing && Briefing->HandleOrionWalkthroughEscape(*PC))
            return;
    }
    UKismetSystemLibrary::QuitGame(this, PC, EQuitPreference::Quit, false);
}
