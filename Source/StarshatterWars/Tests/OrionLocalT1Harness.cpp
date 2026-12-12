#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MissionBriefingDlg.h"
#include "MenuScreen.h"
#include "HUDSounds.h"
#include "TimerManager.h"
#include "AgentCatalogSubsystem.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "OrionShipActor.h"
#include "Ship.h"
#include "Sim.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"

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
FAutoConsoleCommandWithWorldAndArgs TestNativeAudioPlayback(
    TEXT("SSW.Test.NativeAudioPlayback"), TEXT("Exercise the Unreal HUD sound cues in standalone editor play."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
    {
        if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone) return;
        HUDSounds::PlaySound(HUDSounds::SND_TAC_ACCEPT);
        HUDSounds::PlaySound(HUDSounds::SND_RED_ALERT);
        UE_LOG(LogTemp, Display, TEXT("NativeAudioQA: requested tactical accept and red-alert loop"));
        FTimerHandle StopTimer;
        World->GetTimerManager().SetTimer(StopTimer, []
        {
            HUDSounds::StopSound(HUDSounds::SND_RED_ALERT);
            UE_LOG(LogTemp, Display, TEXT("NativeAudioQA: stopped red-alert loop"));
        }, 2.f, false);
    }));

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
void ClickLocalT1Launch(const TArray<FString>&, UWorld* World)
{
    auto* Game = World ? Cast<USSWGameInstance>(World->GetGameInstance()) : nullptr;
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !Game || !Game->IsTrainingTestSession() || !FSlateApplication::IsInitialized())
        return;

    const auto* Viewport = World->GetGameViewport();
    const auto Widget = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
    if (!Widget)
        return;

    auto& Slate = FSlateApplication::Get();
    const FGeometry& Geometry = Widget->GetCachedGeometry();
    const FVector2D Center = Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5);
    const FWidgetPath Path = Slate.LocateWindowUnderMouse(Center, Slate.GetInteractiveTopLevelWindows());
    bool bFoundHUD = false;
    FString HitPath;
    for (int32 Index = 0; Index < Path.Widgets.Num(); ++Index)
    {
        const FString Type = Path.Widgets[Index].Widget->GetTypeAsString();
        bFoundHUD |= Type == TEXT("SFighterHUDDetails");
        HitPath += Type + TEXT(" ");
    }
    if (!bFoundHUD)
    {
        UE_LOG(LogTemp, Warning, TEXT("T1_HUD_CLICK no HUD in hit path: %s"), *HitPath);
        return;
    }

    const TSet<FKey> Buttons{EKeys::LeftMouseButton};
    const FPointerEvent Pointer(0, 0, Center, Center, Buttons, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
    const bool bHandled = Slate.RoutePointerDownEvent(Path, Pointer).IsEventHandled();
    UE_LOG(LogTemp, Display, TEXT("T1_HUD_CLICK handled=%d path=%s"), bHandled, *HitPath);
}

FAutoConsoleCommandWithWorldAndArgs ClickLocalT1LaunchCommand(
    TEXT("SSW.Test.ClickLocalT1Launch"), TEXT("Route a click through the isolated PIE Launch HUD."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&ClickLocalT1Launch));
FAutoConsoleCommandWithWorldAndArgs StartLocalT1Command(
    TEXT("SSW.Test.StartLocalT1"), TEXT("Start authored T1 in standalone PIE."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&StartLocalT1));
}
#endif
