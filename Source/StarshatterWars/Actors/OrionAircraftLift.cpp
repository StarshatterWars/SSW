#include "OrionAircraftLift.h"

#include "Components/SceneComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "TimerManager.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
    constexpr double HalfLength = 4500.;
    constexpr double HalfWidth = 3000.;
    constexpr double GuardHeight = 145.;
}

AOrionAircraftLift::AOrionAircraftLift()
{
    static const ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(
        TEXT("/Engine/BasicShapes/Cube.Cube"));
    SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Well")));
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.bStartWithTickEnabled = false;
    PrimaryActorTick.TickGroup = TG_PrePhysics;

    Platform = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Platform"));
    Platform->SetupAttachment(GetRootComponent());
    Platform->SetStaticMesh(Cube.Object);
    Platform->SetMobility(EComponentMobility::Movable);
    Platform->SetRelativeScale3D(FVector(90., 60., 1.4));
    Platform->SetRelativeLocation(FVector(0., 0., -70.));
    Platform->SetCollisionProfileName(TEXT("BlockAllDynamic"));

    for (int32 Landing = 0; Landing < 2; ++Landing)
    {
        for (int32 Edge = 0; Edge < 4; ++Edge)
        {
            auto* Guard = CreateDefaultSubobject<UStaticMeshComponent>(
                *FString::Printf(TEXT("Guard%d_%d"), Landing, Edge));
            Guard->SetupAttachment(GetRootComponent());
            Guard->SetStaticMesh(Cube.Object);
            Guard->SetMobility(EComponentMobility::Movable);
            const bool bEnd = Edge < 2;
            const double Side = Edge % 2 == 0 ? -1. : 1.;
            Guard->SetRelativeLocation(bEnd ? FVector(Side * (HalfLength + 6.), 0., 0.)
                                           : FVector(0., Side * (HalfWidth + 6.), 0.));
            Guard->SetRelativeScale3D(bEnd ? FVector(.12, 60., GuardHeight / 100.)
                                          : FVector(90., .12, GuardHeight / 100.));
            Guard->SetCollisionProfileName(TEXT("BlockAllDynamic"));
            Guards.Add(Guard);
        }

        for (int32 Corner = 0; Corner < 2; ++Corner)
        {
            auto* Beacon = CreateDefaultSubobject<USpotLightComponent>(
                *FString::Printf(TEXT("TravelBeacon%d_%d"), Landing, Corner));
            Beacon->SetupAttachment(GetRootComponent());
            Beacon->SetMobility(EComponentMobility::Movable);
            Beacon->SetRelativeLocation(FVector((Corner ? 1. : -1.) * (HalfLength - 550.),
                                               (Corner ? -1. : 1.) * (HalfWidth + 60.), 300.));
            Beacon->SetLightColor(FLinearColor(1.f, .018f, .012f));
            Beacon->SetIntensity(19000.f);
            Beacon->SetAttenuationRadius(1700.f);
            Beacon->SetOuterConeAngle(40.f);
            Beacon->SetCastShadows(false);
            Beacon->SetVisibility(false);
            Beacons.Add(Beacon);
        }
    }
}

void AOrionAircraftLift::BeginPlay()
{
    Super::BeginPlay();
    UpdateGuards();
    for (int32 Index = 0; Index < 2; ++Index)
    {
        FVector Point = Beacons[Index]->GetRelativeLocation();
        Point.Z -= TravelCentimeters;
        Beacons[Index]->SetRelativeLocation(Point);
    }
    SchedulePreview();
}

bool AOrionAircraftLift::RequestLanding(bool bUpper)
{
    if (Phase != EPhase::Docked || bAtUpper == bUpper)
        return false;
    bTargetUpper = bUpper;
    Phase = EPhase::Raising;
    SetActorTickEnabled(true);
    return true;
}

void AOrionAircraftLift::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    constexpr float GuardSpeed = 1.5f;
    switch (Phase)
    {
    case EPhase::Raising:
        DockedGuardFraction = FMath::FInterpConstantTo(DockedGuardFraction, 1.f, DeltaSeconds, GuardSpeed);
        if (DockedGuardFraction == 1.f)
            Phase = EPhase::Traveling;
        break;
    case EPhase::Traveling:
    {
        FVector Point = Platform->GetRelativeLocation();
        const float Destination = -70.f - (bTargetUpper ? 0.f : TravelCentimeters);
        Point.Z = FMath::FInterpConstantTo(static_cast<float>(Point.Z), Destination, DeltaSeconds, SpeedCentimeters);
        Platform->SetRelativeLocation(Point);
        if (Point.Z == Destination)
        {
            bAtUpper = bTargetUpper;
            Phase = EPhase::Lowering;
        }
        break;
    }
    case EPhase::Lowering:
        DockedGuardFraction = FMath::FInterpConstantTo(DockedGuardFraction, 0.f, DeltaSeconds, GuardSpeed);
        if (DockedGuardFraction == 0.f)
        {
            Phase = EPhase::Docked;
            SetActorTickEnabled(false);
            SchedulePreview();
        }
        break;
    case EPhase::Docked:
        return;
    }
    UpdateGuards();
    UpdateBeacons(DeltaSeconds);
}

void AOrionAircraftLift::UpdateGuards()
{
    for (int32 Index = 0; Index < Guards.Num(); ++Index)
    {
        const bool bUpper = Index >= 4;
        const float Fraction = bAtUpper == bUpper ? DockedGuardFraction : 1.f;
        const double Floor = bUpper ? 0. : -TravelCentimeters;
        FVector Point = Guards[Index]->GetRelativeLocation();
        Point.Z = Floor - GuardHeight / 2. + GuardHeight * Fraction;
        Guards[Index]->SetRelativeLocation(Point);
        Guards[Index]->SetVisibility(Fraction > 0.f);
        Guards[Index]->SetCollisionEnabled(Fraction > 0.f ? ECollisionEnabled::QueryAndPhysics
                                                         : ECollisionEnabled::NoCollision);
    }
}

void AOrionAircraftLift::UpdateBeacons(float DeltaSeconds)
{
    BeaconYaw = FMath::UnwindDegrees(BeaconYaw + 180.f * DeltaSeconds);
    for (int32 Index = 0; Index < Beacons.Num(); ++Index)
    {
        Beacons[Index]->SetVisibility(Phase != EPhase::Docked);
        Beacons[Index]->SetRelativeRotation(FRotator(-22.f, BeaconYaw + 180.f * (Index % 2), 0.f));
    }
}

void AOrionAircraftLift::SchedulePreview()
{
    if (bPreviewCycle)
        GetWorldTimerManager().SetTimer(PreviewTimer,
            FTimerDelegate::CreateWeakLambda(this, [this]() { RequestLanding(!bAtUpper); }), 8.f, false);
}
