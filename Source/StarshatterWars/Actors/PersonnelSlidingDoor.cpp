#include "PersonnelSlidingDoor.h"
#include "OrionLaunchBayComponent.h"
#include "OrionDuty.h"
#include "SSWBootSubsystem.h"
#include "PlayerCharacter.h"
#include "../StarshatterWarsCharacter.h"
#include "TimerManager.h"

#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "Engine/World.h"
#include "Engine/OverlapResult.h"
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
    LeafCollision->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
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
    LeftLeafCollision->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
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

void APersonnelSlidingDoor::ConfigureHatchMotion(
    UStaticMesh* Right, UStaticMesh* Left, double LeafCenter, double InTravelDistance)
{
    if (!Right)
        return;

    bHatchThreshold = true;
    TravelDistance = InTravelDistance;
    if (Left && !LeftLeafCollision)
        ConfigureDoubleDoor();

    const auto Mount = [bSingle = !Left](UStaticMesh* Mesh, UStaticMeshComponent* Visual, UBoxComponent* Collision, double X)
    {
        if (!Collision || !Visual)
            return;
        Visual->SetStaticMesh(Mesh);
        Collision->SetCollisionEnabled(Mesh ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
        if (!Mesh)
            return;

        const FBoxSphereBounds Bounds = Mesh->GetBounds();
        const FVector Offset(X, 0, 0);
        // Centre single personnel leaves in the 18 cm wall. Include both
        // recessed faces and hardware in the 8 cm moving envelope.
        FVector Half = Bounds.BoxExtent;
        FVector Center = Offset + Bounds.Origin;
        FVector Scale = FVector::OneVector;
        if (bSingle)
        {
            Half.Y = FMath::Min(Half.Y, 4.0);
            Center.Y = 0.;
            Scale.Y = Half.Y / FMath::Max(Bounds.BoxExtent.Y, 1.e-6);
        }
        Collision->SetBoxExtent(Half);
        Collision->SetRelativeLocation(Center);
        Visual->SetRelativeScale3D(Scale);
        Visual->SetRelativeLocation(-Bounds.Origin * Scale);
    };
    Mount(Right, LeafMesh, LeafCollision, LeafCenter);
    Mount(Left, LeftLeafMesh, LeftLeafCollision, -LeafCenter);
    Approach->SetBoxExtent(FVector(LeafCenter + Right->GetBounds().BoxExtent.X + 55, 320, 150));
}

void APersonnelSlidingDoor::SetHatchLeafVectorParameter(FName Parameter, const FVector& Color)
{
    LeafMesh->SetVectorParameterValueOnMaterials(Parameter, Color);
    if (LeftLeafMesh && LeftLeafMesh->GetStaticMesh())
        LeftLeafMesh->SetVectorParameterValueOnMaterials(Parameter, Color);
}

void APersonnelSlidingDoor::BeginPlay()
{
    Super::BeginPlay();
    if (DeckStripeMaterial && DeckStripes.IsEmpty())
        SetDeckStripeMaterial(DeckStripeMaterial);
    // Older door blueprints can override the native collision template.
    LeafCollision->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
    if (LeftLeafCollision)
        LeftLeafCollision->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
    ClosedPosition = LeafCollision->GetRelativeLocation();
    TargetPosition = ClosedPosition;
    if (bStartOpen)
    {
        TargetPosition.X += TravelDistance;
        if (bHatchThreshold && !LeftLeafCollision)
            LeafMesh->SetHiddenInGame(true);
        LeafCollision->SetRelativeLocation(TargetPosition);
        if (LeftLeafCollision)
            LeftLeafCollision->SetRelativeLocation(FVector(-TargetPosition.X, TargetPosition.Y, TargetPosition.Z));
    }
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
    {
        if (UpdateTarget() && BerthKeypad.IsValid())
            SetActorTickEnabled(true);
    }
}

void APersonnelSlidingDoor::OnApproachEnd(UPrimitiveComponent*, AActor* OtherActor,
    UPrimitiveComponent*, int32)
{
    if (OtherActor && OtherActor->IsA<APawn>())
    {
        if (UpdateTarget() && BerthKeypad.IsValid())
            SetActorTickEnabled(true);
    }
}

void APersonnelSlidingDoor::ConfigureBerthAccess(const AActor& Keypad)
{
    BerthKeypad = &Keypad;
    bOpenOnApproach = false;
    bStartOpen = false;
    UpdateTarget();
}

void APersonnelSlidingDoor::AllowBerthEntry()
{
    if (!BerthKeypad.IsValid())
        return;
    bBerthEntryAuthorized = true;
    UpdateTarget();
    GetWorldTimerManager().SetTimer(BerthEntryTimer, this, &APersonnelSlidingDoor::ExpireBerthEntry, 5.f);
}

void APersonnelSlidingDoor::ExpireBerthEntry()
{
    bBerthEntryAuthorized = false;
    UpdateTarget();
}

const FOrionDoorRule* APersonnelSlidingDoor::EntryRule(const APawn& Pawn) const
{
    const auto* Bay = Cast<UOrionLaunchBayComponent>(GetRootComponent()->GetAttachParent());
    if (!Bay || BerthKeypad.IsValid()) return nullptr;
    const auto* Rule = FOrionDoorRule::Find(GetRootComponent()->GetRelativeLocation());
    return Rule && Rule->IsEntry(Bay->GetComponentTransform().InverseTransformPosition(Pawn.GetActorLocation()))
        ? Rule : nullptr;
}

FText APersonnelSlidingDoor::EntryFeedback(const APawn& Pawn) const
{
    const auto* Rule = EntryRule(Pawn);
    if (!Rule) return FText::GetEmpty();
    if (DebugVisitor.Get() != &Pawn && !Rule->Allows(Pawn))
    {
        int32 Rank;
        FName Posting;
        FOrionDoorRule::Credentials(Pawn, Rank, Posting);
        FString Reason(TEXT("ACCESS DENIED"));
        if (Posting != FName(Rule->Department))
            Reason += FString::Printf(TEXT("\nRequires %s duty. Your posting is %s."), Rule->Department,
                Posting.IsNone() ? TEXT("unassigned") : *Posting.ToString());
        if (Rank < Rule->MinimumRank)
            Reason += FString::Printf(TEXT("\nMinimum rank is %s."), UTF8_TO_TCHAR(PlayerCharacter::RankName(Rule->MinimumRank)));
        return FText::FromString(Reason);
    }
    const auto* Bay = CastChecked<UOrionLaunchBayComponent>(GetRootComponent()->GetAttachParent());
    return Bay->IsDoorInteriorReady(GetActorLocation(), Pawn.GetActorLocation())
        ? FText::GetEmpty() : INVTEXT("Preparing compartment…");
}

bool APersonnelSlidingDoor::DebugEntry(APawn& Pawn)
{
#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    const auto* Rule = EntryRule(Pawn);
    if (Rule && *Rule->Department && bOpenOnApproach && GetNetMode() == NM_Standalone &&
        Pawn.IsPlayerControlled() && Pawn.IsLocallyControlled() && Approach->IsOverlappingActor(&Pawn)
        && GetDefault<USSWDiagnosticsSettings>()->bEnableCombatDebugMode)
    {
        DebugVisitor = &Pawn;
        UpdateTarget();
        return true;
    }
#endif
    return false;
}

bool APersonnelSlidingDoor::UpdateTarget()
{
    if (const AActor* Keypad = BerthKeypad.Get())
    {
        const FVector TowardCorridor = Keypad->GetActorRightVector();
        const FVector Threshold = GetActorLocation();
        TArray<FOverlapResult> Occupants;
        const FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionBerthApproach), false, this);
        GetWorld()->OverlapMultiByObjectType(Occupants, Approach->GetComponentLocation(),
            Approach->GetComponentQuat(), FCollisionObjectQueryParams(ECC_Pawn),
            FCollisionShape::MakeBox(Approach->GetScaledBoxExtent()), Query);
        const bool bExiting = Occupants.ContainsByPredicate([&](const FOverlapResult& Overlap)
        {
            const APawn* Pawn = Cast<APawn>(Overlap.GetActor());
            return Pawn && FVector::DotProduct(Pawn->GetActorLocation() - Threshold, TowardCorridor) <= 5.0;
        });
        const bool bUndressedOccupant = Occupants.ContainsByPredicate([&](const FOverlapResult& Overlap)
        {
            const auto* Pilot = Cast<AStarshatterWarsCharacter>(Overlap.GetActor());
            return Pilot && !Pilot->IsOrionPilotDressed()
                && FVector::DotProduct(Pilot->GetActorLocation() - Threshold, TowardCorridor) <= 5.0;
        });
        SetDoorTarget(!bUndressedOccupant && (bBerthEntryAuthorized || bExiting));
        return !Occupants.IsEmpty();
    }
    if (bOpenOnApproach)
    {
        TArray<AActor*> Pawns;
        Approach->GetOverlappingActors(Pawns, APawn::StaticClass());
        if (!Pawns.Contains(DebugVisitor.Get())) DebugVisitor.Reset();
        const auto* Bay = Cast<UOrionLaunchBayComponent>(GetRootComponent()->GetAttachParent());
        const auto* Rule = Bay ? FOrionDoorRule::Find(GetRootComponent()->GetRelativeLocation()) : nullptr;
        bool bWatchCrossing = false;
        if (Rule && *Rule->Department)
        {
            // A turn in the corridor need not produce an overlap-end event.
            Pawns.RemoveAll([&](const AActor* Actor)
            {
                const auto& Visitor = *CastChecked<APawn>(Actor);
                if (Rule->Allows(Visitor)) return false;
                const FVector Local = Bay->GetComponentTransform().InverseTransformPosition(Visitor.GetActorLocation());
                const double Depth = FVector::DotProduct(Local - FVector(Rule->Sill), Rule->Inward);
                if (DebugVisitor.Get() == &Visitor && Depth > 0.) DebugVisitor.Reset();
                // Keep the moving leaf clear of the departing capsule.
                if (DebugVisitor.Get() == &Visitor || !Rule->IsEntry(Local)
                    || (Depth > -65. && !TargetPosition.Equals(ClosedPosition, .1)))
                {
                    bWatchCrossing = true;
                    return false;
                }
                return true;
            });
        }
        if (Bay && !Pawns.IsEmpty() && TargetPosition.Equals(ClosedPosition, .1)
            && !Pawns.ContainsByPredicate([&](const AActor* Pawn)
            {
                return Bay->IsDoorInteriorReady(GetActorLocation(), Pawn->GetActorLocation());
            }))
        {
            // Only retry pending approaches. Never block on loading or poll idle doors.
            GetWorldTimerManager().SetTimer(InteriorRetryTimer,
                FTimerDelegate::CreateWeakLambda(this, [this]() { UpdateTarget(); }), .1f, false);
            return true;
        }
        if (bWatchCrossing)
            GetWorldTimerManager().SetTimer(InteriorRetryTimer,
                FTimerDelegate::CreateWeakLambda(this, [this]() { UpdateTarget(); }), .1f, false);
        else
            GetWorldTimerManager().ClearTimer(InteriorRetryTimer);
        SetDoorTarget(!Pawns.IsEmpty());
        return !Pawns.IsEmpty();
    }
    return false;
}

bool APersonnelSlidingDoor::CanInteract(const ACharacter& Character, double& DistanceSquared) const
{
    if (BerthKeypad.IsValid())
        return false;
    const FVector Center = GetActorTransform().TransformPosition(
        bHatchThreshold ? FVector(0, 0, ClosedPosition.Z) : ClosedPosition);
    const FVector Delta = Center - Character.GetActorLocation();
    DistanceSquared = Delta.SizeSquared2D();
    if (DistanceSquared > FMath::Square(175.0) || FMath::Abs(Delta.Z) > 140.0)
        return false;

    const FVector Facing = Character.GetControlRotation().Vector().GetSafeNormal2D();
    if (FVector::DotProduct(Facing, Delta.GetSafeNormal2D()) < .2)
        return false;

    // At contact the pawn camera can be behind the jamb or the sliding leaf.
    // A blocked walker still needs an explanation and a usable debug target.
    if (bHatchThreshold && DistanceSquared <= FMath::Square(85.) && Approach->IsOverlappingActor(&Character))
        return true;
    const FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionSlidingDoorAccess), false, &Character);
    FHitResult Hit;
    return !GetWorld()->LineTraceSingleByChannel(Hit, Character.GetPawnViewLocation(), Center, ECC_Visibility, Params)
        || Hit.GetActor() == this;
}

void APersonnelSlidingDoor::ToggleDoor()
{
    if (BerthKeypad.IsValid()) return;
    if (!IsOpeningOrOpen() && Cast<UOrionLaunchBayComponent>(GetRootComponent()->GetAttachParent())
        && FOrionDoorRule::Find(GetRootComponent()->GetRelativeLocation()))
    {
        UpdateTarget();
        return;
    }
    SetDoorTarget(!IsOpeningOrOpen());
}

void APersonnelSlidingDoor::SetDoorTarget(bool bOpen)
{
    const FVector NewTarget = ClosedPosition + FVector(bOpen ? TravelDistance : 0.0, 0.0, 0.0);
    if (IsActorTickEnabled() && NewTarget.Equals(TargetPosition, 0.1))
        return;

    // Render the leaf only while it occupies the opening. Do not let the
    // fully stowed mesh draw through recessed wall skins on either side.
    if (!bOpen && bHatchThreshold && !LeftLeafCollision)
        LeafMesh->SetHiddenInGame(false);
    TargetPosition = NewTarget;
    const bool bMoves = !LeafCollision->GetRelativeLocation().Equals(TargetPosition, 0.1);
    if (!bMoves && bOpen && bHatchThreshold && !LeftLeafCollision)
        LeafMesh->SetHiddenInGame(true);
    SetActorTickEnabled(bMoves);
    if (bMoves)
        OnDoorMoving.Broadcast(bOpen);
}

void APersonnelSlidingDoor::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const bool bTrackBerthApproach = BerthKeypad.IsValid() && UpdateTarget();
    const bool bWasMoving = !LeafCollision->GetRelativeLocation().Equals(TargetPosition, .1);
    const FVector Position = FMath::VInterpConstantTo(
        LeafCollision->GetRelativeLocation(), TargetPosition, DeltaSeconds, 580.0);
    LeafCollision->SetRelativeLocation(Position);
    if (LeftLeafCollision)
    {
        LeftLeafCollision->SetRelativeLocation(FVector(-Position.X, Position.Y, Position.Z));
    }
    if (Position.Equals(TargetPosition, 0.1))
    {
        if (bHatchThreshold && !LeftLeafCollision)
            LeafMesh->SetHiddenInGame(IsOpeningOrOpen());
        SetActorTickEnabled(bTrackBerthApproach);
        if (bWasMoving)
            OnDoorFinished.Broadcast(!TargetPosition.Equals(ClosedPosition, .1));
    }
}
