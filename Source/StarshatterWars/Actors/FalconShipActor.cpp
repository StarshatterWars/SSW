// Structural defaults from Falcon.def; simulation remains data-driven.
#include "FalconShipActor.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/ChildActorComponent.h"
#include "ShipWeaponMountComponent.h"
#include "Components/TextRenderComponent.h"
#include "NpcPilotActor.h"
#include "OrionSortieBoard.h"
#include "OrionNameTape.h"
#include "PlayerCharacter.h"
#include "Sim.h"
#include "Ship.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
    const FVector FalconLadderMount(-22., -49., -37.);
    constexpr double FalconHullScale = 0.27 * 24.0 / 95.88;
    constexpr float FalconCockpitScale = static_cast<float>(0.02 * (FalconHullScale / 0.27));
}

AFalconShipActor::AFalconShipActor()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Fixed(TEXT("/Game/Models/Falcon/Canopy/FalconHullOpen.FalconHullOpen"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Canopy(TEXT("/Game/Models/Falcon/Canopy/FalconCanopy.FalconCanopy"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Interior(TEXT("/Game/Models/Falcon/Canopy/FalconPitOpen.FalconPitOpen"));
    BoardingFixedHull = Fixed.Object;
    BoardingCanopyMesh = Canopy.Object;
    BoardingInteriorMesh = Interior.Object;
    BoardingCanopyPivot = FVector(-.021, -69.141, 18.236);
    BoardingCanopyAngle = -58.f;

    PortPilotMarking = CreateDefaultSubobject<UTextRenderComponent>(TEXT("PortPilotMarking"));
    StarboardPilotMarking = CreateDefaultSubobject<UTextRenderComponent>(TEXT("StarboardPilotMarking"));
    for (UTextRenderComponent* Marking : {PortPilotMarking.Get(), StarboardPilotMarking.Get()})
    {
        const float Side = Marking == PortPilotMarking.Get() ? -1.f : 1.f;
        Marking->SetupAttachment(HullMesh);
        Marking->SetRelativeLocation(FVector(Side * 16.40f, -66.f, 8.79f));
        Marking->SetRelativeRotation(FRotator(41.62f, Side < 0.f ? -178.05f : -1.95f, 0.f));
        Marking->SetHorizontalAlignment(EHTA_Center);
        Marking->SetVerticalAlignment(EVRTA_TextCenter);
        Marking->SetWorldSize(1.65f);
        Marking->SetTextRenderColor(FColor(213, 231, 241));
        Marking->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Marking->SetText(FText::GetEmpty());
    }

    struct FGroundMesh
    {
        const TCHAR* Name;
        FVector Location;
    };
    const FGroundMesh Hardware[] = {
        {TEXT("SM_FalconNoseGearDoorPort"), FVector(-10.6, -110., -5.040)},
        {TEXT("SM_FalconMainGearDoorPort"), FVector(-36.5, 67., -6.210)},
        {TEXT("SM_FalconNoseGearDoorStarboard"), FVector(10.6, -110., -5.088)},
        {TEXT("SM_FalconMainGearDoorStarboard"), FVector(36.5, 67., -6.213)},
        {TEXT("SM_FalconBoardingLadder"), FalconLadderMount},
        {TEXT("SM_FalconExternalStoreRails"), FVector::ZeroVector},
        {TEXT("SM_FalconCallsignPanels"), FVector::ZeroVector}
    };
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Hardware); ++Index)
    {
        const FGroundMesh& Part = Hardware[Index];
        UStaticMeshComponent* Mesh = CreateDefaultSubobject<UStaticMeshComponent>(FName(Part.Name));
        const FString Path = FString::Printf(TEXT("/Game/Models/Falcon/GroundHardware/%s.%s"), Part.Name, Part.Name);
        ConstructorHelpers::FObjectFinder<UStaticMesh> Asset(*Path);
        Mesh->SetStaticMesh(Asset.Object);
        Mesh->SetupAttachment(HullMesh);
        Mesh->SetRelativeLocation(Part.Location);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        if (Index < 4)
            GearDoors.Add(Mesh);
        else if (Index == 4)
        {
            BoardingLadder = Mesh;
            Mesh->SetVisibility(false);
        }
    }

    BoardingLadderCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("BoardingLadderCollision"));
    BoardingLadderCollision->SetupAttachment(BoardingLadder);
    BoardingLadderCollision->SetCollisionObjectType(ECC_WorldDynamic);
    BoardingLadderCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
    BoardingLadderCollision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    BoardingLadderCollision->SetGenerateOverlapEvents(false);
    BoardingLadderCollision->SetCanEverAffectNavigation(false);
    BoardingLadderCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    if (const UStaticMesh* LadderMesh = BoardingLadder->GetStaticMesh())
    {
        const FBox Bounds = LadderMesh->GetBoundingBox();
        BoardingLadderCollision->SetRelativeLocation(Bounds.GetCenter());
        BoardingLadderCollision->InitBoxExtent(Bounds.GetExtent());
    }

    BoardingPlatform = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BoardingPlatform"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> PlatformAsset(
        TEXT("/Game/Models/Falcon/GroundHardware/SM_FalconBoardingPlatform.SM_FalconBoardingPlatform"));
    BoardingPlatform->SetStaticMesh(PlatformAsset.Object);
    BoardingPlatform->SetupAttachment(BoardingLadder);
    BoardingPlatform->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    BoardingPlatform->SetVisibility(false);

    BoardingPlatformCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("BoardingPlatformCollision"));
    BoardingGuardrailCollision = CreateDefaultSubobject<UBoxComponent>(TEXT("BoardingGuardrailCollision"));
    for (UBoxComponent* Collision : {BoardingPlatformCollision.Get(), BoardingGuardrailCollision.Get()})
    {
        Collision->SetupAttachment(BoardingPlatform);
        Collision->SetCollisionObjectType(ECC_WorldDynamic);
        Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
        Collision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Collision->SetGenerateOverlapEvents(false);
        Collision->SetCanEverAffectNavigation(false);
        Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    }
    BoardingPlatformCollision->SetRelativeLocation(FVector(-4.9, -10.5, 54.7));
    BoardingPlatformCollision->InitBoxExtent(FVector(9.05, 6.2, .8));
    BoardingGuardrailCollision->SetRelativeLocation(FVector(-13., -10.5, 60.05));
    BoardingGuardrailCollision->InitBoxExtent(FVector(.6, 6., 5.85));

    // Native default only: preserve BP and placed-instance scale during construction.
    SetActorScale3D(FVector(FalconHullScale));
    ApplyFalconDefaults();
    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Falcon"));
    InitializeNativeFighterAttachments(TEXT("FalconPit"), FalconCockpitScale, FVector(131.000000f, 0.000000f, 23.000000f), {
        FFighterLandingGearDefinition(TEXT("GearNose1"), FVector(90.000000f, 0.000000f, -8.000000f), FVector(120.000000f, 0.000000f, -37.000000f)),
        FFighterLandingGearDefinition(TEXT("GearLeft1"), FVector(-79.000000f, -20.000000f, -17.000000f), FVector(-75.000000f, -40.000000f, -37.000000f)),
        FFighterLandingGearDefinition(TEXT("GearRight1"), FVector(-79.000000f, 20.000000f, -17.000000f), FVector(-75.000000f, 40.000000f, -37.000000f)),
    });

}
void AFalconShipActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    UpdatePilotMarkings();
    UpdateGroundHardware();
}

void AFalconShipActor::UpdatePilotMarkings()
{
    FString PilotName;
    FString Callsign;
    if (const ANpcPilotActor* Pilot = GetAssignedNpcPilot())
    {
        PilotName = ResolveOrionNpcPilotName(Pilot->GetCallsign()).ToString();
        Callsign = Pilot->GetCallsign().ToString();
    }
    else if (Sim* Simulation = Sim::GetSim();
        Simulation && GetRuntimeShip() && GetRuntimeShip() == Simulation->GetPlayerShip())
    {
        if (const PlayerCharacter* Player = PlayerCharacter::GetCurrentPlayer())
        {
            PilotName = Player->GetName();
            Callsign = Player->GetCallsign();
        }
#if !UE_BUILD_SHIPPING
        if (!OrionMovieCallsign().IsEmpty())
        {
            PilotName.Reset();
            Callsign = OrionMovieCallsign();
        }
#endif
    }

    PilotName.TrimStartAndEndInline();
    Callsign.TrimStartAndEndInline();
    FString Marking = PilotName;
    if (!Callsign.IsEmpty() && !PilotName.Equals(Callsign, ESearchCase::IgnoreCase))
        Marking += PilotName.IsEmpty() ? Callsign : FString::Printf(TEXT("\n\"%s\""), *Callsign);

    if (Marking != LastPilotMarking)
    {
        LastPilotMarking = Marking;
        const FText Caption = FText::FromString(Marking);
        PortPilotMarking->SetText(Caption);
        StarboardPilotMarking->SetText(Caption);
        for (auto* Mark : {PortPilotMarking.Get(), StarboardPilotMarking.Get()})
        {
            Mark->SetWorldSize(Marking.Contains(TEXT("\n")) ? 1.48f : 2.26f);
            Mark->SetXScale(1.f);
            const float Width = Mark->GetTextLocalSize().Y;
            if (Width > 17.5f) Mark->SetXScale(17.5f / Width);
        }
#if !UE_BUILD_SHIPPING
        if (!Callsign.IsEmpty() && Callsign == OrionMovieCallsign())
            UE_LOG(LogTemp, Display, TEXT("[Falcon] Movie callsign fitted to port and starboard panels"));
#endif
    }
}

void AFalconShipActor::OnConstruction(const FTransform& Transform)
{
    if (GetActorScale3D().Equals(FVector(0.27), 0.0001))
        SetActorScale3D(FVector(FalconHullScale));
    ApplyFalconDefaults();
    Super::OnConstruction(Transform);
    ApplyFalconFixedPoints();
    AlignFixedGunMuzzles();
    UpdateGroundHardware();
}
float AFalconShipActor::GetVisualGearDeployment(float Deployment) const
{
    const bool bDoorsInstalled = GearDoors.Num() == 4 &&
        !GearDoors.ContainsByPredicate([](const UStaticMeshComponent* Door) { return !Door || !Door->GetStaticMesh(); });
    return bDoorsInstalled ? FMath::Clamp((Deployment - .18f) / .82f, 0.f, 1.f) : Deployment;
}

FTransform AFalconShipActor::GetBoardingLadderAnchor() const
{
    const FTransform Hull = HullMesh->GetComponentTransform();
    return FTransform(Hull.TransformVectorNoScale(FVector::XAxisVector).Rotation(),
        Hull.TransformPosition(FalconLadderMount + FVector(-5.6, 0., 0.)));
}

bool AFalconShipActor::IsBoardingLadderApproach(const FVector& Feet, const FVector& TravelDirection) const
{
    if (BoardingLadderCollision->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
        return false;

    const FVector ToLadder = GetBoardingLadderAnchor().GetLocation() - Feet;
    return ToLadder.SizeSquared2D() <= FMath::Square(110.0) && FMath::Abs(ToLadder.Z) <= 70.0
        && FVector::DotProduct(TravelDirection.GetSafeNormal2D(), ToLadder.GetSafeNormal2D()) >= 0.85;
}

FVector AFalconShipActor::GetBoardingCockpitSeat() const
{
    return HullMesh->GetComponentTransform().TransformPosition(FVector(0., -65., 13.));
}

FVector AFalconShipActor::GetBoardingPlatformLocation() const
{
    return BoardingPlatform->GetComponentTransform().TransformPosition(FVector(-4.9, -10.5, 55.5));
}

void AFalconShipActor::UpdateGroundHardware()
{
    const float Deployment = GetLandingGearDeployment();
    const float OpenFraction = FMath::SmoothStep(0.f, .18f, Deployment);
    for (UStaticMeshComponent* Door : GearDoors)
    {
        const float Sign = Door->GetRelativeLocation().X < 0. ? 1.f : -1.f;
        Door->SetRelativeRotation(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(Sign * 95.f * OpenFraction)));
    }

    // Gear stays down during the tow. Only an open boarding canopy
    // authorizes the ladder, platform and their collision volumes.
    const bool bLadderVisible = HasReadyLadder();
    if (BoardingLadder->IsVisible() != bLadderVisible)
        BoardingLadder->SetVisibility(bLadderVisible);

    const auto LadderCollision = bLadderVisible && BoardingLadder->GetStaticMesh()
        ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
    if (BoardingLadderCollision->GetCollisionEnabled() != LadderCollision)
        BoardingLadderCollision->SetCollisionEnabled(LadderCollision);

    const bool bPlatformDeployed = bLadderVisible && BoardingPlatform->GetStaticMesh();
    if (BoardingPlatform->IsVisible() != bPlatformDeployed)
        BoardingPlatform->SetVisibility(bPlatformDeployed);
    const auto PlatformCollision = bPlatformDeployed ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
    for (UBoxComponent* Collision : {BoardingPlatformCollision.Get(), BoardingGuardrailCollision.Get()})
        if (Collision->GetCollisionEnabled() != PlatformCollision)
            Collision->SetCollisionEnabled(PlatformCollision);
}

void AFalconShipActor::ApplyFalconDefaults()
{
    bAutoRebuildGeneratedComponents = true;
    bRebuildOnConstruction = true;
    bEnableMainEngineEmitters = true;
    bEnableThrusterEmitters = true;
    MainEngineEmitterRelativeScale = FVector(1.15f, 0.5f, 0.5f);
    MainEngineEmitterRelativeRotation = FRotator(0.0f,180.0f,0.0f);
    // Runtime systems provide engine/thruster/nav-light definitions.
    NumMainEnginePoints = NumThrusterPoints = 0;
    MainEnginePointDefs.Empty(); ThrusterPointDefs.Empty(); NavLightDefs.Empty();
    BridgePointOffset = FVector(131.000000f, 0.000000f, 23.000000f);
    ChasePointOffset = FVector(-750.000000f, 0.000000f, 80.000000f);
    FocusPointOffset = FVector(131.000000f, 0.000000f, 23.000000f);
    DriveCenterPointOffset = FVector(-130.000000f, 0.000000f, 0.000000f);
    QuantumPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    ShieldPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    SensorPointOffset = FVector(100.000000f, 0.000000f, 0.000000f);
    NavPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    ReactorPointOffset = FVector(-40.000000f, 0.000000f, 0.000000f);
    ComputerPointAOffset = FVector(80.000000f, 20.000000f, 0.000000f);
    ComputerPointBOffset = FVector(80.000000f, -20.000000f, 0.000000f);

    WeaponMountPointDefs.Empty();
    NumWeaponMountPoints = 5;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Cannon_1");
        Point.LocalOffset = FVector(-32.000000f, 0.000000f, 0.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-1_2");
        Point.LocalOffset = FVector(-145.000000f, -110.000000f, -7.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-2_3");
        Point.LocalOffset = FVector(-145.000000f, -93.000000f, -5.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-3_4");
        Point.LocalOffset = FVector(-145.000000f, 93.000000f, -5.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-4_5");
        Point.LocalOffset = FVector(-145.000000f, 110.000000f, -7.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    TurretBasePointDefs.Empty();
    NumTurretBasePoints = 0;
    DockPointDefs.Empty();
    NumDockPoints = 0;
    LandingPointDefs.Empty();
    NumLandingPoints = 0;
}
void AFalconShipActor::ApplyFalconFixedPoints()
{
    if (BridgePoint) BridgePoint->SetRelativeLocation(BridgePointOffset);
    if (ChasePoint) ChasePoint->SetRelativeLocation(ChasePointOffset);
    if (FocusPoint) FocusPoint->SetRelativeLocation(FocusPointOffset);
    if (DriveCenterPoint) DriveCenterPoint->SetRelativeLocation(DriveCenterPointOffset);
    if (QuantumPoint) QuantumPoint->SetRelativeLocation(QuantumPointOffset);
    if (ShieldPoint) ShieldPoint->SetRelativeLocation(ShieldPointOffset);
    if (SensorPoint) SensorPoint->SetRelativeLocation(SensorPointOffset);
    if (NavPoint) NavPoint->SetRelativeLocation(NavPointOffset);
    if (ReactorPoint) ReactorPoint->SetRelativeLocation(ReactorPointOffset);
    if (ComputerPointA) ComputerPointA->SetRelativeLocation(ComputerPointAOffset);
    if (ComputerPointB) ComputerPointB->SetRelativeLocation(ComputerPointBOffset);
}


void AFalconShipActor::ApplyAuthoredAttachmentDefaults()
{
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    { FShipPointDef Point; Point.PointName = TEXT("Cannon");
      Point.LocalOffset = FVector(-32.000000f, 0.000000f, 0.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-1");
      Point.LocalOffset = FVector(-145.000000f, -110.000000f, -7.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-2");
      Point.LocalOffset = FVector(-145.000000f, -93.000000f, -5.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-3");
      Point.LocalOffset = FVector(-145.000000f, 93.000000f, -5.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-4");
      Point.LocalOffset = FVector(-145.000000f, 110.000000f, -7.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    SyncShipAttachmentCounts();
}


void AFalconShipActor::AlignFixedGunMuzzles()
{
    if (!HullMesh || AuthoredWeaponPointComponents.IsEmpty()) return;
    UShipWeaponMountComponent* Gun=Cast<UShipWeaponMountComponent>(AuthoredWeaponPointComponents[0].Get());
    if (!Gun || Gun->bLoadoutHardpoint) return;

    // Centers of the outer fixed-barrel front rings in the imported Falcon
    // mesh, measured from its vertices. These are mesh-local positions, not
    // the legacy DEF's forward-130 muzzle positions. Preserve the two-shot
    // legacy gun cycle; only the native muzzle presentation frame changes.
    const FVector HullMuzzles[] = {
        FVector(-30.271500, -5.209600, 8.124070),
        FVector( 31.821710, -5.209610, 8.124070)
    };
    const FTransform HullTransform=HullMesh->GetComponentTransform();
    const FTransform MountTransform=Gun->GetComponentTransform();
    for (int32 Index=0;Index<UE_ARRAY_COUNT(HullMuzzles);++Index)
    {
        if (!Gun->BarrelComponents.IsValidIndex(Index) || !Gun->BarrelComponents[Index]) continue;
        Gun->BarrelComponents[Index]->SetRelativeLocation(
            MountTransform.InverseTransformPosition(HullTransform.TransformPosition(HullMuzzles[Index])));
        Gun->BarrelComponents[Index]->SetRelativeRotation(FRotator::ZeroRotator);
    }
}
