#include "OrionCorridorPanel.h"
#include "PersonnelSlidingDoor.h"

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
    for (UStaticMeshComponent* Mesh : Meshes)
    {
        if (Mesh->ComponentHasTag(TEXT("OrionStripe")) && StripeMaterial)
        {
            Mesh->SetMaterial(0, StripeMaterial);
        }
        const bool bDoorInfill = Mesh->ComponentHasTag(TEXT("OrionDoorInfill"));
        const bool bWindowInfill = Mesh->ComponentHasTag(TEXT("OrionWindowInfill"));
        const bool bWindowGlass = Mesh->ComponentHasTag(TEXT("OrionWindowGlass"));
        if (bDoorInfill || bWindowInfill || bWindowGlass)
        {
            const bool bVisible = (!bDoorInfill || !bHasDoor)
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


void AOrionCorridorPanel::BeginPlay()
{
    Super::BeginPlay();
    InstallDoor();
}

void AOrionCorridorPanel::InstallDoor()
{
    if (!bHasDoor || IsValid(SpawnedDoor) || !GetWorld())
    {
        return;
    }

    UClass* Class = DoorType ? DoorType.Get() : APersonnelSlidingDoor::StaticClass();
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
