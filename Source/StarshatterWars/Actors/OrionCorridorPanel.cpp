#include "OrionCorridorPanel.h"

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
    if (bHasDoor && DoorType)
    {
        FActorSpawnParameters Params;
        Params.Owner = this;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if (AActor* Door = GetWorld()->SpawnActor<AActor>(DoorType, DoorMount * GetActorTransform(), Params))
        {
            Door->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
            SpawnedDoor = Door;
        }
    }
}

void AOrionCorridorPanel::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    if (IsValid(SpawnedDoor))
    {
        SpawnedDoor->Destroy();
    }
    Super::EndPlay(EndPlayReason);
}
