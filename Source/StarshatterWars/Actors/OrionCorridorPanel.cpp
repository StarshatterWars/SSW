#include "OrionCorridorPanel.h"
#include "PersonnelSlidingDoor.h"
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
                TEXT("/Game/Models/Orion/Corridors/SM_OrionCorridorWall_Stripe.SM_OrionCorridorWall_Stripe")))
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
    const bool bShowPlaque = (bHasDoor || bHasDoubleDoor) && GetRootComponent();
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
        Text->SetText(Label);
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
        SlidingDoor->FitLeaf(Leaf);
        if (StripeMaterial)
            SlidingDoor->SetDeckStripeMaterial(StripeMaterial);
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
