// Structural defaults from Eagle.def; simulation remains data-driven.
#include "EagleShipActor.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "FighterLandingGearComponent.h"
#include "Engine/StaticMesh.h"
#include "UObject/ConstructorHelpers.h"

AEagleShipActor::AEagleShipActor()
{
    SetActorScale3D(FVector(.25 * SSWFighterScale::LegacyToCarrier));
    bPropulsionPortsInModelUnits = false;
    ThrusterPortHullName = TEXT("Eagle");
    // Hull surface positions in actor axes, ordered as the DEF's RCS ports.
    HullThrusterPortPositions = {
        FVector(-2.45, -97.73, 12.10),
        FVector(-6.57, -92.59, -23.82),
        FVector(-6.58, 92.59, -23.83),
        FVector(-2.46, 97.73, 11.98),
        FVector(-182.61, -5.65, -10.14),
        FVector(-182.61, 5.45, -10.14),
        FVector(-135.67, -11.08, 15.44),
        FVector(-135.67, 11.08, 15.43),
        FVector(-136.01, -12.11, -16.08),
        FVector(-136.01, 12.10, -16.07),
        FVector(99.94, -13.01, 9.59),
        FVector(99.94, 12.99, 9.57),
        FVector(99.40, -15.42, -13.63),
        FVector(99.40, 16.00, -13.63),
        FVector(-2.09, -111.14, 11.77),
        FVector(9.91, -111.08, 11.89),
        FVector(-2.09, 111.11, 11.77),
        FVector(9.91, 111.05, 11.89),
    };
    for (const TCHAR* Model : {TEXT("Javelin"),TEXT("Vector"),TEXT("Harpoon"),TEXT("Hammer")})
    {
        ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(*FString::Printf(
            TEXT("/Game/Models/Weapons/Eagle/SM_Eagle_%s.SM_Eagle_%s"),Model,Model));
        if (Mesh.Succeeded()) RackModels.Add(FName(Model),Mesh.Object);
    }
    ApplyEagleDefaults();
    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Eagle"));
    InitializeNativeFighterAttachments(TEXT("EaglePit"), .02f * SSWFighterScale::LegacyToCarrier, FVector(23.000000f, 0.000000f, 102.000000f), {
        FFighterLandingGearDefinition(TEXT("GearNose1"), FVector(100.000000f, 0.000000f, -18.000000f), FVector(130.000000f, 0.000000f, -50.000000f)),
        FFighterLandingGearDefinition(TEXT("GearLeft1"), FVector(-74.000000f, -20.000000f, -20.000000f), FVector(-70.000000f, -40.000000f, -50.000000f)),
        FFighterLandingGearDefinition(TEXT("GearRight1"), FVector(-74.000000f, 20.000000f, -20.000000f), FVector(-70.000000f, 40.000000f, -50.000000f)),
    });

}
void AEagleShipActor::OnConstruction(const FTransform& Transform)
{
    if (GetActorScale3D().Equals(FVector(.25), .0001))
        SetActorScale3D(FVector(.25 * SSWFighterScale::LegacyToCarrier));
    if (FMath::IsNearlyEqual(AuthoredCockpitScale,.02f))
        AuthoredCockpitScale=.02f * SSWFighterScale::LegacyToCarrier;
    ApplyEagleDefaults();
    Super::OnConstruction(Transform);
    ApplyEagleFixedPoints();
    // Existing Blueprint component templates retained the short nose strut.
    if (LandingGearActors.Num() && LandingGearActors[0])
        LandingGearActors[0]->ExtendedPosition.Z=-50.;
}
void AEagleShipActor::FitCarriedStore(USceneComponent& Rail,AActor& Store) const
{
    // A carried missile inherits the Eagle scale. Fit the visual only, never the
    // mount transform (also used to resolve the actual projectile launch point).
    for (auto* Body:TInlineComponentArray<UStaticMeshComponent*>(&Store))
    {
        UStaticMesh* Original=Body->GetStaticMesh();
        if (!Original) continue;
        const auto* Compact=RackModels.Find(Original->GetFName());
        if (!Compact || !Compact->Get() || !Body->SetStaticMesh(Compact->Get())) continue;
        const auto Bounds=[&]() {
            return Body->GetStaticMesh()->GetBoundingBox().TransformBy(GetSimulationPartTransform(*Body));
        };
        const FVector Size=Bounds().GetSize();
        if (Size.GetMin()<=UE_SMALL_NUMBER) return;
        const double Fit=FitScale(Size);
        Store.SetActorScale3D(Store.GetActorScale3D()*Fit);
        const FVector Offset=GetSimulationPartTransform(Rail).GetLocation()-Bounds().GetCenter();
        Store.AddActorWorldOffset(GetActorQuat().RotateVector(Offset*GetPresentationUnitsPerMeter()));
        return;
    }
}

void AEagleShipActor::ApplyEagleDefaults()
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
    BridgePointOffset = FVector(102.000000f, 0.000000f, 23.000000f);
    ChasePointOffset = FVector(-770.000000f, 0.000000f, 80.000000f);
    FocusPointOffset = FVector(102.000000f, 0.000000f, 23.000000f);
    DriveCenterPointOffset = FVector(-150.000000f, 0.000000f, 0.000000f);
    QuantumPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    ShieldPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    SensorPointOffset = FVector(100.000000f, 0.000000f, 0.000000f);
    NavPointOffset = FVector(0.000000f, 0.000000f, 0.000000f);
    ReactorPointOffset = FVector(-40.000000f, 0.000000f, 0.000000f);
    ComputerPointAOffset = FVector(80.000000f, 20.000000f, 0.000000f);
    ComputerPointBOffset = FVector(80.000000f, -20.000000f, 0.000000f);

    WeaponMountPointDefs.Empty();
    NumWeaponMountPoints = 9;
    {
        FShipPointDef Point;
        Point.PointName = TEXT("Cannon_1");
        Point.LocalOffset = FVector(32.000000f, 0.000000f, 0.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-1_2");
        Point.LocalOffset = FVector(-60.000000f, -72.000000f, -25.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-2_3");
        Point.LocalOffset = FVector(-60.000000f, -56.000000f, -20.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-3_4");
        Point.LocalOffset = FVector(-15.000000f, -25.000000f, -16.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-4_5");
        Point.LocalOffset = FVector(48.000000f, -20.000000f, -15.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-5_6");
        Point.LocalOffset = FVector(48.000000f, 20.000000f, -15.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-6_7");
        Point.LocalOffset = FVector(-15.000000f, 25.000000f, -16.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-7_8");
        Point.LocalOffset = FVector(-60.000000f, 56.000000f, -20.000000f);
        Point.LocalRotation = FRotator(0.0f,0.000000f,0.0f);
        WeaponMountPointDefs.Add(Point);
    }
    {
        FShipPointDef Point;
        Point.PointName = TEXT("STA-8_9");
        Point.LocalOffset = FVector(-60.000000f, 72.000000f, -25.000000f);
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
void AEagleShipActor::ApplyEagleFixedPoints()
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


void AEagleShipActor::ApplyAuthoredAttachmentDefaults()
{
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    { FShipPointDef Point; Point.PointName = TEXT("Cannon");
      Point.LocalOffset = FVector(32.000000f, 0.000000f, 0.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-1");
      Point.LocalOffset = FVector(-60.000000f, -72.000000f, -25.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-2");
      Point.LocalOffset = FVector(-60.000000f, -56.000000f, -20.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-3");
      Point.LocalOffset = FVector(-15.000000f, -25.000000f, -16.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-4");
      Point.LocalOffset = FVector(48.000000f, -20.000000f, -15.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-5");
      Point.LocalOffset = FVector(48.000000f, 20.000000f, -15.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-6");
      Point.LocalOffset = FVector(-15.000000f, 25.000000f, -16.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-7");
      Point.LocalOffset = FVector(-60.000000f, 56.000000f, -20.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("STA-8");
      Point.LocalOffset = FVector(-60.000000f, 72.000000f, -25.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    SyncShipAttachmentCounts();
}
