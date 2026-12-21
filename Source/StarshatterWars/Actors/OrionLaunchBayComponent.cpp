#include "OrionLaunchBayComponent.h"
#include "Engine/TextureCube.h"
#include "OrionDuty.h"
#include "OrionDutyCrew.h"
#include "NpcPilotCharacter.h"
#include "OrionRegistryLighting.h"
#include "AudioRouting.h"
#include "OrionTransferShutter.h"
#include "../Util/SSWColorGrade.h"
#include "OrionMovingWalkway.h"
#include "OrionHatchActor.h"
#include "OrionDoorIdentificationPanel.h"
#include "AwardInfoRegistry.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionBedActor.h"
#include "DirectionalPanelActor.h"
#include "OrionLiftActor.h"
#include "OrionCorridorPanel.h"
#include "ZodiacShipActor.h"
#include "FighterActor.h"
#include "FighterLandingGearComponent.h"
#include "ShipActor.h"

#include "Components/BoxComponent.h"
#include "Components/DecalComponent.h"
#include "Components/LocalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Algo/BinarySearch.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "ConvexVolume.h"
#include "SceneView.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/RotatingMovementComponent.h"
#include "EngineUtils.h"
#include "FlightDeckShield.h"
#include "Hangar.h"
#include "PersonnelSlidingDoor.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipActor.h"
#include "Sim.h"
#include "Materials/MaterialInterface.h"
#include "TimerManager.h"
#include "Engine/GameInstance.h"
#include "TimerSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundBase.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

namespace
{
    // Windows can move the render thread between unlike cores. Respect any
    // existing process restrictions, never change other processes, and only
    // restore our mask if nobody replaced it during the walk.
    void SetRecreationCorePreference(bool bEnter)
    {
#if PLATFORM_WINDOWS
        static TAutoConsoleVariable<int32> PreferFast(TEXT("ssw.Orion.RecPerformanceCores"), 1,
            TEXT("Use performance cores for dense Orion interiors on hybrid Windows CPUs."));
        static DWORD_PTR Applied = 0, Previous = 0;
        HANDLE Process = ::GetCurrentProcess();
        DWORD_PTR Allowed = 0, SystemMask = 0;
        if (!::GetProcessAffinityMask(Process, &Allowed, &SystemMask)) return;
        if (!bEnter)
        {
            if (Applied && Applied == Allowed && !::SetProcessAffinityMask(Process, Previous))
                UE_LOG(LogTemp, Warning, TEXT("Orion could not restore the game CPU mask"));
            Applied = 0;
            return;
        }
        if (GIsEditor || Allowed != SystemMask || !PreferFast.GetValueOnGameThread() ||
            ::GetActiveProcessorGroupCount() != 1) return;
        ULONG Count = 0;
        if (!::GetProcessDefaultCpuSets(Process, nullptr, 0, &Count) || Count) return;
        ULONG Bytes = 0;
        ::GetSystemCpuSetInformation(nullptr, 0, &Bytes, Process, 0);
        if (!Bytes || Bytes > 65536) return;
        TArray<uint8> Data;
        Data.SetNumUninitialized(Bytes);
        if (!::GetSystemCpuSetInformation(reinterpret_cast<PSYSTEM_CPU_SET_INFORMATION>(Data.GetData()),
            Bytes, &Bytes, Process, 0)) return;
        int32 Best = -1;
        DWORD_PTR Selected = 0;
        TSet<int32> Physical;
        for (ULONG Pos = 0; Pos < Bytes; )
        {
            if (Bytes - Pos < sizeof(SYSTEM_CPU_SET_INFORMATION)) return;
            const auto* Info = reinterpret_cast<const SYSTEM_CPU_SET_INFORMATION*>(Data.GetData() + Pos);
            if (Info->Size < sizeof(*Info) || Info->Size > Bytes - Pos) return;
            Pos += Info->Size;
            if (Info->Type != CpuSetInformation) continue;
            const auto& Cpu = Info->CpuSet;
            if (Cpu.Group || Cpu.Allocated || Cpu.LogicalProcessorIndex >= sizeof(DWORD_PTR)*8) return;
            if (Cpu.EfficiencyClass > Best)
            {
                Best = Cpu.EfficiencyClass;
                Selected = 0;
                Physical.Reset();
            }
            if (Cpu.EfficiencyClass == Best)
            {
                Physical.Add(Cpu.CoreIndex);
                Selected |= DWORD_PTR(1) << Cpu.LogicalProcessorIndex;
            }
        }
        if (Physical.Num() >= 6 && Selected != Allowed && (Selected & Allowed) == Selected &&
            ::SetProcessAffinityMask(Process, Selected))
        {
            Previous = Allowed;
            Applied = Selected;
            UE_LOG(LogTemp, Display, TEXT("Orion interior using %d performance cores"), Physical.Num());
        }
#endif
    }

    constexpr double LaunchDeckHeight = -2034.1747;
    TAutoConsoleVariable<int32> StreamFixtures(TEXT("ssw.Orion.StreamFixtures"), 1,
        TEXT("Create carrier layout lights as local cameras enter the areas they illuminate."));

    // Deck 11 in ship-local cm. The forward end narrows before the EVA perimeter.
    constexpr bool IsEnclosedAftShop(double X, double Y, double Z)
    {
        const double Across = Y < 0. ? -Y : Y;
        return X > -81500. && X < -58700. && Across > 2650. &&
            Across < (X < -64400. ? 14000. : 10600.) && Z > -231. && Z < 110.;
    }

    static_assert(IsEnclosedAftShop(-78800, -6700, -80) && IsEnclosedAftShop(-65500, 6700, -80));
    static_assert(!IsEnclosedAftShop(-70400, 14400, -80) && !IsEnclosedAftShop(-63000, 12000, -80));
    static_assert(!IsEnclosedAftShop(-70400, 6700, 280) && !IsEnclosedAftShop(-70400, 6700, -440));

    // Share the Deck 11 corridor lighting only inside the watch and shop footprints.
    constexpr bool IsWatchOrShop(double X, double Y, double Z)
    {
        const double Across = Y < 0. ? -Y : Y;
        if (X > -71900. && X < -68300. && Across > 800. && Across < 2900. && Z > 19700. && Z < 20428.)
            return true;
        if (Across <= 12200. || Across >= 13200. || Z <= LaunchDeckHeight || Z >= LaunchDeckHeight + 334.)
            return false;
        return (X > 56400. && X < 58600.) || (X > 59600. && X < 61800.) || (X > 62900. && X < 65100.);
    }
    static_assert(IsWatchOrShop(-70900, -2200, 19860) && IsWatchOrShop(57500, 12700, -1874));
    static_assert(!IsWatchOrShop(57500, 11000, -1874) && !IsWatchOrShop(59000, -12700, -1874));

    bool IsLaunchBayFixture(const FOrionLaunchLight& Fixture)
    {
        const FVector& Point = Fixture.Position;
        return Point.X >= 71550.0 && Point.X <= 93300.0 &&
            Point.Z >= LaunchDeckHeight && FMath::Abs(Point.Y) <= 10200.0;
    }

    // Deck 4 Operations spans frames -466 m to -214 m (OrionForwardDeckLayout). Include a doorway margin around
    // its perimeter and test the influence sphere, not just the lamp origin.
    const FBox OperationsLightBounds(FVector(-46950., -2700., 10800.), FVector(-21050., 2700., 11500.));
    bool IsCoreAisle(const FVector& P)
    {
        return P.X >= -58500. && P.X <= -53200. && FMath::Abs(P.Y) >= 1350. &&
            FMath::Abs(P.Y) <= 2650. && P.Z >= 10900. && P.Z <= 11450.;
    }
    bool IsInsideOperations(const FVector& P)
    {
        return P.X >= -46600. && P.X <= -21400. && P.Y >= -1400. && P.Y <= 1400. &&
            P.Z >= 10900. && P.Z < 11340.;
    }

    // The central passage continues through gaps between travelator modules.
    // Do not restart the terrain and Lumen at each end of a belt.
    constexpr bool IsUpperSpine(double X, double Y, double Z)
    {
        if (Y < -285. || Y > 285.) return false;
        if (X >= 23000. && X <= 62500. && Z >= 185.8 && Z <= 575.) return true;
        if (X < -80000. || X > -33000.) return false;
        for (double Floor : {7200., 5100., 3800., 2825., 1830.})
            if (Z >= Floor && Z <= Floor + 390.) return true;
        return false;
    }
    static_assert(IsUpperSpine(-72245., 0., 5290.) && !IsUpperSpine(-72245., 310., 5290.));
    static_assert(IsUpperSpine(55000., 0., 350.) && !IsUpperSpine(55000., 0., -45.));
    static_assert(!IsUpperSpine(-72245., 0., 6000.) && !IsUpperSpine(3400., 0., 5290.));

    // Match the paired and triple overhead families authored by BalanceOrionLights.
    // Keep alarm, dining, stage, theatre and flight fixtures on their own profiles.
    bool IsRoomOverhead(const FOrionLaunchLight& F)
    {
        if (F.bAlertLight || F.Radius < 650.f || F.Radius > 800.f) return false;
        if (F.Intensity == 11200.f || F.Intensity == 10500.f || F.Intensity == 13500.f) return true;
        return (F.Intensity == 5900.f || F.Intensity == 8200.f) &&
            (F.Radius == 792.f || F.Radius == 704.f);
    }

    // Deck 11 has 4200 lm every ~8 m plus 679 lm every 3 m. Reuse
    // existing emitters and distribute that flux along the wider fixture pitch.
    float SpinePitchCm(const FOrionLaunchLight& F)
    {
        const auto& P=F.Position;
        if (F.bAlertLight || F.Radius!=1000.f || FMath::Abs(P.Y)>5.) return 0.f;
        if (F.Intensity==1140.f)
            for (double Floor : {7200.,5100.,3800.,2825.,1830.})
                if (FMath::Abs(P.Z-Floor-303.)<1.) return 1400.f;
        if (FMath::Abs(P.Z-496.)<1. && F.Intensity==780.f) return 800.f;
        if (FMath::Abs(P.Z-492.)<1. && F.Intensity==1600.f) return 1800.f;
        return 0.f;
    }

    bool IsSpineMain(const FOrionLaunchLight& F)
    {
        return SpinePitchCm(F)>0.f || (!F.bAlertLight && FMath::Abs(F.Position.Y)<5. &&
            FMath::Abs(F.Position.Z+6.175)<1. && F.Intensity==4200.f);
    }

    bool IsFighterRowLamp(const FOrionLaunchLight& F)
    {
        const auto& P=F.Position;
        return !F.bAlertLight && P.X>=-60500. && P.X<=-34000. &&
            FMath::Abs(P.Y)>=13500. && FMath::Abs(P.Y)<=33500. &&
            P.Z>-5200. && P.Z<-4450. && F.Intensity==18000.f && F.Radius==1650.f;
    }

    // Centimetres in the layout frame. The D10 gallery and the eight
    // upper flights share the open hall. The lower ten flights are enclosed.
    const FBox EngineHall(FVector(-94600.,-3300.,-2400.),FVector(-82000.,3300.,2400.));
    const FBox ServiceShaft(FVector(-84620.,-1310.,-5510.),FVector(-83000.,-90.,-2400.));
    const FBox ServiceExit(FVector(-85030.,-4910.,-5510.),FVector(-84580.,-180.,-5170.));

    const FBox ServiceCrossPassage(FVector(-85100.,-5000.,-5510.),FVector(-80500.,-4500.,-5150.));

    bool IsEngineeringWorkLight(const FVector& P)
    {
        return EngineHall.IsInsideOrOn(P) || ServiceShaft.IsInsideOrOn(P) ||
               ServiceExit.IsInsideOrOn(P) || ServiceCrossPassage.IsInsideOrOn(P);
    }

    float InteriorFixtureRadius(const FOrionLaunchLight& Fixture)
    {
        if (Fixture.bAlertLight) return FMath::Max(7200.f, Fixture.Radius);
        // A landing is 3.1 m above the next. Avoid shading six floors
        // with each unshadowed point light through the steel decks.
        if (ServiceShaft.IsInsideOrOn(Fixture.Position)) return FMath::Min(560.f, Fixture.Radius);
        if (const float Pitch=SpinePitchCm(Fixture)) return FMath::Max(1000.f,Pitch*.88f);
        return IsRoomOverhead(Fixture) ? FMath::Min(1080.f, Fixture.Radius * 1.36f) : Fixture.Radius;
    }

#include "OrionBridgeFinish.inl"

    float LaunchFixtureLumens(const FOrionLaunchLight& Fixture, bool bLaunchAlert)
    {
        const auto& P = Fixture.Position;
        if (!Fixture.bAlertLight && ServiceShaft.IsInsideOrOn(P))
            return Fixture.Intensity * 1.45f;
        if (const float Pitch=SpinePitchCm(Fixture)) return 7.5f * Pitch;
        // Local overhead fill along the fighter rows and aft watch desks.
        if (IsFighterRowLamp(Fixture)) return 30000.f;
        if (!Fixture.bAlertLight && P.X >= -71900. && P.X <= -68300. &&
            FMath::Abs(P.Y) <= 3000. && P.Z >= 19950. && P.Z <= 20100.)
            return FMath::Max(2200.f, Fixture.Intensity);
        // Lift the passage strips without changing the brighter equipment
        // alcoves or any of the red standby and alert fixtures.
        if (!Fixture.bAlertLight && P.X >= 32200. && P.X <= 63500. &&
            FMath::Abs(P.Y) >= 5900. && FMath::Abs(P.Y) <= 8550. &&
            P.Z >= -455. && P.Z < -267.)
            return FMath::Max(3200.f, Fixture.Intensity);
        if (!IsLaunchBayFixture(Fixture) || bLaunchAlert)
            return Fixture.bAlertLight ? FMath::Max(32000.f, Fixture.Intensity) : Fixture.Intensity;

        // Keep the deck visible in standby without the emergency floods washing out the hull.
        return Fixture.bAlertLight ? FMath::Min(Fixture.Intensity * .20f, 3800.f) : Fixture.Intensity * .26f;
    }

    constexpr int32 DeflectorLinkPartsPerLane = 8;
    constexpr float ReadyRoomBeaconStep = 1.f / 30.f;
    constexpr double InteriorSectionSize = 6000.;
    constexpr double InteriorPreloadHeight = 850.;
    constexpr double InteriorVerticalSectionSize = 400.;

    FIntPoint InteriorCell(const FVector& Point)
    {
        return {FMath::FloorToInt32(Point.X / InteriorSectionSize), FMath::FloorToInt32(Point.Y / InteriorSectionSize)};
    }

    // The renderer owns a global capture budget. Share one tagged override
    // across local carrier views and release it on exit or world teardown.
    void SetDeckCaptureBudget(bool bActive)
    {
        static int32 Users = 0;
        static const FName Tag(TEXT("SSWOrionDeck"));
        static IConsoleVariable* Budget = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.LumenScene.SurfaceCache.CardCapturesPerFrame"));
        // Keep Lumen active in open compartments. Reduce tracing density only
        // while aboard, without increasing cost on lower scalability tiers.
        static IConsoleVariable* Reflections = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.Lumen.Reflections.Allow"));
        static IConsoleVariable* Integration = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.Lumen.ScreenProbeGather.IntegrateDownsampleFactor"));
        static IConsoleVariable* ProbeBudget = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.Lumen.ScreenProbeGather.RadianceCache.NumProbesToTraceBudget"));
        static IConsoleVariable* ProbeStep = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.Lumen.ScreenProbeGather.DownsampleFactor"));
        static IConsoleVariable* AA = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
        static IConsoleVariable* Resolution = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));
        static IConsoleVariable* Dynamic = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DynamicRes.OperationMode"));
        static IConsoleVariable* FogGrid = IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.VolumetricFog.GridPixelSize"));
        if (bActive ? ++Users != 1 : --Users != 0) return;
        const auto Apply = [bActive](IConsoleVariable* Setting, int32 Value, bool bLimitMaximum)
        {
            if (!Setting) return;
            if (!bActive)
            {
                Setting->Unset(ECVF_SetByGameOverride, Tag);
                return;
            }
            if ((Setting->GetFlags() & ECVF_SetByMask) >= ECVF_SetByGameOverride) return;
            const int32 Current = Setting->GetInt();
            if (bLimitMaximum ? Current > Value : Current < Value)
                Setting->Set(Value, ECVF_SetByGameOverride, Tag);
        };
        Apply(Budget, 32, true);
        // Retain diffuse Lumen in open rooms. Use the engine fallback for
        // specular reflections while the deck lighting budget is active.
        Apply(Reflections, 0, true);
        Apply(ProbeBudget, 64, true);
        Apply(Integration, 2, false);
        Apply(ProbeStep, 32, false);
        // Native TAA avoids running the TSR upscaler at fixed 1:1 resolution.
        // Keep TSR when scaling, and leave other user-selected AA methods alone.
        if (!bActive || (AA && AA->GetInt() == 4 && Resolution && Resolution->GetFloat() == 100.f &&
            Dynamic && Dynamic->GetInt() == 0))
            Apply(AA, 2, true);
        Apply(FogGrid, 16, false);
    }

    FIntVector DeckCell(const FVector& Point)
    {
        const FIntPoint XY = InteriorCell(Point);
        return FIntVector(XY.X, XY.Y, FMath::FloorToInt32(Point.Z / InteriorVerticalSectionSize));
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

    if (!Layout->AircraftBerths.IsEmpty() && GetNetMode()!=NM_DedicatedServer)
        LoadWeldingTools();
    const bool bEngineeringPortal = Layout->Terminals.ContainsByPredicate([](const FOrionTerminalPlacement& T)
    {
        return T.PanelId == TEXT("DIR-D10-ENG");
    });
    WhiteLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingWhiteLens.M_RecoveryCeilingWhiteLens"));
    RedLens = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryCeiling/M_RecoveryCeilingRedLens.M_RecoveryCeilingRedLens"));
    IdleMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidanceIdle.M_RecoveryGuidanceIdle"));
    PulseMarker = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryGuidance/M_RecoveryGuidancePulse.M_RecoveryGuidancePulse"));

    TArray<FOrionTerminalPlacement> TerminalPlacements = Layout->Terminals;
    if (!TerminalPlacements.ContainsByPredicate([](const FOrionTerminalPlacement& Placement)
        { return Placement.Screen == EOrionReadyRoomScreen::ShipStore; }))
    {
        // D11-F07-P-17, port service stores. Mount the terminal on the inner wall.
        FOrionTerminalPlacement& Store = TerminalPlacements.AddDefaulted_GetRef();
        Store.Screen = EOrionReadyRoomScreen::ShipStore;
        Store.Transform = FTransform(FRotator(0, 90, 0), FVector(-11916, -975, -77));
    }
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
    WalkInteriorAnchor = NewObject<USceneComponent>(GetOwner(), NAME_None, RF_Transient);
    WalkInteriorAnchor->SetupAttachment(this);
    WalkInteriorAnchor->RegisterComponent();
    InstallCommandAndSpineFinish(*WalkInteriorAnchor, Layout->MeshGroups, Layout->Lights, WalkCollisionParts);
    RoomInteriorAnchor = NewObject<USceneComponent>(GetOwner(), NAME_None, RF_Transient);
    RoomInteriorAnchor->SetupAttachment(this);
    RoomInteriorAnchor->RegisterComponent();
    // Resolve legacy room lettering once in ship space. Index by height so labels on
    // vertically stacked decks and nearby freestanding directions stay independent.
    TMultiMap<int32, FVector> DoorCenters;
    auto IndexDoor = [&DoorCenters](const FVector& Center)
    {
        DoorCenters.Add(FMath::FloorToInt(Center.Z / 100.), Center);
    };
    for (const FTransform& Door : Layout->CrewBulkheadDoors)
        IndexDoor(Door.GetLocation());
    for (int Side : {-1, 1})
        for (int X : {-70300, -69900})
            for (int Y : {1100, 2400})
                IndexDoor(FVector(X, Side * Y, 19805.));

    auto DoorKey = [](const FVector& V)
    {
        return FIntVector(FMath::RoundToInt32(V.X), FMath::RoundToInt32(V.Y), FMath::RoundToInt32(V.Z));
    };
    TMap<FIntVector, FText> HatchNames;
    TSet<const FOrionInteriorSign*> MountedSigns;
    TSet<FIntVector> OldBackings;
    for (const FOrionInteriorSign& Sign : Layout->InteriorSigns)
    {
        const FVector Origin = Sign.Transform.GetLocation();
        const FVector Forward = Sign.Transform.GetUnitAxis(EAxis::X);
        if (FMath::Abs(Forward.Z) > .01) continue;
        const int32 First = FMath::FloorToInt((Origin.Z - 205.) / 100.);
        const int32 Last = FMath::FloorToInt((Origin.Z - 115.) / 100.);
        for (int32 Bucket = First; Bucket <= Last; ++Bucket)
        {
            for (auto It = DoorCenters.CreateConstKeyIterator(Bucket); It; ++It)
            {
                const FVector Delta = Origin - It.Value();
                if (Delta.Z < 115. || Delta.Z > 205. || Delta.SizeSquared2D() > 30.*30. ||
                    FMath::Abs(Delta.Dot(Forward)) < 8.) continue;
                HatchNames.Add(DoorKey(It.Value()), Sign.Text);
                MountedSigns.Add(&Sign);
                OldBackings.Add(DoorKey(Origin));
                break;
            }
        }
    }
    auto ApplyRoomName = [&HatchNames, DoorKey](AOrionHatchActor& Hatch, const FVector& Center)
    {
        if (const auto* Name = HatchNames.Find(DoorKey(Center)))
            Hatch.SetRoomLabel(*Name);
    };
    TArray<FVector> MattressCenters;
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        if (!Group.bHidden && Group.Mesh && Group.Mesh->GetFName() == TEXT("SM_Mattress"))
            for (const FTransform& Transform : Group.Transforms)
                MattressCenters.Add(Transform.TransformPosition(Group.Mesh->GetBounds().Origin));
    }

    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        // OrionReadyBays emits ten dash transforms per plate. Replace just
        // that group. Keep other yellow guides and overhead markings intact.
        if (Group.Mesh && Group.Mesh->GetFName()==TEXT("Cube") && Group.Materials.Num() &&
            Group.Materials[0] && Group.Materials[0]->GetFName()==TEXT("M_OrionCorridorGuideYellow") &&
            Group.Transforms.Num() && Group.Transforms.Num()%10==0 &&
            Group.Transforms[0].GetScale3D().Equals(FVector(2.4,.15,.006),.001) &&
            Group.Transforms[4].GetScale3D().Equals(FVector(.15,2.4,.006),.001))
        {
            ParkingCaution=LoadObject<UMaterialInterface>(nullptr,
                TEXT("/Game/Models/Orion/LaunchBay/Markings/M_ProximaCautionBand.M_ProximaCautionBand"));
            if (ParkingCaution)
            {
                for (int32 I=0;I<Group.Transforms.Num();I+=10)
                    ParkingThresholds.Add((Group.Transforms[I].GetLocation()+Group.Transforms[I+3].GetLocation())*.5);
                continue;
            }
        }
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
        Part->SetMobility(EComponentMobility::Movable);
        // Carry the aggregate local bound with the hull instead of refitting every instance on each move.
        Part->SetUseConservativeBounds(true);
        // The trim mesh spans the ship and includes interior-facing hull faces.
        // Walkable floors, walls and guard rails have separate authored collision.
        const bool bWalkCollision = Group.bWalkCollision && Group.Mesh &&
            Group.Mesh->GetFName() != TEXT("SM_OrionHullWithoutLaunchInterior") &&
            Group.Mesh->GetFName() != TEXT("SM_OrionHullForwardWindows");
        const FString MeshName = Group.Mesh ? Group.Mesh->GetName() : FString();
        const bool bBayHardware = Group.bTransferDoor || Group.bAlertLens || Group.ChaseRow != INDEX_NONE ||
            MeshName.StartsWith(TEXT("SM_OrionLaunch")) || MeshName.StartsWith(TEXT("SM_OrionRecovery"));
        Part->SetupAttachment(bWalkCollision && !bBayHardware
            ? WalkInteriorAnchor.Get() : static_cast<USceneComponent*>(this));
        Part->SetCollisionEnabled(bWalkCollision ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
        Part->SetGenerateOverlapEvents(false);
        if (bWalkCollision)
            WalkCollisionParts.Add(Part);
        Part->SetCollisionResponseToAllChannels(ECR_Ignore);
        Part->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
        if (bWalkCollision)
            Part->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block);
        Part->SetVisibility(!Group.bHidden);
        Part->SetCanEverAffectNavigation(false);
        Part->SetStaticMesh(Group.Mesh);
        OrionRegistry::Install(*this, *Part);
        // The refitted moving bedding has non-uniformly scaled card bounds.
        if (Group.Mesh && (Group.Mesh->GetFName() == TEXT("SM_BedFrameV001")
            || Group.Mesh->GetFName() == TEXT("SM_Mattress") || Group.Mesh->GetFName() == TEXT("SM_BedroomPillow")))
            Part->SetAffectDistanceFieldLighting(false);
        if (!Group.bHidden && Group.Mesh &&
            Group.Mesh->GetFName() == TEXT("SM_OrionCorridorWall_RecessedStripe"))
            Part->bUseAsOccluder = true;
        for (int32 Slot = 0; Slot < Group.Materials.Num(); ++Slot)
            Part->SetMaterial(Slot, Group.Materials[Slot]);
        TArray<FTransform> CollidableTransforms;
        // FitOrionWallStations bakes three layers per sight screen. Reuse their
        // instance batches for deployed accordion leaves and the overhead rail.
        const FName Finish = Group.Mesh && Group.Mesh->GetFName() == TEXT("Cube") &&
            Group.Materials.Num() == 1 && Group.Materials[0] ? Group.Materials[0]->GetFName() : NAME_None;
        const bool bScreen = bWalkCollision && Finish == TEXT("M_OrionWayfindingRecCorridorSteel");
        const bool bStripe = !bWalkCollision && Finish == TEXT("M_OrionVendingNavy");
        const bool bTrack = !bWalkCollision && Finish == TEXT("M_OrionVendingGunmetal");
        int32 RecDividers = 0;
        for (const FTransform& Transform : Group.Transforms)
        {
            const FVector Center = Transform.GetLocation();
            const FVector Size = Transform.GetScale3D().GetAbs();
            // The arcade actor pivot is 82.811 cm above the deck. Use the
            // actual floor for all three layers, including future rebakes.
            constexpr double RecFloor = 2825.;
            const double LayerHeight = bScreen ? 120. : bStripe ? 111. : 7.;
            const double Base = Center.Z - LayerHeight;
            if ((bScreen || bStripe || bTrack) && Center.X >= 46400. && Center.X <= 62400. &&
                FMath::Abs(Center.Y) >= 17900. && FMath::Abs(Center.Y) <= 19500. &&
                (FMath::IsNearlyEqual(Base, RecFloor, .1) ||
                 (Center.X < 49600. && FMath::IsNearlyEqual(Base, 2907.811, .1))) &&
                Size.X >= 2.19 && Size.X <= 4.01 &&
                ((bScreen && Size.Equals(FVector(Size.X,.18,2.4),.001)) ||
                 (bStripe && Size.Equals(FVector(Size.X,.186,.12),.001)) ||
                 (bTrack && Size.Equals(FVector(Size.X,.2,.14),.001))))
            {
                ++RecDividers;
                const FVector Mount(Center.X, Center.Y, RecFloor + LayerHeight);
                const FQuat Rotation = Transform.GetRotation();
                if (bTrack)
                {
                    CollidableTransforms.Emplace(Rotation, Mount, Size);
                    CollidableTransforms.Emplace(Rotation, Mount + FVector(0,0,229), FVector(Size.X,.20,.10));
                    continue;
                }
                // Even pairs meet at alternating hinges. Keep the entire assembly
                // within the original 20 cm guide, including both faces of the trim.
                const double Width = 100. * Size.X;
                const int32 Leaves = 2 * FMath::RoundToInt(Width / 100.);
                const double Pitch = Width / Leaves;
                const double Angle = FMath::Atan2(12., Pitch);
                const double Length = FMath::Sqrt(Pitch * Pitch + 144.);
                for (int32 Leaf = 0; Leaf < Leaves; ++Leaf)
                {
                    const double X = (Leaf + .5) * Pitch - Width * .5;
                    const FQuat Hinge(FVector::UpVector, Leaf % 2 ? -Angle : Angle);
                    CollidableTransforms.Emplace(Rotation * Hinge,
                        Mount + Rotation.RotateVector(FVector(X,0,0)),
                        FVector(Length / 100., bScreen ? .05 : .056, Size.Z));
                }
                continue;
            }
            // The D10 end cap has separate decorative skins and colliders.
            // Only retire the two skins when the engineering portal is present.
            if (bEngineeringPortal && !bWalkCollision && Group.Mesh &&
                Group.Mesh->GetFName() == TEXT("SM_OrionCorridorWall_RecessedStripe"))
            {
                const FBox Panel = Group.Mesh->GetBoundingBox().TransformBy(Transform);
                const FVector Mid = Panel.GetCenter();
                if (FMath::Abs(Mid.X + 82000.) < 1. && FMath::Abs(FMath::Abs(Mid.Y) - 150.) < 1. &&
                    FMath::Abs(Mid.Z - 352.825) < 1. && Panel.GetSize().Equals(FVector(16.,300.,334.),1.))
                    continue;
            }
            // Retire only thin sign backings at a migrated sign, never a structural lintel.
            if (Group.Mesh && Group.Mesh->GetFName() == TEXT("Cube") &&
                FMath::Min(Size.X, Size.Y) <= .08 && Size.Z >= .30 && Size.Z <= .45)
            {
                bool bRetired = false;
                for (int Offset = -5; Offset <= 5 && !bRetired; ++Offset)
                    bRetired = OldBackings.Contains(DoorKey(Center +
                        (Size.X < Size.Y ? FVector(Offset,0,0) : FVector(0,Offset,0))));
                if (bRetired) continue;
            }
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
                FTransform Fitted = !Group.bHidden && Group.Mesh
                    ? AOrionBedActor::FitBedding(*Group.Mesh, Transform, MattressCenters) : Transform;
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
        if (RecDividers && FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")))
            UE_LOG(LogTemp, Display, TEXT("OrionRecDividers %s count=%d"), *Finish.ToString(), RecDividers);
        // Shared interior batches can span the whole ship. Cull small
        // individual props, never structural, exterior or flight hardware.
        if (Group.Mesh && !bBayHardware && !Group.bHidden &&
            Part->GetAttachParent() == WalkInteriorAnchor.Get() && !CollidableTransforms.IsEmpty())
        {
            const FVector Extents = Group.Mesh->GetBounds().BoxExtent;
            const bool bSmall = !CollidableTransforms.ContainsByPredicate([Extents](const FTransform& T)
            {
                return (Extents * T.GetScale3D()).GetAbsMax() > 45.;
            });
            if (bSmall) Part->SetCullDistances(0, 12000);
        }
        Part->AddInstances(CollidableTransforms, false, false, false);
        if (Part->GetAttachParent() == WalkInteriorAnchor.Get() && Part->bAffectDynamicIndirectLighting &&
            !Part->bAffectIndirectLightingWhileHidden && GetNetMode() != NM_DedicatedServer)
            InteriorLumenMeshes.Add(Part);
        Part->RegisterComponent();
        if (Group.bTransferDoor)
        {
            TransferDoors.Add(Part);
            if (!Group.bHidden && Part->GetMaterialIndex(TEXT("AlertFloodLens")) != INDEX_NONE)
                InstallTransferDoorFloodlights(*Part, CollidableTransforms);
        }
        if (!Group.bHidden && Part->GetMaterialIndex(TEXT("BeaconLens")) != INDEX_NONE)
            InstallReadyRoomBeacons(*Part, CollidableTransforms);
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
    BayLights.SetNum(Layout->Lights.Num());
    FixtureKeepUntil.SetNumZeroed(Layout->Lights.Num());
    for (const FOrionLaunchLight& Fixture : Layout->Lights)
        AuthoredLightRadii.Add(InteriorFixtureRadius(Fixture));
    // Index the actual placard faces once in ship space. Only match thin panels
    // immediately behind a label. Keep free-standing wayfinding text unchanged.
    struct FPlateFace { FVector Center; FVector Normal; double Width, Height; };
    TMultiMap<int32,FPlateFace> Plates;
    for (const FOrionLaunchMeshGroup& Group : Layout->MeshGroups)
    {
        if (Group.bHidden || !Group.Mesh || Group.Mesh->GetFName() != TEXT("Cube"))
            continue;
        for (const FTransform& T : Group.Transforms)
        {
            const FVector Size = T.GetScale3D().GetAbs() * 100.;
            const double Depth = FMath::Min(Size.X, Size.Y);
            const double Width = FMath::Max(Size.X, Size.Y);
            if (Depth > 20. || Width < 70. || Width > 650. || Size.Z < 14. || Size.Z > 120.)
                continue;
            const FVector Axis = T.GetUnitAxis(Size.X < Size.Y ? EAxis::X : EAxis::Y);
            for (const double Side : {-1., 1.})
            {
                const FVector Normal = Axis * Side;
                const FVector Center = T.GetLocation() + Normal * Depth * .5;
                Plates.Add(FMath::FloorToInt(Center.X / 100.), FPlateFace{Center,Normal,Width,Size.Z});
            }
        }
    }
    int32 FittedLabels = 0;
    for (const FOrionInteriorSign& Sign : Layout->InteriorSigns)
    {
        if (MountedSigns.Contains(&Sign)) continue;
        auto* Label = NewObject<UTextRenderComponent>(GetOwner());
        Label->SetupAttachment(this);
        Label->SetRelativeTransform(Sign.Transform);
        const FString Original = Sign.Text.ToString();
        if (Original.StartsWith(TEXT("OUTER HATCH")))
        {
            // Sealed outer EVA doors use instanced frames with no hatch actor.
            const FTransform* Frame = nullptr;
            for (const auto& Group : Layout->MeshGroups)
            {
                if (!Group.Mesh || Group.Mesh->GetFName() != TEXT("SM_OrionHatch_Single_Frame")) continue;
                Frame = Group.Transforms.FindByPredicate([&Sign](const FTransform& T)
                {
                    const FVector Offset = T.InverseTransformPosition(Sign.Transform.GetLocation());
                    return Offset.SizeSquared2D() < 25. && FMath::Abs(Offset.Z - 261.) < 2.;
                });
                if (Frame) break;
            }
            if (Frame)
            {
                const double Side = Frame->GetUnitAxis(EAxis::Y).Dot(Sign.Transform.GetUnitAxis(EAxis::X));
                AOrionHatchActor::FitInsert(*Label, EOrionHatchType::Single, FMath::Sign(Side), Sign.Text);
                Label->SetRelativeTransform(Label->GetRelativeTransform() * *Frame);
                Label->RegisterComponent();
                continue;
            }
        }
        const FName Branch = FOrionDoorRule::SignBranch(Sign.Transform.GetLocation(), Original);
        const FColor* Tint = FOrionDoorRule::BranchTint(Branch);
        FString Caption = Original;
        if (Tint)
        {
            const FString Name = Branch.ToString().ToUpper();
            int32 End = 0;
            if (Caption.FindChar('\n', End))
                Caption.InsertAt(End, FString(TEXT("  /  ")) + Name);
            else if (!Caption.Contains(Name))
                Caption = Name + TEXT("  /  ") + Caption;
        }
        Label->SetText(Tint ? FText::FromString(Caption) : Sign.Text);
        Label->SetWorldSize(Sign.Size);
        Label->SetHorizontalAlignment(EHTA_Center);
        Label->SetVerticalAlignment(EVRTA_TextCenter);
        const FVector Origin = Sign.Transform.GetLocation();
        const FVector Forward = Sign.Transform.GetUnitAxis(EAxis::X);
        const int32 Cell = FMath::FloorToInt(Origin.X / 100.);
        const FPlateFace* Closest = nullptr;
        double Best = 18. * 18.;
        for (int32 Bucket = Cell-1; Bucket <= Cell+1; ++Bucket)
        {
            for (auto It = Plates.CreateConstKeyIterator(Bucket); It; ++It)
            {
                const FPlateFace& Face = It.Value();
                const double D = FVector::DistSquared(Origin, Face.Center);
                if (D < Best && FVector::DotProduct(Forward, Face.Normal) > .999 &&
                    FVector::DotProduct(Origin-Face.Center, Forward) >= -.5)
                {
                    Closest = &Face;
                    Best = D;
                }
            }
        }
        if (Closest)
        {
            // Center the full multiline block on the colored face.
            Label->SetVerticalAlignment(EVRTA_TextCenter);
            const FVector Scale = Sign.Transform.GetScale3D().GetAbs();
            const FVector Size = Label->GetTextLocalSize() * Scale;
            const double Fit = FMath::Min(Closest->Width * .88 / FMath::Max(1., Size.Y),
                                          Closest->Height * .76 / FMath::Max(1., Size.Z));
            Label->SetWorldSize(Sign.Size * FMath::Min(1.35, Fit));
            Label->SetRelativeLocation(Closest->Center + Forward * .8);
            ++FittedLabels;
        }
        else if (Tint && Caption.Len() > Original.Len())
        {
            Label->SetWorldSize(Sign.Size * FMath::Max(1, Original.Len()) / Caption.Len());
        }
        Label->SetTextRenderColor(Tint ? *Tint : FColor(144, 221, 255));
        Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Label->SetCastShadow(false);
        // Tiny interior lettering is sub-pixel at ship-scale distances. Keep
        // large bay titles visible along the full length of their bays.
        const double LetterHeight = Label->WorldSize * Label->GetRelativeScale3D().GetAbsMax();
        if (LetterHeight <= 30.)
            Label->SetCullDistance(FMath::Max(6000., LetterHeight * 650.));
        Label->RegisterComponent();
    }
    UE_LOG(LogTemp, Verbose, TEXT("Fitted %d interior placards"), FittedLabels);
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

    // Four flight elevators. These fixtures sit on the fixed side of the yellow
    // perimeter, never on a moving lift. The five-lens housing is shared with parking.
    if (auto* Lens = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/SM_OrionDeckLens.SM_OrionDeckLens")))
    {
        auto* Yellow=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideYellow.M_OrionCorridorGuideYellow"));
        const int32 LensSlot=Lens->GetMaterialIndex(TEXT("Lens"));
        if (Yellow && LensSlot!=INDEX_NONE)
        {
            auto* Line=NewObject<UInstancedStaticMeshComponent>(GetOwner());
            Line->SetupAttachment(this);
            Line->SetMobility(EComponentMobility::Movable);
            Line->SetStaticMesh(Lens);
            Line->SetMaterial(LensSlot,Yellow);
            Line->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Line->SetCanEverAffectNavigation(false);
            Line->SetCastShadow(false);
            for (double Lane : {-6366.682357,-3183.341179,3183.341179,6366.682357})
                for (double X : {67525.,70575.})
                    for (int I=-5; I<=5; ++I)
                        Line->AddInstance(FTransform(FRotator(0.,90.,0.),FVector(X,Lane+I*260.,LaunchDeckHeight+.5)));
            Line->RegisterComponent();
        }
    }
    auto* DeflectorMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto* DeflectorMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/Models/Orion/LaunchBay/M_OrionBlastDeflector.M_OrionBlastDeflector"));
    auto* DeflectorSupportMaterial = LoadObject<UMaterialInterface>(nullptr,
        TEXT("/Game/ThirdPerson/OrionRecoveryLighting/M_OrionBoothDarkMetal.M_OrionBoothDarkMetal"));
    if (DeflectorMesh && DeflectorMaterial)
    {
        // Bay coordinates are the authored centimeters used by the launch layout.
        for (const double TubeCenter : {6000.0, -6000.0})
        {
            auto Mount = [&](const TCHAR* Path, USceneComponent* Parent) -> UStaticMeshComponent*
            {
                auto* Mesh = LoadObject<UStaticMesh>(nullptr,Path);
                if (!Mesh || !Parent) return nullptr;
                auto* Part = NewObject<UStaticMeshComponent>(GetOwner());
                Part->SetupAttachment(Parent);
                Part->SetMobility(EComponentMobility::Movable);
                Part->SetStaticMesh(Mesh);
                Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Part->SetGenerateOverlapEvents(false);
                Part->SetCanEverAffectNavigation(false);
                Part->SetCastShadow(false);
                Part->RegisterComponent();
                return Part;
            };
            if (BlastDeflectors.Num()>=2) break;
            auto& Cat = Catapults[BlastDeflectors.Num()];
            auto* Frame=NewObject<USceneComponent>(GetOwner());
            Frame->SetupAttachment(this);
            Frame->SetMobility(EComponentMobility::Movable);
            Frame->RegisterComponent();
            Cat.Bed=Frame;
            Cat.Track = Mount(TEXT("/Game/Models/Orion/LaunchBay/SM_OrionCatapult.SM_OrionCatapult"),Frame);
            if (Cat.Track.IsValid())
            {
                Cat.Bed->SetRelativeLocation(FVector(84083.53,TubeCenter>0 ? 5617.66 : -5617.66,LaunchDeckHeight));
                Cat.Shuttle = Mount(TEXT("/Game/Models/Orion/LaunchBay/SM_OrionGreyhound.SM_OrionGreyhound"),Cat.Bed.Get());
                Cat.Bar = Mount(TEXT("/Game/Models/Orion/LaunchBay/SM_OrionLaunchBar.SM_OrionLaunchBar"),Cat.Bed.Get());
                if (Cat.Bar.IsValid()) Cat.Bar->SetVisibility(false);
                auto* Pair = NewObject<UInstancedStaticMeshComponent>(GetOwner());
                Pair->SetupAttachment(Cat.Bed.Get());
                Pair->SetMobility(EComponentMobility::Movable);
                Pair->SetStaticMesh(DeflectorMesh);
                Pair->SetMaterial(0,PulseMarker);
                Pair->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Pair->SetCanEverAffectNavigation(false);
                Pair->SetCastShadow(false);
                for (double Y : {-31.,31.})
                    Pair->AddInstance(FTransform(FQuat::Identity,FVector(0.,Y,2.35),FVector(.95,.045,.004)));
                Pair->RegisterComponent();
                Cat.Runners=Pair;
                if (auto* Lens=LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/SM_OrionDeckLens.SM_OrionDeckLens")))
                {
                    auto* Guide=NewObject<UInstancedStaticMeshComponent>(GetOwner());
                    Guide->SetupAttachment(Frame);
                    Guide->SetMobility(EComponentMobility::Movable);
                    Guide->SetStaticMesh(Lens);
                    Guide->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Guide->SetCanEverAffectNavigation(false);
                    Guide->SetCastShadow(false);
                    Guide->RegisterComponent();
                    Cat.Approach=Guide;
                    // Fixed surround for the 28 x 6 m blast plate. Leave the
                    // rail throat open and keep all housings outside its sweep.
                    auto* Yellow=LoadObject<UMaterialInterface>(nullptr,
                        TEXT("/Game/ThirdPerson/OrionWayfinding/M_OrionCorridorGuideYellow.M_OrionCorridorGuideYellow"));
                    const int32 Slot=Lens->GetMaterialIndex(TEXT("Lens"));
                    if (Yellow && Slot!=INDEX_NONE)
                    {
                        auto* Rim=NewObject<USceneComponent>(GetOwner());
                        Rim->SetupAttachment(Frame);
                        Rim->SetMobility(EComponentMobility::Movable);
                        Rim->RegisterComponent();
                        Cat.Perimeter=Rim;
                        auto Ring=[&](UStaticMesh* Mesh, int32 MaterialIndex, UMaterialInterface* Finish)
                        {
                            auto* Unit=NewObject<UInstancedStaticMeshComponent>(GetOwner());
                            Unit->SetupAttachment(Rim);
                            Unit->SetMobility(EComponentMobility::Movable);
                            Unit->SetStaticMesh(Mesh);
                            Unit->SetMaterial(MaterialIndex,Finish);
                            Unit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                            Unit->SetGenerateOverlapEvents(false);
                            Unit->SetCanEverAffectNavigation(false);
                            Unit->SetCastShadow(false);
                            Unit->RegisterComponent();
                            return Unit;
                        };
                        auto* Border=Ring(DeflectorMesh,0,Yellow);
                        auto* Lamps=Ring(Lens,Slot,Yellow);
                        for (double Side : {-1.,1.})
                        {
                            Border->AddInstance(FTransform(FQuat::Identity,FVector(-300.,Side*1418.,1.),FVector(6.5,.14,.012)));
                            for (double X : {-618.,18.})
                            {
                                Border->AddInstance(FTransform(FQuat::Identity,FVector(X,Side*730.,1.),FVector(.14,13.6,.012)));
                                for (int J=0; J<6; ++J)
                                    Lamps->AddInstance(FTransform(FRotator(0.,90.,0.),FVector(X,Side*(135.+245.*J),1.6)));
                            }
                            for (double X : {-520.,-300.,-80.})
                                Lamps->AddInstance(FTransform(FQuat::Identity,FVector(X,Side*1418.,1.6)));
                        }
                    }
                }
            }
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
            const int32 Lane = BlastDeflectors.Add(Hinge);
            BlastDeflectorProgress.Add(0.f);
            for (int32 PartIndex = 0; PartIndex < DeflectorLinkPartsPerLane; ++PartIndex)
            {
                auto* Link = NewObject<UStaticMeshComponent>(GetOwner(), *FString::Printf(
                    TEXT("DeflectorScissor_%d_%d"), Lane, PartIndex));
                Link->SetupAttachment(this);
                Link->SetMobility(EComponentMobility::Movable);
                Link->SetStaticMesh(DeflectorMesh);
                if (DeflectorSupportMaterial)
                    Link->SetMaterial(0, DeflectorSupportMaterial);
                Link->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Link->SetGenerateOverlapEvents(false);
                Link->SetCanEverAffectNavigation(false);
                Link->SetVisibility(false);
                Link->RegisterComponent();
                BlastDeflectorScissorLinks.Add(Link);
            }
            UpdateDeflectorScissorLinks(Lane);
        }
    }

    // The review map uses a PostProcessVolume. Live ship layouts spawn inside
    // the mission world, so carry the same look in bounds that move with Orion.
    const auto AddWalkthroughExposure = [this](const FVector& Center, const FVector& HalfExtent,
                                               float ExposureBias, float Priority, float Blend = 240.f, float Ambient = 0.f)
    {
        auto* Bounds = NewObject<UBoxComponent>(GetOwner(), NAME_None, RF_Transient);
        Bounds->SetupAttachment(this);
        Bounds->SetMobility(EComponentMobility::Movable);
        Bounds->SetRelativeLocation(Center);
        Bounds->SetBoxExtent(HalfExtent, false);
        Bounds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Bounds->SetCanEverAffectNavigation(false);
        Bounds->RegisterComponent();

        auto* Exposure = NewObject<UPostProcessComponent>(GetOwner(), NAME_None, RF_Transient);
        Exposure->SetupAttachment(Bounds);
        Exposure->bUnbound = false;
        Exposure->Priority = Priority;
        Exposure->BlendRadius = Blend;
        Exposure->Settings.bOverride_AutoExposureBias = true;
        Exposure->Settings.AutoExposureBias = ExposureBias;
        SSWColorGrade::ApplyOrionInterior(Exposure->Settings);
        // A bounded fill for the open engine room, independent of the
        // corridor GI option. No world skylight or exterior exposure change.
        if (Ambient > 0.f)
        {
            auto& Settings = Exposure->Settings;
            Settings.AmbientCubemap = LoadObject<UTextureCube>(nullptr,
                TEXT("/Engine/MapTemplates/Sky/DaylightAmbientCubemap.DaylightAmbientCubemap"));
            Settings.bOverride_AmbientCubemapIntensity = true;
            Settings.AmbientCubemapIntensity = Ambient;
            Settings.bOverride_ColorGammaShadows = true;
            Settings.ColorGammaShadows = FVector4(1.,1.,1., Ambient > 1.f ? 1.40 : 1.24);
            Settings.bOverride_ColorGamma = true;
            Settings.ColorGamma = FVector4(1.,1.,1.,1.12);
            // Lift the darkest metal without pushing the lit decks into clipping.
            Settings.bOverride_ColorOffsetShadows = true;
            Settings.ColorOffsetShadows = FVector4(.006,.007,.009,0.);
            Settings.bOverride_AmbientCubemapTint = true;
            Settings.AmbientCubemapTint = FLinearColor(1.f,.95f,.91f);
        }
        Exposure->RegisterComponent();
    };
    if (bEngineeringPortal)
    {
        ComponentTags.AddUnique(TEXT("OrionMainEngineering"));
        AddWalkthroughExposure(FVector(-88300.,0.,0.), FVector(6300.,3290.,2400.), 0.85f, 52.f, 150.f, 3.2f);
        AddWalkthroughExposure(FVector(-84050.,-710.,-3950.), FVector(950.,600.,1550.), 0.38f, 52.f, 120.f, .95f);
        AddWalkthroughExposure(FVector(-84800.,-2880.,-5340.), FVector(200.,2010.,160.), 0.05f, 52.f, 120.f, .65f);
    }
    AddWalkthroughExposure(FVector(79900., 0., 97.), FVector(13450., 10200., 2130.), -1.35f, 51.f);
    AddWalkthroughExposure(FVector(-5100., 0., -59.), FVector(71650., 10000., 174.), -.85f, 50.f);
    for (const double Side : {-1., 1.})
    {
        AddWalkthroughExposure(FVector(-70100., Side * 1850., 20064.), FVector(1800., 1050., 364.), -.85f, 50.f, 80.f);
        for (const double X : {57500., 60700., 64000.})
            AddWalkthroughExposure(FVector(X, Side * 12700., LaunchDeckHeight + 167.), FVector(1100., 500., 167.), -.85f, 50.f, 80.f);
    }

    ActiveLayout = Layout;
    if (UGameInstance* Game = GetWorld()->GetGameInstance())
        if (UTimerSubsystem* Clock = Game->GetSubsystem<UTimerSubsystem>())
        {
            Clock->OnUniverseHour.RemoveAll(this);
            Clock->OnUniverseHour.AddUObject(this, &UOrionLaunchBayComponent::UpdateDutyLighting);
            UpdateDutyLighting(Clock->GetUniverseTimeSeconds());
        }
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

    bool bHasDeck11Spine = false;
    for (const FOrionDoorPanelPlacement& Placement : Layout->DoorPanels)
    {
        const FString DoorLabel = Placement.DoorLabel.ToString();
        const bool bLegacyDeck11Bulkhead = DoorLabel == TEXT("D11 / FORWARD BULKHEAD") ||
            DoorLabel == TEXT("D11 / MIDSHIP BULKHEAD") || DoorLabel == TEXT("D11 / AFT BULKHEAD");
        if (bLegacyDeck11Bulkhead)
        {
            bHasDeck11Spine = true;
            continue;
        }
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
        Panel->bNormallyOpen = Placement.bNormallyOpen && !Placement.bHasDoubleDoor;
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
                if (auto* Door = Cast<APersonnelSlidingDoor>(Panel->GetInstalledDoor()))
                {
                    const FTransform KeypadMount(Mount.GetRotation(),
                        FVector(DoorCenter.X - Side * 137.0, Location.Y - Side * 26.0, Location.Z + 103.0));
                    InstallBerthKeypad(*Door, Berth, KeypadMount);
                }
            }
        }
    }

    if (bHasDeck11Spine)
    {
        // The service passages have a three-metre clear width. Keep their signs flush.
        for (const int32 Side : {-1,1})
        {
            for (const int32 Heading : {-1,1})
            {
                const bool Forward = Heading>0;
                const TCHAR* Place = Side<0 ? (Forward ? TEXT("MAINTENANCE") : TEXT("POWER DISTRIBUTION"))
                    : (Forward ? TEXT("LAUNDRY") : TEXT("UNIFORM ISSUE"));
                auto* Mark = NewObject<UTextRenderComponent>(GetOwner());
                Mark->SetupAttachment(this);
                Mark->SetRelativeLocation(FVector(36900. - Heading*130., 6350.*Side, -652.));
                Mark->SetRelativeRotation(FRotationMatrix::MakeFromXZ(FVector::UpVector, FVector(Heading,0.,0.)).Rotator());
                Mark->SetHorizontalAlignment(EHTA_Center);
                Mark->SetWorldSize(12.f);
                Mark->SetTextRenderColor(FColor(255,156,143));
                Mark->SetText(FText::AsCultureInvariant(FString::Printf(TEXT("D12  %s  %s"),Forward?TEXT("FWD"):TEXT("AFT"),Place)));
                Mark->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Mark->SetCastShadow(false);
                Mark->SetCullDistance(3600.);
                Mark->RegisterComponent();
            }
        }
        constexpr double Deck11FrameCenters[] = {
            55000., 45000., 32900., 22000., 7300., -3900., -11000., -44000., -48000., -65000.
        };
        constexpr double Deck11FloorZ = -234.1747139;
        const auto InstallFrameBulkhead = [this](const FVector& Center, double Yaw, const FString& Code)
        {
            const FTransform Mount(FRotator(0., Yaw, 0.), Center);
            if (auto* Door = AOrionHatchActor::InstallAtOpening(*GetOwner(),
                    Mount * GetComponentTransform(), Center, EOrionHatchType::Bulkhead, 600., 280., false))
            {
                Door->SetPositionCode(FText::FromString(Code));
                Door->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                CrewDoors.Add(Door);
            }
        };
        // Keep the frame and leaf pockets out of the junction itself.
        for (int32 Index = 0; Index < UE_ARRAY_COUNT(Deck11FrameCenters); ++Index)
        {
            const double X = Deck11FrameCenters[Index];
            const double MountZ = Deck11FloorZ + 105.;
            const FString Prefix = FString::Printf(TEXT("11-%02d-"), Index + 1);
            // Leave the main passage from F05 to F06 open.
            if (Index + 1 != 5)
                InstallFrameBulkhead(FVector(X - 450., 0., MountZ), 90., Prefix + TEXT("C"));
            InstallFrameBulkhead(FVector(X, -950., MountZ), 0., Prefix + TEXT("P"));
            InstallFrameBulkhead(FVector(X, 950., MountZ), 0., Prefix + TEXT("S"));
        }
        // FitOrionAft.py authors the jambs between the sealed machinery banks.
        // Leave the outer galleries and the EVA crossing unobstructed.
        for (int32 Side : {-1, 1})
        {
            int32 Shop = 0;
            for (double X : {-77450., -71150., -64850., -59150.})
                for (double Y : {6700., 10300.})
                {
                    if (X > -64100. && Y > 6700.) continue;
                    const FString Code = FString::Printf(TEXT("11-10-%c%d"), Side < 0 ? 'P' : 'S', ++Shop);
                    InstallFrameBulkhead(FVector(X, Y * Side, Deck11FloorZ + 105.), 90., Code);
                }
        }
        // The rerouted Frame 07 and 08 crossings are 330 m apart.
        InstallFrameBulkhead(FVector(-27500., 0., Deck11FloorZ + 105.), 90., TEXT("11-07A-C"));

        // Authored straight runs. Gaps include the F07A bulkhead, the freight
        // lift transversal, the former fighter-transfer crossings, and doors onto the spine.
        constexpr double WalkwayCenters[] = {
            51000., 47500., 42200., 38700., 29500., 18700., 15100., 9550.,
            4300., 700., -6900., -14000., -21700., -24800.,
            -30500., -34500., -38300., -41700., -52000., -57000., -62000.
        };
        constexpr double WalkwayHalfLength = 1500.;
        constexpr double AccessClearance = 450.;
        for (const double Center : WalkwayCenters)
        {
            const auto BlocksAccess = [Center](const FVector& Point)
            {
                return FMath::Abs(Point.Z - Deck11FloorZ) < 325. && FMath::Abs(Point.Y) < 425. &&
                    FMath::Abs(Point.X - Center) < WalkwayHalfLength + AccessClearance;
            };
            const bool bPanelDoor = Layout->DoorPanels.ContainsByPredicate([&BlocksAccess](const auto& Door)
            {
                return Door.PanelClass && BlocksAccess(Door.Transform.TransformPosition(Door.DoorMount.GetLocation()));
            });
            const bool bCrewDoor = Layout->CrewBulkheadDoors.ContainsByPredicate([&BlocksAccess](const FTransform& Door)
            {
                return BlocksAccess(Door.GetLocation());
            });
            if (bPanelDoor || bCrewDoor)
                continue;

            const FTransform Mount(FVector(Center, 0., Deck11FloorZ + 2.));
            FActorSpawnParameters Params;
            Params.Owner = GetOwner();
            if (auto* Walkway = GetWorld()->SpawnActor<AOrionMovingWalkway>(
                AOrionMovingWalkway::StaticClass(), Mount * GetComponentTransform(), Params))
            {
                Walkway->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                Walkway->SetDeckNumber(11);
                Deck11MovingWalkways.Add(Walkway);
            }
        }
    }

    // The stair cross-passage stays public. Only the eight watch rooms have hatches.
    for (int Side : {-1, 1})
        for (int X : {-70300, -69900})
            for (int Y : {1100, 2400})
            {
                const FVector Center(X, Side * Y, 19805.);
                const FTransform Mount(FRotator(0., X < -70100 ? 90. : -90., 0.), Center);
                if (auto* Hatch = AOrionHatchActor::InstallAtOpening(*GetOwner(),
                    Mount * GetComponentTransform(), Center, EOrionHatchType::Bulkhead, 300., 240., false))
                {
                    ApplyRoomName(*Hatch, Center);
                    Hatch->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
                    CrewDoors.Add(Hatch);
                }
            }
    for (const FTransform& Placement : Layout->CrewBulkheadDoors)
    {
        const FTransform WorldMount = Placement * GetComponentTransform();
        auto* Door = AOrionHatchActor::InstallAtOpening(*GetOwner(), WorldMount, Placement.GetLocation(),
            EOrionHatchType::Single, 174.0, 210.0, false);
        if (!Door)
            continue;
        ApplyRoomName(*Door, Placement.GetLocation());
        Door->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
        CrewDoors.Add(Door);
    }
    RefreshCorridorAlerts();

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
    InstallPoseAnchors(AChairActor::StaticClass(), Layout->Seats);

    for (int32 Index = 0; Index < Layout->OfficerQuarters.Num(); ++Index)
    {
        const FOrionQuartersPlacement& Placement = Layout->OfficerQuarters[Index];
        if (!Placement.RoomClass)
            continue;

        const auto* Defaults = Placement.RoomClass->GetDefaultObject<AOrionOfficerQuarters>();
        const FString RoomType = Placement.RoomClass->GetName();
        // Stateful cabins and briefing controls keep their actors for the player handoff.
        const bool bPersistent = !Defaults || !Defaults->InteriorDoors.IsEmpty() || Defaults->bHasMonitor ||
            RoomType.Contains(TEXT("OfficerQuarters")) || RoomType.Contains(TEXT("Briefing"));
        if (GetWorld()->IsGameWorld() && GetNetMode() == NM_Standalone && !bPersistent)
        {
            const FVector Point = Placement.Transform.GetLocation();
            InteriorRoomCells.FindOrAdd(InteriorCell(Point)).Add(Index);
        }
        else if (auto* Room = InstallInteriorRoom(Placement))
        {
            OfficerRooms.Add(Room);
        }
    }
    for (const FOrionRoomSectionReference& Reference : Layout->InteriorSections)
    {
        if (Reference.Asset.IsNull())
            continue;
        if (GetWorld()->IsGameWorld() && GetNetMode() == NM_Standalone)
        {
            InteriorSections.Add(Reference.Cell, Reference.Asset);
        }
        else if (const UOrionRoomSection* Section = Reference.Asset.LoadSynchronous())
        {
            for (const FOrionQuartersPlacement& Placement : Section->Rooms)
                if (auto* Room = InstallInteriorRoom(Placement))
                    OfficerRooms.Add(Room);
        }
    }
    if (!InteriorRoomCells.IsEmpty() || !InteriorSections.IsEmpty() || !Layout->Deck07GroposMaps.IsEmpty() ||
        (!BayLights.IsEmpty() && GetNetMode() != NM_DedicatedServer))
    {
        UpdateInteriorRooms();
        GetWorld()->GetTimerManager().SetTimer(InteriorRoomTimer, this,
            &UOrionLaunchBayComponent::UpdateInteriorRooms, .2f, true);
    }

    if (!Terminals.IsEmpty())
        GetWorld()->GetTimerManager().SetTimer(TerminalTimer, this, &UOrionLaunchBayComponent::RefreshTerminalDisplays, 1.f, true);

    if (GetWorld()->GetNetMode() != NM_DedicatedServer)
        GetWorld()->GetTimerManager().SetTimer(AnnouncementTimer, this,
            &UOrionLaunchBayComponent::PlayAmbientAnnouncement, FMath::FRandRange(35.f, 80.f), false);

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

    // Deck 13 starboard ready apron terminates at X=66490. Keep the ramp
    // aft of the nose and clear of the stand at 62500 and the launch tunnel.
    const FVector Up = GetUpVector();
    const double UnitScale = GetComponentScale().Z;
    const auto FindFloor = [&](const FVector& Local, FHitResult& Floor)
    {
        const FVector Center = GetComponentTransform().TransformPosition(Local);
        return GetWorld()->LineTraceSingleByChannel(Floor, Center + Up * (320. * UnitScale),
            Center - Up * (260. * UnitScale), ECC_Pawn) && FVector::DotProduct(Floor.ImpactNormal, Up) >= .9;
    };
    TOptional<FVector> ParkedFloor;
    for (const FVector LocalBerth : {FVector(65400., 8850., LaunchDeckHeight),
             FVector(65400., 9200., LaunchDeckHeight), FVector(65400., 8450., LaunchDeckHeight)})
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
    UE_LOG(LogTemp,Display,TEXT("[Orion] Ready deck Zodiac ramp down at %s"),
        *GetComponentTransform().InverseTransformPosition(*ParkedFloor).ToCompactString());
}

static void RemoveParkedAirframe(UStaticMeshComponent* Aircraft)
{
    while (!Aircraft->GetAttachChildren().IsEmpty())
        Aircraft->GetChildComponent(0)->DestroyComponent();
    Aircraft->DestroyComponent();
}

void UOrionLaunchBayComponent::RefreshAircraftBerths()
{
    const auto* CarrierActor = Cast<AShipActor>(GetOwner());
    Ship* Carrier = CarrierActor ? CarrierActor->GetRuntimeShip() : nullptr;
    const Hangar* Inventory = Carrier ? Carrier->GetHangar() : nullptr;
    TMap<FName, int32, TInlineSetAllocator<16>> Squadrons;
    for (int32 Index = 0; Inventory && Index < Inventory->NumSquadrons(); ++Index)
        Squadrons.Add(FName(UTF8_TO_TCHAR(Inventory->SquadronName(Index).data())), Index);

    UStaticMeshComponent* Candidate = nullptr;
    double Best = FMath::Square(3400.);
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
            const auto& Gear = ActiveLayout->FalconParkingGear;
            if (Berth.Design == FName(TEXT("Falcon")) && Gear.Num() == 3 && Gear[0] && Gear[1] && Gear[2])
            {
                // The stored berth sits on the belly. Lift it by the deployed gear clearance.
                const double Ground = -37. + Gear[0]->GetBoundingBox().Min.Z;
                const double Lift = (Berth.Mesh->GetBoundingBox().Min.Z - Ground) * Berth.Transform.GetScale3D().Z;
                Aircraft->AddRelativeLocation(FVector(0., 0., Lift));
                // Falcon hull coordinates have the nose along local -Y.
                const FVector Axles[] = {{0., -120., 0.}, {-40., 75., 0.}, {40., 75., 0.}};
                for (int32 Wheel = 0; Wheel < 3; ++Wheel)
                {
                    UStaticMeshComponent* Leg = NewObject<UStaticMeshComponent>(GetOwner(), NAME_None, RF_Transient);
                    Leg->SetupAttachment(Aircraft);
                    Leg->SetMobility(EComponentMobility::Movable);
                    Leg->SetStaticMesh(Gear[Wheel]);
                    Leg->SetRelativeLocation(Axles[Wheel] + FVector(0., 0., Ground - Gear[Wheel]->GetBoundingBox().Min.Z));
                    Leg->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Leg->SetCanEverAffectNavigation(false);
                    Leg->RegisterComponent();
                }
            }
            ParkedAircraft.Add(Berth.BerthId, Aircraft);
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
            if (FParse::Param(FCommandLine::Get(), TEXT("OrionDeckProbe")))
                UE_LOG(LogTemp, Display, TEXT("OrionParked %s slot=%d %s %s"),
                    *Berth.Squadron.ToString(), Berth.Slot, *Berth.Design.ToString(),
                    *Berth.Transform.GetLocation().ToString());
#endif
        }
        else if (!bOccupied && Aircraft)
        {
            RemoveParkedAirframe(Aircraft);
            ParkedAircraft.Remove(Berth.BerthId);
        }
        if (!bOccupied || Inventory->GetState(Slot)==Hangar::PREP) continue;
        for (const FVector& Eye : WeldingObservers)
        {
            const FVector Delta = Eye - Aircraft->GetRelativeLocation();
            if (FMath::Abs(Delta.Z)>390.) continue;
            const double Score = Delta.SizeSquared() * (WeldingTarget.Get()==Aircraft ? .8 : 1.);
            if (Score < Best) { Best=Score; Candidate=Aircraft; }
        }
    }
    UpdateWelder(Candidate);
}

#include "OrionWelder.inl"

void UOrionLaunchBayComponent::RefreshTerminalDisplays()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_OrionRefreshTerminalDisplays);
    Sim* Simulation = Sim::GetSim();
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
    if (!Carrier || Carrier->GetNativePresentation() != GetOwner())
        Pilot = nullptr;
    if (AOrionBedActor* Berth = ResolvePlayerBerthBed())
    {
        AOrionOfficerQuarters* Room = Cast<AOrionOfficerQuarters>(Berth->GetOwner());
        if (PlayerAwardsRoom.Get() != Room)
        {
            if (AOrionOfficerQuarters* OldRoom = PlayerAwardsRoom.Get())
                OldRoom->HidePlayerAwards();
            PlayerAwardsRoom = Room;
        }
        if (Room)
            if (UGameInstance* Game = GetWorld()->GetGameInstance())
                if (const auto* Players = Game->GetSubsystem<UStarshatterPlayerSubsystem>())
                    Room->ShowPlayerAwards(static_cast<uint32>(Players->GetPlayerInfo().MedalsMask));
    }
    AOrionOfficerQuarters* SafeRoom = nullptr;
    const auto* Game = GetWorld()->GetGameInstance();
    const auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (Players && Players->HasLoaded() && Players->GetPlayerInfo().CanOwnOrionSidearm())
        SafeRoom = ResolvePlayerSidearmSafeRoom();
    if (AOrionOfficerQuarters* OldRoom = PlayerSafeRoom.Get(); OldRoom && OldRoom != SafeRoom)
        OldRoom->HidePlayerSidearmSafe();
    PlayerSafeRoom = SafeRoom;
    if (SafeRoom)
        SafeRoom->ShowPlayerSidearmSafe(PlayerBerthNumber);
    for (AOrionOfficerQuarters* Room : OfficerRooms)
        if (IsValid(Room))
            Room->RefreshDisplays(Pilot);
    for (AOrionReadyRoomTerminal* Terminal : Terminals)
        if (IsValid(Terminal))
            Terminal->UpdateLiveDisplay(Pilot);
}

void UOrionLaunchBayComponent::InstallBerthKeypad(APersonnelSlidingDoor& Door, const FString& Number,
    const FTransform& LocalMount)
{
    const FTransform WorldMount = LocalMount * GetComponentTransform();
    auto* Panel = GetWorld()->SpawnActorDeferred<AOrionDoorIdentificationPanel>(
        AOrionDoorIdentificationPanel::StaticClass(), WorldMount, GetOwner(), nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Panel)
        return;
    if (!Panel->ConfigureBerthAccess(Door, Number))
    {
        Panel->Destroy();
        return;
    }
    Panel->FinishSpawning(WorldMount);
    Panel->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
    BerthKeypads.Add(FName(*Number), Panel);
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
            const FVector DoorWorld = GetComponentTransform().TransformPosition(
                Door->TransformPosition(FVector(0, 0, -105)));
            for (APersonnelSlidingDoor* DoorActor : CrewDoors)
                if (IsValid(DoorActor) && DoorActor->GetActorLocation().Equals(DoorWorld, 5.0))
                {
                    const FTransform KeypadMount(Door->GetLocation() + FVector(123, 15, -2));
                    InstallBerthKeypad(*DoorActor, Number.ToString(), KeypadMount);
                    break;
                }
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
    bool bFoundOfficerBed = false;
    for (TActorIterator<AOrionBedActor> It(GetWorld()); It; ++It)
    {
        AActor* Owner = It->GetOwner();
        if (!It->PoseAnimation || !Owner || (Owner != GetOwner() && Owner->GetOwner() != GetOwner()))
            continue;
        const FVector Offset = It->GetActorLocation() - PlayerBerthPlate->GetActorLocation();
        const double Distance = Offset.SizeSquared2D();
        const bool bOfficerBed = Owner->IsA<AOrionOfficerQuarters>();
        if (FMath::Abs(Offset.Z) < 240.0 && Distance < FMath::Square(1050.0) &&
            ((!bFoundOfficerBed && bOfficerBed) || (bFoundOfficerBed == bOfficerBed && Distance < BestDistance)))
        {
            Best = *It;
            bFoundOfficerBed = bOfficerBed;
            BestDistance = Distance;
        }
    }
    return Best;
}

AOrionOfficerQuarters* UOrionLaunchBayComponent::ResolvePlayerSidearmSafeRoom() const
{
    if (!IsValid(PlayerBerthPlate))
        return nullptr;

    AOrionOfficerQuarters* Best = nullptr;
    double BestDistance = FMath::Square(550.);
    for (AOrionOfficerQuarters* Room : OfficerRooms)
    {
        if (!IsValid(Room) || !Room->GetClass()->GetName().Contains(TEXT("OfficerQuarters")))
            continue;
        const FVector Offset = Room->GetActorLocation() - PlayerBerthPlate->GetActorLocation();
        const double Distance = Offset.SizeSquared2D();
        if (FMath::Abs(Offset.Z) < 230. && Distance < BestDistance)
        {
            Best = Room;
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

void UOrionLaunchBayComponent::AlignBlastDeflector(int32 DeckIndex, const FVector& LaunchPoint,
    const UStaticMeshComponent* FighterHull)
{
    if (!BlastDeflectors.IsValidIndex(DeckIndex))
        return;

    const FTransform BayTransform = GetComponentTransform();
    const FVector Rail = BayTransform.InverseTransformPosition(LaunchPoint);
    if (DeckIndex < 2)
    {
        auto& Cat = Catapults[DeckIndex];
        const FVector Foot(Rail.X,Rail.Y,LaunchDeckHeight);
        if (Cat.Bed.IsValid() && !Cat.Bed->GetRelativeLocation().Equals(Foot,.5))
            Cat.Bed->SetRelativeLocation(Foot);
        if (FighterHull && Cat.Shuttle.IsValid())
        {
            if (Cat.LockedHull.Get()!=FighterHull)
            {
                Cat.HookX = 0.;
                Cat.Stroke = Cat.Release = 0.;
                if (const auto* Fighter=Cast<AFighterActor>(FighterHull->GetOwner());
                    Fighter && Fighter->LandingGearActors.IsValidIndex(0) && Fighter->LandingGearActors[0] &&
                    Fighter->GetLandingGearDeployment()>.95f)
                {
                    const FVector Tire = Cat.Bed->GetComponentTransform().InverseTransformPosition(
                        Fighter->LandingGearActors[0]->GetComponentLocation());
                    if (FMath::Abs(Tire.Y)<45. && Tire.X>0. && Tire.X<1800.)
                    {
                        Cat.HookX=Tire.X+80.;
                        if (Cat.Bar.IsValid())
                        {
                            Cat.Bar->SetRelativeLocationAndRotation(FVector(Tire.X,0.,60.),FRotator(-29.36,0.,0.));
                            Cat.Bar->SetVisibility(true);
                        }
                    }
                }
                UE_LOG(LogTemp,Display,TEXT("Orion catapult lane=%d hook=%.1f cm"),DeckIndex,Cat.HookX);
            }
            Cat.LockedHull = FighterHull;
            Cat.bReturning = false;
        }
    }
    constexpr double DefaultSetback = 1350.0;
    constexpr double ClearanceBehindFighter = 500.0;
    USceneComponent* Hinge = BlastDeflectors[DeckIndex];
    double HingeX = Rail.X - DefaultSetback;
    if (FighterHull && FighterHull->GetStaticMesh())
    {
        FBox FighterBounds = FighterHull->GetStaticMesh()->GetBoundingBox().TransformBy(
            FighterHull->GetComponentTransform().GetRelativeTransform(BayTransform));
        if (const auto* Fighter = Cast<AShipActor>(FighterHull->GetOwner()))
        {
            for (const UStaticMeshComponent* Store : Fighter->CarriedMissileMeshes)
            {
                if (IsValid(Store) && Store->IsVisible() && Store->GetStaticMesh())
                    FighterBounds += Store->GetStaticMesh()->GetBoundingBox().TransformBy(
                        Store->GetComponentTransform().GetRelativeTransform(BayTransform));
            }
        }
        HingeX = FMath::Min(HingeX, FighterBounds.Min.X - ClearanceBehindFighter);
        if (BlastDeflectorProgress[DeckIndex] > 0.f &&
            FMath::IsNearlyEqual(Hinge->GetRelativeLocation().Y, Rail.Y, 0.1))
        {
            // Keep the raised plate from sliding forward under an advancing fighter.
            HingeX = FMath::Min(HingeX, Hinge->GetRelativeLocation().X);
        }
    }
    else if (FMath::IsNearlyEqual(Hinge->GetRelativeLocation().Y, Rail.Y, 0.1) &&
        Hinge->GetRelativeLocation().X < HingeX)
    {
        // Keep the plate beneath its own scissor mechanism while it lowers.
        HingeX = Hinge->GetRelativeLocation().X;
    }

    if (DeckIndex<2)
    {
        auto& Cat=Catapults[DeckIndex];
        const double Start=HingeX-Rail.X;
        if (Cat.Track.IsValid() && !FMath::IsNearlyEqual(Cat.Start,Start,.5))
        {
            // Stretch only the fixed rails. Preserve the bar and shuttle dimensions.
            Cat.Start=Start;
            if (Cat.Perimeter.IsValid()) Cat.Perimeter->SetRelativeLocation(FVector(Start,0.,0.));
            const double ScaleX=(8600.-Start)/8840.;
            Cat.Track->SetRelativeScale3D(FVector(ScaleX,1.,1.));
            Cat.Track->SetRelativeLocation(FVector(Start+240.*ScaleX,0.,0.));
            if (Cat.Approach.IsValid())
            {
                Cat.Approach->ClearInstances();
                TArray<FTransform> Lamps;
                // Both elevator lanes converge forward of the transfer doors,
                // with room to turn. End just outside the fixed caution strip.
                constexpr double ApproachEnd = 75850.;
                constexpr double FirstLamp = 70650.;
                const double Sign = Rail.Y<0. ? -1. : 1.;
                for (double LiftY : {3183.341179,6366.682357})
                {
                    const double Lateral = Sign*LiftY-Rail.Y;
                    const double Run = ApproachEnd-FirstLamp;
                    for (double X=FirstLamp; X<ApproachEnd; X+=260.)
                    {
                        const double T = (X-FirstLamp)/Run;
                        const double Y = Lateral*(1.-T*T*(3.-2.*T));
                        const FQuat Heading = FVector(1.,-6.*T*(1.-T)*Lateral/Run,0.).Rotation().Quaternion();
                        for (double Side : {-31.,31.})
                        {
                            const FVector Point = FVector(X-Rail.X,Y,.5)+Heading.RotateVector(FVector(0.,Side,0.));
                            if (LiftY>5000. && Lamps.ContainsByPredicate([&](const FTransform& Other)
                                { return FVector::DistSquared2D(Other.GetLocation(),Point)<FMath::Square(38.); })) continue;
                            Lamps.Emplace(Heading,Point);
                        }
                    }
                }
                // The lowered deflector spans six metres aft of the hinge.
                for (double X=ApproachEnd; X+40.<HingeX-645.; X+=260.)
                    for (double Y : {-31.,31.})
                        Lamps.Emplace(FQuat::Identity,FVector(X-Rail.X,Y,.5));
                Cat.Approach->AddInstances(Lamps,false,false,false);
            }
        }
    }
    const FVector HingePosition(HingeX, Rail.Y, LaunchDeckHeight + 3.0);
    if (!Hinge->GetRelativeLocation().Equals(HingePosition, 0.1))
    {
        Hinge->SetRelativeLocation(HingePosition);
        UpdateDeflectorScissorLinks(DeckIndex);
    }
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

void UOrionLaunchBayComponent::UpdateDeflectorScissorLinks(int32 Lane)
{
    if (!BlastDeflectors.IsValidIndex(Lane) ||
        !BlastDeflectorScissorLinks.IsValidIndex((Lane + 1) * DeflectorLinkPartsPerLane - 1))
        return;

    const FTransform Hinge = BlastDeflectors[Lane]->GetRelativeTransform();
    const FVector Base = Hinge.GetLocation();
    const bool bRaised = BlastDeflectorProgress[Lane] > .04f;
    int32 Part = Lane * DeflectorLinkPartsPerLane;
    for (const double Side : {-1.0, 1.0})
    {
        for (const double Diagonal : {-1.0, 1.0})
        {
            // Two crossed actuators on each side of the lane. The lower pins
            // stay in the deck well and the upper pins follow the tilted plate.
            const double Y = Side * 725.0 + Diagonal * 15.0;
            const FVector Lower = Base + FVector(-375.0 + 145.0 * Diagonal, Y, -68.0);
            const FVector Upper = Hinge.TransformPosition(FVector(-375.0 - 145.0 * Diagonal, Y, -16.0));
            const FVector Axis = Upper - Lower;
            // A ram and overlapping sleeve carry each link through the
            // changing length of the hinged plate's travel.
            for (int32 Segment = 0; Segment < 2; ++Segment)
            {
                UStaticMeshComponent* Link = BlastDeflectorScissorLinks[Part++];
                const bool bSleeve = Segment == 0;
                const double SegmentStart = bSleeve ? 0.0 : 0.45;
                const double SegmentEnd = bSleeve ? 0.62 : 1.0;
                const double Width = bSleeve ? .29 : .19;
                Link->SetRelativeTransform(FTransform(Axis.Rotation().Quaternion(),
                    Lower + Axis * ((SegmentStart + SegmentEnd) * .5),
                    FVector(Axis.Size() * (SegmentEnd - SegmentStart) / 100.0, Width, Width)));
                Link->SetVisibility(bRaised);
            }
        }
    }
}

void UOrionLaunchBayComponent::UpdateBlastDeflectors(uint8 PoweredLanes, float DeltaSeconds)
{
    for (int32 Index = 0; Index < BlastDeflectors.Num(); ++Index)
    {
        // Follow the nose bar along the actual fighter stroke. No independent launch timer.
        if (Index < 2)
        {
            auto& Cat = Catapults[Index];
            if (Cat.Shuttle.IsValid() && Cat.Bed.IsValid() && (Cat.LockedHull.IsValid() || Cat.Stroke>0.))
            {
                const double StrokeLimit = 8500.-Cat.HookX;
                if (Cat.Bar.IsValid() && Cat.Bar->IsVisible())
                {
                    if (Cat.bReturning || !Cat.LockedHull.IsValid())
                        Cat.Bar->SetVisibility(false);
                    else if (!(PoweredLanes & (1<<Index)))
                    {
                        const double Along = Cat.Bed->GetComponentTransform().InverseTransformPosition(
                            Cat.LockedHull->GetComponentLocation()).X;
                        if (Along>StrokeLimit-1200.) Cat.Release=FMath::Min(1.,Cat.Release+DeltaSeconds*10.);
                        Cat.Bar->SetRelativeLocationAndRotation(FVector(Cat.HookX-80.+Along,0.,60.),
                            FRotator(-29.36+105.*Cat.Release,0.,0.));
                        if (Cat.Release>=1. || Along< -200.) Cat.Bar->SetVisibility(false);
                    }
                }
                if (!Cat.LockedHull.IsValid()) Cat.bReturning = true;
                if (!Cat.bReturning && !(PoweredLanes & (1<<Index)))
                {
                    const FVector Offset = Cat.Bed->GetComponentTransform().InverseTransformPosition(Cat.LockedHull->GetComponentLocation());
                    if (Offset.X < -200. || FMath::Abs(Offset.Y)>200.) Cat.bReturning = true;
                    else
                    {
                        Cat.Stroke = FMath::Clamp(Offset.X,0.,StrokeLimit);
                        Cat.bReturning = Cat.Stroke >= StrokeLimit;
                    }
                }
                if (Cat.bReturning)
                {
                    Cat.LockedHull.Reset();
                    Cat.Stroke = FMath::Max(0.,Cat.Stroke-2400.*DeltaSeconds);
                }
                const FVector Tow(Cat.HookX+Cat.Stroke,0.,0.);
                if (!Cat.Shuttle->GetRelativeLocation().Equals(Tow,.1))
                    Cat.Shuttle->SetRelativeLocation(Tow);
            }
        }
        constexpr float TravelSeconds = 2.f;
        const float Target = (PoweredLanes & (1 << Index)) ? 1.f : 0.f;
        float& Progress = BlastDeflectorProgress[Index];
        const float Next = FMath::FInterpConstantTo(Progress, Target, DeltaSeconds, 1.f / TravelSeconds);
        if (Next == Progress)
            continue;

        Progress = Next;
        const float Pitch = -60.f * FMath::SmoothStep(0.f, 1.f, Progress);
        BlastDeflectors[Index]->SetRelativeRotation(FRotator(Pitch, 0, 0));
        UpdateDeflectorScissorLinks(Index);
    }
}

void UOrionLaunchBayComponent::RefreshLightScale()
{
    const double Scale = GetComponentScale().GetAbsMax();
    if (LastLightScale == Scale)
        return;

    LastLightScale = Scale;
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
        if (UPointLightComponent* Light = BayLights[Index])
            Light->SetAttenuationRadius(AuthoredLightRadii[Index] * Scale);
}

void UOrionLaunchBayComponent::InstallTransferDoorFloodlights(UInstancedStaticMeshComponent& Door,
    const TArray<FTransform>& Instances)
{
    TransferDoorFloodlightLenses.Add(&Door);
    for (const FTransform& Instance : Instances)
    {
        for (const float Face : {-1.f, 1.f})
        {
            for (int32 Station = 0; Station < 10; ++Station)
            {
                // Closed shutter mesh coordinates in centimetres. Keep the light
                // just outside its lens and aimed down toward the apron.
                const FVector Mount((Station - 4.5) * 594.0, Face * 89.0, 1372.0);
                const FVector Aim = Instance.TransformVectorNoScale(FVector(0, Face, -.70));
                auto* Light = NewObject<USpotLightComponent>(GetOwner());
                Light->SetupAttachment(&Door);
                Light->SetMobility(EComponentMobility::Movable);
                Light->SetRelativeLocation(Instance.TransformPosition(Mount));
                Light->SetRelativeRotation(Aim.Rotation());
                Light->SetIntensity(18000.f);
                Light->SetAttenuationRadius(1500.f);
                Light->SetInnerConeAngle(25.f);
                Light->SetOuterConeAngle(48.f);
                Light->SetCastShadows(false);
                Light->RegisterComponent();
                TransferDoorFloodlights.Add(Light);
            }
        }
    }
}

void UOrionLaunchBayComponent::RefreshTransferDoorFloodlights()
{
    const EOrionCorridorAlert Alert = GetEffectiveCorridorAlert();
    FLinearColor Color(.83f, .91f, 1.f);
    if (Alert == EOrionCorridorAlert::Yellow)
        Color = FLinearColor(1.f, .58f, .055f);
    else if (Alert == EOrionCorridorAlert::Red)
        Color = FLinearColor(1.f, .038f, .028f);
    for (UInstancedStaticMeshComponent* Door : TransferDoorFloodlightLenses)
        Door->SetVectorParameterValueOnMaterials(TEXT("HatchLampColor"), FVector(Color.R, Color.G, Color.B) * 3.f);
    for (USpotLightComponent* Light : TransferDoorFloodlights)
    {
        Light->SetIntensity(Alert == EOrionCorridorAlert::Normal ? 5200.f : 18000.f);
        Light->SetLightColor(Color);
    }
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
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
    {
        const FOrionLaunchLight& Fixture = ActiveLayout->Lights[Index];
        if (UPointLightComponent* Light = BayLights[Index]; Light && Fixture.bAlertLight)
        {
            Light->SetIntensity(LaunchFixtureLumens(Fixture, bActive));
            Light->SetLightColor(bActive ? FLinearColor(1.f, .03f, .02f) : FLinearColor::White);
        }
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

EOrionCorridorAlert UOrionLaunchBayComponent::GetEffectiveCorridorAlert() const
{
    return bAlert ? EOrionCorridorAlert::Red : CorridorAlert;
}

void UOrionLaunchBayComponent::InstallReadyRoomBeacons(UInstancedStaticMeshComponent& Housing,
    const TArray<FTransform>& Instances)
{
    ReadyRoomBeaconLenses.Add(&Housing);
    for (const FTransform& Instance : Instances)
    {
        auto* Spot = NewObject<USpotLightComponent>(GetOwner());
        Spot->SetupAttachment(&Housing);
        Spot->SetMobility(EComponentMobility::Movable);
        Spot->SetRelativeLocation(Instance.TransformPosition(FVector(28., 0., 0.)));
        Spot->SetRelativeRotation(Instance.Rotator());
        Spot->SetIntensity(950.f);
        Spot->SetAttenuationRadius(16.f);
        Spot->SetInnerConeAngle(16.f);
        Spot->SetOuterConeAngle(37.f);
        Spot->SetCastShadows(true);
        Spot->SetLightColor(FLinearColor(1.f, .022f, .018f));
        Spot->SetVisibility(false);
        Spot->RegisterComponent();
        ReadyRoomBeaconSpots.Add(Spot);
        ReadyRoomBeaconOrientations.Add(Instance.GetRotation());
    }
}

void UOrionLaunchBayComponent::RefreshReadyRoomBeacons()
{
    if (ReadyRoomBeaconSpots.IsEmpty())
        return;

    const bool bRed = GetEffectiveCorridorAlert() == EOrionCorridorAlert::Red;
    for (UInstancedStaticMeshComponent* Housing : ReadyRoomBeaconLenses)
        Housing->SetVectorParameterValueOnMaterials(TEXT("HatchLampColor"),
            bRed ? FVector(.75, .018, .015) : FVector(.06, .004, .004));
    FTimerManager& Timers = GetWorld()->GetTimerManager();
    if (bRed)
    {
        if (!Timers.IsTimerActive(ReadyRoomBeaconTimer))
        {
            AdvanceReadyRoomBeacons();
            Timers.SetTimer(ReadyRoomBeaconTimer, this, &UOrionLaunchBayComponent::AdvanceReadyRoomBeacons,
                ReadyRoomBeaconStep, true);
        }
    }
    else
    {
        Timers.ClearTimer(ReadyRoomBeaconTimer);
        for (USpotLightComponent* Spot : ReadyRoomBeaconSpots)
            Spot->SetVisibility(false);
    }
}

void UOrionLaunchBayComponent::AdvanceReadyRoomBeacons()
{
    ReadyRoomBeaconYaw = FMath::UnwindDegrees(ReadyRoomBeaconYaw + 180.f * ReadyRoomBeaconStep);
    for (int32 Index = 0; Index < ReadyRoomBeaconSpots.Num(); ++Index)
    {
        USpotLightComponent* Spot = ReadyRoomBeaconSpots[Index];
        const float Angle = FMath::UnwindDegrees(ReadyRoomBeaconYaw + 55.f * (Index % 3));
        // The opaque front shield conceals the rotor through the full revolution.
        Spot->SetRelativeRotation(ReadyRoomBeaconOrientations[Index] * FRotator(-12.f, Angle, 0.f).Quaternion());
        Spot->SetVisibility(true);
    }
}

void UOrionLaunchBayComponent::RefreshCorridorAlerts()
{
    RefreshTransferDoorFloodlights();
    RefreshReadyRoomBeacons();
    if (const AActor* Carrier = GetOwner())
    {
        TArray<AActor*> Attached;
        Carrier->GetAttachedActors(Attached, true, true);
        for (AActor* Actor : Attached)
            if (auto* Hatch = Cast<AOrionHatchActor>(Actor))
                Hatch->SetHatchAlert(GetEffectiveCorridorAlert());
    }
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
    // Retain the authored timing, replacing the old centre markers when both rails exist.
    const bool Rails = Catapults[0].Runners.IsValid() && Catapults[1].Runners.IsValid();
    if (Rails)
    {
        if (ActiveRow<0 || ActiveRow==0)
            for (const auto& Row : ChaseRows) if (Row) Row->SetVisibility(false);
    }
    else if (ChaseRows.IsValidIndex(ActiveRow) && ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, IdleMarker);
    ActiveRow = (ActiveRow + 1) % (Rails ? 34 : ChaseRows.Num());
    for (auto& Cat : Catapults)
        if (Cat.Runners.IsValid())
            Cat.Runners->SetRelativeLocation(FVector(Cat.Start+(62.+260.*ActiveRow)*(8600.-Cat.Start)/8840.,0.,0.));
    if (!Rails && ChaseRows[ActiveRow])
        ChaseRows[ActiveRow]->SetMaterial(0, PulseMarker);
}

AOrionOfficerQuarters* UOrionLaunchBayComponent::InstallInteriorRoom(const FOrionQuartersPlacement& Placement)
{
    if (!Placement.RoomClass)
        return nullptr;
    const FTransform WorldRoom = Placement.Transform * GetComponentTransform();
    auto* Room = GetWorld()->SpawnActorDeferred<AOrionOfficerQuarters>(
        Placement.RoomClass, WorldRoom, GetOwner(), nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!Room)
        return nullptr;
    if (Placement.bUnfurnished)
    {
        Room->Furnishings.Reset();
        Room->InteriorDoors.Reset();
        Room->bHasMonitor = false;
    }
    else if (!Placement.Furnishings.IsEmpty())
    {
        Room->Furnishings = Placement.Furnishings;
        // Native furnishing batches share the quarters actor, but have no cabin
        // console mount. Its identity transform would put a terminal on the floor.
        if (Room->GetClass() == AOrionOfficerQuarters::StaticClass() && Room->MapConsole.Equals(FTransform::Identity))
            Room->bHasMonitor = false;
    }
    AddOfficerCabinWallDetails(*Room, Placement);
    const FName RoomType = Placement.RoomClass->GetFName();
    const bool bJunior = RoomType == TEXT("BP_OrionJuniorOfficerQuarters_C");
    if (bJunior || RoomType == TEXT("BP_OrionSeniorOfficerQuarters_C"))
    {
        const double CabinHalfWidth = bJunior ? 450.0 : 590.0;
        const double CabinDepth = bJunior ? 920.0 : 1150.0;
        const FTransform LayoutToRoom = GetComponentTransform().GetRelativeTransform(WorldRoom);
        for (int32 Index = 0; Index < ActiveLayout->Lights.Num(); ++Index)
        {
            const FVector Local = LayoutToRoom.TransformPosition(ActiveLayout->Lights[Index].Position);
            if (FMath::Abs(Local.X) < CabinHalfWidth && Local.Y > 20 && Local.Y < CabinDepth &&
                Local.Z > 60 && Local.Z <= 352)
            {
                FixtureCabins.Add(Index, Room);
                Room->CabinPointLights.Add(AcquireFixtureLight(Index));
            }
        }
    }
    if (!Placement.bUnfurnished && Room->Furnishings.ContainsByPredicate([](const FOrionQuarterProp& Prop)
        { return Prop.Mesh && Prop.Mesh->GetFName()==TEXT("SM_OrionGalleyRange"); }))
        OrionDutyCrew::RegisterMess(*Room, Placement.Transform, WatchPosts);
    Room->FinishSpawning(WorldRoom);
    Room->AttachToComponent(RoomInteriorAnchor.Get(), FAttachmentTransformRules::KeepWorldTransform);
    if (GetNetMode() != NM_DedicatedServer && !Placement.bUnfurnished &&
        Room->GetClass() == AOrionOfficerQuarters::StaticClass())
        OrionDutyCrew::RegisterPost(*Room, Placement.Transform.GetLocation(), WatchPosts, Cast<AShipActor>(GetOwner()));
    if (RoomType == TEXT("BP_OrionDeck10OfficersClub_C") && Placement.Transform.GetLocation().Y > 0.
        && !Placement.bUnfurnished && GetNetMode() != NM_DedicatedServer)
        Room->InstallClubBand();
    if (GetNetMode() != NM_DedicatedServer)
        for (UStaticMeshComponent* Mesh : TInlineComponentArray<UStaticMeshComponent*>(Room))
            if (Mesh->GetStaticMesh() && Mesh->bAffectDynamicIndirectLighting && !Mesh->bAffectIndirectLightingWhileHidden)
                InteriorLumenMeshes.Add(Mesh);
    return Room;
}

UPointLightComponent* UOrionLaunchBayComponent::AcquireFixtureLight(int32 Index)
{
    if (UPointLightComponent* Existing = BayLights[Index])
        return Existing;

    const FOrionLaunchLight& Fixture = ActiveLayout->Lights[Index];
    const bool bFlightDeck = IsLaunchBayFixture(Fixture) && Fixture.Position.Z < LaunchDeckHeight + 1800.0;
    auto* Light = NewObject<UPointLightComponent>(GetOwner());
    Light->SetupAttachment(this);
    Light->SetMobility(EComponentMobility::Movable);
    const float Pitch=SpinePitchCm(Fixture);
    // Keep light off the ceiling and put its centre nearer the Deck 11 emitters.
    const bool bRoomFixture = IsRoomOverhead(Fixture) ||
        (!Fixture.bAlertLight && Fixture.Intensity==5500.f && Fixture.Radius<=770.f);
    Light->SetRelativeLocation(Fixture.Position-FVector(0.,0.,Pitch ? 37. : (bRoomFixture ? 22. : 0.)));
    if (IsSpineMain(Fixture)) Light->ComponentTags.AddUnique(TEXT("OrionAxialLight"));
    // Spread the same flux across the depth of the room, along ship Y.
    // UE point light source length follows the component's local Z axis.
    if (!Fixture.bAlertLight && ServiceShaft.IsInsideOrOn(Fixture.Position))
    {
        // Spread landing lights between handrails and flight lights along
        // the treads. Keep the centre clear of the opposing bulkheads.
        const bool bLanding = FMath::Abs(Fixture.Position.Y + 700.) < 1.;
        Light->SetRelativeRotation(bLanding ? FRotator(0.,0.,90.) : FRotator(90.,0.,0.));
        Light->SetSourceLength(bLanding ? 480.f : 530.f);
        Light->SetSourceRadius(20.f);
    }
    else if (Pitch || IsFighterRowLamp(Fixture))
    {
        Light->SetRelativeRotation(FRotator(90.,0.,0.));
        Light->SetSourceLength(Pitch ? Pitch*.91f : 780.f);
        Light->SetSourceRadius(16.f);
    }
    else if (bRoomFixture)
    {
        Light->SetRelativeRotation(FRotator(0.,0.,90.));
        Light->SetSourceLength(Fixture.Radius * .68f);
        Light->SetSourceRadius(24.f);
    }
    Light->SetIntensityUnits(ELightUnits::Lumens);
    Light->SetIntensity(LaunchFixtureLumens(Fixture, bAlert) *
        (Fixture.bAlertLight || bFlightDeck || IsEngineeringWorkLight(Fixture.Position) ? 1.f : FixtureDutyScale));
    if (Fixture.bAlertLight && bAlert)
        Light->SetLightColor(FLinearColor(1.f, .03f, .02f));
    if (!Fixture.bAlertLight)
        Light->SetSpecularScale(bRoomFixture ? .16f : .35f);
    Light->SetAttenuationRadius(AuthoredLightRadii[Index] * GetComponentScale().GetAbsMax());
    Light->SetCastShadows(false);
    Light->RegisterComponent();
    BayLights[Index] = Light;
    return Light;
}

void UOrionLaunchBayComponent::RefreshSpineLighting(const FVector* Eye, bool bRecRoom, bool bDenseInterior)
{
    // Dense interiors benefit from binning unshadowed lights. UE 5.8
    // still provides this optional SM6 path. Fall back when it is unavailable.
    static TAutoConsoleVariable<int32> RecGrid(TEXT("ssw.Orion.RecLightGrid"), 1,
        TEXT("Batch compatible recreation room lights using the UE light grid."));
    static int32 ActiveRecRooms = 0;
    static const FName RecTag(TEXT("SSWOrionRec"));
    static auto* Grid = IConsoleManager::Get().FindConsoleVariable(TEXT("r.UseClusteredDeferredShading_ToBeRemoved"));
    static TAutoConsoleVariable<int32> InteriorGrid(TEXT("ssw.Orion.InteriorLightGrid"), 1,
        TEXT("Batch compatible lights in the bridge, operations, computer core and engineering approach."));
    const bool bUseGrid = (bRecRoom && RecGrid.GetValueOnGameThread() != 0) ||
        (bDenseInterior && InteriorGrid.GetValueOnGameThread() != 0);
    const bool bGridChanged = bRecLighting != bUseGrid;
    if (bGridChanged)
    {
        bRecLighting = bUseGrid;
        const bool bTransition = bUseGrid ? ++ActiveRecRooms == 1 : --ActiveRecRooms == 0;
        if (bTransition)
        {
            SetRecreationCorePreference(bUseGrid);
            // Opaque fittings and emissive screens need no glass refraction
            // or cinematic effects. Keep the native resolution and virtual shadows.
            const auto Apply = [bUseGrid](IConsoleVariable* Setting, int32 Value)
            {
                if (!Setting) return;
                if (!bUseGrid)
                    Setting->Unset(ECVF_SetByGameOverride, RecTag);
                else if (Setting->GetInt() != Value && (Setting->GetFlags() & ECVF_SetByMask) < ECVF_SetByGameOverride)
                    Setting->Set(Value, ECVF_SetByGameOverride, RecTag);
            };
            Apply(Grid, 1);
            auto& Console = IConsoleManager::Get();
            for (const TCHAR* Key : {TEXT("r.VolumetricFog"), TEXT("r.TranslucencyLightingVolume"),
                TEXT("r.SSR.Quality"), TEXT("r.DistanceFieldShadowing"), TEXT("r.DistanceFieldAO"),
                TEXT("r.LightShaftQuality"), TEXT("r.LensFlareQuality"), TEXT("r.MotionBlurQuality"),
                TEXT("r.DepthOfFieldQuality"), TEXT("r.RefractionQuality")})
                Apply(Console.FindConsoleVariable(Key), 0);
            auto* Bloom = Console.FindConsoleVariable(TEXT("r.BloomQuality"));
            if (!bUseGrid || (Bloom && Bloom->GetInt() > 3)) Apply(Bloom, 3);
            Apply(Console.FindConsoleVariable(TEXT("r.SSS.HalfRes")), 1);
        }
    }
    // Deck 8/9 windows run along the outboard side. Restore planetary
    // passes before the player turns towards the glass or exits the room.
    const auto& ShipFrame = GetComponentTransform();
    const bool bOperations = bDenseInterior && Eye && IsInsideOperations(ShipFrame.InverseTransformPosition(*Eye));
    // Operations has no exterior view. Keep planetary passes on for the
    // bridge and all outboard observation areas.
    const bool bCore = bDenseInterior && Eye && IsCoreAisle(ShipFrame.InverseTransformPosition(*Eye));
    const bool bInteriorView = bUseGrid && (bOperations || bCore || (bRecRoom && GetWorld()->GetFirstPlayerController() && [&]()
    {
        FVector Camera;
        FRotator Rotation;
        GetWorld()->GetFirstPlayerController()->GetPlayerViewPoint(Camera, Rotation);
        const double Side = ShipFrame.InverseTransformPosition(Camera).Y;
        const double Facing = ShipFrame.InverseTransformVectorNoScale(Rotation.Vector()).Y;
        return FMath::Abs(Side) < 19100. && Facing * FMath::Sign(Side) < .15;
    }()));
    if (bInteriorView != bRecInteriorView)
    {
        bRecInteriorView = bInteriorView;
        static const FName SkyTag(TEXT("SSWOrionRecSky"));
        for (const TCHAR* Key : {TEXT("r.VolumetricCloud"), TEXT("r.SkyAtmosphere"), TEXT("r.Water.SingleLayer")})
        {
            auto* Setting = IConsoleManager::Get().FindConsoleVariable(Key);
            if (!Setting) continue;
            if (!bInteriorView) Setting->Unset(ECVF_SetByGameOverride, SkyTag);
            else if (Setting->GetInt() && (Setting->GetFlags() & ECVF_SetByMask) < ECVF_SetByGameOverride)
                Setting->Set(0, ECVF_SetByGameOverride, SkyTag);
        }
    }
    const bool bDirectOnly = Eye != nullptr;
    // Single-camera enclosed spaces use direct light. Keep the
    // previous scalability setting and respect higher-priority console edits.
    static int32 ActiveSpines = 0;
    static const FName SpineTag(TEXT("SSWOrionSpine"));
    static auto* Indirect = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
    // Reflections alone keep Lumen scene updates alive in direct-lit corridors.
    static auto* Reflections = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
    const bool bDirectChanged = bSpineLighting != bDirectOnly;
    if (bDirectChanged)
    {
        bSpineLighting = bDirectOnly;
        const bool bTransition = bDirectOnly ? ++ActiveSpines == 1 : --ActiveSpines == 0;
        if (bTransition)
        {
            for (auto* Setting : {Indirect, Reflections})
            {
                if (!Setting) continue;
                if (!bDirectOnly)
                    Setting->Unset(ECVF_SetByGameOverride, SpineTag);
                else if (Setting->GetInt() != 0 && (Setting->GetFlags() & ECVF_SetByMask) < ECVF_SetByGameOverride)
                    Setting->Set(0, ECVF_SetByGameOverride, SpineTag);
            }
        }
    }
    const auto Restore = [](ULocalLightComponent* Light)
    {
        Light->ComponentTags.Remove(TEXT("OrionSpineHidden"));
        Light->SetHiddenInGame(false);
    };
    if ((!Eye || bDirectChanged || bGridChanged) && NextLightDiscovery > 0.)
    {
        for (const auto& Weak : SuppressedLights)
            if (auto* Light = Weak.Get()) Restore(Light);
        SuppressedLights.Reset();
        SpineLightCache.Reset();
        NextLightDiscovery = 0.;
    }
    if (!Eye) return;

    const double Now = GetWorld()->GetTimeSeconds();
    if (Now >= NextLightDiscovery)
    {
        // Keep a weak list across movement samples. Newly streamed fixtures
        // and new arrivals are discovered without a per-frame world scan.
        NextLightDiscovery = Now + 2.;
        SpineLightCache.Reset();
        for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
            for (auto* Light : TInlineComponentArray<ULocalLightComponent*>(*It))
                if (Light && Light->IsRegistered() && !Light->ComponentHasTag(TEXT("OrionAxialLight")))
                    SpineLightCache.Add(Light);
        if (bRecRoom || bOperations)
            for (TActorIterator<AOrionOfficerQuarters> It(GetWorld()); It; ++It)
                for (auto* Light : TInlineComponentArray<ULocalLightComponent*>(*It))
                    if (Light && Light->IsRegistered()) SpineLightCache.Add(Light);
    }
    // Keep the far corner and doorway lit, even from the opposite end.
    const double Reach = bRecRoom ? 4200. : 2500.;
    const auto Outside = [&](const ULocalLightComponent& Light, double Margin)
    {
        const FVector Center = Light.GetComponentLocation();
        const double Radius = Margin + Light.AttenuationRadius;
        if (bOperations)
            return OperationsLightBounds.ComputeSquaredDistanceToPoint(ShipFrame.InverseTransformPosition(Center)) >
                FMath::Square(Radius / FMath::Max(1.e-6, ShipFrame.GetScale3D().GetAbsMin()));
        return FVector::DistSquared(Center, *Eye) > FMath::Square(Reach + Radius);
    };
    for (auto It = SuppressedLights.CreateIterator(); It; ++It)
    {
        auto* Light = It->Get();
        if (!Light) { It.RemoveCurrent(); continue; }
        if (!Outside(*Light, 0.))
        {
            Restore(Light);
            It.RemoveCurrent();
        }
    }
    for (const auto& Weak : SpineLightCache)
    {
        auto* Light = Weak.Get();
        if (!Light || !Light->IsVisible() || Light->bHiddenInGame || Light->Intensity <= 0.f) continue;
        if (Outside(*Light, 300.))
        {
            Light->ComponentTags.AddUnique(TEXT("OrionSpineHidden"));
            Light->SetHiddenInGame(true);
            SuppressedLights.Add(Weak);
        }
    }
}

void UOrionLaunchBayComponent::RefreshFixtureVisibility()
{
    UWorld* World = GetWorld();
    if (!World || !ActiveLayout || GetNetMode() == NM_DedicatedServer ||
        (InteriorLumenMeshes.IsEmpty() && BayLights.IsEmpty() && TransferDoorFloodlights.IsEmpty() && ReadyRoomBeaconSpots.IsEmpty()) ||
        !GetOwner() || GetOwner()->IsHidden())
    {
        RefreshSpineLighting(nullptr);
        return;
    }

    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_OrionFixtureVisibility);
    static TAutoConsoleVariable<int32> CullOffscreenFixtures(TEXT("ssw.Orion.CullOffscreenFixtures"), 1,
        TEXT("Disable Orion layout lights whose influence stays outside local camera views."));

    const FTransform Frame = GetComponentTransform();
    const double Scale = Frame.GetScale3D().GetAbsMax();
    struct FFixtureView
    {
        FVector Origin;
        FConvexVolume Frustum;
        bool bInsideCarrier = false;
        bool bForwardBridge = false;
        bool bDenseInterior = false;
        bool bOperations = false;
        FBox Compartment = FBox(ForceInit);
        bool bAftWatch = false;
        bool bInsideRecRoom = false;
        bool bPerspective = true;
        double LodFactor = 1.0;
    };
    TArray<FFixtureView, TInlineAllocator<2>> Views;
    if (CullOffscreenFixtures.GetValueOnGameThread() != 0)
    {
        UGameViewportClient* Viewport = World->GetGameViewport();
        if (Viewport && Viewport->Viewport)
        {
            for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
                if (const APlayerController* Controller = It->Get(); Controller && Controller->IsLocalController())
                    if (const ULocalPlayer* Local = Controller->GetLocalPlayer())
                    {
                        FSceneViewProjectionData Projection;
                        if (Local->GetProjectionData(Viewport->Viewport, Projection))
                        {
                            FFixtureView& View = Views.AddDefaulted_GetRef();
                            View.Origin = Projection.ViewOrigin;
                            View.bPerspective = Projection.IsPerspectiveProjection();
                            View.LodFactor = Controller->LocalPlayerCachedLODDistanceFactor;
                            const FVector LocalEye = Frame.InverseTransformPosition(View.Origin);
                            // Use ship-local bounds only inside rooms with solid decks.
                            // Keep a margin around the passage and the full light radius.
                            if (LocalEye.X >= 1600. && LocalEye.X <= 8100. &&
                                FMath::Abs(LocalEye.Y) <= 3200. && LocalEye.Z >= 14545. && LocalEye.Z <= 15300.)
                            {
                                    View.Compartment = FBox(FVector(1000.,-4700.,14400.), FVector(10500.,4700.,16350.));
                                View.bDenseInterior = true;
                            }
                            else if (IsInsideOperations(LocalEye))
                            {
                                View.Compartment = OperationsLightBounds;
                                View.bOperations = true;
                                View.bDenseInterior = true;
                            }
                            else if (LocalEye.X >= -59000. && LocalEye.X <= -31500. &&
                                FMath::Abs(LocalEye.Y) <= 3900. && LocalEye.Z >= 10900. && LocalEye.Z <= 11600.)
                            {
                                    View.Compartment = FBox(FVector(-64000.,-6800.,10800.), FVector(-28000.,6800.,12400.));
                                View.bDenseInterior = true;
                            }
                            else if (LocalEye.X >= 45200. && LocalEye.X <= 62300. &&
                                FMath::Abs(LocalEye.Y) >= 18000. && FMath::Abs(LocalEye.Y) <= 19600. &&
                                ((LocalEye.Z >= 2825. && LocalEye.Z <= 3340.) || (LocalEye.Z >= 1830. && LocalEye.Z <= 2340.)))
                            {
                                const double Mid = LocalEye.Y > 0. ? 18500. : -18500.;
                                const double Floor = LocalEye.Z >= 2825. ? 2825. : 1830.;
                                // D08/D09 have five solid 32 x 16 m rooms on each side.
                                // Keep the doorway and corridor lit. At the threshold retain
                                // the full passage view until the camera is back inside.
                                const double Y=FMath::Abs(LocalEye.Y);
                                if (LocalEye.X>=46400. && LocalEye.X<62400. && Y>18200. && Y<19500.)
                                {
                                    View.bInsideRecRoom = true;
                                    const double Left=46400.+3200.*FMath::FloorToDouble((LocalEye.X-46400.)/3200.);
                                    const double Side=LocalEye.Y>0. ? 1. : -1.;
                                    View.Compartment=FBox(FVector(Left-80.,Side*18500.-1100.,Floor-50.),
                                                          FVector(Left+3280.,Side*18500.+1100.,Floor+770.));
                                }
                                else
                                    View.Compartment = FBox(FVector(44000.,Mid-3000.,Floor-100.), FVector(65000.,Mid+3000.,Floor+850.));
                            }
                            View.bAftWatch = LocalEye.X >= -72500. && LocalEye.X <= -67700. &&
                                FMath::Abs(LocalEye.Y)<=5500. && LocalEye.Z>=19700. && LocalEye.Z<=20150.;
                            View.bForwardBridge = LocalEye.X >= 1600. && LocalEye.X <= 8000. &&
                                FMath::Abs(LocalEye.Y) <= 3900. && LocalEye.Z >= 16560. && LocalEye.Z <= 17890.;
                            // The forward bridge shares its footprint with Deck 1. Keep the
                            // observation deck and the sky outside the recreation-only overrides.
                            View.bDenseInterior |= View.bAftWatch || (View.bForwardBridge && LocalEye.Z < 17360.) ||
                                (LocalEye.Z <= 575. && IsUpperSpine(LocalEye.X, LocalEye.Y, LocalEye.Z));
                            View.bInsideCarrier = FMath::Abs(LocalEye.X) <= 112000.0 &&
                                FMath::Abs(LocalEye.Y) <= 38500.0 && LocalEye.Z >= -14200.0 && LocalEye.Z <= 28900.0;
                            GetViewFrustumBounds(View.Frustum, Projection.ComputeViewProjectionMatrix(), true);
                        }
                    }
        }
    }

    const bool bStream = World->IsGameWorld() && StreamFixtures.GetValueOnGameThread() != 0 &&
        CullOffscreenFixtures.GetValueOnGameThread() != 0;
    if (bStream && Views.IsEmpty() && World->GetGameViewport())
    {
        RefreshSpineLighting(nullptr);
        return;
    }

    // Limit the short light range to a single camera in the enclosed
    // spine or aft shop aisles. Hangars, exterior views and split-screen use normal ranges.
    static TAutoConsoleVariable<int32> SpineCull(TEXT("ssw.Orion.SpineLightCulling"), 1,
        TEXT("Cull distant ship lamps while viewing enclosed travelator or machine shop aisles."));
    static TAutoConsoleVariable<int32> AftShopCull(TEXT("ssw.Orion.AftShopLightCulling"), 1,
        TEXT("Use enclosed-corridor lighting inside the Deck 11 machine shop aisles."));
    bool bSpine = false;
    bool bInEngineering = false;
    if (bStream && Views.Num() == 1 && Views[0].bInsideCarrier && bWalkCollisionEnabled &&
        SpineCull.GetValueOnGameThread() != 0)
    {
        const FVector Eye = Frame.InverseTransformPosition(Views[0].Origin);
        if (ComponentHasTag(TEXT("OrionMainEngineering")))
        {
            const bool bHall = EngineHall.IsInsideOrOn(Eye);
            const bool bShaft = ServiceShaft.IsInsideOrOn(Eye);
            const bool bExit = ServiceExit.IsInsideOrOn(Eye) || ServiceCrossPassage.IsInsideOrOn(Eye);
            bInEngineering = bHall || bShaft || bExit;
            if (bInEngineering)
            {
                // Keep the level above visible at the throat, and include
                // the perpendicular passage before reaching the last turn.
                FBox& Area = Views[0].Compartment;
                Area = bHall || Eye.Z > -2780. ? EngineHall + ServiceShaft : ServiceShaft;
                if (Eye.Z < -4750.) Area += ServiceExit + ServiceCrossPassage;
            }
        }
        // Enclosed parking aisles use the same direct lighting as the adjoining shops.
        const double Y = FMath::Abs(Eye.Y);
        const bool bApron = Eye.X >= 54700. && Eye.X <= 66500. && Y >= 7000. && Y <= 10700.
            && Eye.Z >= -2035. && Eye.Z < -1080.;
        const bool bLowerParking = Eye.X >= -60500. && Eye.X <= -34000. && Y >= 13500. && Y <= 33500.
            && Eye.Z >= -5501. && Eye.Z < -3400.;
        const bool bEquipmentPassage = Eye.X >= 32200. && Eye.X <= 63500. && Y >= 5900. && Y <= 8550.
            && Eye.Z >= -655. && Eye.Z < -267.;
        bSpine = IsCoreAisle(Eye) || IsUpperSpine(Eye.X, Eye.Y, Eye.Z) || bEquipmentPassage || bApron || bLowerParking || IsWatchOrShop(Eye.X, Eye.Y, Eye.Z) ||
            (AftShopCull.GetValueOnGameThread() != 0 && IsEnclosedAftShop(Eye.X, Eye.Y, Eye.Z));
        for (const auto& Entry : DeckBeltCells)
        {
            const auto* Belt = Entry.Value.Get();
            if (!Belt) continue;
            const FVector P = Belt->GetActorTransform().InverseTransformPosition(Views[0].Origin);
            if (FMath::Abs(P.X) < 2300. && FMath::Abs(P.Y) < 285. && P.Z > -10. && P.Z < 310.)
            {
                bSpine = true;
                break;
            }
        }
    }
    const bool bRecRoom = bStream && Views.Num() == 1 && Views[0].bInsideRecRoom &&
        bWalkCollisionEnabled && !WatchEye.IsSet();
    // Batch dense rooms independently of the direct light policy.
    const bool bDenseInterior = bStream && Views.Num() == 1 && Views[0].bDenseInterior &&
        bWalkCollisionEnabled && !WatchEye.IsSet();
    const bool bOperations = bDenseInterior && Views[0].bOperations;
    const bool bUseDirect = bSpine || bInEngineering || bRecRoom || bOperations;
    RefreshSpineLighting(bUseDirect ? &Views[0].Origin : nullptr, bRecRoom, bDenseInterior);

    // Lumen scene membership is independent of the main view. Limit it to
    // on-screen interior geometry without touching visibility or collision.
    static TAutoConsoleVariable<int32> VisibleInterior(TEXT("ssw.Orion.VisibleInteriorLumen"), 1,
        TEXT("Limit interior indirect lighting to recently visible meshes aboard Orion."));
    const bool bCull = VisibleInterior.GetValueOnGameThread() != 0 && World->IsGameWorld() &&
        Views.ContainsByPredicate([](const FFixtureView& View) { return View.bInsideCarrier; });
    // While direct lighting is active, keep the existing Lumen membership
    // stable. Resume normal visibility updates on exit, including restoration.
    static const auto* DiffuseGI = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.DiffuseIndirect.Allow"));
    static const auto* ReflectedGI = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.Reflections.Allow"));
    const bool bIdleLumen = (bRecRoom || (bUseDirect && bDenseInterior)) && bCull && bCullingInteriorLumen && DiffuseGI && ReflectedGI &&
        !DiffuseGI->GetInt() && !ReflectedGI->GetInt();
    if (!bIdleLumen && (bCull || bCullingInteriorLumen))
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_OrionVisibleLumen);
        int32 Contributors = 0;
        const double Now = World->GetTimeSeconds();
        for (int32 Index = InteriorLumenMeshes.Num() - 1; Index >= 0; --Index)
        {
            UStaticMeshComponent* Mesh = InteriorLumenMeshes[Index].Get();
            if (!Mesh)
            {
                InteriorLumenMeshes.RemoveAtSwap(Index, 1, EAllowShrinking::No);
                continue;
            }
            // A short grace period avoids rebuilding the proxy on every
            // occlusion query change. A visible instance keeps its whole batch.
            const double Last = Mesh->GetLastRenderTimeOnScreen();
            const bool bContributes = !bCull || (Mesh->IsVisible() && !Mesh->bHiddenInGame &&
                Now - Last < .45 && Views.ContainsByPredicate([Mesh](const FFixtureView& View)
                {
                    return View.Frustum.IntersectBox(Mesh->Bounds.Origin, Mesh->Bounds.BoxExtent + FVector(50.));
                }));
            Contributors += bContributes ? 1 : 0;
            if (Mesh->bAffectDynamicIndirectLighting != bContributes)
                Mesh->SetAffectDynamicIndirectLighting(bContributes);
        }
        if (bCull != bCullingInteriorLumen)
        {
            SetDeckCaptureBudget(bCull);
            UE_LOG(LogTemp, Display, TEXT("Orion indirect lighting enabled on %d of %d interior components"), Contributors, InteriorLumenMeshes.Num());
        }
        bCullingInteriorLumen = bCull;
    }

    static const IConsoleVariable* MinimumScreenRadius = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MinScreenRadiusForLights"));
    const double ScreenRadius = MinimumScreenRadius ? MinimumScreenRadius->GetFloat() : 0.0;
    const auto CullSpotlight = [&Views, ScreenRadius](USpotLightComponent* Light)
    {
        if (!IsValid(Light)) return;
        const FVector Centre = Light->GetComponentLocation();
        const double Radius = FMath::Max(1.0, static_cast<double>(Light->AttenuationRadius));
        const bool bInView = Views.IsEmpty() || Views.ContainsByPredicate([&](const FFixtureView& View)
        {
            const double DistanceSquared = FVector::DistSquared(View.Origin, Centre);
            if (DistanceSquared <= FMath::Square(Radius + 500.)) return true;
            if (!View.Frustum.IntersectSphere(Centre, Radius + 500.)) return false;
            // Leave headroom around the renderer's local-light draw range.
            const double ScreenFactor = FMath::Min(.0002, ScreenRadius / Radius) * View.LodFactor;
            return !View.bPerspective || DistanceSquared * FMath::Square(ScreenFactor) < 1.44;
        });
        if (Light->bHiddenInGame == bInView) Light->SetHiddenInGame(!bInView);
    };
    for (USpotLightComponent* Light : TransferDoorFloodlights) CullSpotlight(Light);
    for (USpotLightComponent* Light : ReadyRoomBeaconSpots) CullSpotlight(Light);
    if (!bWalkCollisionEnabled) return;

    // Reuse a small number of lights and projections as the camera moves.
    // Each threshold owns two inward-facing recessed lights and a split band.
    int32 Used=0;
    for (const FVector& Threshold : ParkingThresholds)
    {
        if (!Views.ContainsByPredicate([&](const FFixtureView& View)
            {
                const FVector D=Frame.InverseTransformPosition(View.Origin)-Threshold;
                return FMath::Abs(D.Z)<1150. && D.SizeSquared2D()<FMath::Square(4800.);
            })) continue;
        if (!ParkingKit.IsValidIndex(Used)) ParkingKit.AddDefaulted();
        USceneComponent* Kit=ParkingKit[Used].Get();
        if (!Kit)
        {
            Kit=NewObject<USceneComponent>(GetOwner());
            Kit->SetupAttachment(WalkInteriorAnchor);
            Kit->SetMobility(EComponentMobility::Movable);
            Kit->RegisterComponent();
            ParkingKit[Used]=Kit;
            for (double Side : {-1.,1.})
            {
                for (bool Edge : {false,true})
                {
                    auto* Band=NewObject<UDecalComponent>(GetOwner());
                    Band->SetupAttachment(Kit);
                    Band->SetRelativeLocationAndRotation(Edge ? FVector(Side*1400.,710.,0.) : FVector(Side*918.,0.,0.),
                        FRotator(-90.,Edge ? 0. : 90.,0.));
                    Band->DecalSize=FVector(4.,Edge ? 590. : 465.,24.);
                    Band->SetDecalMaterial(ParkingCaution);
                    Band->SetFadeScreenSize(.002f);
                    Band->RegisterComponent();
                }
                if (auto* Lamp = LoadObject<UStaticMesh>(nullptr,TEXT("/Game/Models/Orion/LaunchBay/SM_OrionDeckLens.SM_OrionDeckLens")))
                {
                    auto* Lens = NewObject<UStaticMeshComponent>(GetOwner());
                    Lens->SetupAttachment(Kit);
                    Lens->SetMobility(EComponentMobility::Movable);
                    Lens->SetStaticMesh(Lamp);
                    Lens->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                    Lens->SetGenerateOverlapEvents(false);
                    Lens->SetCanEverAffectNavigation(false);
                    Lens->SetCastShadow(false);
                    Lens->SetRelativeLocation(FVector(Side*630.,38.,0.));
                    Lens->RegisterComponent();
                }
                auto* Up=NewObject<USpotLightComponent>(GetOwner());
                Up->SetupAttachment(Kit);
                Up->SetMobility(EComponentMobility::Movable);
                Up->SetRelativeLocationAndRotation(FVector(Side*630.,38.,6.),FVector(-Side*420.,1080.,300.).Rotation());
                Up->SetIntensityUnits(ELightUnits::Lumens);
                Up->SetLightColor(FLinearColor(.16f,.52f,1.f),false);
                Up->SetIntensity(8500.f);
                Up->SetInnerConeAngle(13.f);
                Up->SetOuterConeAngle(29.f);
                Up->SetSourceRadius(12.f);
                Up->SetSpecularScale(.12f);
                Up->SetAttenuationRadius(2000.f*Scale);
                Up->SetCastShadows(false);
                Up->SetIndirectLightingIntensity(0.f);
                Up->RegisterComponent();
            }
        }
        Kit->SetRelativeLocationAndRotation(Threshold,FRotator(0.,Threshold.Y<0. ? 180. : 0.,0.));
        if (!Kit->IsVisible()) Kit->SetVisibility(true,true);
        ++Used;
    }
    for (int32 I=Used;I<ParkingKit.Num();++I)
        if (auto* Kit=ParkingKit[I].Get(); Kit && Kit->IsVisible()) Kit->SetVisibility(false,true);

    const double Now = World->GetTimeSeconds();
    int32 ActiveCount = 0;
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
    {
        const FOrionLaunchLight& Fixture = ActiveLayout->Lights[Index];
        // Reject unallocated lights in ship space before transforming into
        // the galaxy frame. Live lights still pass through expiry below.
        if (bStream && Views.Num()==1 && Views[0].Compartment.IsValid && !BayLights[Index] &&
            Views[0].Compartment.ComputeSquaredDistanceToPoint(Fixture.Position) >
                FMath::Square(double(AuthoredLightRadii[Index])))
            continue;
        const FVector Center = Frame.TransformPosition(Fixture.Position);
        const double Radius = AuthoredLightRadii[Index] * Scale;
        const FVector& P = Fixture.Position;
        const bool bOpenBay = IsLaunchBayFixture(Fixture) ||
            (P.X >= -61000.0 && P.X <= -42000.0 && FMath::Abs(FMath::Abs(P.Y) - 25937.4) <= 7000.0 &&
                P.Z >= LaunchDeckHeight && P.Z <= LaunchDeckHeight + 3300.0);
        const bool bInView = Views.IsEmpty() || Views.ContainsByPredicate([&](const FFixtureView& View)
        {
            const double DistanceSq = FVector::DistSquared(View.Origin, Center);
            if (bStream && View.bOperations && OperationsLightBounds.ComputeSquaredDistanceToPoint(P) >
                FMath::Square(double(AuthoredLightRadii[Index]))) return false;
            // The gallery and lower bridge see one another. Reject lights whose entire
            // influence is beyond both levels, leaving the window view and GI intact.
            if (bStream && View.Compartment.IsValid &&
                View.Compartment.ComputeSquaredDistanceToPoint(P) > FMath::Square(double(AuthoredLightRadii[Index])))
                return false;
            if (bStream && View.bAftWatch)
            {
                // Enclosed watch corridors. Preserve fixtures overlapping doors and approaches.
                static const FBox Watch(FVector(-74400.,-7100.,19500.),FVector(-65800.,7100.,20400.));
                if (Watch.ComputeSquaredDistanceToPoint(P)>FMath::Square(double(AuthoredLightRadii[Index])))
                    return false;
            }
            if (bStream && View.bForwardBridge)
            {
                static const FBox CommandSpace(FVector(1300., -4150., 16500.), FVector(8900., 4150., 18000.));
                if (CommandSpace.ComputeSquaredDistanceToPoint(P) > FMath::Square(double(AuthoredLightRadii[Index])))
                    return false;
            }
            // The bay has long sight lines unlike the axial spine. Preserve
            // visible lights along the far bulkhead and near the stair exit.
            if (bSpine && !bInEngineering && DistanceSq > FMath::Square(Radius + 2800.))
            {
                // Keep the visible run ahead lit, without waking neighbouring rooms.
                if (DistanceSq>FMath::Square(12000.*Scale) || !IsSpineMain(Fixture)) return false;
                const FVector LocalEye=Frame.InverseTransformPosition(View.Origin);
                if (FMath::Abs(LocalEye.Y)>300. || FMath::Abs(LocalEye.Z-P.Z)>220.) return false;
            }
            if (DistanceSq <= FMath::Square(Radius + 1600.0))
                return true;
            if (bStream && ((!View.bInsideCarrier && !bOpenBay) ||
                DistanceSq > FMath::Square(Radius + (bOpenBay ? 45000.0 : 18000.0) * Scale)))
                return false;
            return View.Frustum.IntersectSphere(Center, Radius + 500.0);
        });

        if (!bStream || bInView)
        {
            UPointLightComponent* Light = AcquireFixtureLight(Index);
            if (Light->bHiddenInGame == bInView)
                Light->SetHiddenInGame(!bInView);
            FixtureKeepUntil[Index] = Now + 1.5;
        }
        else if (UPointLightComponent* Light = BayLights[Index])
        {
            const TWeakObjectPtr<AOrionOfficerQuarters>* Cabin = FixtureCabins.Find(Index);
            if (FixtureKeepUntil[Index] <= Now && !(Cabin && Cabin->IsValid()))
            {
                Light->DestroyComponent();
                BayLights[Index] = nullptr;
                FixtureCabins.Remove(Index);
            }
            else if (!Light->bHiddenInGame)
                Light->SetHiddenInGame(true);
        }
        ActiveCount += BayLights[Index] != nullptr;
    }

    if (!bReportedFixtureVisibility && ActiveCount < BayLights.Num())
    {
        bReportedFixtureVisibility = true;
        UE_LOG(LogTemp, Display, TEXT("[OrionFixtureVisibility] Instantiated %d of %d layout point lights"),
            ActiveCount, BayLights.Num());
    }
}

void UOrionLaunchBayComponent::RefreshWalkCollision()
{
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || WalkCollisionParts.IsEmpty())
        return;

    const FTransform Frame = GetComponentTransform();
    bool bWalkingNearby = false;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* Controller = It->Get();
        const ACharacter* Walker = Controller ? Cast<ACharacter>(Controller->GetPawn()) : nullptr;
        if (!Walker || Walker->IsHidden())
            continue;
        const FVector Point = Frame.InverseTransformPosition(Walker->GetActorLocation());
        if (FMath::Abs(Point.X) < 114000.0 && FMath::Abs(Point.Y) < 40000.0 &&
            Point.Z > -16000.0 && Point.Z < 31000.0)
        {
            bWalkingNearby = true;
            break;
        }
    }

    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    const bool bFlight = Pilot && Simulation->IsActive() &&
        Pilot->GetFlightPhase() >= EOPSMode::ACTIVE;
    const bool bEnable = bWalkingNearby || !bFlight;
    if (bEnable == bWalkCollisionEnabled)
        return;

    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_OrionWalkCollisionTransition);
    bWalkCollisionEnabled = bEnable;
    if (!bEnable)
    {
        TArray<AActor*> InteriorActors;
        for (AOrionOfficerQuarters* Room : OfficerRooms)
        {
            if (IsValid(Room))
            {
                InteriorActors.Add(Room);
                Room->GetAttachedActors(InteriorActors, false, true);
            }
        }
        for (AActor* Actor : InteriorActors)
        {
            if (!IsValid(Actor))
                continue;
            SuspendedRoomActors.Add({Actor, Actor->GetActorEnableCollision(), Actor->IsHidden(), Actor->IsActorTickEnabled()});
            Actor->SetActorEnableCollision(false);
            Actor->SetActorHiddenInGame(true);
            Actor->SetActorTickEnabled(false);
        }
    }
    for (USceneComponent* Anchor : {WalkInteriorAnchor.Get(), RoomInteriorAnchor.Get()})
    {
        if (!Anchor)
            continue;
        if (bEnable)
        {
            Anchor->SetAbsolute(false, false, false);
            Anchor->SetRelativeTransform(FTransform::Identity);
        }
        else
        {
            const FTransform FrozenPose = Anchor->GetComponentTransform();
            Anchor->SetAbsolute(true, true, true);
            Anchor->SetWorldTransform(FrozenPose);
        }
    }
    if (WalkInteriorAnchor)
        WalkInteriorAnchor->SetHiddenInGame(!bEnable, true);
    if (bEnable)
    {
        for (const FSuspendedRoomActor& Entry : SuspendedRoomActors)
        {
            if (AActor* Actor = Entry.Actor.Get())
            {
                Actor->SetActorEnableCollision(Entry.bCollisionEnabled);
                Actor->SetActorHiddenInGame(Entry.bHidden);
                Actor->SetActorTickEnabled(Entry.bTickEnabled);
            }
        }
        SuspendedRoomActors.Reset();
    }
    if (!bEnable) { WeldingObservers.Reset(); UpdateWelder(nullptr); }
    FTimerManager& Timers = World->GetTimerManager();
    for (const FTimerHandle Handle : {ChaseTimer, TerminalTimer, ReadyRoomBeaconTimer, AnnouncementTimer, AircraftBerthTimer})
    {
        if (bEnable)
            Timers.UnPauseTimer(Handle);
        else
            Timers.PauseTimer(Handle);
    }
    if (!bEnable)
        for (UPointLightComponent* Light : BayLights)
            if (Light)
                Light->SetHiddenInGame(true);
    for (UInstancedStaticMeshComponent* Part : WalkCollisionParts)
        if (IsValid(Part))
            Part->SetCollisionEnabled(bEnable ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
}

// A ship-local broad phase. Cell membership only changes when the interior
// streams in or out. Translating or rotating the carrier requires no reindex.
void UOrionLaunchBayComponent::RegisterDeckBelt(AOrionMovingWalkway& Belt)
{
    const FBox Zone = FBox(FVector(-1450., -132., -7.), FVector(1450., 132., 137.))
        .TransformBy(Belt.GetActorTransform().GetRelativeTransform(GetComponentTransform()));
    const FIntVector Min = DeckCell(Zone.Min), Max = DeckCell(Zone.Max);
    for (int32 X = Min.X; X <= Max.X; ++X)
        for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
            for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
            {
                const FIntVector Cell(X, Y, Z);
                for (auto It = DeckBeltCells.CreateKeyIterator(Cell); It; ++It)
                    if (!It.Value().IsValid()) It.RemoveCurrent();
                DeckBeltCells.AddUnique(Cell, TWeakObjectPtr<AOrionMovingWalkway>(&Belt));
            }
}

FVector UOrionLaunchBayComponent::DeckCarryAt(const FVector& WorldPosition, float Seconds) const
{
    const FIntVector Cell = DeckCell(GetComponentTransform().InverseTransformPosition(WorldPosition));
    for (auto It = DeckBeltCells.CreateConstKeyIterator(Cell); It; ++It)
        if (const auto* Belt = It.Value().Get())
        {
            const FVector Step = Belt->GetRiderOffset(WorldPosition, Seconds);
            if (!Step.IsNearlyZero()) return Step;
        }
    return FVector::ZeroVector;
}

void UOrionLaunchBayComponent::UpdateInteriorRooms()
{
    if (!ActiveLayout || !GetWorld())
        return;

    const bool bWasWalking = bWalkCollisionEnabled;
    RefreshWalkCollision();
    RefreshFixtureVisibility();
    if (!bWalkCollisionEnabled && !bWasWalking)
        return;

    TArray<FVector> LocalWalkers;
    bool bNearGropos = false;
    TSet<int32> Needed;
    TSet<FIntVector> NeededSections;
    const auto RequestRooms = [&](const FVector& Point)
    {
        bNearGropos |= FMath::Abs(Point.X + 72700.0) < 8500.0
            && FMath::Abs(Point.Y) < 6500.0 && FMath::Abs(Point.Z - 3800.0) < 420.0;
        const FIntPoint Cell = InteriorCell(Point);
        const int32 MinZ = FMath::FloorToInt32((Point.Z - InteriorPreloadHeight) / InteriorVerticalSectionSize);
        const int32 MaxZ = FMath::FloorToInt32((Point.Z + InteriorPreloadHeight) / InteriorVerticalSectionSize);
        const int32 CenterLane = Point.Y < -600. ? -1 : Point.Y > 600. ? 1 : 0;
        for (const FOrionRoomFrameSlice& Slice : ActiveLayout->InteriorFrameSlices)
        {
            if (Slice.HeightIndex < MinZ || Slice.HeightIndex > MaxZ)
                continue;
            const int32 Frame = Algo::UpperBound(Slice.FrameBoundaries, Point.X);
            for (int32 X = -1; X <= 1; ++X)
                for (int32 Y = -1; Y <= 1; ++Y)
                {
                    const FIntVector Key(Frame + X, CenterLane + Y, Slice.HeightIndex);
                    if (InteriorSections.Contains(Key))
                        NeededSections.Add(Key);
                }
        }
        for (int32 X = -1; X <= 1; ++X)
        {
            for (int32 Y = -1; Y <= 1; ++Y)
            {
                if (const TArray<int32>* Indices = InteriorRoomCells.Find(Cell + FIntPoint(X, Y)))
                {
                    for (const int32 Index : *Indices)
                    {
                        const auto& Room = ActiveLayout->OfficerQuarters[Index];
                        if (FMath::Abs(Room.Transform.GetLocation().Z - Point.Z) < InteriorPreloadHeight)
                            Needed.Add(Index);
                    }
                }
            }
        }
    };
    for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
    {
        const APlayerController* Controller = It->Get();
        const ACharacter* Walker = Controller && Controller->IsLocalController()
            ? Cast<ACharacter>(Controller->GetPawn()) : nullptr;
        if (!Walker) continue;
        const FVector Point = GetComponentTransform().InverseTransformPosition(Walker->GetActorLocation());
        if (bWalkCollisionEnabled) LocalWalkers.Add(Point);
        RequestRooms(Point);
    }
    // Remote observation must never move crew, enable walkways or request collision as a walker.
    if (WatchEye.IsSet()) RequestRooms(WatchEye.GetValue());

    WeldingObservers = LocalWalkers;
    OrionDutyCrew::UpdatePosts(WatchPosts, LocalWalkers, GetWorld()->GetTimeSeconds());
    AOrionMovingWalkway::RefreshSpines(*this, LocalWalkers, SpineWalkways);
    UpdateDeck07Gropos(bNearGropos);

    const double Now = GetWorld()->GetTimeSeconds();
    constexpr int32 MaxWarmSections = 16;
    while (!WarmSections.IsEmpty() && WarmSections[0].Expires <= Now)
        WarmSections.RemoveAt(0, 1, EAllowShrinking::No);

    for (const FIntVector& Key : NeededSections)
    {
        const auto& Asset = InteriorSections.FindChecked(Key);
        FActiveRoomSection& Section = ActiveInteriorSections.FindOrAdd(Key);
        if (!Section.Handle)
        {
            const int32 Cached = WarmSections.IndexOfByPredicate(
                [&Key](const FWarmSection& Entry) { return Entry.Key == Key; });
            if (Cached != INDEX_NONE)
            {
                Section.Handle = MoveTemp(WarmSections[Cached].Handle);
                WarmSections.RemoveAt(Cached, 1, EAllowShrinking::No);
                UE_LOG(LogTemp, Verbose, TEXT("[Orion] Reusing room section %s"), *Key.ToString());
            }
            else
                Section.Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Asset.ToSoftObjectPath());
        }
        if (Section.bQueued || !Section.Handle || !Section.Handle->HasLoadCompleted())
            continue;
        Section.bQueued = true;
        const auto* Loaded = Asset.Get();
        if (!Loaded)
        {
            UE_LOG(LogTemp, Warning, TEXT("[Orion] Failed to stream room section %s"), *Asset.ToString());
            continue;
        }
        Section.Rooms.SetNum(Loaded->Rooms.Num());
        for (int32 I = 0; I < Loaded->Rooms.Num(); ++I)
            Section.Pending.Add(I);
    }

    // Prefer the nearest doorway on this deck over finishing a distant frame.
    // Keep the old two-room ceiling, yielding after one expensive installation.
    int32 RemainingRoomInstalls = 2;
    const double Deadline = FPlatformTime::Seconds() + .002;
    while (RemainingRoomInstalls > 0 && !LocalWalkers.IsEmpty())
    {
        double BestScore = TNumericLimits<double>::Max();
        FActiveRoomSection* BestSection = nullptr;
        const UOrionRoomSection* BestAsset = nullptr;
        int32 BestSlot = INDEX_NONE;
        for (const auto& Key : NeededSections)
        {
            auto& Section = ActiveInteriorSections.FindChecked(Key);
            if (Section.Pending.IsEmpty()) continue;
            const auto* Loaded = InteriorSections.FindChecked(Key).Get();
            if (!Loaded) continue;
            for (int32 Slot = 0; Slot < Section.Pending.Num(); ++Slot)
            {
                const FVector Anchor = Loaded->Rooms[Section.Pending[Slot]].Transform.GetLocation();
                for (const FVector& Walker : LocalWalkers)
                {
                    const double Score = FVector::DistSquared2D(Anchor, Walker)
                        + FMath::Square(12. * FMath::Max(0., FMath::Abs(Walker.Z - Anchor.Z) - 140.));
                    if (Score < BestScore)
                    {
                        BestScore = Score;
                        BestSection = &Section;
                        BestAsset = Loaded;
                        BestSlot = Slot;
                    }
                }
            }
        }
        if (!BestSection) break;
        const int32 Index = BestSection->Pending[BestSlot];
        BestSection->Pending.RemoveAtSwap(BestSlot, 1, EAllowShrinking::No);
        BestSection->Rooms[Index] = InstallInteriorRoom(BestAsset->Rooms[Index]);
        --RemainingRoomInstalls;
        if (FPlatformTime::Seconds() >= Deadline)
        {
            RemainingRoomInstalls = 0;
            break;
        }
    }
    for (auto It = ActiveInteriorSections.CreateIterator(); It; ++It)
    {
        if (!NeededSections.Contains(It.Key()))
        {
            auto& Section = It.Value();
            if (Section.bQueued && Section.Handle && InteriorSections.FindChecked(It.Key()).Get())
            {
                if (WarmSections.Num() >= MaxWarmSections)
                    WarmSections.RemoveAt(0, 1, EAllowShrinking::No);
                WarmSections.Add(FWarmSection{It.Key(), MoveTemp(Section.Handle), Now + 60.});
            }
            ReleaseInteriorSection(Section);
            It.RemoveCurrent();
        }
    }

    for (const int32 Index : Needed)
    {
        if (RemainingRoomInstalls == 0)
            break;
        if (StreamedInteriorRooms.FindRef(Index).IsValid())
            continue;
        --RemainingRoomInstalls;
        if (auto* Room = InstallInteriorRoom(ActiveLayout->OfficerQuarters[Index]))
            StreamedInteriorRooms.Add(Index, Room);
    }

    for (auto It = StreamedInteriorRooms.CreateIterator(); It; ++It)
    {
        if (!Needed.Contains(It.Key()))
        {
            if (auto* Room = It.Value().Get())
                Room->Destroy();
            It.RemoveCurrent();
        }
    }
}

void UOrionLaunchBayComponent::UpdateDeck07Gropos(bool bNearby)
{
    if (!bNearby)
        return;

    for (int32 Index = 0; Index < ActiveLayout->Deck07GroposMaps.Num(); ++Index)
    {
        const FVector Origin(-73750.0, Index == 0 ? -1500.0 : 1500.0, 3800.0);
        const FTransform ShipPlacement = FTransform(Origin) * GetComponentTransform();
        ULevelStreamingDynamic* Stream = Deck07GroposStreams.FindRef(Index);
        if (!Deck07GroposStreams.Contains(Index))
        {
            bool bStarted = false;
            Stream = ULevelStreamingDynamic::LoadLevelInstanceBySoftObjectPtr(GetWorld(),
                ActiveLayout->Deck07GroposMaps[Index], ShipPlacement.GetTranslation(), ShipPlacement.Rotator(), bStarted);
            Deck07GroposStreams.Add(Index, bStarted ? Stream : nullptr);
        }

        ULevel* Level = Stream && Stream->IsLevelVisible() ? Stream->GetLoadedLevel() : nullptr;
        if (!Level || AttachedDeck07Gropos.Contains(Index))
            continue;

        for (AActor* Actor : Level->Actors)
        {
            USceneComponent* Root = IsValid(Actor) ? Actor->GetRootComponent() : nullptr;
            if (!Root || Actor->IsEditorOnly())
                continue;
            Root->SetMobility(EComponentMobility::Movable);
            const FTransform Local = Actor->GetActorTransform().GetRelativeTransform(Stream->LevelTransform);
            Actor->SetActorTransform(Local * ShipPlacement, false, nullptr, ETeleportType::TeleportPhysics);
            Actor->AttachToComponent(this, FAttachmentTransformRules::KeepWorldTransform);
            if (auto* Marine = Cast<ANpcPilotCharacter>(Actor))
                OrionDutyCrew::Dress(*Marine, true);
        }
        AttachedDeck07Gropos.Add(Index);
    }
}

bool UOrionLaunchBayComponent::IsDoorInteriorReady(const FVector& WorldSill, const FVector& WorldWalker) const
{
    if (!ActiveLayout || (InteriorSections.IsEmpty() && InteriorRoomCells.IsEmpty()))
        return true;
    const FVector Sill = GetComponentTransform().InverseTransformPosition(WorldSill);
    const FVector Walker = GetComponentTransform().InverseTransformPosition(WorldWalker);
    const auto* Rule = FOrionDoorRule::Find(Sill);
    if (!Rule || !Rule->IsEntry(Walker))
        return true;
    const FVector Anchor = Rule->Room;
    // Non-sectioned placements use the same installation budget.
    if (const auto* Indices = InteriorRoomCells.Find(InteriorCell(Anchor)))
    {
        for (int32 Index : *Indices)
        {
            if (ActiveLayout->OfficerQuarters[Index].Transform.GetLocation().Equals(Anchor, 2.))
            {
                const auto* Room = StreamedInteriorRooms.FindRef(Index).Get();
                if (!Room || !Room->HasPlacedFurnishings())
                    return false;
            }
        }
    }
    const int32 Height = FMath::FloorToInt32(Anchor.Z / InteriorVerticalSectionSize);
    for (const auto& Slice : ActiveLayout->InteriorFrameSlices)
    {
        if (Slice.HeightIndex != Height)
            continue;
        const int32 Lane = Anchor.Y < -600. ? -1 : Anchor.Y > 600. ? 1 : 0;
        const FIntVector Key(Algo::UpperBound(Slice.FrameBoundaries, Anchor.X), Lane, Height);
        const auto* Asset = InteriorSections.Find(Key);
        if (!Asset)
            break;
        const auto* Section = ActiveInteriorSections.Find(Key);
        if (!Section || !Section->Handle || !Section->Handle->HasLoadCompleted())
            return false;
        const auto* Loaded = Asset->Get();
        if (!Loaded)
            return false;
        for (int32 Index = 0; Index < Loaded->Rooms.Num(); ++Index)
        {
            const FVector Offset = Loaded->Rooms[Index].Transform.GetLocation() - Anchor;
            if (Offset.SizeSquared() > FMath::Square(2.))
                continue;
            if (!Section->Rooms.IsValidIndex(Index))
                return false;
            const auto* Room = Section->Rooms[Index].Get();
            if (!Room || !Room->HasPlacedFurnishings())
                return false;
        }
        break;
    }
    return true;
}

void UOrionLaunchBayComponent::ReleaseInteriorSection(FActiveRoomSection& Section)
{
    for (const auto& Entry : Section.Rooms)
        if (auto* Room = Entry.Get())
            Room->Destroy();
    if (Section.Handle && !Section.Handle->HasLoadCompleted())
        Section.Handle->CancelHandle();
    else if (Section.Handle)
        Section.Handle->ReleaseHandle();
    Section.Handle.Reset();
}

void UOrionLaunchBayComponent::PlayAmbientAnnouncement()
{
    if (!ActiveLayout)
        return;

    GetWorld()->GetTimerManager().SetTimer(AnnouncementTimer, this,
        &UOrionLaunchBayComponent::PlayAmbientAnnouncement, FMath::FRandRange(55.f, 130.f), false);

    const APlayerController* Player = GetWorld()->GetFirstPlayerController();
    const APawn* Pawn = Player && Player->IsLocalController() ? Player->GetPawn() : nullptr;
    if (!Pawn || !Pawn->ActorHasTag(TEXT("OrionReadyingPawn")))
        return;
    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    const Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
    if (!Carrier || Carrier->GetNativePresentation() != GetOwner())
        return;

    const bool bIsArchon = FCStringAnsi::Stricmp(Carrier->GetObserverName(), "Archon") == 0;
    // Mission playback owns the other station banks. Keep Archon on its dedicated voice.
    if (!bIsArchon) return;
    if (!ArchonAnnouncementBank)
        ArchonAnnouncementBank = LoadObject<UArchonAnnouncementBank>(nullptr,
            TEXT("/Game/Audio/Announcements/Archon/DA_ArchonAnnouncements.DA_ArchonAnnouncements"), nullptr, LOAD_NoWarn);

    const TArray<TObjectPtr<USoundBase>>& Clips = bIsArchon && ArchonAnnouncementBank && !ArchonAnnouncementBank->Clips.IsEmpty()
        ? ArchonAnnouncementBank->Clips : ActiveLayout->AmbientAnnouncements;

    if (AnnouncementOrder.IsEmpty())
    {
        for (int32 Index = 0; Index < Clips.Num(); ++Index)
            if (Clips[Index])
                AnnouncementOrder.Add(Index);
        for (int32 Index = AnnouncementOrder.Num() - 1; Index > 0; --Index)
            AnnouncementOrder.Swap(Index, FMath::RandRange(0, Index));
        if (AnnouncementOrder.Num() > 1 && AnnouncementOrder.Last() == LastAnnouncement)
            AnnouncementOrder.Swap(0, AnnouncementOrder.Num() - 1);
    }
    if (AnnouncementOrder.IsEmpty())
        return;
    LastAnnouncement = AnnouncementOrder.Pop(EAllowShrinking::No);
    if (Clips.IsValidIndex(LastAnnouncement))
        SSWAudioRouting::Play2D(this, Clips[LastAnnouncement], EStarshatterAudioChannel::Voice, .23f);
}

void UOrionLaunchBayComponent::UpdateDutyLighting(uint64)
{
    const UGameInstance* Game = GetWorld()->GetGameInstance();
    const UTimerSubsystem* Clock = Game ? Game->GetSubsystem<UTimerSubsystem>() : nullptr;
    if (!ActiveLayout || !Clock || ActiveLayout->Lights.Num() != BayLights.Num())
        return;
    const int32 Hour = Clock->GetUniverseDateTime().GetHour();
    FixtureDutyScale = Hour >= 6 && Hour < 18 ? 1.f : .55f;
    for (int32 Index = 0; Index < BayLights.Num(); ++Index)
    {
        const FOrionLaunchLight& Fixture = ActiveLayout->Lights[Index];
        const bool bFlightDeck = IsLaunchBayFixture(Fixture) && Fixture.Position.Z < LaunchDeckHeight + 1800.0;
        if (IsValid(BayLights[Index]) && !Fixture.bAlertLight && !bFlightDeck && !IsEngineeringWorkLight(Fixture.Position))
            BayLights[Index]->SetIntensity(LaunchFixtureLumens(Fixture, false) * FixtureDutyScale);
    }
}

void UOrionLaunchBayComponent::EndPlay(const EEndPlayReason::Type Reason)
{
    for (auto& Post : WatchPosts) Post.Release();
    WatchPosts.Reset();
    RefreshSpineLighting(nullptr);
    if (bCullingInteriorLumen)
    {
        SetDeckCaptureBudget(false);
        bCullingInteriorLumen = false;
    }
    InteriorLumenMeshes.Reset();
    DeckBeltCells.Reset();
    UpdateWelder(nullptr);
    GetWorld()->GetTimerManager().ClearTimer(AircraftBerthTimer);
    for (const auto& Entry : ParkedAircraft)
        if (IsValid(Entry.Value))
            RemoveParkedAirframe(Entry.Value);
    ParkedAircraft.Reset();
    if (UGameInstance* Game = GetWorld()->GetGameInstance())
        if (UTimerSubsystem* Clock = Game->GetSubsystem<UTimerSubsystem>())
            Clock->OnUniverseHour.RemoveAll(this);
    for (const auto& Entry : Corridors)
        if (IsValid(Entry.Value))
            Entry.Value->Destroy();
    Corridors.Reset();
    for (AOrionMovingWalkway* Walkway : Deck11MovingWalkways)
        if (IsValid(Walkway))
            Walkway->Destroy();
    Deck11MovingWalkways.Reset();
    for (const auto& Pair : SpineWalkways)
        if (auto* Walkway = Pair.Value.Get()) Walkway->Destroy();
    SpineWalkways.Reset();
    GetWorld()->GetTimerManager().ClearTimer(InteriorRoomTimer);
    for (const auto& Entry : Deck07GroposStreams)
        if (IsValid(Entry.Value))
            Entry.Value->SetIsRequestingUnloadAndRemoval(true);
    Deck07GroposStreams.Reset();
    AttachedDeck07Gropos.Reset();
    GetWorld()->GetTimerManager().ClearTimer(AnnouncementTimer);
    for (const auto& Entry : StreamedInteriorRooms)
        if (auto* Room = Entry.Value.Get())
            Room->Destroy();
    StreamedInteriorRooms.Reset();
    for (auto& Entry : ActiveInteriorSections)
        ReleaseInteriorSection(Entry.Value);
    ActiveInteriorSections.Reset();
    WarmSections.Reset();
    for (AOrionOfficerQuarters* Room : OfficerRooms)
        if (IsValid(Room))
            Room->Destroy();
    OfficerRooms.Reset();
    GetWorld()->GetTimerManager().ClearTimer(ChaseTimer);
    GetWorld()->GetTimerManager().ClearTimer(ReadyRoomBeaconTimer);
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
    for (const auto& Entry : BerthKeypads)
        if (IsValid(Entry.Value))
            Entry.Value->Destroy();
    BerthKeypads.Reset();
    Super::EndPlay(Reason);
}
