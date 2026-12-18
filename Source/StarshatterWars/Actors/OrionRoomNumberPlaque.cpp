#include "OrionRoomNumberPlaque.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

AOrionRoomNumberPlaque::AOrionRoomNumberPlaque()
{
    PlaqueMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaqueMesh"));
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("PlaqueAnchor")));
    PlaqueMesh->SetupAttachment(GetRootComponent());
    PlaqueMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    PlaqueMesh->SetCanEverAffectNavigation(false);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    PlaqueMesh->SetStaticMesh(Cube.Object);
    // Matches a 280 x 9 x 63 cm junction sign at half the height.
    PlaqueMesh->SetRelativeScale3D(GetPlaqueScale());

    static ConstructorHelpers::FObjectFinder<UMaterialInterface> DefaultPanel(
        TEXT("/Game/ThirdPerson/OrionWayfinding/M_OrionWayfindingRecCorridorSteel.M_OrionWayfindingRecCorridorSteel"));
    PanelMaterial = DefaultPanel.Object;

    NumberText = CreateDefaultSubobject<UTextRenderComponent>(TEXT("NumberText"));
    NumberText->SetupAttachment(GetRootComponent());
    NumberText->SetRelativeLocation(FVector(0, 5.5, 0));
    NumberText->SetRelativeRotation(FRotator(0, 90, 0));
    NumberText->SetHorizontalAlignment(EHTA_Center);
    NumberText->SetVerticalAlignment(EVRTA_TextCenter);
    NumberText->SetWorldSize(PlaqueTextSize);
    NumberText->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AOrionRoomNumberPlaque::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    PlaqueMesh->SetMaterial(0, PanelMaterial);
    NumberText->SetText(RoomNumber);
    NumberText->SetTextRenderColor(LetterColor);
    NumberText->SetWorldSize(PlaqueTextSize);
    const FVector Extent = NumberText->GetTextLocalSize();
    NumberText->SetWorldSize(PlaqueTextSize * FMath::Min3(1.,246./FMath::Max(1.,Extent.Y),24./FMath::Max(1.,Extent.Z)));
}
