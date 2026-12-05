#include "PersonnelSlidingDoor.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/StaticMesh.h"

APersonnelSlidingDoor::APersonnelSlidingDoor()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;

    Approach = CreateDefaultSubobject<UBoxComponent>(TEXT("Approach"));
    SetRootComponent(Approach);
    Approach->InitBoxExtent(FVector(140.0, 320.0, 125.0));
    Approach->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Approach->SetCollisionObjectType(ECC_WorldDynamic);
    Approach->SetCollisionResponseToAllChannels(ECR_Ignore);
    Approach->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    Approach->SetGenerateOverlapEvents(true);

    LeafCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("LeafCollision"));
    LeafCollision->SetupAttachment(Approach);
    LeafCollision->SetMobility(EComponentMobility::Movable);
    LeafCollision->InitBoxExtent(FVector(87.0, 10.0, 105.0));
    LeafCollision->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    LeafCollision->SetGenerateOverlapEvents(false);

    LeafMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("LeafMesh"));
    LeafMesh->SetupAttachment(LeafCollision);
    LeafMesh->SetMobility(EComponentMobility::Movable);
    LeafMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void APersonnelSlidingDoor::ConfigureDoubleDoor()
{
    if (LeftLeafCollision)
    {
        return;
    }

    // Both leaves use the same approach trigger and slide away from the center seam.
    const FVector Extent = LeafCollision->GetUnscaledBoxExtent();
    LeafCollision->SetRelativeLocation(FVector(Extent.X, 0, 0));
    Approach->SetBoxExtent(FVector(290, 320, 125));

    LeftLeafCollision = NewObject<UBoxComponent>(this, TEXT("LeftLeafCollision"));
    LeftLeafCollision->SetupAttachment(Approach);
    LeftLeafCollision->SetMobility(EComponentMobility::Movable);
    LeftLeafCollision->InitBoxExtent(Extent);
    LeftLeafCollision->SetRelativeLocation(FVector(-Extent.X, 0, 0));
    LeftLeafCollision->SetCollisionProfileName(TEXT("BlockAllDynamic"));
    LeftLeafCollision->SetGenerateOverlapEvents(false);
    LeftLeafCollision->RegisterComponent();

    LeftLeafMesh = NewObject<UStaticMeshComponent>(this, TEXT("LeftLeafMesh"));
    LeftLeafMesh->SetupAttachment(LeftLeafCollision);
    LeftLeafMesh->SetMobility(EComponentMobility::Movable);
    LeftLeafMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    LeftLeafMesh->RegisterComponent();
}

void APersonnelSlidingDoor::FitLeaf(UStaticMesh* Mesh)
{
    if (!Mesh)
        return;
    const FBoxSphereBounds Bounds = Mesh->GetBounds();
    const FVector Extent = Bounds.BoxExtent.ComponentMax(FVector::OneVector);
    const FVector Scale = LeafCollision->GetUnscaledBoxExtent() / Extent;
    const auto FitMesh = [Mesh, &Bounds, &Scale](UStaticMeshComponent* Component)
    {
        Component->SetStaticMesh(Mesh);
        Component->SetRelativeScale3D(Scale);
        Component->SetRelativeLocation(-Bounds.Origin * Scale);
    };
    FitMesh(LeafMesh);
    if (LeftLeafMesh)
    {
        FitMesh(LeftLeafMesh);
    }
}

void APersonnelSlidingDoor::BeginPlay()
{
    Super::BeginPlay();
    if (DeckStripeMaterial && DeckStripes.IsEmpty())
        SetDeckStripeMaterial(DeckStripeMaterial);
    ClosedPosition = LeafCollision->GetRelativeLocation();
    Approach->OnComponentBeginOverlap.AddDynamic(this, &APersonnelSlidingDoor::OnApproachBegin);
    Approach->OnComponentEndOverlap.AddDynamic(this, &APersonnelSlidingDoor::OnApproachEnd);
    UpdateTarget();
}

void APersonnelSlidingDoor::SetDeckStripeMaterial(UMaterialInterface* Material)
{
    DeckStripeMaterial = Material;
    for (UStaticMeshComponent* Stripe : DeckStripes)
        Stripe->DestroyComponent();
    DeckStripes.Reset();
    if (!Material)
        return;

    static const FName StripeSlot(TEXT("OrionDeckStripe"));
    if (LeafMesh->GetStaticMesh() && LeafMesh->GetStaticMesh()->GetFName() == TEXT("Fenris_Brig_Door150cm_01_"))
    {
        if (auto* StripedLeaf = LoadObject<UStaticMesh>(nullptr,
            TEXT("/Game/Models/Orion/Corridors/SM_OrionCorridorDoor_Stripe.SM_OrionCorridorDoor_Stripe")))
            FitLeaf(StripedLeaf);
    }
    const int32 RightSlot = LeafMesh->GetMaterialIndex(StripeSlot);
    if (RightSlot != INDEX_NONE)
    {
        LeafMesh->SetMaterial(RightSlot, Material);
        if (LeftLeafMesh)
        {
            const int32 LeftSlot = LeftLeafMesh->GetMaterialIndex(StripeSlot);
            if (LeftSlot != INDEX_NONE)
                LeftLeafMesh->SetMaterial(LeftSlot, Material);
        }
        return;
    }

    UStaticMesh* Strip = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!Strip)
        return;

    for (UBoxComponent* Leaf : {LeafCollision.Get(), LeftLeafCollision.Get()})
    {
        if (!Leaf)
            continue;
        const FVector Extent = Leaf->GetUnscaledBoxExtent();
        for (const float Side : {-1.f, 1.f})
        {
            auto* Stripe = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
            Stripe->SetupAttachment(Leaf);
            Stripe->SetMobility(EComponentMobility::Movable);
            Stripe->SetStaticMesh(Strip);
            Stripe->SetRelativeLocation(FVector(0, Side * (Extent.Y + .3), -3));
            Stripe->SetRelativeScale3D(FVector(Extent.X * .02, .005, .08));
            Stripe->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Stripe->SetCastShadow(false);
            Stripe->SetMaterial(0, Material);
            Stripe->RegisterComponent();
            DeckStripes.Add(Stripe);
        }
    }
}

void APersonnelSlidingDoor::OnApproachBegin(UPrimitiveComponent*, AActor* OtherActor,
    UPrimitiveComponent*, int32, bool, const FHitResult&)
{
    if (OtherActor && OtherActor->IsA<APawn>())
        UpdateTarget();
}

void APersonnelSlidingDoor::OnApproachEnd(UPrimitiveComponent*, AActor* OtherActor,
    UPrimitiveComponent*, int32)
{
    if (OtherActor && OtherActor->IsA<APawn>())
        UpdateTarget();
}

void APersonnelSlidingDoor::UpdateTarget()
{
    TArray<AActor*> Pawns;
    Approach->GetOverlappingActors(Pawns, APawn::StaticClass());
    const bool bOpen = !Pawns.IsEmpty();
    const FVector NewTarget = ClosedPosition + FVector(bOpen ? 205.0 : 0.0, 0.0, 0.0);
    if (IsActorTickEnabled() && NewTarget.Equals(TargetPosition, 0.1))
        return;

    TargetPosition = NewTarget;
    const bool bMoves = !LeafCollision->GetRelativeLocation().Equals(TargetPosition, 0.1);
    SetActorTickEnabled(bMoves);
    if (bMoves)
        OnDoorMoving.Broadcast(bOpen);
}

void APersonnelSlidingDoor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const FVector Position = FMath::VInterpConstantTo(
        LeafCollision->GetRelativeLocation(), TargetPosition, DeltaSeconds, 580.0);
    LeafCollision->SetRelativeLocation(Position);
    if (LeftLeafCollision)
    {
        LeftLeafCollision->SetRelativeLocation(FVector(-Position.X, Position.Y, Position.Z));
    }
    if (Position.Equals(TargetPosition, 0.1))
    {
        SetActorTickEnabled(false);
        OnDoorFinished.Broadcast(!TargetPosition.Equals(ClosedPosition, .1));
    }
}
