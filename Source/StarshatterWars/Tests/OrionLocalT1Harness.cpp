#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MissionBriefingDlg.h"
#include "MenuScreen.h"
#include "AgentCatalogSubsystem.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"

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
FAutoConsoleCommandWithWorldAndArgs StartLocalT1Command(
    TEXT("SSW.Test.StartLocalT1"), TEXT("Start authored T1 in standalone PIE."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&StartLocalT1));
}
#endif
