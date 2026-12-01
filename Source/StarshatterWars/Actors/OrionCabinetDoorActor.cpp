#include "OrionCabinetDoorActor.h"

#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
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
    if (ClosedCollisionExtent.GetMin() > 0.0)
    {
        ClosedBarrier->SetBoxExtent(ClosedCollisionExtent);
        ClosedBarrier->SetWorldLocation(Leaf->Bounds.Origin);
        ClosedBarrier->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    }
}

bool AOrionCabinetDoorActor::CanInteract(const ACharacter& Character) const
{
    const FVector Delta = ClosedCollisionExtent.GetMin() > 0.0
        ? ClosedBarrier->GetComponentLocation() - Character.GetActorLocation()
        : GetActorLocation() - Character.GetActorLocation();
    return Delta.SizeSquared2D() <= FMath::Square(145.f) && FMath::Abs(Delta.Z) <= 140.0
        && FVector::DotProduct(Character.GetControlRotation().Vector().GetSafeNormal2D(),
                              Delta.GetSafeNormal2D()) >= .45;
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
