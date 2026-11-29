#include "OrionLaunchFloorPanels.h"

#include "Components/InstancedStaticMeshComponent.h"

AOrionLaunchFloorPanels::AOrionLaunchFloorPanels()
{
    PrimaryActorTick.bCanEverTick = false;
    Panels = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Panels"));
    Panels->SetMobility(EComponentMobility::Static);
    Panels->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Panels->SetGenerateOverlapEvents(false);
    SetRootComponent(Panels);
}
