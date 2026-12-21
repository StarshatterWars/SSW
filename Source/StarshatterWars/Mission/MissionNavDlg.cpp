/*  Project Starshatter Wars
    Fractal Dev Studios LLC
    Copyright (c) 2025-2026. All Rights Reserved.

    ORIGINAL SYSTEM
    ===============
    Starshatter 4.5 (Destroyer Studios)

    SUBSYSTEM:    Stars.exe (Unreal Port)
    FILE:         MissionNavDlg.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    UMissionNavDlg
*/

#include "MissionNavDlg.h"
#include "PilotChart.h"
#include "FlightEditAccess.h"
#include "FighterHUDDetails.h"
#include "Game.h"
#include "Sim.h"
#include "Ship.h"
#include "Sensor.h"
#include "SimContact.h"
#include "SimRegion.h"
#include "SimElement.h"
#include "Instruction.h"
#include "Templates/UnrealTemplate.h"

#include "MissionBriefingDlg.h"
#include "MissionPlanner.h"
#include "MenuButton.h"
#include "MissionNavObjectListObject.h"
#include "MissionNavObjectListView.h"
#include "MissionNavObjectLVElement.h"

#include "GalaxyMapPanel.h"
#include "GalaxyTrafficSubsystem.h"
#include "SectorMapPanel.h"
#include "SSWRuntimeSubsystem.h"
#include "SystemMapPanel.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystemRegistry.h"

#include "ShipDesign.h"

#include "MissionUIStyle.h"
#include "FormattingUtils.h"
#include "CombatGroupRegistry.h"
#include "CombatGroup.h"

#include "Campaign.h"
#include "MapView.h"
#include "Mission.h"
#include "MissionElement.h"
#include "MissionInfo.h"
#include "Orbital.h"
#include "OrbitalBody.h"
#include "OrbitalRegion.h"
#include "StarSystem.h"

#include "Algo/Reverse.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Button.h"
#include "Components/Image.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Containers/Queue.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"
#include "UObject/ConstructorHelpers.h"


FString UMissionNavDlg::NormalizeMissionElementName(const FString& InName) const
{
    FString Name = InName.TrimStartAndEnd();

    TArray<FString> Parts;
    Name.ParseIntoArray(Parts, TEXT(" "), true);

    // Strip leading ordinal token: "1st", "2nd", "3rd", "4th", etc.
    if (Parts.Num() > 0)
    {
        const FString First = Parts[0].ToLower();

        const bool bLooksOrdinal =
            First.EndsWith(TEXT("st")) ||
            First.EndsWith(TEXT("nd")) ||
            First.EndsWith(TEXT("rd")) ||
            First.EndsWith(TEXT("th"));

        bool bAllDigitsPrefix = true;
        for (int32 i = 0; i < First.Len(); ++i)
        {
            const TCHAR Ch = First[i];
            if (!FChar::IsDigit(Ch))
            {
                if (i >= First.Len() - 2)
                {
                    break;
                }

                bAllDigitsPrefix = false;
                break;
            }
        }

        if (bLooksOrdinal && bAllDigitsPrefix)
        {
            Parts.RemoveAt(0);
        }
    }

    // Strip common trailing container words
    static const TSet<FString> TrailingWords =
    {
        TEXT("station"),
        TEXT("starbase"),
        TEXT("battery"),
        TEXT("minefield"),
        TEXT("squadron"),
        TEXT("wing"),
        TEXT("group")
    };

    while (Parts.Num() > 0)
    {
        const FString Last = Parts.Last().ToLower();
        if (TrailingWords.Contains(Last))
        {
            Parts.RemoveAt(Parts.Num() - 1);
        }
        else
        {
            break;
        }
    }

    return FString::Join(Parts, TEXT(" ")).TrimStartAndEnd();
}

UMissionNavDlg::UMissionNavDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    static ConstructorHelpers::FObjectFinder<UTexture2D> PanelTexObj(
        TEXT("/Game/UI/Panel.Panel"));

    if (PanelTexObj.Succeeded())
    {
        RightPanelBackgroundTexture = PanelTexObj.Object;
    }
}

void UMissionNavDlg::SetParentDlg(UMissionBriefingDlg* InParentDlg)
{
    ParentDlg = InParentDlg;
}

Mission* UMissionNavDlg::ResolveMission() const
{
    if(bInMissionNavigation){auto* S=Sim::GetSim();return S?S->GetMission():nullptr;}
    return ParentDlg ? ParentDlg->GetMissionPtr() : nullptr;
}

UStarshatterEnvironmentSubsystem* UMissionNavDlg::GetEnvironmentSubsystem() const
{
    UGameInstance* GI = GetGameInstance();
    if (!GI)
    {
        return nullptr;
    }

    return GI->GetSubsystem<UStarshatterEnvironmentSubsystem>();
}

StarSystem* UMissionNavDlg::FindRuntimeSystemByName(const FString& InSystemName) const
{
    if (InSystemName.IsEmpty())
    {
        return nullptr;
    }

    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        return nullptr;
    }

    for (StarSystem* Sys : Env->GetRuntimeStarSystems())
    {
        if (!Sys)
        {
            continue;
        }

        if (InSystemName.Equals(ANSI_TO_TCHAR(Sys->GetName()), ESearchCase::IgnoreCase))
        {
            return Sys;
        }
    }

    return nullptr;
}

TArray<FString> UMissionNavDlg::GetRuntimeLinkedSystemNames(StarSystem* InSystem) const
{
    TArray<FString> Result;

    if (!InSystem)
    {
        return Result;
    }

    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        return Result;
    }

    for (StarSystem* Candidate : Env->GetRuntimeStarSystems())
    {
        if (!Candidate || Candidate == InSystem)
        {
            continue;
        }

        if (InSystem->HasLinkTo(Candidate))
        {
            Result.Add(ANSI_TO_TCHAR(Candidate->GetName()));
        }
    }

    Result.Sort();
    return Result;
}

void UMissionNavDlg::NativeConstruct()
{
    Super::NativeConstruct();

    if (bInMissionNavigation)
    {
        CurrentNavMode = EMissionNavMode::SECTOR;
        CurrentFilterMode = EMissionNavFilterMode::STARSHIP;
        if (!MenuButtonClass) MenuButtonClass = LoadClass<UMenuButton>(nullptr,
            TEXT("/Game/Screens/Operations/WB_MenuButton.WB_MenuButton_C"));
        if (auto* S = Sim::GetSim())
        {
            S->OnMissionUnloading.Remove(MissionUnloadHandle);
            MissionUnloadHandle = S->OnMissionUnloading.AddUObject(this, &UMissionNavDlg::ClearLiveNavigation);
        }
    }
    ensureMsgf(RuntimeHost, TEXT("MissionNavDlg: RuntimeHost is not bound"));

    if (!ObjectListEntryWidgetClass)
    {
        UClass* RowWidgetClass = LoadClass<UUserWidget>(
            nullptr,
            TEXT("/Game/Screens/Mission/WBP_MissionNavObjectRow.WBP_MissionNavObjectRow_C"));

        if (RowWidgetClass)
        {
            ObjectListEntryWidgetClass = RowWidgetClass;
        }
        else
        {
            ObjectListEntryWidgetClass = UMissionNavObjectLVElement::StaticClass();
        }
    }

    BuildRuntimeLayout();
    BuildNavModeButtons();
    ApplyBriefingPanelPresentation();
    if (bInMissionNavigation && SectorMapPanel)
    {
        SectorMapPanel->SetLiveNavigation(true);
        SectorMapPanel->OnLiveContactSelected.BindUObject(this, &UMissionNavDlg::HandleLiveContactSelected);
        SectorMapPanel->OnRouteDrop.BindUObject(this, &UMissionNavDlg::DropNav);
        SectorMapPanel->OnLiveRouteClick.BindUObject(this, &UMissionNavDlg::HandleLiveRouteClick);
    }

    if (ZoomInButton)
    {
        ZoomInButton->OnClicked.RemoveAll(this);
        ZoomInButton->OnClicked.AddDynamic(this, &UMissionNavDlg::OnZoomInClicked);
    }

    if (ZoomOutButton)
    {
        ZoomOutButton->OnClicked.RemoveAll(this);
        ZoomOutButton->OnClicked.AddDynamic(this, &UMissionNavDlg::OnZoomOutClicked);
    }

    RefreshNavModeSelection();
    RefreshFilterSelection();
    SetNavMode(CurrentNavMode);
}

FReply UMissionNavDlg::NativeOnKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent)
{
    return Super::NativeOnKeyDown(InGeometry, InKeyEvent);
}

FReply UMissionNavDlg::NativeOnMouseWheel(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    const float WheelDelta = InMouseEvent.GetWheelDelta();

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] NativeOnMouseWheel Delta=%.3f Mode=%d"),
        WheelDelta,
        static_cast<int32>(CurrentNavMode));

    if (WheelDelta > 0.0f)
    {
        if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
        {
            GalaxyMapPanel->ZoomIn();
            return FReply::Handled();
        }
        else if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
        {
            SystemMapPanel->ZoomIn();
            return FReply::Handled();
        }
        else if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
        {
            SectorMapPanel->ZoomIn();
            return FReply::Handled();
        }
    }
    else if (WheelDelta < 0.0f)
    {
        if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
        {
            GalaxyMapPanel->ZoomOut();
            return FReply::Handled();
        }
        else if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
        {
            SystemMapPanel->ZoomOut();
            return FReply::Handled();
        }
        else if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
        {
            SectorMapPanel->ZoomOut();
            return FReply::Handled();
        }
    }

    return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

FReply UMissionNavDlg::NativeOnMouseButtonDown(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
    {
        return SectorMapPanel->NativeOnMouseButtonDown(SectorMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
    {
        return SystemMapPanel->NativeOnMouseButtonDown(SystemMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
    {
        return GalaxyMapPanel->NativeOnMouseButtonDown(GalaxyMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UMissionNavDlg::NativeOnMouseButtonUp(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
    {
        return SectorMapPanel->NativeOnMouseButtonUp(SectorMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
    {
        return SystemMapPanel->NativeOnMouseButtonUp(SystemMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
    {
        return GalaxyMapPanel->NativeOnMouseButtonUp(GalaxyMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply UMissionNavDlg::NativeOnMouseMove(
    const FGeometry& InGeometry,
    const FPointerEvent& InMouseEvent)
{
    if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
    {
        return SectorMapPanel->NativeOnMouseMove(SectorMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
    {
        return SystemMapPanel->NativeOnMouseMove(SystemMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
    {
        return GalaxyMapPanel->NativeOnMouseMove(GalaxyMapPanel->GetCachedGeometry(), InMouseEvent);
    }

    return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UMissionNavDlg::RefreshFromMission()
{
    const Mission* PreviousMission = MissionPtr; // compare only; previous mission may have unloaded
    const FString PreviousMissionSystem = CurrentMissionSystemName;
    MissionPtr = ResolveMission();
    if (bInMissionNavigation) { RefreshLiveNavigation(); SyncSubPanels(); RefreshObjectListPanel(); RefreshDetailPanel(); return; }

    UE_LOG(LogTemp, Log, TEXT("[MissionNavDlg] RefreshFromMission: MissionPtr=%p"), MissionPtr);

    if (MissionPtr)
    {
        const FString MissionRegion = FString(ANSI_TO_TCHAR(MissionPtr->GetRegion())).TrimStartAndEnd();

        UE_LOG(LogTemp, Log,
            TEXT("[MissionNavDlg] RefreshFromMission: MissionRegion='%s'"),
            *MissionRegion);
    }

    CurrentMissionSystemName.Empty();
    if (MissionPtr)
    {
        // Match the briefing header: the authored system name is authoritative.
        if (const char* AuthoredSystem = MissionPtr->GetSystem())
            CurrentMissionSystemName = FString(UTF8_TO_TCHAR(AuthoredSystem)).TrimStartAndEnd();
        if (CurrentMissionSystemName.IsEmpty() && MissionPtr->GetStarSystem())
            CurrentMissionSystemName = FString(UTF8_TO_TCHAR(MissionPtr->GetStarSystem()->GetName())).TrimStartAndEnd();
    }

    if (!MissionPtr || MissionPtr != PreviousMission || SelectedSystemName.IsEmpty() ||
        !CurrentMissionSystemName.Equals(PreviousMissionSystem, ESearchCase::IgnoreCase))
    {
        // A reused Navigation panel must start on this mission's system rather
        // than a system inspected during another mission. Same-mission browsing stays intact.
        SelectedSystemName = CurrentMissionSystemName;
    }

    SyncGalaxyMissionAndSelectionState();
    SyncSubPanels();

    if (SectorMapPanel)
    {
        SectorMapPanel->SetMission(bInMissionNavigation ? nullptr : MissionPtr);
    }

    RefreshObjectListPanel();
    RefreshDetailPanel();
}

void UMissionNavDlg::SyncGalaxyMissionAndSelectionState()
{
    if (!GalaxyMapPanel)
    {
        return;
    }

    GalaxyMapPanel->SetCurrentMissionSystem(CurrentMissionSystemName);
    GalaxyMapPanel->SetSelectedSystem(SelectedSystemName);

    TArray<FString> Route;

    if (!CurrentMissionSystemName.IsEmpty() &&
        !SelectedSystemName.IsEmpty() &&
        !CurrentMissionSystemName.Equals(SelectedSystemName, ESearchCase::IgnoreCase))
    {
        Route = FindShortestGalaxyRoute(CurrentMissionSystemName, SelectedSystemName);
    }

    GalaxyMapPanel->SetRoutePath(Route);
}

TArray<FNavigationDestination> UMissionNavDlg::GetChartDestinations() const
{
    TArray<FNavigationDestination> Found;
    auto* Instance=GetGameInstance();
    const auto* Catalog=Instance?Instance->GetSubsystem<UStarshatterEnvironmentSubsystem>():nullptr;
    if (!Catalog) return Found;
    for (StarSystem* System : Catalog->GetRuntimeStarSystems())
    {
        if (!System) continue;
        const FString Name=UTF8_TO_TCHAR(System->GetName());
        Found.Add({ENavigationDestinationKind::System,Name,Name,{}});
        TSet<const OrbitalBody*> VisitedBodies;
        auto AddBody = [&](auto&& Visit, OrbitalBody* Body) -> void
        {
            if (!Body || VisitedBodies.Contains(Body)) return;
            VisitedBodies.Add(Body);
            if (Body->GetType() == Orbital::PLANET || Body->GetType() == Orbital::MOON)
                Found.Add({ENavigationDestinationKind::Body, Name, UTF8_TO_TCHAR(Body->GetName()), {}});
            for (ListIter<OrbitalBody> Satellites = Body->Satellites(); ++Satellites;)
                Visit(Visit, Satellites.value());
        };
        for (ListIter<OrbitalBody> Bodies = System->GetBodies(); ++Bodies;)
            AddBody(AddBody, Bodies.value());
        for (ListIter<OrbitalRegion> Regions=System->GetAllRegions(); ++Regions;)
            if (const auto* Region=Regions.value())
            {
                const FString Sector=UTF8_TO_TCHAR(Region->GetName());
                Found.Add({ENavigationDestinationKind::Sector,Name,Sector,Sector});
            }
    }
    if (const auto* Traffic=Instance->GetSubsystem<UGalaxyTrafficSubsystem>())
        for (const auto& Pair : Traffic->GetChartEndpoints())
        {
            const auto& Station=Pair.Value;
            if (!Station.Station.IsNone() && Station.bPhysical)
                Found.Add({ENavigationDestinationKind::Station,Station.System.ToString(),
                    Station.Station.ToString(),Station.Region.ToString()});
        }
    Found.Sort([](const auto& A,const auto& B)
    {
        if (A.System!=B.System) return A.System<B.System;
        if (A.Kind!=B.Kind) return A.Kind<B.Kind;
        if (A.Name!=B.Name) return A.Name<B.Name;
        return A.Sector<B.Sector;
    });
    return Found;
}

FNavigationDestination UMissionNavDlg::GetChartSelection() const
{
    return ChartSelection.IsSet()?ChartSelection.GetValue():
        FNavigationDestination{ENavigationDestinationKind::System,SelectedSystemName,SelectedSystemName,{}};
}

void UMissionNavDlg::ReturnToGalaxyChart()
{
    if (IsLiveChart()) SetNavMode(EMissionNavMode::GALAXY);
}

bool UMissionNavDlg::EnterOrbitalChart(OrbitalBody& Body)
{
    if (!IsLiveChart()) return false;
    OrbitalRegion* Region = nullptr;
    for (ListIter<OrbitalRegion> Regions = Body.Regions(); ++Regions;)
    {
        if (!Regions.value()) continue;
        if (!Region) Region = Regions.value();
        if (LiveViewedSector == UTF8_TO_TCHAR(Regions.value()->GetName()))
        {
            Region = Regions.value();
            break;
        }
    }
    if (!Region) return false;
    const FString Sector = UTF8_TO_TCHAR(Region->GetName());
    BrowseDestination({ENavigationDestinationKind::Sector, SelectedSystemName, Sector, Sector});
    return true;
}

void UMissionNavDlg::ReturnToSystemChart()
{
    if (!IsLiveChart()) return;
    ChartSelection.Reset();
    SetNavMode(EMissionNavMode::SYSTEM);
}

void UMissionNavDlg::BrowseDestination(const FNavigationDestination& Destination)
{
    if (!IsLiveChart() || Destination.System.IsEmpty()) return;
    SelectedSystemName=Destination.System;
    LiveViewedSector=Destination.Sector;
    ChartSelection=Destination;
    SetNavMode(Destination.Sector.IsEmpty()?EMissionNavMode::SYSTEM:EMissionNavMode::SECTOR);
    if (Destination.Kind==ENavigationDestinationKind::Body && SystemMapPanel)
        SystemMapPanel->CenterOnBodyByName(Destination.Name);
    if (Destination.Kind==ENavigationDestinationKind::Station && SectorMapPanel)
        for (const auto& Contact : LiveContacts)
            if (Contact.Type==EMissionNavObjectType::Station && Contact.System==Destination.System &&
                Contact.Sector==Destination.Sector && Contact.Name==Destination.Name)
            {
                SectorMapPanel->SelectLiveContact(Contact.Id,true);
                break;
            }
}

bool UMissionNavDlg::CanEditFlightPlan() const
{
    auto* Simulation = Sim::GetSim();
    return IsLiveChart() && Simulation && FlightEditAccess::Live(Simulation->GetPlayerShip());
}

FText UMissionNavDlg::PlanRoute(const FNavigationDestination& Destination)
{
    auto* Simulation=Sim::GetSim();
    auto* Player=Simulation?Simulation->GetPlayerShip():nullptr;
    auto* Runtime=GetGameInstance()?GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>():nullptr;
    if (!IsLiveChart() || !Runtime || !Player || !Simulation->HasSimulationAuthority() ||
        Player->IsDead() || Player->IsDying() || !Player->GetRegion() || !Player->GetRegion()->GetSystem() ||
        Destination.System.IsEmpty())
        return INVTEXT("Route planning is unavailable.");

    if (!CanEditFlightPlan()) return INVTEXT("Only a qualified flight lead can change the route.");
    const FString Origin=UTF8_TO_TCHAR(Player->GetRegion()->GetSystem()->GetName());
    const auto Route=FindShortestGalaxyRoute(Origin,Destination.System);
    if (Route.IsEmpty())
        return FPilotChart(GetGameInstance()).Avoid.IsEmpty() ? INVTEXT("No jump route reaches this destination.") :
            INVTEXT("No route with current exclusions. Search ! to review avoided systems.");
    if (Route.Num()>1)
    {
        Runtime->SetSelectedJumpRoute(Route);
        return FText::Format(INVTEXT("{0} jumps to {1}. Final destination: {2}."),
            FText::AsNumber(Route.Num()-1),FText::FromString(Destination.System),FText::FromString(Destination.Name));
    }
    if (Destination.Sector.IsEmpty())
        return INVTEXT("Select a sector or station in this system.");
    auto* Region=Simulation->FindRegion(Destination.Sector);
    if (!Region || Region->GetSystem()!=Player->GetRegion()->GetSystem())
        return INVTEXT("This sector is charted, but its flight coordinates are unavailable in this mission.");

    Ship* Station=Destination.Kind==ENavigationDestinationKind::Station
        ? Simulation->FindShip(TCHAR_TO_UTF8(*Destination.Name),Region->GetName()) : nullptr;
    if (Destination.Kind==ENavigationDestinationKind::Station &&
        (!Station || Station->GetRegion()!=Region || Station->IsDead() || Station->IsDying()))
        return INVTEXT("The charted station is unavailable in this mission.");
    if (Player->GetElement() && Player->GetElementIndex()!=1)
        return INVTEXT("Only the flight lead can set the flight route.");

    FVector Point=FVector::ZeroVector;
    if (Station)
    {
        const FVector StandOff=Region==Player->GetRegion() ?
            (Player->GetLocation()-Station->GetLocation()).GetSafeNormal() : FVector::ForwardVector;
        Point=OtherHand(Station->GetLocation()+StandOff*FMath::Max(2500.0,Station->GetNavigationHullRadius()*2.0));
    }
    auto& Plan=Player->GetFlightPlan();
    for (int32 Index=Plan.size()-1; Index>=0; --Index)
        if (auto* Waypoint=Plan.at(Index);Waypoint && FCStringAnsi::Strcmp(Waypoint->GetTargetDesc(),"Chart route")==0)
            Player->DelNavPoint(Waypoint);
    auto* Waypoint=new Instruction(Region,Point);
    Waypoint->SetSpeed(500);
    Waypoint->SetTargetDesc("Chart route");
    Player->AddNavPoint(Waypoint);
    if (auto* Attached=Player->GetFlightPlan().remove(Waypoint))
        Player->GetFlightPlan().insert(Attached,0);
    Runtime->SetSelectedJumpRoute({});
    RefreshLiveNavigation();
    return FText::Format(INVTEXT("Flight waypoint set for {0}."),FText::FromString(Destination.Name));
}

void UMissionNavDlg::SyncSubPanels()
{
    FString SystemNameForPanels = SelectedSystemName;

    if (SystemNameForPanels.IsEmpty() && MissionPtr && MissionPtr->GetStarSystem())
    {
        SystemNameForPanels = FString(MissionPtr->GetStarSystem()->GetName());
    }

    if (SystemMapPanel)
    {
        SystemMapPanel->SetViewedSystemName(SystemNameForPanels);
    }

    if (SectorMapPanel)
    {
        SectorMapPanel->SetViewedSystemName(SystemNameForPanels);

        FString MissionRegionName;
        if (MissionPtr)
        {
            MissionRegionName = ANSI_TO_TCHAR(MissionPtr->GetRegion());
            MissionRegionName = MissionRegionName.TrimStartAndEnd();
        }

        if (bInMissionNavigation) MissionRegionName = LiveViewedSector;
        // Briefing remains locked to the authored region; live navigation can browse.
        SectorMapPanel->SetViewedSectorName(MissionRegionName);
        if (bInMissionNavigation) LiveViewedSector = SectorMapPanel->GetViewedSectorName();
        SectorMapPanel->SetMission(bInMissionNavigation ? nullptr : MissionPtr);
    }
}

TArray<FString> UMissionNavDlg::FindShortestGalaxyRoute(
    const FString& StartSystem,
    const FString& GoalSystem) const
{
    TArray<FString> EmptyRoute;

    if (StartSystem.IsEmpty() || GoalSystem.IsEmpty())
    {
        return EmptyRoute;
    }

    if (StartSystem.Equals(GoalSystem, ESearchCase::IgnoreCase))
    {
        TArray<FString> SelfRoute;
        SelfRoute.Add(StartSystem);
        return SelfRoute;
    }

    UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem();
    if (!Env)
    {
        return EmptyRoute;
    }

    TMap<FString, StarSystem*> NodeMap;
    for (StarSystem* Sys : Env->GetRuntimeStarSystems())
    {
        if (Sys)
        {
            NodeMap.Add(ANSI_TO_TCHAR(Sys->GetName()), Sys);
        }
    }

    if (!NodeMap.Contains(StartSystem) || !NodeMap.Contains(GoalSystem))
    {
        return EmptyRoute;
    }

    const FPilotChart Pilot(IsLiveChart() ? GetGameInstance() : nullptr);
    TQueue<FString> Frontier;
    TSet<FString> Visited;
    TMap<FString, FString> CameFrom;

    Frontier.Enqueue(StartSystem);
    Visited.Add(StartSystem);

    bool bFound = false;

    while (!Frontier.IsEmpty())
    {
        FString Current;
        Frontier.Dequeue(Current);

        if (Current.Equals(GoalSystem, ESearchCase::IgnoreCase))
        {
            bFound = true;
            break;
        }

        StarSystem** CurrentSysPtr = NodeMap.Find(Current);
        if (!CurrentSysPtr || !(*CurrentSysPtr))
        {
            continue;
        }

        StarSystem* CurrentSys = *CurrentSysPtr;
        const TArray<FString> NeighborNames = GetRuntimeLinkedSystemNames(CurrentSys);

        for (const FString& Neighbor : NeighborNames)
        {
            if (Neighbor.IsEmpty() || !NodeMap.Contains(Neighbor) || Visited.Contains(Neighbor) || Pilot.Blocks(Neighbor))
            {
                continue;
            }

            Visited.Add(Neighbor);
            CameFrom.Add(Neighbor, Current);
            Frontier.Enqueue(Neighbor);

            if (Neighbor.Equals(GoalSystem, ESearchCase::IgnoreCase))
            {
                bFound = true;
                break;
            }
        }

        if (bFound)
        {
            break;
        }
    }

    if (!bFound)
    {
        return EmptyRoute;
    }

    TArray<FString> ReversePath;
    FString Step = GoalSystem;
    ReversePath.Add(Step);

    while (!Step.Equals(StartSystem, ESearchCase::IgnoreCase))
    {
        const FString* Prev = CameFrom.Find(Step);
        if (!Prev)
        {
            EmptyRoute.Empty();
            return EmptyRoute;
        }

        Step = *Prev;
        ReversePath.Add(Step);
    }

    Algo::Reverse(ReversePath);
    return ReversePath;
}

FString UMissionNavDlg::BuildGalaxySystemDetailText(const FString& InSystemName) const
{
    if (InSystemName.IsEmpty())
    {
        return TEXT("NO SYSTEM SELECTED");
    }

    StarSystem* FoundSystem = FindRuntimeSystemByName(InSystemName);
    if (!FoundSystem)
    {
        return FString::Printf(
            TEXT("%s\n\nTYPE: STAR SYSTEM\nNO DATA FOUND"),
            *InSystemName);
    }

    const TArray<FString> Route =
        FindShortestGalaxyRoute(CurrentMissionSystemName, InSystemName);

    const FString JumpCount = Route.IsEmpty() ? TEXT("UNREACHABLE") : FString::FromInt(Route.Num() - 1);
    const FString IffText = FString::Printf(TEXT("%d"), FoundSystem->GetAffiliation());

    const TArray<FString> LinkedNames = GetRuntimeLinkedSystemNames(FoundSystem);

    FString LinkText = TEXT("NONE");
    if (LinkedNames.Num() > 0)
    {
        LinkText = FString::Join(LinkedNames, TEXT(", "));
    }

    const FVector SystemLoc = FoundSystem->GetLocation();

    return FString::Printf(
        TEXT("%s\n\nTYPE: STAR SYSTEM\nIFF: %s\nLOCATION: X %.0f  Y %.0f  Z %.0f\nLINKS: %d\nJUMPS FROM MISSION: %s\nCONNECTED TO: %s\nRADIUS: %.0f"),
        ANSI_TO_TCHAR(FoundSystem->GetName()),
        *IffText,
        SystemLoc.X,
        SystemLoc.Y,
        SystemLoc.Z,
        LinkedNames.Num(),
        *JumpCount,
        *LinkText,
        FoundSystem->GetRadius());
}

void UMissionNavDlg::UpdateSystemDetailsPanel(const FString& InSystemName)
{
    if (DetailTitleText)
    {
        DetailTitleText->SetText(FText::FromString(TEXT("DETAIL PANEL")));
        DetailTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        DetailTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));
    }

    if (DetailBodyText)
    {
        DetailBodyText->SetColorAndOpacity(MissionUIStyle::InfoValueText);
        DetailBodyText->SetFont(MissionUIStyle::GetInfoValueFont());
        DetailBodyText->SetText(FText::FromString(BuildGalaxySystemDetailText(InSystemName)));
    }
}

void UMissionNavDlg::BuildRuntimeLayout()
{
    if (!WidgetTree || !RuntimeHost)
    {
        return;
    }

    if (RootContentRow)
    {
        return;
    }

    RuntimeHost->SetContent(nullptr);

    RootContentRow =
        WidgetTree->ConstructWidget<UHorizontalBox>(
            UHorizontalBox::StaticClass(),
            TEXT("MissionNavRootContentRow"));

    RuntimeHost->SetContent(RootContentRow);

    LeftPanelBorder =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavLeftPanelBorder"));

    LeftPanelBorder->SetPadding(FMargin(0.f));
    LeftPanelBorder->SetBrushColor(FLinearColor(1.f, 1.f, 1.f, 0.f));

    if (UHorizontalBoxSlot* LeftPanelSlot = RootContentRow->AddChildToHorizontalBox(LeftPanelBorder))
    {
        LeftPanelSlot->SetPadding(FMargin(0.f, 0.f, 12.f, 0.f));
        LeftPanelSlot->SetHorizontalAlignment(HAlign_Fill);
        LeftPanelSlot->SetVerticalAlignment(VAlign_Fill);
        LeftPanelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }

    LeftPanelColumn =
        WidgetTree->ConstructWidget<UVerticalBox>(
            UVerticalBox::StaticClass(),
            TEXT("MissionNavLeftPanelColumn"));

    LeftPanelBorder->SetContent(LeftPanelColumn);

    TopButtonRow =
        WidgetTree->ConstructWidget<UHorizontalBox>(
            UHorizontalBox::StaticClass(),
            TEXT("MissionNavTopButtonRow"));

    if (UVerticalBoxSlot* TopRowSlot = LeftPanelColumn->AddChildToVerticalBox(TopButtonRow))
    {
        TopRowSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 8.f));
        TopRowSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    NavModeButtonBox =
        WidgetTree->ConstructWidget<UHorizontalBox>(
            UHorizontalBox::StaticClass(),
            TEXT("MissionNavModeButtonBox"));

    TopButtonRow->AddChildToHorizontalBox(NavModeButtonBox);

    USpacer* Spacer =
        WidgetTree->ConstructWidget<USpacer>(
            USpacer::StaticClass(),
            TEXT("MissionNavSpacer"));

    if (UHorizontalBoxSlot* SpacerSlot = TopButtonRow->AddChildToHorizontalBox(Spacer))
    {
        SpacerSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }

    ZoomButtonBox =
        WidgetTree->ConstructWidget<UHorizontalBox>(
            UHorizontalBox::StaticClass(),
            TEXT("MissionNavZoomButtonBox"));

    TopButtonRow->AddChildToHorizontalBox(ZoomButtonBox);

    ZoomOutButton =
        WidgetTree->ConstructWidget<UButton>(
            UButton::StaticClass(),
            TEXT("MissionNavZoomOutButton"));

    ZoomOutText =
        WidgetTree->ConstructWidget<UTextBlock>(
            UTextBlock::StaticClass(),
            TEXT("MissionNavZoomOutText"));
    ZoomOutText->SetText(FText::FromString(TEXT("-")));
    ZoomOutText->SetJustification(ETextJustify::Center);
    ZoomOutText->SetColorAndOpacity(MissionUIStyle::HeaderText);
    ZoomOutText->SetFont(MissionUIStyle::GetHeaderFont(18));
    ZoomOutButton->AddChild(ZoomOutText);

    if (UHorizontalBoxSlot* ZoomOutSlot = ZoomButtonBox->AddChildToHorizontalBox(ZoomOutButton))
    {
        ZoomOutSlot->SetPadding(FMargin(0.f, 0.f, 6.f, 0.f));
        ZoomOutSlot->SetHorizontalAlignment(HAlign_Left);
        ZoomOutSlot->SetVerticalAlignment(VAlign_Center);
        ZoomOutSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    ZoomInButton =
        WidgetTree->ConstructWidget<UButton>(
            UButton::StaticClass(),
            TEXT("MissionNavZoomInButton"));

    ZoomInText =
        WidgetTree->ConstructWidget<UTextBlock>(
            UTextBlock::StaticClass(),
            TEXT("MissionNavZoomInText"));
    ZoomInText->SetText(FText::FromString(TEXT("+")));
    ZoomInText->SetJustification(ETextJustify::Center);
    ZoomInText->SetColorAndOpacity(MissionUIStyle::HeaderText);
    ZoomInText->SetFont(MissionUIStyle::GetHeaderFont(18));
    ZoomInButton->AddChild(ZoomInText);

    if (UHorizontalBoxSlot* ZoomInSlot = ZoomButtonBox->AddChildToHorizontalBox(ZoomInButton))
    {
        ZoomInSlot->SetPadding(FMargin(0.f));
        ZoomInSlot->SetHorizontalAlignment(HAlign_Left);
        ZoomInSlot->SetVerticalAlignment(VAlign_Center);
        ZoomInSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    MainViewHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavMainViewHost"));

    if (UVerticalBoxSlot* VSlot = LeftPanelColumn->AddChildToVerticalBox(MainViewHost))
    {
        VSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }

    NavSwitcher =
        WidgetTree->ConstructWidget<UWidgetSwitcher>(
            UWidgetSwitcher::StaticClass(),
            TEXT("MissionNavSwitcher"));

    MainViewHost->SetContent(NavSwitcher);

    MainViewHost->SetClipping(EWidgetClipping::ClipToBounds);
    NavSwitcher->SetClipping(EWidgetClipping::ClipToBounds);

    GalaxyPanelHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavGalaxyPanelHost"));

    NavSwitcher->AddChild(GalaxyPanelHost);
    GalaxyPanelHost->SetClipping(EWidgetClipping::ClipToBounds);

    if (!GalaxyMapPanelClass)
    {
        GalaxyMapPanelClass = LoadClass<UGalaxyMapPanel>(
            nullptr,
            TEXT("/Game/Screens/Mission/WBP_GalaxyMapPanel.WBP_GalaxyMapPanel_C"));
    }

    if (!GalaxyMapPanelClass && bInMissionNavigation) GalaxyMapPanelClass = UGalaxyMapPanel::StaticClass();
    if (!GalaxyMapPanelClass)
    {
        UE_LOG(LogTemp, Error, TEXT("MissionNavDlg: Failed to load WBP_GalaxyMapPanel"));
    }
    else
    {
        GalaxyMapPanel = CreateWidget<UGalaxyMapPanel>(GetWorld(), GalaxyMapPanelClass);

        if (!GalaxyMapPanel)
        {
            UE_LOG(LogTemp, Error, TEXT("MissionNavDlg: Failed to create GalaxyMapPanel widget"));
        }
        else
        {
            GalaxyMapPanel->SetOwnerNavDlg(this);

            if (UStarshatterEnvironmentSubsystem* Env = GetEnvironmentSubsystem())
            {
                GalaxyMapPanel->LoadFromRuntimeSystems(Env->GetRuntimeStarSystems());
            }

            GalaxyPanelHost->SetContent(GalaxyMapPanel);

            UE_LOG(LogTemp, Warning,
                TEXT("MissionNavDlg: Created GalaxyMapPanel from %s"),
                *GetNameSafe(GalaxyMapPanelClass));
        }
    }

    SystemPanelHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavSystemPanelHost"));

    NavSwitcher->AddChild(SystemPanelHost);
    SystemPanelHost->SetClipping(EWidgetClipping::ClipToBounds);

    if (!SystemMapPanelClass)
    {
        SystemMapPanelClass = USystemMapPanel::StaticClass();
    }

    SystemMapPanel = CreateWidget<USystemMapPanel>(GetWorld(), SystemMapPanelClass);

    if (!SystemMapPanel)
    {
        UE_LOG(LogTemp, Error, TEXT("MissionNavDlg: Failed to create SystemMapPanel widget"));

        NavBodyText =
            WidgetTree->ConstructWidget<UTextBlock>(
                UTextBlock::StaticClass(),
                TEXT("MissionNavSystemBodyText"));
        NavBodyText->SetText(FText::FromString(TEXT("SYSTEM MODE")));
        NavBodyText->SetJustification(ETextJustify::Left);
        NavBodyText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        NavBodyText->SetFont(MissionUIStyle::GetHeaderFont(18));
        SystemPanelHost->SetContent(NavBodyText);
    }
    else
    {
        SystemMapPanel->SetOwnerNavDlg(this);
        if (IsLiveChart())
            SystemMapPanel->OnPrimaryStarActivated.BindWeakLambda(this,[this](const FString&){ReturnToGalaxyChart();});
        SystemMapPanel->EnableMissionBodyMeshes();
        SystemPanelHost->SetContent(SystemMapPanel);

        UE_LOG(LogTemp, Warning,
            TEXT("MissionNavDlg: Created SystemMapPanel from %s"),
            *GetNameSafe(SystemMapPanelClass));
    }

    SectorPanelHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavSectorPanelHost"));

    NavSwitcher->AddChild(SectorPanelHost);
    SectorPanelHost->SetClipping(EWidgetClipping::ClipToBounds);

    if (!SectorMapPanelClass)
    {
        SectorMapPanelClass = USectorMapPanel::StaticClass();
    }

    SectorMapPanel = CreateWidget<USectorMapPanel>(GetWorld(), SectorMapPanelClass);

    if (!SectorMapPanel)
    {
        UE_LOG(LogTemp, Error, TEXT("MissionNavDlg: Failed to create SectorMapPanel widget"));

        UTextBlock* SectorBodyText =
            WidgetTree->ConstructWidget<UTextBlock>(
                UTextBlock::StaticClass(),
                TEXT("MissionNavSectorBodyText"));
        SectorBodyText->SetText(FText::FromString(TEXT("SECTOR MODE")));
        SectorBodyText->SetJustification(ETextJustify::Left);
        SectorBodyText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        SectorBodyText->SetFont(MissionUIStyle::GetHeaderFont(18));
        SectorPanelHost->SetContent(SectorBodyText);
    }
    else
    {
        SectorPanelHost->SetContent(SectorMapPanel);
        SectorMapPanel->SetOwnerNavDlg(this);

        UE_LOG(LogTemp, Warning,
            TEXT("MissionNavDlg: Created SectorMapPanel from %s"),
            *GetNameSafe(SectorMapPanelClass));
    }

    RightPanelBorder =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavRightPanelBorder"));

    if (UHorizontalBoxSlot* RightSlot = RootContentRow->AddChildToHorizontalBox(RightPanelBorder))
    {
        RightSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    RightPanelColumn =
        WidgetTree->ConstructWidget<UVerticalBox>(
            UVerticalBox::StaticClass(),
            TEXT("MissionNavRightPanelColumn"));

    RightPanelBorder->SetContent(RightPanelColumn);

    BuildRightPanels();
    ApplyPanelStyles();
}

namespace
{
    void ApplyNavigationButtonStyle(UMenuButton* Menu)
    {
        if (!Menu || !Menu->Button) return;
        Menu->NormalColor = Menu->HoveredColor = Menu->SelectedColor = FLinearColor::Transparent;
        if (Menu->BackgroundImage) Menu->BackgroundImage->SetColorAndOpacity(FLinearColor::Transparent);
        auto Brush = [](const TCHAR* Color, const TCHAR* State)
        {
            FSlateBrush Result;
            const FString Path = FString::Printf(TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn03%s_%s.T_Btn03%s_%s"), Color, State, Color, State);
            if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Path))
            {
                Result.SetResourceObject(Texture);
                Result.DrawAs = ESlateBrushDrawType::Image;
                Result.ImageSize = FVector2D(132.f, 34.f);
            }
            return Result;
        };
        FButtonStyle Style = Menu->Button->GetStyle();
        Style.Normal = Brush(Menu->IsSelected() ? TEXT("Cyan") : TEXT("Blue"), TEXT("n"));
        Style.Hovered = Brush(TEXT("Cyan"), TEXT("p"));
        Style.Pressed = Style.Hovered;
        Style.Disabled = Style.Normal;
        Menu->Button->SetStyle(Style);
        if (Menu->Label) Menu->Label->SetColorAndOpacity(FLinearColor::White);
    }
}

void UMissionNavDlg::BuildNavModeButtons()
{
    if (!NavModeButtonBox || !MenuButtonClass)
    {
        return;
    }

    NavModeButtonBox->ClearChildren();
    NavModeButtons.Empty();

    CreateNavModeButton(TEXT("GALAXY"), NavModeButtonBox);
    CreateNavModeButton(TEXT("SYSTEM"), NavModeButtonBox);
    CreateNavModeButton(TEXT("SECTOR"), NavModeButtonBox);
}

UMenuButton* UMissionNavDlg::CreateNavModeButton(const FString& Label, UHorizontalBox* ParentBox)
{
    if (!ParentBox || !MenuButtonClass)
    {
        return nullptr;
    }

    UMenuButton* NewButton = CreateWidget<UMenuButton>(this, MenuButtonClass);
    if (!NewButton)
    {
        return nullptr;
    }

    NewButton->MenuOption = Label;
    NewButton->WidthOverride = bInMissionNavigation ? 100.f : 132.f;
    NewButton->HeightOverride = 34.f;
    NewButton->LabelFontSize = 14;

    if (UTextBlock* LabelText = Cast<UTextBlock>(NewButton->GetWidgetFromName(TEXT("Label"))))
    {
        LabelText->SetText(FText::FromString(Label));
    }

    if (UHorizontalBoxSlot* ButtonSlot = ParentBox->AddChildToHorizontalBox(NewButton))
    {
        ButtonSlot->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
        ButtonSlot->SetHorizontalAlignment(HAlign_Left);
        ButtonSlot->SetVerticalAlignment(VAlign_Center);
        ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    NewButton->OnSelected.RemoveDynamic(this, &UMissionNavDlg::OnNavModeButtonSelected);
    NewButton->OnSelected.AddDynamic(this, &UMissionNavDlg::OnNavModeButtonSelected);

    NewButton->OnHovered.RemoveDynamic(this, &UMissionNavDlg::OnNavModeButtonHovered);
    NewButton->OnHovered.AddDynamic(this, &UMissionNavDlg::OnNavModeButtonHovered);

    NavModeButtons.Add(NewButton);
    return NewButton;
}

void UMissionNavDlg::BuildRightPanels()
{
    if (!WidgetTree || !RightPanelColumn)
    {
        return;
    }

    RightPanelColumn->ClearChildren();

    // -------------------------------------------------
    // FILTER PANEL
    // -------------------------------------------------
    FilterPanelHost =
        WidgetTree->ConstructWidget<UVerticalBox>(
            UVerticalBox::StaticClass(),
            TEXT("MissionNavFilterPanelHost"));

    if (UVerticalBoxSlot* FilterPanelSlot = RightPanelColumn->AddChildToVerticalBox(FilterPanelHost))
    {
        FilterPanelSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
        FilterPanelSlot->SetHorizontalAlignment(HAlign_Fill);
        FilterPanelSlot->SetVerticalAlignment(VAlign_Fill);
        FilterPanelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    FilterButtonGrid =
        WidgetTree->ConstructWidget<UUniformGridPanel>(
            UUniformGridPanel::StaticClass(),
            TEXT("MissionNavFilterButtonGrid"));

    if (UVerticalBoxSlot* GridSlot = FilterPanelHost->AddChildToVerticalBox(FilterButtonGrid))
    {
        GridSlot->SetPadding(FMargin(0.f));
        GridSlot->SetHorizontalAlignment(HAlign_Fill);
        GridSlot->SetVerticalAlignment(VAlign_Fill);
        GridSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    BuildFilterButtons();

    // -------------------------------------------------
    // OBJECT LIST PANEL
    // -------------------------------------------------
    ObjectListBorder =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavObjectListBorder"));

    if (UVerticalBoxSlot* ObjectListBorderSlot = RightPanelColumn->AddChildToVerticalBox(ObjectListBorder))
    {
        ObjectListBorderSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
        ObjectListBorderSlot->SetHorizontalAlignment(HAlign_Fill);
        ObjectListBorderSlot->SetVerticalAlignment(VAlign_Fill);
        ObjectListBorderSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }

    ObjectListPanel =
        WidgetTree->ConstructWidget<UVerticalBox>(
            UVerticalBox::StaticClass(),
            TEXT("MissionNavObjectListPanel"));

    ObjectListBorder->SetContent(ObjectListPanel);

    ObjectListTitleBar =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavObjectTitleBar"));

    ObjectListTitleBar->SetHorizontalAlignment(HAlign_Fill);
    ObjectListTitleBar->SetVerticalAlignment(VAlign_Fill);
    ObjectListTitleBar->SetPadding(FMargin(0.f));

    if (UVerticalBoxSlot* TitleSlot = ObjectListPanel->AddChildToVerticalBox(ObjectListTitleBar))
    {
        TitleSlot->SetPadding(FMargin(0.f));
        TitleSlot->SetHorizontalAlignment(HAlign_Fill);
        TitleSlot->SetVerticalAlignment(VAlign_Fill);
        TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    ObjectListTitleText =
        WidgetTree->ConstructWidget<UTextBlock>(
            UTextBlock::StaticClass(),
            TEXT("MissionNavObjectListTitleText"));

    ObjectListTitleText->SetText(FText::FromString(GetObjectPanelTitle()));
    ObjectListTitleText->SetJustification(ETextJustify::Center);
    ObjectListTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
    ObjectListTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));

    ObjectListTitleBar->SetContent(ObjectListTitleText);

    ObjectListHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavObjectListHost"));

    ObjectListHost->SetWidthOverride(300.f);
    ObjectListHost->SetHeightOverride(220.f);

    if (UVerticalBoxSlot* ObjectListHostSlot = ObjectListPanel->AddChildToVerticalBox(ObjectListHost))
    {
        ObjectListHostSlot->SetPadding(FMargin(0.f));
        ObjectListHostSlot->SetHorizontalAlignment(HAlign_Fill);
        ObjectListHostSlot->SetVerticalAlignment(VAlign_Fill);
        ObjectListHostSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }

    ObjectListView =
        WidgetTree->ConstructWidget<UMissionNavObjectListView>(
            UMissionNavObjectListView::StaticClass(),
            TEXT("MissionNavObjectListView"));

    if (ObjectListView)
    {
        if (!ObjectListEntryWidgetClass)
        {
            ObjectListEntryWidgetClass = UMissionNavObjectLVElement::StaticClass();
        }

        ObjectListView->SetEntryWidgetClassPublic(ObjectListEntryWidgetClass);
        ObjectListView->SetSelectionMode(ESelectionMode::Single);
        ObjectListView->OnItemSelectionChanged().Clear();
        ObjectListView->OnItemSelectionChanged().AddUObject(this, &UMissionNavDlg::OnObjectSelectionChanged);

        ObjectListHost->SetContent(ObjectListView);
    }

    // -------------------------------------------------
    // DETAIL PANEL
    // -------------------------------------------------
    DetailBorder =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavDetailBorder"));

    if (UVerticalBoxSlot* DetailBorderSlot = RightPanelColumn->AddChildToVerticalBox(DetailBorder))
    {
        DetailBorderSlot->SetPadding(FMargin(0.f));
        DetailBorderSlot->SetHorizontalAlignment(HAlign_Fill);
        DetailBorderSlot->SetVerticalAlignment(VAlign_Fill);
        DetailBorderSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    DetailPanel =
        WidgetTree->ConstructWidget<UVerticalBox>(
            UVerticalBox::StaticClass(),
            TEXT("MissionNavDetailPanel"));

    DetailBorder->SetContent(DetailPanel);

    DetailTitleBar =
        WidgetTree->ConstructWidget<UBorder>(
            UBorder::StaticClass(),
            TEXT("MissionNavDetailTitleBar"));

    DetailTitleBar->SetHorizontalAlignment(HAlign_Fill);
    DetailTitleBar->SetVerticalAlignment(VAlign_Fill);
    DetailTitleBar->SetPadding(FMargin(0.f));

    if (UVerticalBoxSlot* DetailTitleSlot = DetailPanel->AddChildToVerticalBox(DetailTitleBar))
    {
        DetailTitleSlot->SetPadding(FMargin(0.f));
        DetailTitleSlot->SetHorizontalAlignment(HAlign_Fill);
        DetailTitleSlot->SetVerticalAlignment(VAlign_Fill);
        DetailTitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    DetailTitleText =
        WidgetTree->ConstructWidget<UTextBlock>(
            UTextBlock::StaticClass(),
            TEXT("MissionNavDetailTitleText"));

    DetailTitleText->SetText(FText::FromString(GetDetailPanelTitle()));
    DetailTitleText->SetJustification(ETextJustify::Center);
    DetailTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
    DetailTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));

    DetailTitleBar->SetContent(DetailTitleText);

    DetailHost =
        WidgetTree->ConstructWidget<USizeBox>(
            USizeBox::StaticClass(),
            TEXT("MissionNavDetailHost"));

    DetailHost->SetWidthOverride(300.f);
    DetailHost->SetHeightOverride(180.f);

    if (UVerticalBoxSlot* DetailHostSlot = DetailPanel->AddChildToVerticalBox(DetailHost))
    {
        DetailHostSlot->SetPadding(FMargin(0.f));
        DetailHostSlot->SetHorizontalAlignment(HAlign_Fill);
        DetailHostSlot->SetVerticalAlignment(VAlign_Fill);
        DetailHostSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
    }

    DetailScrollBox =
        WidgetTree->ConstructWidget<UScrollBox>(
            UScrollBox::StaticClass(),
            TEXT("MissionNavDetailScrollBox"));

    DetailScrollBox->SetScrollBarVisibility(ESlateVisibility::Visible);
    DetailScrollBox->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
    DetailScrollBox->SetAnimateWheelScrolling(true);
    DetailScrollBox->SetIsFocusable(true);

    DetailBodyText =
        WidgetTree->ConstructWidget<UTextBlock>(
            UTextBlock::StaticClass(),
            TEXT("MissionNavDetailBodyText"));

    DetailBodyText->SetText(FText::FromString(TEXT("NO OBJECT SELECTED")));
    DetailBodyText->SetColorAndOpacity(MissionUIStyle::InfoValueText);
    DetailBodyText->SetFont(MissionUIStyle::GetInfoValueFont());
    DetailBodyText->SetJustification(ETextJustify::Left);
    DetailBodyText->SetAutoWrapText(true);
    DetailBodyText->SetWrapTextAt(280.0f);

    DetailScrollBox->AddChild(DetailBodyText);

    if (UScrollBoxSlot* ScrollSlot = Cast<UScrollBoxSlot>(DetailBodyText->Slot))
    {
        ScrollSlot->SetPadding(FMargin(6.f, 4.f, 6.f, 6.f));
    }

    DetailHost->SetContent(DetailScrollBox);

    ApplyPanelStyles();
    RefreshFilterSelection();
    RebuildObjectList();
    RefreshDetailPanel();
}

void UMissionNavDlg::BuildFilterButtons()
{
    if (!FilterButtonGrid || !MenuButtonClass)
    {
        return;
    }

    FilterButtonGrid->ClearChildren();
    FilterButtons.Empty();

    CreateFilterButton(TEXT("SYSTEM"), 0, 0);
    CreateFilterButton(TEXT("PLANET"), 0, 1);
    CreateFilterButton(TEXT("SECTOR"), 1, 0);
    CreateFilterButton(TEXT("STATION"), 1, 1);
    CreateFilterButton(TEXT("STARSHIP"), 2, 0);
    CreateFilterButton(TEXT("FIGHTER"), 2, 1);
}

UMenuButton* UMissionNavDlg::CreateFilterButton(const FString& Label, int32 Row, int32 Column)
{
    if (!FilterButtonGrid || !MenuButtonClass)
    {
        return nullptr;
    }

    UMenuButton* NewButton = CreateWidget<UMenuButton>(this, MenuButtonClass);
    if (!NewButton)
    {
        return nullptr;
    }

    NewButton->MenuOption = Label;
    NewButton->WidthOverride = 118.f;
    NewButton->HeightOverride = 30.f;
    NewButton->LabelFontSize = 13;

    if (UTextBlock* LabelText = Cast<UTextBlock>(NewButton->GetWidgetFromName(TEXT("Label"))))
    {
        LabelText->SetText(FText::FromString(Label));
    }

    if (UUniformGridSlot* GridSlot = FilterButtonGrid->AddChildToUniformGrid(NewButton, Row, Column))
    {
        GridSlot->SetHorizontalAlignment(HAlign_Fill);
        GridSlot->SetVerticalAlignment(VAlign_Fill);
    }

    NewButton->OnSelected.RemoveDynamic(this, &UMissionNavDlg::OnFilterButtonSelected);
    NewButton->OnSelected.AddDynamic(this, &UMissionNavDlg::OnFilterButtonSelected);

    NewButton->OnHovered.RemoveDynamic(this, &UMissionNavDlg::OnFilterButtonHovered);
    NewButton->OnHovered.AddDynamic(this, &UMissionNavDlg::OnFilterButtonHovered);

    FilterButtons.Add(NewButton);
    return NewButton;
}

void UMissionNavDlg::ApplyBriefingPanelPresentation()
{
    if (bInMissionNavigation) return;
    // Stretch the existing Blueprint hosts, rather than sizing the map from
    // the sidebar's desired height. Do not rebuild or reparent the widget tree.
    for (UWidget* Host = RuntimeHost; Host; Host = Host->GetParent())
    {
        if (USizeBox* SizeHost = Cast<USizeBox>(Host))
        {
            SizeHost->ClearWidthOverride();
            SizeHost->ClearHeightOverride();
            SizeHost->ClearMaxDesiredWidth();
            SizeHost->ClearMaxDesiredHeight();
        }
        if (UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Host->Slot))
        {
            CanvasSlot->SetAutoSize(false);
            CanvasSlot->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
            CanvasSlot->SetAlignment(FVector2D::ZeroVector);
            CanvasSlot->SetOffsets(FMargin(0.f));
        }
        else if (UVerticalBoxSlot* VerticalSlot = Cast<UVerticalBoxSlot>(Host->Slot))
        {
            VerticalSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            VerticalSlot->SetHorizontalAlignment(HAlign_Fill);
            VerticalSlot->SetVerticalAlignment(VAlign_Fill);
        }
        else if (UHorizontalBoxSlot* HorizontalSlot = Cast<UHorizontalBoxSlot>(Host->Slot))
        {
            HorizontalSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            HorizontalSlot->SetHorizontalAlignment(HAlign_Fill);
            HorizontalSlot->SetVerticalAlignment(VAlign_Fill);
        }
        if (UBorder* BorderHost = Cast<UBorder>(Host))
        {
            BorderHost->SetHorizontalAlignment(HAlign_Fill);
            BorderHost->SetVerticalAlignment(VAlign_Fill);
        }
        if (WidgetTree && Host == WidgetTree->RootWidget) break;
    }
    for (UBorder* Bar : { ObjectListTitleBar, DetailTitleBar })
    {
        if (!Bar) continue;
        Bar->SetBrush(FSlateBrush());
        Bar->SetBrushColor(FLinearColor(0.105f, 0.113f, 0.125f, 1.f));
        Bar->SetPadding(FMargin(12.f, 8.f));
    }
    for (UTextBlock* Text : { ObjectListTitleText, DetailTitleText })
        if (Text) Text->SetFont(MissionUIStyle::GetHeaderFont(22));
    if (ObjectListHost)
    {
        ObjectListHost->SetWidthOverride(380.f);
        ObjectListHost->ClearHeightOverride();
    }
    if (DetailHost)
    {
        DetailHost->SetWidthOverride(380.f);
        DetailHost->ClearHeightOverride();
        if (UVerticalBoxSlot* Cell = Cast<UVerticalBoxSlot>(DetailHost->Slot))
            Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }
    if (DetailBorder)
        if (UVerticalBoxSlot* Cell = Cast<UVerticalBoxSlot>(DetailBorder->Slot))
            Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    if (DetailBodyText)
    {
        DetailBodyText->SetFont(MissionUIStyle::GetInfoValueFont(16));
        DetailBodyText->SetWrapTextAt(0.f);
        DetailBodyText->SetAutoWrapText(true);
    }
    auto StyleZoom = [](UButton* Button, UTextBlock* Label, const FText& Tooltip)
    {
        if (!Button) return;
        MissionUIStyle::ApplyActionButtonStyle(Button, TEXT("Blue"));
        MissionUIStyle::SetToolTip(Button, Tooltip);
        if (Label) Label->SetColorAndOpacity(FLinearColor::White);
    };
    StyleZoom(ZoomOutButton, ZoomOutText, NSLOCTEXT("MissionBriefing", "ZoomOut", "Zoom out"));
    StyleZoom(ZoomInButton, ZoomInText, NSLOCTEXT("MissionBriefing", "ZoomIn", "Zoom in"));
}

void UMissionNavDlg::ApplyPanelStyles()
{
    auto ApplyTexturedPanelWhite = [this](UBorder* BorderWidget)
        {
            if (!BorderWidget)
            {
                return;
            }

            if (RightPanelBackgroundTexture)
            {
                FSlateBrush Brush;
                Brush.SetResourceObject(RightPanelBackgroundTexture);
                Brush.ImageSize = FVector2D(256.f, 256.f);
                Brush.DrawAs = ESlateBrushDrawType::Image;
                BorderWidget->SetBrush(Brush);
            }

            BorderWidget->SetBrushColor(FLinearColor::White);
            BorderWidget->SetHorizontalAlignment(HAlign_Fill);
            BorderWidget->SetVerticalAlignment(VAlign_Fill);
            BorderWidget->SetPadding(FMargin(0.f));
        };

    auto ApplyTexturedPanelDark = [this](UBorder* BorderWidget)
        {
            if (!BorderWidget)
            {
                return;
            }

            if (RightPanelBackgroundTexture)
            {
                FSlateBrush Brush;
                Brush.SetResourceObject(RightPanelBackgroundTexture);
                Brush.ImageSize = FVector2D(256.f, 256.f);
                Brush.DrawAs = ESlateBrushDrawType::Image;
                BorderWidget->SetBrush(Brush);
            }

            BorderWidget->SetBrushColor(MissionUIStyle::PanelBG);
            BorderWidget->SetHorizontalAlignment(HAlign_Fill);
            BorderWidget->SetVerticalAlignment(VAlign_Fill);
            BorderWidget->SetPadding(FMargin(0.f));
        };

    if (LeftPanelBorder)
    {
        LeftPanelBorder->SetBrush(FSlateBrush());
        LeftPanelBorder->SetBrushColor(FLinearColor(0.f, 0.f, 0.f, 0.f));
        LeftPanelBorder->SetPadding(FMargin(0.f));
    }

    ApplyTexturedPanelDark(RightPanelBorder);
    ApplyTexturedPanelWhite(ObjectListBorder);
    ApplyTexturedPanelWhite(ObjectListTitleBar);
    ApplyTexturedPanelWhite(DetailBorder);
    ApplyTexturedPanelWhite(DetailTitleBar);
}

void UMissionNavDlg::RefreshNavModeSelection()
{
    FString ActiveLabel;

    switch (CurrentNavMode)
    {
    case EMissionNavMode::GALAXY: ActiveLabel = TEXT("GALAXY"); break;
    case EMissionNavMode::SYSTEM: ActiveLabel = TEXT("SYSTEM"); break;
    case EMissionNavMode::SECTOR: ActiveLabel = TEXT("SECTOR"); break;
    default: break;
    }

    for (UMenuButton* Button : NavModeButtons)
    {
        if (Button)
        {
            Button->SetSelected(Button->MenuOption == ActiveLabel);
            ApplyNavigationButtonStyle(Button);
        }
    }
}

void UMissionNavDlg::RefreshFilterSelection()
{
    const FString ActiveLabel = GetFilterModeLabel(CurrentFilterMode);

    for (UMenuButton* Button : FilterButtons)
    {
        if (Button)
        {
            Button->SetSelected(Button->MenuOption == ActiveLabel);
            ApplyNavigationButtonStyle(Button);
        }
    }

    if (ObjectListTitleText)
    {
        ObjectListTitleText->SetText(FText::FromString(GetObjectPanelTitle()));
        ObjectListTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        ObjectListTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));
    }
}

void UMissionNavDlg::RefreshObjectListPanel()
{
    if (ObjectListTitleText)
    {
        ObjectListTitleText->SetText(FText::FromString(GetObjectPanelTitle()));
        ObjectListTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        ObjectListTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));
    }

    RebuildObjectList();
}

void UMissionNavDlg::RefreshDetailPanel()
{
    if (DetailTitleText)
    {
        DetailTitleText->SetText(FText::FromString(GetDetailPanelTitle()));
        DetailTitleText->SetColorAndOpacity(MissionUIStyle::HeaderText);
        DetailTitleText->SetFont(MissionUIStyle::GetHeaderFont(16));
    }

    if (DetailBodyText)
    {
        DetailBodyText->SetColorAndOpacity(MissionUIStyle::InfoValueText);
        DetailBodyText->SetFont(MissionUIStyle::GetInfoValueFont());

        if (CurrentNavMode == EMissionNavMode::GALAXY && !SelectedSystemName.IsEmpty())
        {
            DetailBodyText->SetText(FText::FromString(BuildGalaxySystemDetailText(SelectedSystemName)));
        }
        else if (SelectedObjectItem)
        {
            DetailBodyText->SetText(FText::FromString(SelectedObjectItem->GetDetailText()));
        }
        else
        {
            DetailBodyText->SetText(FText::FromString(TEXT("NO OBJECT SELECTED")));
        }
    }
}

void UMissionNavDlg::SelectTerminalView(bool bRegion)
{
    PrepareTerminalView(bRegion);
    if (TopButtonRow) TopButtonRow->SetVisibility(ESlateVisibility::Collapsed);
    if (RightPanelBorder) RightPanelBorder->SetVisibility(ESlateVisibility::Collapsed);
    if (UHorizontalBoxSlot* MapSlot = LeftPanelBorder ? Cast<UHorizontalBoxSlot>(LeftPanelBorder->Slot) : nullptr)
        MapSlot->SetPadding(FMargin(0.f));
    LastPlayerSector.Reset();
    SetNavMode(TerminalMode.GetValue());
    RefreshFromMission();
}

TSharedPtr<SWidget> UMissionNavDlg::TakeTerminalMapSurface()
{
    if (!TerminalMode.IsSet()) return nullptr;
    UUserWidget* Surface = TerminalMode.GetValue() == EMissionNavMode::SECTOR
        ? static_cast<UUserWidget*>(SectorMapPanel) : static_cast<UUserWidget*>(SystemMapPanel);
    if (!Surface) return nullptr;

    TSharedRef<SWidget> SlateSurface = Surface->TakeWidget();
    Surface->RemoveFromParent();
    return SlateSurface;
}

void UMissionNavDlg::SetMapPresentationActive(bool bActive)
{
    bMapPresentationActive = bActive;
    if (SystemMapPanel)
        SystemMapPanel->SetMissionBodyPreviewActive(bActive && IsVisible() && CurrentNavMode == EMissionNavMode::SYSTEM);
}

void UMissionNavDlg::SetVisibility(ESlateVisibility InVisibility)
{
    Super::SetVisibility(InVisibility);
    SetMapPresentationActive(bMapPresentationActive);
}

void UMissionNavDlg::SetNavMode(EMissionNavMode NewMode)
{
    CurrentNavMode = TerminalMode.Get(NewMode);

    switch (CurrentNavMode)
    {
    case EMissionNavMode::GALAXY:
        CurrentFilterMode = EMissionNavFilterMode::SYSTEM;
        if (Manager) Manager->NavModeGalaxy();
        break;

    case EMissionNavMode::SYSTEM:
        CurrentFilterMode = EMissionNavFilterMode::PLANET;
        if (Manager) Manager->NavModeSystem();
        break;

    case EMissionNavMode::SECTOR:
        CurrentFilterMode = bInMissionNavigation ? EMissionNavFilterMode::STARSHIP : EMissionNavFilterMode::SECTOR;
        if (Manager) Manager->NavModeSector();

        // Sector mode is mission-region locked.
        // Clear selection unless it is a sector/unit row for detail focus only.
        if (!SelectedObjectItem ||
            (SelectedObjectItem->GetObjectType() != EMissionNavObjectType::Sector &&
                SelectedObjectItem->GetObjectType() != EMissionNavObjectType::Station &&
                SelectedObjectItem->GetObjectType() != EMissionNavObjectType::Starship &&
                SelectedObjectItem->GetObjectType() != EMissionNavObjectType::Fighter))
        {
            SelectedObjectItem = nullptr;
        }
        break;

    default:
        break;
    }

    if (NavSwitcher)
    {
        NavSwitcher->SetActiveWidgetIndex(static_cast<int32>(CurrentNavMode));
    }
    SetMapPresentationActive(bMapPresentationActive);

    // Passive wall charts must never interrupt a held movement key.
    if (!TerminalMode.IsSet())
    {
        if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
        {
            GalaxyMapPanel->SetFocus();
        }
        else if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
        {
            SystemMapPanel->SetFocus();
        }
        else if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
        {
            SectorMapPanel->SetFocus();
        }
    }

    RefreshNavModeSelection();
    RefreshFilterSelection();
    RefreshFromMission();
}

void UMissionNavDlg::SetFilterMode(EMissionNavFilterMode NewMode)
{
    CurrentFilterMode = NewMode;

    RefreshFilterSelection();

    // Update sector/system context first, then rebuild list against that locked context.
    SyncSubPanels();
    RefreshObjectListPanel();
    RefreshDetailPanel();
}

FString UMissionNavDlg::GetFilterModeLabel(EMissionNavFilterMode Mode) const
{
    switch (Mode)
    {
    case EMissionNavFilterMode::SYSTEM:   return TEXT("SYSTEM");
    case EMissionNavFilterMode::PLANET:   return TEXT("PLANET");
    case EMissionNavFilterMode::SECTOR:   return TEXT("SECTOR");
    case EMissionNavFilterMode::STATION:  return TEXT("STATION");
    case EMissionNavFilterMode::STARSHIP: return TEXT("STARSHIP");
    case EMissionNavFilterMode::FIGHTER:  return TEXT("FIGHTER");
    default:                              return TEXT("UNKNOWN");
    }
}

FString UMissionNavDlg::GetObjectPanelTitle() const
{
    return GetFilterModeLabel(CurrentFilterMode);
}

FString UMissionNavDlg::GetDetailPanelTitle() const
{
    return TEXT("DETAIL PANEL");
}

EMissionNavObjectType UMissionNavDlg::GetCurrentObjectType() const
{
    switch (CurrentFilterMode)
    {
    case EMissionNavFilterMode::SYSTEM:   return EMissionNavObjectType::System;
    case EMissionNavFilterMode::PLANET:   return EMissionNavObjectType::Planet;
    case EMissionNavFilterMode::SECTOR:   return EMissionNavObjectType::Sector;
    case EMissionNavFilterMode::STATION:  return EMissionNavObjectType::Station;
    case EMissionNavFilterMode::STARSHIP: return EMissionNavObjectType::Starship;
    case EMissionNavFilterMode::FIGHTER:  return EMissionNavObjectType::Fighter;
    default:                              return EMissionNavObjectType::None;
    }
}

void UMissionNavDlg::AddObjectItem(
    EMissionNavObjectType ObjectType,
    int32 Index,
    const FString& PrimaryText,
    const FString& SecondaryText,
    const FString& DetailText)
{
    if (!ObjectListView)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] AddObjectItem: ObjectListView is null"));
        return;
    }

    UMissionNavObjectListObject* Item = NewObject<UMissionNavObjectListObject>(this);
    if (!Item)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] AddObjectItem: Failed to allocate item"));
        return;
    }

    Item->InitObjectRow(
        ObjectType,
        Index,
        PrimaryText,
        SecondaryText,
        DetailText);

    ObjectItems.Add(Item);
    ObjectListView->AddItem(Item);

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] AddObjectItem: [%d] %s / %s"),
        Index,
        *PrimaryText,
        *SecondaryText);
}

void UMissionNavDlg::RebuildObjectList()
{
    if (bInMissionNavigation && GetCurrentObjectType() >= EMissionNavObjectType::Station)
    {
        BuildLiveObjects(GetCurrentObjectType());
        return;
    }
    UMissionNavObjectListObject* PreviousSelection = SelectedObjectItem;

    ObjectItems.Empty();

    if (!ObjectListView)
    {
        // Selection may refresh before the widget tree is constructed.
        if(GetCachedWidget().IsValid()) UE_LOG(LogTemp,Warning,TEXT("[MissionNavDlg] RebuildObjectList: ObjectListView is null"));
        return;
    }

    ObjectListView->ClearListItems();

    MissionPtr = ResolveMission();
    if (!MissionPtr)
    {
        SelectedObjectItem = nullptr;
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] RebuildObjectList: MissionPtr is null"));
        RefreshDetailPanel();
        return;
    }

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] RebuildObjectList: Filter=%s Mission=%p"),
        *GetFilterModeLabel(CurrentFilterMode),
        MissionPtr);

    switch (GetCurrentObjectType())
    {
    case EMissionNavObjectType::System:
        BuildSystemObjects();
        break;

    case EMissionNavObjectType::Planet:
        BuildPlanetObjects();
        break;

    case EMissionNavObjectType::Sector:
        BuildSectorObjects();
        break;

    case EMissionNavObjectType::Station:
        BuildMissionElementObjects(EMissionNavObjectType::Station);
        break;

    case EMissionNavObjectType::Starship:
        BuildMissionElementObjects(EMissionNavObjectType::Starship);
        break;

    case EMissionNavObjectType::Fighter:
        BuildMissionElementObjects(EMissionNavObjectType::Fighter);
        break;

    default:
        break;
    }

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] RebuildObjectList: Added %d items"), ObjectItems.Num());

    if (ObjectItems.Num() == 0)
    {
        AddObjectItem(
            GetCurrentObjectType(),
            0,
            TEXT("NO DATA"),
            TEXT(""),
            TEXT("No objects available for this filter."));
    }

    SelectedObjectItem = nullptr;

    if (PreviousSelection)
    {
        const FString PreviousPrimary = PreviousSelection->GetPrimaryText();
        const EMissionNavObjectType PreviousType = PreviousSelection->GetObjectType();

        for (UMissionNavObjectListObject* Item : ObjectItems)
        {
            if (!Item)
            {
                continue;
            }

            if (Item->GetObjectType() == PreviousType &&
                Item->GetPrimaryText().Equals(PreviousPrimary, ESearchCase::IgnoreCase))
            {
                SelectedObjectItem = Item;
                break;
            }
        }
    }

    if (SelectedObjectItem)
    {
        ObjectListView->SetSelectedItem(SelectedObjectItem);
    }

    SyncSubPanels();
    RefreshDetailPanel();
}

void UMissionNavDlg::BuildSystemObjects()
{
    if (bInMissionNavigation)
    {
        if (auto* Env = GetEnvironmentSubsystem())
        {
            int32 Index = 0;
            for (auto* System : Env->GetRuntimeStarSystems())
            {
                if (!System) continue;
                const FString SystemName = ANSI_TO_TCHAR(System->GetName());
                AddObjectItem(EMissionNavObjectType::System, Index++, SystemName,
                    TEXT("SYSTEM"), BuildGalaxySystemDetailText(SystemName));
            }
        }
        return;
    }
    if (!MissionPtr)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildSystemObjects: MissionPtr is null"));
        return;
    }

    StarSystem* System = bInMissionNavigation ? FindRuntimeSystemByName(SelectedSystemName) : MissionPtr->GetStarSystem();
    if (!System)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildSystemObjects: Mission star system is null"));
        return;
    }

    const FString Primary = FString(System->GetName());
    const FString Secondary = TEXT("STARSYSTEM");
    const FString Detail = FString::Printf(
        TEXT("%s\n\nTYPE: STAR SYSTEM\nRADIUS: %.0f"),
        *Primary,
        System->GetRadius());

    AddObjectItem(
        EMissionNavObjectType::System,
        0,
        Primary,
        Secondary,
        Detail);
}

void UMissionNavDlg::BuildPlanetObjects()
{
    if (!MissionPtr)
    {
        return;
    }

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildPlanetObjects called"));

    StarSystem* System = SelectedSystemName.IsEmpty()
        ? MissionPtr->GetStarSystem() : FindRuntimeSystemByName(SelectedSystemName);
    if (!System)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildPlanetObjects: Mission star system is null"));
        return;
    }

    UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] System = %p Name=%s Radius=%.0f"),
        System,
        *FString(System->GetName()),
        System->GetRadius());

    int32 Index = 0;

    ListIter<OrbitalBody> StarIter = System->GetBodies();
    while (++StarIter)
    {
        OrbitalBody* StarBody = StarIter.value();
        if (!StarBody)
        {
            continue;
        }

        ListIter<OrbitalBody> PlanetIter = StarBody->Satellites();
        while (++PlanetIter)
        {
            OrbitalBody* Planet = PlanetIter.value();
            if (!Planet)
            {
                continue;
            }

            const FString Primary = FString(Planet->GetName());
            const FString Secondary = (Planet->GetType() == Orbital::MOON) ? TEXT("MOON") : TEXT("PLANET");
            const FString Detail = FString::Printf(
                TEXT("%s\n\nTYPE: %s\nORBIT: %.0f\nRADIUS: %.0f"),
                *Primary,
                *Secondary,
                Planet->Orbit(),
                Planet->Radius());

            AddObjectItem(
                EMissionNavObjectType::Planet,
                Index++,
                Primary,
                Secondary,
                Detail);

            ListIter<OrbitalBody> MoonIter = Planet->Satellites();
            while (++MoonIter)
            {
                OrbitalBody* Moon = MoonIter.value();
                if (!Moon)
                {
                    continue;
                }

                const FString MoonPrimary = FString::Printf(
                    TEXT("- %s"),
                    *FString(Moon->GetName()));

                const FString MoonSecondary = TEXT("MOON");
                const FString MoonDetail = FString::Printf(
                    TEXT("%s\n\nTYPE: MOON\nORBIT: %.0f\nRADIUS: %.0f"),
                    *FString(Moon->GetName()),
                    Moon->Orbit(),
                    Moon->Radius());

                AddObjectItem(
                    EMissionNavObjectType::Planet,
                    Index++,
                    MoonPrimary,
                    MoonSecondary,
                    MoonDetail);
            }
        }
    }
}

void UMissionNavDlg::BuildSectorObjects()
{
    if (!MissionPtr)
    {
        return;
    }

    StarSystem* System = bInMissionNavigation ? FindRuntimeSystemByName(SelectedSystemName) : MissionPtr->GetStarSystem();
    if (!System)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildSectorObjects: Mission star system is null"));
        return;
    }

    FString MissionRegionName = ANSI_TO_TCHAR(MissionPtr->GetRegion());
    MissionRegionName = MissionRegionName.TrimStartAndEnd();

    if (MissionRegionName.IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildSectorObjects: Mission region is empty"));
        return;
    }

    ListIter<OrbitalRegion> RegionIter = System->GetAllRegions();
    while (++RegionIter)
    {
        OrbitalRegion* Region = RegionIter.value();
        if (!Region)
        {
            continue;
        }

        const FString RegionName = FString(Region->GetName()).TrimStartAndEnd();

        if (!bInMissionNavigation && !RegionName.Equals(MissionRegionName, ESearchCase::IgnoreCase))
        {
            continue;
        }

        const FString Primary = RegionName;
        const FString Secondary = TEXT("SECTOR");
        const FString Detail = FString::Printf(
            TEXT("%s\n\nTYPE: SECTOR\nRADIUS: %.0f\nGRID: %.0f"),
            *RegionName,
            Region->Radius(),
            Region->GetGridSpace());

        AddObjectItem(
            EMissionNavObjectType::Sector,
            0,
            Primary,
            Secondary,
            Detail);

        if (!bInMissionNavigation) return;
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[MissionNavDlg] BuildSectorObjects: Mission region '%s' was not found in runtime system '%s'"),
        *MissionRegionName,
        *FString(System->GetName()));
}

void UMissionNavDlg::BuildMissionElementObjects(EMissionNavObjectType ObjectType)
{
    if (!MissionPtr)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildMissionElementObjects: MissionPtr is null"));
        return;
    }

    if (!ObjectListView)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionNavDlg] BuildMissionElementObjects: ObjectListView is null"));
        return;
    }

    const FString MissionRegion =
        FString(ANSI_TO_TCHAR(MissionPtr->GetRegion())).TrimStartAndEnd();

    UE_LOG(LogTemp, Warning,
        TEXT("[MissionNavDlg] BuildMissionElementObjects: Mission='%s' MissionRegion='%s' FilterType=%d"),
        MissionPtr ? *FString(MissionPtr->GetName()) : TEXT("NONE"),
        *MissionRegion,
        static_cast<int32>(ObjectType));

    auto IsFighterGroupType = [](ECOMBATGROUP_TYPE GroupType) -> bool
        {
            return
                GroupType == ECOMBATGROUP_TYPE::FIGHTER_SQUADRON ||
                GroupType == ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON ||
                GroupType == ECOMBATGROUP_TYPE::ATTACK_SQUADRON ||
                GroupType == ECOMBATGROUP_TYPE::LCA_SQUADRON;
        };

    auto IsStarshipGroupType = [](ECOMBATGROUP_TYPE GroupType) -> bool
        {
            return
                GroupType == ECOMBATGROUP_TYPE::CARRIER_GROUP ||
                GroupType == ECOMBATGROUP_TYPE::BATTLE_GROUP ||
                GroupType == ECOMBATGROUP_TYPE::DESTROYER_SQUADRON;
        };

    auto IsStationGroupType = [](ECOMBATGROUP_TYPE GroupType) -> bool
        {
            return
                GroupType == ECOMBATGROUP_TYPE::STATION ||
                GroupType == ECOMBATGROUP_TYPE::STARBASE ||
                GroupType == ECOMBATGROUP_TYPE::BATTERY ||
                GroupType == ECOMBATGROUP_TYPE::MINEFIELD;
        };

    auto GetIndicatorFromGroupType = [](ECOMBATGROUP_TYPE GroupType) -> FString
        {
            switch (GroupType)
            {
            case ECOMBATGROUP_TYPE::STATION:             return TEXT("ST");
            case ECOMBATGROUP_TYPE::STARBASE:            return TEXT("SB");
            case ECOMBATGROUP_TYPE::BATTERY:             return TEXT("SAM");
            case ECOMBATGROUP_TYPE::MINEFIELD:           return TEXT("MN");

            case ECOMBATGROUP_TYPE::CARRIER_GROUP:       return TEXT("CV");
            case ECOMBATGROUP_TYPE::BATTLE_GROUP:        return TEXT("CA");
            case ECOMBATGROUP_TYPE::DESTROYER_SQUADRON:  return TEXT("DD");

            case ECOMBATGROUP_TYPE::FIGHTER_SQUADRON:    return TEXT("VF");
            case ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON:  return TEXT("VF");
            case ECOMBATGROUP_TYPE::ATTACK_SQUADRON:     return TEXT("VA");
            case ECOMBATGROUP_TYPE::LCA_SQUADRON:        return TEXT("LC");

            default:
                return TEXT("UN");
            }
        };

    struct FRowData
    {
        FString Primary;
        FString Secondary;
        FString Detail;
        MissionElement* SourceElement = nullptr;
    };

    TArray<FRowData> Rows;

    ListIter<MissionElement> ElemIter = MissionPtr->GetElements();
    while (++ElemIter)
    {
        MissionElement* Elem = ElemIter.value();
        if (!Elem)
        {
            continue;
        }

        if (!ShouldShowMissionElementInBriefing(Elem))
        {
            continue;
        }

        const FString ElemRegion =
            FString(ANSI_TO_TCHAR(Elem->GetRegion())).TrimStartAndEnd();

        if (!ElemRegion.Equals(MissionRegion, ESearchCase::IgnoreCase))
        {
            continue;
        }

        CombatGroup* Group = Elem->GetCombatGroup();
        const bool bHasGroup = (Group != nullptr);
        const ECOMBATGROUP_TYPE GroupType =
            bHasGroup ? Group->GetType() : ECOMBATGROUP_TYPE::NONE;

        const bool bIsStation =
            Elem->IsStatic() ||
            (bHasGroup && IsStationGroupType(GroupType));

        const bool bIsStarship =
            Elem->IsStarship() ||
            (bHasGroup && IsStarshipGroupType(GroupType));

        const bool bIsFighter =
            Elem->IsSquadron() ||
            (bHasGroup && IsFighterGroupType(GroupType));

        bool bUseElement = false;
        FString TypeLabel;

        switch (ObjectType)
        {
        case EMissionNavObjectType::Station:
            bUseElement = bIsStation;
            TypeLabel = TEXT("STATION");
            break;

        case EMissionNavObjectType::Starship:
            bUseElement = bIsStarship;
            TypeLabel = TEXT("STARSHIP");
            break;

        case EMissionNavObjectType::Fighter:
            bUseElement = bIsFighter;
            TypeLabel = TEXT("FIGHTER");
            break;

        default:
            break;
        }

        UE_LOG(LogTemp, Warning,
            TEXT("[MissionNavDlg] Candidate Element: Name='%s' Region='%s' Static=%d Starship=%d Squadron=%d HasGroup=%d GroupType=%d Use=%d"),
            ANSI_TO_TCHAR(Elem->GetName()),
            *ElemRegion,
            Elem->IsStatic() ? 1 : 0,
            Elem->IsStarship() ? 1 : 0,
            Elem->IsSquadron() ? 1 : 0,
            bHasGroup ? 1 : 0,
            static_cast<int32>(GroupType),
            bUseElement ? 1 : 0);

        if (!bUseElement)
        {
            continue;
        }

        FString Primary =
            FString(ANSI_TO_TCHAR(Elem->GetName())).TrimStartAndEnd();

        FString Secondary = TEXT("UN");
        if (bHasGroup)
        {
            Secondary = GetIndicatorFromGroupType(GroupType);
        }
        else if (bIsFighter)
        {
            Secondary = TEXT("VF");
        }
        else if (bIsStarship)
        {
            Secondary = TEXT("CA");
        }
        else if (bIsStation)
        {
            Secondary = TEXT("ST");
        }
        if (ObjectType == EMissionNavObjectType::Fighter)
        {
            const int32 TotalCount = Elem->Count();

            FString FighterType =
                FString(ANSI_TO_TCHAR(Elem->GetName())).TrimStartAndEnd();

            if (const FShipDesign* Design = Elem->GetShipDesign())
            {
                if (!Design->DisplayName.IsEmpty())
                {
                    FighterType = Design->DisplayName;
                }
                else if (!Design->ShipName.IsEmpty())
                {
                    FighterType = Design->ShipName;
                }
            }

            if (TotalCount > 0)
            {
                Primary = FString::Printf(TEXT("%dx %s"), TotalCount, *FighterType);
            }
        }


        const FVector Loc = Elem->GetLocation();

        FString GroupLabel = TEXT("NONE");
        if (bHasGroup)
        {
            GroupLabel = UFormattingUtils::GetGroupTypeDisplayName(GroupType);
        }

        FRowData Row;
        Row.Primary = Primary;
        Row.Secondary = Secondary;
        Row.Detail = FString::Printf(
            TEXT("%s\n\nTYPE: %s\nREGION: %s\nLOCATION: X %.0f  Y %.0f  Z %.0f\nGROUP TYPE: %s"),
            *Primary,
            *TypeLabel,
            *ElemRegion,
            Loc.X,
            Loc.Y,
            Loc.Z,
            *GroupLabel);
        Row.SourceElement = Elem;

        Rows.Add(Row);

        UE_LOG(LogTemp, Warning,
            TEXT("[MissionNavDlg] ACCEPT ELEMENT: Name='%s' Secondary='%s'"),
            *Row.Primary,
            *Row.Secondary);
    }

    Rows.Sort([](const FRowData& A, const FRowData& B)
        {
            return A.Primary < B.Primary;
        });

    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        UMissionNavObjectListObject* Item = NewObject<UMissionNavObjectListObject>(this);
        if (!Item)
        {
            continue;
        }

        Item->InitObjectRow(
            ObjectType,
            Index,
            Rows[Index].Primary,
            Rows[Index].Secondary,
            Rows[Index].Detail);

        Item->SetSourceMissionElement(Rows[Index].SourceElement);

        ObjectItems.Add(Item);
        ObjectListView->AddItem(Item);

        UE_LOG(LogTemp, Warning,
            TEXT("[MissionNavDlg] AddItem: [%d] %s / %s Source=%s"),
            Index,
            *Rows[Index].Primary,
            *Rows[Index].Secondary,
            Rows[Index].SourceElement ? ANSI_TO_TCHAR(Rows[Index].SourceElement->GetName()) : TEXT("NULL"));
    }
}

void UMissionNavDlg::OnNavModeButtonSelected(UMenuButton* SelectedButton)
{
    if (!SelectedButton)
    {
        return;
    }

    const FString& Option = SelectedButton->MenuOption;

    if (Option == TEXT("GALAXY"))
    {
        SetNavMode(EMissionNavMode::GALAXY);
    }
    else if (Option == TEXT("SYSTEM"))
    {
        SetNavMode(EMissionNavMode::SYSTEM);
    }
    else if (Option == TEXT("SECTOR"))
    {
        // Force sector mode back to mission-region baseline.
        SelectedObjectItem = nullptr;

        if (ObjectListView)
        {
            ObjectListView->ClearSelection();
        }

        SetNavMode(EMissionNavMode::SECTOR);
    }
}

void UMissionNavDlg::OnNavModeButtonHovered(UMenuButton* HoveredButton)
{
}

void UMissionNavDlg::OnFilterButtonSelected(UMenuButton* SelectedButton)
{
    if (!SelectedButton)
    {
        return;
    }

    const FString& Option = SelectedButton->MenuOption;

    if (Option == TEXT("SYSTEM"))
    {
        SetNavMode(EMissionNavMode::GALAXY);
        SetFilterMode(EMissionNavFilterMode::SYSTEM);
    }
    else if (Option == TEXT("PLANET"))
    {
        SetNavMode(EMissionNavMode::SYSTEM);
        SetFilterMode(EMissionNavFilterMode::PLANET);
    }
    else if (Option == TEXT("SECTOR"))
    {
        SetNavMode(EMissionNavMode::SECTOR);
        SetFilterMode(EMissionNavFilterMode::SECTOR);
    }
    else if (Option == TEXT("STATION"))
    {
        SetNavMode(EMissionNavMode::SECTOR);
        SetFilterMode(EMissionNavFilterMode::STATION);
    }
    else if (Option == TEXT("STARSHIP"))
    {
        SetNavMode(EMissionNavMode::SECTOR);
        SetFilterMode(EMissionNavFilterMode::STARSHIP);
    }
    else if (Option == TEXT("FIGHTER"))
    {
        SetNavMode(EMissionNavMode::SECTOR);
        SetFilterMode(EMissionNavFilterMode::FIGHTER);
    }
}

void UMissionNavDlg::OnFilterButtonHovered(UMenuButton* HoveredButton)
{
}

void UMissionNavDlg::OnObjectSelectionChanged(UObject* SelectedItem)
{
    if (bUpdatingLiveList) return;
    SelectedObjectItem = Cast<UMissionNavObjectListObject>(SelectedItem);

    if (!SelectedObjectItem)
    {
        RefreshDetailPanel();
        return;
    }

    if (TerminalMode.IsSet())
    {
        if (TerminalMode.GetValue() == EMissionNavMode::SECTOR && SectorMapPanel && SelectedObjectItem->LiveShipId)
            SectorMapPanel->SelectLiveContact(SelectedObjectItem->LiveShipId, true);
        RefreshDetailPanel();
        return;
    }

    const EMissionNavObjectType ObjectType = SelectedObjectItem->GetObjectType();
    if (bInMissionNavigation && SelectedObjectItem->LiveShipId != 0)
    {
        SelectedSystemName = SelectedObjectItem->LiveSystem;
        LiveViewedSector = SelectedObjectItem->LiveSector;
        CurrentNavMode = EMissionNavMode::SECTOR;
        if (NavSwitcher) NavSwitcher->SetActiveWidgetIndex(static_cast<int32>(CurrentNavMode));
        SyncSubPanels();
        RefreshNavModeSelection();
        if (SectorMapPanel) SectorMapPanel->SelectLiveContact(SelectedObjectItem->LiveShipId, true);
        RefreshDetailPanel();
        return;
    }
    if (bInMissionNavigation && ObjectType == EMissionNavObjectType::Sector)
        LiveViewedSector = SelectedObjectItem->GetPrimaryText().TrimStartAndEnd();

    // -------------------------------------------------
    // SYSTEM
    // -------------------------------------------------
    if (ObjectType == EMissionNavObjectType::System)
    {
        const FString TargetSystemName =
            SelectedObjectItem->GetPrimaryText().TrimStartAndEnd();

        if (!TargetSystemName.IsEmpty())
        {
            SelectedSystemName = TargetSystemName;
        }

        if (SystemMapPanel)
        {
            SystemMapPanel->SetViewedSystemName(SelectedSystemName);
            SystemMapPanel->SetSelectedBodyName(TEXT(""));
            SystemMapPanel->ShowSystemOverview();
            SystemMapPanel->SetFocus();
        }

        CurrentNavMode = EMissionNavMode::SYSTEM;

        if (NavSwitcher)
        {
            NavSwitcher->SetActiveWidgetIndex(static_cast<int32>(EMissionNavMode::SYSTEM));
        }

        RefreshNavModeSelection();
        SyncSubPanels();
        RefreshDetailPanel();
        return;
    }

    // -------------------------------------------------
    // PLANET
    // -------------------------------------------------
    if (ObjectType == EMissionNavObjectType::Planet)
    {
        FString TargetName = SelectedObjectItem->GetPrimaryText();
        TargetName = TargetName.Replace(TEXT("- "), TEXT(""));
        TargetName = TargetName.TrimStartAndEnd();

        CurrentNavMode = EMissionNavMode::SYSTEM;

        if (NavSwitcher)
        {
            NavSwitcher->SetActiveWidgetIndex(static_cast<int32>(EMissionNavMode::SYSTEM));
        }

        if (SystemMapPanel)
        {
            if (!SelectedSystemName.IsEmpty())
            {
                SystemMapPanel->SetViewedSystemName(SelectedSystemName);
            }

            SystemMapPanel->SetSelectedBodyName(TargetName);
            SystemMapPanel->CenterOnBodyByName(TargetName);
            SystemMapPanel->SetFocus();
        }

        RefreshNavModeSelection();
        SyncSubPanels();
        RefreshDetailPanel();
        return;
    }

    // -------------------------------------------------
    // SECTOR OBJECTS (Sector / Station / Ship / Fighter)
    // -------------------------------------------------
    if (ObjectType == EMissionNavObjectType::Sector ||
        ObjectType == EMissionNavObjectType::Station ||
        ObjectType == EMissionNavObjectType::Starship ||
        ObjectType == EMissionNavObjectType::Fighter)
    {
        CurrentNavMode = EMissionNavMode::SECTOR;

        if (NavSwitcher)
        {
            NavSwitcher->SetActiveWidgetIndex(static_cast<int32>(EMissionNavMode::SECTOR));
        }

        RefreshNavModeSelection();
        SyncSubPanels();

        if (SectorMapPanel)
        {
            SectorMapPanel->SetFocus();

            // Selecting the region/sector row itself:
            if (ObjectType == EMissionNavObjectType::Sector)
            {
                SectorMapPanel->SetSelectedElement(nullptr);
            }
            else
            {
                MissionElement* SourceElem = SelectedObjectItem->GetSourceMissionElement();

                UE_LOG(LogTemp, Warning,
                    TEXT("[MissionNavDlg] OnObjectSelectionChanged: RowType=%d Row='%s' SourceElem=%s"),
                    static_cast<int32>(ObjectType),
                    *SelectedObjectItem->GetPrimaryText(),
                    SourceElem ? ANSI_TO_TCHAR(SourceElem->GetName()) : TEXT("NULL"));

                if (SourceElem)
                {
                    SectorMapPanel->SetSelectedElement(SourceElem);
                    SectorMapPanel->CenterOnElement(SourceElem);
                    SectorMapPanel->SetFocus();

                    UE_LOG(LogTemp, Warning,
                        TEXT("[MissionNavDlg] Centered directly on MissionElement='%s'"),
                        ANSI_TO_TCHAR(SourceElem->GetName()));
                }
                else
                {
                    UE_LOG(LogTemp, Warning,
                        TEXT("[MissionNavDlg] Selected row has no SourceMissionElement"));
                }
            }
        }

        RefreshDetailPanel();
        return;
    }

    RefreshDetailPanel();
}

void UMissionNavDlg::OnZoomInClicked()
{
    if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
    {
        GalaxyMapPanel->ZoomIn();
    }
    else if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
    {
        SystemMapPanel->ZoomIn();
    }
    else if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
    {
        SectorMapPanel->ZoomIn();
    }

    if (Manager)
    {
        Manager->NavZoomIn();
    }
}

void UMissionNavDlg::OnZoomOutClicked()
{
    if (CurrentNavMode == EMissionNavMode::GALAXY && GalaxyMapPanel)
    {
        GalaxyMapPanel->ZoomOut();
    }
    else if (CurrentNavMode == EMissionNavMode::SYSTEM && SystemMapPanel)
    {
        SystemMapPanel->ZoomOut();
    }
    else if (CurrentNavMode == EMissionNavMode::SECTOR && SectorMapPanel)
    {
        SectorMapPanel->ZoomOut();
    }

    if (Manager)
    {
        Manager->NavZoomOut();
    }
}

void UMissionNavDlg::HandleGalaxySystemSelected(const FString& InSystemName)
{
    if (InSystemName.IsEmpty())
    {
        return;
    }

    SelectedSystemName = InSystemName;
    ChartSelection=FNavigationDestination{ENavigationDestinationKind::System,InSystemName,InSystemName,{}};

    SyncGalaxyMissionAndSelectionState();
    SyncSubPanels();
    UpdateSystemDetailsPanel(SelectedSystemName);

    UE_LOG(LogTemp, Log,
        TEXT("[MissionNavDlg] HandleGalaxySystemSelected: Mission=%s Selected=%s"),
        *CurrentMissionSystemName,
        *SelectedSystemName);
}

void UMissionNavDlg::HandleGalaxySystemActivated(const FString& InSystemName)
{
    if (InSystemName.IsEmpty())
    {
        return;
    }

    SelectedSystemName = InSystemName;

    if (SystemMapPanel)
    {
        SystemMapPanel->SetViewedSystemName(SelectedSystemName);
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[MissionNavDlg] HandleGalaxySystemActivated: %s"),
        *SelectedSystemName);

    SetNavMode(EMissionNavMode::SYSTEM);
}

void UMissionNavDlg::HandleSectorMissionElementSelected(MissionElement* InElement)
{
    if (!InElement || !MissionPtr)
    {
        return;
    }

    auto NormalizeName = [](const FString& InName) -> FString
        {
            FString Name = InName.TrimStartAndEnd();

            TArray<FString> Parts;
            Name.ParseIntoArray(Parts, TEXT(" "), true);

            // Strip leading ordinal token: "1st", "2nd", "3rd", "4th", etc.
            if (Parts.Num() > 0)
            {
                const FString First = Parts[0].ToLower();

                const bool bLooksOrdinal =
                    First.EndsWith(TEXT("st")) ||
                    First.EndsWith(TEXT("nd")) ||
                    First.EndsWith(TEXT("rd")) ||
                    First.EndsWith(TEXT("th"));

                bool bAllDigitsPrefix = true;
                for (int32 i = 0; i < First.Len(); ++i)
                {
                    const TCHAR Ch = First[i];
                    if (!FChar::IsDigit(Ch))
                    {
                        if (i >= First.Len() - 2)
                        {
                            break;
                        }

                        bAllDigitsPrefix = false;
                        break;
                    }
                }

                if (bLooksOrdinal && bAllDigitsPrefix)
                {
                    Parts.RemoveAt(0);
                }
            }

            // Strip common trailing container words
            const TSet<FString> TrailingWords =
            {
                TEXT("station"),
                TEXT("starbase"),
                TEXT("battery"),
                TEXT("minefield"),
                TEXT("squadron"),
                TEXT("wing"),
                TEXT("group")
            };

            while (Parts.Num() > 0)
            {
                const FString Last = Parts.Last().ToLower();
                if (TrailingWords.Contains(Last))
                {
                    Parts.RemoveAt(Parts.Num() - 1);
                }
                else
                {
                    break;
                }
            }

            return FString::Join(Parts, TEXT(" ")).TrimStartAndEnd();
        };

    const FString ElementName = FString(ANSI_TO_TCHAR(InElement->GetName())).TrimStartAndEnd();
    const FString ElementRegion = FString(ANSI_TO_TCHAR(InElement->GetRegion())).TrimStartAndEnd().ToUpper();
    const FString MissionRegion = FString(ANSI_TO_TCHAR(MissionPtr->GetRegion())).TrimStartAndEnd().ToUpper();

    if (!ElementRegion.Equals(MissionRegion, ESearchCase::IgnoreCase))
    {
        return;
    }

    const FString NormalizedElementName = NormalizeName(ElementName);

    SelectedObjectItem = nullptr;

    for (UMissionNavObjectListObject* Item : ObjectItems)
    {
        if (!Item)
        {
            continue;
        }

        const EMissionNavObjectType ItemType = Item->GetObjectType();

        if (ItemType != EMissionNavObjectType::Station &&
            ItemType != EMissionNavObjectType::Starship &&
            ItemType != EMissionNavObjectType::Fighter)
        {
            continue;
        }

        const FString ItemPrimary = Item->GetPrimaryText().TrimStartAndEnd();
        const FString NormalizedItemPrimary = NormalizeName(ItemPrimary);

        if (ItemPrimary.Equals(ElementName, ESearchCase::IgnoreCase) ||
            NormalizedItemPrimary.Equals(NormalizedElementName, ESearchCase::IgnoreCase))
        {
            SelectedObjectItem = Item;

            if (ObjectListView)
            {
                ObjectListView->SetSelectedItem(Item);
            }

            break;
        }
    }

    if (SectorMapPanel)
    {
        SectorMapPanel->SetSelectedElement(InElement);
    }

    RefreshDetailPanel();
}

bool UMissionNavDlg::ShouldShowMissionElementInBriefing(const MissionElement* Elem) const
{
    if (!Elem || !MissionPtr)
    {
        return false;
    }

    const int32 ElemIFF = Elem->GetIFF();
    const MissionElement* Pilot = MissionPtr->GetPlayer();
    const int32 ObserverIFF = Pilot ? Pilot->GetIFF() : MissionPtr->GetTeam();

    if (ElemIFF == 0)
    {
        return true;
    }

    if (ElemIFF == ObserverIFF)
    {
        return true;
    }

    if (Elem->GetIntelLevel() >= EIntel::KNOWN)
    {
        return true;
    }

    return false;
}

TSharedRef<SWidget> UMissionNavDlg::RebuildWidget()
{
    // Native fallback for the in-flight host; Blueprint layouts remain intact.
    if(bInMissionNavigation && WidgetTree && !WidgetTree->RootWidget) {
        RuntimeHost=WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),TEXT("RuntimeHost"));
        WidgetTree->RootWidget=RuntimeHost;
    }
    return Super::RebuildWidget();
}

void UMissionNavDlg::ClearLiveNavigation()
{
    LiveContacts.Reset();
    ChartMemory = {};
    MissionPtr = nullptr;
    SourceElement = nullptr;
    SelectedObjectItem = nullptr;
    ObjectItems.Reset();
    if (ObjectListView) ObjectListView->ClearListItems();
    if (SectorMapPanel) SectorMapPanel->SetLiveNavigation(true);
    if (DetailBodyText) DetailBodyText->SetText(FText::GetEmpty());
    LastPlayerSector.Empty();
}

void UMissionNavDlg::NativeDestruct()
{
    if (SystemMapPanel)
        SystemMapPanel->SetMissionBodyPreviewActive(false);
    if (auto* S = Sim::GetSim()) S->OnMissionUnloading.Remove(MissionUnloadHandle);
    MissionUnloadHandle.Reset();
    if (bInMissionNavigation)
    {
        ClearLiveNavigation();
        if (SectorMapPanel)
        {
            SectorMapPanel->OnLiveContactSelected.Unbind();
            SectorMapPanel->OnRouteDrop.Unbind();
            SectorMapPanel->OnLiveRouteClick.Unbind();
        }
    }
    Super::NativeDestruct();
}

void UMissionNavDlg::NativeTick(const FGeometry& Geometry, float DeltaSeconds)
{
    Super::NativeTick(Geometry, DeltaSeconds);
    if (!bInMissionNavigation || !bMapPresentationActive) return;
    LiveRefreshElapsed += DeltaSeconds;
    if (LiveRefreshElapsed >= 0.25f)
    {
        LiveRefreshElapsed = 0;
        RefreshLiveNavigation();
    }
}

void UMissionNavDlg::RefreshLiveNavigation()
{
    auto* S = Sim::GetSim();
    Ship* Player = S && S->GetMission() ? S->GetPlayerShip() : nullptr;
    if (TerminalMode.IsSet() && Player)
        if (Ship* Carrier = Player->GetCarrier(); Carrier && !Carrier->IsDead() && Carrier->GetRegion())
            Player = Carrier;
    if (!Player || Player->IsDead() || !Player->GetRegion()) { ClearLiveNavigation(); return; }
    if (MissionPtr!=S->GetMission()) ChartMemory = {};
    ChartMemory.Begin(Player->GetIdentity());
    MissionPtr = S->GetMission();
    SimRegion* PlayerRegion = Player->GetRegion();
    const FString PlayerSector = ANSI_TO_TCHAR(PlayerRegion->GetName());
    const FString PlayerSystem = PlayerRegion->GetSystem() ? ANSI_TO_TCHAR(PlayerRegion->GetSystem()->GetName()) : TEXT("");
    const FString PlayerKey = PlayerSystem + TEXT("/") + PlayerSector;
    if (LastPlayerSector != PlayerKey || (TerminalMode.IsSet() && (SelectedSystemName != PlayerSystem || LiveViewedSector != PlayerSector)))
    {
        LastPlayerSector = PlayerKey;
        SelectedSystemName = PlayerSystem;
        if (const auto* Instance = TerminalMode.IsSet() ? nullptr : GetGameInstance())
            if (const auto* Runtime = Instance->GetSubsystem<USSWRuntimeSubsystem>())
                if (const auto& Route = Runtime->GetSelectedJumpRoute(); !Route.IsEmpty())
                    SelectedSystemName = Route.Last();
        CurrentMissionSystemName = PlayerSystem;
        LiveViewedSector = PlayerSector;
        SyncGalaxyMissionAndSelectionState();
        SyncSubPanels();
    }
    LiveContacts.Reset();
    TMap<Ship*,SimContact*> Picture;
    ListIter<SimContact> Reports = Player->GetContactList();
    while (++Reports) {
        SimContact* Report = Reports.value();
        if (Report && Report->GetShip() && Report->Age() > 0.)
            Picture.Add(Report->GetShip(),Report);
    }
    ListIter<SimRegion> Regions = S->GetRegions();
    while (++Regions)
    {
        SimRegion* Region = Regions.value();
        if (!Region || !Region->GetSystem()) continue;
        if (TerminalMode.IsSet() && (TerminalMode.GetValue() == EMissionNavMode::SECTOR
            ? Region != PlayerRegion : Region->GetSystem() != PlayerRegion->GetSystem())) continue;
        ListIter<Ship> Ships = Region->GetShips();
        while (++Ships)
        {
            Ship* Vessel = Ships.value();
            if (!Vessel || Vessel->IsDead()) continue;
            const bool bFriendly = Vessel == Player || Vessel->GetIFF() == 0 || Vessel->GetIFF() == Player->GetIFF();
            SimContact* Report = bFriendly ? nullptr : Picture.FindRef(Vessel);
            const bool bCharted = Vessel->IsStatic() && Vessel->GetElement() &&
                Vessel->GetElement()->GetIntelLevel() > EIntel::KNOWN;
            if (!bFriendly && !Report && !bCharted) continue;
            const FVector Position = Report ? Report->Location() : Vessel->GetLocation();
            const bool bUnknown = Report && Report->GetIFF(Player) < 0;
            auto& Contact = LiveContacts.AddDefaulted_GetRef();
            Contact.Id = static_cast<uint32>(Vessel->GetIdentity());
            Contact.Name = ANSI_TO_TCHAR(Vessel->GetName());
            Contact.ClassName = ANSI_TO_TCHAR(Vessel->GetShipClassName());
            Contact.DesignName = Vessel->Design() ? ANSI_TO_TCHAR(Vessel->Design()->name) : Contact.ClassName;
            Contact.System = ANSI_TO_TCHAR(Region->GetSystem()->GetName());
            Contact.Sector = ANSI_TO_TCHAR(Region->GetName());
            if (bUnknown) {
                Contact.Name = TEXT("Unidentified contact");
                Contact.ClassName = TEXT("Unknown");
                Contact.DesignName.Reset();
            }
            if (Report && !Report->HasFix()) Contact.Name += TEXT(" (estimated)");
            Contact.Location = OtherHand(Position);
            Contact.bLocal = Region == PlayerRegion;
            Contact.bPlayer = Vessel == Player;
            Contact.Distance = Contact.bLocal ? FVector::Distance(Player->GetLocation(), Position) : 0;
            Contact.Type = Vessel->IsStatic() ? EMissionNavObjectType::Station
                : Vessel->IsStarship() ? EMissionNavObjectType::Starship
                : Vessel->IsDropship() ? EMissionNavObjectType::Fighter : EMissionNavObjectType::None;
            Contact.Color = SFighterHUDDetails::IdentificationColor(bUnknown ? -1000 : Vessel->GetIFF(), Player->GetIFF());
            if (Report) {
                auto Measurement=Report->LastMeasurement();
                ChartMemory.Observe(Contact,Report->ObservationTime(),OtherHand(Measurement),bUnknown);
            }
        }
    }
    // Stable order keeps rows and scroll position steady while ships move.
    LiveContacts.Sort([](const FLiveNavigationContact& A, const FLiveNavigationContact& B) { return A.Id < B.Id; });
    TArray<FLiveNavigationWaypoint> Waypoints;
    ListIter<Instruction> Plan = Player->GetFlightPlan();
    int32 Number = 0;
    while (++Plan)
    {
        Instruction* Point = Plan.value();
        if (!Point) continue;
        ++Number;
        if (SelectedSystemName != PlayerSystem) continue;
        auto& Waypoint = Waypoints.AddDefaulted_GetRef();
        Waypoint.Location = Point->GetLocation();
        Waypoint.Sector = ANSI_TO_TCHAR(Point->GetRegionName());
        Waypoint.PlanIndex = Number - 1;
        Waypoint.Label = FString::Printf(TEXT("%sNAV %d %hs"),
            Waypoint.PlanIndex == SelectedLiveWaypoint ? TEXT("> ") : TEXT(""), Number, Point->GetDescription());
        if (auto* Anchor = Point->GetRouteAnchor()) Waypoint.Label += FString::Printf(TEXT(" / %hs"), Anchor->GetName());
        Waypoint.bNext = Point == Player->GetNextNavPoint();
    }
    if (SectorMapPanel) SectorMapPanel->bRouteEditable = CanEditFlightPlan();
    if (SectorMapPanel) {
        auto Chart=LiveContacts;
        ChartMemory.Append(Game::GetGameTime(),Chart);
        SectorMapPanel->SetLiveNavigationData(Chart, Waypoints);
    }
    if (GetCurrentObjectType() >= EMissionNavObjectType::Station) BuildLiveObjects(GetCurrentObjectType());
}

void UMissionNavDlg::BuildLiveObjects(EMissionNavObjectType Type)
{
    if (!ObjectListView) return;
    TGuardValue<bool> Guard(bUpdatingLiveList, true);
    const uint32 SelectedId = SelectedObjectItem ? SelectedObjectItem->LiveShipId : 0;
    TArray<UMissionNavObjectListObject*> Rows;
    for (const auto& Contact : LiveContacts)
    {
        if (Contact.Type != Type) continue;
        UMissionNavObjectListObject* Row = nullptr;
        for (auto& ExistingRow : ObjectItems)
            if (ExistingRow && ExistingRow->LiveShipId == Contact.Id) { Row = ExistingRow; break; }
        if (!Row) Row = NewObject<UMissionNavObjectListObject>(this);
        const FString Range = Contact.bLocal ? FString::Printf(TEXT("%.1f KM"), Contact.Distance / 1000) : Contact.Sector;
        Row->InitObjectRow(Type, Rows.Num(), Contact.Name, Range,
            FString::Printf(TEXT("%s%s\n%s\n%s System / %s Sector\n\nX %.1f  Y %.1f  Z %.1f km\n%s"),
                *Contact.Name, Contact.bPlayer ? TEXT(" (YOU)") : TEXT(""), *Contact.ClassName,
                *Contact.System, *Contact.Sector, Contact.Location.X/1000, Contact.Location.Y/1000,
                Contact.Location.Z/1000, *Range));
        Row->LiveShipId = Contact.Id;
        Row->LiveSystem = Contact.System;
        Row->LiveSector = Contact.Sector;
        Rows.Add(Row);
        if (auto* Entry = ObjectListView->GetEntryWidgetFromItem<UMissionNavObjectLVElement>(Row))
            Entry->RefreshLiveText();
    }
    bool Changed = Rows.Num() != ObjectItems.Num();
    if (!Changed) for (int32 Index = 0; Index < Rows.Num(); ++Index)
        if (ObjectItems[Index] != Rows[Index]) { Changed = true; break; }
    if (Changed)
    {
        ObjectListView->ClearListItems();
        ObjectItems.Reset();
        for (auto* Row : Rows) { ObjectItems.Add(Row); ObjectListView->AddItem(Row); }
    }
    SelectedObjectItem = nullptr;
    for (auto* Row : Rows) if (Row->LiveShipId == SelectedId) SelectedObjectItem = Row;
    if (Changed && SelectedObjectItem) ObjectListView->SetSelectedItem(SelectedObjectItem);
    RefreshDetailPanel();
}

void UMissionNavDlg::HandleLiveContactSelected(uint32 Id)
{
    for (const auto& Contact : LiveContacts)
    {
        if (Contact.Id != Id) continue;
        if (Contact.Type == EMissionNavObjectType::Station)
            ChartSelection = FNavigationDestination{
                ENavigationDestinationKind::Station, Contact.System, Contact.Name, Contact.Sector};
        CurrentFilterMode = Contact.Type == EMissionNavObjectType::Station ? EMissionNavFilterMode::STATION
            : Contact.Type == EMissionNavObjectType::Starship ? EMissionNavFilterMode::STARSHIP : EMissionNavFilterMode::FIGHTER;
        RefreshFilterSelection();
        BuildLiveObjects(Contact.Type);
        for (auto& Row : ObjectItems) if (Row && Row->LiveShipId == Id)
        {
            // A map click selects without unexpectedly recentering the map.
            TGuardValue<bool> Guard(bUpdatingLiveList, true);
            SelectedObjectItem = Row;
            ObjectListView->SetSelectedItem(Row);
            RefreshDetailPanel();
            break;
        }
        break;
    }
}


// +--------------------------------------------------------------------+
// Live nav editing (legacy MapView ship menu)

static Instruction* LiveNavAt(Ship* Player, int32 Index)
{
    if (!Player || Index < 0) return nullptr;
    List<Instruction>& Plan = Player->GetFlightPlan();
    if (Index >= Plan.size()) return nullptr;
    return Plan.at(Index);
}

void UMissionNavDlg::HandleLiveRouteClick(int32 Index, FVector2D MapPoint, bool bAdd, bool bMove)
{
    if (!CanEditFlightPlan()) return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!bInMissionNavigation || !Player || Player->IsDead() || Player->IsDying() || !Player->GetRegion()) return;
    if (Index != INDEX_NONE)
    {
        SelectedNavIdentity = LiveNavAt(Player, Index);
        SelectedLiveWaypoint = Index;
        RefreshLiveNavigation();
        return;
    }

    SimRegion* Region = Player->GetRegion();
    if (!SectorMapPanel || SectorMapPanel->GetViewedSectorName() != ANSI_TO_TCHAR(Region->GetName()) ||
        !FMath::IsFinite(MapPoint.X) || !FMath::IsFinite(MapPoint.Y))
        return;

    if (bAdd)
    {
        AddLiveNavPoint(FVector(MapPoint.X, MapPoint.Y, OtherHand(Player->GetLocation()).Z));
    }
    else if (bMove)
    {
        if (Instruction* Point = LiveNavAt(Player, SelectedLiveWaypoint))
        {
            if (Point->GetRegion() != Region) return;
            if (Point != SelectedNavIdentity) return;
            const FVector NewLocation(MapPoint.X, MapPoint.Y, Point->GetLocation().Z);
            if (auto* Anchor = Point->GetRouteAnchor())
                Point->FollowContact(Anchor, NewLocation - OtherHand(Anchor->GetLocation()));
            else Point->SetLocation(NewLocation);
            RefreshLiveNavigation();
        }
    }
}

bool UMissionNavDlg::IsPlacing() const { return SectorMapPanel && SectorMapPanel->bPlaceNav; }
void UMissionNavDlg::TogglePlacement()
{
    if (SectorMapPanel && CanEditFlightPlan()) SectorMapPanel->bPlaceNav = !SectorMapPanel->bPlaceNav;
}

void UMissionNavDlg::DropNav(int32 Index, FVector2D Position, uint32 Anchor, bool bDelete)
{
    if (!CanEditFlightPlan() || !SectorMapPanel || Position.ContainsNaN()) return;
    auto* Player = Sim::GetSim()->GetPlayerShip();
    auto* Region = Player->GetRegion();
    if (!Region || SectorMapPanel->GetViewedSectorName() != UTF8_TO_TCHAR(Region->GetName())) return;
    if (Index == INDEX_NONE)
    {
        if (!Anchor) HandleLiveRouteClick(INDEX_NONE, Position, true, false);
        else for (const auto& Contact : LiveContacts)
        {
            if (Contact.Id != Anchor || !Contact.bLocal || Contact.bPlayer) continue;
            Ship* Vessel = Sim::GetSim()->FindShip(TCHAR_TO_UTF8(*Contact.Name), Region->GetName());
            if (!Vessel || Vessel == Player || Vessel->IsDead() || Vessel->IsDying() || uint32(Vessel->GetIdentity()) != Anchor) return;
            const FVector Offset = (Player->GetLocation() - Vessel->GetLocation()).GetSafeNormal() *
                FMath::Max(2500., Vessel->GetNavigationHullRadius() * 2.);
            InsertRoutePoint(OtherHand(Vessel->GetLocation() + Offset), Vessel);
            return;
        }
        return;
    }
    if (Index != SelectedLiveWaypoint || !SelectedNavIdentity || LiveNavAt(Player, Index) != SelectedNavIdentity) return;
    if (bDelete) DeleteSelectedLiveNavPoint();
    else HandleLiveRouteClick(INDEX_NONE, Position, false, true);
}

void UMissionNavDlg::AddLiveNavPoint(FVector Location) { InsertRoutePoint(Location, nullptr); }

void UMissionNavDlg::InsertRoutePoint(FVector Location, Ship* Anchor)
{
    if (!CanEditFlightPlan()) return;
    if (!bInMissionNavigation) return;
    Sim* S = Sim::GetSim();
    Ship* Player = S ? S->GetPlayerShip() : nullptr;
    if (!Player || Player->IsDead() || !Player->GetRegion()) return;

    Instruction* Prior = Player->GetNextNavPoint();
    Instruction* Nav = new Instruction(Player->GetRegion(), Location);
    Nav->SetSpeed(500);
    if (Prior)
    {
        Nav->SetAction(Prior->GetAction());
        Nav->SetFormation(Prior->GetFormation());
        Nav->SetSpeed(Prior->GetSpeed());
        Nav->SetTarget(Prior->GetTarget());
    }
    if (Anchor) Nav->FollowContact(Anchor, Location - OtherHand(Anchor->GetLocation()));
    Player->AddNavPoint(Nav, Prior);
    SelectedLiveWaypoint = INDEX_NONE;
    RefreshLiveNavigation();
}

void UMissionNavDlg::DeleteSelectedLiveNavPoint()
{
    if (!CanEditFlightPlan()) return;
    if (!bInMissionNavigation) return;
    Sim* S = Sim::GetSim();
    Ship* Player = S ? S->GetPlayerShip() : nullptr;
    if (!Player) return;
    Instruction* Nav = LiveNavAt(Player, SelectedLiveWaypoint);
    if (!Nav || Nav != SelectedNavIdentity) return;
    SelectedNavIdentity = nullptr;
    Player->DelNavPoint(Nav);
    SelectedLiveWaypoint = INDEX_NONE;
    RefreshLiveNavigation();
}

void UMissionNavDlg::ClearLiveFlightPlan()
{
    if (!CanEditFlightPlan()) return;
    if (!bInMissionNavigation) return;
    Sim* S = Sim::GetSim();
    Ship* Player = S ? S->GetPlayerShip() : nullptr;
    if (!Player) return;
    Player->ClearFlightPlan();
    RefreshLiveNavigation();
}

void UMissionNavDlg::SetLiveNavAction(int32 WaypointIndex, EInstruction Action)
{
    if (!CanEditFlightPlan()) return;
    if (Instruction* Nav = LiveNavAt(Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr, WaypointIndex))
    {
        Nav->SetAction(Action);
        RefreshLiveNavigation();
    }
}

void UMissionNavDlg::SetLiveNavSpeed(int32 WaypointIndex, int32 Speed)
{
    if (!CanEditFlightPlan()) return;
    if (Instruction* Nav = LiveNavAt(Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr, WaypointIndex))
    {
        Nav->SetSpeed(Speed);
        RefreshLiveNavigation();
    }
}

void UMissionNavDlg::SetLiveNavHold(int32 WaypointIndex, float HoldSeconds)
{
    if (!CanEditFlightPlan()) return;
    if (Instruction* Nav = LiveNavAt(Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr, WaypointIndex))
    {
        Nav->SetHoldTime(HoldSeconds);
        RefreshLiveNavigation();
    }
}

void UMissionNavDlg::SetLiveNavFormation(int32 WaypointIndex, int32 Formation)
{
    if (!CanEditFlightPlan()) return;
    if (Instruction* Nav = LiveNavAt(Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr, WaypointIndex))
    {
        Nav->SetFormation((INSTRUCTION_FORMATION)Formation);
        RefreshLiveNavigation();
    }
}
