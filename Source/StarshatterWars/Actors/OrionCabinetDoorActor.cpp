#include "OrionCabinetDoorActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"

AOrionCabinetDoorActor::AOrionCabinetDoorActor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("HingeAnchor")));
    Pivot = CreateDefaultSubobject<USceneComponent>(TEXT("SwingPivot"));
    Pivot->SetupAttachment(GetRootComponent());
    Leaf = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Leaf"));
    Leaf->SetupAttachment(Pivot);
    Leaf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ClosedBarrier = CreateDefaultSubobject<UBoxComponent>(TEXT("ClosedBarrier"));
    ClosedBarrier->SetupAttachment(GetRootComponent());
    ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    ClosedBarrier->SetCollisionResponseToAllChannels(ECR_Ignore);
    ClosedBarrier->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    ClosedBarrier->SetGenerateOverlapEvents(false);
}

void AOrionCabinetDoorActor::Configure(const FOrionCabinetDoorPlacement& Placement)
{
    Leaf->SetStaticMesh(Placement.Mesh);
    Leaf->SetRelativeTransform(Placement.Leaf);
    SwingDegrees = Placement.SwingDegrees;
    ClosedCollisionExtent = Placement.ClosedCollisionExtent;
}

void AOrionCabinetDoorActor::BeginPlay()
{
    Super::BeginPlay();
    ClosedCenter = GetActorTransform().InverseTransformPosition(Leaf->Bounds.Origin);
    if (ClosedCollisionExtent.GetMin() > 0.0)
    {
        ClosedBarrier->SetBoxExtent(ClosedCollisionExtent);
        ClosedBarrier->SetWorldLocation(Leaf->Bounds.Origin);
        ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    }
}

bool AOrionCabinetDoorActor::CanInteract(const ACharacter& Character, double& DistanceSquared) const
{
    const FVector Center = GetActorTransform().TransformPosition(ClosedCenter);
    const FVector Delta = Center - Character.GetActorLocation();
    DistanceSquared = Delta.SizeSquared2D();
    if (DistanceSquared > FMath::Square(175.0) || FMath::Abs(Delta.Z) > 140.0)
        return false;

    const FVector Direction = Delta.GetSafeNormal2D();
    if (!Direction.IsNearlyZero() &&
        FVector::DotProduct(Character.GetControlRotation().Vector().GetSafeNormal2D(), Direction) < .20)
        return false;

    const FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionCabinetDoorAccess), false, &Character);
    FHitResult Hit;
    return !GetWorld()->LineTraceSingleByChannel(Hit, Character.GetPawnViewLocation(), Center, ECC_Visibility, Params)
        || Hit.GetActor() == this;
}

void AOrionCabinetDoorActor::ToggleDoor()
{
    SetDoorOpen(!bWantsOpen);
}

void AOrionCabinetDoorActor::SetDoorOpen(bool bOpen)
{
    if (bWantsOpen == bOpen)
        return;

    bWantsOpen = bOpen;
    if (bOpen)
        ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SetActorTickEnabled(true);
    OnDoorMoving.Broadcast(bOpen);
}

void AOrionCabinetDoorActor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const float Target = bWantsOpen ? SwingDegrees : 0.f;
    Angle = FMath::FInterpConstantTo(Angle, Target, DeltaSeconds, 180.f);
    Pivot->SetRelativeRotation(FRotator(0, Angle, 0));
    if (Angle == Target)
    {
        SetActorTickEnabled(false);
        if (!bWantsOpen && ClosedCollisionExtent.GetMin() > 0.0)
            ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
        OnDoorFinished.Broadcast(bWantsOpen);
    }
}
