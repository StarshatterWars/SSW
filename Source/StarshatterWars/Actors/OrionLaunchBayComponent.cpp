#include "OrionLaunchBayComponent.h"
#include "OrionRegistryLighting.h"
#include "OrionTransferShutter.h"
#include "OrionDoorIdentificationPanel.h"
#include "AwardInfoRegistry.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionBedActor.h"
#include "DirectionalPanelActor.h"
#include "OrionLiftActor.h"
#include "OrionCorridorPanel.h"
#include "ZodiacShipActor.h"

#include "Components/DecalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/RotatingMovementComponent.h"
#include "EngineUtils.h"
#include "FlightDeckShield.h"
#include "PersonnelSlidingDoor.h"
#include "Hangar.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipActor.h"
#include "Sim.h"
#include "Materials/MaterialInterface.h"
#include "TimerManager.h"

namespace
{
    constexpr double LaunchDeckHeight = -2034.1747;

    float LaunchFixtureLumens(const FOrionLaunchLight& Fixture, bool bLaunchAlert)
    {
        const FVector& Point = Fixture.Position;
        const bool bLaunchBay = Point.X >= 71550.0 && Point.X <= 93300.0 &&
            Point.Z >= LaunchDeckHeight && FMath::Abs(Point.Y) <= 10200.0;
        if (!bLaunchBay || bLaunchAlert)
            return Fixture.bAlertLight ? FMath::Max(32000.f, Fixture.Intensity) : Fixture.Intensity;

        // Keep the deck visible in standby without the emergency floods washing out the hull.
        return Fixture.bAlertLight ? FMath::Min(Fixture.Intensity * .34f, 6500.f) : Fixture.Intensity * .48f;
    }

    void AddOfficerCabinWallDetails(AOrionOfficerQuarters& Room, const FOrionQuartersPlacement& Placement)
    {
        const FName RoomType = Placement.RoomClass->GetFName();
        const bool bJunior = RoomType == TEXT("BP_OrionJuniorOfficerQuarters_C");
        if (!bJunior && RoomType != TEXT("BP_OrionSeniorOfficerQuarters_C"))
            return;

        const FVector Cabin = Placement.Transform.GetLocation();
        // These eight rooms use the Deck 11 connector cabin shell.
        if (!FMath::IsNearlyEqual(FMath::Abs(Cabin.Y), 300.0, 1.0) || !FMath::IsNearlyEqual(Cabin.Z, -234.1747, 1.0))
            return;

        static const TSoftObjectPtr<UStaticMesh> Detail(FSoftObjectPath(TEXT(
            "/Game/Models/Orion/LaunchBay/Briefing/SM_OrionBriefingWallPanel.SM_OrionBriefingWallPanel")));
        UStaticMesh* PanelMesh = Detail.LoadSynchronous();
        if (!PanelMesh)
            return;

        const double Side = FMath::Sign(Cabin.Y);
        const double CabinHalfWidth = bJunior ? 450.0 : 590.0;
        const double Depth = bJunior ? 920.0 : 1150.0;
        const auto AddPanel = [&](double X, double Y, double Yaw)
        {
            FOrionQuarterProp Panel;
            Panel.Mesh = PanelMesh;
            Panel.bCollision = false;
            if (!bJunior)
            {
                static const TSoftObjectPtr<UMaterialInterface> Wood(FSoftObjectPath(TEXT(
                    "/Game/OrionMarsOperations/Materials/MI_Amer_Cherry_Wood_Inst.MI_Amer_Cherry_Wood_Inst")));
                const int32 Inset = PanelMesh->GetMaterialIndex(TEXT("Liner"));
                if (Inset != INDEX_NONE)
                {
                    Panel.Materials.SetNum(Inset + 1);
                    Panel.Materials[Inset] = Wood.LoadSynchronous();
                }
            }
            const FVector Location = Cabin + FVector(X, Y, 118);
            const FTransform InLayout(FRotator(0, Yaw, 0), Location, FVector(.87, .43, .54));
            Panel.Transform = InLayout.GetRelativeTransform(Placement.Transform);
            Room.Furnishings.Add(MoveTemp(Panel));
        };

        // Full relief stays shallow and clear of the corridor bulkhead and door.
        for (double DepthFromDoor : {170.0, 350.0, 530.0})
        {
            AddPanel(-CabinHalfWidth + 9., Side * DepthFromDoor, -90.);
            AddPanel(CabinHalfWidth - 9., Side * DepthFromDoor, 90.);
        }
        for (double X : {-180.0, 0.0, 180.0})
            AddPanel(X, Side * (Depth - 9.), Side < 0.0 ? 0.0 : 180.0);
    }
}

bool UOrionLaunchBayComponent::LoadLayout(UStaticMeshComponent& SourceHull)
{
    if (bInstalled)
        return true;

    const auto* Layout = LoadObject<UOrionLaunchBayLayout>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/DA_OrionLaunchBay.DA_OrionLaunchBay"));
    if (!Layout || Layout->MeshGroups.IsEmpty())
        return false;

    WhiteLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens.M_RecoveryCeilingWhiteLens"));
    RedLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingRedLens.M_RecoveryCeilingRedLens"));
    IdleMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle.M_RecoveryGuidanceIdle"));
    PulseMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidancePulse.M_RecoveryGuidancePulse"));

    TArray<FOrionTerminalPlacement> TerminalPlacements = Layout->Terminals;
    const bool bHasFootage = TerminalPlacements.ContainsByPredicate([](const FOrionTerminalPlacement& Placement)
    {
        return Placement.Screen == EOrionReadyRoomScreen::Footage;
    });
    if (!bHasFootage)
    {
        // Older baked layouts have an empty video housing between Sorties and Sector OOB.
        const auto* Sorties = TerminalPlacements.FindByPredicate([](const FOrionTerminalPlacement& Placement)
        {
            return Placement.Screen == EOrionReadyRoomScreen::Sorties;
        });
        if (Sorties)
        {
            FOrionTerminalPlacement Footage = *Sorties;
            Footage.PopupSeats.Reset();
            Footage.Screen = EOrionReadyRoomScreen::Footage;
            Footage.Transform.AddToTranslation(FVector(0, 440, 0));
            TerminalPlacements.Add(Footage);
        }
    }

    // Keep the bound hull and all its authored simulation and camera anchors.
    // Only its rendered surface is supplied by the new interior/exterior layout.
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        // The recovery bays mount these on the same hull component as their moving leaves.
        if (Group.Mesh && Group.Mesh->GetFName() == TEXT("SM_OrionRecoveryShutterBulkhead"))
            continue;

        if (Group.Mesh && !FMath::IsNearlyZero(Group.LocalYawDegreesPerSecond))
        {
            for (const FTransform& Transform : Group.Transforms)
            {
                auto* Rotor = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
                Rotor->SetupAttachment(this);
                Rotor->SetMobility(EComponentMobility::Movable);
                Rotor->SetRelativeTransform(Transform);
                Rotor->SetStaticMesh(Group.Mesh);
                Rotor->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Rotor->SetCanEverAffectNavigation(false);
                Rotor->RegisterComponent();

                auto* Rotation = NewObject<URotatingMovementComponent>(GetOwner(), NAME_None, RF_Transient);
                Rotation->bAutoRegisterUpdatedComponent = false;
                Rotation->bRotationInLocalSpace = true;
                Rotation->RotationRate = FRotator(0.0, Group.LocalYawDegreesPerSecond, 0.0);
                Rotation->SetUpdatedComponent(Rotor);
                Rotation->RegisterComponent();
            }
            continue;
        }
        auto* Part = NewObject<UInstancedStaticMeshComponent>(GetOwner());
        Part->SetupAttachment(this);
        Part->SetMobility(EComponentMobility::Movable);
        // Carry the aggregate local bound with the hull instead of refitting every instance on each move.
        Part->SetUseConservativeBounds(true);
        // The trim mesh spans the ship and includes interior-facing hull faces.
        // Walkable floors, walls and guard rails have separate authored collision.
        const bool bWalkCollision = Group.bWalkCollision && Group.Mesh &&
            Group.Mesh->GetFName() != TEXT("SM_OrionHullWithoutLaunchInterior") &&
            Group.Mesh->GetFName() != TEXT("SM_OrionHullForwardWindows");
        Part->SetCollisionEnabled(bWalkCollision ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        Part->SetCollisionResponseToAllChannels(ECR_Ignore);
        Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        if (bWalkCollision && !Group.bHidden)
            Part->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
        Part->SetVisibility(!Group.bHidden);
        Part->SetCanEverAffectNavigation(false);
        Part->SetStaticMesh(Group.Mesh);
        OrionRegistry::Install(*this, *Part);
        for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
            Part->SetMaterial(Slot, Group.Materials[Slot]);
        TArray<FTransform> CollidableTransforms;
        for (const FTransform& Transform : Group.Transforms)
        {
            const FVector Center = Transform.GetLocation();
            const FVector Size = Transform.GetScale3D().GetAbs();
            const bool bFrameSize = Size.Equals(FVector(.25, 3.4, 2.25), .01);
            const bool bScreenSize = Size.Equals(FVector(.04, 3.1, 1.68), .01);
            // Previously baked layouts include placeholder panels behind the six Ops terminals.
            if (Group.Mesh && Group.Mesh->GetFName() == TEXT("Cube") && (bFrameSize || bScreenSize) &&
                TerminalPlacements.ContainsByPredicate([&Center, bFrameSize](const FOrionTerminalPlacement& Terminal)
                {
                    const FVector Anchor = Terminal.Transform.GetLocation();
                    return Center.Equals(Anchor + FVector(bFrameSize ? 55.0 : 40.0, 0, 0), 1.0);
                }))
                continue;
            const bool bMonitorFrame = bWalkCollision && Group.Mesh->GetFName() == TEXT("Cube") &&
                Transform.GetScale3D().GetAbs().Equals(FVector(.25, 3.4, 2.25), .01) &&
                TerminalPlacements.ContainsByPredicate([&Center](const FOrionTerminalPlacement& Terminal)
                {
                    const FVector Anchor = Terminal.Transform.GetLocation();
                    return FMath::IsNearlyEqual(Center.X, Anchor.X + 55.0, 1.0) &&
                        FMath::IsNearlyEqual(Center.Z, Anchor.Z, 1.0);
                });
            if (bMonitorFrame)
            {
                // Keep baked decorative frames visible without their solid pawn collision.
                auto* Frame = NewObject<UStaticMeshComponent>(GetOwner());
                Frame->SetupAttachment(this);
                Frame->SetMobility(EComponentMobility::Movable);
                Frame->SetStaticMesh(Group.Mesh);
                Frame->SetRelativeTransform(Transform);
                Frame->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Frame->SetVisibility(!Group.bHidden);
                for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
                    Frame->SetMaterial(Slot, Group.Materials[Slot]);
                Frame->RegisterComponent();
            }
            else
            {
                FTransform Fitted = Transform;
                // Older layouts carried the transverse branch walls into the recovery elevator rooms.
                // End the walls at the near face of the room while preserving the inboard joins.
                const bool bRecoveryBranchWall = bWalkCollision && Group.Mesh->GetFName() == TEXT("Cube") &&
                    (FMath::IsNearlyEqual(Center.X, -42720.0, 1.0) || FMath::IsNearlyEqual(Center.X, -37880.0, 1.0)) &&
                    FMath::IsNearlyEqual(FMath::Abs(Center.Y), 18818.7, 1.0) &&
                    FMath::IsNearlyEqual(Center.Z, -1985.0, 1.0) &&
                    Size.Equals(FVector(.4, 108.374, 46.8), .01);
                if (bRecoveryBranchWall)
                {
                    constexpr double Inboard = 13400.0;
                    constexpr double RoomSide = 25937.4 - 2540.0;
                    Fitted.SetTranslation(FVector(Center.X, FMath::Sign(Center.Y) * (Inboard + RoomSide) / 2.0, Center.Z));
                    Fitted.SetScale3D(FVector(Size.X, (RoomSide - Inboard) / 100.0, Size.Z));
                }
                CollidableTransforms.Add(Fitted);
            }
        }
        Part->AddInstances(CollidableTransforms, false, false, false);
        Part->RegisterComponent();
        if (Group.bTransferDoor)
            TransferDoors.Add(Part);
        if (Group.bAlertLens)
            AlertLenses.Add(Part);
        if (Group.ChaseRow != INDEX_NONE)
        {
            if (ChaseRows.Num() <= Group.ChaseRow)
                ChaseRows.SetNum(Group.ChaseRow + 1);
            ChaseRows[Group.ChaseRow] = Part;
        }
    }
    const auto InstallLift = [this](const FOrionLiftPlacement& Placement)
    {
        if (Placement.Travel <= 0.f)
            return;

        const FTransform LiftTransform = Placement.Transform * GetComponentTransform();
        auto* Lift = GetWorld()->SpawnActorDeferred<AOrionIslandElevator>(
            (Placement.Stops.IsEmpty() ? AOrionIslandElevator::StaticClass() : AOrionLiftActor::StaticClass()), LiftTransform, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (Lift)
        {
            if (auto* MultiDeckLift = Cast<AOrionLiftActor>(Lift))
            {
                MultiDeckLift->Stops = Placement.Stops;
                MultiDeckLift->CabinName = Placement.CabinName;
            }
            Lift->Configure(Placement);
            Lift->FinishSpawning(LiftTransform);
            Lift->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
            InstalledLifts.Add(Lift);
        }
    };
    InstallLift(Layout->PilotLift);
    for (const FOrionLiftPlacement& Placement : Layout->PersonnelLifts)
        InstallLift(Placement);
    for (const FOrionLaunchLight& Fixture : Layout->Lights)
    {
        auto* Light = NewObject<UPointLightComponent>(GetOwner());
        Light->SetupAttachment(this);
        Light->SetMobility(EComponentMobility::Movable);
        Light->SetRelativeLocation(Fixture.Position);
        Light->SetIntensityUnits(ELightUnits::Lumens);
        Light->SetIntensity(LaunchFixtureLumens(Fixture, bAlert));
        const float Radius = Fixture.bAlertLight ? FMath::Max(7200.f, Fixture.Radius) : Fixture.Radius;
        Light->SetAttenuationRadius(Radius * GetComponentScale().GetAbsMax());
        BayLights.Add(Light);
        AuthoredLightRadii.Add(Radius);
        Light->SetCastShadows(false);
        Light->RegisterComponent();
        if (Fixture.bAlertLight)
            AlertLights.Add(Light);
    }
    for (const FOrionInteriorSign& Sign : Layout->InteriorSigns)
    {
        auto* Label = NewObject<UTextRenderComponent>(GetOwner());
        Label->SetupAttachment(this);
        Label->SetRelativeTransform(Sign.Transform);
        Label->SetText(Sign.Text);
        Label->SetWorldSize(Sign.Size);
        Label->SetHorizontalAlignment(EHTA_Center);
        Label->SetVerticalAlignment(EVRTA_TextCenter);
        Label->SetTextRenderColor(FColor(144, 221, 255));
        Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Label->SetCastShadow(false);
        Label->RegisterComponent();
    }
    for (const FOrionLaunchDecal& Marking : Layout->Decals)
    {
        auto* Decal = NewObject<UDecalComponent>(GetOwner());
        Decal->SetupAttachment(this);
        Decal->SetRelativeTransform(Marking.Transform);
        Decal->DecalSize = Marking.Size;
        Decal->SetDecalMaterial(Marking.Material);
        Decal->RegisterComponent();
    }

    auto* ShieldPlane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    auto* ShieldMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryArt/M_OrionBayPassageRipple.M_OrionBayPassageRipple"));
    if (ShieldPlane && ShieldMaterial)
    {
        for (const FTransform& Opening : Layout->ShieldOpenings)
        {
            FActorSpawnParameters Spawn;
            Spawn.Owner = GetOwner();
            auto* Shield = GetWorld()->SpawnActor<AFlightDeckShield>(Spawn);
            if (!Shield)
                continue;
            Shield->AttachToComponent(this, FAttachmentTransformRules::KeepRelativeTransform);
            Shield->SetActorRelativeTransform(Opening);
            Shield->GetRootComponent()->SetAbsolute(false, false, true);
            Shield->SetActorScale3D(FVector::OneVector);
            Shield->ConfigureOpening(ShieldPlane, ShieldMaterial, FVector2D(4450.0, 1900.0));
            LaunchShields.Add(Shield);
        }
    }

    auto* DeflectorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* DeflectorMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/M_OrionBlastDeflector.M_OrionBlastDeflector"));
    if (DeflectorMesh && DeflectorMaterial)
    {
        // Bay coordinates are the authored centimeters used by the launch layout.
        for (const double TubeCenter : {6000.0, -6000.0})
        {
            auto* Hinge = NewObject<USceneComponent>(GetOwner());
            Hinge->SetupAttachment(this);
            Hinge->SetMobility(EComponentMobility::Movable);
            Hinge->SetRelativeLocation(FVector(82000.0, TubeCenter, LaunchDeckHeight + 3.0));
            Hinge->RegisterComponent();

            auto* Plate = NewObject<UStaticMeshComponent>(GetOwner());
            Plate->SetupAttachment(Hinge);
            Plate->SetMobility(EComponentMobility::Movable);
            Plate->SetStaticMesh(DeflectorMesh);
            Plate->SetMaterial(0, DeflectorMaterial);
            Plate->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Plate->SetGenerateOverlapEvents(false);
            Plate->SetCanEverAffectNavigation(false);
            Plate->SetRelativeLocation(FVector(-300.0, 0.0, -8.0));
            Plate->SetRelativeScale3D(FVector(6.0, 28.0, .16));
            Plate->RegisterComponent();
            BlastDeflectors.Add(Hinge);
            BlastDeflectorProgress.Add(0.f);
        }
    }

    ActiveLayout = Layout;
    for (const FOrionTerminalPlacement& Placement : TerminalPlacements)
    {
        const FTransform WorldTransform = Placement.Transform * GetComponentTransform();
        const bool bWayfinding = Placement.Screen == EOrionReadyRoomScreen::Wayfinding;
        UClass* TerminalClass = bWayfinding ? ADirectionalPanelActor::StaticClass() : AOrionReadyRoomTerminal::StaticClass();
        auto* Terminal = GetWorld()->SpawnActorDeferred<AOrionReadyRoomTerminal>(
            TerminalClass, WorldTransform, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Terminal)
            continue;
        Terminal->Screen = Placement.Screen;
        Terminal->bDisplayOnly = Placement.bDisplayOnly;
        Terminal->DisplayRange = Placement.DisplayRange;
        if (auto* Panel = Cast<ADirectionalPanelActor>(Terminal))
        {
            Panel->PanelId = Placement.PanelId;
            Panel->WayfindingPages = Placement.WayfindingPages;
        }
        Terminal->FinishSpawning(WorldTransform);
        Terminal->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        Terminals.Add(Terminal);

        for (const FTransform& SeatTransform : Placement.PopupSeats)
        {
            FActorSpawnParameters Params;
            Params.Owner = GetOwner();
            if (auto* Seat = GetWorld()->SpawnActor<AOrionSeatActor>(
                    AOrionSeatActor::StaticClass(), SeatTransform * GetComponentTransform(), Params))
            {
                Seat->LinkedTerminal = Terminal;
                Seat->InteractionDistance = 100.f;
                Seat->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                InstalledPoseAnchors.Add(Seat);
            }
        }
    }

    for (const FOrionCorridorSection& Section : Layout->CorridorSections)
    {
        const FTransform WorldTransform = Section.Transform * GetComponentTransform();
        auto* Corridor = GetWorld()->SpawnActorDeferred<AOrionCorridorSectionActor>(
            AOrionCorridorSectionActor::StaticClass(), WorldTransform, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Corridor)
            continue;
        Corridor->Section = Section;
        Corridor->FinishSpawning(WorldTransform);
        Corridor->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        Corridors.Add(Section.SectionId, Corridor);
    }
    RefreshCorridorAlerts();

    for (const FOrionDoorPanelPlacement& Placement : Layout->DoorPanels)
    {
        if (!Placement.PanelClass)
        {
            continue;
        }
        const FTransform WorldTransform = Placement.Transform * GetComponentTransform();
        auto* Panel = GetWorld()->SpawnActorDeferred<AOrionCorridorPanel>(Placement.PanelClass,
            WorldTransform, GetOwner(), nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Panel)
        {
            continue;
        }
        Panel->bHasDoor = !Placement.bHasDoubleDoor;
        Panel->bHasDoubleDoor = Placement.bHasDoubleDoor;
        Panel->DoorType = Placement.DoorType;
        Panel->DoorMount = Placement.DoorMount;
        Panel->DoorLabel = Placement.DoorLabel;
        Panel->StripeMaterial = Placement.StripeMaterial;
        Panel->bHasWindow = Placement.bHasWindow;
        Panel->bHasPicture = Placement.bHasPicture;
        Panel->PictureType = Placement.PictureType;
        Panel->bShowDeckIndicator = Placement.bShowDeckIndicator;
        Panel->DeckIndicatorText = Placement.DeckIndicatorText;
        Panel->FinishSpawning(WorldTransform);
        Panel->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        Panel->InstallDoor();
        InstalledDoorPanels.Add(Panel);

        const FString Label = Placement.DoorLabel.ToString();
        const FVector Location = Placement.Transform.GetLocation();
        if (Label.StartsWith(TEXT("11-")) && Label.EndsWith(TEXT(" OFFICER CABIN")) && Label.Len() >= 6)
        {
            const FString Berth = Label.Left(6);
            const double Side = FMath::Sign(Location.Y);
            const FVector DoorCenter = Placement.Transform.TransformPosition(Placement.DoorMount.GetLocation());
            // From the corridor, keep the plate to the left of the opening.
            const FTransform Mount(FRotator(0, Side > 0.0 ? 180.0 : 0.0, 0),
                FVector(DoorCenter.X + Side * 137.0, Location.Y - Side * 26.0, Location.Z + 128.0));
            FActorSpawnParameters Params;
            Params.Owner = GetOwner();
            if (auto* Plate = GetWorld()->SpawnActor<AOrionDoorIdentificationPanel>(
                AOrionDoorIdentificationPanel::StaticClass(), Mount * GetComponentTransform(), Params))
            {
                Plate->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                Plate->SetBerthIdentity(Berth.EndsWith(TEXT("01")) ? INVTEXT("SENIOR OFFICER") : INVTEXT("JUNIOR OFFICER"),
                    FText::GetEmpty(), FText::FromString(Berth));
                OfficerBerthPlates.Add(FName(*Berth), Plate);
            }
        }
    }

    if (!Layout->CrewBulkheadDoors.IsEmpty())
    {
        auto* Leaf = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/VattalusAssets/FenrisFrigate/Models/StaticVariant/Rooms/Brig/Fenris_Brig_Door150cm_01_.Fenris_Brig_Door150cm_01_"));
        if (Leaf)
            for (const FTransform& Placement : Layout->CrewBulkheadDoors)
            {
                FActorSpawnParameters Params;
                Params.Owner = GetOwner();
                const FTransform WorldTransform = Placement * GetComponentTransform();
                auto* Door = GetWorld()->SpawnActor<APersonnelSlidingDoor>(APersonnelSlidingDoor::StaticClass(), WorldTransform, Params);
                if (!Door)
                    continue;
                Door->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                Door->FitLeaf(Leaf);
                CrewDoors.Add(Door);
            }
    }

    for (const FOrionCabinetDoorPlacement& Placement : Layout->CabinetDoors)
    {
        const FTransform WorldTransform = Placement.Hinge * GetComponentTransform();
        auto* Door = GetWorld()->SpawnActorDeferred<AOrionCabinetDoorActor>(
            AOrionCabinetDoorActor::StaticClass(), WorldTransform, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Door)
            continue;
        Door->Configure(Placement);
        Door->FinishSpawning(WorldTransform);
        Door->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        InstalledCabinetDoors.Add(Door);
    }

    const auto InstallPoseAnchors = [this](UClass* AnchorClass, const TArray<FTransform>& Placements)
    {
        for (const FTransform& Placement : Placements)
        {
            FActorSpawnParameters Params;
            Params.Owner = GetOwner();
            if (auto* Anchor = GetWorld()->SpawnActor<AOrionPoseAnchorActor>(
                    AnchorClass, Placement * GetComponentTransform(), Params))
            {
                Anchor->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                InstalledPoseAnchors.Add(Anchor);
            }
        }
    };
    InstallPoseAnchors(AOrionBedActor::StaticClass(), Layout->Beds);
    InstallPoseAnchors(AOrionSeatActor::StaticClass(), Layout->Seats);

    for (const FOrionQuartersPlacement& Placement : Layout->OfficerQuarters)
    {
        if (!Placement.RoomClass)
            continue;
        const FTransform WorldRoom = Placement.Transform * GetComponentTransform();
        auto* Room = GetWorld()->SpawnActorDeferred<AOrionOfficerQuarters>(
            Placement.RoomClass, WorldRoom, GetOwner(), nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Room)
            continue;
        if (Placement.bUnfurnished)
        {
            Room->Furnishings.Reset();
            Room->InteriorDoors.Reset();
            Room->bHasMonitor = false;
        }
        else if (!Placement.Furnishings.IsEmpty())
        {
            Room->Furnishings = Placement.Furnishings;
        }
        AddOfficerCabinWallDetails(*Room, Placement);
        const FName RoomType = Placement.RoomClass->GetFName();
        const bool bJunior = RoomType == TEXT("BP_OrionJuniorOfficerQuarters_C");
        if (bJunior || RoomType == TEXT("BP_OrionSeniorOfficerQuarters_C"))
        {
            const double CabinHalfWidth = bJunior ? 450.0 : 590.0;
            const double CabinDepth = bJunior ? 920.0 : 1150.0;
            for (UPointLightComponent* Light : BayLights)
            {
                const FVector Local = WorldRoom.InverseTransformPosition(Light->GetComponentLocation());
                if (FMath::Abs(Local.X) < CabinHalfWidth && Local.Y > 20 && Local.Y < CabinDepth &&
                    Local.Z > 60 && Local.Z <= 352)
                    Room->CabinPointLights.Add(Light);
            }
        }
        Room->FinishSpawning(WorldRoom);
        Room->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        OfficerRooms.Add(Room);
    }

    if (!Terminals.IsEmpty())
        GetWorld()->GetTimerManager().SetTimer(TerminalTimer, this, &UOrionLaunchBayComponent::RefreshTerminalDisplays, 1.f, true);

    SourceHull.SetVisibility(false);
    bInstalled = true;
    InstallInspectionZodiac();
    if (!Layout->AircraftBerths.IsEmpty() && GetWorld()->GetNetMode() != NM_DedicatedServer)
    {
        RefreshAircraftBerths();
        GetWorld()->GetTimerManager().SetTimer(AircraftBerthTimer, this,
            &UOrionLaunchBayComponent::RefreshAircraftBerths, .25f, true);
    }
    if (!ChaseRows.IsEmpty())
    {
        AdvanceChase();
        GetWorld()->GetTimerManager().SetTimer(ChaseTimer, this, &UOrionLaunchBayComponent::AdvanceChase, .30f, true);
    }
    UE_LOG(LogTemp, Display, TEXT("[OrionLaunchBay] Loaded %d presentation groups and %d chase rows"),
        Layout->MeshGroups.Num(), ChaseRows.Num());
    return true;
}

void UOrionLaunchBayComponent::InstallInspectionZodiac()
{
    if (InspectionZodiac.IsValid() || GetWorld()->GetNetMode() == NM_DedicatedServer)
        return;

    // Starboard service apron beside the ready-room wall. The ramp points aft,
    // away from the launch lanes and clear of the door at frame X=71550.
    const FVector Up = GetUpVector();
    const double UnitScale = GetComponentScale().Z;
    const auto FindFloor = [&](const FVector& Local, FHitResult& Floor)
    {
        const FVector Center = GetComponentTransform().TransformPosition(Local);
        return GetWorld()->LineTraceSingleByChannel(Floor, Center + Up * (320. * UnitScale),
            Center - Up * (260. * UnitScale), ECC_Pawn) && FVector::DotProduct(Floor.ImpactNormal, Up) >= .9;
    };
    TOptional<FVector> ParkedFloor;
    for (const FVector LocalBerth : {FVector(73750., 7680., LaunchDeckHeight),
             FVector(74800., 7680., LaunchDeckHeight), FVector(72750., 7680., LaunchDeckHeight)})
    {
        FHitResult HullFloor, RampFloor;
        if (FindFloor(LocalBerth, HullFloor) && FindFloor(LocalBerth - FVector(800., 0., 0.), RampFloor) &&
            FMath::Abs(FVector::DotProduct(HullFloor.ImpactPoint - RampFloor.ImpactPoint, Up)) < 5. * UnitScale)
        {
            ParkedFloor = HullFloor.ImpactPoint;
            break;
        }
    }
    if (!ParkedFloor)
    {
        UE_LOG(LogTemp, Warning, TEXT("[OrionLaunchBay] Zodiac inspection apron has no walkable deck"));
        return;
    }

    auto* Class = LoadClass<AZodiacShipActor>(nullptr, TEXT("/Game/Models/Zodiac/BP_Zodiac.BP_Zodiac_C"));
    if (!Class)
        return;
    const FQuat Rotation = GetComponentQuat() * FRotator(0., -90., 0.).Quaternion();
    const FTransform Parked(Rotation, *ParkedFloor + Up * (125. * UnitScale), GetComponentScale() * 2.5);
    auto* Zodiac = GetWorld()->SpawnActorDeferred<AZodiacShipActor>(Class, Parked,
        GetOwner(), nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Zodiac)
        return;
    Zodiac->ConfigureInspectionBerth();
    Zodiac->FinishSpawning(Parked);
    // The Blueprint can carry its own hull rotation and scale independently
    // of the actor root. Align the actual hull frame used by the ramp probes.
    const FQuat HullRelativeRotation = Zodiac->GetActorQuat().Inverse() * Zodiac->HullMesh->GetComponentQuat();
    Zodiac->SetActorRotation(Rotation * HullRelativeRotation.Inverse(), ETeleportType::TeleportPhysics);
    const double HullScale = Zodiac->HullMesh->GetComponentScale().Z;
    if (!FMath::IsNearlyZero(HullScale))
        Zodiac->SetActorScale3D(Zodiac->GetActorScale3D() * (2.5 * UnitScale / HullScale));
    const FVector DesiredHullOrigin = *ParkedFloor + Up * (115. * UnitScale);
    Zodiac->AddActorWorldOffset(DesiredHullOrigin - Zodiac->HullMesh->GetComponentLocation(),
        false, nullptr, ETeleportType::TeleportPhysics);
    if (!Zodiac->RequestRearRamp(true))
    {
        Zodiac->Destroy();
        UE_LOG(LogTemp, Warning, TEXT("[OrionLaunchBay] Zodiac inspection ramp did not reach the apron"));
        return;
    }
    Zodiac->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
    InspectionZodiac = Zodiac;
}

void UOrionLaunchBayComponent::RefreshAircraftBerths()
{
    const auto* CarrierActor = Cast<AShipActor>(GetOwner());
    Ship* Carrier = CarrierActor ? CarrierActor->GetRuntimeShip() : nullptr;
    const Hangar* Inventory = Carrier ? Carrier->GetHangar() : nullptr;
    TMap<FName, int32, TInlineSetAllocator<16>> Squadrons;
    for (int32 Index = 0; Inventory && Index < Inventory->NumSquadrons(); ++Index)
        Squadrons.Add(FName(UTF8_TO_TCHAR(Inventory->SquadronName(Index).data())), Index);

    for (const FOrionAircraftBerth& Berth : ActiveLayout->AircraftBerths)
    {
        const int32* Index = Squadrons.Find(Berth.Squadron);
        const HangarSlot* Slot = Index ? Inventory->GetSlot(*Index, Berth.Slot) : nullptr;
        const ShipDesign* Design = Slot ? Inventory->GetDesign(Slot) : nullptr;
        const bool bOccupied = Berth.Mesh && Design && Berth.Design == FName(UTF8_TO_TCHAR(Design->name))
            && Inventory->IsParked(Slot);
        UStaticMeshComponent* Aircraft = ParkedAircraft.FindRef(Berth.BerthId);
        if (bOccupied && !Aircraft)
        {
            Aircraft = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
            Aircraft->ComponentTags.Add(Berth.BerthId);
            Aircraft->SetupAttachment(this);
            Aircraft->SetMobility(EComponentMobility::Movable);
            Aircraft->SetRelativeTransform(Berth.Transform);
            Aircraft->SetStaticMesh(Berth.Mesh);
            Aircraft->SetCollisionResponseToAllChannels(ECR_Ignore);
            Aircraft->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
            Aircraft->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
            Aircraft->SetCanEverAffectNavigation(false);
            Aircraft->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Aircraft->RegisterComponent();
            ParkedAircraft.Add(Berth.BerthId, Aircraft);
        }
        else if (!bOccupied && Aircraft)
        {
            Aircraft->DestroyComponent();
            ParkedAircraft.Remove(Berth.BerthId);
        }
    }
}

void UOrionLaunchBayComponent::RefreshTerminalDisplays()
{
    Sim* Simulation = Sim::GetSim();
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
    if (!Carrier || Carrier->GetNativePresentation() != GetOwner())
        Pilot = nullptr;
    if (Pilot)
        RefreshPlayerBerth();
    for (AOrionOfficerQuarters* Room : OfficerRooms)
        if (IsValid(Room))
            Room->RefreshDisplays(Pilot);
    for (AOrionReadyRoomTerminal* Terminal : Terminals)
        if (IsValid(Terminal))
            Terminal->UpdateLiveDisplay(Pilot);
}

void UOrionLaunchBayComponent::RefreshPlayerBerth()
{
    const auto* Game = GetWorld()->GetGameInstance();
    const auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!ActiveLayout || !Players || !Players->HasLoaded())
        return;

    const auto& Pilot = Players->GetPlayerInfo();
    if (!Pilot.Name.IsEmpty())
        SetPlayerBerth(Pilot.Rank, FText::FromString(Pilot.Name), FText::FromString(Pilot.Callsign));
}

void UOrionLaunchBayComponent::SetPlayerBerth(int32 Rank, const FText& Name, const FText& Callsign)
{
    if (!ActiveLayout)
        return;
    const int32 SeniorRank = FMath::Max(3, UAwardInfoRegistry::RankFromName(TEXT("Lt. Commander")));
    const int32 CommandRank = FMath::Max(5, UAwardInfoRegistry::RankFromName(TEXT("Captain")));
    const FName Number(Rank >= CommandRank ? TEXT("02-01") : Rank >= SeniorRank ? TEXT("11-P01") : TEXT("11-P02"));
    auto* Plate = OfficerBerthPlates.FindRef(Number).Get();
    if (!IsValid(Plate) && Rank >= CommandRank)
    {
        // Deck 2 port command stateroom 02-01. Match the exported sliding door.
        const auto* Door = ActiveLayout->CrewBulkheadDoors.FindByPredicate([](const FTransform& Candidate)
        {
            return Candidate.GetLocation().Equals(FVector(10850, -800, 16665), 10.);
        });
        if (!Door)
            return;

        FActorSpawnParameters Params;
        Params.Owner = GetOwner();
        const FTransform Mount(Door->GetLocation() + FVector(-123, 15, 23));
        Plate = GetWorld()->SpawnActor<AOrionDoorIdentificationPanel>(
            AOrionDoorIdentificationPanel::StaticClass(), Mount * GetComponentTransform(), Params);
        if (Plate)
        {
            Plate->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
            OfficerBerthPlates.Add(Number, Plate);
        }
    }
    if (!IsValid(Plate))
        return;

    if (PlayerBerthPlate != Plate && IsValid(PlayerBerthPlate))
    {
        const FText Category = PlayerBerthNumber == TEXT("02-01") ? INVTEXT("COMMAND STAFF")
            : PlayerBerthNumber == TEXT("11-P01") ? INVTEXT("SENIOR OFFICER") : INVTEXT("JUNIOR OFFICER");
        PlayerBerthPlate->SetBerthIdentity(Category, FText::GetEmpty(), FText::FromName(PlayerBerthNumber));
    }
    PlayerBerthPlate = Plate;
    PlayerBerthNumber = Number;
    Plate->SetBerthIdentity(Name, Callsign, FText::FromName(Number));
}

AOrionBedActor* UOrionLaunchBayComponent::ResolvePlayerBerthBed()
{
    RefreshPlayerBerth();
    if (!IsValid(PlayerBerthPlate))
        return nullptr;

    AOrionBedActor* Best = nullptr;
    double BestDistance = FMath::Square(1050.0);
    for (TActorIterator<AOrionBedActor> It(GetWorld()); It; ++It)
    {
        AActor* Owner = It->GetOwner();
        if (!It->PoseAnimation || !Owner || (Owner != GetOwner() && Owner->GetOwner() != GetOwner()))
            continue;
        const FVector Offset = It->GetActorLocation() - PlayerBerthPlate->GetActorLocation();
        const double Distance = Offset.SizeSquared2D();
        if (FMath::Abs(Offset.Z) < 240.0 && Distance < BestDistance)
        {
            Best = *It;
            BestDistance = Distance;
        }
    }
    return Best;
}

bool UOrionLaunchBayComponent::ResolveReadyRoomSpawn(FTransform& Spawn) const
{
    if (!ActiveLayout || Terminals.IsEmpty() || GetComponentScale().GetAbsMax() < .9)
        return false;
    Spawn = ActiveLayout->ReadyRoomSpawn * GetComponentTransform();
    return true;
}

AFlightDeckShield* UOrionLaunchBayComponent::FindLaunchShield(const FVector& LaunchStart)
{
    const FVector2D OpeningExtent = FVector2D(4450.0, 1900.0) * GetComponentScale().GetAbsMax();
    AFlightDeckShield* Closest = nullptr;
    double Best = TNumericLimits<double>::Max();
    for (AFlightDeckShield* Shield : LaunchShields)
    {
        if (ShieldExtent != OpeningExtent)
            Shield->ResizeOpening(OpeningExtent);
        const double Lateral = FMath::Abs(Shield->GetActorTransform().InverseTransformPosition(LaunchStart).X);
        if (Lateral < Best)
        {
            Closest = Shield;
            Best = Lateral;
        }
    }
    ShieldExtent = OpeningExtent;
    return Closest;
}

void UOrionLaunchBayComponent::AlignBlastDeflector(int32 DeckIndex, const FVector& LaunchPoint)
{
    if (!BlastDeflectors.IsValidIndex(DeckIndex))
        return;

    const FVector Rail = GetComponentTransform().InverseTransformPosition(LaunchPoint);
    const FVector HingePosition(Rail.X - 1200.0, Rail.Y, LaunchDeckHeight + 3.0);
    USceneComponent* Hinge = BlastDeflectors[DeckIndex];
    if (!Hinge->GetRelativeLocation().Equals(HingePosition, 0.1))
        Hinge->SetRelativeLocation(HingePosition);
}

bool UOrionLaunchBayComponent::GetLaunchPointCamera(const FVector& LaunchPoint, FVector& Eye, FVector& LookAt, double Turn) const
{
    if (!bInstalled)
        return false;

    const FTransform& Frame = GetComponentTransform();
    const FVector Rail = Frame.InverseTransformPosition(LaunchPoint);
    // Look aft down the tube so the fighter can drive into frame through the bulkhead.
    const double Inboard = Rail.Y > 0.0 ? -1.0 : 1.0;
    const double Angle = PI * Turn;
    const double AftDistance = FMath::Lerp(1400.0, 3200.0, Turn);
    const double OffsetY = Inboard * (650.0 * (1.0 - Turn) + 1700.0 * FMath::Sin(Angle));
    Eye = Frame.TransformPosition(FVector(Rail.X + AftDistance * FMath::Cos(Angle),
        Rail.Y + OffsetY, LaunchDeckHeight + 750.0));
    LookAt = Frame.TransformPosition(FVector(Rail.X + FMath::Lerp(-6200.0, 2400.0, Turn),
        Rail.Y, LaunchDeckHeight + 260.0));
    return true;
}

void UOrionLaunchBayComponent::UpdateBlastDeflectors(uint8 PoweredLanes, float DeltaSeconds)
{
    for (int32 Index = 0; Index < BlastDeflectors.Num(); ++Index)
    {
        constexpr float TravelSeconds = 2.f;
        const float Target = (PoweredLanes & (1 << Index)) ? 1.f : 0.f;
        float& Progress = BlastDeflectorProgress[Index];
        const float Next = FMath::FInterpConstantTo(Progress, Target, DeltaSeconds, 1.f / TravelSeconds);
        if (Next == Progress)
            continue;

        Progress = Next;
        const float Pitch = -60.f * FMath::SmoothStep(0.f, 1.f, Progress);
        BlastDeflectors[Index]->SetRelativeRotation(FRotator(Pitch, 0, 0));
    }
}

void UOrionLaunchBayComponent::RefreshLightScale()
{
    const double Scale = GetComponentScale().GetAbsMax();
    if (LastLightScale == Scale)
        return;

    LastLightScale = Scale;
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
        BayLights[Index]->SetAttenuationRadius(AuthoredLightRadii[Index] * Scale);
}

void UOrionLaunchBayComponent::SetTransferDoorOpening(float Opening)
{
    if (TransferDoorOpening == Opening)
        return;

    TransferDoorOpening = Opening;
    for (UInstancedStaticMeshComponent* Door : TransferDoors)
        Door->SetRelativeLocation(FVector(0.0, 0.0, OrionTransferShutter::OffsetCm(Opening)));
}

void UOrionLaunchBayComponent::SetLaunchAlert(bool bActive)
{
    if (!bInstalled || bAlert == bActive)
        return;

    bAlert = bActive;
    RefreshCorridorAlerts();
    for (UInstancedStaticMeshComponent* Lens : AlertLenses)
        Lens->SetMaterial(0, bActive ? RedLens : WhiteLens);
    int32 AlertIndex = 0;
    for (const FOrionLaunchLight& Fixture : ActiveLayout->Lights)
    {
        if (!Fixture.bAlertLight)
            continue;
        UPointLightComponent* Light = AlertLights[AlertIndex++];
        Light->SetIntensity(LaunchFixtureLumens(Fixture, bActive));
        Light->SetLightColor(bActive ? FLinearColor(1.f, .03f, .02f) : FLinearColor::White);
    }

    if (!ChaseRows.IsEmpty())
        GetWorld()->GetTimerManager().SetTimer(ChaseTimer, this, &UOrionLaunchBayComponent::AdvanceChase,
            bActive ? .15f : .30f, true);
}

void UOrionLaunchBayComponent::SetCorridorAlert(EOrionCorridorAlert Alert)
{
    CorridorAlert = Alert;
    CorridorOverrides.Reset();
    RefreshCorridorAlerts();
}

bool UOrionLaunchBayComponent::SetCorridorSectionAlert(FName SectionId, EOrionCorridorAlert Alert)
{
    if (!Corridors.Contains(SectionId))
        return false;
    CorridorOverrides.Add(SectionId, Alert);
    RefreshCorridorAlerts();
    return true;
}

void UOrionLaunchBayComponent::RefreshCorridorAlerts()
{
    for (const auto& Entry : Corridors)
    {
        if (!IsValid(Entry.Value))
            continue;

        const EOrionCorridorAlert* Override = CorridorOverrides.Find(Entry.Key);
        const EOrionCorridorAlert Selected = Override ? *Override : CorridorAlert;
        Entry.Value->SetDeckGuideAlert(bAlert ? EOrionCorridorAlert::Red : Selected);
    }
}

void UOrionLaunchBayComponent::AdvanceChase()
{
    if (ChaseRows.IsValidIndex(ActiveRow) && ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, IdleMarker);
    ActiveRow = (ActiveRow + 1) % ChaseRows.Num();
    if (ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, PulseMarker);
}

void UOrionLaunchBayComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorld()->GetTimerManager().ClearTimer(AircraftBerthTimer);
    for (const auto& Entry : ParkedAircraft)
        if (IsValid(Entry.Value))
            Entry.Value->DestroyComponent();
    ParkedAircraft.Reset();
    for (const auto& Entry : Corridors)
        if (IsValid(Entry.Value))
            Entry.Value->Destroy();
    Corridors.Reset();
    GetWorld()->GetTimerManager().ClearTimer(ChaseTimer);
    if (auto* Zodiac = InspectionZodiac.Get())
        Zodiac->Destroy();
    for (AFlightDeckShield* Shield : LaunchShields)
        if (IsValid(Shield))
            Shield->Destroy();
    GetWorld()->GetTimerManager().ClearTimer(TerminalTimer);
    for (AOrionReadyRoomTerminal* Terminal : Terminals)
        if (IsValid(Terminal))
            Terminal->Destroy();
    for (AOrionPoseAnchorActor* Anchor : InstalledPoseAnchors)
        if (IsValid(Anchor))
            Anchor->Destroy();
    for (AOrionCabinetDoorActor* Door : InstalledCabinetDoors)
        if (IsValid(Door))
            Door->Destroy();
    for (AOrionCorridorPanel* Panel : InstalledDoorPanels)
    {
        if (IsValid(Panel))
        {
            Panel->Destroy();
        }
    }
    InstalledDoorPanels.Reset();
    for (APersonnelSlidingDoor* Door : CrewDoors)
        if (IsValid(Door)) Door->Destroy();
    for (AOrionIslandElevator* Lift : InstalledLifts)
        if (IsValid(Lift)) Lift->Destroy();
    for (const auto& Entry : OfficerBerthPlates)
        if (IsValid(Entry.Value))
            Entry.Value->Destroy();
    OfficerBerthPlates.Reset();
    Super::EndPlay(Reason);
}
