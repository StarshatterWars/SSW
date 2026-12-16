#include "OrionMovingWalkway.h"
#include "OrionLaunchBayComponent.h"

#include "Components/BoxComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/PlayerController.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr int32 TreadsPerLane = 116;
constexpr double TreadPitch = 25.0;
constexpr double FirstTreadCenter = -1449.0;
constexpr double LaneCenter = 78.0;
constexpr double AnimationRange = 6000.0;
}

AOrionMovingWalkway::AOrionMovingWalkway()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("WalkwayRoot"));

    auto* Housing = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Housing"));
    Housing->SetupAttachment(RootComponent);
    Housing->SetCollisionProfileName(TEXT("NoCollision"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> HousingAsset(
        TEXT("/Game/Models/Orion/Corridors/SM_OrionDeck11MovingWalkway.SM_OrionDeck11MovingWalkway"));
    Housing->SetStaticMesh(HousingAsset.Object);

    Treads = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Treads"));
    Treads->SetupAttachment(RootComponent);
    Treads->SetCollisionProfileName(TEXT("NoCollision"));
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> TreadAsset(
        TEXT("/Game/Models/Orion/Corridors/SM_OrionMovingWalkwayTread.SM_OrionMovingWalkwayTread"));
    Treads->SetStaticMesh(TreadAsset.Object);

    RailTrim = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DeckColorTrim"));
    RailTrim->SetupAttachment(RootComponent);
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    RailTrim->SetStaticMesh(Cube.Object);
    RailTrim->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    RailTrim->SetCanEverAffectNavigation(false);
    RailTrim->SetCastShadow(false);
    for (int32 Side : {-1, 1})
    {
        for (int32 Index = 0; Index < TreadsPerLane; ++Index)
            Treads->AddInstance(FTransform(FVector(FirstTreadCenter + TreadPitch * Index, LaneCenter * Side, -3.0)));

        const bool bPort = Side < 0;
        for (const bool bInner : {false, true})
        {
            const TCHAR* RailName = bInner
                ? (bPort ? TEXT("PortInnerRail") : TEXT("StarboardInnerRail"))
                : (bPort ? TEXT("PortRail") : TEXT("StarboardRail"));
            RailTrim->AddInstance(FTransform(FQuat::Identity, FVector(0., (bInner ? 16. : 141.) * Side, 99.5),
                FVector(28.25, .125, .035)));
            auto* Rail = CreateDefaultSubobject<UBoxComponent>(RailName);
            Rail->SetupAttachment(RootComponent);
            Rail->SetRelativeLocation(FVector(0.0, (bInner ? 16.0 : 141.0) * Side, 49.0));
            Rail->SetBoxExtent(FVector(1417.0, 6.0, 50.0));
            Rail->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Rail->SetCollisionResponseToAllChannels(ECR_Ignore);
            Rail->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
            Rail->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
            Rail->SetGenerateOverlapEvents(false);
        }
    }

    RiderZone = CreateDefaultSubobject<UBoxComponent>(TEXT("RiderZone"));
    RiderZone->SetupAttachment(RootComponent);
    RiderZone->SetRelativeLocation(FVector(0.0, 0.0, 65.0));
    RiderZone->SetBoxExtent(FVector(1450.0, 132.0, 72.0));
    RiderZone->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    RiderZone->SetCollisionResponseToAllChannels(ECR_Ignore);
    RiderZone->SetCollisionResponseToChannel(ECC_Pawn, ECR_Overlap);
    RiderZone->SetGenerateOverlapEvents(true);
}

void AOrionMovingWalkway::UpdateTreads()
{
    // Keep both runs phase-locked to simulation time while only updating nearby instances.
    const auto* Controller = GetWorld()->GetFirstPlayerController();
    const APawn* Viewer = Controller ? Controller->GetPawn() : nullptr;
    if (!Viewer || FVector::DistSquared(Viewer->GetActorLocation(), GetActorLocation()) > FMath::Square(AnimationRange))
        return;

    const double Phase = FMath::Fmod(double(GetWorld()->GetTimeSeconds()) * BeltSpeed, TreadPitch);
    TreadTransforms.SetNum(TreadsPerLane * 2);
    for (int32 Index = 0; Index < TreadsPerLane; ++Index)
    {
        const double X = FirstTreadCenter + Index * TreadPitch;
        TreadTransforms[Index] = FTransform(FVector(X + Phase, -LaneCenter, -3.0));
        TreadTransforms[Index + TreadsPerLane] = FTransform(FVector(X + TreadPitch - Phase, LaneCenter, -3.0));
    }
    Treads->BatchUpdateInstancesTransforms(0, TreadTransforms, false, true, true);
}

void AOrionMovingWalkway::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UpdateTreads();
}

FVector AOrionMovingWalkway::GetRiderOffset(const FVector& WorldLocation, float DeltaSeconds) const
{
    const FVector Local = GetActorTransform().InverseTransformPosition(WorldLocation);
    if (Local.Z < -7. || Local.Z > 137. || FMath::Abs(Local.X) >= 1450.0 || FMath::Abs(FMath::Abs(Local.Y) - LaneCenter) > 50.0)
        return FVector::ZeroVector;

    const double Direction = Local.Y < 0.0 ? 1.0 : -1.0;
    const double EndDistance = 1450.0 - FMath::Abs(Local.X);
    const double Engagement = FMath::Lerp(0.25, 1.0, FMath::SmoothStep(0.0, 160.0, EndDistance));
    const double Step = FMath::Min(DeltaSeconds * BeltSpeed * Engagement, 1451.0 - Local.X * Direction) * Direction;
    return GetActorForwardVector() * Step;
}

void AOrionMovingWalkway::SetDeckNumber(int32 Deck)
{
    if (auto* Bay = Cast<UOrionLaunchBayComponent>(GetRootComponent()->GetAttachParent()))
        Bay->RegisterDeckBelt(*this);
    for (const double Direction : {-1., 1.})
    {
        auto* Mark = NewObject<UTextRenderComponent>(this);
        Mark->SetupAttachment(RootComponent);
        Mark->SetRelativeLocation(FVector(-Direction * 1590., -Direction * LaneCenter, 2.));
        Mark->SetRelativeRotation(FRotationMatrix::MakeFromXZ(FVector::UpVector, FVector(Direction,0.,0.)).Rotator());
        Mark->SetHorizontalAlignment(EHTA_Center);
        Mark->SetVerticalAlignment(EVRTA_TextCenter);
        Mark->SetTextRenderColor(FColor(183,232,255));
        const FVector Local = GetRootComponent()->GetRelativeLocation();
        const bool Fwd = Direction > 0.;
        const TCHAR* Label = TEXT("");
        switch (Deck)
        {
        case 6: Label = Fwd ? TEXT("RESEARCH LABS") : (Local.X > -72700. ? TEXT("MEDICAL TRIAGE") : TEXT("AFT LIMIT")); break;
        case 7: Label = Fwd ? (Local.X < -72700. ? TEXT("GROPOS") : TEXT("TRAINING / SUPPLY")) : (Local.X > -72700. ? TEXT("GROPOS") : TEXT("AFT LIMIT")); break;
        case 8: Label = Fwd ? TEXT("UPPER REC / ARCADE") : TEXT("CREW LOUNGE"); break;
        case 9: Label = Fwd ? TEXT("LOWER REC / ARCADE") : TEXT("QUIET ROOMS"); break;
        case 10: Label = Fwd ? TEXT("QUARTERS / MEDBAY") : TEXT("ENGINEERING / BERTHS"); break;
        case 11: Label = Fwd ? TEXT("FLIGHT OPS") : TEXT("ENGINEERING"); break;
        }
        const FString Caption = FString::Printf(TEXT("D%02d  %s  %s"), Deck, Fwd?TEXT("FWD"):TEXT("AFT"), Label);
        Mark->SetText(FText::AsCultureInvariant(Caption));
        Mark->SetWorldSize(FMath::Min(11.f, 175.f / Caption.Len()));
        Mark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mark->SetCastShadow(false);
        Mark->RegisterComponent();
    }
    const TCHAR* Color = Deck <= 6 ? TEXT("Green") : Deck <= 8 ? TEXT("Yellow") :
        Deck <= 10 ? TEXT("Orange") : TEXT("Red");
    const FString Prefix = TEXT("/Game/ThirdPerson/OrionWayfinding/Circulation/M_OrionDeckBand");
    if (auto* Material = LoadObject<UMaterialInterface>(nullptr, *(Prefix + Color)))
        RailTrim->SetMaterial(0, Material);
}

void AOrionMovingWalkway::RefreshSpines(USceneComponent& Bay, const TArray<FVector>& Walkers,
    TMap<int32, TWeakObjectPtr<AOrionMovingWalkway>>& Active)
{
    struct FRun { int32 Deck; double X, Y, Z; };
    static constexpr FRun Runs[] = {
#include "OrionSpineRuns.inl"
    };
    UWorld* World = Bay.GetWorld();
    if (!World) return;
    if (Walkers.IsEmpty() && Active.IsEmpty()) return;
    const FTransform DeckSpace = Bay.GetComponentTransform();
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Runs); ++Index)
    {
        const FRun& R = Runs[Index];
        const FVector Center(R.X, R.Y, R.Z);
        const bool bLoaded = Active.Contains(Index);
        const bool bNear = Walkers.ContainsByPredicate([&](const FVector& P)
        {
            return FMath::Abs(P.Z - R.Z) < 300. &&
                FVector::DistSquared2D(P, Center) < FMath::Square(bLoaded ? 10500. : 8500.);
        });
        if (!bNear)
        {
            if (bLoaded)
            {
                if (auto* Old = Active.FindRef(Index).Get()) Old->Destroy();
                Active.Remove(Index);
            }
            continue;
        }
        if (bLoaded) continue;
        // Cache rejected positions until the walker leaves the section.
        Active.Add(Index);
        FCollisionQueryParams Params(SCENE_QUERY_STAT(OrionSpineSurvey), false);
        for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
            if (const auto* PC = It->Get()) Params.AddIgnoredActor(PC->GetPawn());
        bool bClear = true;
        for (double X : {-1450., -725., 0., 725., 1450.})
        {
            FHitResult Floor;
            const FVector P = Center + FVector(X, 0., 0.);
            if (!World->LineTraceSingleByChannel(Floor, DeckSpace.TransformPosition(P + FVector(0.,0.,35.)),
                DeckSpace.TransformPosition(P - FVector(0.,0.,20.)), ECC_Pawn, Params)
                || FMath::Abs(DeckSpace.InverseTransformPosition(Floor.ImpactPoint).Z - R.Z) > 10.)
            {
                bClear = false;
                break;
            }
        }
        if (!bClear) continue;
        const FVector Offset(0., 0., 2.);
        const FTransform Mount(Center + Offset);
        if (World->OverlapBlockingTestByChannel(DeckSpace.TransformPosition(Center + Offset + FVector(0.,0.,110.)),
            DeckSpace.GetRotation(), ECC_Pawn, FCollisionShape::MakeBox(FVector(1500.,146.,92.)), Params))
            continue;
        FActorSpawnParameters Spawn;
        Spawn.Owner = Bay.GetOwner();
        if (auto* Belt = World->SpawnActor<AOrionMovingWalkway>(StaticClass(), Mount * DeckSpace, Spawn))
        {
            Belt->AttachToComponent(&Bay, FAttachmentTransformRules::KeepWorldTransform);
            Belt->SetDeckNumber(R.Deck);
            Active[Index] = Belt;
        }
    }
}
