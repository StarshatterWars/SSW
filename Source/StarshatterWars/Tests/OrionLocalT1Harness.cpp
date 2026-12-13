#if WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "HAL/IConsoleManager.h"
#include "MissionBriefingDlg.h"
#include "HUDSounds.h"
#include "TimerManager.h"
#include "MenuScreen.h"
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
#include "Components/ChildActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "OrionArmorVariants.h"
#include "PlayerWardrobeDlg.h"
#include "PlayerDlg.h"
#include "AgentsDlg.h"
#include "OrionReadyRoomTerminal.h"
#include "PersonnelSlidingDoor.h"
#include "ShipStoreSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "../StarshatterWarsCharacter.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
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
TSharedPtr<SButton> FindWardrobeButton(const TSharedRef<SWidget>& Widget, const FText& Label, TSharedPtr<SButton> Button = {})
{
    if (Widget->GetType() == TEXT("SButton"))
        Button = StaticCastSharedRef<SButton>(Widget);
    if (Button && Widget->GetType() == TEXT("STextBlock") && StaticCastSharedRef<STextBlock>(Widget)->GetText().EqualTo(Label))
        return Button;
    if (auto* Children = Widget->GetChildren())
        for (int32 Index = 0; Index < Children->Num(); ++Index)
            if (auto Found = FindWardrobeButton(Children->GetChildAt(Index), Label, Button))
                return Found;
    return nullptr;
}

void TestNewPilotTraining(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;

    auto* Players = World->GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    const auto* Catalog = World->GetGameInstance()->GetSubsystem<UAgentCatalogSubsystem>();
    if (!Catalog || !Players || !Players->HasLoaded() || Players->GetPlayerInfo().Campaign != 0)
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_NEW_TRAINING_FAIL profile is not a new pilot"));
        return;
    }

    TArray<UUserWidget*> Widgets;
    if (!Args.IsEmpty() && Args[0] == TEXT("start"))
    {
        UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMenuScreen::StaticClass(), false);
        if (auto* Menu = Widgets.IsEmpty() ? nullptr : Cast<UMenuScreen>(Widgets[0]))
            Menu->StartFreeFlight();
        return;
    }
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMissionBriefingDlg::StaticClass(), false);
    auto* Briefing = Widgets.IsEmpty() ? nullptr : Cast<UMissionBriefingDlg>(Widgets[0]);
    if (!Briefing || !Briefing->OpenOrionReadyRoomTerminal(EOrionReadyRoomScreen::Agents))
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_NEW_TRAINING_FAIL ready room terminal unavailable"));
        return;
    }

    Widgets.Reset();
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UAgentsDlg::StaticClass(), false);
    for (auto* Widget : Widgets)
        if (const auto Slate = Widget->GetCachedWidget())
            if (const auto Accept = FindWardrobeButton(Slate.ToSharedRef(), INVTEXT("ACCEPT OPERATION LIVE FIRE"));
                Accept && Accept->IsEnabled())
            {
                Accept->SimulateClick();
                if (Players->GetPlayerInfo().Campaign == 1 && Players->LoadPlayer() &&
                    Players->GetPlayerInfo().Campaign == 1)
                {
                    const FText LessonLabel = FText::Format(INVTEXT("T{0}  {1}"), FText::AsNumber(1), Catalog->GetMissionTitle(101));
                    const auto Lesson = FindWardrobeButton(Slate.ToSharedRef(), LessonLabel);
                    if (!Lesson || !Lesson->IsEnabled())
                    {
                        UE_LOG(LogTemp, Error, TEXT("ORION_NEW_TRAINING_FAIL saved campaign did not make T1 selectable"));
                        return;
                    }
                    Lesson->SimulateClick();
                    UE_LOG(LogTemp, Display, TEXT("ORION_NEW_TRAINING_PASS accepted, reloaded and opened T1"));
                    return;
                }
                break;
            }
    UE_LOG(LogTemp, Error, TEXT("ORION_NEW_TRAINING_FAIL campaign was not accepted and saved"));
}

FAutoConsoleCommandWithWorldAndArgs TestNewPilotTrainingCommand(
    TEXT("SSW.Test.OrionNewTraining"), TEXT("Check Operation Live Fire acceptance from the Orion terminal with a fresh isolated profile."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&TestNewPilotTraining));

void TestOrionCabinDress(const TArray<FString>&, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;

    auto* Controller = World->GetFirstPlayerController();
    auto* Pilot = Controller ? Cast<AStarshatterWarsCharacter>(Controller->GetPawn()) : nullptr;
    if (!Pilot || !Pilot->ChangeOrionPilotToBaseLayer() || Pilot->IsOrionPilotDressed())
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_DRESS_FAIL base layer unavailable"));
        return;
    }
    const FVector Position = Pilot->GetActorLocation();
    auto* Door = World->SpawnActor<APersonnelSlidingDoor>(Position + FVector(130, 0, 0), FRotator::ZeroRotator);
    auto* Keypad = World->SpawnActor<AActor>(Position + FVector(130, 35, 0), FRotator(0, -90, 0));
    if (!Door || !Keypad)
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_DRESS_FAIL could not stage a test door"));
        Pilot->RestoreOrionPilotOutfit();
        if (Door) Door->Destroy();
        if (Keypad) Keypad->Destroy();
        return;
    }

    Door->ConfigureBerthAccess(*Keypad);
    const bool bStayedClosed = !Door->IsOpeningOrOpen();
    const bool bRestored = Pilot->RestoreOrionPilotOutfit() && Pilot->IsOrionPilotDressed();
    Door->Tick(0.f);
    const bool bOpenedDressed = Door->IsOpeningOrOpen();
    Door->Destroy();
    Keypad->Destroy();
    if (bStayedClosed && bRestored && bOpenedDressed)
    {
        UE_LOG(LogTemp, Display, TEXT("ORION_DRESS_PASS exit blocked in base layer and released when dressed"));
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_DRESS_FAIL closed=%d restored=%d open=%d"),
            bStayedClosed, bRestored, bOpenedDressed);
    }
}

FAutoConsoleCommandWithWorldAndArgs TestOrionCabinDressCommand(
    TEXT("SSW.Test.OrionCabinDress"), TEXT("Verify the Orion berth exit in base-layer and dressed states."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&TestOrionCabinDress));

void TestLocalWardrobe(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;
    auto* Game = Cast<USSWGameInstance>(World->GetGameInstance());
    auto* Controller = World->GetFirstPlayerController();
    auto* Pilot = Controller ? Cast<AStarshatterWarsCharacter>(Controller->GetPawn()) : nullptr;
    const auto* Pack = Args.Num() == 1 ? OrionArmorVariants::FindPack(FName(*Args[0])) : nullptr;
    if (!Game || !Pilot || !Pack)
        return;

    auto* Players = Game->GetSubsystem<UStarshatterPlayerSubsystem>();
    auto* Store = Game->GetSubsystem<UShipStoreSubsystem>();
    const FName Id(Pack->Id);
    FText Reason;
    if (!Players || !Players->HasLoaded() || !Store || !Store->RefreshCatalog(Reason))
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST Catalog: %s"), *Reason.ToString());
        return;
    }
    auto& Profile = Players->GetMutablePlayerInfo();
    auto& Balance = Profile.Economy.Wallets.FindOrAdd(FEconomyLedger::Pilot());
    Balance = FMath::Max(Balance, int64(5000));
    const int64 Before = Balance;
    const auto* Offer = Store->GetOffers().FindByPredicate([Id](const auto& Entry){ return Entry.Id == Id; });
    if (!Offer || !Store->Purchase(Id, 1, Offer->Price, Reason) || !Profile.OwnedClothing.Contains(Id) ||
        Profile.Economy.Wallets.FindRef(FEconomyLedger::Pilot()) >= Before || Store->Stored(Id) != 0)
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST %s Purchase: %s"), Pack->Id, *Reason.ToString());
        return;
    }

    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMissionBriefingDlg::StaticClass(), false);
    auto* Briefing = Widgets.IsEmpty() ? nullptr : Cast<UMissionBriefingDlg>(Widgets[0]);
    if (!Briefing || !Briefing->OpenOrionWardrobe(*Pilot))
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST %s Wardrobe did not open"), Pack->Id);
        return;
    }

    Widgets.Reset();
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UPlayerWardrobeDlg::StaticClass(), false);
    const FText Label = FText::Format(INVTEXT("Wear {0}"), FText::FromString(Pack->DisplayName));
    TSharedPtr<SButton> Equip;
    for (const auto* Widget : Widgets)
    {
        const auto Slate = Widget->GetCachedWidget();
        if (!Slate)
            continue;
        if (auto Tab = FindWardrobeButton(Slate.ToSharedRef(), INVTEXT("Uniforms")))
            Tab->SimulateClick();
        if ((Equip = FindWardrobeButton(Slate.ToSharedRef(), Label)))
            break;
    }
    if (!Equip)
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST %s Equip button missing"), Pack->Id);
        return;
    }
    Equip->SimulateClick();

    const auto IsVisual = [Pilot, Pack]()
    {
        TInlineComponentArray<UChildActorComponent*> Parts(Pilot);
        for (const auto* Part : Parts)
            if (const auto* Appearance = Part->GetChildActor(); Appearance && Appearance->GetClass()->GetName().Contains(Pack->PilotName))
                return true;
        return false;
    };
    if (Profile.EquippedArmorVariant != Id || !IsVisual())
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST %s Equip failed"), Pack->Id);
        return;
    }

    Profile.EquippedArmorVariant = NAME_None;
    Pilot->RestoreOrionPilotOutfit();
    if (IsVisual() || !Players->LoadPlayer() || Players->GetPlayerInfo().EquippedArmorVariant != Id ||
        !Pilot->RestoreOrionPilotOutfit() || !IsVisual())
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_TEST %s Reload failed"), Pack->Id);
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("ORION_SHOP_TEST_PASS %s purchase, wardrobe button, save reload"), Pack->Id);
}

FAutoConsoleCommandWithWorldAndArgs TestLocalWardrobeCommand(
    TEXT("SSW.Test.OrionShopWardrobe"), TEXT("Verify one purchased outfit in an isolated local T1 session."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&TestLocalWardrobe));

void TestLocalWardrobeWidth(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;

    const auto* Client = World->GetGameViewport();
    const auto Viewport = Client ? Client->GetGameViewportWidget() : nullptr;
    const double ScreenWidth = Viewport ? Viewport->GetCachedGeometry().GetAbsoluteSize().X : 0.0;
    double Width = 0.0;
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UPlayerWardrobeDlg::StaticClass(), false);
    for (const auto* Widget : Widgets)
        Width = FMath::Max(Width, static_cast<double>(Widget->GetCachedGeometry().GetAbsoluteSize().X));

    const TCHAR* Pack = Args.IsEmpty() ? TEXT("Unknown") : *Args[0];
    if (Width > 0 && ScreenWidth > 0 && Width <= ScreenWidth * .505)
    {
        UE_LOG(LogTemp, Display, TEXT("ORION_SHOP_WIDTH_PASS %s width=%.1f viewport=%.1f"), Pack, Width, ScreenWidth);
    }
    else
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_WIDTH_FAIL %s width=%.1f viewport=%.1f"), Pack, Width, ScreenWidth);
    }
}

FAutoConsoleCommandWithWorldAndArgs TestLocalWardrobeWidthCommand(
    TEXT("SSW.Test.OrionShopWidth"), TEXT("Measure the live half-width wardrobe in the isolated T1 test."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&TestLocalWardrobeWidth));

void TestLocalWardrobeGear(const TArray<FString>&, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;
    auto* Controller = World->GetFirstPlayerController();
    auto* Pilot = Controller ? Cast<AStarshatterWarsCharacter>(Controller->GetPawn()) : nullptr;
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UPlayerWardrobeDlg::StaticClass(), false);
    const auto Click = [&Widgets](const FText& Label)
    {
        for (const auto* Widget : Widgets)
            if (const auto Slate = Widget->GetCachedWidget())
                if (const auto Button = FindWardrobeButton(Slate.ToSharedRef(), Label))
                {
                    Button->SimulateClick();
                    return true;
                }
        return false;
    };
    const auto VisibleMeshes = [Pilot](FName MeshName)
    {
        int32 Count = 0;
        TInlineComponentArray<USkeletalMeshComponent*> Parts(Pilot);
        for (const auto* Part : Parts)
            if (const auto* Mesh = Part->GetSkeletalMeshAsset(); Mesh && Mesh->GetFName() == MeshName && Part->IsVisible())
                ++Count;
        return Count;
    };
    const FName DutyBoots(TEXT("SKM_OrionDutyBoots"));
    const FName FlightBoots(TEXT("SKM_OrionFlightBoots"));
    if (!Pilot || !Click(INVTEXT("Uniforms")) || !Click(INVTEXT("Wear jumpsuit")) ||
        VisibleMeshes(DutyBoots) != 1 || VisibleMeshes(FlightBoots) != 0 ||
        !Click(INVTEXT("Individual Items")) || !Click(INVTEXT("Remove boots")) || VisibleMeshes(DutyBoots) != 0 ||
        !Click(INVTEXT("Wear boots")) || VisibleMeshes(DutyBoots) != 1 ||
        !Click(INVTEXT("Uniforms")) || !Click(INVTEXT("Wear gray armor")) ||
        VisibleMeshes(FlightBoots) != 1 || VisibleMeshes(DutyBoots) != 0 ||
        !Click(INVTEXT("Individual Items")) || Pilot->SetOrionWardrobeBoots(false) ||
        VisibleMeshes(FlightBoots) != 1 ||
        !Click(INVTEXT("Wear helmet")) || !Click(INVTEXT("Stow helmet")) || !Click(INVTEXT("Wear helmet")))
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_SHOP_GEAR_FAIL expected toggle state did not follow equipment"));
        return;
    }
    UE_LOG(LogTemp, Display, TEXT("ORION_SHOP_GEAR_PASS jumpsuit boots and both toggle buttons"));
}

FAutoConsoleCommandWithWorldAndArgs TestLocalWardrobeGearCommand(
    TEXT("SSW.Test.OrionShopGear"), TEXT("Verify both wardrobe equipment toggles in the isolated T1 test."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&TestLocalWardrobeGear));

void SetVisualGear(const TArray<FString>& Args, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || Args.Num() != 1 ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Shop-Test")))
        return;
    auto* Controller = World->GetFirstPlayerController();
    auto* Pilot = Controller ? Cast<AStarshatterWarsCharacter>(Controller->GetPawn()) : nullptr;
    if (!Pilot)
        return;
    const bool bDuty = Args[0] == TEXT("duty");
    const bool bEquipped = bDuty ? Pilot->ChangeOrionPilotOutfit(true) : Pilot->EquipOrionArmorVariant(NAME_None);
    if (!bEquipped || !Pilot->SetOrionWardrobeHelmet(!bDuty))
    {
        UE_LOG(LogTemp, Error, TEXT("ORION_GEAR_VISUAL failed to equip %s"), *Args[0]);
    }
}

FAutoConsoleCommandWithWorldAndArgs SetVisualGearCommand(
    TEXT("SSW.Test.OrionVisualGear"), TEXT("Set the test pilot's gear in isolated PIE."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&SetVisualGear));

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
void OpenLocalT1CabinView(const TArray<FString>&, UWorld* World)
{
    if (!World || World->WorldType != EWorldType::PIE || World->GetNetMode() != NM_Standalone ||
        !FPaths::ProjectSavedDir().Contains(TEXT("SSW-Orion-Cabin-View-Test")))
        return;

    auto* PC = World->GetFirstPlayerController();
    auto* Pilot = PC ? Cast<AStarshatterWarsCharacter>(PC->GetPawn()) : nullptr;
    if (!Pilot)
        return;

    TArray<AActor*> Terminals;
    UGameplayStatics::GetAllActorsOfClass(World, AOrionReadyRoomTerminal::StaticClass(), Terminals);
    AOrionReadyRoomTerminal* CabinTerminal = nullptr;
    for (AActor* Actor : Terminals)
    {
        auto* Terminal = CastChecked<AOrionReadyRoomTerminal>(Actor);
        if (Terminal->bCabinLibrary && Terminal->IsInRange(*Pilot))
        {
            CabinTerminal = Terminal;
            break;
        }
    }
    if (!CabinTerminal || !CabinTerminal->Activate(*PC))
    {
        UE_LOG(LogTemp, Error, TEXT("T1_CABIN_VIEW Could not open a nearby cabin monitor"));
        return;
    }

    const auto* Viewport = World->GetGameViewport();
    const auto Root = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
    const auto Player = Root ? FindWardrobeButton(Root.ToSharedRef(), INVTEXT("Player")) : nullptr;
    if (!Player)
    {
        UE_LOG(LogTemp, Error, TEXT("T1_CABIN_VIEW Player picker button missing from viewport"));
        return;
    }
    Player->SimulateClick();

    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UMissionBriefingDlg::StaticClass(), false);
    for (auto* Widget : Widgets)
    {
        const auto* CabinProperty = FindFProperty<FObjectPropertyBase>(Widget->GetClass(), TEXT("CabinPlayer"));
        auto* Cabin = CabinProperty ? Cast<UUserWidget>(CabinProperty->GetObjectPropertyValue_InContainer(Widget)) : nullptr;
        if (!Cabin || !Cabin->GetCachedWidget())
            continue;

        const auto LiveView = FindWardrobeButton(Cabin->GetCachedWidget().ToSharedRef(), INVTEXT("LIVE VIEW"));
        if (!LiveView)
        {
            UE_LOG(LogTemp, Error, TEXT("T1_CABIN_VIEW LIVE VIEW button missing from the embedded logbook"));
            return;
        }
        LiveView->SimulateClick();
        UE_LOG(LogTemp, Display, TEXT("T1_CABIN_VIEW Opened %s through %s"), *Cabin->GetName(), *CabinTerminal->GetName());
        return;
    }
    UE_LOG(LogTemp, Error, TEXT("T1_CABIN_VIEW Embedded Player Logbook widget missing"));
}

FAutoConsoleCommandWithWorldAndArgs OpenLocalT1CabinViewCommand(
    TEXT("SSW.Test.OpenLocalT1CabinView"), TEXT("Open the Player Logbook live view on an isolated T1 cabin monitor."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&OpenLocalT1CabinView));

FAutoConsoleCommandWithWorldAndArgs StartLocalT1Command(
    TEXT("SSW.Test.StartLocalT1"), TEXT("Start authored T1 in standalone PIE."),
    FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&StartLocalT1));
}
#endif
