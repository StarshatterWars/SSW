// Model defaults derived from Orion.def.
#include "OrionShipActor.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "OrionTowComponent.h"
#include "OrionDutyCrew.h"
#include "Animation/AnimSequence.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "Engine/StaticMeshActor.h"
#include "OrionCrewPatrolComponent.h"
#include "Components/AudioComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CarrierInteriorBuilderComponent.h"
#include "CarrierFlightDeckComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "FlightDeck.h"
#include "FlightDeckShield.h"
#include "FalconShipActor.h"
#include "FighterActor.h"
#include "FighterLandingGearComponent.h"
#include "ZodiacShipActor.h"
#include "Materials/MaterialInterface.h"
#include "OrionLaunchBayComponent.h"
#include "OrionTransferShutter.h"
#include "Ship.h"
#include "FreeFlightAssignment.h"
#include "Mission.h"
#include "PlayerCharacter.h"
#include "SSWGameInstance.h"
#include "Sim.h"
#include "Sound/SoundCue.h"
#include "UObject/ConstructorHelpers.h"
#include "WorldPresentationScale.h"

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

    // The runtime recovery-room geometry comes from OrionFighterTransferLayout.py.
    // These anchors use the recovery shell's hull-aligned centimetre coordinates.
    constexpr double RecoveryLaneCenterCm = 25937.4;
    constexpr double RecoveryDeckCm = -2034.1747139;
    constexpr double RecoveryShutterYCm = -47200.0;
    constexpr double RecoveryHoldYCm = -51800.0;
    constexpr double RecoveryElevatorYCm = -42200.0;
}


AOrionShipActor::AOrionShipActor()
{
    HangarGear.LoadInConstructor();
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
    LaunchBayPresentation = CreateDefaultSubobject<UOrionLaunchBayComponent>(TEXT("LaunchBayPresentation"));
    LaunchBayPresentation->SetupAttachment(HullMesh);
    LaunchBayPresentation->ComponentTags.AddUnique(TEXT("OrionShipFrame"));
    LaunchBayPresentation->SetRelativeRotation(FRotator(0, 90, 0));
    LaunchBayPresentation->SetRelativeScale3D(FVector(1.0 / (100.0 * OrionHullScale)));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Tractor(
        TEXT("/Game/Models/Orion/Tow/TugFrame.TugFrame"));
    TowTractorMesh = Tractor.Object;
    OriginalOrionHull = OriginalHull.Object;
    CutOrionHull = CutHull.Object;

    static ConstructorHelpers::FObjectFinder<UStaticMesh> DualHull(
        TEXT("/Game/Models/Orion/Recovery/SM_OrionHullDualRecovery.SM_OrionHullDualRecovery"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> StarboardHull(
        TEXT("/Game/Models/Orion/Recovery/SM_OrionHullStarboardRecovery.SM_OrionHullStarboardRecovery"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> PortShutter(TEXT(
        "/Game/Models/Orion/LaunchBay/TransferDoors/SM_OrionLaunchTransfer_Port.SM_OrionLaunchTransfer_Port"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> StarboardShutter(TEXT(
        "/Game/Models/Orion/LaunchBay/TransferDoors/SM_OrionLaunchTransfer_Starboard.SM_OrionLaunchTransfer_Starboard"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> ShutterFrame(TEXT(
        "/Game/Models/Orion/Recovery/SM_OrionRecoveryShutterBulkhead.SM_OrionRecoveryShutterBulkhead"));
    RecoveryCutHull = DualHull.Object;
    StarboardCutHull = StarboardHull.Object;
    static ConstructorHelpers::FObjectFinder<UStaticMesh> ShieldPlane(TEXT("/Engine/BasicShapes/Plane.Plane"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShieldMaterial(
        TEXT("/Game/ThirdPerson/OrionRecoveryArt/M_OrionBayPassageRipple.M_OrionBayPassageRipple"));
    RecoveryShieldPlane = ShieldPlane.Object;
    RecoveryShieldMaterial = ShieldMaterial.Object;
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> WhiteLens(
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens.M_RecoveryCeilingWhiteLens"));
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> RedLens(
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingRedLens.M_RecoveryCeilingRedLens"));
    RecoveryWhiteLens = WhiteLens.Object;
    RecoveryRedLens = RedLens.Object;
    const auto AddRecoveryMesh = [this](FName Name, UStaticMesh* Mesh)
    {
        UStaticMeshComponent* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        Part->SetupAttachment(HullMesh);
        Part->SetStaticMesh(Mesh);
        Part->SetMobility(EComponentMobility::Movable);
        Part->SetCollisionProfileName(TEXT("NoCollision"));
        // The review mesh is already in full-size centimeters. HullMesh uses
        // the original mesh units and receives the live presentation scale.
        Part->SetRelativeScale3D(FVector(1.0 / (100.0 * OrionHullScale)));
        Part->SetVisibility(false);
        return Part;
    };
    for (int32 BayIndex = 0; BayIndex < 2; ++BayIndex)
    {
        FOrionRecoveryBay& Bay = RecoveryBays[BayIndex];
        const FString Side = BayIndex == 0 ? TEXT("Port") : TEXT("Starboard");
        const double Sign = BayIndex == 0 ? -1.0 : 1.0;
        const auto LoadPart = [&](const TCHAR* Suffix)
        {
            const FString Asset = TEXT("SM_OrionRecovery") + Side + Suffix;
            const FString Path = TEXT("/Game/Models/Orion/Recovery/") + Asset + TEXT(".") + Asset;
            ConstructorHelpers::FObjectFinder<UStaticMesh> Finder(*Path);
            return Finder.Object.Get();
        };
        Bay.Mesh = AddRecoveryMesh(*(Side + TEXT("RecoveryBay")), LoadPart(TEXT("")));
        UStaticMesh* Shutter = BayIndex == 0 ? PortShutter.Object.Get() : StarboardShutter.Object.Get();
        Bay.TransferDoor = AddRecoveryMesh(*(Side + TEXT("TransferShutter")), Shutter);
        Bay.ShutterFrame = AddRecoveryMesh(*(Side + TEXT("RecoveryShutterFrame")), ShutterFrame.Object);
        Bay.ShutterFrame->SetRelativeLocation(FVector(Sign * RecoveryLaneCenterCm, RecoveryShutterYCm,
            RecoveryDeckCm) / (100.0 * OrionHullScale));
        Bay.ShutterFrame->SetRelativeRotation(FRotator(0, 180, 0));
        Bay.ShutterFrame->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        Bay.ShutterFrame->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
        Bay.ShutterFrame->SetGenerateOverlapEvents(false);
        Bay.ShutterFrame->SetCanEverAffectNavigation(false);
        if (Shutter)
        {
            // Fit behind the frame's 60 x 19.2 m opening. The leaf overlaps the two jambs,
            // the header and the floor so its bevel cannot leave a visible strip at closure.
            const FVector OpeningSize(6360.0, 173.21, 2100.0);
            const FVector OpeningCenter(Sign * RecoveryLaneCenterCm, RecoveryShutterYCm,
                RecoveryDeckCm - 20.0 + OpeningSize.Z / 2.0);
            const FBox Bounds = Shutter->GetBoundingBox();
            const FVector FitScale = OpeningSize / Bounds.GetSize() / (100.0 * OrionHullScale);
            Bay.ClosedDoorLocation = OpeningCenter / (100.0 * OrionHullScale) - Bounds.GetCenter() * FitScale;
            Bay.TransferDoor->SetRelativeScale3D(FitScale);
            Bay.TransferDoor->SetRelativeLocation(Bay.ClosedDoorLocation);
        }
        for (const TCHAR* Suffix : {TEXT("PersonnelDoor1"), TEXT("PersonnelDoor2")})
            Bay.PersonnelDoors.Add(AddRecoveryMesh(*(Side + Suffix), LoadPart(Suffix)));
        for (int32 Index = 0; Index < 6; ++Index)
        {
            auto* Light = CreateDefaultSubobject<UPointLightComponent>(
                *FString::Printf(TEXT("%sRecoveryLight%d"), *Side, Index));
            Light->SetupAttachment(HullMesh);
            Light->SetRelativeLocation(FVector(Sign * (Index % 2 == 0 ? 230.0 : 322.0),
                -430.0 - 76.0 * (Index / 2), 14.0));
            Light->SetMobility(EComponentMobility::Movable);
            Light->SetCastShadows(false);
            Light->SetUseInverseSquaredFalloff(false);
            Light->SetAttenuationRadius(11000.0f);
            Light->SetIntensity(3.0f);
            Light->SetVisibility(false);
            Bay.Lights.Add(Light);
        }
    }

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
    if (InteriorBuilder && InteriorBuilder->bAutoRebuild)
    {
        if (!bUseExperimentalLaunchLift && GetWorld() && GetWorld()->IsGameWorld())
            InteriorBuilder->bBuildInterior = false;
        InteriorBuilder->RebuildInterior();
    }
}

bool AOrionShipActor::IsAwaitingFighterBoarding(Ship& Fighter) const
{
    Sim* Simulation = Sim::GetSim();
    const Mission* CurrentMission = Simulation ? Simulation->GetMission() : nullptr;
    const auto* Visual = Cast<AFighterActor>(Fighter.GetNativePresentation());
    const auto* Zodiac = Cast<AZodiacShipActor>(Visual);
    const bool bCanBoard = Visual && (Visual->SupportsBoardingLadder() || (Zodiac && Zodiac->HasRearBoarding()));
    FVector Start;
    FTransform Spawn;
    return CurrentMission && !CurrentMission->IsFreeFlight() &&
        (FighterTransferMission != CurrentMission || !bPilotBoarded) &&
        bCanBoard && ResolveReadyRoomSpawn(Spawn) && ResolveFighterStart(Fighter, Start);
}

bool AOrionShipActor::IsFixedWalkSurface(const AActor* Surface) const
{
    // Generated deck meshes belong to the carrier. Baked deck meshes are attached static mesh actors.
    return Surface == this || (Cast<AStaticMeshActor>(Surface) && Surface->IsAttachedTo(this));
}

bool AOrionShipActor::TryBoardFighter(Ship& Fighter, const FVector& WalkerPosition, bool bExecute)
{
    if (!IsAwaitingFighterBoarding(Fighter))
        return false;
    const auto* Visual = CastChecked<AFighterActor>(Fighter.GetNativePresentation());
    if (auto* Zodiac = Cast<AZodiacShipActor>(Fighter.GetNativePresentation()))
    {
        const FVector SeatDelta = WalkerPosition - Zodiac->GetPilotSeatAnchor().GetLocation();
        if (!Zodiac->CanOperateRearRamp() || !Zodiac->IsRearRampOpen() ||
            SeatDelta.SizeSquared2D() > FMath::Square(190.) || FMath::Abs(SeatDelta.Z) > 200.)
            return false;
        if (!bExecute)
            return true;
        if (!Zodiac->IsSwivelFacingFlight() || !Zodiac->RequestRearRamp(false))
            return false;
        bPilotBoarded = true;
        return true;
    }
    if (!Visual->HasReadyLadder()) return false;
    const FVector BoardingPoint = Visual->GetBoardingLadderAnchor().GetLocation();
    const FVector ToBoardingPoint = WalkerPosition - BoardingPoint;
    if (ToBoardingPoint.SizeSquared2D() > FMath::Square(550.0) || FMath::Abs(ToBoardingPoint.Z) > 450.0)
        return false;
    if (!bExecute)
        return true;
    bPilotBoarded = true;
    return true;
}

bool AOrionShipActor::HoldsBoardingLaunch(Ship& Fighter) const
{
    Sim* Simulation = Sim::GetSim();
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    FVector Start;
    if (!Pilot || !ResolveFighterStart(Fighter, Start))
        return false;
    return IsAwaitingFighterBoarding(*Pilot) ||
        (bPilotBoarded && FighterTransferMission == Simulation->GetMission() && bFighterTransferInProgress);
}

void AOrionShipActor::UpdateFighterTransfer(float DeltaTime)
{
    constexpr float DoorSeconds = OrionTransferShutter::TravelSeconds;
    constexpr float TaxiSeconds = 4.75f;
    Sim* Simulation = Sim::GetSim();
    Mission* CurrentMission = Simulation ? Simulation->GetMission() : nullptr;
    if (FighterTransferMission != CurrentMission)
    {
        FighterTransferMission = CurrentMission;
        FighterTransferElapsed = 0.f;
        bPreparingLaunch = false;
        bPilotBoarded = false;
        BoardingCloseElapsed = 0.f;
    }
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    FVector Start;
    bool bStaging = CurrentMission && Pilot && ResolveFighterStart(*Pilot, Start);
    if (bStaging && CurrentMission->IsFreeFlight())
    {
        const auto* Character = PlayerCharacter::GetCurrentPlayer();
        auto* Instance = Cast<USSWGameInstance>(GetGameInstance());
        bStaging = Character && Instance && FreeFlightAssignment::IsStarted(
            Instance->GetTrainingAgent(), AgentAI::PilotKey(*Character));
    }
    const bool bAwaitingBoarding = bStaging && IsAwaitingFighterBoarding(*Pilot);
    if (bAwaitingBoarding || (bPilotBoarded && BoardingCloseElapsed < 1.65f))
    {
        if (bAwaitingBoarding)
        {
            for (int32 DeckIndex = 0; DeckIndex < 2; ++DeckIndex)
            {
                const FlightDeck* Deck = GetCarrierFlightDeck(DeckIndex);
                if (!Deck) continue;
                for (int32 Slot = 0; Slot < Deck->NumSlots(); ++Slot)
                    if (Ship* Fighter = Deck->GetShip(Slot); Fighter && ResolveFighterStart(*Fighter, Start))
                        if (auto* Visual = Cast<AFighterActor>(Fighter->GetNativePresentation()); Visual && (Visual->HasBoardingCanopy() || (Fighter == Pilot && Visual->SupportsBoardingLadder())))
                            BoardingFighters.AddUnique(Visual);
            }
        }
        else
            BoardingCloseElapsed += DeltaTime;
        for (auto& Fighter : BoardingFighters)
            if (Fighter.IsValid())
            {
                Fighter->DeployBoardingLadder(bAwaitingBoarding && Fighter->GetRuntimeShip() == Pilot);
                const float BoardingDelay = Fighter->GetRuntimeShip() == Pilot ? 0.f : .65f;
                Fighter->SetBoardingCanopy(1.f - FMath::Clamp(BoardingCloseElapsed - BoardingDelay, 0.f, 1.f));
            }
        bFighterTransferInProgress = true;
        return;
    }
    for (auto& Fighter : BoardingFighters)
        if (Fighter.IsValid()) { Fighter->DeployBoardingLadder(false); Fighter->SetBoardingCanopy(0.f); }
    BoardingFighters.Reset();
    if (bStaging)
    {
        bPreparingLaunch = true;
        FighterTransferElapsed = FMath::Min(FighterTransferElapsed + DeltaTime, 2.f * DoorSeconds + TaxiSeconds);
    }
    else if (bPreparingLaunch)
    {
        // Wingmen already staged at the rail must stay there as the pilot launches.
        FighterTransferElapsed = 2.f * DoorSeconds + TaxiSeconds;
    }

    FighterTransferProgress = FMath::Clamp((FighterTransferElapsed - DoorSeconds) / TaxiSeconds, 0.f, 1.f);
    const float Opening = FMath::Clamp(FMath::Min(FighterTransferElapsed,
        2.f * DoorSeconds + TaxiSeconds - FighterTransferElapsed) / DoorSeconds, 0.f, 1.f);
    LaunchBayPresentation->SetTransferDoorOpening(Opening, &HangarGear);
    bFighterTransferInProgress = bStaging && FighterTransferElapsed < 2.f * DoorSeconds + TaxiSeconds;
    const bool bLaunchAlert = bPreparingLaunch && Pilot && !Pilot->IsDead() && !Pilot->IsDying() &&
        Pilot->GetCarrier() == GetCarrierSimulation() && Pilot->GetFlightPhase() < EOPSMode::LAUNCH;
    if (bLaunchAlert)
        PlayLaunchBayKlaxon();
    else if (bPlayerLaunchAlert)
        LaunchBayKlaxon->Stop();
    bPlayerLaunchAlert = bLaunchAlert;
}

void AOrionShipActor::FMarshaller::Release()
{
    if (Driver.IsValid()) Driver->GetOwner()->Destroy();
    *this = FMarshaller{};
}

void AOrionShipActor::EndPlay(const EEndPlayReason::Type Reason)
{
    GetWorldTimerManager().ClearTimer(SignalTimer);
    for (auto& Pair : ActiveTugs)
        if (auto* Tug = Pair.Value.Get()) Tug->DestroyComponent();
    ActiveTugs.Reset();
    for (auto& Station : Marshals) Station.Release();
    Super::EndPlay(Reason);
}

// The deck owns the trajectory. Couple the towbarless fork to the deployed
// nose assembly once and let attachment propagation follow turns between samples.
void AOrionShipActor::RefreshDeckTugs()
{
    TSet<TWeakObjectPtr<USceneComponent>, DefaultKeyFuncs<TWeakObjectPtr<USceneComponent>>, TInlineSetAllocator<8>> Needed;
    if (TowTractorMesh && !IsHidden())
    for (int32 Lane = 0; Lane < 4; ++Lane)
    {
        auto* Deck = GetCarrierFlightDeck(Lane);
        if (!Deck) continue;
        for (int32 Slot = 0; Slot < Deck->NumSlots(); ++Slot)
        {
            auto* Fighter = Deck->GetShip(Slot);
            if (!Fighter || Fighter->IsDying() || Fighter->IsDead()) continue;
            FVector Start;
            const bool bBoardedTaxi = Deck->State(Slot) == FlightDeck::READY && bFighterTransferInProgress
                && FighterTransferElapsed > 0.f && FighterTransferProgress < 1.f
                && ResolveFighterStart(*Fighter, Start);
            if (!bBoardedTaxi && !Deck->IsLaunchTaxiing(Fighter) && !Deck->IsRecoveryTransferring(Fighter)) continue;
            auto* Visual = Cast<AFighterActor>(Fighter->GetNativePresentation());
            if (!Visual || Visual->IsHidden() || Visual->GetLandingGearDeployment() < .99f ||
                Visual->LandingGearActors.Num() != 3) continue;
            auto* Nose = Visual->LandingGearActors[0].Get();
            auto* Left = Visual->LandingGearActors[1].Get();
            auto* Right = Visual->LandingGearActors[2].Get();
            if (!Nose || !Left || !Right || !Nose->IsRegistered() || !Nose->GetChildActor()) continue;
            const TWeakObjectPtr<USceneComponent> Key(Nose);
            Needed.Add(Key);
            if (ActiveTugs.FindRef(Key).IsValid()) continue;
            const FVector Up = LaunchBayPresentation->GetUpVector();
            const FVector Axle = Nose->GetComponentLocation();
            const FVector Rear = (Left->GetComponentLocation() + Right->GetComponentLocation()) * .5;
            const FVector Ahead = FVector::VectorPlaneProject(Axle - Rear, Up).GetSafeNormal();
            if (Ahead.IsNearlyZero()) continue;
            const double Scale = LaunchBayPresentation->GetComponentScale().GetAbsMax();
            // The deployed assembly origin is the tire contact, including at exactly zero clearance.
            TArray<UStaticMeshComponent*> Gear;
            for (auto* Assembly : {Nose, Left, Right})
                if (auto* Child = Assembly->GetChildActor())
                    for (auto* Part : TInlineComponentArray<UStaticMeshComponent*>(Child))
                        if (Part->IsVisible() && Part->GetStaticMesh()) Gear.Add(Part);
            if (Gear.IsEmpty()) continue;
            auto* Tug = NewObject<UOrionTowComponent>(this, NAME_None, RF_Transient);
            Tug->SetMobility(EComponentMobility::Movable);
            Tug->SetStaticMesh(TowTractorMesh);
            Tug->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Tug->SetCanEverAffectNavigation(false);
            Tug->SetupAttachment(Nose);
            Tug->SetAbsolute(false, false, true);
            Tug->RegisterComponent();
            // The open fork spans local X 260..343 cm. Seat the wheel between the two arms.
            Tug->SetWorldTransform(FTransform(FRotationMatrix::MakeFromXZ(-Ahead, Up).ToQuat(),
                Axle + Ahead * (302. * Scale), FVector(Scale)));
            Tug->Couple(LaunchBayPresentation, Gear);
            ActiveTugs.Add(Key, Tug);
            if (Deck->IsRecoveryTransferring(Fighter))
                UE_LOG(LogTemp, Display, TEXT("[OrionRecovery] Tug on lane %d fighter=%s gear=%.2f"),
                    Lane, *Visual->GetName(), Visual->GetLandingGearDeployment());
        }
    }
    for (auto It = ActiveTugs.CreateIterator(); It; ++It)
        if (!Needed.Contains(It.Key()) || !It.Value().IsValid())
        {
            if (auto* Tug = Cast<UOrionTowComponent>(It.Value().Get())) Tug->Release();
            It.RemoveCurrent();
        }
}

void AOrionShipActor::UpdateDeckSignals()
{
    // All stern marker lenses share one material. Update only on changes.
    if (auto* Markers = SternMarkers.Get())
    {
        const bool bRed = LaunchBayPresentation->GetEffectiveCorridorAlert()==EOrionCorridorAlert::Red;
        const int32 Signal = NozzleIntensity<=0.f ? 0 : (bRed ? 2 : 1);
        if (LastSternSignal!=Signal)
        {
            Markers->SetVectorParameterValue(TEXT("GlowColor"),bRed
                ? FLinearColor(1.f,.035f,.01f) : FLinearColor(.68f,.86f,1.f));
            Markers->SetScalarParameterValue(TEXT("GlowIntensity"),Signal ? 3.f : 0.f);
            LastSternSignal=Signal;
        }
    }
    RefreshDeckTugs();
    const auto* PC = GetWorld()->GetFirstPlayerController();
    const auto* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
    const double Now = GetWorld()->GetTimeSeconds();
    for (int32 Index = 0; Index < 4; ++Index)
    {
        auto& Station = Marshals[Index];
        auto* Deck = GetCarrierFlightDeck(Index);
        const bool bLaunch = Index < 2;
        if (!Camera || IsHidden() || !Deck || (bLaunch ? !Deck->IsLaunchDeck() : !HasRecoveryBay(Index)))
        {
            Station.Release();
            continue;
        }

        USceneComponent* Frame = bLaunch ? static_cast<USceneComponent*>(LaunchBayPresentation.Get())
                                        : static_cast<USceneComponent*>(RecoveryBays[Index - 2].Mesh.Get());
        const FTransform& Transform = Frame->GetComponentTransform();
        const double Side = Index == 2 ? -1. : 1.;
        const FVector Mark = bLaunch ? Transform.InverseTransformPosition(ConvertDeckWorldToUE(Deck->StartPoint()))
                                    : FVector(Side * RecoveryLaneCenterCm, RecoveryHoldYCm, RecoveryDeckCm);
        const FVector Eye = Transform.InverseTransformPosition(Camera->GetCameraLocation());
        if (FVector::DistSquared(Eye, Mark) > FMath::Square(16500.))
        {
            Station.Release();
            continue;
        }

        FName Signal;
        if (!bLaunch && Deck->GetRecoveryQueue().size())
        {
            if (auto* Arrival = Deck->GetRecoveryQueue().at(0))
                Signal = Arrival->Final() ? TEXT("SlowDown") :
                    Arrival->Cleared() ? TEXT("StraightAhead") : TEXT("StandBy");
        }
        for (int32 Slot = 0; Slot < Deck->NumSlots(); ++Slot)
        {
            auto* Fighter = Deck->GetShip(Slot);
            if (!Fighter) continue;
            const int State = Deck->State(Slot);
            if (bLaunch)
            {
                if (State == FlightDeck::LAUNCH) { Signal = TEXT("AllClear"); break; }
                if (State == FlightDeck::LOCKED)
                {
                    Signal = IsFighterAtLaunchPoint(*Deck, *Fighter) ? TEXT("AllClear") : TEXT("StraightAhead");
                    break;
                }
                if (State == FlightDeck::QUEUED)
                    Signal = Deck->IsLaunchTaxiing(Fighter) ? TEXT("StraightAhead") : TEXT("StartEngine");
                else if (Signal.IsNone() && State == FlightDeck::READY) Signal = TEXT("StandBy");
            }
            else if (State == FlightDeck::DOCKING)
            {
                const double Y = Transform.InverseTransformPosition(ConvertDeckWorldToUE(Fighter->GetLocation())).Y;
                Signal = Y < RecoveryHoldYCm - 350. ? TEXT("SlowDown") :
                    Y > RecoveryHoldYCm + 350. ? TEXT("AllClear") : TEXT("NormalStop");
                break;
            }
        }
        if (!Signal.IsNone()) Station.ClearUntil = Now + 2.;
        if (Signal.IsNone())
        {
            if (Now >= Station.ClearUntil) Station.Release();
            continue;
        }
        if (Now < Station.RetryAt || (Station.Driver.IsValid() && Station.Signal == Signal)) continue;
        const FString Path = FString::Printf(
            TEXT("/Game/Aircraft_Marshalling_Animation/Animations/AS_MarshallAircraft_%s_Loop"), *Signal.ToString());
        auto* Clip = LoadObject<UAnimSequence>(nullptr, *Path);
        if (Clip && !Station.Driver.IsValid())
        {
            // Work outside the taxi lane, facing back along the approaching fighter's path.
            const FVector Spot = bLaunch ?
                FVector(Mark.X + 700., Mark.Y + (Mark.Y > 0. ? -1100. : 1100.), RecoveryDeckCm) :
                Mark + FVector(Side * 1200., 850., 0.);
            const FVector Approach = Mark - (bLaunch ? FVector(2200,0,0) : FVector(0,2200,0));
            const FTransform Pose(FRotator(0, (Approach - Spot).Rotation().Yaw, 0), Spot);
            Station.Driver = OrionDutyCrew::Staff(*Frame, Pose, Index % 2 ? TEXT("Isaiah") : TEXT("Omari"),
                TEXT("Aircraft_Marshalling_Animation"), OrionDeckRoles::EJob::Director);
        }
        if (!Clip || !Station.Driver.IsValid())
        {
            Station.RetryAt = Now + 20.;
            continue;
        }
        Station.Driver->PlayAnimation(Clip, true);
        Station.Signal = Signal;
    }
}

void AOrionShipActor::Tick(float DeltaTime)
{
    Super::Tick(DeltaTime);
    UpdateFighterTransfer(DeltaTime);
    bool bLaunching = bPlayerLaunchAlert;
    uint8 PoweredLanes = 0;
    for (int32 DeckIndex = 0; DeckIndex < 2; ++DeckIndex)
    {
        const FlightDeck* Deck = GetCarrierFlightDeck(DeckIndex);
        if (!Deck || !Deck->IsLaunchDeck())
            continue;

        if (UCarrierFlightDeckComponent* Component = GetFlightDeckComponent(DeckIndex))
        {
            const FVector Start = GetActorLocation() + GetPresentationUnitsPerMeter() *
                SSWWorldPresentation::ToUnrealAxes(Deck->StartPoint() - Deck->GetCarrier()->GetLocation());
            Component->SetPassageShield(LaunchBayPresentation->FindLaunchShield(Start));
        }
        const UStaticMeshComponent* LockedHull = nullptr;
        for (int32 Slot = 0; Slot < Deck->NumSlots(); ++Slot)
        {
            const bool bLaunchSlot = Deck->State(Slot) == FlightDeck::LOCKED || Deck->State(Slot) == FlightDeck::LAUNCH;
            bLaunching |= bLaunchSlot;
            if (const Ship* Fighter = Deck->GetShip(Slot);
                Fighter && bLaunchSlot && IsFighterAtLaunchPoint(*Deck, *Fighter))
            {
                PoweredLanes |= 1 << DeckIndex;
                if (const auto* Visual = Cast<AFighterActor>(Fighter->GetNativePresentation()))
                    LockedHull = Visual->HullMesh;
            }
        }
        LaunchBayPresentation->AlignBlastDeflector(DeckIndex, ConvertDeckWorldToUE(Deck->StartPoint()), LockedHull);
    }
    LaunchBayPresentation->UpdateBlastDeflectors(PoweredLanes, DeltaTime);
    LaunchBayPresentation->RefreshLightScale();
    LaunchBayPresentation->SetLaunchAlert(bLaunching);
    for (int32 BayIndex = 0; BayIndex < 2; ++BayIndex)
    {
        FOrionRecoveryBay& Bay = RecoveryBays[BayIndex];
        const int32 DeckIndex = BayIndex + 2;
        FlightDeck* Deck = GetCarrierFlightDeck(DeckIndex);
        const bool bActive = HasRecoveryBay(DeckIndex) && Deck && Deck->IsRecoveryDeck() &&
            Deck->GetRecoveryQueue().size() > 0;
        // Open on final, before the inbound reaches the arrest point. Keep
        // the two lanes independent and hand control to the tow at docking.
        auto* Lead = bActive ? Deck->GetRecoveryQueue().at(0) : nullptr;
        Ship* Arrival = Lead ? Lead->GetShip() : nullptr;
        bool bTransferring = false;
        for (int32 I=0; Deck && I<Deck->NumSlots(); ++I)
            if (Deck->State(I)==FlightDeck::DOCKING) { bTransferring=true; break; }
        const bool bOnFinal = !bTransferring && Arrival && !Arrival->IsDead() && !Arrival->IsDying() &&
            (Lead->Cleared() || Arrival->GetFlightPhase()==EOPSMode::RECOVERY) && Lead->Distance()<=3500.;
        if (bOnFinal)
        {
            if (Bay.DoorOpening<1.f || Bay.bTransferDoorClosing)
            {
                SetRecoveryTransferDoors(DeckIndex, Bay.DoorOpening + DeltaTime / OrionTransferShutter::TravelSeconds);
                if (Bay.DoorOpening>=1.f)
                    UE_LOG(LogTemp, Display, TEXT("[OrionRecovery] Lane %d shutter clear at %.0f m"), DeckIndex, Lead->Distance());
            }
        }
        else if (!bTransferring && (Bay.bTransferDoorClosing || Bay.DoorOpening>0.f))
        {
            SetRecoveryTransferDoors(DeckIndex, Bay.DoorOpening - DeltaTime / OrionTransferShutter::TravelSeconds);
            Bay.bTransferDoorClosing = Bay.DoorOpening > 0.f;
        }
        if (Bay.Shield)
        {
            const double Units = GetPresentationUnitsPerMeter() * OrionHullScale;
            const FVector2D Opening(72.5 * Units, 21.73 * Units);
            if (Bay.ShieldOpening != Opening)
            {
                if (UCarrierFlightDeckComponent* Component = GetFlightDeckComponent(DeckIndex))
                {
                    Bay.ShieldOpening = Opening;
                    Bay.Shield->ConfigureOpening(RecoveryShieldPlane, RecoveryShieldMaterial, Opening);
                    Component->SetPassageShield(Bay.Shield);
                }
            }
        }
        if (Bay.bActive == bActive)
            continue;
        Bay.bActive = bActive;
        const FLinearColor Color = bActive ? FLinearColor(1.0f, 0.024f, 0.016f) : FLinearColor::White;
        for (UPointLightComponent* Light : Bay.Lights)
            Light->SetLightColor(Color, false);
        if (RecoveryWhiteLens && RecoveryRedLens)
            for (int32 Slot : Bay.LensSlots)
                Bay.Mesh->SetMaterial(Slot, bActive ? RecoveryRedLens.Get() : RecoveryWhiteLens.Get());
        UE_LOG(LogTemp, Display, TEXT("[OrionRecovery] Deck %d bay lights %s"),
            DeckIndex + 1, bActive ? TEXT("red") : TEXT("white"));
    }
}

void AOrionShipActor::BeginPlay()
{
    if (GetActorScale3D().Equals(FVector(4.0)))
        SetActorScale3D(FVector(OrionHullScale));
    ConfigureBulkhead();
    Super::BeginPlay();
    if (GetNetMode() != NM_DedicatedServer && !bUseExperimentalLaunchLift)
        GetWorldTimerManager().SetTimer(SignalTimer, this, &AOrionShipActor::UpdateDeckSignals, .2f, true);
    if (GetNetMode() != NM_DedicatedServer && !bUseExperimentalLaunchLift &&
        RecoveryCutHull && HullMesh->GetStaticMesh() == RecoveryCutHull)
        if (LaunchBayPresentation->LoadLayout(*HullMesh))
        {
            LoadFighterStartPoints(TEXT("Orion.json"), *LaunchBayPresentation);
            TInlineComponentArray<UInstancedStaticMeshComponent*> Parts(this);
            for (auto* Part : Parts)
            {
                if (!Part->GetStaticMesh() || Part->GetStaticMesh()->GetFName()!=TEXT("OrionHullCommandWindows")) continue;
                const int32 Slot=Part->GetMaterialIndex(TEXT("PilotLight"));
                if (Slot!=INDEX_NONE)
                {
                    SternMarkers=Part->CreateDynamicMaterialInstance(Slot);
                    break;
                }
            }
        }
    for (int32 BayIndex = 0; BayIndex < 2; ++BayIndex)
    {
        if (!HasRecoveryBay(BayIndex + 2))
            continue;
        FOrionRecoveryBay& Bay = RecoveryBays[BayIndex];
        if (RecoveryWhiteLens)
            for (int32 Slot = 0; Slot < Bay.Mesh->GetNumMaterials(); ++Slot)
                if (Bay.Mesh->GetMaterial(Slot) == RecoveryWhiteLens)
                    Bay.LensSlots.Add(Slot);
        if (RecoveryShieldPlane && RecoveryShieldMaterial)
        {
            FActorSpawnParameters Spawn;
            Spawn.Owner = this;
            Bay.Shield = GetWorld()->SpawnActor<AFlightDeckShield>(Spawn);
            if (Bay.Shield)
            {
                Bay.Shield->AttachToComponent(HullMesh, FAttachmentTransformRules::KeepRelativeTransform);
                Bay.Shield->SetActorRelativeLocation(FVector(BayIndex == 0 ? -277.0 : 277.0, -643.0, 0.0));
                Bay.Shield->GetRootComponent()->SetAbsolute(false, false, true);
            }
        }
    }
}

void AOrionShipActor::ConfigureBulkhead()
{
    UStaticMesh* CurrentHull = HullMesh->GetStaticMesh();
    const bool bUseBulkhead = CutOrionHull && PositiveBulkheadDoor->GetStaticMesh() &&
        NegativeBulkheadDoor->GetStaticMesh() &&
        (!CurrentHull || CurrentHull == OriginalOrionHull || CurrentHull == CutOrionHull ||
            CurrentHull == RecoveryCutHull || CurrentHull == StarboardCutHull);
    const auto HasGeometry = [](const FOrionRecoveryBay& Bay)
    {
        return Bay.Mesh->GetStaticMesh() && Bay.TransferDoor->GetStaticMesh();
    };
    const bool bUseDualBays = bUseBulkhead && RecoveryCutHull &&
        HasGeometry(RecoveryBays[0]) && HasGeometry(RecoveryBays[1]);
    const bool bUseStarboard = bUseDualBays ||
        (bUseBulkhead && StarboardCutHull && HasGeometry(RecoveryBays[1]));
    UStaticMesh* EditedHull = CutOrionHull;
    if (bUseDualBays)
        EditedHull = RecoveryCutHull;
    else if (bUseStarboard)
        EditedHull = StarboardCutHull;
    if (bUseBulkhead && CurrentHull != EditedHull)
        SetHullMesh(EditedHull);
    for (int32 BayIndex = 0; BayIndex < 2; ++BayIndex)
    {
        FOrionRecoveryBay& Bay = RecoveryBays[BayIndex];
        const bool bVisible = BayIndex == 0 ? bUseDualBays : bUseStarboard;
        Bay.Mesh->SetVisibility(bVisible);
        for (UPointLightComponent* Light : Bay.Lights)
            Light->SetVisibility(bVisible);
        Bay.TransferDoor->SetVisibility(bVisible);
        Bay.ShutterFrame->SetVisibility(bVisible);
        Bay.ShutterFrame->SetCollisionEnabled(bVisible && Bay.ShutterFrame->GetStaticMesh()
            ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        for (UStaticMeshComponent* Door : Bay.PersonnelDoors)
            Door->SetVisibility(bVisible);
    }

    const bool bShowLift = bUseBulkhead && (bUseExperimentalLaunchLift || !GetWorld() || !GetWorld()->IsGameWorld());
    BulkheadDoorActor->SetVisibility(bShowLift, true);
    FighterReadyingRoom->SetVisibility(bShowLift, true);
    const ECollisionEnabled::Type WalkingCollision = bShowLift ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
    TArray<USceneComponent*> DoorPieces;
    BulkheadDoorActor->GetChildrenComponents(true, DoorPieces);
    for (USceneComponent* Piece : DoorPieces)
        if (UBoxComponent* Box = Cast<UBoxComponent>(Piece))
            Box->SetCollisionEnabled(WalkingCollision);

    TArray<USceneComponent*> RoomPieces;
    FighterReadyingRoom->GetChildrenComponents(false, RoomPieces);
    for (USceneComponent* Piece : RoomPieces)
        if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Piece))
            Mesh->SetCollisionEnabled(bShowLift ? WalkingCollision : ECollisionEnabled::NoCollision);
}

bool AOrionShipActor::HasRecoveryBay(int32 DeckIndex) const
{
    return DeckIndex >= 2 && DeckIndex <= 3 && RecoveryBays[DeckIndex - 2].Mesh->IsVisible() &&
        (HullMesh->GetStaticMesh() == RecoveryCutHull ||
            (DeckIndex == 3 && HullMesh->GetStaticMesh() == StarboardCutHull));
}

FVector AOrionShipActor::GetRecoveryDoorStop(int32 DeckIndex) const
{
    const double Sign = DeckIndex == 2 ? -1.0 : 1.0;
    return GetSimulationPartTransform(*RecoveryBays[DeckIndex - 2].Mesh).TransformPosition(
        FVector(Sign * RecoveryLaneCenterCm, RecoveryHoldYCm, RecoveryDeckCm));
}

FVector AOrionShipActor::GetRecoveryElevatorStop(int32 DeckIndex) const
{
    const double Sign = DeckIndex == 2 ? -1.0 : 1.0;
    return GetSimulationPartTransform(*RecoveryBays[DeckIndex - 2].Mesh).TransformPosition(
        FVector(Sign * RecoveryLaneCenterCm, RecoveryElevatorYCm, RecoveryDeckCm));
}

void AOrionShipActor::SetRecoveryTransferDoors(int32 DeckIndex, float Fraction)
{
    if (!HasRecoveryBay(DeckIndex))
        return;

    FOrionRecoveryBay& Bay = RecoveryBays[DeckIndex - 2];
    Bay.DoorOpening = FMath::Clamp(Fraction, 0.f, 1.f);
    HangarGear.Move(DeckIndex, Bay.DoorOpening, *Bay.ShutterFrame, FVector::ZeroVector);
    Bay.bTransferDoorClosing = false;
    const double Offset = OrionTransferShutter::OffsetCm(Bay.DoorOpening) *
        Bay.TransferDoor->GetRelativeScale3D().Z;
    Bay.TransferDoor->SetRelativeLocation(Bay.ClosedDoorLocation + FVector(0, 0, Offset));
}

void AOrionShipActor::CloseRecoveryTransferDoor(int32 DeckIndex)
{
    if (HasRecoveryBay(DeckIndex))
        RecoveryBays[DeckIndex - 2].bTransferDoorClosing = true;
}

bool AOrionShipActor::GetRecoveryCamera(int32 DeckIndex, FVector& Eye, FVector& LookAt, FVector& Up) const
{
    if (!HasRecoveryBay(DeckIndex))
        return false;
    // Define the chase offset in the carrier frame. Keep the eye on the
    // taxi axis so the camera follows the fighter through the open shutter.
    const FVector Lift = GetRecoveryElevatorStop(DeckIndex);
    const FVector Aft = (GetRecoveryDoorStop(DeckIndex) - Lift).GetSafeNormal2D();
    const double Units = GetPresentationUnitsPerMeter();
    LookAt = GetActorTransform().TransformPositionNoScale(Lift * Units);
    Eye = LookAt + GetActorQuat().RotateVector((Aft * 24. + FVector::UpVector * 5.) * Units);
    Up = GetActorUpVector();
    return true;
}

bool AOrionShipActor::GetTowCamera(int32 Lane, const AShipActor* Fighter, FVector& Eye, FVector& Target) const
{
    const auto* Airframe = Cast<AFighterActor>(Fighter);
    if (!HasRecoveryBay(Lane) || !Airframe || Airframe->LandingGearActors.IsEmpty()) return false;
    const auto* Tug = Cast<UOrionTowComponent>(ActiveTugs.FindRef(
        TWeakObjectPtr<USceneComponent>(Airframe->LandingGearActors[0].Get())).Get());
    if (!Tug || !Tug->IsCoupled()) return false;

    // Two fixed mounts, one on either side of the shutter. Cut inside
    // before the tractor passes through so the closing leaf cannot mask it.
    const double Units = GetPresentationUnitsPerMeter();
    const FVector Hold = GetRecoveryDoorStop(Lane);
    const FVector Lift = GetRecoveryElevatorStop(Lane);
    const FVector Forward = (Lift - Hold).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FVector::UpVector, Forward) * (Lane == 2 ? -1. : 1.);
    const FTransform Frame = GetActorTransform();
    const FVector Local = Frame.InverseTransformPositionNoScale(Fighter->GetActorLocation()) / Units;
    const bool Inside = FVector::DotProduct(Local - Hold, Forward) > 26.;
    const FVector Mount = (Inside ? Lift + 8. * Forward : Hold + 12. * Forward)
        + Side * 24. + FVector::UpVector * 5.;
    Eye = Frame.TransformPositionNoScale(Mount * Units);
    Target = FMath::Lerp(Fighter->GetActorLocation(), Tug->GetComponentLocation(), .38);
    return true;
}

void AOrionShipActor::SetBulkheadDoorOpening(bool bPositiveX, float Fraction)
{
    UStaticMeshComponent* Door = bPositiveX ? PositiveBulkheadDoor : NegativeBulkheadDoor;
    if (const UStaticMesh* Mesh = Door->GetStaticMesh())
    {
        HangarGear.Move(bPositiveX ? 0 : 1, Fraction, *Door, Mesh->GetBoundingBox().GetCenter());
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

FVector AOrionShipActor::FitLaunchCameraToReadyingRoom(const FVector& Target, const FVector& ChaseEye,
    bool bOverheadTaxi) const
{
    const FTransform Frame = HullMesh->GetComponentTransform();
    const FVector LocalTarget = Frame.InverseTransformPosition(Target);
    const FVector LocalEye = Frame.InverseTransformPosition(ChaseEye);
    if (!bUseExperimentalLaunchLift)
    {
        // Preserve rear chase framing. The unrestricted chase eye can be
        // behind the bay bulkhead and above its ceiling on full-scale Orion.
        if (LocalTarget.Y < BulkheadWallY || LocalTarget.Y > BulkheadWallY + 180.0 ||
            FMath::Abs(LocalTarget.X) > 89.0 || LocalEye.Y >= BulkheadWallY + 2.0)
            return ChaseEye;
        return Frame.TransformPosition(FVector(
            FMath::Clamp(LocalEye.X, -70.0, 70.0),
            BulkheadWallY + 2.0,
            FMath::Clamp(LocalEye.Z, -4.0, 13.0)));
    }
    if (!FighterReadyingRoom->IsVisible())
        return ChaseEye;
    if (LocalTarget.Y < BulkheadWallY - RoomDepth || LocalTarget.Y > BulkheadWallY + 38.0 ||
        FMath::Abs(LocalTarget.X) > 89.0)
        return ChaseEye;

    // Keep the eye in the fighter's lane. The normal aft chase position can
    // sit beyond the staging room's back wall or outside the hull at lift level.
    const double Side = LocalTarget.X < 0.0 ? -1.0 : 1.0;
    const double StagingRearWallY = BulkheadWallY - LiftDepth - LiftLength * 0.5;
    const FVector RoomEye = bOverheadTaxi
        ? FVector(FMath::Clamp(LocalTarget.X - Side * 10.0, -77.0, 77.0),
            LocalTarget.Y - 12.0, FMath::Min(23.0, LocalTarget.Z + 32.0))
        : FVector(FMath::Clamp(LocalTarget.X + Side * 8.0, -74.0, 74.0),
            FMath::Max(StagingRearWallY + 3.0, LocalTarget.Y - 72.0),
            FMath::Min(23.0, LocalTarget.Z + 15.0));
    if (bOverheadTaxi)
        return Frame.TransformPosition(RoomEye);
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
    if (!bUseExperimentalLaunchLift || !FighterReadyingRoom->IsVisible())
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

bool AOrionShipActor::IsFighterAtLaunchPoint(const FlightDeck& Deck, const Ship& Fighter)
{
    const Ship* Carrier = Deck.GetCarrier();
    if (!Carrier || Fighter.GetFlightPhase() != EOPSMode::LOCKED)
        return false;

    Camera RailHeading;
    RailHeading.Clone(Carrier->GetCam());
    RailHeading.Yaw(Deck.Azimuth());
    const FVector Up = RailHeading.vup().GetSafeNormal();
    const FVector Offset = FVector::VectorPlaneProject(Fighter.GetLocation() - Deck.StartPoint(), Up);
    return Offset.SizeSquared() <= FMath::Square(0.25) &&
        FVector::DotProduct(Fighter.GetCam().vpn().GetSafeNormal(), RailHeading.vpn().GetSafeNormal()) >= 0.99995;
}

bool AOrionShipActor::GetLaunchPointCamera(const FlightDeck& Deck, FVector& Eye, FVector& LookAt, double Turn) const
{
    const FVector LaunchPoint = ConvertDeckWorldToUE(Deck.StartPoint());
    return LaunchBayPresentation->GetLaunchPointCamera(LaunchPoint, Eye, LookAt, Turn);
}

FTransform AOrionShipActor::GetSquadronBriefingRoomTransform(bool bStarboard) const
{
    // Both offsets match the corresponding instances in OrionReadyRoomReview.
    return FTransform(FVector(69900.0, bStarboard ? -9550.0 : 9550.0, -2033.0))
        * LaunchBayPresentation->GetComponentTransform();
}

bool AOrionShipActor::ResolveReadyRoomSpawn(FTransform& Spawn) const
{
    return LaunchBayPresentation->ResolveReadyRoomSpawn(Spawn);
}

AOrionBedActor* AOrionShipActor::ResolvePlayerBerthBed() const
{
    return LaunchBayPresentation->ResolvePlayerBerthBed();
}

void AOrionShipActor::SpawnReadyingCrew(UClass& CharacterClass, TArray<TWeakObjectPtr<APawn>>& Crew) const
{
    for (const double Side : {-1.0, 1.0})
    {
        if (APawn* StairPatrol = UOrionCrewPatrolComponent::Spawn(*LaunchBayPresentation, CharacterClass, Side, EOrionCrewRoute::EndStairs))
            Crew.Add(StairPatrol);
        if (APawn* DeckPatrol = UOrionCrewPatrolComponent::Spawn(*LaunchBayPresentation, CharacterClass, Side, EOrionCrewRoute::Deck12))
            Crew.Add(DeckPatrol);
        if (APawn* CorridorPatrol = UOrionCrewPatrolComponent::Spawn(*LaunchBayPresentation, CharacterClass, Side, EOrionCrewRoute::Deck11))
            Crew.Add(CorridorPatrol);
    }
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
    ReadyingRearDeck = AddPiece(TEXT("ReadyingRearDeck"), FVector(0, (RearEdge + RoomDepth) * 0.5, ElevatorPlatformCenterZ),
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
