#include "OrionCorridorPanel.h"
#include "PersonnelSlidingDoor.h"
#include "OrionHatchActor.h"
#include "OrionDuty.h"
#include "OrionRoomNumberPlaque.h"

#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Materials/MaterialInterface.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

void AOrionCorridorPanel::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    ApplyPanelSettings();
}

void AOrionCorridorPanel::PostInitializeComponents()
{
    Super::PostInitializeComponents();
    ApplyPanelSettings();
}

void AOrionCorridorPanel::ApplyPanelSettings()
{
    TInlineComponentArray<UStaticMeshComponent*> Meshes(this);
    static const FName StripeSlot(TEXT("OrionDeckStripe"));
    bool bHasIntegratedStripe = false;
    for (UStaticMeshComponent* Mesh : Meshes)
    {
        if (!StripeMaterial || !Mesh->GetStaticMesh())
            continue;
        if (Mesh->GetStaticMesh()->GetFName() == TEXT("SM_BedroomWallPanel"))
        {
            if (auto* Panel = LoadObject<UStaticMesh>(nullptr,
                TEXT("/Game/Models/Orion/Corridors/SM_OrionCorridorWall_RecessedStripe.SM_OrionCorridorWall_RecessedStripe")))
                Mesh->SetStaticMesh(Panel);
        }
        const int32 Slot = Mesh->GetMaterialIndex(StripeSlot);
        if (Slot != INDEX_NONE)
        {
            Mesh->SetMaterial(Slot, StripeMaterial);
            bHasIntegratedStripe = true;
        }
    }
    for (UStaticMeshComponent* Mesh : Meshes)
    {
        if (Mesh->ComponentHasTag(TEXT("OrionStripe")) && StripeMaterial)
        {
            Mesh->SetVisibility(!bHasIntegratedStripe);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            if (!bHasIntegratedStripe)
                Mesh->SetMaterial(0, StripeMaterial);
        }
        const bool bDoorInfill = Mesh->ComponentHasTag(TEXT("OrionDoorInfill"));
        const bool bDoubleDoorExtension = Mesh->ComponentHasTag(TEXT("OrionDoubleDoorExtension"));
        const bool bWindowInfill = Mesh->ComponentHasTag(TEXT("OrionWindowInfill"));
        const bool bWindowGlass = Mesh->ComponentHasTag(TEXT("OrionWindowGlass"));
        if (bDoorInfill || bDoubleDoorExtension || bWindowInfill || bWindowGlass)
        {
            const bool bVisible = (!bDoorInfill || (!bHasDoor && !bHasDoubleDoor))
                && (!bDoubleDoorExtension || !bHasDoubleDoor)
                && (!bWindowInfill || !bHasWindow) && (!bWindowGlass || bHasWindow);
            Mesh->SetVisibility(bVisible);
            Mesh->SetCollisionEnabled(bVisible ? ECollisionEnabled::QueryAndPhysics
                                               : ECollisionEnabled::NoCollision);
        }
        if (Mesh->ComponentHasTag(TEXT("OrionPicture")))
        {
            Mesh->SetStaticMesh(PictureType);
            Mesh->SetVisibility(bHasPicture && PictureType != nullptr);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        }
        if (Mesh->ComponentHasTag(TEXT("OrionIndicatorHousing")))
        {
            Mesh->SetVisibility(bShowDeckIndicator);
        }
    }

    TInlineComponentArray<UTextRenderComponent*> Labels(this);
    for (UTextRenderComponent* Label : Labels)
    {
        if (Label->ComponentHasTag(TEXT("OrionIndicatorText")))
        {
            Label->SetText(DeckIndicatorText);
            Label->SetVisibility(bShowDeckIndicator);
        }
    }
}


void AOrionCorridorPanel::UpdateDoorPlaques()
{
    // Native hatches carry their own two-sided labels. Only custom doors need a separate housing.
    const bool bNative = !DoorType || DoorType.Get() == APersonnelSlidingDoor::StaticClass() ||
        DoorType.Get() == AOrionHatchActor::StaticClass() ||
        (bHasDoubleDoor && !DoorType->IsChildOf(APersonnelSlidingDoor::StaticClass()));
    const bool bShowPlaque = !bNative && (bHasDoor || bHasDoubleDoor) && GetRootComponent();
    if (!bShowPlaque)
    {
        for (UStaticMeshComponent* Mesh : DoorPlaqueMeshes)
        {
            if (IsValid(Mesh))
                Mesh->DestroyComponent();
        }
        for (UTextRenderComponent* Text : DoorPlaqueLabels)
        {
            if (IsValid(Text))
                Text->DestroyComponent();
        }
        DoorPlaqueMeshes.Reset();
        DoorPlaqueLabels.Reset();
        return;
    }

    UStaticMesh* HousingMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    const auto* PlaqueDefaults = GetDefault<AOrionRoomNumberPlaque>();
    DoorPlaqueMeshes.SetNum(2);
    DoorPlaqueLabels.SetNum(2);
    const FQuat MountRotation = DoorMount.GetRotation().GetNormalized();
    const FText Label = DoorLabel.IsEmpty()
        ? NSLOCTEXT("OrionCorridor", "DoorLabel", "BULKHEAD") : DoorLabel;

    for (int32 Index = 0; Index < DoorPlaqueMeshes.Num(); ++Index)
    {
        const float Side = Index == 0 ? 1.f : -1.f;
        const FQuat Facing(FVector::UpVector, Side < 0.f ? UE_PI : 0.f);
        const FVector Anchor = DoorMount.GetLocation() + MountRotation.RotateVector(FVector(0, Side * 21.f, 145.f));
        const FQuat Rotation = MountRotation * Facing;
        UStaticMeshComponent* Housing = DoorPlaqueMeshes[Index];
        if (!IsValid(Housing))
        {
            Housing = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
            DoorPlaqueMeshes[Index] = Housing;
            Housing->SetupAttachment(GetRootComponent());
            Housing->SetMobility(EComponentMobility::Movable);
            Housing->SetStaticMesh(HousingMesh);
            Housing->SetMaterial(0, PlaqueDefaults->PanelMaterial);
            Housing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Housing->SetCanEverAffectNavigation(false);
            Housing->RegisterComponent();
        }
        Housing->SetRelativeTransform(FTransform(Rotation, Anchor, AOrionRoomNumberPlaque::GetPlaqueScale()));

        UTextRenderComponent* Text = DoorPlaqueLabels[Index];
        if (!IsValid(Text))
        {
            Text = NewObject<UTextRenderComponent>(this, NAME_None, RF_Transient);
            DoorPlaqueLabels[Index] = Text;
            Text->SetupAttachment(GetRootComponent());
            Text->SetMobility(EComponentMobility::Movable);
            Text->SetHorizontalAlignment(EHTA_Center);
            Text->SetVerticalAlignment(EVRTA_TextCenter);
            Text->SetWorldSize(AOrionRoomNumberPlaque::PlaqueTextSize);
            Text->SetTextRenderColor(PlaqueDefaults->LetterColor);
            Text->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Text->RegisterComponent();
        }
        Text->SetRelativeTransform(FTransform(Rotation * FQuat(FVector::UpVector, UE_HALF_PI),
            Anchor + Rotation.RotateVector(FVector(0, 5.5f, 0))));
        const FName Branch = FOrionDoorRule::SignBranch(FVector::ZeroVector, Label.ToString());
        const FColor* Tint = FOrionDoorRule::BranchTint(Branch);
        Text->SetTextRenderColor(Tint ? *Tint : PlaqueDefaults->LetterColor);
        Text->SetText(Tint ? FText::FromString(Branch.ToString().ToUpper() + TEXT("  /  ") + Label.ToString()) : Label);
        Text->SetWorldSize(AOrionRoomNumberPlaque::PlaqueTextSize);
        const FVector Extent = Text->GetTextLocalSize();
        Text->SetWorldSize(AOrionRoomNumberPlaque::PlaqueTextSize *
            FMath::Min3(1., 246. / FMath::Max(1., Extent.Y), 24. / FMath::Max(1., Extent.Z)));
    }
}

void AOrionCorridorPanel::BeginPlay()
{
    Super::BeginPlay();
    UpdateDoorPlaques();
    InstallDoor();
}

void AOrionCorridorPanel::InstallDoor()
{
    if ((!bHasDoor && !bHasDoubleDoor) || IsValid(SpawnedDoor) || !GetWorld())
    {
        return;
    }

    UClass* Class = DoorType ? DoorType.Get() : APersonnelSlidingDoor::StaticClass();
    if (bHasDoubleDoor && !Class->IsChildOf(APersonnelSlidingDoor::StaticClass()))
    {
        Class = APersonnelSlidingDoor::StaticClass();
    }
    // An authored mount supplies position and rotation; the standard leaf keeps its size.
    const FTransform LocalMount(DoorMount.GetRotation().GetNormalized(), DoorMount.GetLocation());
    const FTransform WorldMount = LocalMount * GetActorTransform();
    if (Class == APersonnelSlidingDoor::StaticClass() || Class == AOrionHatchActor::StaticClass())
    {
        const bool bBulkhead = bHasDoubleDoor && DoorLabel.ToString().Contains(TEXT("BULKHEAD"));
        const EOrionHatchType Type = bBulkhead ? EOrionHatchType::Bulkhead
            : bHasDoubleDoor ? EOrionHatchType::Double : EOrionHatchType::Single;
        // Live panels are attached to the launch bay layout component. Review panels use layout coordinates.
        const USceneComponent* LayoutRoot = GetRootComponent()->GetAttachParent();
        const FVector LocalCenter = LayoutRoot
            ? LayoutRoot->GetComponentTransform().InverseTransformPosition(WorldMount.GetLocation())
            : WorldMount.GetLocation();
        SpawnedDoor = AOrionHatchActor::InstallAtOpening(
            *this, WorldMount, LocalCenter, Type, bHasDoubleDoor ? 356.0 : 178.0, 218.0, bNormallyOpen);
        if (auto* Hatch = Cast<AOrionHatchActor>(SpawnedDoor))
        {
            Hatch->SetRoomLabel(DoorLabel);
            Hatch->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
        }
        return;
    }
    SpawnedDoor = GetWorld()->SpawnActorDeferred<AActor>(Class, WorldMount, this, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!SpawnedDoor)
    {
        return;
    }
    if (auto* SlidingDoor = Cast<APersonnelSlidingDoor>(SpawnedDoor))
    {
        auto* Leaf = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_.Fenris_Brig_Door150cm_01_"));
        if (bHasDoubleDoor)
        {
            SlidingDoor->ConfigureDoubleDoor();
        }
        if (bNormallyOpen)
        {
            SlidingDoor->bStartOpen = true;
            SlidingDoor->bOpenOnApproach = false;
        }
        SlidingDoor->FitLeaf(Leaf);
    }
    SpawnedDoor->FinishSpawning(WorldMount);
    SpawnedDoor->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
}

void AOrionCorridorPanel::Destroyed()
{
    if (IsValid(SpawnedDoor))
    {
        SpawnedDoor->Destroy();
    }
    Super::Destroyed();
}
