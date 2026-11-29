// Model defaults derived from Orion.def.
#include "OrionShipActor.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CarrierInteriorBuilderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundCue.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
    // Orion mesh-local coordinates before the visual scale and hull rotation.
    constexpr double BulkheadThresholdZ = -10.0043;
    constexpr double BulkheadWallY = 736.5906;
    constexpr double ElevatorPlatformCenterZ = BulkheadThresholdZ - 1.0;
    constexpr double ElevatorTravel = 44.0;
    // The imported cut hull is 2381.7743 mesh units bow to stern.
    constexpr double OrionHullScale = 2230.0 / 2381.7743;
    constexpr double LiftDepth = 72.4;
    constexpr double LiftLength = 122.0;
    constexpr double RoomDepth = 156.0;
}


AOrionShipActor::AOrionShipActor()
{
    static ConstructorHelpers::FObjectFinder<USoundCue> Klaxon(
        TEXT("/Game/VattalusAssets/Common/SoundEffects/S_Alarm1_Cue.S_Alarm1_Cue"));
    LaunchBayKlaxonCue = Klaxon.Object;
    LaunchBayKlaxon = CreateDefaultSubobject<UAudioComponent>(TEXT("LaunchBayKlaxon"));
    LaunchBayKlaxon->SetupAttachment(HullMesh);
    LaunchBayKlaxon->SetRelativeLocation(FVector(0.0, BulkheadWallY + 55.0, BulkheadThresholdZ + 8.0));
    LaunchBayKlaxon->SetAutoActivate(false);

    static ConstructorHelpers::FObjectFinder<UStaticMesh> OriginalHull(TEXT("/Game/Models/Orion/orion.orion"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> CutHull(
        TEXT("/Game/Models/Orion/Bulkhead/SM_Orion_Hull_DoorCut.SM_Orion_Hull_DoorCut"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> PositiveDoor(
        TEXT("/Game/Models/Orion/Bulkhead/SM_Orion_BayDoor_PositiveX.SM_Orion_BayDoor_PositiveX"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> NegativeDoor(
        TEXT("/Game/Models/Orion/Bulkhead/SM_Orion_BayDoor_NegativeX.SM_Orion_BayDoor_NegativeX"));
    OriginalOrionHull = OriginalHull.Object;
    CutOrionHull = CutHull.Object;

    BulkheadDoorActor = CreateDefaultSubobject<USceneComponent>(TEXT("BulkheadDoorActor"));
    BulkheadDoorActor->SetupAttachment(HullMesh);
    auto CreateDoor = [this](FName Name, FName CollisionName, UStaticMesh* Mesh)
    {
        UStaticMeshComponent* Door = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Door->SetupAttachment(BulkheadDoorActor);
        Door->SetMobility(EComponentMobility::Movable);
        Door->SetStaticMesh(Mesh);
        Door->SetCollisionProfileName(TEXT("NoCollision"));
        Door->SetGenerateOverlapEvents(false);
        UBoxComponent* WalkCollision = CreateDefaultSubobject<UBoxComponent>(CollisionName);
        WalkCollision->SetupAttachment(Door);
        WalkCollision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        WalkCollision->SetCollisionObjectType(ECC_WorldStatic);
        WalkCollision->SetCollisionResponseToAllChannels(ECR_Ignore);
        WalkCollision->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        WalkCollision->SetGenerateOverlapEvents(false);
        if (Mesh)
        {
            const FBox MeshBounds = Mesh->GetBoundingBox();
            WalkCollision->SetBoxExtent(MeshBounds.GetExtent());
            WalkCollision->SetRelativeLocation(MeshBounds.GetCenter());
        }
        return Door;
    };
    PositiveBulkheadDoor = CreateDoor(TEXT("PositiveBulkheadDoor"), TEXT("PositiveBulkheadWalkCollision"), PositiveDoor.Object);
    NegativeBulkheadDoor = CreateDoor(TEXT("NegativeBulkheadDoor"), TEXT("NegativeBulkheadWalkCollision"), NegativeDoor.Object);
    CreateReadyingRoom();

    InteriorBuilder = CreateDefaultSubobject<UCarrierInteriorBuilderComponent>(TEXT("OrionInteriorBuilder"));
    InteriorBuilder->SetupAttachment(PointRoot);
    InteriorBuilder->LoadOrionFullInteriorLayout();
    ConfigureTurretsFromShipDef(TEXT("Orion"));
    // Native default only: preserve BP and placed-instance scale during construction.
    SetActorScale3D(FVector(OrionHullScale));
    ApplyOrionDefaults();
    for (int32 DeckIndex = 0; DeckIndex < 4; ++DeckIndex)
    {
        AddNativeFlightDeck(DeckIndex, DeckIndex >= 2);
        AddNativeHangarBay(DeckIndex);
    }
    InitializeNativeAuthoredAttachments(TEXT("Orion"));
    SynchronizeNativeDeckLocations();
    SyncNativeAuthoredPoints();
}

void AOrionShipActor::OnConstruction(const FTransform& Transform)
{
    // Older instances and BP_Orion carry the former native 4x default.
    if (GetActorScale3D().Equals(FVector(4.0)))
        SetActorScale3D(FVector(OrionHullScale));
    ApplyOrionDefaults();
    ConfigureBulkhead();
    Super::OnConstruction(Transform);
    ApplyOrionFixedPoints();
    SynchronizeNativeDeckLocations();
    SyncNativeAuthoredPoints();
    if (InteriorBuilder && InteriorBuilder->bAutoRebuild) InteriorBuilder->RebuildInterior();
}

void AOrionShipActor::BeginPlay()
{
    if (GetActorScale3D().Equals(FVector(4.0)))
        SetActorScale3D(FVector(OrionHullScale));
    ConfigureBulkhead();
    Super::BeginPlay();
}

void AOrionShipActor::ConfigureBulkhead()
{
    UStaticMesh* CurrentHull = HullMesh->GetStaticMesh();
    const bool bUseBulkhead = CutOrionHull && PositiveBulkheadDoor->GetStaticMesh() &&
        NegativeBulkheadDoor->GetStaticMesh() &&
        (!CurrentHull || CurrentHull == OriginalOrionHull || CurrentHull == CutOrionHull);
    if (bUseBulkhead && CurrentHull != CutOrionHull)
        SetHullMesh(CutOrionHull);

    BulkheadDoorActor->SetVisibility(bUseBulkhead, true);
    FighterReadyingRoom->SetVisibility(bUseBulkhead, true);
    const ECollisionEnabled::Type WalkingCollision = bUseBulkhead ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
    TArray<USceneComponent*> DoorPieces;
    BulkheadDoorActor->GetChildrenComponents(true, DoorPieces);
    for (USceneComponent* Piece : DoorPieces)
        if (UBoxComponent* Box = Cast<UBoxComponent>(Piece))
            Box->SetCollisionEnabled(WalkingCollision);

    TArray<USceneComponent*> RoomPieces;
    FighterReadyingRoom->GetChildrenComponents(false, RoomPieces);
    for (USceneComponent* Piece : RoomPieces)
        if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Piece))
            Mesh->SetCollisionEnabled(WalkingCollision);
}

void AOrionShipActor::SetBulkheadDoorOpening(bool bPositiveX, float Fraction)
{
    UStaticMeshComponent* Door = bPositiveX ? PositiveBulkheadDoor : NegativeBulkheadDoor;
    if (const UStaticMesh* Mesh = Door->GetStaticMesh())
    {
        const double Travel = BulkheadThresholdZ - Mesh->GetBoundingBox().Max.Z;
        Door->SetRelativeLocation(FVector(0, 0, Travel * FMath::Clamp(Fraction, 0.0f, 1.0f)));
    }
}

void AOrionShipActor::SetFighterElevatorHeight(bool bPositiveX, float Fraction)
{
    UStaticMeshComponent* Platform = bPositiveX ? PositiveFighterElevator : NegativeFighterElevator;
    FVector Center = Platform->GetRelativeLocation();
    Center.Z = ElevatorPlatformCenterZ - ElevatorTravel * (1.0f - FMath::Clamp(Fraction, 0.0f, 1.0f));
    Platform->SetRelativeLocation(Center);
}

FVector AOrionShipActor::FitLaunchCameraToReadyingRoom(const FVector& Target, const FVector& ChaseEye) const
{
    if (!FighterReadyingRoom->IsVisible())
        return ChaseEye;
    const FTransform Frame = HullMesh->GetComponentTransform();
    const FVector LocalTarget = Frame.InverseTransformPosition(Target);
    if (LocalTarget.Y < BulkheadWallY - RoomDepth || LocalTarget.Y > BulkheadWallY + 38.0 ||
        FMath::Abs(LocalTarget.X) > 89.0)
        return ChaseEye;

    // Keep the eye in the fighter's lane. The normal aft chase position can
    // sit beyond the staging room's back wall or outside the hull at lift level.
    const double Side = LocalTarget.X < 0.0 ? -1.0 : 1.0;
    const FVector RoomEye(FMath::Clamp(LocalTarget.X + Side * 8.0, -74.0, 74.0),
        FMath::Max(BulkheadWallY - RoomDepth + 6.0, LocalTarget.Y - 72.0),
        FMath::Min(23.0, LocalTarget.Z + 15.0));
    const double DeckBlend = FMath::SmoothStep(BulkheadWallY, BulkheadWallY + 38.0, LocalTarget.Y);
    return FMath::Lerp(Frame.TransformPosition(RoomEye), ChaseEye, DeckBlend);
}

void AOrionShipActor::PlayLaunchBayKlaxon()
{
    if (!LaunchBayKlaxonCue || GetNetMode() == NM_DedicatedServer || LaunchBayKlaxon->IsPlaying())
        return;

    const float Units = static_cast<float>(GetPresentationUnitsPerMeter());
    LaunchBayKlaxon->bOverrideAttenuation = true;
    LaunchBayKlaxon->AttenuationOverrides.AttenuationShapeExtents = FVector(45.0f * Units, 0.0f, 0.0f);
    LaunchBayKlaxon->AttenuationOverrides.FalloffDistance = 145.0f * Units;
    LaunchBayKlaxon->SetSound(LaunchBayKlaxonCue);
    LaunchBayKlaxon->Play();
}

bool AOrionShipActor::UpdateLaunchTransfer(bool bPositiveX, double Elapsed, FVector& LiftPoint, FVector& DoorPoint)
{
    if (!FighterReadyingRoom->IsVisible())
        return false;

    const float LiftFraction = static_cast<float>(FMath::Clamp(Elapsed / 3.0, 0.0, 1.0));
    const float DoorFraction = static_cast<float>(FMath::Clamp((Elapsed - 1.5) / 1.5, 0.0, 1.0));
    SetFighterElevatorHeight(bPositiveX, LiftFraction);
    SetBulkheadDoorOpening(bPositiveX, DoorFraction);

    const FTransform HullFrame = GetSimulationPartTransform(*HullMesh);
    const FVector Platform = (bPositiveX ? PositiveFighterElevator : NegativeFighterElevator)->GetRelativeLocation();
    LiftPoint = HullFrame.TransformPosition(Platform + FVector(0, 0, 1));
    DoorPoint = HullFrame.TransformPosition(FVector(Platform.X, BulkheadWallY + 4.0, BulkheadThresholdZ));
    return true;
}

void AOrionShipActor::CreateReadyingRoom()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> DeckMaterial(TEXT("/Game/Models/Orion/Hangar.Hangar"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> WallMaterial(TEXT("/Game/Models/Orion/Hull.Hull"));

    FighterReadyingRoom = CreateDefaultSubobject<USceneComponent>(TEXT("FighterReadyingRoom"));
    FighterReadyingRoom->SetupAttachment(HullMesh);

    // Query collision serves walking pawns. Flight collision continues to use the native simulation.
    auto AddPiece = [this](FName Name, const FVector& Center, const FVector& Size, UMaterialInterface* Material)
    {
        UStaticMeshComponent* Piece = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Piece->SetupAttachment(FighterReadyingRoom);
        Piece->SetMobility(EComponentMobility::Movable);
        Piece->SetStaticMesh(Cube.Object);
        Piece->SetMaterial(0, Material);
        Piece->SetRelativeLocation(FVector(Center.X, BulkheadWallY - Center.Y, Center.Z));
        Piece->SetRelativeScale3D(Size / 100.0);
        Piece->SetCollisionObjectType(ECC_WorldStatic);
        Piece->SetCollisionResponseToAllChannels(ECR_Ignore);
        Piece->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Piece->SetGenerateOverlapEvents(false);
        return Piece;
    };

    // Room depth is measured inward from the bulkhead. Keep the Falcon's
    // full aircraft envelope inside each shaft when the platform travels.
    const double RearEdge = LiftDepth + LiftLength * 0.5;
    const double LowerCenter = ElevatorPlatformCenterZ - ElevatorTravel * 0.5;
    AddPiece(TEXT("ReadyingThresholdDeck"), FVector(0, 5.7, ElevatorPlatformCenterZ), FVector(188, 11.4, 2), DeckMaterial.Object);
    AddPiece(TEXT("ReadyingRearDeck"), FVector(0, (RearEdge + RoomDepth) * 0.5, ElevatorPlatformCenterZ),
        FVector(188, RoomDepth - RearEdge, 2), DeckMaterial.Object);
    AddPiece(TEXT("ReadyingCenterDeck"), FVector(0, LiftDepth, ElevatorPlatformCenterZ), FVector(14, LiftLength, 2), DeckMaterial.Object);
    AddPiece(TEXT("ReadyingPortDeck"), FVector(-90.5, LiftDepth, ElevatorPlatformCenterZ), FVector(7, LiftLength, 2), DeckMaterial.Object);
    AddPiece(TEXT("ReadyingStarboardDeck"), FVector(90.5, LiftDepth, ElevatorPlatformCenterZ), FVector(7, LiftLength, 2), DeckMaterial.Object);
    AddPiece(TEXT("LowerStagingDeck"), FVector(0, LiftDepth, ElevatorPlatformCenterZ - ElevatorTravel - 2), FVector(188, LiftLength, 2), DeckMaterial.Object);
    AddPiece(TEXT("StagingFrontWall"), FVector(0, 10.9, LowerCenter), FVector(188, 1, ElevatorTravel), WallMaterial.Object);
    AddPiece(TEXT("StagingRearWall"), FVector(0, RearEdge + 0.5, LowerCenter), FVector(188, 1, ElevatorTravel), WallMaterial.Object);
    AddPiece(TEXT("StagingPortWall"), FVector(-87.5, LiftDepth, LowerCenter), FVector(1, LiftLength, ElevatorTravel), WallMaterial.Object);
    AddPiece(TEXT("StagingStarboardWall"), FVector(87.5, LiftDepth, LowerCenter), FVector(1, LiftLength, ElevatorTravel), WallMaterial.Object);
    NegativeFighterElevator = AddPiece(TEXT("PortFighterElevator"), FVector(-47, LiftDepth, ElevatorPlatformCenterZ), FVector(79.8, LiftLength - 0.2, 2), DeckMaterial.Object);
    PositiveFighterElevator = AddPiece(TEXT("StarboardFighterElevator"), FVector(47, LiftDepth, ElevatorPlatformCenterZ), FVector(79.8, LiftLength - 0.2, 2), DeckMaterial.Object);
    AddPiece(TEXT("ReadyingCeiling"), FVector(0, RoomDepth * 0.5, 27), FVector(188, RoomDepth, 2), WallMaterial.Object);
    AddPiece(TEXT("ReadyingAftWall"), FVector(0, RoomDepth, 8), FVector(188, 2, 36), WallMaterial.Object);
    AddPiece(TEXT("ReadyingPortWall"), FVector(-94, RoomDepth * 0.5, 8), FVector(2, RoomDepth, 36), WallMaterial.Object);
    AddPiece(TEXT("ReadyingStarboardWall"), FVector(94, RoomDepth * 0.5, 8), FVector(2, RoomDepth, 36), WallMaterial.Object);
    AddPiece(TEXT("PortMunitionsLocker"), FVector(-83, 144, -2), FVector(9, 15, 16), WallMaterial.Object);
    AddPiece(TEXT("StarboardMunitionsLocker"), FVector(83, 144, -2), FVector(9, 15, 16), WallMaterial.Object);
    AddPiece(TEXT("LoadoutBench"), FVector(0, 148, -6), FVector(14, 6, 8), DeckMaterial.Object);
}

void AOrionShipActor::ApplyOrionDefaults()
{
    // Orion's imported hull points along mesh +Y. The shared VisualRoot turns
    // -Y into flight +X, so compensate only this mesh; authored deck points,
    // turrets, simulation coordinates and the carrier camera stay unchanged.
    if (HullMesh) HullMesh->SetRelativeRotation(FRotator(0.0f, 180.0f, 0.0f));
    bAutoRebuildGeneratedComponents = true;
    bRebuildOnConstruction = true;
    bEnableMainEngineEmitters = true;
    bEnableThrusterEmitters = true;
    MainEngineEmitterRelativeScale = FVector(1.15f, 0.5f, 0.5f);
    MainEngineEmitterRelativeRotation = FRotator(0.0f, 180.0f, 0.0f);

    // Runtime Ship systems own these emitters; do not duplicate fallback ports.
    NumMainEnginePoints = 0;
    NumThrusterPoints = 0;
    MainEnginePointDefs.Empty();
    ThrusterPointDefs.Empty();
    NavLightDefs.Empty();

    // Camera definitions: (right, forward, up) -> UE (forward, right, up).
    // Subsystem/model points: (right, up, forward) -> UE (forward, right, up).
    BridgePointOffset = FVector(600.0f, 0.0f, 100.0f);
    ChasePointOffset = FVector(-1800.0f, 0.0f, 170.0f);
    FocusPointOffset = FVector(600.0f, 0.0f, 100.0f);
    DriveCenterPointOffset = FVector(-1240.0f, 0.0f, 48.0f);
    QuantumPointOffset = FVector(0.0f, 0.0f, 0.0f);
    ShieldPointOffset = FVector(0.0f, 0.0f, 0.0f);
    SensorPointOffset = FVector(380.0f, 0.0f, -16.0f);
    NavPointOffset = FVector(60.0f, 0.0f, 16.0f);
    ReactorPointOffset = FVector(-180.0f, 0.0f, -48.0f);
    ComputerPointAOffset = FVector(80.0f, 20.0f, 16.0f);
    ComputerPointBOffset = FVector(80.0f, -20.0f, -16.0f);


    WeaponMountPointDefs.Empty();
    NumWeaponMountPoints = 10;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 1_1");
        Point.LocalOffset = FVector(704.0f, 128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, 60.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 2_2");
        Point.LocalOffset = FVector(704.0f, -128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, -60.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 3_3");
        Point.LocalOffset = FVector(228.0f, 128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, 90.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 4_4");
        Point.LocalOffset = FVector(228.0f, -128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, -90.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 5_5");
        Point.LocalOffset = FVector(-830.0f, 64.0f, 103.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 6_6");
        Point.LocalOffset = FVector(-830.0f, -64.0f, 103.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_7");
        Point.LocalOffset = FVector(960.0f, 0.0f, 70.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_8");
        Point.LocalOffset = FVector(960.0f, 0.0f, -75.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_9");
        Point.LocalOffset = FVector(-830.0f, 64.0f, -132.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_10");
        Point.LocalOffset = FVector(-830.0f, -64.0f, -132.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    TurretBasePointDefs.Empty();
    NumTurretBasePoints = 10;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 1_1_Base");
        Point.LocalOffset = FVector(704.0f, 128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, 60.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 2_2_Base");
        Point.LocalOffset = FVector(704.0f, -128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, -60.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 3_3_Base");
        Point.LocalOffset = FVector(228.0f, 128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, 90.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 4_4_Base");
        Point.LocalOffset = FVector(228.0f, -128.0f, 95.0f);
        Point.LocalRotation = FRotator(0.0f, -90.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 5_5_Base");
        Point.LocalOffset = FVector(-830.0f, 64.0f, 103.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Vanguard 6_6_Base");
        Point.LocalOffset = FVector(-830.0f, -64.0f, 103.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_7_Base");
        Point.LocalOffset = FVector(960.0f, 0.0f, 70.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_8_Base");
        Point.LocalOffset = FVector(960.0f, 0.0f, -75.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_9_Base");
        Point.LocalOffset = FVector(-830.0f, 64.0f, -132.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Port Phalanx_10_Base");
        Point.LocalOffset = FVector(-830.0f, -64.0f, -132.0f);
        Point.LocalRotation = FRotator(0.0f, 180.0f, 0.0f);
        TurretBasePointDefs.Add(Point);
    }
    DockPointDefs.Empty();
    NumDockPoints = 8;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 1_Spot_1");
        Point.LocalOffset = FVector(775.0f, 45.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 1_Spot_2");
        Point.LocalOffset = FVector(775.0f, 75.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 1_Spot_3");
        Point.LocalOffset = FVector(775.0f, 60.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 2_Spot_1");
        Point.LocalOffset = FVector(775.0f, -45.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 2_Spot_2");
        Point.LocalOffset = FVector(775.0f, -75.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 2_Spot_3");
        Point.LocalOffset = FVector(775.0f, -60.0f, -20.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 3_Spot_1");
        Point.LocalOffset = FVector(-500.0f, 305.0f, -12.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 4_Spot_1");
        Point.LocalOffset = FVector(-500.0f, -305.0f, -12.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        DockPointDefs.Add(Point);
    }
    LandingPointDefs.Empty();
    NumLandingPoints = 2;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 3_Recovery");
        Point.LocalOffset = FVector(-1950.0f, 305.0f, 0.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        LandingPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Deck 4_Recovery");
        Point.LocalOffset = FVector(-1950.0f, -305.0f, 0.0f);
        Point.LocalRotation = FRotator(0.0f, 0.0f, 0.0f);
        LandingPointDefs.Add(Point);
    }
}

void AOrionShipActor::ApplyOrionFixedPoints()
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
