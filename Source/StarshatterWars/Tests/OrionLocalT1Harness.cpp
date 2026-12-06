#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MissionBriefingDlg.h"
#include "MenuScreen.h"
#include "AgentCatalogSubsystem.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "OrionShipActor.h"
#include "Ship.h"
#include "Sim.h"

namespace
{
void StartLocalT1(const TArray<FString>&, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone)
        return;
    auto* Game = Cast<USSWGameInstance>(World->GetGameInstance());
    if (!Game)
        return;

    auto* Catalog = Game->GetSubsystem<UAgentCatalogSubsystem>();
    auto* Runtime = Game->GetSubsystem<USSWRuntimeSubsystem>();
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMenuScreen::StaticClass(), false);
    auto* Menu = Widgets.IsEmpty() ? nullptr : Cast<UMenuScreen>(Widgets[0]);
    if (!Menu || !Catalog || !Runtime)
    {
        UE_LOG(LogTemp, Error, TEXT("T1_LOCAL missing menu, catalog, or runtime"));
        return;
    }

    Game->BeginTrainingTest();
    Mission* Scenario = Catalog->GetMission(101);
    Campaign* Repository = Catalog->GetRepository(101);
    if (!Scenario || !Repository)
    {
        UE_LOG(LogTemp, Error, TEXT("T1_LOCAL authored training scenario unavailable"));
        return;
    }

    Runtime->SetGameMode(EGameMode::PREP);
    TGuardValue<bool> SkipPreparation(Menu->bSkipMissionPreparation, true);
    Menu->ShowStandaloneMissionDlg(Scenario, Repository);
    if (auto* Briefing = Cast<UMissionBriefingDlg>(Menu->GetCurrentDialog()))
        Briefing->OnCommit();
}
void SampleLocalT1(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone)
        return;
    const auto* Game = Cast<USSWGameInstance>(World->GetGameInstance());
    auto* Simulation = Sim::GetSim();
    auto* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Game || !Game->IsTrainingTestSession() || !Player)
        return;

    const auto* Carrier = Player->GetCarrier();
    const auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    const auto* Fighter = Player->GetNativePresentation();
    const FVector Relative = Orion && Fighter
        ? Orion->GetActorTransform().InverseTransformPosition(Fighter->GetActorLocation()) : FVector::ZeroVector;
    const bool CanLaunch = Simulation->CanRequestPlayerCarrierLaunch();
    const bool Requested = Args.Contains(TEXT("request")) && Simulation->RequestPlayerCarrierLaunch();
    const FString Label = Args.IsEmpty() ? TEXT("sample") : Args[0];
    UE_LOG(LogTemp, Display, TEXT("T1_LAUNCH %s actor=%s phase=%d docked=%d held=%d ready=%d requested=%d relative=%.3f,%.3f,%.3f"),
        *Label, *GetNameSafe(Fighter), static_cast<int32>(Player->GetFlightPhase()), Player->GetDock() != nullptr,
        Orion && Orion->HoldsBoardingLaunch(*Player), CanLaunch, Requested, Relative.X, Relative.Y, Relative.Z);
}

FAutoConsoleCommandWithWorldAndArgs SampleLocalT1Command(
    TEXT("SSW.Test.SampleLocalT1"), TEXT("Sample the isolated PIE pilot launch state, optionally requesting launch."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SampleLocalT1));
FAutoConsoleCommandWithWorldAndArgs StartLocalT1Command(
    TEXT("SSW.Test.StartLocalT1"), TEXT("Start authored T1 in standalone PIE."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&StartLocalT1));
}
#endif
