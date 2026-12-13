#include "DragonShipActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
    constexpr int32 AngledRecoveryDeck = 2;
    constexpr double DragonHullScale = 3.0;
    // Flight facility Deck 3, expressed in the carrier's forward/right/up metres.
    constexpr double ApproachHeading = 53.0;
    constexpr double DeckFloor = -34.0;
    constexpr double HoldAlongDeck = 12.0;
    constexpr double ShutterAlongDeck = 92.0;
    constexpr double ElevatorAlongDeck = 174.0;
}

ADragonShipActor::ADragonShipActor()
{
    SetActorScale3D(FVector(DragonHullScale));
    BuildRecoveryBay();

    ApplyAuthoredAttachmentDefaults();
    InitializeNativeAuthoredAttachments(TEXT("Dragon"));
}

void ADragonShipActor::BuildRecoveryBay()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Frame(TEXT(
        "/Game/Models/Orion/Recovery/SM_OrionRecoveryShutterBulkhead.SM_OrionRecoveryShutterBulkhead"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Shutter(TEXT(
        "/Game/Models/Orion/LaunchBay/TransferDoors/SM_OrionLaunchTransfer_Starboard.SM_OrionLaunchTransfer_Starboard"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> BlackArmor(TEXT(
        "/Game/Models/Dragon/Recovery/M_ManticoreBulkheadBlack.M_ManticoreBulkheadBlack"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> RedArmor(TEXT(
        "/Game/Models/Dragon/Recovery/M_ManticoreBulkheadRed.M_ManticoreBulkheadRed"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> OrangeTrim(TEXT(
        "/Game/Models/Dragon/Recovery/M_ManticoreBulkheadOrange.M_ManticoreBulkheadOrange"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> WhiteLens(TEXT(
        "/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens.M_RecoveryCeilingWhiteLens"));

    RecoveryBayRoot = CreateDefaultSubobject<USceneComponent>(TEXT("AngledRecoveryDeck"));
    RecoveryBayRoot->SetupAttachment(GetRootComponent());
    RecoveryBayRoot->SetRelativeLocation(FVector(-600.0, -800.0, DeckFloor) / DragonHullScale);
    RecoveryBayRoot->SetRelativeRotation(FRotator(0.0, ApproachHeading, 0.0));
    RecoveryBayRoot->SetRelativeScale3D(FVector(1.0 / DragonHullScale));

    const auto AddPart = [this](FName Name, UStaticMesh* Mesh)
    {
        auto* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Part->SetupAttachment(RecoveryBayRoot);
        Part->SetStaticMesh(Mesh);
        Part->SetCollisionProfileName(TEXT("NoCollision"));
        Part->SetGenerateOverlapEvents(false);
        Part->SetCanEverAffectNavigation(false);
        return Part;
    };
    const auto AddPanel = [&](FName Name, const FVector& Center, const FVector& Size,
                              UMaterialInterface* Material, bool bWalkable)
    {
        auto* Part = AddPart(Name, Cube.Object.Get());
        Part->SetRelativeLocation(Center);
        Part->SetRelativeScale3D(Size / 100.0);
        Part->SetMaterial(0, Material);
        if (bWalkable)
        {
            Part->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Part->SetCollisionResponseToAllChannels(ECR_Ignore);
            Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        }
        return Part;
    };

    AddPanel(TEXT("RecoveryDeckPlate"), FVector(-30.0, 0.0, -2.0),
        FVector(252.0, 188.0, 4.0), BlackArmor.Object.Get(), true);
    auto* Sill = AddPanel(TEXT("RecoveryDeckEntry"), FVector(-182.0, 0.0, -10.5),
        FVector(55.0, 188.0, 4.0), BlackArmor.Object.Get(), true);
    Sill->SetRelativeRotation(FRotator(18.1, 0.0, 0.0));
    AddPanel(TEXT("FlightElevator"), FVector(ElevatorAlongDeck, 0.0, -1.5),
        FVector(122.0, 138.0, 3.0), BlackArmor.Object.Get(), true);
    AddPanel(TEXT("ElevatorThreshold"), FVector(105.0, 0.0, -2.0),
        FVector(16.0, 188.0, 4.0), OrangeTrim.Object.Get(), true);
    AddPanel(TEXT("RecoveryDeckBackWall"), FVector(243.0, 0.0, 47.0),
        FVector(11.0, 188.0, 94.0), RedArmor.Object.Get(), true);
    AddPanel(TEXT("RecoveryDeckCeiling"), FVector(41.0, 0.0, 96.0),
        FVector(402.0, 188.0, 4.0), RedArmor.Object.Get(), true);

    for (int32 Side : {-1, 1})
    {
        const FString Label = Side < 0 ? TEXT("Port") : TEXT("Starboard");
        AddPanel(*(Label + TEXT("RecoveryBulkhead")), FVector(41.0, Side * 94.0, 47.0),
            FVector(402.0, 6.0, 94.0), RedArmor.Object.Get(), true);
        AddPanel(*(Label + TEXT("ElevatorDeckRing")), FVector(ElevatorAlongDeck, Side * 81.5, -2.0),
            FVector(122.0, 24.0, 4.0), OrangeTrim.Object.Get(), true);
        AddPanel(*(Label + TEXT("RecoveryRunwayLight")), FVector(-43.0, Side * 50.0, 0.1),
            FVector(210.0, 0.8, 0.2), WhiteLens.Object.Get(), false);
        AddPanel(*(Label + TEXT("ElevatorLight")), FVector(ElevatorAlongDeck, Side * 66.0, 0.1),
            FVector(116.0, 0.8, 0.2), WhiteLens.Object.Get(), false);
        AddPanel(*(Label + TEXT("RecoveryCeilingLight")), FVector(45.0, Side * 51.0, 93.0),
            FVector(310.0, 2.0, 2.0), WhiteLens.Object.Get(), false);
    }

    for (int32 Rib = 0; Rib < 4; ++Rib)
    {
        AddPanel(*FString::Printf(TEXT("RecoveryCeilingRib%d"), Rib),
            FVector(-90.0 + 87.0 * Rib, 0.0, 89.0), FVector(5.0, 182.0, 8.0),
            OrangeTrim.Object.Get(), false);
    }

    const FRotator AcrossDeck(0.0, 90.0, 0.0);
    auto* ShutterFrame = AddPart(TEXT("RecoveryShutterFrame"), Frame.Object.Get());
    ShutterFrame->SetRelativeLocation(FVector(ShutterAlongDeck, 0.0, 0.0));
    ShutterFrame->SetRelativeRotation(AcrossDeck);
    // The Orion frame has a 60 by 19.2 metre aperture in its source units.
    ShutterFrame->SetRelativeScale3D(FVector(0.02, 0.016, 0.032));
    ShutterFrame->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    ShutterFrame->SetCollisionResponseToAllChannels(ECR_Ignore);
    ShutterFrame->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
    ShutterFrame->SetMaterialByName(TEXT("FrameArmor"), RedArmor.Object.Get());
    ShutterFrame->SetMaterialByName(TEXT("FrameRecess"), BlackArmor.Object.Get());
    ShutterFrame->SetMaterialByName(TEXT("FrameTitanium"), OrangeTrim.Object.Get());

    RecoveryShutter = AddPart(TEXT("RecoveryShutter"), Shutter.Object.Get());
    RecoveryShutter->SetRelativeRotation(AcrossDeck);
    RecoveryShutter->SetMaterialByName(TEXT("Armor"), BlackArmor.Object.Get());
    RecoveryShutter->SetMaterialByName(TEXT("Recess"), RedArmor.Object.Get());
    RecoveryShutter->SetMaterialByName(TEXT("Titanium"), OrangeTrim.Object.Get());
    if (const UStaticMesh* Mesh = RecoveryShutter->GetStaticMesh())
    {
        const FBox Bounds = Mesh->GetBoundingBox();
        const FVector ClosedLeafSize(126.0, 3.0, 66.0);
        const FVector Fit = ClosedLeafSize / Bounds.GetSize();
        ClosedShutterPosition = FVector(ShutterAlongDeck, 0.0, 32.0) -
            AcrossDeck.RotateVector(Bounds.GetCenter() * Fit);
        ShutterTravel = 66.0;
        RecoveryShutter->SetRelativeScale3D(Fit);
        RecoveryShutter->SetRelativeLocation(ClosedShutterPosition);
    }

    // Keep the existing Dragon launch apertures. The cladding is mounted above
    // the flight envelope, just inside the two launch deck mouths.
    for (int32 Side : {-1, 1})
    {
        const FString Label = Side < 0 ? TEXT("Port") : TEXT("Starboard");
        auto* Header = CreateDefaultSubobject<UStaticMeshComponent>(*(Label + TEXT("LaunchBulkheadHeader")));
        Header->SetupAttachment(GetRootComponent());
        Header->SetStaticMesh(Cube.Object.Get());
        Header->SetRelativeLocation(FVector(4030.0, Side * 180.0, 108.0) / DragonHullScale);
        Header->SetRelativeScale3D(FVector(22.0, 173.0, 12.0) / (100.0 * DragonHullScale));
        Header->SetMaterial(0, RedArmor.Object.Get());
        Header->SetCollisionProfileName(TEXT("NoCollision"));

        auto* SafetyBand = CreateDefaultSubobject<UStaticMeshComponent>(*(Label + TEXT("LaunchBulkheadSafetyBand")));
        SafetyBand->SetupAttachment(Header);
        SafetyBand->SetStaticMesh(Cube.Object.Get());
        SafetyBand->SetRelativeLocation(FVector(50.1, 0.0, -20.0));
        SafetyBand->SetRelativeScale3D(FVector(.02, .85, .16));
        SafetyBand->SetMaterial(0, OrangeTrim.Object.Get());
        SafetyBand->SetCollisionProfileName(TEXT("NoCollision"));
    }

    for (int32 Index = 0; Index < 2; ++Index)
    {
        auto* Light = CreateDefaultSubobject<UPointLightComponent>(*FString::Printf(TEXT("RecoveryLight%d"), Index));
        Light->SetupAttachment(RecoveryBayRoot);
        Light->SetRelativeLocation(FVector(Index == 0 ? 17.0 : ElevatorAlongDeck, 0.0, 79.0));
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetCastShadows(false);
        Light->SetUseInverseSquaredFalloff(false);
        Light->SetAttenuationRadius(145.0);
        Light->SetIntensity(7.0f);
        Light->SetVisibility(false);
        RecoveryLights.Add(Light);
    }
}

bool ADragonShipActor::HasRecoveryBay(int32 DeckIndex) const
{
    return DeckIndex == AngledRecoveryDeck && RecoveryShutter && ShutterTravel > 0.0;
}

FVector ADragonShipActor::GetRecoveryDoorStop(int32 DeckIndex) const
{
    return GetSimulationPartTransform(*RecoveryBayRoot).TransformPosition(FVector(HoldAlongDeck, 0.0, 0.0));
}

FVector ADragonShipActor::GetRecoveryElevatorStop(int32 DeckIndex) const
{
    return GetSimulationPartTransform(*RecoveryBayRoot).TransformPosition(FVector(ElevatorAlongDeck, 0.0, 0.0));
}

void ADragonShipActor::SetRecoveryTransferDoors(int32 DeckIndex, float Fraction)
{
    if (!HasRecoveryBay(DeckIndex))
        return;

    const FVector Location = ClosedShutterPosition + FVector(0.0, 0.0,
        -ShutterTravel * FMath::SmoothStep(0.0, 1.0, static_cast<double>(Fraction)));
    if (!RecoveryShutter->GetRelativeLocation().Equals(Location, 0.001))
        RecoveryShutter->SetRelativeLocation(Location);
    for (UPointLightComponent* Light : RecoveryLights)
        if (!Light->IsVisible())
        {
            Light->SetAttenuationRadius(145.0 * GetPresentationUnitsPerMeter());
            Light->SetVisibility(true);
        }
}

void ADragonShipActor::CloseRecoveryTransferDoor(int32 DeckIndex)
{
    if (!HasRecoveryBay(DeckIndex))
        return;

    RecoveryShutter->SetRelativeLocation(ClosedShutterPosition);
    for (UPointLightComponent* Light : RecoveryLights)
        Light->SetVisibility(false);
}

void ADragonShipActor::ApplyAuthoredAttachmentDefaults()
{
    WeaponMountPointDefs.Reset();
    TurretBasePointDefs.Reset();
    { FShipPointDef Point; Point.PointName = TEXT("Laser 1");
      Point.LocalOffset = FVector(330.000000f, -30.000000f, -15.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("Laser 2");
      Point.LocalOffset = FVector(330.000000f, 30.000000f, -15.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-1");
      Point.LocalOffset = FVector(1150.000000f, 200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-2");
      Point.LocalOffset = FVector(1150.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-3");
      Point.LocalOffset = FVector(200.000000f, 200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 90.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-4");
      Point.LocalOffset = FVector(200.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, -90.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-5");
      Point.LocalOffset = FVector(-1250.000000f, 90.000000f, 155.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-6");
      Point.LocalOffset = FVector(-1250.000000f, -90.000000f, 155.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-7");
      Point.LocalOffset = FVector(1150.000000f, 200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-8");
      Point.LocalOffset = FVector(1150.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-9");
      Point.LocalOffset = FVector(200.000000f, 200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 90.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-10");
      Point.LocalOffset = FVector(200.000000f, -200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, -90.000000f, 0.0f);
      WeaponMountPointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-1_Base");
      Point.LocalOffset = FVector(1150.000000f, 200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-2_Base");
      Point.LocalOffset = FVector(1150.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-3_Base");
      Point.LocalOffset = FVector(200.000000f, 200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 90.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-4_Base");
      Point.LocalOffset = FVector(200.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, -90.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-5_Base");
      Point.LocalOffset = FVector(-1250.000000f, 90.000000f, 155.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-6_Base");
      Point.LocalOffset = FVector(-1250.000000f, -90.000000f, 155.000000f);
      Point.LocalRotation = FRotator(0.000000f, 180.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-7_Base");
      Point.LocalOffset = FVector(1150.000000f, 200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-8_Base");
      Point.LocalOffset = FVector(1150.000000f, -200.000000f, 118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 0.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-9_Base");
      Point.LocalOffset = FVector(200.000000f, 200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, 90.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    { FShipPointDef Point; Point.PointName = TEXT("PDB-10_Base");
      Point.LocalOffset = FVector(200.000000f, -200.000000f, -118.000000f);
      Point.LocalRotation = FRotator(0.000000f, -90.000000f, 0.0f);
      TurretBasePointDefs.Add(Point); }
    SyncShipAttachmentCounts();
}
