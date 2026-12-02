#include "OrionCorridorSectionActor.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

AOrionCorridorSectionActor::AOrionCorridorSectionActor()
{
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("CorridorAnchor")));
    DeckAndWalls = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DeckAndWalls"));
    Ceiling = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Ceiling"));
    DeckGuides = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DeckGuides"));

    static const ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> Plane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    for (UInstancedStaticMeshComponent* Part : {DeckAndWalls.Get(), Ceiling.Get()})
    {
        Part->SetupAttachment(GetRootComponent());
        Part->SetStaticMesh(Cube.Object);
        Part->SetCollisionProfileName(TEXT("BlockAll"));
    }
    DeckGuides->SetupAttachment(GetRootComponent());
    DeckGuides->SetStaticMesh(Plane.Object);
    DeckGuides->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DeckGuides->SetCastShadow(false);
}

void AOrionCorridorSectionActor::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    RebuildSection();
}

void AOrionCorridorSectionActor::RebuildSection()
{
    DeckAndWalls->ClearInstances();
    Ceiling->ClearInstances();
    DeckGuides->ClearInstances();
    const float Length = Section.Length;
    const float Width = Section.Width;
    const auto Piece = [](const FVector& Center, const FVector& Size)
    {
        return FTransform(FQuat::Identity, Center, Size / 100.0);
    };

    if (!Section.bUseExistingStructure)
    {
        DeckAndWalls->SetMaterial(0, Section.StructureMaterial);
        Ceiling->SetMaterial(0, Section.CeilingMaterial);
        DeckAndWalls->AddInstance(Piece(FVector(0, 0, -10), FVector(Length, Width, 20)));
        for (const float Side : {-1.f, 1.f})
            DeckAndWalls->AddInstance(Piece(FVector(0, Side * (Width * .5 + 6), Section.Height * .5),
                                              FVector(Length, 12, Section.Height)));
        Ceiling->AddInstance(Piece(FVector(0, 0, Section.Height + 7), FVector(Length, Width, 14)));
    }

    // Some corridors have finish tiles laid over the structural deck datum.
    // Raise the non-colliding lens above those tiles and keep it clear of wall trim.
    const float Inset = FMath::Min(34.f, Width * .15f);
    for (const float Side : {-1.f, 1.f})
        DeckGuides->AddInstance(Piece(FVector(0, Side * (Width * .5f - Inset), 3.5),
                                       FVector(Length, 7.2, 100)));
    SetDeckGuideAlert(EOrionCorridorAlert::Normal);
}

void AOrionCorridorSectionActor::SetDeckGuideAlert(EOrionCorridorAlert Alert)
{
    UMaterialInterface* Lens = Section.NormalGuide;
    if (Alert == EOrionCorridorAlert::Yellow && Section.YellowGuide)
        Lens = Section.YellowGuide;
    else if (Alert == EOrionCorridorAlert::Red && Section.RedGuide)
        Lens = Section.RedGuide;
    DeckGuides->SetMaterial(0, Lens);
}
