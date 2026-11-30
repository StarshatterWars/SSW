// Structural defaults from Falcon.def; simulation remains data-driven.
#include "FalconShipActor.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/ChildActorComponent.h"
#include "ShipWeaponMountComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AFalconShipActor::AFalconShipActor()
{

    // Native default only: preserve BP and placed-instance scale during construction.
    SetActorScale3D(FVector(0.270000f));
    ApplyFalconDefaults();
    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Falcon"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Fixed(TEXT("/Game/Models/Falcon/Canopy/FalconHullOpen.FalconHullOpen"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Canopy(TEXT("/Game/Models/Falcon/Canopy/FalconCanopy.FalconCanopy"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Interior(TEXT("/Game/Models/Falcon/Canopy/FalconPitOpen.FalconPitOpen"));
    BoardingFixedHull = Fixed.Object;
    BoardingCanopyMesh = Canopy.Object;
    BoardingInteriorMesh = Interior.Object;
    BoardingCanopyPivot = FVector(-.021, -69.141, 18.236);
    BoardingCanopyAngle = -58.f;
    InitializeNativeFighterAttachments(TEXT("FalconPit"), 0.020000f, FVector(131.000000f, 0.000000f, 23.000000f), {
        FFighterLandingGearDefinition(TEXT("GearNose1"), FVector(90.000000f, 0.000000f, -8.000000f), FVector(120.000000f, 0.000000f, -28.000000f)),
        FFighterLandingGearDefinition(TEXT("GearLeft1"), FVector(-79.000000f, -20.000000f, -17.000000f), FVector(-75.000000f, -40.000000f, -37.000000f)),
        FFighterLandingGearDefinition(TEXT("GearRight1"), FVector(-79.000000f, 20.000000f, -17.000000f), FVector(-75.000000f, 40.000000f, -37.000000f)),
    });

}
void AFalconShipActor::OnConstruction(const FTransform& Transform)
{
    ApplyFalconDefaults();
    Super::OnConstruction(Transform);
    ApplyFalconFixedPoints();
    AlignFixedGunMuzzles();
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
