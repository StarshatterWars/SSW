#include "MissionBriefingDlg.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "ShaderCore.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif
#include "Engine/Texture.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "OrionSortieBoard.h"
#include "NpcPilotCharacter.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "CombatDebugDamage.h"
#include "MissionSceneIsolation.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SSpacer.h"
#include "TrainingReplay.h"
#include "Widgets/SNullWidget.h"
#include "SimDataEvents.h"
#include "AgentAI.h"
/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025-2026.

    ORIGINAL SYSTEM
    ===============
    Starshatter 4.5 (Destroyer Studios)

    SUBSYSTEM:    Stars.exe
    FILE:         MissionBriefingDlg.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Mission Briefing Screen (Unreal Port)

    - Uses CmdDlg-style MenuButton system (SIT / PKG / NAV / WEP)
    - Drives UI state via WidgetSwitcher (MissionSwitcher)
    - Hosts child mission subpanels
    - Displays mission header (name, system, sector, time)
    - Handles Accept / Cancel flow
    - Calculates Time-On-Target using navigation instructions
*/


#include "PanelCloseIcon.h"
#include "MissionViewCamera.h"
#include "StarshatterInputBindings.h"
#include "QuantumDrive.h"
#include "QuantumTravel.h"
#include "QuantumTravelPopup.h"
#include "TravelTransition.h"
#include "QuantumCameraPresentation.h"
#include "AwardsDlg.h"
#include "TransactionDlg.h"
#include "GuildsDlg.h"
#include "MiningDronesDlg.h"
#include "Blueprint/WidgetTree.h"
#include "MissionUIStyle.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ButtonSlot.h"
#include "Components/ScaleBox.h"
#include "Components/CanvasPanel.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "FlightDeck.h"
#include "MissionObjectTarget.h"

#include "Sensor.h"
#include "RadioView.h"
#include "ShipDesign.h"
#include "SSWBootSubsystem.h"
#include "StarshatterControlsSettings.h"
#include "WeaponGroup.h"

#include "EngineeringPopup.h"
#include "EngineeringDlg.h"
#include "WeaponsDlg.h"
#include "ContactsDlg.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SOverlay.h"
#include "WeaponsPopup.h"
#include "ObjectivesDlg.h"
#include "FlightOpsDlg.h"
#include "CarrierOperationsDlg.h"
#include "FleetOperationsDlg.h"
#include "CarrierRecoveryDlg.h"
#include "NavigationPopup.h"
#include "NavigationDlg.h"
#include "MissionCameraRig.h"
#include "OrionShipActor.h"
#include "TrainingCarrier.h"
#include "OrionBedActor.h"
#include "OrionCabinetDoorActor.h"
#include "../StarshatterWarsCharacter.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "HangarDlg.h"
#include "ShipSkinDlg.h"
#include "SkillsDlg.h"
#include "LoadoutsDlg.h"
#include "ShipFitDlg.h"
#include "ShipInsuranceSubsystem.h"
#include "InsuranceDlg.h"
#include "InputTriggers.h"
#include "InputModifiers.h"
#include "SimContact.h"
#include "MissionPlanner.h"
#include "MissionDebriefDlg.h"
#include "MissionDebriefResult.h"
#include "MissionEvent.h"
#include "GameScreen.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "QuitView.h"
#include "QuitMissionMenu.h"
#include "UObject/ConstructorHelpers.h"
#include "EnhancedInputComponent.h"
#include "InputActionValue.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "Engine/LocalPlayer.h"
#include "SSWRuntimeSubsystem.h"
#include "HyperPlanetClimate.h"
#include "Game.h"
#include "Sim.h"
#include "TimerSubsystem.h"
#include "SimEvent.h"
#include "OpsTerminalDialogs.h"
#include "OrionLoadoutPanel.h"
#include "OrionReadyRoomTerminal.h"
#include "Widgets/Layout/SScrollBox.h"
#include "FlightTacticalReferenceDlg.h"
#include "CmdIntelDlg.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "LiveOptionsDlg.h"
#include "CargoManifestDlg.h"
#include "MarketplaceDlg.h"
#include "ProductionDlg.h"
#include "StationServicesDlg.h"
#include "StationServices.h"
#include "StationServicesAI.h"
#include "ShipStoreDlg.h"
#include "ContractsDlg.h"
#include "AgentsDlg.h"
#include "FlightLogbookDlg.h"
#include "PlayerWardrobeDlg.h"
#include "OrionPilotWardrobeComponent.h"
#include "PlayerDlg.h"
#include "Kismet/GameplayStatics.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"

#include "MenuScreen.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/Level.h"
#include "Animation/AnimSequence.h"
#include "DefaultLevelSequenceInstanceData.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Camera/CameraActor.h"
#include "TimerManager.h"
#include "Templates/UnrealTemplate.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/PackageName.h"
#include "Components/PointLightComponent.h"
#include "Components/WidgetComponent.h"
#include "../Util/SSWColorGrade.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Misc/PackageName.h"
#include "EngineUtils.h"
#include "PlanetActor.h"
#include "SystemSceneBuilder.h"
#include "GasGiantActor.h"
#include "CentralSun.h"
#include "ShipActor.h"
#include "Ship.h"
#include "LandingGear.h"
#include "Shield.h"
#include "HUDSounds.h"
#include "HUDView.h"
#include "Engine/Texture2D.h"
#if WITH_EDITOR
#include "TextureCompiler.h"
#endif
#include "Widgets/Layout/SUniformGridPanel.h"
#include "SimRegion.h"
#include "MissionTargetOverlay.h"
#include "FighterHUDPanels.h"
#include "FighterHUDDetails.h"
#include "FlightPanelStyle.h"
#include "FlightPanelSize.h"
#include "ShipSystemIcon.h"
#include "InMissionButtonStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SViewport.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "RecordedCutsceneDlg.h"
#include "HAL/FileManager.h"
#include "MediaPlayer.h"
#include "MediaTexture.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"

#include "MissionObjectiveDlg.h"
#include "MissionBriefingContent.h"
#include "MissionText.h"
#include "MissionPackageDlg.h"
#include "MissionNavDlg.h"
#include "MissionWeaponDlg.h"

// Legacy sim/campaign:
#include "Campaign.h"
#include "Mission.h"
#include "MissionInfo.h"
#include "AudioRouting.h"
#include "StationPA.h"
#include "HAL/IConsoleManager.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "StarSystem.h"
#include "FormatUtil.h"
#include "Instruction.h"
#include "WaypointActor.h"
#include "ProceduralMeshComponent.h"
#include "SimElement.h"
#include "MissionElement.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "FormattingUtils.h"
#include "CampaignSituationReport.h"

// UI:
#include "MenuButton.h"
#include "SelectableButtonGroup.h"
#include "Components/SizeBox.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/PanelWidget.h"
#include "Components/WidgetSwitcher.h"

// Input:
#include "InputCoreTypes.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"

// Optional sound:
#include "SSWGameInstance.h"

#include "StarshatterPlayerSubsystem.h"
#include "StarshatterGameDataSubsystem.h"
#include "StarshatterUIStyleSubsystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarshatterAudioSubsystem.h"

UMissionBriefingDlg::UMissionBriefingDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    static ConstructorHelpers::FClassFinder<UQuitMissionMenu> MenuBlueprint(
        TEXT("/Game/Screens/Mission/WBP_QuitMissionMenu"));
    if (MenuBlueprint.Succeeded()) QuitMissionMenuClass = MenuBlueprint.Class;
}

void UMissionBriefingDlg::SetMenuManager(UMenuScreen* InManager)
{
    manager = InManager;
}

void UMissionBriefingDlg::InitializeDlg(UMenuScreen* InManager)
{
    manager = InManager;
}

void UMissionBriefingDlg::NativePreConstruct()
{
    Super::NativePreConstruct();
    ApplyBriefingPresentation();

    if (MissionSituationPanel)
    {
        MissionSituationPanel->SetParentDlg(this);
    }

    if (MissionPackagePanel)
    {
        MissionPackagePanel->SetParentDlg(this);
    }

    if (MissionNavPanel)
    {
        MissionNavPanel->SetParentDlg(this);
    }

    if (MissionWepPanel)
    {
        MissionWepPanel->SetParentDlg(this);
    }
}

TSharedRef<SWidget> UMissionBriefingDlg::RebuildWidget()
{
    // Retain the live mission controller and its timers, but never render the
    // retired Blueprint preparation page, even if another caller reveals it.
    return SNew(SSpacer);
}

void UMissionBriefingDlg::NativeConstruct()
{
    Super::NativeConstruct();
    FSimDataEvents::Changed().Remove(PanelDataHandle);
    AgentAI::OnJournalChanged().Remove(PanelAgentHandle);
    PanelDataHandle=FSimDataEvents::Changed().AddUObject(this,&UMissionBriefingDlg::OnPanelDataChanged);
    PanelAgentHandle=AgentAI::OnJournalChanged().AddWeakLambda(this,[this](){bPanelAttentionDirty=true;});
    bPanelAttentionDirty=true;

    if (RootSizeBox)
    {
        RootSizeBox->SetWidthOverride(1920.f);
        RootSizeBox->SetHeightOverride(1080.f);
    }

    UCanvasPanelSlot* CanvasSlot = RootSizeBox ? Cast<UCanvasPanelSlot>(RootSizeBox->Slot) : nullptr;
    if (CanvasSlot)
    {
        CanvasSlot->SetAnchors(FAnchors(0.5f, 0.5f));
        CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
        CanvasSlot->SetPosition(FVector2D(0.f, 0.f));
    }

    UGameInstance* GI = GetGameInstance();
    if (!GI)
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefingDlg] NativeConstruct: GameInstance is NULL"));
        return;
    }

    UStarshatterPlayerSubsystem* PlayerSS = GI->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!PlayerSS)
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefingDlg] NativeConstruct: PlayerSubsystem is NULL"));
        return;
    }

    UStarshatterGameDataSubsystem* DataSubsystem = GI->GetSubsystem<UStarshatterGameDataSubsystem>();
    if (!DataSubsystem)
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefingDlg] NativeConstruct: GameDataSubsystem is NULL"));
        return;
    }

    if (!PlayerSS->HasLoaded())
    {
        PlayerSS->LoadPlayer();
    }

    const FS_PlayerGameInfo& PlayerInfo = PlayerSS->GetPlayerInfo();

    HandleGameTimers();

    const FS_Campaign* FoundCampaign = DataSubsystem->GetCampaignByIndex1Based(PlayerInfo.Campaign);
    if (FoundCampaign)
    {
        CurrentCampaignData = *FoundCampaign;
        bHasCurrentCampaign = true;

        UE_LOG(LogTemp, Log,
            TEXT("[MissionBriefingDlg] Loaded Campaign: %s (Index=%d)"),
            *CurrentCampaignData.Name,
            PlayerInfo.Campaign);
    }
    else
    {
        bHasCurrentCampaign = false;

        UE_LOG(LogTemp, Warning,
            TEXT("[MissionBriefingDlg] NativeConstruct: No campaign found for index %d"),
            PlayerInfo.Campaign);
    }

    if (TitleText)
    {
        TitleText->SetText(FText::FromString(TEXT("MISSION OPERATIONS")));
    }

    if (PlayerNameText)
    {
        PlayerNameText->SetText(FText::FromString(PlayerInfo.GetRankedDisplayName()));

        UE_LOG(LogTemp, Log,
            TEXT("[MissionBriefingDlg] Player Name: %s"),
            *PlayerInfo.Name);
    }

    if (MissionSwitcher)
    {
        MissionSwitcher->SetActiveWidgetIndex(0);
    }

    if (bHasCurrentCampaign && CurrentLocationText)
    {
        CurrentLocationText->SetText(
            FText::FromString(CurrentCampaignData.System + TEXT(" System")).ToUpper());
    }

    if (MissionButton)
    {
        MissionButton->OnClicked.RemoveAll(this);
        MissionButton->OnClicked.AddDynamic(this, &UMissionBriefingDlg::HandleAcceptClicked);
    }

    if (ReturnButton)
    {
        ReturnButton->OnClicked.RemoveAll(this);
        ReturnButton->OnClicked.AddDynamic(this, &UMissionBriefingDlg::HandleCancelClicked);
    }

    ApplyBriefingPresentation();
    BuildMenuButtons();
    InitializeSubPanels();
    BuildBriefingChrome();
    RefreshHeader();

    UE_LOG(LogTemp, Warning, TEXT("[MissionBriefingDlg] NativeConstruct: UI initialized"));
}

void UMissionBriefingDlg::NativeDestruct()
{
    FSimDataEvents::Changed().Remove(PanelDataHandle);PanelDataHandle.Reset();
    AgentAI::OnJournalChanged().Remove(PanelAgentHandle);PanelAgentHandle.Reset();

    if (Sim* Simulation = Sim::GetSim()) Simulation->OnMissionUnloading.RemoveAll(this);
    if (UGameInstance* GI = GetGameInstance()) {
        if (UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>()) {
            Timer->OnUniverseSecond.RemoveAll(this);
            Timer->OnUniverseMinute.RemoveAll(this);
            Timer->OnCampaignTPlusChanged.RemoveAll(this);
        }
    }
    CloseEmptySectorPreview();
    if (MissionButton)
    {
        MissionButton->OnClicked.RemoveAll(this);
    }

    if (ReturnButton)
    {
        ReturnButton->OnClicked.RemoveAll(this);
    }

    for (UMenuButton* Button : AllMenuButtons)
    {
        if (Button)
        {
            Button->OnSelected.RemoveAll(this);
            Button->OnHovered.RemoveAll(this);
        }
    }

    Super::NativeDestruct();
}

void UMissionBriefingDlg::ExecFrame(double /*DeltaTime*/)
{
    if (bStandaloneMission)
        return; // No story campaign score, unit or T+ for standalone missions.

    if (!CampaignPtr)
        CampaignPtr = Campaign::GetCampaign();

    if (!CampaignPtr)
        return;

    if (CurrentUnitText)
    {
        CombatGroup* G = CampaignPtr->GetPlayerGroup();
        if (G)
            CurrentUnitText->SetText(FText::FromString(G->GetDescription()));
    }

    if (PlayerScoreText)
    {
        const int32 TeamScore = CampaignPtr->GetPlayerTeamScore();
        PlayerScoreText->SetText(FText::AsNumber(TeamScore));
    }
}
void UMissionBriefingDlg::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
    Super::NativeTick(MyGeometry, InDeltaTime);
    // Flight updates use the world timer even while this menu widget is collapsed.
    if (!bLiveMissionStarted)
    {
        ClearMissionRotationInput();
        if (APlayerController* PC=GetOwningPlayer())
            if (PC->WasInputKeyJustPressed(StarshatterInputBindings::ResolvedKey(TEXT("SSW_BriefingAccept"),EKeys::Enter))) OnCommit();
        ExecFrame();
    }
}

static SimElement* FindTargetPracticeWave(Sim* Simulation)
{
    const Mission* MissionDef = Simulation ? Simulation->GetMission() : nullptr;
    if (!MissionDef || MissionDef->GetIdentity() != 102 ||
        MissionDef->GetMissionType() != int(EMissionType::TRAINING))
        return nullptr;

    for (const char* Name : {"Alpha", "Bravo", "Delta"})
    {
        SimElement* Group = Simulation->FindElement(Name);
        for (int Index = 1; Group && Index <= Group->GetNumShips(); ++Index)
        {
            const Ship* Craft = Group->GetShip(Index);
            if (Craft && !Craft->IsDead() && !Craft->IsDying())
                return Group;
        }
    }
    return nullptr;
}

void UMissionBriefingDlg::OnPanelDataChanged(const FEconomyState& State)
{if(const auto* Simulation=Sim::GetSim();Simulation && &Simulation->ReadEconomy()==&State)bPanelAttentionDirty=true;}

void UMissionBriefingDlg::UpdatePanelAttention()
{
    if(!bPanelAttentionDirty || FPlatformTime::Seconds()<NextPanelAttentionDispatch)return;
    bPanelAttentionDirty=false;NextPanelAttentionDispatch=FPlatformTime::Seconds()+.5;
    auto* Players=GetGameInstance()?GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
    auto* Simulation=Sim::GetSim();
    if(!Players || !Simulation)return;
    const auto& Info=Players->GetPlayerInfo();
    PanelAttention.BeginSession(FString::Printf(TEXT("%s|%d|%s"),*Players->GetSlotName(),Info.Id,*Info.Name));
    const auto& State=Simulation->ReadEconomy();
    const auto* Craft=Simulation->GetPlayerShip();
    const FName Owner=FEconomyLedger::Pilot();
    auto Sample=[this](const TCHAR* Name,uint32 Revision,const TSharedPtr<SWidget>& Panel)
    {PanelAttention.Observe(FName(Name),Revision,Panel.IsValid());};
    uint32 Wallet=GetTypeHash(State.Wallets.FindRef(Owner));
    for(const auto& Entry:State.Journal)
        if(Entry.From==Owner || Entry.To==Owner || Entry.WalletDeltas.Contains(Owner))Wallet=HashCombine(Wallet,GetTypeHash(Entry.Id));
    uint32 Skills=0;
    for(const auto& Pair:Info.Skills)Skills^=HashCombine(GetTypeHash(Pair.Key),HashCombine(GetTypeHash(Pair.Value.TrainedLevel),GetTypeHash(Pair.Value.bAdvancedBookOwned)));
    for(const auto& Entry:Info.SkillQueue)Skills^=HashCombine(GetTypeHash(Entry.Id),GetTypeHash(Entry.TargetLevel));
    Sample(TEXT("Player Logbook"),HashCombine(Wallet,HashCombine(Skills,GetTypeHash(Info.HangarShips.Num()))),PlayersPopup);
    uint32 Cargo=0;
    if(Craft)if(const auto* Inventory=State.Inventories.Find(Craft->GetCargoInventoryKey()))
        for(const auto& Item:Inventory->Items)Cargo^=HashCombine(GetTypeHash(Item.Id),HashCombine(GetTypeHash(Item.Type),GetTypeHash(Item.Quantity)));
    Sample(TEXT("Cargo Manifest"),Cargo,CargoManifestPopup);
    uint32 Jobs=0;
    for(const auto& Job:State.Jobs)Jobs^=HashCombine(GetTypeHash(Job.Id),GetTypeHash(static_cast<uint8>(Job.State)));
    Sample(TEXT("Production Facilities"),Jobs,ProductionPopup);
    uint32 Contracts=0;
    for(const auto& Pair:State.Contracts)Contracts^=HashCombine(GetTypeHash(Pair.Key),HashCombine(GetTypeHash(static_cast<uint8>(Pair.Value.State)),GetTypeHash(Pair.Value.HighBid)));
    Sample(TEXT("Contracts"),Contracts,ContractsPopup);
    const uint32 Missions=HashCombine(Skills,HashCombine(GetTypeHash(Info.AgentJournalJson),HashCombine(GetTypeHash(Info.DynamicAssignmentsJson),GetTypeHash(Info.CompletedMissions.Num()))));
    Sample(TEXT("Agents"),Missions,AgentsPopup);Sample(TEXT("Mission"),Missions,MissionPopup);Sample(TEXT("Objectives"),Missions,ObjectivesPopup);
    const auto* Story=Campaign::GetCampaign();
    Sample(TEXT("Intel"),Story?HashCombine(GetTypeHash(Story->GetCampaignId()),GetTypeHash(Story->CountNewEvents())):0,IntelPopup);
}

void UMissionBriefingDlg::UpdateLiveMission()
{
    if (!bLiveMissionStarted) return;
    SyncMissionNavigationTarget();
    UpdatePanelAttention();

#if !UE_BUILD_SHIPPING && !UE_BUILD_TEST
    if (GetDefault<USSWDiagnosticsSettings>()->bEnableCombatDebugMode &&
        GetWorld() && !GetWorld()->IsPaused())
    {
        APlayerController* PC = GetOwningPlayer();
        if (PC && (!PC->GetPawn() || !PC->GetPawn()->ActorHasTag(TEXT("OrionReadyingPawn"))) &&
            PC->WasInputKeyJustPressed(EKeys::X) &&
            (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift)))
        {
            Sim* Simulation = Sim::GetSim();
            const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
            SimObject* Target = Pilot ? Pilot->GetTarget() : nullptr;
            Ship* Enemy = Target && Target->GetType() == ESimObject::SHIP
                ? static_cast<Ship*>(Target) : nullptr;
            const auto IsHostileContact = [Pilot](const Ship* Contact) {
                return Pilot && Contact && Contact->GetIFF() > 0 &&
                    Contact->GetIFF() != Pilot->GetIFF() && Contact->GetRegion() == Pilot->GetRegion() &&
                    !Contact->IsDead() && !Contact->IsDying() && Contact->Design();
            };
            if (!IsHostileContact(Enemy))
            {
                // Ground contacts can be selected on the HUD without a weapons lock.
                const AShipActor* Selected = Cast<AShipActor>(SelectedMissionTarget.Get());
                Enemy = Selected ? Selected->GetRuntimeShip() : nullptr;
            }
            if (IsHostileContact(Enemy))
            {
                ApplyCombatDebugDamage(Pilot, Enemy, Enemy->Design()->integrity * 0.5);
                RadioView::Message("Combat debug damage applied.");
            }
            else
            {
                RadioView::Message("Combat debug: select a hostile contact first.");
            }
        }
    }
#endif

    // Fallback for a plain mapped Boolean key when another action consumes
    // IA_AutoNav before its callback. The callback and this path are deduplicated.
    // Complex/chorded mappings remain owned by Enhanced Input.
    if (CanUseFighterHUD() && AutoNavInputContext && GetWorld() && !GetWorld()->IsPaused()) {
        if (APlayerController* AutoPC = GetOwningPlayer()) {
            for (const FEnhancedActionKeyMapping& AutoMapping : AutoNavInputContext->GetMappings()) {
                if (AutoMapping.Action && AutoMapping.Action->GetName().Equals(TEXT("IA_AutoNav"), ESearchCase::IgnoreCase) &&
                    AutoMapping.Triggers.Num() == 0 && AutoMapping.Modifiers.Num() == 0 &&
                    AutoMapping.Key.IsValid() && AutoPC->WasInputKeyJustPressed(AutoMapping.Key)) {
                    ToggleMissionAutoNav();
                    break;
                }
            }
        }
    }

    // Match the autonav fallback for a plain key consumed by another flight action.
    if (CanOpenFlightPanel() && RadioMenuAction && AutoNavInputContext && GetWorld() && !GetWorld()->IsPaused() &&
        RadioMenuAction->Triggers.IsEmpty() && RadioMenuAction->Modifiers.IsEmpty()) {
        if (APlayerController* PC = GetOwningPlayer()) {
            for (const FEnhancedActionKeyMapping& Mapping : AutoNavInputContext->GetMappings()) {
                if (Mapping.Action.Get() == RadioMenuAction.Get() && Mapping.Triggers.IsEmpty() &&
                    Mapping.Modifiers.IsEmpty() && Mapping.Key.IsValid() && PC->WasInputKeyJustPressed(Mapping.Key)) {
                    ToggleFighterRadio();
                    break;
                }
            }
        }
    }

    // Resolve hold state from the configured key, independent of action-event
    // consumption or one-shot Hold triggers. Tab is also an explicit temporary hold fallback.
    if (CanUseFighterHUD() && GetWorld() && !GetWorld()->IsPaused())
    {
        if (APlayerController* PC=GetOwningPlayer())
        {
            bool bHeld=PC->IsInputKeyDown(EKeys::Tab);
            if (AutoNavInputContext) for(const auto& Mapping:AutoNavInputContext->GetMappings())
            {
                if(!Mapping.Action || Mapping.Action->GetName()!=TEXT("IA_Augmenter") || Mapping.Modifiers.Num()!=0)continue;
                bool bSimple=true;
                for(const auto& Trigger:Mapping.Triggers)
                    if(Trigger && !Trigger->IsA<UInputTriggerHold>())bSimple=false;
                if(!bSimple || !Mapping.Key.IsValid())continue;
                bHeld|=PC->IsInputKeyDown(Mapping.Key);
            }
            ApplyMissionAugmenter(bHeld && !StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift")));
        }
    }

    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) ClearMissionRotationInput();

    ExecFrame();
    if (bLiveMissionStarted && !bMissionCompleteHandedOff)
    {
        Sim* Simulation = Sim::GetSim();
        Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
        SimElement* Flight = Pilot ? Pilot->GetElement() : nullptr;
        if (!bPrimaryObjectivesAnnounced && Flight && !Pilot->IsDead() && !Pilot->IsDying())
        {
            bool bHasPrimary = false;
            bool bComplete = true;
            for (int32 Index = 0; Index < Flight->NumObjectives(); ++Index)
            {
                const Instruction* Objective = Flight->GetObjective(Index);
                if (!Objective || Objective->GetPriority() != Instruction::PRIMARY) continue;
                bHasPrimary = true;
                bComplete &= Objective->GetStatus() == INSTRUCTION_STATUS::COMPLETE;
            }
            if (bHasPrimary && bComplete)
            {
                bPrimaryObjectivesAnnounced = true;
                RadioView::Message("Mission objectives complete.");
                if (Instruction* Return = Pilot->GetPendingRTBWaypoint();
                    Return && Pilot->CanRequestAutoLand() && !Pilot->GetInbound())
                {
                    // The wingman follows the same flight plan. Skip remaining
                    // outbound legs without reporting them as reached.
                    ListIter<Instruction> Route = Flight->GetFlightPlan();
                    while (++Route && Route.value() != Return)
                        if (Route->GetStatus() <= INSTRUCTION_STATUS::ACTIVE)
                            Route->SetStatus(INSTRUCTION_STATUS::SKIPPED);
                    Flight->SetHoldTime(0);
                    Pilot->SetAutoLand(true);
                }
            }
        }
        // A recovered player stays parked until the debrief has been presented.
        const bool bRecoveryTransfer = Pilot && Pilot->GetDock() && Pilot->GetDock()->IsRecoveryTransferring(Pilot);
        if (Simulation && MissionPtr && !MissionPtr->IsFreeFlight() && !bRecoveryTransfer &&
            (Simulation->IsComplete() || Simulation->HasPlayerDocked()))
        {
            UMissionDebriefDlg* Debrief = Manager ? Manager->GetDebriefDlg()
                : manager ? manager->GetMissionDebriefDlg() : nullptr;
            if (!Debrief) return;
            if (MissionCameraRig) MissionCameraRig->HoldRecoveryView(GetOwningPlayer(),MissionPreviewCamera.Get());
            bMissionCompleteHandedOff = true;
            DisableMissionMenuInput();
            if (auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>())
            {
                Runtime->SetPaused(true);
                Runtime->SetGameMode(EGameMode::PLAN);
            }
            if (auto* Timer = GetGameInstance()->GetSubsystem<UTimerSubsystem>()) Timer->StopMissionRun();
            if (Manager)
            {
                Manager->ShowDebriefDlg(CampaignPtr && CampaignPtr->IsTraining() ? CampaignPtr : nullptr);
                Debrief->Show();
            }
            else manager->ShowMissionDebriefDlg(CampaignPtr && CampaignPtr->IsTraining() ? CampaignPtr : nullptr);
            UE_LOG(LogTemp,Display,TEXT("[MissionRecovery] Debrief opened after completion/recovery"));
            if (APlayerController* PC = GetOwningPlayer())
            {
                PC->bShowMouseCursor = true;
                FInputModeGameAndUI Mode;
                Mode.SetWidgetToFocus(Debrief->TakeWidget());
                Mode.SetHideCursorDuringCapture(false);
                PC->SetInputMode(Mode);
            }
            // Give Slate a frame to display the debrief before removing the
            // landed fighter/camera/HUD. Retain simulation data for debrief stats
            // until its accept action unloads the mission.
            const Mission* FinishedMission = Simulation->GetMission();
            TWeakObjectPtr<UMissionBriefingDlg> WeakThis(this);
            TWeakObjectPtr<UMissionDebriefDlg> WeakDebrief(Debrief);
            GetWorld()->GetTimerManager().SetTimerForNextTick([WeakThis,WeakDebrief,FinishedMission]()
            {
                Sim* LiveSim = Sim::GetSim();
                if (!WeakThis.IsValid() || !WeakDebrief.IsValid() || !LiveSim
                    || LiveSim->GetMission()!=FinishedMission || !WeakDebrief->IsInViewport()
                    || WeakDebrief->GetVisibility()!=ESlateVisibility::Visible) return;
                WeakThis->CloseEmptySectorPreview(true);
                LiveSim->CommitMission();
                UE_LOG(LogTemp,Display,TEXT("[MissionRecovery] Flight presentation removed after visible debrief"));
            });
        }
    }
}

FText UMissionBriefingDlg::ToTextFromUtf8(const char* Utf8)
{
    if (!Utf8 || !Utf8[0])
    {
        return FText::GetEmpty();
    }

    return FText::FromString(FString(UTF8_TO_TCHAR(Utf8)));
}

void UMissionBriefingDlg::ApplyBriefingPresentation()
{
    if (BriefingFrame || !bModernBriefingPresentation) return;

    // Keep Blueprint fonts and geometry; adjust only the briefing's visual hierarchy.
    auto StyleText = [](UTextBlock* Text, int32 Size, const FLinearColor& Color)
    {
        if (!Text) return;
        FSlateFontInfo Font = Text->GetFont();
        Font.Size = Size;
        Text->SetFont(Font);
        Text->SetColorAndOpacity(FSlateColor(Color));
    };
    StyleText(TitleText, 24, BriefingAccentColor);
    StyleText(MissionNameText, 28, BriefingTextColor);
    for (UTextBlock* Text : { MissionSystemText, MissionSectorText,
        MissionTimeStartText, MissionTimeTargetText })
    {
        StyleText(Text, 18, BriefingTextColor);
    }
    StyleText(MissionTimeTargetLabelText, 16, BriefingAccentColor);

    if (MissionButton)
        MissionUIStyle::SetToolTip(MissionButton, NSLOCTEXT("MissionBriefing", "AcceptTip", "Accept the mission using the current briefing and loadout."));
    if (ReturnButton)
        MissionUIStyle::SetToolTip(ReturnButton, NSLOCTEXT("MissionBriefing", "CancelTip", "Return without launching the mission."));
}


void UMissionBriefingDlg::BuildBriefingChrome()
{
    if (!WidgetTree || !MissionSwitcher) return;
    if (BriefingFrame)
    {
        if (TitleText) TitleText->SetText(NSLOCTEXT("MissionBriefing", "HeaderTitle", "MISSION BRIEFING"));
        RefreshBriefingTabStyles();
        return;
    }

    UCanvasPanel* Root = Cast<UCanvasPanel>(WidgetTree->RootWidget);
    if (!Root && RootSizeBox)
    {
        // Preserve the existing outer sizing when the Blueprint root is not a canvas.
        Root = WidgetTree->ConstructWidget<UCanvasPanel>();
        RootSizeBox->SetContent(Root);
    }
    if (!Root)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionBriefingDlg] No canvas/size-box host for briefing header"));
        return;
    }

    BriefingFrame = WidgetTree->ConstructWidget<USizeBox>();
    BriefingFrame->SetWidthOverride(1920.f);
    BriefingFrame->SetHeightOverride(1080.f);
    BriefingFrame->SetClipping(EWidgetClipping::ClipToBounds);
    UBorder* FrameBorder = WidgetTree->ConstructWidget<UBorder>();
    FrameBorder->SetPadding(FMargin(0.f));
    FrameBorder->SetBrush(*FCoreStyle::Get().GetBrush("WhiteBrush"));
    FrameBorder->SetBrushColor(FLinearColor(0.10f, 0.11f, 0.12f, 1.f));
    BriefingFrame->SetContent(FrameBorder);
    UScaleBox* Fit = WidgetTree->ConstructWidget<UScaleBox>();
    Fit->SetStretch(EStretch::ScaleToFit);
    Fit->SetStretchDirection(EStretchDirection::Both);
    Fit->SetContent(BriefingFrame);

    UVerticalBox* Column = WidgetTree->ConstructWidget<UVerticalBox>();
    FrameBorder->SetContent(Column);
    auto AddBar = [this, Column](const FLinearColor& Color, const FMargin& BarPadding)->UBorder*
    {
        UBorder* Bar = WidgetTree->ConstructWidget<UBorder>();
        Bar->SetBrushColor(Color);
        Bar->SetPadding(BarPadding);
        Column->AddChildToVerticalBox(Bar);
        return Bar;
    };
    UBorder* Header = AddBar(FLinearColor(0.070f, 0.112f, 0.155f, 1.f), FMargin(18.f, 12.f));
    UHorizontalBox* Titles = WidgetTree->ConstructWidget<UHorizontalBox>();
    auto AddTitle = [this, Titles](UTextBlock*& Text, bool Right)
    {
        if (!Text) Text = WidgetTree->ConstructWidget<UTextBlock>();
        Text->RemoveFromParent();
        Text->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        Text->SetFont(MissionUIStyle::GetHeaderFont(38));
        Text->SetColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.97f, 1.f)));
        Text->SetJustification(Right ? ETextJustify::Right : ETextJustify::Left);
        if (UHorizontalBoxSlot* Cell = Titles->AddChildToHorizontalBox(Text))
        {
            Cell->SetSize(FSlateChildSize(Right ? ESlateSizeRule::Fill : ESlateSizeRule::Automatic));
            Cell->SetVerticalAlignment(VAlign_Center);
            if (Right) Cell->SetPadding(FMargin(24.f, 0.f, 0.f, 0.f));
        }
    };
    AddTitle(TitleText, false);
    TitleText->SetText(NSLOCTEXT("MissionBriefing", "HeaderTitle", "MISSION BRIEFING"));
    AddTitle(MissionNameText, true);
    Header->SetContent(Titles);

    auto AddStatusRow = [this, AddBar](const TArray<TPair<FString, UTextBlock**>>& Entries)
    {
        UBorder* Bar = AddBar(FLinearColor(0.045f, 0.073f, 0.100f, 1.f), FMargin(18.f, 8.f));
        UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>();
        for (const auto& Entry : Entries)
        {
            UVerticalBox* Cell = WidgetTree->ConstructWidget<UVerticalBox>();
            UTextBlock* Caption = WidgetTree->ConstructWidget<UTextBlock>();
            Caption->SetText(FText::FromString(Entry.Key));
            Caption->SetFont(MissionUIStyle::GetInfoLabelFont(12));
            Caption->SetColorAndOpacity(FSlateColor(FLinearColor(0.48f, 0.79f, 0.88f)));
            Cell->AddChildToVerticalBox(Caption);
            UHorizontalBoxSlot* CellSlot = Row->AddChildToHorizontalBox(Cell);
            CellSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            CellSlot->SetPadding(FMargin(0.f, 0.f, 16.f, 0.f));

            if (!Entry.Value)
                continue;

            UTextBlock*& Value = *Entry.Value;
            if (!Value) Value = WidgetTree->ConstructWidget<UTextBlock>();
            Value->RemoveFromParent();
            Value->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
            Value->SetFont(MissionUIStyle::GetInfoValueFont(16));
            Value->SetColorAndOpacity(FSlateColor(FLinearColor(0.95f, 0.97f, 1.f)));
            Value->SetJustification(ETextJustify::Left);
            Value->SetAutoWrapText(false);
            Cell->AddChildToVerticalBox(Value)->SetPadding(FMargin(0.f, 2.f, 0.f, 0.f));
        }
        Bar->SetContent(Row);
    };
    AddStatusRow({{TEXT("TIME"), &GameTimeText}, {TEXT("CAMPAIGN"), &MissionTPlusText},
        {TEXT("PILOT"), &PlayerNameText}, {TEXT("UNIT"), &CurrentUnitText}, {TEXT("SCORE"), &PlayerScoreText}});
    AddStatusRow({{TEXT("SYSTEM"), &MissionSystemText}, {TEXT("SECTOR"), &MissionSectorText},
        {TEXT("START"), &MissionTimeStartText}, {TEXT("TRT TIME"), &MissionTimeTargetText}, {TEXT(""), nullptr}});
    UBorder* Rule = AddBar(FLinearColor(0.20f, 0.21f, 0.23f, 1.f), FMargin(0.f));
    USizeBox* RuleSize = WidgetTree->ConstructWidget<USizeBox>();
    RuleSize->SetHeightOverride(5.f);
    Rule->SetContent(RuleSize);

    UHorizontalBox* Tabs = WidgetTree->ConstructWidget<UHorizontalBox>();
    Column->AddChildToVerticalBox(Tabs)->SetPadding(FMargin(0.f, 12.f));
    auto AddTab = [this, Tabs](const TCHAR* IconName, const FText& Label)
    {
        UButton* Button = WidgetTree->ConstructWidget<UButton>();
        UImage* Icon = WidgetTree->ConstructWidget<UImage>();
        const FString IconPath = FString::Printf(
            TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/%s.%s"), IconName, IconName);
        MissionUIStyle::SetActionIcon(Icon, *IconPath, FLinearColor::White);
        Icon->SetDesiredSizeOverride(FVector2D(32.f, 32.f));
        Button->SetContent(Icon);
        MissionUIStyle::SetToolTip(Button, Label);
        if (UButtonSlot* Cell = Cast<UButtonSlot>(Icon->Slot))
        {
            Cell->SetPadding(FMargin(10.f, 4.f));
            Cell->SetHorizontalAlignment(HAlign_Center);
            Cell->SetVerticalAlignment(VAlign_Center);
        }
        UHorizontalBoxSlot* Cell = Tabs->AddChildToHorizontalBox(Button);
        Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        Cell->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
        Button->OnHovered.AddUniqueDynamic(this, &UMissionBriefingDlg::HandleBriefingTabHovered);
        BriefingTabs.Add(Button);
    };
    BriefingTabs.Reset();
    AddTab(TEXT("T_Briefing_256x256"), NSLOCTEXT("MissionBriefing", "SituationTabTip", "Situation report"));
    AddTab(TEXT("T_Cubes_256x256"), NSLOCTEXT("MissionBriefing", "PackageTabTip", "Mission package"));
    AddTab(TEXT("T_GPS1_256x256"), NSLOCTEXT("MissionBriefing", "NavigationTabTip", "Navigation"));
    BriefingTabs[0]->OnClicked.AddUniqueDynamic(this, &UMissionBriefingDlg::OpenBriefingSituation);
    BriefingTabs[1]->OnClicked.AddUniqueDynamic(this, &UMissionBriefingDlg::OpenBriefingPackage);
    BriefingTabs[2]->OnClicked.AddUniqueDynamic(this, &UMissionBriefingDlg::OpenBriefingNavigation);
    auto AddArrow = [this, Tabs](UButton*& Button, const TCHAR* IconPath, const FText& Tip, bool AtStart)
    {
        if (!Button) Button = WidgetTree->ConstructWidget<UButton>();
        Button->RemoveFromParent();
        Button->SetVisibility(ESlateVisibility::Visible);
        MissionUIStyle::SetToolTip(Button, Tip);
        USizeBox* IconBox = WidgetTree->ConstructWidget<USizeBox>();
        IconBox->SetWidthOverride(40.f);
        IconBox->SetHeightOverride(40.f);
        UImage* Icon = WidgetTree->ConstructWidget<UImage>();
        if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, IconPath))
            Icon->SetBrushFromTexture(Texture, true);
        if (AtStart) MissionUIStyle::SetActionIcon(Icon, IconPath, FLinearColor::White);
        Button->SetColorAndOpacity(FLinearColor::White);
        IconBox->SetContent(Icon);
        Button->SetContent(IconBox);
        if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(IconBox->Slot))
        {
            ContentSlot->SetHorizontalAlignment(HAlign_Center);
            ContentSlot->SetVerticalAlignment(VAlign_Center);
            ContentSlot->SetPadding(FMargin(4.f));
        }
        UHorizontalBoxSlot* TabSlot = Tabs->AddChildToHorizontalBox(Button);
        TabSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        TabSlot->SetPadding(AtStart ? FMargin(0.f, 0.f, 10.f, 0.f) : FMargin(0.f));
        TabSlot->SetVerticalAlignment(VAlign_Center);
        // Keep the navigation order identical to CmdDlg: back, tabs, forward.
        if (AtStart)
        {
            TArray<UWidget*> Children = Tabs->GetAllChildren();
            Tabs->ClearChildren();
            UHorizontalBoxSlot* BackSlot = Tabs->AddChildToHorizontalBox(Button);
            BackSlot->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
            BackSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            BackSlot->SetVerticalAlignment(VAlign_Center);
            for (UWidget* Child : Children)
            {
                if (Child == Button) continue;
                UHorizontalBoxSlot* Cell = Tabs->AddChildToHorizontalBox(Child);
                Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
                Cell->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
            }
        }
    };
    AddArrow(ReturnButton,
        TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_L_256x256.T_Arrow_L_256x256"),
        NSLOCTEXT("MissionBriefing", "BackToCaller", "Cancel and return to the previous screen"), true);
    AddArrow(MissionButton,
        TEXT("/Game/ProIconPack/Textures/Generic_Icons/256x256/T_Arrow_R_256x256.T_Arrow_R_256x256"),
        NSLOCTEXT("MissionBriefing", "AcceptArrow", "Accept mission"), false);
    MissionButton->OnClicked.AddUniqueDynamic(this, &UMissionBriefingDlg::HandleAcceptClicked);
    ReturnButton->OnClicked.AddUniqueDynamic(this, &UMissionBriefingDlg::HandleCancelClicked);

    MissionSwitcher->RemoveFromParent();
    UVerticalBoxSlot* Content = Column->AddChildToVerticalBox(MissionSwitcher);
    Content->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    Content->SetHorizontalAlignment(HAlign_Fill);
    Content->SetVerticalAlignment(VAlign_Fill);
    // All live bindings were moved first; hide only the now obsolete Blueprint frame.
    for (UWidget* Child : Root->GetAllChildren())
        if (Child) Child->SetVisibility(ESlateVisibility::Collapsed);
    if (MenuButtonContainer) MenuButtonContainer->SetVisibility(ESlateVisibility::Collapsed);
    if (UCanvasPanelSlot* Main = Root->AddChildToCanvas(Fit))
    {
        Main->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
        Main->SetOffsets(FMargin(0.f));
        Main->SetZOrder(20);
    }
    RefreshBriefingTabStyles();
}

void UMissionBriefingDlg::RefreshBriefingTabStyles()
{
    // Same texture states as CmdDlg::RefreshOperationsTabStyles.
    auto Style = [](UButton* Button, const TCHAR* Color)
    {
        if (!Button) return;
        FButtonStyle Style = Button->GetStyle();
        auto Brush = [Color](const TCHAR* State)->FSlateBrush
        {
            const FString Path = FString::Printf(TEXT("/Game/SciFiUIComponents/Textures/Button/T_Btn01%s_%s.T_Btn01%s_%s"), Color, State, Color, State);
            FSlateBrush Result;
            if (UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Path))
            {
                Result.SetResourceObject(Texture);
                Result.DrawAs = ESlateBrushDrawType::Image;
                Result.ImageSize = FVector2D(64.f, 64.f);
            }
            else
            {
                Result.DrawAs = ESlateBrushDrawType::Box;
                Result.TintColor = FSlateColor(FLinearColor(0.1f, 0.2f, 0.3f, 1.f));
            }
            return Result;
        };
        Style.Normal = Brush(TEXT("n"));
        Style.Hovered = Brush(TEXT("p"));
        Style.Pressed = Style.Hovered;
        Style.Disabled = Style.Normal;
        Button->SetStyle(Style);
    };
    const MissionElement* Pilot = MissionPtr && !MissionPtr->IsFreeFlight() ? MissionPtr->GetPlayer() : nullptr;
    const bool bMarakan = MissionPtr && !MissionPtr->IsFreeFlight()
        ? (Pilot ? Pilot->GetIFF() : MissionPtr->GetTeam()) == 2
        : FlightPanelStyle::IsMarakan();
    const TCHAR* ActiveColor = bMarakan ? TEXT("Orange") : TEXT("Blue");
    const TCHAR* SecondaryColor = bMarakan ? TEXT("Red") : TEXT("Cyan");
    for (int32 Index = 0; Index < BriefingTabs.Num(); ++Index)
        Style(BriefingTabs[Index], Index == static_cast<int32>(CurrentMode) ? ActiveColor : SecondaryColor);
    if (BriefingFrame)
    {
        Style(MissionButton, ActiveColor);
        Style(ReturnButton, SecondaryColor);
    }
}

void UMissionBriefingDlg::HandleBriefingTabHovered()
{
    if (UGameInstance* GI = GetGameInstance())
        if (UStarshatterAudioSubsystem* Audio = GI->GetSubsystem<UStarshatterAudioSubsystem>())
            Audio->PlayHoverSound(this);
}

void UMissionBriefingDlg::ActivateBriefingTab(EMissionBriefingMode Mode)
{
    if (UGameInstance* GI = GetGameInstance())
        if (UStarshatterAudioSubsystem* Audio = GI->GetSubsystem<UStarshatterAudioSubsystem>())
            Audio->PlayAcceptSound(this);
    SetMode(Mode);
}

void UMissionBriefingDlg::OpenBriefingSituation() { ActivateBriefingTab(EMissionBriefingMode::SIT); }
void UMissionBriefingDlg::OpenBriefingPackage() { ActivateBriefingTab(EMissionBriefingMode::PKG); }
void UMissionBriefingDlg::OpenBriefingNavigation() { ActivateBriefingTab(EMissionBriefingMode::NAV); }
void UMissionBriefingDlg::OpenBriefingWeapons() { if (bLiveMissionStarted) ToggleHangar(); }

void UMissionBriefingDlg::BuildMenuButtons()
{
    if (!MenuButtonClass || !MenuToggleGroup || !MenuButtonContainer)
    {
        return;
    }

    UVerticalBox* MenuVBox = Cast<UVerticalBox>(MenuButtonContainer);
    if (!MenuVBox)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionBriefingDlg] MenuButtonContainer is not a VerticalBox"));
        return;
    }

    MenuVBox->ClearChildren();
    AllMenuButtons.Empty();

    for (const FString& Item : MenuItems)
    {
        UMenuButton* NewButton = CreateWidget<UMenuButton>(this, MenuButtonClass);
        if (!NewButton)
        {
            continue;
        }

        NewButton->SetLayoutMode(ELayoutMode::FillWidth);
        NewButton->SetButtonSize(0.f, bModernBriefingPresentation ? FMath::Clamp(BriefingTabHeight, 32.f, 80.f) : 42.f);
        NewButton->SetLabelFontSizeValue(bModernBriefingPresentation ? FMath::Clamp(BriefingTabFontSize, 12, 24) : 16);
        NewButton->SetMenuOption(Item);
        NewButton->SetButtonText(FText::FromString(Item).ToUpper());

        if (UVerticalBoxSlot* VBoxSlot = MenuVBox->AddChildToVerticalBox(NewButton))
        {
            VBoxSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            VBoxSlot->SetPadding(FMargin(0.f, 0.f, 0.f, bModernBriefingPresentation ? 6.f : 0.f));
            VBoxSlot->SetHorizontalAlignment(HAlign_Fill);
            VBoxSlot->SetVerticalAlignment(VAlign_Center);
        }

        if (bModernBriefingPresentation)
        {
            FText Label = FText::FromString(Item);
            if (Item == TEXT("SIT")) Label = NSLOCTEXT("MissionBriefing", "SituationTab", "SITREP");
            else if (Item == TEXT("PKG")) Label = NSLOCTEXT("MissionBriefing", "PackageTab", "PACKAGE");
            else if (Item == TEXT("NAV")) Label = NSLOCTEXT("MissionBriefing", "NavigationTab", "NAVIGATION");
            else if (Item == TEXT("WEP")) Label = NSLOCTEXT("MissionBriefing", "WeaponsTab", "WEAPONS");

            // SetButtonText also changes MenuOption. Update only the visual label
            // here so the legacy SIT/PKG/NAV/WEP routing and selection still work.
            if (NewButton->Label) NewButton->Label->SetText(Label);
            MissionUIStyle::SetToolTip(NewButton, Label);
            NewButton->SelectedColor = FLinearColor(BriefingAccentColor.R * 0.25f,
                BriefingAccentColor.G * 0.25f, BriefingAccentColor.B * 0.25f, 1.f);
            NewButton->HoveredColor = FLinearColor(0.12f, 0.19f, 0.26f, 1.f);
            NewButton->SetSelected(false);
        }

        MenuToggleGroup->RegisterButton(NewButton);

        NewButton->OnSelected.RemoveDynamic(this, &UMissionBriefingDlg::OnMenuToggleSelected);
        NewButton->OnSelected.AddDynamic(this, &UMissionBriefingDlg::OnMenuToggleSelected);

        NewButton->OnHovered.RemoveDynamic(this, &UMissionBriefingDlg::OnMenuToggleHovered);
        NewButton->OnHovered.AddDynamic(this, &UMissionBriefingDlg::OnMenuToggleHovered);

        AllMenuButtons.Add(NewButton);
    }
}

void UMissionBriefingDlg::InitializeSubPanels()
{
    if (MissionSituationPanel)
    {
        MissionSituationPanel->SetParentDlg(this);
		MissionSituationPanel->SetManager(MissionScreen);
    }

    if (MissionPackagePanel)
    {
        MissionPackagePanel->SetParentDlg(this);
        MissionPackagePanel->SetManager(MissionScreen);;
    }

    if (MissionNavPanel)
    {
        MissionNavPanel->SetParentDlg(this);
		MissionNavPanel->SetManager(MissionScreen);
    }

    if (MissionWepPanel)
    {
        MissionWepPanel->SetParentDlg(this);
		MissionWepPanel->SetManager(MissionScreen);
    }
}

void UMissionBriefingDlg::SetStandaloneMission(Mission* InMission, Campaign* InRepository)
{
    bStandaloneMission = (InMission != nullptr);
    StandaloneRepository = bStandaloneMission ? InRepository : nullptr;
    MissionPtr = InMission;
    CampaignPtr = StandaloneRepository;
    InfoPtr = nullptr;
}

void UMissionBriefingDlg::ClearStandaloneMission()
{
    bStandaloneMission = false;
    StandaloneRepository = nullptr;
    MissionPtr = nullptr;
    CampaignPtr = nullptr;
    InfoPtr = nullptr;
}

void UMissionBriefingDlg::ShowMsnDlg()
{
    CloseEmptySectorPreview();
    // A briefing can open after another screen owned the previous presentation.
    // Clear its world actors even when this dialog never started that mission.
    if (UGameInstance* GI = GetGameInstance())
        if (auto* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>())
            Runtime->EndMissionPresentation();
    PackageIndex = -1;
    if (bStandaloneMission)
    {
        // The caller owns the legacy Mission; no story campaign selection or
        // story campaign mission state is changed here.
        CampaignPtr = StandaloneRepository;
        UE_LOG(LogTemp, Log, TEXT("[MissionBriefingDlg] Standalone Mission=%p Repository=%p"),
            MissionPtr, CampaignPtr);
    }
    else
    {
        // Preserve the original campaign-driven briefing behavior.
        CampaignPtr = Campaign::GetCampaign();
        MissionPtr = nullptr;
        const int32 MissionId = CampaignPtr ? CampaignPtr->GetMissionId() : -1;
        if (CampaignPtr && MissionId > 0)
            MissionPtr = CampaignPtr->GetMission(MissionId);
        UE_LOG(LogTemp, Warning,
            TEXT("[MissionBriefingDlg] Campaign=%p MissionId=%d"), CampaignPtr, MissionId);
    }

    UE_LOG(LogTemp, Warning,
        TEXT("[MissionBriefingDlg] ShowMsnDlg: CampaignPtr=%s MissionPtr=%s"),
        CampaignPtr ? TEXT("VALID") : TEXT("NULL"),
        MissionPtr ? TEXT("VALID") : TEXT("NULL"));

    if (MissionPtr)
    {
        const FString NameStr = ANSI_TO_TCHAR(MissionPtr->GetName());
        const FString DescStr = ANSI_TO_TCHAR(MissionPtr->GetDescription());
        const FString ObjStr = ANSI_TO_TCHAR(MissionPtr->GetObjective());
        const FString SitStr = ANSI_TO_TCHAR(MissionPtr->GetSituation());
        const FString SysStr = ANSI_TO_TCHAR(MissionPtr->GetSystem());
        const FString RegionStr = ANSI_TO_TCHAR(MissionPtr->GetRegion());
        const bool bIsScripted = MissionPtr->IsScripted();

        UE_LOG(LogTemp, Warning,
            TEXT("[MissionBriefingDlg] Mission Data: Name='%s' Desc='%s' Obj='%s' Sit='%s' Sys='%s' Region='%s' Scripted=%s Mission=%p Campaign=%p"),
            *NameStr,
            *DescStr,
            *ObjStr,
            *SitStr,
            *SysStr,
            *RegionStr,
            bIsScripted ? TEXT("true") : TEXT("false"),
            MissionPtr,
            CampaignPtr);

        if (!bIsScripted && !bStandaloneMission)
        {
            const bool bNeedsSitrep =
                SitStr.IsEmpty() ||
                SitStr.Equals(TEXT("Unknown"), ESearchCase::IgnoreCase) ||
                SitStr.Equals(TEXT("Mission Unknown"), ESearchCase::IgnoreCase) ||
                SitStr.Equals(TEXT("Unknown Mission"), ESearchCase::IgnoreCase) ||
                SitStr.Contains(TEXT("unknown"), ESearchCase::IgnoreCase);

            if (bNeedsSitrep)
            {
                if (CampaignPtr && MissionPtr->GetStarSystem())
                {
                    UE_LOG(LogTemp, Warning,
                        TEXT("[MissionBriefingDlg] Generating situation report for '%s'"),
                        *NameStr);

                    CampaignSituationReport Sitrep(CampaignPtr, MissionPtr);
                    Sitrep.GenerateSituationReport();

                    UE_LOG(LogTemp, Warning,
                        TEXT("[MissionBriefingDlg] Post-Sitrep: Situation='%s'"),
                        ANSI_TO_TCHAR(MissionPtr->GetSituation()));
                }
                else
                {
                    UE_LOG(LogTemp, Warning,
                        TEXT("[MissionBriefingDlg] Skipping sitrep for '%s': CampaignPtr=%s StarSystem=%s"),
                        *NameStr,
                        CampaignPtr ? TEXT("VALID") : TEXT("NULL"),
                        MissionPtr->GetStarSystem() ? TEXT("VALID") : TEXT("NULL"));
                }
            }
        }
        else
        {
            UE_LOG(LogTemp, Warning,
                TEXT("[MissionBriefingDlg] Scripted mission '%s': skipping CampaignSituationReport"),
                *NameStr);
        }
    }

    RefreshHeader();

    const bool bHasMission = (MissionPtr != nullptr);
    for (UButton* Tab : BriefingTabs)
        if (Tab) Tab->SetIsEnabled(bHasMission);

    for (UMenuButton* Button : AllMenuButtons)
    {
        if (Button)
        {
            Button->SetIsEnabled(bHasMission);
        }
    }

    if (MissionButton)
    {
        MissionButton->SetIsEnabled(bHasMission);
    }

    if (ReturnButton)
    {
        ReturnButton->SetIsEnabled(true);
    }

    if (MissionButtonText)
    {
        MissionButtonText->SetText(FText::FromString(TEXT("ACCEPT")));
    }

    if (ReturnButtonText)
    {
        ReturnButtonText->SetText(FText::FromString(TEXT("CANCEL")));
    }

    if (MissionSituationPanel)
    {
        MissionSituationPanel->SetParentDlg(this);
    }
    else
    {
        UE_LOG(LogTemp, Warning,
            TEXT("[MissionBriefingDlg] MissionSituationPanel widget is null"));
    }

    SetMode(EMissionBriefingMode::SIT);
}

void UMissionBriefingDlg::RefreshHeader()
{
    const FText Unavailable = FText::FromString(TEXT("â€”"));
    const bool bHasCampaign = CampaignPtr && (!bStandaloneMission || CampaignPtr->IsTraining());

    if (MissionTPlusText)
        MissionTPlusText->SetText(bHasCampaign ? ToTextFromUtf8(CampaignPtr->GetName()) : Unavailable);
    if (PlayerScoreText)
        PlayerScoreText->SetText(bHasCampaign ? FText::AsNumber(CampaignPtr->GetPlayerTeamScore()) : Unavailable);
    if (CurrentUnitText)
    {
        CombatGroup* Group = bHasCampaign ? CampaignPtr->GetPlayerGroup() : nullptr;
        CurrentUnitText->SetText(Group ? ToTextFromUtf8(Group->GetDescription())
            : NSLOCTEXT("MissionBriefing", "UnassignedUnit", "Unassigned"));
    }
    if (PlayerNameText)
        PlayerNameText->SetText(Unavailable);
    if (GameTimeText)
    {
        GameTimeText->SetText(Unavailable);
        HandleUniverseSecondTick(0);
    }
    if (PlayerNameText)
        if (auto* GI = GetGameInstance())
            if (const auto* Players = GI->GetSubsystem<UStarshatterPlayerSubsystem>())
                PlayerNameText->SetText(FText::FromString(Players->GetPlayerInfo().GetRankedDisplayName()));
    if (MissionNameText)
    {
        MissionNameText->SetText(
            MissionPtr ? ToTextFromUtf8(MissionPtr->GetName())
            : FText::FromString(TEXT("NO MISSION")));
    }

    if (MissionSystemText)
    {
        MissionSystemText->SetText(FText::GetEmpty());

        if (MissionPtr)
        {
            const char* SystemName = MissionPtr->GetSystem();

            if (SystemName && SystemName[0])
            {
                MissionSystemText->SetText(ToTextFromUtf8(SystemName));
            }
            else if (StarSystem* Sys = MissionPtr->GetStarSystem())
            {
                MissionSystemText->SetText(ToTextFromUtf8(Sys->GetName()));
            }
        }
    }

    if (MissionSectorText)
    {
        MissionSectorText->SetText(
            MissionPtr ? ToTextFromUtf8(MissionPtr->GetRegion())
            : FText::GetEmpty());
    }

    if (MissionTimeStartText)
    {
        if (MissionPtr)
        {
            char Buf[32] = { 0 };
            FormatDayTime(Buf, MissionPtr->GetStart());
            MissionTimeStartText->SetText(ToTextFromUtf8(Buf));
        }
        else
        {
            MissionTimeStartText->SetText(FText::GetEmpty());
        }
    }

    if (MissionTimeTargetLabelText)
        MissionTimeTargetLabelText->SetText(bShowTimeOnTarget
            ? NSLOCTEXT("MissionBriefing", "TRTTimeLabel", "TRT TIME") : FText::GetEmpty());

    if (MissionTimeTargetText)
    {
        if (bShowTimeOnTarget)
        {
            const int32 TimeOnTarget = CalcTimeOnTarget();
            if (TimeOnTarget > 0)
            {
                char Buf[32] = { 0 };
                FormatDayTime(Buf, TimeOnTarget);
                MissionTimeTargetText->SetText(ToTextFromUtf8(Buf));
            }
            else
            {
                MissionTimeTargetText->SetText(NSLOCTEXT("MissionBriefing", "UnknownTRTTime", "UNKNOWN"));
            }
        }
        else
        {
            MissionTimeTargetText->SetText(FText::GetEmpty());
        }
    }
}

void UMissionBriefingDlg::SetMode(EMissionBriefingMode NewMode)
{
    CurrentMode = NewMode;
    if (MissionSituationPanel) MissionSituationPanel->SetShipPreviewActive(NewMode == EMissionBriefingMode::SIT);

    if (MissionSwitcher)
    {
        UWidget* Page = nullptr;
        switch (CurrentMode)
        {
        case EMissionBriefingMode::SIT: Page = MissionSituationPanel; break;
        case EMissionBriefingMode::PKG: Page = MissionPackagePanel; break;
        case EMissionBriefingMode::NAV: Page = MissionNavPanel; break;
        case EMissionBriefingMode::WEP: Page = MissionWepPanel; break;
        }
        if (Page && Page->GetParent() == MissionSwitcher)
            MissionSwitcher->SetActiveWidget(Page);
        else
            MissionSwitcher->SetActiveWidgetIndex(static_cast<int32>(CurrentMode));
    }

    RefreshMenuSelection();
    RefreshBriefingTabStyles();

    switch (CurrentMode)
    {
    case EMissionBriefingMode::SIT:
        if (MissionSituationPanel)
        {
            MissionSituationPanel->RefreshFromMission();
        }
        break;

    case EMissionBriefingMode::PKG:
        if (MissionPackagePanel)
        {
            MissionPackagePanel->RefreshFromMission();
        }
        break;

    case EMissionBriefingMode::NAV:
        if (MissionNavPanel)
        {
            MissionNavPanel->RefreshFromMission();
        }
        break;

    case EMissionBriefingMode::WEP:
        UE_LOG(LogTemp, Warning,
            TEXT("[MissionBriefingDlg] Enter WEP: this=%p MissionPtr=%p MissionWepPanel=%p"),
            this,
            GetMissionPtr(),
            MissionWepPanel);

        if (MissionWepPanel)
        {
            MissionWepPanel->RefreshFromMission();
        }
        break;

    default:
        break;
    }
}

void UMissionBriefingDlg::RefreshMenuSelection()
{
    const int32 ModeIndex = static_cast<int32>(CurrentMode);
    const FString ActiveLabel = MenuItems.IsValidIndex(ModeIndex)
        ? MenuItems[ModeIndex]
        : FString();

    for (UMenuButton* Button : AllMenuButtons)
    {
        if (Button)
        {
            Button->SetSelected(Button->MenuOption == ActiveLabel);
        }
    }
}

void UMissionBriefingDlg::OnMenuToggleSelected(UMenuButton* SelectedButton)
{
    if (!SelectedButton)
    {
        return;
    }

    if (UStarshatterAudioSubsystem* AudioSS =
        GetGameInstance()->GetSubsystem<UStarshatterAudioSubsystem>())
    {
        AudioSS->PlayAcceptSound(this);
    }

    const FString& Option = SelectedButton->MenuOption;

    if (Option == TEXT("SIT"))
    {
        SetMode(EMissionBriefingMode::SIT);
    }
    else if (Option == TEXT("PKG"))
    {
        SetMode(EMissionBriefingMode::PKG);
    }
    else if (Option == TEXT("NAV"))
    {
        SetMode(EMissionBriefingMode::NAV);
    }
    else if (Option == TEXT("WEP") && bLiveMissionStarted)
    {
        ToggleHangar();
    }
}

void UMissionBriefingDlg::OnMenuToggleHovered(UMenuButton* HoveredButton)
{
    if (!HoveredButton)
    {
        return;
    }

    if (UStarshatterAudioSubsystem* AudioSS =
        GetGameInstance()->GetSubsystem<UStarshatterAudioSubsystem>())
    {
        AudioSS->PlayHoverSound(this);
    }
}

int32 UMissionBriefingDlg::CalcTimeOnTarget() const
{
    if (!MissionPtr)
    {
        return 0;
    }

    const auto& Elements = MissionPtr->GetElements();
    if (Elements.size() == 0)
    {
        return 0;
    }

    MissionElement* Element = Elements[0];
    if (!Element)
    {
        return 0;
    }

    FVector Loc(
        Element->GetLocation().X,
        Element->GetLocation().Y,
        Element->GetLocation().Z
    );

    Swap(Loc.Y, Loc.Z);

    int32 MissionTime = MissionPtr->GetStart();

    ListIter<Instruction> NavPt = Element->NavList();
    while (++NavPt)
    {
        const int32 Action = static_cast<int32>(NavPt->GetAction());

        FVector NavLoc(
            NavPt->GetLocation().X,
            NavPt->GetLocation().Y,
            NavPt->GetLocation().Z
        );

        const double Dist = FVector::Dist(Loc, NavLoc);

        const double Speed = NavPt->GetSpeed();
        const int32 ETR = (Speed > 0.0)
            ? static_cast<int32>(Dist / Speed)
            : static_cast<int32>(Dist / 500.0);

        MissionTime += ETR;
        Loc = NavLoc;

        if (Action >= static_cast<int32>(EInstruction::Escort))
        {
            return MissionTime;
        }
    }

    return 0;
}

void UMissionBriefingDlg::HandleSimulationUnloading()
{
    // This path is also used by debrief, replacement missions and shutdown.
    CloseEmptySectorPreview(true);
}

static TAutoConsoleVariable<int32> CVarPauseMissionLoadingGC(
    TEXT("ssw.Mission.PauseGCWhileLoading"), 1,
    TEXT("Defer regular garbage collection while the standalone mission loading cover is active."),
    ECVF_Default);

void UMissionBriefingDlg::ResumeMissionLoadingGC()
{
    if (!bOwnsMissionLoadingGCPause) return;
    bOwnsMissionLoadingGCPause = false;
    if (GEngine) GEngine->ResumeGarbageCollection();
}

namespace
{
class FMissionLoadingMovieInput final : public IInputProcessor
{
public:
    explicit FMissionLoadingMovieInput(FSimpleDelegate InSkip) : Skip(MoveTemp(InSkip)) {}
    void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
    bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
    {
        if (Event.GetKey() != EKeys::Escape || Event.IsRepeat()) return false;
        Skip.ExecuteIfBound();
        return true;
    }

private:
    FSimpleDelegate Skip;
};
}

void UMissionBriefingDlg::CloseMissionLoadingMovie()
{
    if (MissionLoadingMovieInput && FSlateApplication::IsInitialized())
        FSlateApplication::Get().UnregisterInputPreProcessor(MissionLoadingMovieInput);
    MissionLoadingMovieInput.Reset();
    if (MissionLoadingPlayer) MissionLoadingPlayer->Close();
    MissionLoadingPlayer = nullptr;
    MissionLoadingTexture = nullptr;
}

void UMissionBriefingDlg::CloseEmptySectorPreview(bool bPreserveSimulation)
{
    if (bClosingMissionPreview) return;
    TGuardValue<bool> ClosingGuard(bClosingMissionPreview, true);
    StationPA.Reset();
    CloseOrionReadyingRoom();
    // Close callbacks/input before their Ship* and MissionEvent* sources die.
    ClearTravelPresentation();
    DisableMissionMenuInput();
    if (MissionCameraRig) MissionCameraRig->Reset(GetOwningPlayer());
    MissionPlayerCameraActor.Reset();
    MissionPlayerCameraDistance = 0;
    bMissionTargetInspection = false;
    if (bLiveMissionStarted && GetGameInstance())
    {
        if (auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>())
        {
            Runtime->SetPaused(true);
            Runtime->EndMissionPresentation();
        }
        if (!bPreserveSimulation)
            if (Sim* Simulation = Sim::GetSim())
                if (Simulation->GetMission() == MissionPtr) Simulation->UnloadMission();
        if (auto* Timer = GetGameInstance()->GetSubsystem<UTimerSubsystem>()) Timer->StopMissionRun();
        bLiveMissionStarted = false;
        if (!bPreserveSimulation)
            if (auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>())
                Runtime->SetGameMode(EGameMode::CMPN);
    }
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(MissionTargetCameraTimer);
        if (MissionTargetOverlay.IsValid() && World->GetGameViewport())
            World->GetGameViewport()->RemoveViewportWidgetContent(MissionTargetOverlay.ToSharedRef());
    }
    bLiveMissionStarted = false;
    MissionTargetOverlay.Reset();
    SelectedMissionTarget.Reset();
    SelectedMissionTargetName = FText::GetEmpty();
    SelectedMissionTargetLocalBounds = FBox(ForceInit);
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(MissionSystemPrepareTimer);
        World->GetTimerManager().ClearTimer(MissionSunRevealTimer);
        World->GetTimerManager().ClearTimer(StoryFlightEndingTimer);
    }
    for (const TWeakObjectPtr<AActor>& Actor : MissionSunHiddenActors)
        if (Actor.IsValid()) Actor->SetActorHiddenInGame(false);
    MissionSunHiddenActors.Empty();
    MissionCameraReadyChecks = 0;
    MissionCameraStableSince = -1.0;
    MissionSceneFadeSince = -1.0;
    MissionLoadProgress = 0.f;
    if (IsValid(MissionPreviewCamera))
    {
        if (APlayerController* PC = GetOwningPlayer())
        {
            if (PC->GetViewTarget() == MissionPreviewCamera.Get())
            {
                AActor* RestoreTarget = PreviousMissionViewTarget.Get();
                if (!RestoreTarget) RestoreTarget = PC;
                PC->SetViewTarget(RestoreTarget);
            }
        }
        MissionPreviewCamera->Destroy();
        MissionPreviewCamera = nullptr;
    }
    PreviousMissionViewTarget.Reset();
    if (MissionSystemLevel)
    {
        MissionSystemLevel->OnLevelShown.RemoveDynamic(
            this, &UMissionBriefingDlg::HandleMissionSystemLevelShown);
        MissionSystemLevel->SetShouldBeVisible(false);
        MissionSystemLevel->SetShouldBeLoaded(false);
        MissionSystemLevel->SetIsRequestingUnloadAndRemoval(true);
        MissionSystemLevel = nullptr;
    }
    MissionSystemPackage.Empty();
    ResumeMissionLoadingGC();
    if (MissionSceneCover.IsValid())
    {
        if (UWorld* World = GetWorld())
            if (UGameViewportClient* Viewport = World->GetGameViewport())
                Viewport->RemoveViewportWidgetContent(MissionSceneCover.ToSharedRef());
        MissionSceneCover.Reset();
    }
    CloseMissionLoadingMovie();
    for (const TWeakObjectPtr<AActor>& Actor : PreviewHiddenActors)
    {
        if (Actor.IsValid()) Actor->SetActorHiddenInGame(false);
    }
    PreviewHiddenActors.Empty();
}

void UMissionBriefingDlg::HandleMissionSystemLevelShown()
{
    if (UWorld* World = GetWorld(); World && MissionSystemLevel)
    {
        MissionLoadProgress = .45f;
        World->GetTimerManager().SetTimer(MissionSystemPrepareTimer, this,
            &UMissionBriefingDlg::PrepareMissionSystem, .05f, false);
    }
}

void UMissionBriefingDlg::FailMissionStartup()
{
    UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] Live mission startup failed; returning to main menu"));
    if (auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>())
    {
        Runtime->SetPaused(true);
        Runtime->EndMissionPresentation();
    }
    CloseEmptySectorPreview();
    if (manager) manager->ShowMenuDlg();
    if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 12.f, FColor::Red,
        TEXT("Unable to start the live scene. Your pilot save has been kept. See the startup log."));
}

void UMissionBriefingDlg::PrepareMissionSystem()
{
    UWorld* World = GetWorld();
    APlayerController* PC = GetOwningPlayer();
    if (!World || !PC || !MissionSystemLevel)
    {
        ResumeMissionLoadingGC();
        return;
    }

    // Some authored system maps contain an unconfigured builder. Resolve the
    // selected mission explicitly before looking for its star or Sim regions.
    if (MissionPtr)
    {
        const FString SystemName=ToTextFromUtf8(MissionPtr->GetSystem()).ToString().TrimStartAndEnd();
        for (TActorIterator<ASystemSceneBuilder> It(World); It; ++It)
        {
            if (It->GetLevel()!=MissionSystemLevel->GetLoadedLevel())continue;
            if (!It->GetLastResolvedSystemName().Equals(SystemName,ESearchCase::IgnoreCase) ||
                It->GetSpawnedBodies().IsEmpty())
            {
                It->bBuildOnBeginPlay=false;
                It->DataSource=ESystemSceneSource::StarSystem;
                It->TargetSystemName=SystemName;
                It->TargetGalaxyName.Empty();
                It->BuildSystemScene();
            }
            break;
        }
    }

    // Builders can spawn into the persistent level: also check the owner chain.
    UStaticMeshComponent* StarMesh = nullptr;
    for (TActorIterator<AActor> It(World); It && !StarMesh; ++It)
    {
        bool bBelongsToMission = false;
        for (AActor* Owner = *It; Owner; Owner = Owner->GetOwner())
        {
            if (Owner->GetLevel() == MissionSystemLevel->GetLoadedLevel())
            {
                bBelongsToMission = true;
                break;
            }
        }
        if (!bBelongsToMission) continue;
        TArray<UStaticMeshComponent*> Meshes;
        It->GetComponents<UStaticMeshComponent>(Meshes, true);
        for (UStaticMeshComponent* Mesh : Meshes)
        {
            if (IsValid(Mesh) && Mesh->GetFName() == FName(TEXT("SM_Star")) &&
                Mesh->GetStaticMesh())
            {
                StarMesh = Mesh;
                break;
            }
        }
    }
    if (!StarMesh)
    {
        UE_LOG(LogTemp, Warning, TEXT("[MissionBriefing] No mission SM_Star mesh to frame"));
        FailMissionStartup();
        return;
    }

    // OnLevelShown runs before this level's first rendered frame. Hide the
    // complete star actor tree, including its corona and particle effects.
    AActor* SunRoot = StarMesh->GetOwner();
    while (SunRoot && SunRoot->GetParentActor()) SunRoot = SunRoot->GetParentActor();
    TArray<AActor*> SunActors;
    if (SunRoot)
    {
        SunActors.Add(SunRoot);
        SunRoot->GetAllChildActors(SunActors, true);
        SunActors.AddUnique(SunRoot);
    }
    for (AActor* Actor : SunActors)
    {
        if (IsValid(Actor) && !Actor->IsHidden())
        {
            MissionSunHiddenActors.AddUnique(Actor);
            Actor->SetActorHiddenInGame(true);
        }
    }

    FBoxSphereBounds Bounds = StarMesh->CalcBounds(StarMesh->GetComponentTransform());
    FString FocusName = TEXT("primary star");
    bool bFocusPlanet = false;
    const FString RegionName = MissionPtr
        ? ToTextFromUtf8(MissionPtr->GetRegion()).ToString().TrimStartAndEnd() : FString();
    for (TActorIterator<ASystemSceneBuilder> It(World); It; ++It)
    {
        if (It->GetLevel() != MissionSystemLevel->GetLoadedLevel()) continue;
        FSpawnedSystemRegion Region;
        if (!It->GetRegionByName(RegionName, Region) &&
            !It->GetRegionByName(RegionName + TEXT("_REGION"), Region)) continue;
        for (const FSpawnedSystemBody& Body : It->GetSpawnedBodies())
        {
            if (Body.bIsOrbit || !IsValid(Body.Actor)) continue;
            if (!Body.BodyName.Equals(Region.AnchorBodyName, ESearchCase::IgnoreCase) &&
                Body.Actor != Region.ParentActor) continue;
            FocusName = Body.BodyName;
            bFocusPlanet = Body.ParentActor != nullptr || Body.bIsMoon;
            if (bFocusPlanet)
            {
                // Use the physical surface, excluding orbit rings and effects.
                UStaticMeshComponent* Surface = nullptr;
                if (APlanetActor* Planet = Cast<APlanetActor>(Body.Actor.Get()))
                    Surface = Planet->GetPlanetMeshComponent();
                if (Surface && Surface->GetStaticMesh())
                    Bounds = Surface->CalcBounds(Surface->GetComponentTransform());
                else
                {
                    const double R = FMath::Max(1.0f, Body.VisualRadiusUnits);
                    Bounds = FBoxSphereBounds(Body.Actor->GetActorLocation(), FVector(R), R);
                }
                TArray<AActor*> FocusActors;
                Body.Actor->GetAllChildActors(FocusActors, true);
                FocusActors.AddUnique(Body.Actor.Get());
                for (AActor* Actor : FocusActors)
                {
                    if (IsValid(Actor) && !Actor->IsHidden())
                    {
                        MissionSunHiddenActors.AddUnique(Actor);
                        Actor->SetActorHiddenInGame(true);
                    }
                }
            }
            break;
        }
        break;
    }
    if (!StartLiveMission())
    {
        FailMissionStartup();
        return;
    }
    MissionLoadProgress = .85f;
    const double Radius = FMath::Max(1.0, Bounds.BoxExtent.GetMax());
    int32 Width = 0, Height = 0;
    PC->GetViewportSize(Width, Height);
    if (Width <= 0) Width = 1920;

    if (!IsValid(MissionPreviewCamera))
    {
        MissionPreviewCamera = World->SpawnActor<AMissionViewCamera>();
        if (!MissionPreviewCamera)
        {
            FailMissionStartup();
            return;
        }
        PreviousMissionViewTarget = PC->GetViewTarget();
    }
    UCameraComponent* Camera = MissionPreviewCamera->GetCameraComponent();
    Camera->SetFieldOfView(60.0f);
    Camera->bConstrainAspectRatio = false;
    Camera->bOverrideAspectRatioAxisConstraint = true;
    Camera->AspectRatioAxisConstraint = AspectRatio_MaintainXFOV;
    const double FocalPixels = Width / (2.0 * FMath::Tan(FMath::DegreesToRadians(30.0)));
    const double DiameterPixels = bFocusPlanet ? 128.0 : 64.0;
    const double Ratio = FocalPixels / (DiameterPixels * 0.5);
    const double Distance = Radius * FMath::Sqrt(1.0 + Ratio * Ratio);
    const FRotator Rotation = PC->PlayerCameraManager
        ? PC->PlayerCameraManager->GetCameraRotation() : FRotator::ZeroRotator;
    MissionPreviewCamera->SetActorLocationAndRotation(
        Bounds.Origin - Rotation.Vector() * Distance, Rotation);
    PC->SetViewTarget(MissionPreviewCamera.Get());
    // Position the flight camera before the cover's existing warmup/reveal checks.
    bMissionTargetInspection = false;
    MissionPlayerCameraActor.Reset();
    MissionPlayerCameraSearchTime = 0;
    MissionPlayerCameraDistance = 0;
    MissionTargetZoomDistance = 1.0;
    MissionTargetLastUpdate = World->GetTimeSeconds();
    UpdateMissionTargetCamera();
    FTimerManagerTimerParameters FlightCameraTimerParameters;
    FlightCameraTimerParameters.bLoop = true;
    FlightCameraTimerParameters.bMaxOncePerFrame = true;
    World->GetTimerManager().SetTimer(MissionTargetCameraTimer, this,
        &UMissionBriefingDlg::UpdateMissionTargetCamera, 0.000001f, FlightCameraTimerParameters);
    // Warm up all visuals behind the cover, including the star's effects.
    for (const TWeakObjectPtr<AActor>& Actor : MissionSunHiddenActors)
        if (Actor.IsValid()) Actor->SetActorHiddenInGame(false);
    MissionSunHiddenActors.Empty();
    MissionCameraReadyChecks = 0;
    MissionCameraStableSince = -1.0;
    World->GetTimerManager().SetTimer(MissionSunRevealTimer, this,
        &UMissionBriefingDlg::RevealMissionSunWhenCameraReady, 0.05f, true);
    if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Framed region object %s at distance %.2f"),
        *FocusName, Distance);
}

void UMissionBriefingDlg::RevealMissionSunWhenCameraReady()
{
    UWorld* World = GetWorld();
    if (World && MissionSystemLevel)
        if (auto* Instance = GetGameInstance())
            if (auto* Runtime = Instance->GetSubsystem<USSWRuntimeSubsystem>(); Runtime && Runtime->GetFighterVisualWarmupProgress())
            {
                Runtime->AdvanceFighterVisualWarmup();
                return;
            }
    if (!World || !MissionSystemLevel)
    {
        ResumeMissionLoadingGC();
        if (World) World->GetTimerManager().ClearTimer(MissionSunRevealTimer);
        return;
    }
    if (!IsValid(MissionPreviewCamera))
    {
        FailMissionStartup();
        return;
    }

    const double Now = World->GetRealTimeSeconds();
    if (MissionSceneFadeSince >= 0.0)
    {
        const float Fade = FMath::Clamp(static_cast<float>((Now - MissionSceneFadeSince) / .45), 0.f, 1.f);
        if (MissionSceneCover.IsValid())
            MissionSceneCover->SetRenderOpacity(1.f - FMath::SmoothStep(0.f, 1.f, Fade));
        if (Fade < 1.f) return;
    }
    else if (!IsMissionCameraReady(GetOwningPlayer(), Now) ||
        (bBriefingWaitingForSceneReveal && !BriefingMaterialsReady(FPlatformTime::Seconds())))
    {
        return;
    }
    else
    {
        const bool bCoveredFlight = MissionSceneCover.IsValid() && bLiveMissionStarted &&
            !bGroundBriefingRoom && World->GetNetMode() == NM_Standalone;
        const bool bCollectAfterLoading = bCoveredFlight && bOwnsMissionLoadingGCPause;
        ResumeMissionLoadingGC();
        // Service the loading allocation burst while the cover is still opaque.
        // Use the normal end-of-frame collection, never a blocking full purge.
        if (bCollectAfterLoading && GEngine) GEngine->ForceGarbageCollection(false);
        if (MissionSceneCover.IsValid())
        {
            MissionLoadProgress = 1.f;
            if (bBriefingWaitingForSceneReveal)
                if (auto* Owner = GetOwningPlayer(); Owner && Owner->PlayerCameraManager)
                    Owner->PlayerCameraManager->SetManualCameraFade(1.f, FLinearColor::Black, false);
            MissionSceneFadeSince = Now;
            // Let groom LOD and streaming settle at the actual close-up distance.
            // Evaluate a stationary cut under cover, without playing dialogue.
            if (bBriefingWaitingForSceneReveal && !bGroundBriefingRoom)
            {
                auto* Sequence = OrionBriefingSequence.Get();
                if (auto* Player = Sequence ? Sequence->GetSequencePlayer() : nullptr)
                {
                    auto* Origin = NewObject<UDefaultLevelSequenceInstanceData>(Sequence);
                    Origin->TransformOrigin = OrionBriefingOrigin;
                    Sequence->DefaultInstanceData = Origin;
                    Sequence->bOverrideInstanceData = true;
                    Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(
                        Player->GetStartTime().Time, EUpdatePositionMethod::Jump));
                    MissionSceneFadeSince += 1.25;
                }
            }
            return;
        }
    }

    for (const TWeakObjectPtr<AActor>& Actor : MissionSunHiddenActors)
        if (Actor.IsValid()) Actor->SetActorHiddenInGame(false);
    MissionSunHiddenActors.Empty();
    if (MissionSceneCover.IsValid())
    {
        if (UGameViewportClient* Viewport = World->GetGameViewport())
            Viewport->RemoveViewportWidgetContent(MissionSceneCover.ToSharedRef());
        MissionSceneCover.Reset();
        UE_LOG(LogTemp, Display, TEXT("[MissionBriefing] Loading card dismissed."));
    }
    CloseMissionLoadingMovie();
    World->GetTimerManager().ClearTimer(MissionSunRevealTimer);

    if (bLiveMissionStarted)
    {
        if (auto* Timer = GetGameInstance()->GetSubsystem<UTimerSubsystem>()) Timer->StartMissionRun(true);
        if (auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>()) Runtime->SetPaused(false);
        Sim* Simulation = Sim::GetSim();
        const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
        if (MissionPtr && Pilot && Pilot->GetFlightPhase() >= EOPSMode::LAUNCH &&
            !OrionReadyingPawn.IsValid() && !bOrionBriefingStarted)
        {
            const FString Speaker = MissionPtr->GetRadioBriefingSpeaker();
            // A story can have a complete script before its recording is available.
            if (!Speaker.IsEmpty() || (!MissionPtr->IsFreeFlight() && !MissionPtr->GetBriefingCaptionText().IsEmpty()))
                ShowOrionBriefingCaptions(Speaker);
        }
        if (MissionPtr && MissionPtr->IsStoryMission())
        {
            bool bHasScriptedEnding = false;
            ListIter<MissionEvent> Events = MissionPtr->GetEvents();
            while (++Events && !bHasScriptedEnding)
                bHasScriptedEnding = Events.value()->Event() == MissionEvent::END_MISSION;

            if (!bHasScriptedEnding)
                World->GetTimerManager().SetTimer(StoryFlightEndingTimer, this,
                    &UMissionBriefingDlg::CheckStoryFlightEnding, 0.5f, true);
        }
    }
    if (bBriefingWaitingForSceneReveal)
    {
        bBriefingWaitingForSceneReveal = false;
        if (auto* Owner = GetOwningPlayer())
        {
            Owner->SetIgnoreMoveInput(false);
            if (Owner->PlayerCameraManager)
                Owner->PlayerCameraManager->StartCameraFade(1.f, 0.f, .55f, FLinearColor::Black, false, false);
        }
        if (auto* PC = GetOwningPlayer())
            if (auto* Walker = Cast<AStarshatterWarsCharacter>(OrionReadyingPawn.Get()); Walker && PC->GetPawn() == Walker)
                StartOrionBriefing(*PC, *Walker);
    }
}

void UMissionBriefingDlg::CheckStoryFlightEnding()
{
    Sim* Simulation = Sim::GetSim();
    if (!Simulation || Simulation->GetMission() != MissionPtr || !bLiveMissionStarted || bMissionCompleteHandedOff)
    {
        GetWorld()->GetTimerManager().ClearTimer(StoryFlightEndingTimer);
        return;
    }

    Ship* Pilot = Simulation->GetPlayerShip();
    SimElement* Flight = Pilot ? Pilot->GetElement() : Simulation->GetPlayerElement();
    if (!Flight) return;

    ListIter<Instruction> Route = Flight->GetFlightPlan();
    while (++Route)
        if (Route->GetAction() == EInstruction::RTB || Route->GetAction() == EInstruction::Dock)
        {
            GetWorld()->GetTimerManager().ClearTimer(StoryFlightEndingTimer);
            return;
        }

    auto Evidence = CollectMissionDebriefEvidence(MissionPtr, Flight, nullptr);
    Evidence.bLost = !Pilot || Pilot->IsDead() || Pilot->IsDying();
    const auto Outcome = EvaluateStoryFlightEnding(Evidence);
    if (!Outcome.IsSet()) return;

    bPrimaryObjectivesAnnounced = true;
    RadioView::Message(Outcome.GetValue() ? "Mission complete. Primary objectives achieved."
        : Evidence.bLost ? "Mission failed. Player ship lost." : "Mission failed. A primary objective was lost.");
    GetWorld()->GetTimerManager().SetTimer(StoryFlightEndingTimer,
        FTimerDelegate::CreateWeakLambda(this, [this, Outcome]()
        {
            if (Sim* LiveSim = Sim::GetSim(); bLiveMissionStarted && !bMissionCompleteHandedOff &&
                LiveSim && LiveSim->GetMission() == MissionPtr && !LiveSim->IsComplete())
                MissionPtr->EndFromScript(Outcome);
        }), 8.0f, false);
}

bool UMissionBriefingDlg::BriefingMaterialsReady(double Now)
{
    // Bound failed imports without revealing placeholder materials.
    if (Now - BriefingWarmupStart > 90.)
    {
        UE_LOG(LogTemp, Error, TEXT("[OrionBriefing] Timed out awaiting %d materials and %d textures"),
            BriefingMaterials.Num(), BriefingTextures.Num());
        FailMissionStartup();
        return false;
    }
    TArray<UTexture*> Textures;
    for (auto It = BriefingMaterials.CreateIterator(); It; ++It)
    {
        if (UMaterialInterface* Material = It->Get())
        {
            // A usable active shader map can coexist with unfinished editor
            // permutations. Never synchronously compile those during a fade.
            if (!FApp::CanEverRender())
            {
                It.RemoveCurrent();
                continue;
            }
            const FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform);
            {
                const FMaterialShaderMap* Map = Resource ? Resource->GetGameThreadShaderMap() : nullptr;
                if (Resource && (!Map || !Map->IsValidForRendering())) continue;
                if (!Resource && Material->IsCompiling()) continue;
            }
            Textures.Reset();
            // Only wait on bindings used by the active shader, including instance overrides.
            if (Resource)
                Material->GetTextureExpressionValues(Resource, Textures, nullptr, true, true);
            else
                Material->GetUsedTextures(Textures, {}, GMaxRHIShaderPlatform);
            for (UTexture* Texture : Textures)
            {
                // Runtime render targets and live media are produced on demand.
                if (!IsValid(Texture) || !Texture->IsAsset() || !Texture->IsA<UTexture2D>() || BriefingTextures.Contains(Texture)) continue;
                // Do not pin every high-resolution mip on a memory-limited GPU.
                // Streaming can refine the texture after its initial resource is live.
                BriefingTextures.Add(Texture);
            }
        }
        It.RemoveCurrent();
    }
    for (auto It = BriefingTextures.CreateIterator(); It; ++It)
    {
        UTexture* Texture = It->Get();
        if (!Texture || (!Texture->IsCompiling() && Texture->GetResource() && !Texture->HasPendingRenderResourceInitialization()))
        {
            It.RemoveCurrent();
            continue;
        }
        if (Now - BriefingWarmupStart < 5.) continue;
#if WITH_EDITOR
        // Finalize completed texture jobs behind the cover, never wait on unfinished builds.
        if (Texture->IsCompiling())
        {
            if (Texture->IsAsyncCacheComplete() && !BriefingResourceRetries.Contains(Texture))
            {
                BriefingResourceRetries.Add(Texture);
                FTextureCompilingManager::Get().FinishCompilation({Texture});
            }
            continue;
        }
#endif
        // A loaded asset may have no GPU resource. Request it once and recheck next tick.
        if (!Texture->GetResource() && !BriefingResourceRetries.Contains(Texture) &&
            !Texture->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
        {
            BriefingResourceRetries.Add(Texture);
            UE_LOG(LogTemp, Display, TEXT("[OrionBriefing] Restoring resource %s"), *Texture->GetPathName());
            Texture->UpdateResource();
        }
    }
    if (BriefingMaterials.Num() || BriefingTextures.Num())
    {
        if (Now - BriefingWarmupStart > 4. && Now + BriefingReadySince > 5.)
        {
            UE_LOG(LogTemp, Display, TEXT("[OrionBriefing] Waiting for %d materials (%s), %d textures (%s)"),
                BriefingMaterials.Num(), BriefingMaterials.Num() ? *GetNameSafe(BriefingMaterials.CreateConstIterator()->Get()) : TEXT("-"),
                BriefingTextures.Num(), BriefingTextures.Num() ? *GetNameSafe(BriefingTextures.CreateConstIterator()->Get()) : TEXT("-"));
            BriefingReadySince = -Now;
        }
        return false;
    }
    for (const auto& Weak : BriefingPrimitives)
        if (auto* Part = Weak.Get(); Part && Part->IsPSOPrecaching()) return false;
    if (BriefingReadySince < BriefingWarmupStart) BriefingReadySince = Now;
    if (Now - BriefingReadySince < 2.35) return false;
    UE_LOG(LogTemp, Display, TEXT("[OrionBriefing] Scene materials ready in %.2fs"), Now - BriefingWarmupStart);
    BriefingPrimitives.Reset();
    return true;
}

bool UMissionBriefingDlg::IsMissionCameraReady(APlayerController* PC, double Now)
{
    if (bLiveMissionStarted && !MissionPlayerCameraActor.IsValid())
        UpdateMissionTargetCamera();

    const bool bReadyingViewReady = PC && PC->PlayerCameraManager && OrionReadyingPawn.IsValid() &&
        PC->GetPawn() == OrionReadyingPawn.Get() && PC->GetViewTarget() == OrionReadyingPawn.Get();
    const bool bFlightViewReady = PC && PC->PlayerCameraManager &&
        PC->GetViewTarget() == MissionPreviewCamera.Get() &&
        PC->PlayerCameraManager->GetCameraLocation().Equals(MissionPreviewCamera->GetActorLocation(), 1.0f) &&
        PC->PlayerCameraManager->GetCameraRotation().Equals(MissionPreviewCamera->GetActorRotation(), 0.1f) &&
        FMath::IsNearlyEqual(PC->PlayerCameraManager->GetFOVAngle(),
            MissionPreviewCamera->GetCameraComponent()->FieldOfView, 0.1f);
    if (!bReadyingViewReady && !bFlightViewReady)
    {
        MissionCameraReadyChecks = 0;
        MissionCameraStableSince = -1.0;
        return false;
    }
    ++MissionCameraReadyChecks;
    // Timer callbacks can catch up within one frame, so measure the warmup in real time.
    if (MissionCameraStableSince < 0.0) MissionCameraStableSince = Now;
    const double StableFor = Now - MissionCameraStableSince;
    if (MissionCameraReadyChecks < 2 || StableFor < 1.5) return false;
#if WITH_EDITOR
    // Keep the loading UI responsive while entry shaders drain. A busy editor
    // or unrelated shader jobs must never hold the mission indefinitely.
    if (bLiveMissionStarted && StableFor < 18.0 && GShaderCompilingManager &&
        GShaderCompilingManager->GetNumRemainingJobs() > 0) return false;
#endif
    if (bLiveMissionStarted && !MissionPlayerCameraActor.IsValid() && !bReadyingViewReady)
    {
        if (StableFor < 5.0) return false;
        UE_LOG(LogTemp, Warning, TEXT("[MissionCamera] Revealing mission before player visual is ready"));
    }
    return true;
}

namespace
{
class SFlightPanelWindow : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SFlightPanelWindow) {}
        SLATE_ARGUMENT(FText, Title)
        SLATE_EVENT(FSimpleDelegate, OnClose)
        SLATE_DEFAULT_SLOT(FArguments, Content)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        ChildSlot
        [
            SNew(SBorder).BorderImage(&FlightPanelStyle::Window()).Padding(6)
            [SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight()
            [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)
            [
                SAssignNew(TitleBar, SBorder).BorderImage(&FlightPanelStyle::TitleBar())
                .Padding(FMargin(12, 6)).Cursor(EMouseCursor::CardinalCross)
                .OnMouseButtonDown_Lambda([this](const FGeometry&, const FPointerEvent& Event)
                {
                    return Event.GetEffectingButton() == EKeys::LeftMouseButton
                        ? FReply::Handled().CaptureMouse(TitleBar.ToSharedRef()) : FReply::Unhandled();
                })
                .OnMouseMove_Lambda([this](const FGeometry&, const FPointerEvent& Event)
                {
                    if (!TitleBar->HasMouseCapture() || !Move) return FReply::Unhandled();
                    Move(Event);
                    return FReply::Handled();
                })
                .OnMouseButtonUp_Lambda([this](const FGeometry&, const FPointerEvent& Event)
                {
                    return Event.GetEffectingButton() == EKeys::LeftMouseButton && TitleBar->HasMouseCapture()
                        ? FReply::Handled().ReleaseMouseCapture() : FReply::Unhandled();
                })
                [SNew(STextBlock).Text(Args._Title).Font(MissionUIStyle::GetInfoLabelFont(15))]
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
            [
                SNew(SBox).WidthOverride(36).HeightOverride(36)
                [SNew(SButton).ButtonStyle(FlightPanelStyle::IsMarakan() ? &Buttons.Red : &Buttons.Cyan).ContentPadding(0)
                    .HAlign(HAlign_Center).VAlign(VAlign_Center)
                    .IsFocusable(false).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Close panel")))
                    .OnClicked_Lambda([Close = Args._OnClose]() { Close.ExecuteIfBound(); return FReply::Handled(); })
                    [SNew(SPanelCloseIcon)]]
            ]]
            + SVerticalBox::Slot().FillHeight(1).Padding(0, 6, 0, 0)
            [SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)[Args._Content.Widget]]]
        ];
    }

    FReply OnPreviewMouseButtonDown(const FGeometry&, const FPointerEvent&) override
    {
        if (Raise) Raise();
        return FReply::Unhandled();
    }

    FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override
    {
        // Children get first chance to scroll or zoom. Keep any unused wheel input off the flight camera.
        return FReply::Handled();
    }

    TFunction<void()> Raise;
    TFunction<void(const FPointerEvent&)> Move;

private:
    TSharedPtr<SBorder> TitleBar;
    FInMissionButtonStyle Buttons;
};
}

namespace
{
const FButtonStyle& OrionSystemsTileStyle()
{
    static const FButtonStyle Style = FButtonStyle()
        .SetNormal(FSlateRoundedBoxBrush(FLinearColor(.027f,.053f,.073f), FVector4(3,9,3,3),
            FLinearColor(.15f,.28f,.34f), 1.f))
        .SetHovered(FSlateRoundedBoxBrush(FLinearColor(.047f,.148f,.18f), FVector4(3,9,3,3),
            FLinearColor(.35f,.75f,.78f), 1.f))
        .SetPressed(FSlateRoundedBoxBrush(FLinearColor(.065f,.22f,.25f), FVector4(3,9,3,3),
            FLinearColor(.53f,.88f,.87f), 1.f))
        .SetDisabled(FSlateRoundedBoxBrush(FLinearColor(.021f,.031f,.043f), FVector4(3,9,3,3),
            FLinearColor(.08f,.13f,.17f), 1.f))
        .SetNormalPadding(FMargin(0))
        .SetPressedPadding(FMargin(0,1,0,0));
    return Style;
}

bool IsLandingPresentationActive()
{
    auto* Simulation = Sim::GetSim();
    const Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return Player && Player->GetFlightPhase() >= EOPSMode::RECOVERY;
}
}

bool UMissionBriefingDlg::CanOpenFlightPanel() const
{
    return bLiveMissionStarted && !bMissionCompleteHandedOff && GetWorld() && !GetWorld()->IsPaused()
        && ((bOpeningOrionTerminal && GetOwningPlayer() && Cast<AStarshatterWarsCharacter>(GetOwningPlayer()->GetPawn())) || (bOpeningStationService && FStationServices::IsDocked()) || (MissionPtr && MissionPtr->IsFreeFlight()) || !(Sim::GetSim() && Sim::GetSim()->HasPlayerDocked()))
        && !TravelTransition && !MissionSceneCover
        && !(MissionQuitMenu && MissionQuitMenu->IsMenuShown());
}

bool UMissionBriefingDlg::CanOpenCameraAndRadio() const
{
    if (!CanOpenFlightPanel()) return false;

    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return Pilot && !(Pilot->GetDock() && Pilot->GetDock()->IsLaunchDeck()
        && Pilot->GetFlightPhase() < EOPSMode::ACTIVE);
}

void UMissionBriefingDlg::InstallFlightPanelToolbar()
{
    if (FlightPanelToolbar || !MissionPtr || !GetWorld() || !GetWorld()->GetGameViewport()) return;
    FlightPanelCanvas = SNew(SConstraintCanvas).Visibility(EVisibility::SelfHitTestInvisible)
        .ForceVolatile(true);
    FlightPanelZ = 0;

    const auto InformationGrid = SNew(SUniformGridPanel).SlotPadding(FMargin(3.f))
        .MinDesiredSlotWidth(51.f).MinDesiredSlotHeight(51.f);
    OrionInformationButtons = InformationGrid;
    int32 InformationButtonIndex = 0;
    using FToggle = void (UMissionBriefingDlg::*)();
    const auto QuantumPilot = []() -> const Ship*
    {
        Sim* Simulation = Sim::GetSim();
        return Simulation ? Simulation->GetPlayerShip() : nullptr;
    };
    auto AddButton = [this, &InformationGrid, &InformationButtonIndex, QuantumPilot](const TCHAR* Label, EShipSystemIcon Icon, FToggle Toggle,
        const TSharedPtr<SWidget> UMissionBriefingDlg::* Panel, bool bRequiresLaunch = false)
    {
        const bool bQuantum = Toggle == &UMissionBriefingDlg::ToggleQuantumTravel;
        constexpr int32 Columns = 12;
        const int32 Index = InformationButtonIndex++;
        const FText AccessibleLabel = FText::FromString(Label);
        const auto Button = SNew(SButton).ButtonStyle(&OrionSystemsTileStyle())
            .HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(FMargin(8.f))
            .ToolTip(MissionUIStyle::MakeToolTip(AccessibleLabel))
            .IsEnabled_Lambda([this, Toggle, bRequiresLaunch, bQuantum, QuantumPilot]()
            {
                const auto* PC = GetOwningPlayer();
                const bool bOnFoot = PC && Cast<AStarshatterWarsCharacter>(PC->GetPawn());
                if (bRequiresLaunch && (bOnFoot || !CanOpenCameraAndRadio()))
                    return false;
                if (bQuantum)
                {
                    const Ship* Pilot = QuantumPilot();
                    return !bOnFoot && Pilot && Pilot->GetQuantumDrive();
                }
                if (Toggle == &UMissionBriefingDlg::ToggleMarketplace)
                    return CanOpenMarketplace();
                if (Toggle == &UMissionBriefingDlg::ToggleStationServices)
                    return CanOpenStationServices();
                return true;
            })
            .OnClicked_Lambda([this, Toggle, Panel, Label]()
            {
                // Keep the cursor owned by the information window while its child opens.
                TGuardValue<bool> TerminalFrame(bOpeningOrionTerminal, true);
                if (Toggle)
                    (this->*Toggle)();
                if (Panel && (this->*Panel).IsValid())
                    PanelAttention.Acknowledge(FName(Label));
                CloseOrionInformation();
                return FReply::Handled();
            })
            [
                SNew(SBox).WidthOverride(25.f).HeightOverride(25.f)[SNew(SShipSystemIcon).Icon(Icon)]
            ];
#if WITH_ACCESSIBILITY
        Button->SetAccessibleBehavior(EAccessibleBehavior::Custom, TAttribute<FText>(AccessibleLabel));
#endif
        InformationGrid->AddSlot(Index % Columns, Index / Columns)[Button];
    };
    AddButton(TEXT("Agents"), EShipSystemIcon::Agent, &UMissionBriefingDlg::ToggleAgents, &UMissionBriefingDlg::AgentsPopup);
    AddButton(TEXT("Camera"), EShipSystemIcon::Camera, &UMissionBriefingDlg::ToggleFlightCameraPanel, nullptr, true);
    AddButton(TEXT("Contacts"), EShipSystemIcon::Sensor, &UMissionBriefingDlg::ToggleContactsPanel, &UMissionBriefingDlg::ContactsPopup);
    AddButton(TEXT("Cargo Manifest"), EShipSystemIcon::Cargo, &UMissionBriefingDlg::ToggleCargoManifest, &UMissionBriefingDlg::CargoManifestPopup);
    AddButton(TEXT("Contracts"), EShipSystemIcon::Contracts, &UMissionBriefingDlg::ToggleContracts, &UMissionBriefingDlg::ContractsPopup);
    AddButton(TEXT("Engineering"), EShipSystemIcon::Reactor, &UMissionBriefingDlg::ToggleEngineering, &UMissionBriefingDlg::EngineeringPopup);
    AddButton(TEXT("Carrier Operations"), EShipSystemIcon::Deck, &UMissionBriefingDlg::ToggleFlightOpsPopup, &UMissionBriefingDlg::FlightOpsPopup);
    AddButton(TEXT("Fleet Operations"), EShipSystemIcon::Navigation, &UMissionBriefingDlg::ToggleFleetOperationsPopup, nullptr);
    AddButton(TEXT("Intel"), EShipSystemIcon::Intel, &UMissionBriefingDlg::ToggleIntelPopup, &UMissionBriefingDlg::IntelPopup);
    AddButton(TEXT("Marketplace"), EShipSystemIcon::Marketplace, &UMissionBriefingDlg::ToggleMarketplace, &UMissionBriefingDlg::MarketplacePopup);
    AddButton(TEXT("Mining Drones"), EShipSystemIcon::MiningDrone, &UMissionBriefingDlg::ToggleMiningDrones, &UMissionBriefingDlg::MiningDronesPopup);
    AddButton(TEXT("Mission"), EShipSystemIcon::Reference, &UMissionBriefingDlg::ToggleMissionPopup, &UMissionBriefingDlg::MissionPopup);
    AddButton(TEXT("Navigation"), EShipSystemIcon::Navigation, &UMissionBriefingDlg::ToggleNavigationPopup, &UMissionBriefingDlg::NavigationPopup);
    AddButton(TEXT("Objectives"), EShipSystemIcon::Computer, &UMissionBriefingDlg::ToggleObjectivesPopup, &UMissionBriefingDlg::ObjectivesPopup);
    AddButton(TEXT("Options"), EShipSystemIcon::Options, &UMissionBriefingDlg::ToggleLiveOptions, &UMissionBriefingDlg::LiveOptionsPopup);
    AddButton(TEXT("Player Logbook"), EShipSystemIcon::Gazetteer, &UMissionBriefingDlg::TogglePlayers, &UMissionBriefingDlg::PlayersPopup);
    AddButton(TEXT("Logistics"), EShipSystemIcon::Production, &UMissionBriefingDlg::ToggleProduction, &UMissionBriefingDlg::ProductionPopup);
    AddButton(TEXT("Quantum"), EShipSystemIcon::Jump, &UMissionBriefingDlg::ToggleQuantumTravel, &UMissionBriefingDlg::QuantumPopup);
    AddButton(TEXT("Radio"), EShipSystemIcon::Radio, &UMissionBriefingDlg::ToggleFighterRadio, nullptr, true);
    AddButton(TEXT("Ship Store"), EShipSystemIcon::ShipStore, &UMissionBriefingDlg::ToggleShipStore, &UMissionBriefingDlg::ShipStorePopup);
    AddButton(TEXT("Station Services"), EShipSystemIcon::Station, &UMissionBriefingDlg::ToggleStationServices, &UMissionBriefingDlg::StationServicesPopup);
    AddButton(TEXT("Tactical Reference"), EShipSystemIcon::Reference, &UMissionBriefingDlg::ToggleFlightReference, &UMissionBriefingDlg::ReferencePopup);
    AddButton(TEXT("Weapons"), EShipSystemIcon::Weapon, &UMissionBriefingDlg::ToggleFighterWeaponsPanel, &UMissionBriefingDlg::WeaponsPopup);
    AddButton(TEXT("Mission exit menu"), EShipSystemIcon::Exit, &UMissionBriefingDlg::ToggleMissionMenu, nullptr);
    const auto AddRadioWindow = [this](bool bCamera, const FText& Caption)
    {
        const auto IsOpen = [this, bCamera]()
        {
            return FighterHUDDetails && CanShowFighterHUD() && bFighterHUDVisible &&
                (bCamera ? FighterHUDDetails->IsCameraPanelOpen()
                         : FighterHUDDetails->IsRadioOpen() && !FighterHUDDetails->IsCameraPanelOpen()
                             && !FighterHUDDetails->IsTravelSpeedOpen());
        };
        auto Window = SNew(SFlightPanelWindow)
            .Title(Caption)
            .Visibility_Lambda([IsOpen]() { return IsOpen() ? EVisibility::Visible : EVisibility::Collapsed; })
            .OnClose(FSimpleDelegate::CreateWeakLambda(this, [this]()
            {
                FighterHUDDetails->CloseRadio();
                UpdateFighterRadioInput();
            }))
            [
                SNew(SBox).WidthOverride(260)
                [
                    SNew(STextBlock).Font(MissionUIStyle::GetInfoLabelFont(14))
                    .ColorAndOpacity(FLinearColor(.78f, .89f, .96f)).AutoWrapText(true)
                    .Margin(FMargin(8, 4, 8, 8))
                    .Text_Lambda([this, IsOpen]()
                    {
                        if (!IsOpen()) return FText::GetEmpty();
                        TArray<FString> Labels;
                        TArray<int32> Commands;
                        TArray<bool> Enabled;
                        FString Title;
                        FighterHUDDetails->BuildRadioRows(Labels, Commands, Enabled, Title);
                        FString Body;
                        for (int32 Index = 0; Index < Labels.Num(); ++Index)
                            Body += FString::Printf(TEXT("%d. %s%s\n"), Index + 1, *Labels[Index],
                                Enabled[Index] ? TEXT("") : TEXT(" (unavailable)"));
                        Body += TEXT("\n0  Back / Close");
                        return FText::FromString(Body);
                    })
                ]
            ];
        auto Position = MakeShared<TOptional<FVector2D>>();
        SConstraintCanvas::FSlot* Slot = nullptr;
        {
            auto NewSlot = FlightPanelCanvas->AddSlot();
            NewSlot.Expose(Slot).AutoSize(true).Alignment(FVector2D::ZeroVector).ZOrder(++FlightPanelZ)
                .Offset(TAttribute<FMargin>::CreateLambda([this, Position, WeakWindow = TWeakPtr<SFlightPanelWindow>(Window)]()
                {
                    const FVector2D View = FlightPanelCanvas->GetCachedGeometry().GetLocalSize();
                    const auto Panel = WeakWindow.Pin();
                    const FVector2D Extent = Panel ? Panel->GetDesiredSize() : FVector2D::ZeroVector;
                    const FVector2D Room = View - Extent;
                    const FVector2D Desired = Position->Get(FVector2D(
                        Room.X - FlightPanelStyle::RightPanelInset, FlightPanelStyle::RightPanelTop));
                    return FMargin(FMath::Clamp(Desired.X, 0.0, FMath::Max(0.0, Room.X)),
                        FMath::Clamp(Desired.Y, 0.0, FMath::Max(0.0, Room.Y)), 0, 0);
                }))[Window];
        }
        Window->Raise = [this, Slot]() { Slot->SetZOrder(++FlightPanelZ); };
        Window->Move = [this, Slot, Position](const FPointerEvent& Event)
        {
            const FGeometry& Geometry = FlightPanelCanvas->GetCachedGeometry();
            const FMargin Offset = Slot->GetOffset();
            *Position = FVector2D(Offset.Left, Offset.Top) + Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())
                - Geometry.AbsoluteToLocal(Event.GetLastScreenSpacePosition());
        };
    };
    AddRadioWindow(true, INVTEXT("Camera"));
    AddRadioWindow(false, INVTEXT("Radio"));
    FlightPanelToolbar = SNew(SOverlay)
        .Visibility_Lambda([this]()
        {
            return MissionPtr && bLiveMissionStarted && !bMissionCompleteHandedOff
                && MissionSystemLevel && MissionSystemLevel->IsLevelVisible()
                && !MissionSceneCover && !TravelTransition
                ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
        })
        + SOverlay::Slot()[FlightPanelCanvas.ToSharedRef()]
        + SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(10, 0)
        [
            SNew(SBox).Visibility_Lambda([this]()
            {
                const APlayerController* Player = GetOwningPlayer();
                const Ship* Pilot = Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr;
                const Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
                const bool bOrionWalkthroughStaging = Pilot && Pilot->GetDock() && Carrier &&
                    Cast<AOrionShipActor>(Carrier->GetNativePresentation()) &&
                    Pilot->GetFlightPhase() < EOPSMode::LOCKED;
                return !bOrionWalkthroughStaging && !(Player && Cast<AStarshatterWarsCharacter>(Player->GetPawn())) &&
                    !OrionReadyingPawn.IsValid() && !IsLandingPresentationActive() &&
                    (CanOpenFlightPanel() || CanOpenMarketplace()) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            [
                SNew(SButton).ButtonStyle(&OrionSystemsTileStyle()).IsFocusable(false)
                .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Systems")))
                .ContentPadding(FMargin(11.f))
                .OnClicked_Lambda([this]()
                {
                    if (auto* PC = GetOwningPlayer())
                        ToggleOrionInformation(*PC);
                    return FReply::Handled();
                })
                [
                    SNew(SBox).WidthOverride(24.f).HeightOverride(24.f)
                    [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Computer)]
                ]
            ]
        ];
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(FlightPanelToolbar.ToSharedRef(), 1100);
}

void UMissionBriefingDlg::AddFloatingPanel(TSharedPtr<SWidget>& Panel, TSharedRef<SWidget> Content,
    const TCHAR* Caption, int32 Index, FSimpleDelegate Close, bool bWide, double MaxViewportWidthFraction)
{
    const bool bTerminalFrame = bOpeningOrionTerminal;
    bWide |= bTerminalFrame;
    constexpr double Width = SSWFlightPanel::Width;
    constexpr double Height = SSWFlightPanel::Height;
    auto Window = SNew(SFlightPanelWindow).Title(FText::FromString(Caption)).OnClose(Close)[Content];
    if (bTerminalFrame)
        Panel = SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
            [SNew(SBox).WidthOverride(AOrionReadyRoomTerminal::DisplayWidth)
                .HeightOverride(AOrionReadyRoomTerminal::DisplayHeight)
                .Clipping(EWidgetClipping::ClipToBounds)
                [AOrionReadyRoomTerminal::FrameDisplay(Window)]];
    else if (bWide)
        Panel = SNew(SBox).Clipping(EWidgetClipping::ClipToBounds)[Window];
    else
        Panel = SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
            [SNew(SBox).WidthOverride(Width).HeightOverride(Height).Clipping(EWidgetClipping::ClipToBounds)[Window]];
    auto Position = MakeShared<FVector2D>(65 + 28 * Index, 90 + 24 * Index);
    SConstraintCanvas::FSlot* WindowSlot = nullptr;
    {
        auto NewSlot = FlightPanelCanvas->AddSlot();
        NewSlot.Expose(WindowSlot).Alignment(FVector2D::ZeroVector).ZOrder(++FlightPanelZ).Offset(
            TAttribute<FMargin>::CreateLambda([this, Position, bWide, bTerminalFrame, MaxViewportWidthFraction]()
            {
                const FVector2D View = FlightPanelCanvas->GetCachedGeometry().GetLocalSize();
                const double AvailableWidth = FMath::Min(View.X - 2. * SSWFlightPanel::HorizontalMargin, View.X * MaxViewportWidthFraction);
                const double Scale = FMath::Clamp(FMath::Min(AvailableWidth / Width, View.Y * SSWFlightPanel::HeightFraction / Height), 0.0, 1.0);
                const FVector2D Size = bWide
                    ? FVector2D(FMath::Clamp(View.X - 90.0, 0.0, 1760.0), FMath::Min(Height, View.Y * SSWFlightPanel::HeightFraction))
                    : FVector2D(Width, Height) * Scale;
                if (bTerminalFrame)
                {
                    const FVector2D NativeSize(AOrionReadyRoomTerminal::DisplayWidth, AOrionReadyRoomTerminal::DisplayHeight);
                    const double Fit = FMath::Clamp(FMath::Min(
                        FMath::Min(View.X - 90.0, View.X * MaxViewportWidthFraction) / NativeSize.X, View.Y * .85 / NativeSize.Y), 0.0, 1.0);
                    const FVector2D TerminalSize = NativeSize * Fit;
                    return FMargin((View.X - TerminalSize.X) * .5, (View.Y - TerminalSize.Y) * .5,
                        TerminalSize.X, TerminalSize.Y);
                }
                return FMargin(FMath::Clamp(Position->X, 0.0, View.X - Size.X),
                    FMath::Clamp(Position->Y, 0.0, View.Y - Size.Y), Size.X, Size.Y);
            }))[Panel.ToSharedRef()];
    }
    Window->Raise = [this, WindowSlot]() { WindowSlot->SetZOrder(++FlightPanelZ); };
    if (!bTerminalFrame) Window->Move = [this, WindowSlot, Position](const FPointerEvent& Event)
    {
        const FGeometry& Geometry = FlightPanelCanvas->GetCachedGeometry();
        const FVector2D Delta = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())
            - Geometry.AbsoluteToLocal(Event.GetLastScreenSpacePosition());
        const FMargin Bounds = WindowSlot->GetOffset();
        *Position = FVector2D(Bounds.Left, Bounds.Top) + Delta;
    };
    UpdateFlightPanelInput(Content);
}

void UMissionBriefingDlg::RemoveFloatingPanel(TSharedPtr<SWidget>& Panel)
{
    if (!Panel) return;
    if (FlightPanelCanvas) FlightPanelCanvas->RemoveSlot(Panel.ToSharedRef());
    Panel.Reset();
    UpdateFlightPanelInput();
}

void UMissionBriefingDlg::UpdateFlightPanelInput(TSharedPtr<SWidget> Focus)
{
    APlayerController* PC = GetOwningPlayer();
    if (!PC) return;
    const bool bHasPanels = OrionInformationPopup || CabinLibraryPopup || OrionSortiePopup || EngineeringPopup || WeaponsPopup || NavigationPopup || QuantumPopup ||
        IntelPopup || MissionPopup || ObjectivesPopup || FlightOpsPopup || ContactsPopup || ReferencePopup || LiveOptionsPopup || CargoManifestPopup || MarketplacePopup || ProductionPopup || StationServicesPopup || ShipStorePopup || AgentsPopup || PlayersPopup || AwardsPopup || WalletPopup || GuildsPopup || MiningDronesPopup || SkillsPopup || HangarPopup || InsurancePopup || LoadoutsPopup || FittingPopup || ContractsPopup;
    if (!bHasPanels && !bFlightPanelInput) return;

    if (!bFlightPanelInput) bFlightPanelPreviousCursor = PC->bShowMouseCursor;
    bFlightPanelInput = bHasPanels;
    if (!Focus && GetWorld() && GetWorld()->GetGameViewport())
        Focus = GetWorld()->GetGameViewport()->GetGameViewportWidget();

    FInputModeGameAndUI Mode;
    if (Focus) Mode.SetWidgetToFocus(Focus.ToSharedRef());
    Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    Mode.SetHideCursorDuringCapture(false);
    PC->SetInputMode(Mode);
    PC->bShowMouseCursor = bHasPanels || bFlightPanelPreviousCursor;
}

bool UMissionBriefingDlg::EnableMissionMenuInput()
{
    if (Sim* Simulation = Sim::GetSim()) {
        Simulation->OnMissionUnloading.RemoveAll(this);
        Simulation->OnMissionUnloading.AddUObject(this, &UMissionBriefingDlg::HandleSimulationUnloading);
    }
    APlayerController* PC = GetOwningPlayer();
    ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
    auto* Input = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    if (!Input || !manager) return false;
    MissionMenuContext = LoadObject<UInputMappingContext>(nullptr, TEXT("/Game/Input/IMC_Game.IMC_Game"));
    MissionMenuContext=StarshatterInputBindings::RuntimeContext(MissionMenuContext.Get(),this);
    if (!MissionMenuContext) return false;

    // BaseInput.ini binds F1-F5 to viewmode commands outside Enhanced Input.
    // Remove only those display-mode commands from this player's live bindings.
    // This is idempotent and also covers shifted variants of the same keys.
    if (UPlayerInput* PlayerInput = PC->PlayerInput)
    {
        const int32 Removed = PlayerInput->DebugExecBindings.RemoveAll([](const FKeyBind& Binding)
        {
            const bool bCameraKey = Binding.Key == EKeys::F1 || Binding.Key == EKeys::F2 ||
                Binding.Key == EKeys::F3 || Binding.Key == EKeys::F4 || Binding.Key == EKeys::F5;
            return bCameraKey && Binding.Command.TrimStart().StartsWith(TEXT("viewmode "), ESearchCase::IgnoreCase);
        });
        UE_LOG(LogTemp, Log, TEXT("[MissionCamera] Removed %d UE F1-F5 viewmode debug bindings."), Removed);
    }

    MissionMenuInput = NewObject<UEnhancedInputComponent>(PC);
    MissionMenuInput->RegisterComponent();
    MissionMenuInput->Priority = 1000;

    MissionStrafeAction=StarshatterInputBindings::FindAction(MissionMenuContext.Get(), TEXT("SSW_Strafe"));
    if (MissionStrafeAction && MissionStrafeAction->ValueType==EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionStrafeAction.Get(),ETriggerEvent::Triggered,this,&UMissionBriefingDlg::OnMissionStrafe);
        MissionMenuInput->BindAction(MissionStrafeAction.Get(),ETriggerEvent::Completed,this,&UMissionBriefingDlg::ReleaseMissionStrafe);
        MissionMenuInput->BindAction(MissionStrafeAction.Get(),ETriggerEvent::Canceled,this,&UMissionBriefingDlg::ReleaseMissionStrafe);
    }

    MissionForwardThrustAction=StarshatterInputBindings::FindAction(MissionMenuContext.Get(), TEXT("SSW_ForwardThrust"));
    if (MissionForwardThrustAction && MissionForwardThrustAction->ValueType==EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionForwardThrustAction.Get(),ETriggerEvent::Triggered,this,&UMissionBriefingDlg::OnMissionForwardThrust);
        MissionMenuInput->BindAction(MissionForwardThrustAction.Get(),ETriggerEvent::Completed,this,&UMissionBriefingDlg::ReleaseMissionForwardThrust);
        MissionMenuInput->BindAction(MissionForwardThrustAction.Get(),ETriggerEvent::Canceled,this,&UMissionBriefingDlg::ReleaseMissionForwardThrust);
    }

    MissionVerticalThrustAction=StarshatterInputBindings::FindAction(MissionMenuContext.Get(), TEXT("SSW_VerticalThrust"));
    if (MissionVerticalThrustAction && MissionVerticalThrustAction->ValueType==EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionVerticalThrustAction.Get(),ETriggerEvent::Triggered,this,&UMissionBriefingDlg::OnMissionVerticalThrust);
        MissionMenuInput->BindAction(MissionVerticalThrustAction.Get(),ETriggerEvent::Completed,this,&UMissionBriefingDlg::ReleaseMissionVerticalThrust);
        MissionMenuInput->BindAction(MissionVerticalThrustAction.Get(),ETriggerEvent::Canceled,this,&UMissionBriefingDlg::ReleaseMissionVerticalThrust);
    }

    MissionAugmenterAction=LoadObject<UInputAction>(nullptr,TEXT("/Game/Input/IA_Augmenter.IA_Augmenter"));
    if (MissionAugmenterAction && MissionAugmenterAction->ValueType==EInputActionValueType::Boolean)
    {
        MissionMenuInput->BindAction(MissionAugmenterAction.Get(),ETriggerEvent::Triggered,this,&UMissionBriefingDlg::OnMissionAugmenter);
        MissionMenuInput->BindAction(MissionAugmenterAction.Get(),ETriggerEvent::Completed,this,&UMissionBriefingDlg::ReleaseMissionAugmenter);
        MissionMenuInput->BindAction(MissionAugmenterAction.Get(),ETriggerEvent::Canceled,this,&UMissionBriefingDlg::ReleaseMissionAugmenter);
    }

    MissionShieldsUpAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ShieldsUp.IA_ShieldsUp"));
    if (MissionShieldsUpAction && MissionShieldsUpAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionShieldsUpAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionShieldsUp);
    else UE_LOG(LogTemp, Warning, TEXT("[ShieldInput] IA_ShieldsUp must be Boolean."));

    MissionShieldsDownAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ShieldsDown.IA_ShieldsDown"));
    if (MissionShieldsDownAction && MissionShieldsDownAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionShieldsDownAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionShieldsDown);
    else UE_LOG(LogTemp, Warning, TEXT("[ShieldInput] IA_ShieldsDown must be Boolean."));

    MissionShieldsFullAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ShieldsFull.IA_ShieldsFull"));
    if (MissionShieldsFullAction && MissionShieldsFullAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionShieldsFullAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionShieldsFull);
    else UE_LOG(LogTemp, Warning, TEXT("[ShieldInput] IA_ShieldsFull must be Boolean."));

    MissionShieldsZeroAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ShieldsZero.IA_ShieldsZero"));
    if (MissionShieldsZeroAction && MissionShieldsZeroAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionShieldsZeroAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionShieldsZero);
    else UE_LOG(LogTemp, Warning, TEXT("[ShieldInput] IA_ShieldsZero must be Boolean."));

    MissionPitchAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_Pitch.IA_Pitch"));
    if (MissionPitchAction && MissionPitchAction->ValueType == EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionPitchAction.Get(), ETriggerEvent::Triggered, this, &UMissionBriefingDlg::OnMissionPitch);
        MissionMenuInput->BindAction(MissionPitchAction.Get(), ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleaseMissionPitch);
        MissionMenuInput->BindAction(MissionPitchAction.Get(), ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleaseMissionPitch);
    }
    else UE_LOG(LogTemp, Warning, TEXT("[FlightInput] IA_Pitch must be Axis1D in /Game/Input."));

    MissionYawAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_Yaw.IA_Yaw"));
    if (MissionYawAction && MissionYawAction->ValueType == EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionYawAction.Get(), ETriggerEvent::Triggered, this, &UMissionBriefingDlg::OnMissionYaw);
        MissionMenuInput->BindAction(MissionYawAction.Get(), ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleaseMissionYaw);
        MissionMenuInput->BindAction(MissionYawAction.Get(), ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleaseMissionYaw);
    }
    else UE_LOG(LogTemp, Warning, TEXT("[FlightInput] IA_Yaw must be Axis1D in /Game/Input."));

    MissionRollAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_Roll.IA_Roll"));
    if (MissionRollAction && MissionRollAction->ValueType == EInputActionValueType::Axis1D)
    {
        MissionMenuInput->BindAction(MissionRollAction.Get(), ETriggerEvent::Triggered, this, &UMissionBriefingDlg::OnMissionRoll);
        MissionMenuInput->BindAction(MissionRollAction.Get(), ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleaseMissionRoll);
        MissionMenuInput->BindAction(MissionRollAction.Get(), ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleaseMissionRoll);
    }
    else UE_LOG(LogTemp, Warning, TEXT("[FlightInput] IA_Roll must be Axis1D in /Game/Input."));

    MissionThrottleAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_Throttle.IA_Throttle"));
    if (MissionThrottleAction && MissionThrottleAction->ValueType == EInputActionValueType::Axis1D)
        MissionMenuInput->BindAction(MissionThrottleAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionThrottleStep);
    else UE_LOG(LogTemp, Warning, TEXT("[ThrottleInput] Missing or wrong value type: IA_Throttle (Axis1D)."));

    MissionThrottleZeroAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ThrottleZero.IA_ThrottleZero"));
    if (MissionThrottleZeroAction && MissionThrottleZeroAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionThrottleZeroAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionThrottleZero);
    else UE_LOG(LogTemp, Warning, TEXT("[ThrottleInput] Missing or wrong value type: IA_ThrottleZero (Boolean)."));

    MissionThrottleFullAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_ThrottleFull.IA_ThrottleFull"));
    if (MissionThrottleFullAction && MissionThrottleFullAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(MissionThrottleFullAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::OnMissionThrottleFull);
    else UE_LOG(LogTemp, Warning, TEXT("[ThrottleInput] Missing or wrong value type: IA_ThrottleFull (Boolean)."));

    GearToggleAction = LoadObject<UInputAction>(nullptr,TEXT("/Game/Input/IA_GearToggle.IA_GearToggle"));
    if (GearToggleAction && GearToggleAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(GearToggleAction.Get(),ETriggerEvent::Started,this,&UMissionBriefingDlg::ToggleMissionGear);
    else UE_LOG(LogTemp,Warning,TEXT("[GearInput] Missing Boolean IA_GearToggle."));

    EngineeringAction = LoadObject<UInputAction>(nullptr,TEXT("/Game/Input/IA_EngineeringPanel.IA_EngineeringPanel"));
    if (EngineeringAction && EngineeringAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(EngineeringAction.Get(),ETriggerEvent::Started,this,&UMissionBriefingDlg::ToggleEngineering);
    else UE_LOG(LogTemp,Warning,TEXT("[Engineering] IA_EngineeringPanel must be Boolean and mapped in IMC_FighterHUD."));

    RadioChoiceContext = NewObject<UInputMappingContext>(this,NAME_None,RF_Transient);
    RadioChoiceActions.Reset();
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice0"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Zero);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio0);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice1"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::One);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio1);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice2"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Two);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio2);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice3"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Three);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio3);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice4"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Four);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio4);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice5"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Five);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio5);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        Choice->bConsumeInput=true;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice6"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Six);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio6);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        Choice->bConsumeInput=true;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice7"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Seven);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio7);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        Choice->bConsumeInput=true;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice8"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Eight);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio8);
    }
    {
        UInputAction* Choice=NewObject<UInputAction>(this,NAME_None,RF_Transient);
        Choice->ValueType=EInputActionValueType::Boolean;
        Choice->bConsumeInput=true;
        RadioChoiceActions.Add(Choice);
        Choice->Rename(TEXT("SSW_RadioChoice9"),RadioChoiceContext.Get());
        RadioChoiceContext->MapKey(Choice,EKeys::Nine);
        MissionMenuInput->BindAction(Choice,ETriggerEvent::Started,this,&UMissionBriefingDlg::SelectFighterRadio9);
    }


    // Transient context remains for the wheel and existing HUD shortcuts only.
    MissionTargetContext = NewObject<UInputMappingContext>(this, NAME_None, RF_Transient);
    // No player pause or travel-acceleration bindings in the persistent universe.
    // Use the editor-authored actions and IMC mappings, including chord triggers.
    PreviousMissionTargetAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_PreviousTarget.IA_PreviousTarget"));
    NextMissionTargetAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_NextTarget.IA_NextTarget"));
    bPreviousTargetHeld = false;
    if (PreviousMissionTargetAction && PreviousMissionTargetAction->ValueType == EInputActionValueType::Boolean)
    {
        MissionMenuInput->BindAction(PreviousMissionTargetAction.Get(), ETriggerEvent::Triggered, this, &UMissionBriefingDlg::PreviousMissionTarget);
        MissionMenuInput->BindAction(PreviousMissionTargetAction.Get(), ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleasePreviousMissionTarget);
        MissionMenuInput->BindAction(PreviousMissionTargetAction.Get(), ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleasePreviousMissionTarget);
    }
    else UE_LOG(LogTemp, Warning, TEXT("[MissionInput] Missing Boolean IA_PreviousTarget."));
    if (NextMissionTargetAction && NextMissionTargetAction->ValueType == EInputActionValueType::Boolean)
    {
        const auto HasNextTargetMapping = [this](const UInputMappingContext* Context)
        {
            return Context && Context->GetMappings().ContainsByPredicate([this](const FEnhancedActionKeyMapping& Mapping)
            {
                return Mapping.Action.Get() == NextMissionTargetAction.Get();
            });
        };
        if (!HasNextTargetMapping(FighterInputContext.Get()) && !HasNextTargetMapping(MissionMenuContext.Get()))
            MissionTargetContext->MapKey(NextMissionTargetAction.Get(), EKeys::T);

        MissionMenuInput->BindAction(NextMissionTargetAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::NextMissionTarget);
    }
    else UE_LOG(LogTemp, Warning, TEXT("[MissionInput] Missing Boolean IA_NextTarget."));
    // Use the transient wheel context so asset paths, Hold triggers,
    // or boolean action settings cannot suppress the one-frame wheel pulse.
    MissionTargetZoomAction = NewObject<UInputAction>(this, TEXT("SSW_TargetZoom"), RF_Transient);
    MissionTargetZoomAction->ValueType = EInputActionValueType::Axis1D;
    MissionTargetZoomAction->bConsumeInput = true;
    MissionTargetContext->MapKey(MissionTargetZoomAction.Get(), EKeys::MouseWheelAxis);
    MissionMenuInput->BindAction(MissionTargetZoomAction.Get(), ETriggerEvent::Triggered,
        this, &UMissionBriefingDlg::OnTargetZoom);
    FighterHUDToggleAction = NewObject<UInputAction>(this, TEXT("SSW_HUDVisibility"), RF_Transient);
    FighterHUDToggleAction->ValueType = EInputActionValueType::Boolean;
    MissionTargetContext->MapKey(FighterHUDToggleAction.Get(), EKeys::H);
    MissionMenuInput->BindAction(FighterHUDToggleAction.Get(), ETriggerEvent::Started,
        this, &UMissionBriefingDlg::ToggleFighterHUD);
    auto* MouseSteeringToggle = NewObject<UInputAction>(MissionTargetContext.Get(), TEXT("SSW_MouseSteering"), RF_Transient);
    MouseSteeringToggle->ActionDescription = NSLOCTEXT("SSW.InputActions", "MouseSteering", "Toggle Mouse Steering");
    MissionTargetContext->MapKey(MouseSteeringToggle, FKey(TEXT("#")));
    MissionMenuInput->BindAction(MouseSteeringToggle, ETriggerEvent::Started,
        this, &UMissionBriefingDlg::ToggleMouseSteering);
    if (MissionPitchAction && MissionPitchAction->ValueType == EInputActionValueType::Axis1D)
        MissionTargetContext->MapKey(MissionPitchAction.Get(), EKeys::MouseY);
    if (MissionYawAction && MissionYawAction->ValueType == EInputActionValueType::Axis1D)
        MissionTargetContext->MapKey(MissionYawAction.Get(), EKeys::MouseX);
    bFighterHUDVisible = true;
    if (!FighterHUDPanels.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
    {
        TWeakObjectPtr<UMissionBriefingDlg> HUDOwner(this);
        FighterHUDPanels = SNew(SFighterHUDPanels).ShowPanels_Lambda([HUDOwner]()
        {
            Ship* Pilot=Sim::GetSim()?Sim::GetSim()->GetPlayerShip():nullptr;
            const bool Staged=Pilot && Pilot->GetDock() && Pilot->GetDock()->IsLaunchDeck() && Pilot->GetFlightPhase()<EOPSMode::ACTIVE;
            return HUDOwner.IsValid() && HUDOwner->CanShowFighterHUD() && !Staged &&
                HUDOwner->bFighterHUDVisible && !(HUDOwner->MissionCameraRig.IsValid() && HUDOwner->MissionCameraRig->bThirdPersonView) && !(HUDOwner->FighterHUDDetails.IsValid() && HUDOwner->FighterHUDDetails->IsCockpitDisplayActive()) && !HUDOwner->MissionSceneCover.IsValid() &&
                !HUDOwner->LiveOptionsPopup && !HUDOwner->CargoManifestPopup && !HUDOwner->MarketplacePopup && !HUDOwner->ProductionPopup && !HUDOwner->StationServicesPopup && !HUDOwner->ShipStorePopup && !HUDOwner->AgentsPopup && !HUDOwner->PlayersPopup && !HUDOwner->AwardsPopup && !HUDOwner->WalletPopup && !HUDOwner->GuildsPopup && !HUDOwner->MiningDronesPopup && !HUDOwner->SkillsPopup && !HUDOwner->HangarPopup && !HUDOwner->InsurancePopup && !HUDOwner->LoadoutsPopup && !HUDOwner->FittingPopup && !HUDOwner->ContractsPopup && !HUDOwner->ReferencePopup &&
                !(HUDOwner->MissionQuitMenu && HUDOwner->MissionQuitMenu->IsMenuShown());
        });
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(FighterHUDPanels.ToSharedRef(), 800);
    }
    FighterInputContext = LoadObject<UInputMappingContext>(nullptr, TEXT("/Game/Input/IMC_FighterHUD.IMC_FighterHUD"));
    // Compatibility with the existing asset's current name.
    if (!FighterInputContext)
        FighterInputContext = LoadObject<UInputMappingContext>(nullptr, TEXT("/Game/Input/IMC_Fighter.IMC_Fighter"));
    FighterInputContext=StarshatterInputBindings::RuntimeContext(FighterInputContext.Get(),this);
    if (GearToggleAction && GearToggleAction->ValueType == EInputActionValueType::Boolean)
    {
        const auto HasGearMapping = [this](const UInputMappingContext* Context)
        {
            return Context && Context->GetMappings().ContainsByPredicate([this](const FEnhancedActionKeyMapping& Mapping)
            {
                return Mapping.Action.Get() == GearToggleAction.Get();
            });
        };
        if (!HasGearMapping(FighterInputContext.Get()) && !HasGearMapping(MissionMenuContext.Get()))
            MissionTargetContext->MapKey(GearToggleAction.Get(), EKeys::G);
    }
    bAddedFighterInputContext = FighterInputContext && !Input->HasMappingContext(FighterInputContext.Get());
    if (bAddedFighterInputContext) Input->AddMappingContext(FighterInputContext.Get(), 1000);
    if (!FighterInputContext)
        UE_LOG(LogTemp, Warning, TEXT("[FighterHUD] Missing IMC_Fighter (or IMC_FighterHUD) in /Game/Input."));
    FlightOpsPanelAction=LoadObject<UInputAction>(nullptr,TEXT("/Game/Input/IA_FlightOpsPanel.IA_FlightOpsPanel"));
    if(FlightOpsPanelAction && FlightOpsPanelAction->ValueType==EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(FlightOpsPanelAction.Get(),ETriggerEvent::Started,this,&UMissionBriefingDlg::ToggleFlightOpsPopup);
    ObjectivesPanelAction=LoadObject<UInputAction>(nullptr,TEXT("/Game/Input/IA_ObjectivesPanel.IA_ObjectivesPanel"));
    if(ObjectivesPanelAction && ObjectivesPanelAction->ValueType==EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(ObjectivesPanelAction.Get(),ETriggerEvent::Started,this,&UMissionBriefingDlg::ToggleObjectivesPopup);
    else UE_LOG(LogTemp,Warning,TEXT("[MissionHUD] Create Boolean IA_ObjectivesPanel and map it in IMC_FighterHUD."));
    NavMapAction = nullptr;
    // Search both authored mission contexts before installing a fallback.
    const UInputMappingContext* NavigationContexts[] = {FighterInputContext.Get(), MissionMenuContext.Get()};
    for (const UInputMappingContext* NavContext : NavigationContexts)
    {
        if (!NavContext) continue;
        for (const auto& NavMapping : NavContext->GetMappings())
        {
            const UInputAction* MappedNavigationAction = NavMapping.Action.Get();
            if (!MappedNavigationAction) continue;
            const FString NavigationActionName = MappedNavigationAction->GetName();
            if (NavigationActionName == TEXT("IA_NavMap") || NavigationActionName == TEXT("IA_NavigationPanel"))
            {
                NavMapAction = const_cast<UInputAction*>(MappedNavigationAction);
                break;
            }
        }
        if (NavMapAction) break;
    }
    if (!NavMapAction)
    {
        NavMapAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_NavMap.IA_NavMap"));
        if (!NavMapAction)
            NavMapAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_NavigationPanel.IA_NavigationPanel"));
        if (!NavMapAction)
        {
            NavMapAction = NewObject<UInputAction>(this, NAME_None, RF_Transient);
            NavMapAction->ValueType = EInputActionValueType::Boolean;
        }
        MissionTargetContext->MapKey(NavMapAction.Get(), EKeys::N);
        UE_LOG(LogTemp, Display, TEXT("[NavigationInput] No authored navigation mapping; using N for %s"), *GetNameSafe(NavMapAction.Get()));
    }
    MissionMenuInput->BindAction(NavMapAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleNavigationPopup);
    UE_LOG(LogTemp, Display, TEXT("[NavigationInput] Bound %s"), *GetNameSafe(NavMapAction.Get()));
    WeaponsPanelAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_WeaponsPanel.IA_WeaponsPanel"));
    if (WeaponsPanelAction && WeaponsPanelAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(WeaponsPanelAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleFighterWeaponsPanel);
    else UE_LOG(LogTemp, Warning, TEXT("[FighterHUD] Missing Boolean IA_WeaponsPanel in /Game/Input."));
    HUDWarningsAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_HUDWarnings.IA_HUDWarnings"));
    if (HUDWarningsAction && HUDWarningsAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(HUDWarningsAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleFighterCautionPanel);
    else UE_LOG(LogTemp, Warning, TEXT("[FighterHUD] Missing Boolean IA_HUDWarnings in /Game/Input."));
    HUDInformationAction=nullptr; // Mission/radio messages control their own visibility.
    FighterMFDLeftAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_MFDLeftCycle.IA_MFDLeftCycle"));
    FighterMFDRightAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_MFDRightCycle.IA_MFDRightCycle"));
    if (FighterMFDLeftAction && FighterMFDLeftAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(FighterMFDLeftAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::CycleFighterMFDLeft);
    else UE_LOG(LogTemp, Warning, TEXT("[FighterHUD] IA_MFDLeftCycle is missing or is not Boolean."));
    if (FighterMFDRightAction && FighterMFDRightAction->ValueType == EInputActionValueType::Boolean)
        MissionMenuInput->BindAction(FighterMFDRightAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::CycleFighterMFDRight);
    else UE_LOG(LogTemp, Warning, TEXT("[FighterHUD] IA_MFDRightCycle is missing or is not Boolean."));
    MissionWeaponActions.Reset();
    auto BindWeaponAction = [this](const TCHAR* ActionName, ETriggerEvent Event, void (UMissionBriefingDlg::*Handler)()) {
        // Bind the asset used by the mapping context, including actions in subfolders.
        UInputAction* Action = nullptr;
        const UInputMappingContext* Contexts[] = { FighterInputContext.Get(), MissionMenuContext.Get() };
        for (const UInputMappingContext* Context : Contexts) {
            if (!Context) continue;
            for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings()) {
                if (Mapping.Action && Mapping.Action->GetName().Equals(ActionName, ESearchCase::IgnoreCase)) {
                    Action = const_cast<UInputAction*>(Mapping.Action.Get());
                    break;
                }
            }
            if (Action) break;
        }
        if (!Action) {
            const FString Path = FString::Printf(TEXT("/Game/Input/%s.%s"), ActionName, ActionName);
            Action = LoadObject<UInputAction>(nullptr, *Path);
        }
        if (Action && Action->ValueType == EInputActionValueType::Boolean) {
            MissionWeaponActions.Add(Action);
            MissionMenuInput->BindAction(Action, Event, this, Handler);
        } else UE_LOG(LogTemp, Warning, TEXT("[WeaponsInput] Missing Boolean action %s"), ActionName);
    };
    // Resolve the actual mapped action, including assets moved to subfolders.
    // Give its existing mappings priority over overlapping flight/FLCS actions.
    // No physical key is hard-coded: changing M to B in the IMC is respected.
    if (AutoNavInputContext) Input->RemoveMappingContext(AutoNavInputContext.Get());
    AutoNavInputContext = NewObject<UInputMappingContext>(this);
    TSet<const UInputAction*> BoundAutoActions;
    const UInputMappingContext* AutoContexts[] = { FighterInputContext.Get(), MissionMenuContext.Get() };
    for (const UInputMappingContext* Context : AutoContexts) {
        if (!Context) continue;
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings()) {
            if (!Mapping.Action || !Mapping.Action->GetName().Equals(TEXT("IA_AutoNav"), ESearchCase::IgnoreCase)) continue;
            UInputAction* AutoAction = const_cast<UInputAction*>(Mapping.Action.Get());
            if (AutoAction->ValueType != EInputActionValueType::Boolean) {
                UE_LOG(LogTemp, Error, TEXT("[AutoNavInput] %s must be Boolean"), *AutoAction->GetPathName());
                continue;
            }
            AutoNavInputContext->MapKey(AutoAction, Mapping.Key) = Mapping;
            if (!BoundAutoActions.Contains(AutoAction)) {
                BoundAutoActions.Add(AutoAction);
                MissionWeaponActions.Add(AutoAction);
                MissionMenuInput->BindAction(AutoAction, ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleMissionAutoNav);
            }
            UE_LOG(LogTemp, Display, TEXT("[AutoNavInput] %s -> %s"), *Mapping.Key.ToString(), *AutoAction->GetPathName());
        }
    }
    // Use the mapped radio action and keep the player's resolved key and triggers.
    for (const UInputMappingContext* Context : AutoContexts) {
        if (!Context) continue;
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings()) {
            if (!Mapping.Action || !Mapping.Action->GetName().Equals(TEXT("IA_RadioMenu"), ESearchCase::IgnoreCase) ||
                Mapping.Action->ValueType != EInputActionValueType::Boolean) continue;
            UInputAction* MappedRadioAction = const_cast<UInputAction*>(Mapping.Action.Get());
            if (RadioMenuAction && RadioMenuAction.Get() != MappedRadioAction) continue;
            if (!RadioMenuAction) {
                RadioMenuAction = MappedRadioAction;
                MissionMenuInput->BindAction(MappedRadioAction, ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleFighterRadio);
            }
            AutoNavInputContext->MapKey(MappedRadioAction, Mapping.Key) = Mapping;
        }
    }
    // Raise the configured boost mapping above camera defaults.
    for (const UInputMappingContext* Context : AutoContexts) {
        if (!Context) continue;
        for (const FEnhancedActionKeyMapping& Mapping : Context->GetMappings()) {
            if (!Mapping.Action || !Mapping.Action->GetName().Equals(TEXT("IA_Augmenter"), ESearchCase::IgnoreCase)) continue;
            UInputAction* BoostAction = const_cast<UInputAction*>(Mapping.Action.Get());
            if (BoostAction->ValueType != EInputActionValueType::Boolean) continue;
            AutoNavInputContext->MapKey(BoostAction, Mapping.Key) = Mapping;
            if (BoostAction != MissionAugmenterAction.Get() && !MissionWeaponActions.Contains(BoostAction)) {
                MissionWeaponActions.Add(BoostAction);
                MissionMenuInput->BindAction(BoostAction, ETriggerEvent::Triggered, this, &UMissionBriefingDlg::OnMissionAugmenter);
                MissionMenuInput->BindAction(BoostAction, ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleaseMissionAugmenter);
                MissionMenuInput->BindAction(BoostAction, ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleaseMissionAugmenter);
            }
            UE_LOG(LogTemp, Display, TEXT("[AugmenterInput] %s -> %s"), *Mapping.Key.ToString(), *BoostAction->GetPathName());
        }
    }
    if (AutoNavInputContext->GetMappings().Num())
    {
        // Register the authored signature first to retain existing saved rebinds.
        StarshatterInputBindings::RegisterContext(AutoNavInputContext.Get());
        for(int32 Index=0;Index<AutoNavInputContext->GetMappings().Num();++Index)
        {
            StarshatterInputBindings::ConfigureAugmenterHold(AutoNavInputContext->GetMapping(Index),AutoNavInputContext.Get());
        }
        Input->AddMappingContext(AutoNavInputContext.Get(),1105);
    }
    else UE_LOG(LogTemp, Error, TEXT("[AutoNavInput] No IA_AutoNav mapping found in the active fighter/menu contexts."));
    BindWeaponAction(TEXT("IA_FirePrimary"), ETriggerEvent::Triggered, &UMissionBriefingDlg::FireMissionPrimary);
    BindWeaponAction(TEXT("IA_FireSecondary"), ETriggerEvent::Started, &UMissionBriefingDlg::FireMissionSecondary);
    BindWeaponAction(TEXT("IA_Decoy"), ETriggerEvent::Started, &UMissionBriefingDlg::FireMissionDecoy);
    BindWeaponAction(TEXT("IA_LaunchProbe"), ETriggerEvent::Started, &UMissionBriefingDlg::LaunchMissionProbe);
    BindWeaponAction(TEXT("IA_PrimaryWeaponCycle"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionPrimary);
    BindWeaponAction(TEXT("IA_SecondaryWeaponCycle"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionSecondary);
    BindWeaponAction(TEXT("IA_WeaponPattern"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionPattern);
    BindWeaponAction(TEXT("IA_WeaponSweep"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionSweep);
    BindWeaponAction(TEXT("IA_DropWeaponTarget"), ETriggerEvent::Started, &UMissionBriefingDlg::DropMissionWeaponTarget);
    // Bind the authored asset from the active HUD context, including subfolders.
    UInputAction* ContactsAction = nullptr;
    if (FighterInputContext) for (const auto& Mapping : FighterInputContext->GetMappings())
        if (Mapping.Action && Mapping.Action->GetName() == TEXT("IA_ContactsPanel"))
            { ContactsAction = const_cast<UInputAction*>(Mapping.Action.Get()); break; }
    if (!ContactsAction) ContactsAction = LoadObject<UInputAction>(nullptr,
        TEXT("/Game/Input/Targeting/IA_ContactsPanel.IA_ContactsPanel"));
    if (!ContactsAction) ContactsAction = LoadObject<UInputAction>(nullptr,
        TEXT("/Game/Input/IA_ContactsPanel.IA_ContactsPanel"));
    if (ContactsAction) {
        MissionWeaponActions.Add(ContactsAction);
        MissionMenuInput->BindAction(ContactsAction, ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleContactsPanel);
    } else UE_LOG(LogTemp, Error, TEXT("[Contacts] IA_ContactsPanel not found"));
    BindWeaponAction(TEXT("IA_SensorMode"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionSensor);
    BindWeaponAction(TEXT("IA_SensorGroundMode"), ETriggerEvent::Started, &UMissionBriefingDlg::MissionSensorGround);
    bSensorRangeUpHeld = bSensorRangeDownHeld = false;
    // Started can precede chord satisfaction. Act only once the full chord triggers.
    BindWeaponAction(TEXT("IA_SensorRangeUp"), ETriggerEvent::Triggered, &UMissionBriefingDlg::MissionSensorRangeUp);
    BindWeaponAction(TEXT("IA_SensorRangeUp"), ETriggerEvent::Completed, &UMissionBriefingDlg::ReleaseSensorRangeUp);
    BindWeaponAction(TEXT("IA_SensorRangeUp"), ETriggerEvent::Canceled, &UMissionBriefingDlg::ReleaseSensorRangeUp);
    BindWeaponAction(TEXT("IA_SensorRangeDown"), ETriggerEvent::Triggered, &UMissionBriefingDlg::MissionSensorRangeDown);
    BindWeaponAction(TEXT("IA_SensorRangeDown"), ETriggerEvent::Completed, &UMissionBriefingDlg::ReleaseSensorRangeDown);
    BindWeaponAction(TEXT("IA_SensorRangeDown"), ETriggerEvent::Canceled, &UMissionBriefingDlg::ReleaseSensorRangeDown);
    BindWeaponAction(TEXT("IA_EMCONUp"), ETriggerEvent::Started, &UMissionBriefingDlg::MissionEMCONUp);
    BindWeaponAction(TEXT("IA_EMCONDown"), ETriggerEvent::Started, &UMissionBriefingDlg::MissionEMCONDown);
    BindWeaponAction(TEXT("IA_TargetNearest"), ETriggerEvent::Started, &UMissionBriefingDlg::LockMissionClosest);
    BindWeaponAction(TEXT("IA_TargetHostile"), ETriggerEvent::Started, &UMissionBriefingDlg::LockMissionHostile);
    BindWeaponAction(TEXT("IA_TargetNearestThreat"), ETriggerEvent::Started, &UMissionBriefingDlg::LockMissionThreat);
    BindWeaponAction(TEXT("IA_TargetSubsystemNext"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionSubsystem);
    BindWeaponAction(TEXT("IA_TargetSubsystemPrevious"), ETriggerEvent::Started, &UMissionBriefingDlg::CycleMissionSubsystemPrevious);
    BindWeaponAction(TEXT("IA_TargetHostileThreat"), ETriggerEvent::Started, &UMissionBriefingDlg::LockMissionHostileThreat);
    UInputAction* AutoTrackAction = StarshatterInputBindings::MapTargetTracking(MissionTargetContext.Get());
    MissionMenuInput->BindAction(AutoTrackAction, ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleMissionAutoTrack);
    FighterWeaponCycleAction = NewObject<UInputAction>(this, TEXT("SSW_WeaponCycle"), RF_Transient);
    FighterWeaponCycleAction->ValueType = EInputActionValueType::Boolean;
    MissionTargetContext->MapKey(FighterWeaponCycleAction.Get(), EKeys::BackSpace);
    MissionMenuInput->BindAction(FighterWeaponCycleAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::CycleFighterWeapon);
    if (!FighterHUDDetails.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
    {
        TWeakObjectPtr<UMissionBriefingDlg> Owner(this);
        FighterHUDDetails = SNew(SFighterHUDDetails)
            .ThirdPerson_Lambda([Owner]() { return Owner.IsValid() && Owner->MissionCameraRig.IsValid() && Owner->MissionCameraRig->bThirdPersonView; })
            .CameraMode_Lambda([Owner]() -> FString {
                return Owner.IsValid() && Owner->MissionCameraRig ? Owner->MissionCameraRig->ModeLabel() : TEXT("");
            })
            .ExternalOverlay_Lambda([Owner]() {
                using Overlay = SFighterHUDDetails::EExternalOverlay;
                if (!Owner.IsValid() || !Owner->MissionCameraRig) return Overlay::None;
                const auto& Camera = *Owner->MissionCameraRig;
                switch (Camera.Mode)
                {
                case FMissionCameraRig::Chase: return Overlay::Leader;
                case FMissionCameraRig::Drop: return Overlay::Tactical;
                case FMissionCameraRig::Orbit: return Camera.ViewObject.IsValid() ? Overlay::None : Overlay::Tactical;
                case FMissionCameraRig::Overview: return Overlay::Grid;
                default: return Overlay::None;
                }
            })
            .ShowHUD_Lambda([Owner]() { return Owner.IsValid() && Owner->bFighterHUDVisible && Owner->CanShowFighterHUD(); })
            .SelectedTarget_Lambda([Owner]() { return Owner.IsValid() ? Owner->SelectedMissionTarget : TWeakObjectPtr<AActor>(); })
            .SelectedName_Lambda([Owner]() { return Owner.IsValid() ? Owner->SelectedMissionTargetName : FText::GetEmpty(); })
            .OnCockpitShortcut_Lambda([Owner](FName Action)
            {
                if (!Owner.IsValid()) return;
                if (Action==TEXT("Contacts")) Owner->ToggleContactsPanel();
                else if (Action==TEXT("Engineering")) Owner->ToggleEngineering();
                else if (Action==TEXT("Weapons")) Owner->ToggleFighterWeaponsPanel();
                else if (Action==TEXT("Navigation")) Owner->ToggleNavigationPopup();
                else if (Action==TEXT("Radio")) Owner->ToggleFighterRadio();
                else if (Action==TEXT("Camera")) Owner->ToggleFlightCameraPanel();
                else if (Action==TEXT("Cargo")) Owner->ToggleCargoManifest();
                else if (Action==TEXT("Player")) Owner->TogglePlayers();
                else if (Action==TEXT("Options")) Owner->ToggleLiveOptions();
                else if (Action==TEXT("Exit")) Owner->ToggleMissionMenu();
            })
            .OnOverviewWheel_Lambda([Owner](float Wheel)
            {
                if (!Owner.IsValid() || !Owner->MissionCameraRig ||
                    Owner->MissionCameraRig->Mode != FMissionCameraRig::Overview || !Owner->CanUseFighterHUD()) return false;
                Owner->OnTargetZoom(FInputActionValue(Wheel));
                return true;
            });
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(FighterHUDDetails.ToSharedRef(), 810);
    }
    InstallFlightPanelToolbar();
    QuantumMenuAction = LoadObject<UInputAction>(nullptr, TEXT("/Game/Input/IA_QuantumMenu.IA_QuantumMenu"));
    bool bQuantumMapped = false;
    for (const UInputMappingContext* Context : {FighterInputContext.Get(), MissionMenuContext.Get()})
    {
        if (!Context) continue;
        for (const auto& Mapping : Context->GetMappings())
            if (Mapping.Action && Mapping.Action->GetName() == TEXT("IA_QuantumMenu"))
            {
                QuantumMenuAction = const_cast<UInputAction*>(Mapping.Action.Get());
                bQuantumMapped = true;
            }
    }
    if (!QuantumMenuAction) { QuantumMenuAction = NewObject<UInputAction>(this); QuantumMenuAction->ValueType = EInputActionValueType::Boolean; }
    if (QuantumMenuAction->ValueType == EInputActionValueType::Boolean)
    {
        if (!bQuantumMapped) MissionTargetContext->MapKey(QuantumMenuAction.Get(), EKeys::Q);
        MissionMenuInput->BindAction(QuantumMenuAction.Get(), ETriggerEvent::Started, this, &UMissionBriefingDlg::ToggleQuantumTravel);
    }
    StarshatterInputBindings::RegisterContext(MissionTargetContext.Get());
    // Mission exit is a fixed Escape shortcut, outside the remappable bindings.
    auto* MissionExit = NewObject<UInputAction>(MissionTargetContext.Get(), TEXT("MissionExit"), RF_Transient);
    MissionExit->ValueType = EInputActionValueType::Boolean;
    MissionTargetContext->MapKey(MissionExit, EKeys::Escape);
    MissionMenuInput->BindAction(MissionExit, ETriggerEvent::Started, this, &UMissionBriefingDlg::HandleMissionEscape);
    Input->AddMappingContext(MissionTargetContext.Get(), 1001);
    UE_LOG(LogTemp, Log, TEXT("[MissionZoom] MouseWheelAxis bound in mission context (priority 1001)."));

    bAddedMissionMenuContext = !Input->HasMappingContext(MissionMenuContext.Get());
    if (bAddedMissionMenuContext) Input->AddMappingContext(MissionMenuContext.Get(), 1000);
    BindMissionCameraInput();
    PC->PushInputComponent(MissionMenuInput.Get());
    // Existing briefing Blueprint defaults may still have None or the native
    // class saved. Resolve the designed menu rather than displaying plain Slate.
    if (!QuitMissionMenuClass || QuitMissionMenuClass == UQuitMissionMenu::StaticClass())
    {
        QuitMissionMenuClass = LoadClass<UQuitMissionMenu>(nullptr,
            TEXT("/Game/Screens/Mission/WBP_QuitMissionMenu.WBP_QuitMissionMenu_C"));
        if (!QuitMissionMenuClass)
        {
            UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] WBP_QuitMissionMenu could not load. Compile/save it and verify its parent is QuitMissionMenu."));
        }
    }
    UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Quit menu widget class: %s"), *GetNameSafe(QuitMissionMenuClass.Get()));
    MissionQuitMenu = new QuitView(nullptr);
    TWeakObjectPtr<UMissionBriefingDlg> WeakThis(this);
    MissionQuitMenu->Configure(PC, [WeakThis](uintptr_t Choice)
    {
        if (WeakThis.IsValid()) WeakThis->HandleMissionMenuAction(Choice);
    }, QuitMissionMenuClass);
    StartLiveSessionUpdates();
    return true;
}
void UMissionBriefingDlg::DisableMissionMenuInput()
{
    if (FlightPanelToolbar && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(FlightPanelToolbar.ToSharedRef());
    FlightPanelToolbar.Reset();
    if (IsValid(MissionPreviewCamera))
        MissionPreviewCamera->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
    // Stop the timer before resetting the rig; otherwise it recreates a chase
    // camera over the parked ship while the debrief is being presented.
    if (GetWorld()) GetWorld()->GetTimerManager().ClearTimer(MissionTargetCameraTimer);
    if (MissionTargetOverlay.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(MissionTargetOverlay.ToSharedRef());
    MissionTargetOverlay.Reset();
    CloseQuantumTravel();
    QuantumMenuAction = nullptr;
    CloseNavigationPopup();
    CloseOrionSortieBoard();
    NavMapAction=nullptr;
    CloseFlightOpsPopup();
    CloseIntelPopup();
    CloseMissionPopup();
    CloseObjectivesPopup();
    ObjectivesPanelAction=nullptr;
    CloseFlightReference();
    CloseCargoManifest();
    CloseMarketplace();
    CloseProduction();
    CloseStationServices();
    CloseMiningDrones();
    CloseShipStore();
    CloseAgents();
    ClosePlayers();
    CloseInsurance();
    CloseHangar();
    CloseSkills();
    CloseContracts();
    CloseLiveOptions();
    CloseContactsPopup();
    CloseWeaponsPopup();
    CloseEngineering();
    FlightPanelCanvas.Reset();
    EngineeringAction = nullptr;
    if (MissionCameraRig) MissionCameraRig->Reset(GetOwningPlayer());
    ClearMissionRotationInput();
    if (FighterHUDDetails.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(FighterHUDDetails.ToSharedRef());
    FighterHUDDetails.Reset();
    WeaponsPanelAction = nullptr;
    HUDWarningsAction = nullptr;
    HUDInformationAction = nullptr;
    FighterMFDLeftAction = nullptr;
    FighterMFDRightAction = nullptr;
    FighterWeaponCycleAction = nullptr;
    if (FighterHUDPanels.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(FighterHUDPanels.ToSharedRef());
    FighterHUDPanels.Reset();
    FighterHUDToggleAction = nullptr;
    bFighterHUDVisible = true;
    if (MissionQuitMenu) { delete MissionQuitMenu; MissionQuitMenu = nullptr; }
    if (APlayerController* PC = GetOwningPlayer())
    {
        if (MissionMenuInput) PC->PopInputComponent(MissionMenuInput.Get());
        if (ULocalPlayer* LP = PC->GetLocalPlayer())
            if (auto* Input = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
            {
                if (AutoNavInputContext) Input->RemoveMappingContext(AutoNavInputContext.Get());
                if (MissionCameraContext) Input->RemoveMappingContext(MissionCameraContext.Get());
                if (RadioChoiceContext) Input->RemoveMappingContext(RadioChoiceContext.Get());
                if (MissionTargetContext) Input->RemoveMappingContext(MissionTargetContext.Get());
                if (bAddedFighterInputContext && FighterInputContext)
                    Input->RemoveMappingContext(FighterInputContext.Get());
                if (bAddedMissionMenuContext && MissionMenuContext)
                    Input->RemoveMappingContext(MissionMenuContext.Get());
            }
    }
    if (MissionMenuInput) MissionMenuInput->DestroyComponent();
    MissionWeaponActions.Reset();
    AutoNavInputContext = nullptr;
    bPreviousTargetHeld = false;
    RadioChoiceActions.Reset(); RadioChoiceContext = nullptr; RadioMenuAction = nullptr;
    FlightOpsPanelAction = nullptr;
    GearToggleAction = nullptr;
    MissionThrottleAction = nullptr;
    MissionCameraViewAction = nullptr;
    MissionCameraContext = nullptr;
    MissionCameraActions.Reset();
    MissionCameraRig.Reset();
    MissionStrafeAction = nullptr;
    MissionForwardThrustAction = nullptr;
    MissionVerticalThrustAction = nullptr;
    MissionAugmenterAction = nullptr;
    MissionShieldsUpAction = nullptr;
    MissionShieldsDownAction = nullptr;
    MissionShieldsFullAction = nullptr;
    MissionShieldsZeroAction = nullptr;
    USSWMouseFlightModifier::bMouseSteeringEnabled = false;
    MissionPitchAction = nullptr;
    MissionYawAction = nullptr;
    MissionRollAction = nullptr;
    MissionThrottleZeroAction = nullptr;
    MissionThrottleFullAction = nullptr;
    MissionMenuInput = nullptr;
    MissionMenuContext = nullptr;
    MissionTargetContext = nullptr;
    PreviousMissionTargetAction = nullptr;
    NextMissionTargetAction = nullptr;
    MissionTargetZoomAction = nullptr;
    MissionTargetZoomDistance = 1.0;
    bAddedMissionMenuContext = false;
    FighterInputContext = nullptr;
    bAddedFighterInputContext = false;
}
void UMissionBriefingDlg::PreviousMissionTarget()
{
    if (bPreviousTargetHeld) return;
    bPreviousTargetHeld = true;
    CycleMissionTarget(-1);
}
void UMissionBriefingDlg::ReleasePreviousMissionTarget() { bPreviousTargetHeld = false; }
void UMissionBriefingDlg::NextMissionTarget()
{
    // Do not also advance when the user invokes Shift+T for reverse targeting.
    APlayerController* PC = GetOwningPlayer();
    if (PC && StarshatterInputBindings::IsModifierDown(PC, TEXT("Shift")))
    {
        HUDView::SetDefaultColorSet((FMath::Clamp(HUDView::DefaultColorSet(), 0, 3) + 1) % 4);
        if (HUDView* Hud = HUDView::GetInstance()) Hud->SetHUDColorSet(HUDView::DefaultColorSet());
        return;
    }
    if (!bLiveMissionStarted || MissionSceneCover.IsValid() || ReferencePopup || LiveOptionsPopup || CargoManifestPopup || MarketplacePopup || ProductionPopup || StationServicesPopup || ShipStorePopup || AgentsPopup || PlayersPopup || AwardsPopup || WalletPopup || GuildsPopup || MiningDronesPopup || SkillsPopup || HangarPopup || InsurancePopup || LoadoutsPopup || FittingPopup || ContractsPopup ||
        EngineeringPopup.IsValid() || WeaponsPopup.IsValid() || IntelPopup.IsValid() || MissionPopup.IsValid() || ObjectivesPopup.IsValid() ||
        FlightOpsPopup.IsValid() || NavigationPopup.IsValid() ||
        (MissionQuitMenu && MissionQuitMenu->IsMenuShown()) || !GetWorld() || GetWorld()->IsPaused())
        return;

    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Player || Player->IsDead() || Player->IsDying() || !Player->GetSensor()) return;

    SimElement* AssignedTargetGroup = FindTargetPracticeWave(Simulation);
    const Mission* CurrentMission = Simulation->GetMission();
    if (CurrentMission && CurrentMission->GetIdentity() == 102 &&
        CurrentMission->GetMissionType() == int(EMissionType::TRAINING))
    {
        // Between waves, select the route marker, which is not a sensor contact.
        if (!AssignedTargetGroup)
        {
            for (AActor* Candidate : GetSelectableMissionContacts())
            {
                const AWaypointActor* Waypoint = Cast<AWaypointActor>(Candidate);
                if (Waypoint && Waypoint->WaypointIndex > 0)
                {
                    SelectMissionContact(Candidate);
                    return;
                }
            }
        }
    }

    const bool bGroundStrikeTraining = CurrentMission && CurrentMission->GetIdentity() == 104 &&
        CurrentMission->GetMissionType() == int(EMissionType::TRAINING);
    if (bGroundStrikeTraining)
        AssignedTargetGroup = Simulation->FindElement("Cooling Tower");

    SimObject* Target = Player->GetSensor()->LockTarget(ESimObject::SHIP, AssignedTargetGroup != nullptr, true, AssignedTargetGroup);
    Player->SetTarget(Target);
    SelectedMissionTarget.Reset();
    SelectedMissionTargetName = FText::GetEmpty();
    if (AssignedTargetGroup && !bGroundStrikeTraining)
    {
        UE_LOG(LogTemp, Display, TEXT("[T2TargetCycle] Group='%hs' Lock='%hs'"),
            AssignedTargetGroup->GetName().data(), Target ? Target->GetName() : "none");
        if (!Target)
            RadioView::Message("No assigned drone available in this sector.");
    }
    if (!Target) return;

    for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
    {
        if (It->GetRuntimeShip() == Target)
        {
            SelectMissionContact(*It);
            break;
        }
    }
}
void UMissionBriefingDlg::CycleMissionTarget(int32 Direction)
{
    if (!bLiveMissionStarted || MissionSceneCover.IsValid() || StationServicesPopup.IsValid() || EngineeringPopup.IsValid() || WeaponsPopup.IsValid() || IntelPopup.IsValid() || MissionPopup.IsValid() || ObjectivesPopup.IsValid() || FlightOpsPopup.IsValid() || NavigationPopup.IsValid() ||
        (MissionQuitMenu && MissionQuitMenu->IsMenuShown()) || !IsValid(MissionPreviewCamera)) return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Player) return;
    TArray<AActor*> Candidates = GetSelectableMissionContacts();
    if (Candidates.IsEmpty())
    {
        SelectedMissionTarget.Reset();
        Player->DropTarget();
        return;
    }
    const int32 Current = Candidates.IndexOfByPredicate([this](AActor* Actor) { return Actor == SelectedMissionTarget.Get(); });
    const int32 Index = Current == INDEX_NONE ? (Direction > 0 ? 0 : Candidates.Num()-1)
        : (Current + (Direction > 0 ? 1 : -1) + Candidates.Num()) % Candidates.Num();
    AActor* Selected = Candidates[Index];
    SelectMissionContact(Selected);
}

TArray<AActor*> UMissionBriefingDlg::GetSelectableMissionContacts() const
{
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Region) return {};
    Ship* Player = Simulation->GetPlayerShip();
    if (!Player || !Region->GetShips().contains(Player)) return {};
    TArray<AActor*> Candidates;
    for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
    {
        AShipActor* Actor = *It;
        if (!IsValid(Actor)) continue;
        Ship* ShipData = Actor->GetRuntimeShip();
        const bool bInRegion = ShipData && Region->GetShips().contains(ShipData);
        // Never dereference an unowned runtime pointer for diagnostics.
        const bool bDead = bInRegion && ShipData->IsDead();
        const bool bDestroying = Actor->IsActorBeingDestroyed();
        const bool bHidden = Actor->IsHidden();
        const bool bEligible = bInRegion && ShipData != Player && !bDead && !bDestroying && !bHidden;
        if (bEligible) Candidates.Add(Actor);
    }
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
    {
        AActor* Object = *It;
        if (!IsValid(Object) || !Object->ActorHasTag(TEXT("MissionNavigationTarget"))) continue;
        FMissionObjectData Data;
        if (ReadMissionObject(Object, Player, Region, Data)) Candidates.AddUnique(Object);
    }
    Candidates.Sort([](const AActor& A, const AActor& B) { return A.GetUniqueID() < B.GetUniqueID(); });
    return Candidates;
}

void UMissionBriefingDlg::SelectMissionContact(AActor* Selected)
{
    if (!IsValid(Selected) || !GetWorld() || !GetWorld()->GetGameViewport() ||
        !GetSelectableMissionContacts().Contains(Selected)) return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Player || !Region) return;
    SelectedMissionTarget = Selected;
    if (bMissionTargetInspection) MissionTargetZoomDistance = 1.0;
    SelectedMissionTargetLocalBounds = MissionTargetLocalBounds(Selected);
    AShipActor* ShipVisual = Cast<AShipActor>(Selected);
    Ship* SelectedShip = ShipVisual ? ShipVisual->GetRuntimeShip() : nullptr;
    // Use SSW sensor/EMCON gating and propagate the lock to weapons and mission events.
    if (SelectedShip)
    {
        if (Player->GetTarget() != SelectedShip) Player->LockTarget(SelectedShip);
    }
    else Player->DropTarget(); // Navigation selection is not a weapons lock.
    FMissionObjectData ObjectData;
    ReadMissionObject(Selected, Player, Region, ObjectData);
    const FString FullName = SelectedShip ? SelectedShip->GetContactLabel() : ObjectData.Name;
    SelectedMissionTargetName = FText::FromString(FullName);
    if (!MissionTargetOverlay.IsValid())
    {
        TWeakObjectPtr<UMissionBriefingDlg> WeakThis(this);
        MissionTargetOverlay = SNew(SMissionTargetOverlay).Controller(GetOwningPlayer())
            .RangeKm_Lambda([WeakThis]() {
                if (!WeakThis.IsValid()) return -1.0;
                Sim* S = Sim::GetSim();
                Ship* P = S ? S->GetPlayerShip() : nullptr;
                SimRegion* R = S ? S->GetActiveRegion() : nullptr;
                AActor* A = WeakThis->SelectedMissionTarget.Get();
                if (!P || !R || !R->GetShips().contains(P) || !IsValid(A)) return -1.0;
                if (auto* Visual = Cast<AShipActor>(A)) {
                    Ship* T = Visual->GetRuntimeShip();
                    if (T && R->GetShips().contains(T)) return FVector::Distance(P->GetLocation(),T->GetLocation())/1000.0;
                }
                FMissionObjectData Data;
                return ReadMissionObject(A,P,R,Data) ? Data.RangeKm : -1.0;
            })
            .Target_Lambda([WeakThis]() { return WeakThis.IsValid() ? WeakThis->SelectedMissionTarget : TWeakObjectPtr<AActor>(); })
            .LocalBounds_Lambda([WeakThis]() { return WeakThis.IsValid() ? WeakThis->SelectedMissionTargetLocalBounds : FBox(ForceInit); })
            .TargetColor_Lambda([WeakThis]()
            {
                const FLinearColor Neutral = FLinearColor::Yellow;
                if (!WeakThis.IsValid()) return Neutral;
                if (const auto* Waypoint = Cast<AWaypointActor>(WeakThis->SelectedMissionTarget.Get()))
                    return Waypoint->bAsteroidFieldContact ? FLinearColor::Yellow : FLinearColor(.25f,1.f,.5f);
                AShipActor* Actor = Cast<AShipActor>(WeakThis->SelectedMissionTarget.Get());
                Sim* CurrentSim = Sim::GetSim();
                SimRegion* Region = CurrentSim ? CurrentSim->GetActiveRegion() : nullptr;
                Ship* Data = IsValid(Actor) ? Actor->GetRuntimeShip() : nullptr;
                if (!Data || !Region || !Region->GetShips().contains(Data)) return Neutral;
                Ship* Observer = CurrentSim->GetPlayerShip();
                if (!Observer || !Region->GetShips().contains(Observer)) return Neutral;
                const SimContact* Contact = Observer->FindContact(Data);
                const int32 IFF = Contact ? Contact->GetIFF(Observer) : Data->GetIFF();
                return SFighterHUDDetails::IdentificationColor(IFF,Observer->GetIFF());
            })
            .TargetName_Lambda([WeakThis]()
            {
                if (!WeakThis.IsValid()) return FText::GetEmpty();
                Sim* Current=Sim::GetSim();
                SimRegion* Active=Current?Current->GetActiveRegion():nullptr;
                Ship* Pilot=Current?Current->GetPlayerShip():nullptr;
                AShipActor* SelectedActor=Cast<AShipActor>(WeakThis->SelectedMissionTarget.Get());
                if (!SelectedActor) return WeakThis->SelectedMissionTargetName;
                Ship* TargetData=IsValid(SelectedActor)?SelectedActor->GetRuntimeShip():nullptr;
                const bool Locked=Pilot && Active && Active->GetShips().contains(Pilot) && TargetData &&
                    Active->GetShips().contains(TargetData) && Pilot->GetTarget()==TargetData;
                return FText::FromString(WeakThis->SelectedMissionTargetName.ToString() + (Locked?TEXT(""):TEXT(" [NO LOCK]")));
            });
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(MissionTargetOverlay.ToSharedRef(), 900);
    }
    MissionTargetLastUpdate = GetWorld()->GetTimeSeconds();
    FTimerManagerTimerParameters TimerParameters;
    TimerParameters.bLoop = true;
    TimerParameters.bMaxOncePerFrame = true;
    GetWorld()->GetTimerManager().SetTimer(MissionTargetCameraTimer, this,
        &UMissionBriefingDlg::UpdateMissionTargetCamera, 0.000001f, TimerParameters);
}
bool UMissionBriefingDlg::CanUseFighterHUD() const
{
    return bLiveMissionStarted && !bMissionCompleteHandedOff
        && !(Sim::GetSim() && Sim::GetSim()->HasPlayerDocked()) && !QuantumPopup.IsValid() && !TravelTransition.IsValid() && !MissionSceneCover.IsValid() && !EngineeringPopup.IsValid() && !WeaponsPopup.IsValid() && !IntelPopup.IsValid() && !MissionPopup.IsValid() && !ObjectivesPopup.IsValid() && !FlightOpsPopup.IsValid() && !NavigationPopup.IsValid() && !ReferencePopup && !LiveOptionsPopup && !CargoManifestPopup && !MarketplacePopup && !ProductionPopup && !StationServicesPopup && !ShipStorePopup && !AgentsPopup && !PlayersPopup && !AwardsPopup && !WalletPopup && !GuildsPopup && !MiningDronesPopup && !HangarPopup && !InsurancePopup && !LoadoutsPopup && !FittingPopup && !ContractsPopup &&
        !(MissionQuitMenu && MissionQuitMenu->IsMenuShown());
}

bool UMissionBriefingDlg::CanShowFighterHUD() const
{
    return CanOpenFlightPanel() && !IsLandingPresentationActive();
}
void UMissionBriefingDlg::CycleFighterMFDLeft()
{
    if (CanUseFighterHUD() && FighterHUDDetails.IsValid()) FighterHUDDetails->CycleMFD(0);
}
void UMissionBriefingDlg::CycleFighterMFDRight()
{
    if (CanUseFighterHUD() && FighterHUDDetails.IsValid()) FighterHUDDetails->CycleMFD(1);
}
void UMissionBriefingDlg::CycleFighterWeapon()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !FighterHUDDetails.IsValid()) return;
    APlayerController* PC = GetOwningPlayer();
    const bool Primary = PC && (StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift")));
    FighterHUDDetails->CycleWeapon(Primary);
}

void UMissionBriefingDlg::ToggleFighterWeaponsPanel()
{
    if (WeaponsPopup) { CloseWeaponsPopup(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    if (Game::IsTimeCompressed()) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    UClass* PanelClass=LoadClass<UWeaponsDlg>(nullptr,TEXT("/Game/Screens/inGame/WBP_Weapons.WBP_Weapons_C"));
    WeaponsPanelWidget=CreateWidget<UWeaponsDlg>(PC,PanelClass?PanelClass:UWeaponsDlg::StaticClass());
    if(!WeaponsPanelWidget)return;
    WeaponsPanelWidget->OnPanelClosed=FSimpleDelegate::CreateWeakLambda(this,[this](){CloseWeaponsPopup();});
    WeaponsPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    WeaponsPanelWidget->SetVisibility(ESlateVisibility::Visible);
    AddFloatingPanel(WeaponsPopup, WeaponsPanelWidget->TakeWidget(), TEXT("Weapons"), 1, FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseWeaponsPopup));
}

void UMissionBriefingDlg::CloseWeaponsPopup()
{
    if (!WeaponsPopup) return;
    RemoveFloatingPanel(WeaponsPopup);
    if (WeaponsPanelWidget) WeaponsPanelWidget->RemoveFromParent();
    WeaponsPanelWidget = nullptr;
}


void UMissionBriefingDlg::ToggleFighterCautionPanel()
{
    if (CanUseFighterHUD() && FighterHUDDetails.IsValid()) FighterHUDDetails->ToggleCautionPanel();
}

void UMissionBriefingDlg::ToggleFighterHUD()
{
    if (!bLiveMissionStarted || MissionSceneCover.IsValid() || StationServicesPopup.IsValid() || EngineeringPopup.IsValid() || WeaponsPopup.IsValid() || IntelPopup.IsValid() || MissionPopup.IsValid() || ObjectivesPopup.IsValid() || FlightOpsPopup.IsValid() || NavigationPopup.IsValid() ||
        (MissionQuitMenu && MissionQuitMenu->IsMenuShown())) return;
    APlayerController* PC = GetOwningPlayer();
    if (PC && StarshatterInputBindings::IsModifierDown(PC, TEXT("Shift")))
    {
        HUDView::SetDefaultColorSet((FMath::Clamp(HUDView::DefaultColorSet(), 0, 3) + 1) % 4);
        if (HUDView* Hud = HUDView::GetInstance()) Hud->SetHUDColorSet(HUDView::DefaultColorSet());
        return;
    }
    bFighterHUDVisible = FighterHUDDetails.IsValid() && FighterHUDDetails->CycleFlightHUDMode(bFighterHUDVisible);
    if (!bFighterHUDVisible && FighterHUDDetails.IsValid())
    {
        FighterHUDDetails->CloseRadio();
        UpdateFighterRadioInput();
    }
}

void UMissionBriefingDlg::OnTargetZoom(const FInputActionValue& Value)
{
    if (!bLiveMissionStarted ||
        !IsValid(MissionPreviewCamera) || MissionSceneCover.IsValid() ||
        (MissionQuitMenu && MissionQuitMenu->IsMenuShown())) return;
    const float Wheel = Value.Get<float>();
    if (!FMath::IsFinite(Wheel) || FMath::IsNearlyZero(Wheel)) return;
    // Positive wheel input moves closer; the existing camera timer smooths motion.
    MissionTargetZoomDistance = FMath::Clamp(
        MissionTargetZoomDistance * FMath::Pow(0.85, double(FMath::Clamp(Wheel, -10.0f, 10.0f))),
        0.5, 3.0);
}

void UMissionBriefingDlg::ToggleMissionMenu()
{
    CloseOrionSortieBoard();
    CloseIntelPopup();
    CloseMissionPopup();
    CloseFlightReference();
    CloseCargoManifest();
    CloseMarketplace();
    CloseProduction();
    CloseStationServices();
    CloseMiningDrones();
    CloseShipStore();
    CloseAgents();
    ClosePlayers();
    CloseInsurance();
    CloseHangar();
    CloseSkills();
    CloseContracts();
    CloseLiveOptions();
    CloseContactsPopup();
    if (QuantumPopup.IsValid()) { CloseQuantumTravel(); }
    if(NavigationPopup.IsValid()){CloseNavigationPopup();}
    if(FlightOpsPopup.IsValid()){CloseFlightOpsPopup();}
    if(ObjectivesPopup.IsValid()){CloseObjectivesPopup();}
    if (WeaponsPopup.IsValid()) { CloseWeaponsPopup(); }
    if (EngineeringPopup.IsValid()) { CloseEngineering(); }
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX = MissionCameraRig->LookY = MissionCameraRig->RangeInput = 0.0;
    if (FighterHUDDetails.IsValid()) FighterHUDDetails->CloseRadio();
    UpdateFighterRadioInput();
    if (!MissionQuitMenu || !MissionSystemLevel || MissionSceneCover.IsValid()) return;
    if (MissionQuitMenu->IsMenuShown())
    {
        MissionQuitMenu->CloseMenu();
        HandleMissionMenuAction(QuitView::Resume);
    }
    else
    {
        TArray<UUserWidget*> Screens;
        UWidgetBlueprintLibrary::GetAllWidgetsOfClass(GetWorld(), Screens, UGameScreen::StaticClass(), false);
        for (UUserWidget* Widget : Screens)
            if (auto* Screen = Cast<UGameScreen>(Widget))
                if (Screen->IsShown() && Screen->CloseTopmost()) return;
        MissionQuitMenu->ShowMenu();
        UE_LOG(LogTemp, Display, TEXT("[MissionMenu] shown=%d walking=%d"), MissionQuitMenu->IsMenuShown(), OrionReadyingPawn.IsValid());
    }
}
void UMissionBriefingDlg::HandleMissionMenuAction(uintptr_t Action)
{
    if (Action == QuitView::Resume)
    {
        if (APlayerController* PC = GetOwningPlayer())
        {
            FInputModeGameAndUI Mode;
            Mode.SetHideCursorDuringCapture(false);
            PC->SetInputMode(Mode);
        }
        return;
    }
    if (Action == QuitView::Controls)
    {
        ToggleLiveOptions();
        return;
    }
    // Defer cleanup so we never delete QuitView during its button callback.
    TWeakObjectPtr<UMissionBriefingDlg> WeakThis(this);
    GetWorld()->GetTimerManager().SetTimerForNextTick([WeakThis, Action]()
    {
        if (!WeakThis.IsValid()) return;
        auto* Self = WeakThis.Get();
        Sim* Simulation = Sim::GetSim();
        auto* Runtime = Self->GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
        if (Runtime) Runtime->SetTimeCompression(1);
        const bool bFreeFlight = Self->MissionPtr && Self->MissionPtr->IsFreeFlight();
        if (Action == QuitView::Accept && !bFreeFlight && Self->Manager && Self->Manager->GetDebriefDlg())
        {
            Self->CloseEmptySectorPreview(true);
            if (Runtime) Runtime->SetGameMode(EGameMode::PLAN);
            Self->Manager->ShowDebriefDlg(Self->CampaignPtr && Self->CampaignPtr->IsTraining() ? Self->CampaignPtr : nullptr);
            auto* Debrief = Self->Manager->GetDebriefDlg();
            Debrief->Show();
            if (APlayerController* PC = Self->GetOwningPlayer())
            {
                PC->bShowMouseCursor = true;
                FInputModeGameAndUI Mode;
                Mode.SetWidgetToFocus(Debrief->TakeWidget());
                Mode.SetHideCursorDuringCapture(false);
                PC->SetInputMode(Mode);
            }
            return;
        }
        if (Action == QuitView::Accept && !bFreeFlight)
        {
            if (Simulation) Simulation->CommitMission();
        }
        // Visuals must release Ship* bindings before Sim tears down elements/regions.
        if (Runtime)
        {
            Runtime->SetPaused(true);
            Runtime->EndMissionPresentation();
        }
        TArray<AShipActor*> OldVisuals;
        for (TActorIterator<AShipActor> It(Self->GetWorld()); It; ++It)
            if (It->HasRuntimeShip()) OldVisuals.Add(*It);
        for (AShipActor* Actor : OldVisuals)
        {
            Actor->SetActorTickEnabled(false);
            Actor->BindRuntimeShip(nullptr);
            Actor->Destroy();
        }
        if (Simulation && Simulation->GetMission()) Simulation->UnloadMission();
        else ShipStats::Initialize();
        Self->CloseEmptySectorPreview();
        Self->MissionPtr = nullptr;
        Self->InfoPtr = nullptr;
        // A standalone mission leaves the active story campaign untouched.
        if ((Action == QuitView::Abort || Action == QuitView::MainMenu) && !Self->bStandaloneMission)
            if (Campaign* Camp = Campaign::GetCampaign())
                if (Camp->GetCampaignId() < Campaign::SINGLE_MISSIONS) Camp->RollbackMission();
        if (Runtime) Runtime->SetGameMode(EGameMode::CMPN);
        if (Action == QuitView::MainMenu)
        {
            Self->ClearStandaloneMission();
            if (Self->manager) Self->manager->ShowMenuDlg();
        }
        else if (Self->bStandaloneMission)
        {
            Self->ClearStandaloneMission();
            if (Self->manager) Self->manager->ReturnFromMissionBriefing();
        }
        else if (Self->manager)
        {
            Self->manager->ShowOperationsMissionsDlg();
        }
    });
}

bool UMissionBriefingDlg::StartLiveMission()
{
    if (bLiveMissionStarted) return true;
    if (!MissionPtr || !MissionSystemLevel || !GetGameInstance())
    { UE_LOG(LogTemp, Error, TEXT("[LiveStart] Missing mission, streamed level or game instance")); return false; }
    auto* Runtime = GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
    auto* Environment = GetGameInstance()->GetSubsystem<UStarshatterEnvironmentSubsystem>();
    if (!Runtime || !Environment)
    { UE_LOG(LogTemp, Error, TEXT("[LiveStart] Missing runtime or environment subsystem")); return false; }
    ASystemSceneBuilder* Builder = nullptr;
    for (TActorIterator<ASystemSceneBuilder> It(GetWorld()); It; ++It)
        if (It->GetLevel() == MissionSystemLevel->GetLoadedLevel()) { Builder = *It; break; }
    if (!Builder || Builder->GetSpawnedRegions().IsEmpty())
    { UE_LOG(LogTemp, Error, TEXT("[LiveStart] Streamed system has no scene builder or regions: %hs"), MissionPtr->GetSystem()); return false; }
    if (!Sim::GetSim()) Runtime->CreateWorld();
    Sim* Simulation = Sim::GetSim();
    if (!Simulation) return false;
    Runtime->SetPaused(true);
    // Campaign previews can leave a Sim mission loaded. An explicit launch
    // replaces that session; detach visual proxies before Sim deletes its ships.
    if (Simulation->GetMission())
    {
        UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Clearing previous simulation before selected mission launch"));
        Runtime->EndMissionPresentation();
        TArray<AShipActor*> PreviousVisuals;
        for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
            if (It->HasRuntimeShip()) PreviousVisuals.Add(*It);
        for (AShipActor* Actor : PreviousVisuals)
        {
            Actor->SetActorTickEnabled(false);
            Actor->BindRuntimeShip(nullptr);
            Actor->Destroy();
        }
        Simulation->OnMissionUnloading.RemoveAll(this);
        Simulation->UnloadMission();
    }
    Environment->BuildSimRegionsForSim(Simulation);
    Runtime->BeginMissionPresentation(Builder, MissionPtr);
    // Use the selected/generated campaign Mission with its current loadout and orders.
    MissionPtr->SetComplete(false);
    Simulation->OnMissionUnloading.RemoveAll(this);
    Simulation->OnMissionUnloading.AddUObject(this, &UMissionBriefingDlg::HandleSimulationUnloading);
    Simulation->LoadMission(MissionPtr, false);
    bTestAgentIntroduced = false;
    bPrimaryObjectivesAnnounced = false;
    bMissionCompleteHandedOff = false;
    Simulation->ExecMission();
    if (!Simulation->GetActiveRegion() || !Simulation->GetPlayerShip())
    {
        UE_LOG(LogTemp, Error, TEXT("[LiveStart] Mission %hs failed provisioning: region=%p player=%p"),
            MissionPtr->GetName(), Simulation->GetActiveRegion(), Simulation->GetPlayerShip());
        return false;
    }
    bGroundBriefingReleased = false;
#if WITH_EDITOR
    // The first turn can reveal the rest of the formation all at once.
    // Queue uncooked mesh shader work during the existing camera warmup.
    if (!GUsingNullRHI && !FPlatformProperties::RequiresCookedData() && GetWorld())
    {
        TSet<FMaterialResource*> Requested;
        auto Prepare = [&Requested](UMeshComponent* Mesh)
        {
            if (!IsValid(Mesh) || !Mesh->IsVisible() || Mesh->bHiddenInGame) return;
            for (int32 Slot=0; Slot<Mesh->GetNumMaterials(); ++Slot)
            {
                auto* Material = Mesh->GetMaterial(Slot);
                auto* Resource = Material ? Material->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
                if (!Resource || Requested.Contains(Resource)) continue;
                Requested.Add(Resource);
                Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::Normal);
            }
        };
        for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
            if (It->HasRuntimeShip() && !It->IsHidden()) Prepare(It->HullMesh);
        for (TActorIterator<AWaypointActor> It(GetWorld()); It; ++It) Prepare(It->WaypointMarker);
        UE_LOG(LogTemp,Display,TEXT("[MissionBriefing] Prepared %d flight materials"),Requested.Num());
    }
#endif
    Runtime->QueueFighterVisualWarmup(*MissionPtr);
    bLiveMissionStarted = true;
    if (!MissionPtr->IsFreeFlight() && CampaignPtr && (!bStandaloneMission || MissionPtr->IsStoryMission() || CampaignPtr->IsTraining()))
    {
        auto* Instance = Cast<USSWGameInstance>(GetGameInstance());
        const auto* Timer = GetGameInstance()->GetSubsystem<UTimerSubsystem>();
        if (Instance && !Instance->IsTrainingTestSession() && !TrainingReplay::IsActive(Instance,MissionPtr->GetIdentity()) && Timer && Instance->CampaignSave &&
            Instance->CampaignSave->CampaignIndex == CampaignPtr->GetCampaignId())
        {
            const uint64 AuthoredStart = static_cast<uint64>(FMath::Max(0, MissionPtr->GetStart()));
            Instance->CampaignSave->AdvanceCampaignClock(Timer->GetUniverseTimeSeconds(), AuthoredStart);
            Instance->SaveCampaign();
        }
    }
    Runtime->SetGameMode(EGameMode::PLAY);
    if (auto* Insurance = GetGameInstance()->GetSubsystem<UShipInsuranceSubsystem>()) Insurance->BeginMission();
    Runtime->SetPaused(true); // Remain behind the scene cover until camera warmup completes.
    UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Live mission started: %hs"), MissionPtr->GetName());
    return true;
}

void UMissionBriefingDlg::OnCommit()
{
    if (CampaignPtr && (!bStandaloneMission || CampaignPtr->IsTraining()) && MissionPtr &&
        !MissionPtr->IsFreeFlight() &&
        !CampaignPtr->IsMissionRankUnlocked(MissionPtr->GetIdentity()))
    {
        if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 6.f, FColor::Yellow, CampaignPtr->MissionRankRequirement(MissionPtr->GetIdentity()));
        return;
    }
    // Ignore a repeated launch while this preview is loading or visible.
    if (MissionSystemLevel) return;
    UWorld* World = GetWorld();
    UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
    if (!MissionPtr || !Viewport)
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] PROCEED blocked: no mission or game viewport. Mission=%p Viewport=%p"), MissionPtr, Viewport);
        if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 8.f, FColor::Red,
            TEXT("MISSION PROCEED: Mission data or viewport unavailable. See Output Log."));
        return;
    }

    FString SystemName = ToTextFromUtf8(MissionPtr->GetSystem()).ToString();
    if (SystemName.IsEmpty())
    {
        if (StarSystem* System = MissionPtr->GetStarSystem())
            SystemName = ToTextFromUtf8(System->GetName()).ToString();
    }
    SystemName.TrimStartAndEndInline();
    const FString PackagePath = FString::Printf(TEXT("/Game/Maps/%s"), *SystemName);
    FString PackageFilename;
    if (SystemName.IsEmpty() || !FPackageName::IsValidLongPackageName(PackagePath) ||
        !FPackageName::DoesPackageExist(PackagePath, &PackageFilename))
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] PROCEED blocked: system map not found: %s (mission=%hs)"), *PackagePath, MissionPtr->GetName());
        if (GEngine) GEngine->AddOnScreenDebugMessage(-1, 9.f, FColor::Red,
            FString::Printf(TEXT("MISSION PROCEED: Missing map %s"), *PackagePath));
        return; // Do not enter an empty mission when the authored map is absent.
    }


    CloseEmptySectorPreview();
    // Keep the mission scene behind the loading screen until its camera is ready.
    bMissionLoadingMovieSkipped = false;
    const TWeakObjectPtr<UMissionBriefingDlg> WeakBriefing(this);
    TSharedRef<SWidget> LoadingArtwork = SNullWidget::NullWidget;
    const auto* Game = Cast<USSWGameInstance>(GetGameInstance());
    const auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const bool bFreeFlight = MissionPtr->IsFreeFlight();
    const MissionElement* PilotElement = MissionPtr->GetPlayer();
    const bool bMarakan = bFreeFlight && Players
        ? Players->GetPlayerInfo().Empire == static_cast<int32>(EEMPIRE_NAME::Marakan)
        : (PilotElement ? PilotElement->GetIFF() : MissionPtr->GetTeam()) == 2;
    int32 CampaignId = 0;
    if (!bFreeFlight)
    {
        CampaignId = MissionPtr->GetBriefingCampaignId();
        if (!CampaignId && CampaignPtr)
        {
            const MissionInfo* TrainingInfo = bStandaloneMission && CampaignPtr->IsTraining()
                ? CampaignPtr->GetMissionInfo(MissionPtr->GetIdentity()) : nullptr;
            if (!bStandaloneMission || (TrainingInfo && TrainingInfo->mission == MissionPtr))
                CampaignId = CampaignPtr->GetCampaignId();
        }
    }
    const auto* Save = Game && Game->CampaignSave && Game->CampaignSave->CampaignIndex == CampaignId
        ? Game->CampaignSave : nullptr;
    const bool bBlockadeBroken = CampaignId == 2 && Save && Save->HasPlayedScene(TEXT("03-Blockade-Broken"));
    const bool bRenserOperation = CampaignId == 2 && Save &&
        (Save->HasPlayedScene(TEXT("M3-Why-Renser")) || Save->HasPlayedScene(TEXT("13-Renser-Invasion")));
    FString ArtworkPackage = MissionBriefingContent::LoadingArtworkPackage(CampaignId, bMarakan,
        MissionPtr->GetBriefingUnlockScene(), bBlockadeBroken, bRenserOperation);
    TArray<TSharedPtr<FDeferredCleanupSlateBrush>> ArtworkBrushes;
    const auto AddArtwork = [&ArtworkBrushes](const FString& Package, bool bCropOrionTitle = false)
    {
        const FString Asset = Package + TEXT(".") + FPackageName::GetShortName(Package);
        UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, *Asset, nullptr, LOAD_NoWarn);
        if (!Texture) return;
        FSlateBrush Artwork;
        Artwork.DrawAs = ESlateBrushDrawType::Image;
        Artwork.ImageType = ESlateBrushImageType::FullColor;
        Artwork.SetResourceObject(Texture);
        if (bCropOrionTitle)
        {
            constexpr float TitleBand = 0.182f;
            constexpr float SideInset = TitleBand * .5f;
            Artwork.SetImageSize(FVector2D(1920, 1080));
            Artwork.SetUVRegion(FBox2f(FVector2f(SideInset, TitleBand), FVector2f(1.f - SideInset, 1.f)));
        }
        else if (Package.StartsWith(TEXT("/Game/UI/MissionCards/")))
        {
            // Fleet artwork is authored at 16:9 even when stored in square textures.
            Artwork.SetImageSize(FVector2D(1920, 1080));
            if (Package.EndsWith(TEXT("/C01_Fleet")))
            {
                // Exclude the clipped ship label baked into the upper left.
                Artwork.SetUVRegion(FBox2f(FVector2f(0.f, .04f), FVector2f(.96f, 1.f)));
            }
        }
        else if (Package == TEXT("/Game/UI/Splash/Loading_Terellian") ||
                 Package == TEXT("/Game/UI/Splash/Loading_Marakan"))
        {
            // Both emblems are part of a 16:9 composition. Texture storage
            // dimensions must not determine the shape of the crest.
            Artwork.SetImageSize(FVector2D(1920, 1080));
        }
        else
        {
            Artwork.SetImageSize(FVector2D(Texture->GetSizeX(), Texture->GetSizeY()));
        }
        ArtworkBrushes.Add(FDeferredCleanupSlateBrush::CreateBrush(Artwork));
    };
    AddArtwork(ArtworkPackage, CampaignId == 1);
    for (const FString& Companion : MissionBriefingContent::LoadingArtworkCompanions(CampaignId, bMarakan, ArtworkPackage,
        MissionPtr->GetBriefingUnlockScene()))
        AddArtwork(Companion);
    if (ArtworkBrushes.IsEmpty() && CampaignId != 0)
    {
        ArtworkPackage = MissionBriefingContent::LoadingArtworkPackage(0, bMarakan, FString(), false, false);
        AddArtwork(ArtworkPackage);
    }
    UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Loading artwork: %s (mission %d campaign %d Marakan %d cards %d)"),
        *ArtworkPackage, MissionPtr->GetIdentity(), CampaignId, bMarakan, ArtworkBrushes.Num());
    if (ArtworkBrushes.Num())
    {
        const double StartedAt = FPlatformTime::Seconds();
        const bool bFactionCard = ArtworkBrushes.Num() == 1 &&
            (ArtworkPackage == TEXT("/Game/UI/Splash/Loading_Terellian") ||
             ArtworkPackage == TEXT("/Game/UI/Splash/Loading_Marakan"));
        LoadingArtwork = SNew(SScaleBox)
            .Stretch(EStretch::ScaleToFit)
            .HAlign(HAlign_Center)
            .VAlign(VAlign_Center)
            [
                SNew(SBox)
                .WidthOverride((CampaignId == 1 || bFactionCard) ? FOptionalSize(1920.f) : FOptionalSize())
                .HeightOverride((CampaignId == 1 || bFactionCard) ? FOptionalSize(1080.f) : FOptionalSize())
                [
                SNew(SImage).Image_Lambda([Brushes = MoveTemp(ArtworkBrushes), StartedAt, WeakBriefing]
                {
                    if (const auto* Briefing = WeakBriefing.Get(); Briefing && Briefing->bMissionLoadingMovieSkipped)
                        return Brushes[0]->GetSlateBrush();
                    constexpr double SecondsPerCard = 4.0;
                    const int64 Step = FMath::FloorToInt64((FPlatformTime::Seconds() - StartedAt) / SecondsPerCard);
                    return Brushes[Step % Brushes.Num()]->GetSlateBrush();
                })
                ]
            ];
    }
    TSharedRef<SWidget> LoadingMovie = SNullWidget::NullWidget;
    const FString& VideoScene = MissionPtr->GetBriefingUnlockScene();
    if (CampaignId > 0 && !VideoScene.IsEmpty())
    {
        const FString VideoPath = URecordedCutsceneDlg::MoviePath(CampaignId, VideoScene);
        if (IFileManager::Get().FileExists(*VideoPath))
        {
            MissionLoadingPlayer = NewObject<UMediaPlayer>(this);
            MissionLoadingPlayer->PlayOnOpen = true;
            MissionLoadingTexture = NewObject<UMediaTexture>(this);
            MissionLoadingTexture->SetMediaPlayer(MissionLoadingPlayer);
            MissionLoadingTexture->UpdateResource();
            if (MissionLoadingPlayer->OpenFile(VideoPath))
            {
                FSlateBrush Video;
                Video.DrawAs = ESlateBrushDrawType::Image;
                Video.ImageType = ESlateBrushImageType::FullColor;
                Video.SetResourceObject(MissionLoadingTexture);
                Video.SetImageSize(FVector2D(1920, 1080));
                const auto Brush = FDeferredCleanupSlateBrush::CreateBrush(Video);
                LoadingMovie = SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                    [SNew(SImage).Image_Lambda([Brush] { return Brush->GetSlateBrush(); })];
                if (FSlateApplication::IsInitialized())
                {
                    MissionLoadingMovieInput = MakeShared<FMissionLoadingMovieInput>(
                        FSimpleDelegate::CreateWeakLambda(this, [this]
                        {
                            bMissionLoadingMovieSkipped = true;
                            CloseMissionLoadingMovie();
                        }));
                    FSlateApplication::Get().RegisterInputPreProcessor(MissionLoadingMovieInput);
                }
                UE_LOG(LogTemp, Log, TEXT("[MissionBriefing] Requested loading video: %s"), *VideoPath);
            }
            else
            {
                CloseMissionLoadingMovie();
            }
        }
    }
    const FText MissionName = ToTextFromUtf8(MissionPtr->GetName());
    const FString RegionName = ToTextFromUtf8(MissionPtr->GetRegion()).ToString().TrimStartAndEnd();
    const FText Destination = FText::FromString(RegionName.IsEmpty() || RegionName.Equals(SystemName, ESearchCase::IgnoreCase)
        ? SystemName : SystemName + TEXT("  \u00b7  ") + RegionName);
    const auto ShowLoadingMovie = [WeakBriefing]
    {
        const auto* Briefing = WeakBriefing.Get();
        return Briefing && Briefing->MissionLoadingPlayer && Briefing->MissionLoadingPlayer->IsPlaying()
            && Briefing->MissionLoadingTexture && Briefing->MissionLoadingTexture->GetWidth() > 2;
    };
    const auto FighterWarmup = [WeakBriefing]() -> TOptional<float>
    {
        if (const auto* Briefing = WeakBriefing.Get())
            if (const auto* Instance = Briefing->GetGameInstance())
                if (const auto* Runtime = Instance->GetSubsystem<USSWRuntimeSubsystem>())
                    return Runtime->GetFighterVisualWarmupProgress();
        return {};
    };
    const FLinearColor Accent(0.33f, 0.76f, 0.97f);
    MissionSceneCover = SNew(SBorder)
        .Visibility(EVisibility::HitTestInvisible)
        .Padding(0)
        .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
        .BorderBackgroundColor(FLinearColor(0.007f, 0.011f, 0.021f))
        [
            SNew(SOverlay)
            + SOverlay::Slot()
            [
                SNew(SBox).Visibility_Lambda([ShowLoadingMovie]
                    { return ShowLoadingMovie() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })[LoadingArtwork]
            ]
            + SOverlay::Slot()
            [
                SNew(SBox).Visibility_Lambda([ShowLoadingMovie]
                    { return ShowLoadingMovie() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })[LoadingMovie]
            ]
            + SOverlay::Slot().VAlign(VAlign_Bottom)
            [
                SNew(SBorder)
                .Padding(FMargin(42.f, 20.f, 42.f, 27.f))
                .BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor(0.009f, 0.019f, 0.034f, 0.96f))
                [
                    SNew(SVerticalBox)
                    + SVerticalBox::Slot().AutoHeight()
                    [
                        SNew(STextBlock).Text(Destination)
                        .Font(MissionUIStyle::GetInfoLabelFont(16)).ColorAndOpacity(Accent)
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 12.f)
                    [
                        SNew(STextBlock).Text(MissionName).AutoWrapText(true)
                        .Font(MissionUIStyle::GetHeaderFont(34)).ColorAndOpacity(FLinearColor::White)
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 8.f)
                    [
                        SNew(STextBlock)
                        .Font(MissionUIStyle::GetInfoValueFont(15))
                        .ColorAndOpacity(FLinearColor(0.69f, 0.78f, 0.87f))
                        .Text_Lambda([WeakBriefing, FighterWarmup]
                        {
                            const auto* Briefing = WeakBriefing.Get();
                            const float Progress = Briefing ? Briefing->MissionLoadProgress : 0.f;
                            if (Progress >= 1.f)
                                return NSLOCTEXT("MissionLoading", "Ready", "Ready to enter");
                            if (FighterWarmup())
                                return NSLOCTEXT("MissionLoading", "FighterVisuals", "Preparing fighter visuals");
                            if (Progress >= .85f)
                                return NSLOCTEXT("MissionLoading", "View", "Preparing the flight view");
                            if (Progress > 0.f)
                                return NSLOCTEXT("MissionLoading", "Mission", "Preparing the mission");
                            return NSLOCTEXT("MissionLoading", "Load", "Loading the star system");
                        })
                    ]
                    + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
                    [
                        SNew(SBox).MinDesiredWidth(360.f).HeightOverride(5.f)
                        [
                            SNew(SProgressBar)
                            .FillColorAndOpacity(Accent)
                            .Percent_Lambda([WeakBriefing, FighterWarmup]() -> TOptional<float>
                            {
                                if (const auto Warmup = FighterWarmup())
                                    return FMath::Lerp(.65f, .85f, Warmup.GetValue());
                                if (const auto* Briefing = WeakBriefing.Get(); Briefing && Briefing->MissionLoadProgress > 0.f)
                                    return Briefing->MissionLoadProgress;
                                return {};
                            })
                        ]
                    ]
                    + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
                    [
                        SNew(STextBlock).Text(NSLOCTEXT("MissionLoading", "SkipVideo", "Esc · Skip video"))
                        .Font(MissionUIStyle::GetLimerickFont(13)).ColorAndOpacity(Accent)
                        .Visibility_Lambda([ShowLoadingMovie]
                            { return ShowLoadingMovie() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
                    ]
                ]
            ]
        ];
    Viewport->AddViewportWidgetContent(MissionSceneCover.ToSharedRef(), 999);
    if (World->GetNetMode() == NM_Standalone && GEngine && CVarPauseMissionLoadingGC.GetValueOnGameThread() &&
        !GEngine->IsGarbageCollectionPaused())
    {
        GEngine->PauseGarbageCollection();
        bOwnsMissionLoadingGCPause = true;
    }
    bool bLoadStarted = false;
    MissionSystemLevel = ULevelStreamingDynamic::LoadLevelInstance(
        World, PackagePath, FVector::ZeroVector, FRotator::ZeroRotator, bLoadStarted);
    if (!bLoadStarted || !MissionSystemLevel)
    {
        CloseEmptySectorPreview();
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] Could not start system level load: %s"),
            *PackagePath);
        return;
    }
    if (!EnableMissionMenuInput())
    {
        UE_LOG(LogTemp, Error, TEXT("[MissionBriefing] Could not initialize mission input"));
        CloseEmptySectorPreview();
        return;
    }
    MissionSystemPackage = PackagePath;
    MissionSystemLevel->OnLevelShown.AddDynamic(
        this, &UMissionBriefingDlg::HandleMissionSystemLevelShown);
    MissionSystemLevel->SetShouldBeLoaded(true);
    MissionSystemLevel->SetShouldBeVisible(true);

    // Release the isolated ship preview before entering the live mission.
    if (MissionSituationPanel) MissionSituationPanel->SetShipPreviewActive(false);
    // Hide all menu-owned dialogs, including the briefing's outer host.
    if (manager) manager->Hide();
    if (Manager) Manager->Hide();
    Hide();

    // Stream the authored system map; do not explicitly start the mission simulation.
    // Retain starfield actors and restore visible scene objects on return.
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        AActor* Actor = *It;
        if (MissionSystemLevel && MissionSceneIsolation::BelongsToLevel(Actor,MissionSystemLevel->GetLoadedLevel())) continue;
        if (MissionSceneIsolation::IsWorldSurface(Actor) ||
            Actor->IsA<ACentralSun>() || Actor->IsA<AShipActor>())
        {
            TArray<AActor*> VisualActors;
            VisualActors.Add(Actor);
            TArray<AActor*> Children;
            Actor->GetAllChildActors(Children, true);
            VisualActors.Append(Children);
            for (AActor* Visual : VisualActors)
            {
                if (IsValid(Visual) && !Visual->IsHidden())
                {
                    PreviewHiddenActors.AddUnique(Visual);
                    Visual->SetActorHiddenInGame(true);
                }
            }
        }
    }

    if (APlayerController* PC = GetOwningPlayer())
    {
        FInputModeGameAndUI Input;
        Input.SetHideCursorDuringCapture(false);
        PC->SetInputMode(Input);
        PC->bShowMouseCursor = true;
    }
}
void UMissionBriefingDlg::OnCancel()
{
    if (MissionSituationPanel) MissionSituationPanel->SetShipPreviewActive(false);
    if (bStandaloneMission) ClearStandaloneMission();
    if (manager) manager->ReturnFromMissionBriefing();
    else Hide();
}

void UMissionBriefingDlg::HandleAcceptClicked()
{
    OnCommit();
}

void UMissionBriefingDlg::HandleCancelClicked()
{
    OnCancel();
}

void UMissionBriefingDlg::HandleGameTimers()
{
    UGameInstance* GI = GetGameInstance();
    if (!GI)
    {
        UE_LOG(LogTemp, Error, TEXT("[CmdDlg] HandleGameTimers: GameInstance is NULL"));
        return;
    }

    UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>();
    USSWGameInstance* SSWInstance = Cast<USSWGameInstance>(GI);

    if (!SSWInstance) return;

    if (Timer)
    {
        Timer->OnUniverseSecond.RemoveAll(this);
        Timer->OnUniverseSecond.AddUObject(this, &UMissionBriefingDlg::HandleUniverseSecondTick);
        Timer->OnUniverseMinute.RemoveAll(this);
        Timer->OnUniverseMinute.AddUObject(this, &UMissionBriefingDlg::HandleUniverseMinuteTick);
        Timer->OnCampaignTPlusChanged.RemoveAll(this);
        Timer->OnCampaignTPlusChanged.AddUObject(this, &UMissionBriefingDlg::HandleCampaignTPlusChanged);

        const uint64 Now = Timer->GetUniverseTimeSeconds();
        HandleUniverseSecondTick(Now);

        if (SSWInstance->CampaignSave)
        {
            HandleCampaignTPlusChanged(Now, SSWInstance->CampaignSave->GetTPlusSeconds(Now));
        }
    }
}

void UMissionBriefingDlg::HandleUniverseSecondTick(uint64 UniverseSecondsNow)
{
    USSWGameInstance* GI = Cast<USSWGameInstance>(GetGameInstance());
    if (!GI) return;

    UTimerSubsystem* Timer = GI->GetSubsystem<UTimerSubsystem>();
    if (!Timer) return;

    if (GameTimeText)
    {
        GameTimeText->SetText(
            FText::FromString(Timer->GetUniverseDateTimeString())
        );
    }
}

void UMissionBriefingDlg::HandleUniverseMinuteTick(uint64 UniverseSecondsNow)
{
    USSWGameInstance* GI = Cast<USSWGameInstance>(GetGameInstance());
    if (!GI) return;
}

void UMissionBriefingDlg::HandleCampaignTPlusChanged(uint64 UniverseSecondsNow, uint64 TPlusSeconds)
{
    if (!MissionTPlusText) return;
}
void UMissionBriefingDlg::UpdateFighterRadioInput()
{
    APlayerController* PC=GetOwningPlayer();
    ULocalPlayer* LP=PC?PC->GetLocalPlayer():nullptr;
    auto* Input=LP?LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>():nullptr;
    if (!Input || !RadioChoiceContext) return;
    if (FighterHUDDetails.IsValid() && FighterHUDDetails->IsRadioOpen())
    {
        if (!Input->HasMappingContext(RadioChoiceContext.Get())) { StarshatterInputBindings::RegisterContext(RadioChoiceContext.Get()); Input->AddMappingContext(RadioChoiceContext.Get(),1100); }
    }
    else Input->RemoveMappingContext(RadioChoiceContext.Get());
}
void UMissionBriefingDlg::ToggleFlightCameraPanel()
{
    if (!CanOpenCameraAndRadio() || !FighterHUDDetails || !MissionCameraRig) return;
    bFighterHUDVisible = true;
    FighterHUDDetails->ToggleCameraPanel(MissionCameraRig);
    if (FighterHUDDetails->IsCameraPanelOpen()) CloseContactsPopup();
    UpdateFighterRadioInput();
}

void UMissionBriefingDlg::ToggleFighterRadio()
{
    if (!CanOpenCameraAndRadio() || !FighterHUDDetails) return;
    if (LastRadioInputFrame == GFrameCounter) return;
    LastRadioInputFrame = GFrameCounter;
    bFighterHUDVisible=true;
    FighterHUDDetails->ToggleRadio();
    if (FighterHUDDetails->IsRadioOpen()) CloseContactsPopup();
    UpdateFighterRadioInput();
}

bool UMissionBriefingDlg::HandleContactsRadioKey(const FKey& Key)
{
    if (!RadioMenuAction || !AutoNavInputContext || !RadioMenuAction->Triggers.IsEmpty() ||
        !RadioMenuAction->Modifiers.IsEmpty()) return false;

    for (const FEnhancedActionKeyMapping& Mapping : AutoNavInputContext->GetMappings())
    {
        if (Mapping.Action.Get() == RadioMenuAction.Get() && Mapping.Key == Key &&
            Mapping.Triggers.IsEmpty() && Mapping.Modifiers.IsEmpty())
        {
            ToggleFighterRadio();
            return FighterHUDDetails.IsValid() && FighterHUDDetails->IsRadioOpen();
        }
    }
    return false;
}
void UMissionBriefingDlg::ToggleTravelSpeedMenu()
{
    RadioView::Message("Travel acceleration is disabled. Universe time is server controlled.");
}

void UMissionBriefingDlg::ResetTravelSpeed()
{
    if (auto* GI = GetGameInstance())
        if (auto* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>()) Runtime->SetTimeCompression(1);
    if (FighterHUDDetails.IsValid() && FighterHUDDetails->IsTravelSpeedOpen()) FighterHUDDetails->CloseRadio();
    UpdateFighterRadioInput();
}

void UMissionBriefingDlg::SelectFighterRadio(int32 Number)
{
    if (FighterHUDDetails.IsValid() && FighterHUDDetails->IsCameraPanelOpen())
    {
        if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
        if (const TOptional<int32> Command = FighterHUDDetails->SelectCameraPanel(Number))
            ExecuteMissionCameraCommand(*Command);
        UpdateFighterRadioInput();
        return;
    }
    if (FighterHUDDetails.IsValid() && FighterHUDDetails->IsTravelSpeedOpen())
    {
        constexpr uint32 Rates[] = {1, 2, 5, 10, 20};
        if (Number < 0 || Number > UE_ARRAY_COUNT(Rates)) return;
        if (Number > 0)
        {
            auto* GI = GetGameInstance();
            auto* Runtime = GI ? GI->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
            if (!Runtime) return;
            Sim* Simulation = Sim::GetSim();
            if (Number > 1 && USSWRuntimeSubsystem::HasTravelThreats(Simulation ? Simulation->GetPlayerShip() : nullptr))
            {
                Runtime->SetTimeCompression(1);
                return;
            }
            Runtime->SetTimeCompression(Rates[Number - 1]);
            if (Runtime->GetTimeCompression() != Rates[Number - 1])
            {
                RadioView::Message("Travel speed unavailable. Engage Auto Nav or Auto Track in clear cruise.");
                return;
            }
            ClearMissionRotationInput();
        }
        FighterHUDDetails->CloseRadio();
        UpdateFighterRadioInput();
        return;
    }
    if (CanOpenFlightPanel() && bFighterHUDVisible && FighterHUDDetails.IsValid()) FighterHUDDetails->RadioSelect(Number);
    UpdateFighterRadioInput();
}
void UMissionBriefingDlg::SelectFighterRadio0() { SelectFighterRadio(0); }
void UMissionBriefingDlg::SelectFighterRadio1() { SelectFighterRadio(1); }
void UMissionBriefingDlg::SelectFighterRadio2() { SelectFighterRadio(2); }
void UMissionBriefingDlg::SelectFighterRadio3() { SelectFighterRadio(3); }
void UMissionBriefingDlg::SelectFighterRadio4() { SelectFighterRadio(4); }
void UMissionBriefingDlg::SelectFighterRadio5() { SelectFighterRadio(5); }
void UMissionBriefingDlg::SelectFighterRadio6() { SelectFighterRadio(6); }
void UMissionBriefingDlg::SelectFighterRadio7() { SelectFighterRadio(7); }
void UMissionBriefingDlg::SelectFighterRadio8() { SelectFighterRadio(8); }
void UMissionBriefingDlg::SelectFighterRadio9() { SelectFighterRadio(9); }

void UMissionBriefingDlg::ToggleMissionGear()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* S=Sim::GetSim();
    Ship* P=S?S->GetPlayerShip():nullptr;
    SimRegion* R=S?S->GetActiveRegion():nullptr;
    if (!P || !R || !R->GetShips().contains(P) || P->IsDead() || P->IsDying()) return;
    LandingGear* Gear=P->GetGear();
    if (!Gear) { UE_LOG(LogTemp,Warning,TEXT("[GearInput] Player has no authored landing gear.")); return; }
    const int32 Before=int32(Gear->GetState());
    P->ToggleGear();
    UE_LOG(LogTemp,Display,TEXT("[GearInput] Ship='%hs' State=%d -> %d (0 UP, 1 LOWERING, 2 DOWN, 3 RAISING)"),
        P->GetName(),Before,int32(Gear->GetState()));
}


void UMissionBriefingDlg::OnMissionThrottleStep(const FInputActionValue& Value)
{
    const float Axis = Value.Get<float>();
    if (!FMath::IsFinite(Axis) || FMath::Abs(Axis) < 0.1f) return;
    ApplyMissionThrottle(Axis > 0.0f ? 5.0 : -5.0, true);
}

void UMissionBriefingDlg::OnMissionThrottleZero()
{
    ApplyMissionThrottle(0.0, false);
}

void UMissionBriefingDlg::OnMissionThrottleFull()
{
    ApplyMissionThrottle(100.0, false);
}

void UMissionBriefingDlg::ApplyMissionThrottle(double Amount, bool bRelative)
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation = Sim::GetSim();
    Ship* PlayerShip = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!PlayerShip || !Region || !Region->GetShips().contains(PlayerShip) ||
        PlayerShip->IsDead() || PlayerShip->IsDying()) return;

    // Accumulate against the request so rapid presses survive engine spool-up.
    const double Requested = FMath::Clamp(
        bRelative ? PlayerShip->GetThrottleRequest() + Amount : Amount, 0.0, 100.0);
    PlayerShip->SetManualThrottle(Requested);
    if (!bRelative && Amount==0.0) PlayerShip->StopManualFlight();
    UE_LOG(LogTemp, Display, TEXT("[ThrottleInput] Requested=%.0f%% Actual=%.1f%%"),
        Requested, PlayerShip->GetThrottle());
}


void UMissionBriefingDlg::ToggleMouseSteering()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    USSWMouseFlightModifier::bMouseSteeringEnabled = !USSWMouseFlightModifier::bMouseSteeringEnabled;
    if (!USSWMouseFlightModifier::bMouseSteeringEnabled) ClearMissionRotationInput();
    RadioView::Message(USSWMouseFlightModifier::bMouseSteeringEnabled ? "Mouse steering on" : "Mouse steering off");
}

void UMissionBriefingDlg::ApplyMissionRotation(int32 Axis, float Value)
{
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player)) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused())
    { Player->ClearManualRotationInput(); return; }
    APlayerController* PC = GetOwningPlayer();
    if (PC && (StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift"))))
    {
        Player->SetManualRotationAxis(Axis, 0.0f);
        return;
    }
    Player->SetManualRotationAxis(Axis, Value);
}

void UMissionBriefingDlg::ClearMissionRotationInput()
{
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (Player && Region && Region->GetShips().contains(Player)) Player->ClearManualRotationInput();
}

void UMissionBriefingDlg::OnMissionPitch(const FInputActionValue& Value) { ApplyMissionRotation(0, Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionPitch() { ApplyMissionRotation(0, 0.0f); }

void UMissionBriefingDlg::OnMissionYaw(const FInputActionValue& Value) { ApplyMissionRotation(1, Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionYaw() { ApplyMissionRotation(1, 0.0f); }

void UMissionBriefingDlg::OnMissionRoll(const FInputActionValue& Value) { ApplyMissionRotation(2, Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionRoll() { ApplyMissionRotation(2, 0.0f); }


void UMissionBriefingDlg::OnMissionShieldsUp() { ApplyMissionShields(1); }
void UMissionBriefingDlg::OnMissionShieldsDown() { ApplyMissionShields(-1); }
void UMissionBriefingDlg::OnMissionShieldsFull() { ApplyMissionShields(2); }
void UMissionBriefingDlg::OnMissionShieldsZero() { ApplyMissionShields(-2); }

void UMissionBriefingDlg::ApplyMissionShields(int32 Command)
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    // Plain S/X can also fire while the Shift chord is active; give full/zero priority.
    if (APlayerController* PC = GetOwningPlayer())
    {
        if (StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift")))
        {
            if (Command == 1) Command = 2;
            if (Command == -1) Command = -2;
        }
    }
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player) || Player->IsDead() || Player->IsDying()) return;
    Shield* Shields = Player->GetShield();
    if (!Shields) return;
    // Match legacy ShipCtrl: step from the current power level, not shield health.
    const double Level = Shields->GetPowerLevel();
    double Requested = 0.0;
    if (Command == 2) Requested = 100.0;
    else if (Command == -2) Requested = 0.0;
    else if (Command > 0)
        Requested = Level < 25.0 ? 25.0 : Level < 50.0 ? 50.0 : Level < 75.0 ? 75.0 : 100.0;
    else
        Requested = Level > 75.0 ? 75.0 : Level > 50.0 ? 50.0 : Level > 25.0 ? 25.0 : 0.0;
    Shields->SetPowerLevel(Requested);
    HUDSounds::PlaySound(HUDSounds::SND_SHIELD_LEVEL);
    UE_LOG(LogTemp, Display, TEXT("[ShieldInput] Requested=%.0f%% Current=%.1f%%"), Requested, Level);
}

void UMissionBriefingDlg::ApplyMissionTranslation(int32 Axis, float Value)
{
    Sim* Simulation=Sim::GetSim();
    Ship* Player=Simulation?Simulation->GetPlayerShip():nullptr;
    SimRegion* Region=Simulation?Simulation->GetActiveRegion():nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player)) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused())
    { Player->ClearManualRotationInput(); return; }
    Player->SetManualTranslationAxis(Axis, Value);
}

void UMissionBriefingDlg::ApplyMissionAugmenter(bool Enabled)
{
    Sim* Simulation=Sim::GetSim();
    Ship* Player=Simulation?Simulation->GetPlayerShip():nullptr;
    SimRegion* Region=Simulation?Simulation->GetActiveRegion():nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player)) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused())
    { Player->ClearManualRotationInput(); return; }
    // Polling an unpressed key every frame must not cancel NavAI's
    // boost request between the steering and drive integration steps.
    // A positive pilot command still takes over via SetManualAugmenter.
    if (!Enabled && (Player->IsAutoNavEngaged() || Player->IsAutoLandEngaged() || Player->IsAutoTrackEngaged()))
        return;
    const bool WasEnabled=Player->GetAugmenter();
    Player->SetManualAugmenter(Enabled);
    if(WasEnabled!=Player->GetAugmenter())
        UE_LOG(LogTemp,Display,TEXT("[AugmenterState] Ship='%hs' Held=%d Enabled=%d Throttle=%.1f Request=%.1f"),
            Player->GetName(),Enabled,Player->GetAugmenter(),Player->GetThrottle(),Player->GetThrottleRequest());
}

void UMissionBriefingDlg::OnMissionStrafe(const FInputActionValue& Value) { ApplyMissionTranslation(0,Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionStrafe() { ApplyMissionTranslation(0,0); }

void UMissionBriefingDlg::OnMissionForwardThrust(const FInputActionValue& Value) { ApplyMissionTranslation(1,Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionForwardThrust() { ApplyMissionTranslation(1,0); }

void UMissionBriefingDlg::OnMissionVerticalThrust(const FInputActionValue& Value) { ApplyMissionTranslation(2,Value.Get<float>()); }
void UMissionBriefingDlg::ReleaseMissionVerticalThrust() { ApplyMissionTranslation(2,0); }

void UMissionBriefingDlg::OnMissionAugmenter()
{
    APlayerController* PC = GetOwningPlayer();
    const bool Shift = PC && (StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift")));
    ApplyMissionAugmenter(!Shift);
}
void UMissionBriefingDlg::ReleaseMissionAugmenter() { ApplyMissionAugmenter(false); }


void UMissionBriefingDlg::ToggleMissionCameraView()
{
    OnMissionCameraCommand(FInputActionValue(true), 7);
}

bool UMissionBriefingDlg::UpdateOrionReadyingRoom(APlayerController& PC, Ship& Player)
{
    Ship* Carrier = Player.GetCarrier();
    const auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    FTransform Mezzanine;
    const FlightDeck* LaunchDeck = Player.GetDock();
    SimRegion* Region = Player.GetRegion();
    // Trainer interiors use the same character-scale streaming and boarding handoff as ground bases.
    const bool bTrainer = Carrier && TrainingCarrier::HasThroughDeck(*Carrier);
    const bool bGroundBase = MissionPtr && !MissionPtr->IsFreeFlight() &&
        GetWorld()->GetNetMode() == NM_Standalone && Region && (bTrainer || Region->GetTerrain()) &&
        Carrier && Carrier->GetRegion() == Region;
    const bool bCarrierBoarding = Orion &&
        (MissionPtr && (MissionPtr->IsFreeFlight() || Orion->IsAwaitingFighterBoarding(Player))) &&
        Orion->ResolveReadyRoomSpawn(Mezzanine);
    if (!LaunchDeck || !LaunchDeck->IsLaunchDeck() || Player.GetFlightPhase() >= EOPSMode::LOCKED ||
        (!bCarrierBoarding && (!bGroundBase || bGroundBriefingReleased)))
    {
        // An airborne start has a radio briefing but no room. Repeated teardown
        // would remove its captions and stop the recording on the next camera frame.
        if (OrionReadyingPawn.IsValid() || OrionBriefingRoom || OrionStarboardBriefingRoom ||
            bGroundBriefingRoom || bOrionBriefingStarted || bSuspendedReadyingFlightInput ||
            !OrionReadyingCrew.IsEmpty() || PreviousReadyingPawn.IsValid())
            CloseOrionReadyingRoom();
        return false;
    }

    if (OrionReadyingPawn.IsValid())
    {
        if (bGroundBriefingRoom && PC.GetPawn() == OrionReadyingPawn.Get() &&
            PC.GetViewTarget() != OrionReadyingPawn.Get())
            PC.SetViewTarget(OrionReadyingPawn.Get());

        if (bOrionBriefingPlaying && OrionBriefingPlayer.IsValid())
            if (UCameraComponent* Camera = OrionBriefingPlayer->GetActiveCameraComponent())
            {
                auto& Look = Camera->PostProcessSettings;
                if (Camera->PostProcessBlendWeight != 1.f || !Look.bOverride_AutoExposureBias ||
                    Look.AutoExposureBias != SSWColorGrade::OrionCameraExposureBias)
                {
                    Camera->PostProcessBlendWeight = 1.f;
                    Look.bOverride_AutoExposureBias = true;
                    Look.AutoExposureBias = SSWColorGrade::OrionCameraExposureBias;
                    SSWColorGrade::ApplyOrionInterior(Look);
                }
            }
        if (bOrionBriefingPlaying && OrionCaptionPages.IsEmpty() &&
            (!OrionBriefingPlayer.IsValid() || !OrionBriefingPlayer->IsPlaying()))
        {
            bOrionBriefingPlaying = false;
            if (auto* Walker = Cast<AStarshatterWarsCharacter>(OrionReadyingPawn.Get()))
            {
                Walker->EndPoseAction();
                Walker->EnableInput(&PC);
            }
        }
        if (!bOrionBriefingStarted && !MissionPtr->IsFreeFlight() && OrionBriefingSeat.IsValid())
        {
            auto* Walker = Cast<AStarshatterWarsCharacter>(OrionReadyingPawn.Get());
            if (Walker && Walker->GetActivePoseAction().IsNone() &&
                FVector::DistSquared(Walker->GetActorLocation(), OrionBriefingSeat->GetActorLocation()) < FMath::Square(220.0))
                StartOrionBriefing(PC, *Walker);
        }
        return PC.GetPawn() == OrionReadyingPawn.Get();
    }

    // Ground flight is still presented at one unit per metre. The preflight
    // interior streams separately at character scale until the cockpit handoff.
    const bool bRightBay = bTrainer && LaunchDeck->GetIndex()==1;
    const double Beam = bTrainer && TrainingCarrier::IsMarakan(*Carrier) ? 2. : 1.;
    const auto TrainerRoom=[Beam](bool Starboard)
    {
        return FTransform(FVector(8700.*Beam,(Starboard ? -1. : 1.)*(13600.*Beam+1200.),180000.));
    };
    const FTransform BriefingOrigin = bTrainer ? TrainerRoom(bRightBay) : bGroundBase
        ? FTransform(FVector(0., 0., 180000.))
        : Orion->GetSquadronBriefingRoomTransform();
    if (OrionBriefingRoom && !OrionBriefingOrigin.EqualsNoScale(BriefingOrigin, 0.01))
    {
        // The carrier can turn while the room instances are loading.
        OrionBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
        OrionBriefingRoom = nullptr;
        if (OrionStarboardBriefingRoom)
        {
            OrionStarboardBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
            OrionStarboardBriefingRoom = nullptr;
        }
        bAttemptedOrionBriefing = false;
    }

    if (!bAttemptedOrionBriefing)
    {
        bAttemptedOrionBriefing = true;
        OrionBriefingOrigin = BriefingOrigin;
        bool bLoaded = false;
        OrionBriefingRoom = ULevelStreamingDynamic::LoadLevelInstance(GetWorld(),
            bRightBay ? TEXT("/Game/ThirdPerson/Maps/Rooms/OrionD12SquadronBriefingStarboard") :
                TEXT("/Game/ThirdPerson/Maps/Rooms/OrionD12SquadronBriefing"),
            OrionBriefingOrigin.GetLocation(), OrionBriefingOrigin.Rotator(), bLoaded);
        if (bLoaded && (Orion || bTrainer))
        {
            const FTransform StarboardOrigin = bTrainer ? TrainerRoom(!bRightBay) : Orion->GetSquadronBriefingRoomTransform(true);
            bool bStarboardLoaded = false;
            OrionStarboardBriefingRoom = ULevelStreamingDynamic::LoadLevelInstance(GetWorld(),
                bRightBay ? TEXT("/Game/ThirdPerson/Maps/Rooms/OrionD12SquadronBriefing") :
                    TEXT("/Game/ThirdPerson/Maps/Rooms/OrionD12SquadronBriefingStarboard"),
                StarboardOrigin.GetLocation(), StarboardOrigin.Rotator(), bStarboardLoaded);
        }
        OrionBriefingLoadDeadline = GetWorld()->GetTimeSeconds() + 30.0;
    }

    ALevelSequenceActor* Briefing = nullptr;
    AActor* Seat = nullptr;
    if (OrionBriefingRoom)
    {
        if (!OrionBriefingRoom->IsLevelVisible() && GetWorld()->GetTimeSeconds() < OrionBriefingLoadDeadline)
            return true;

        if (ULevel* RoomLevel = OrionBriefingRoom->IsLevelVisible() ? OrionBriefingRoom->GetLoadedLevel() : nullptr)
        {
            for (AActor* Actor : RoomLevel->Actors)
            {
                if (!IsValid(Actor))
                    continue;
                if (Actor->ActorHasTag(TEXT("Briefing.PlayerSeat")))
                    Seat = Actor;
                if (auto* Terminal = Cast<AOrionReadyRoomTerminal>(Actor))
                {
                    if (Terminal->bDisplayOnly)
                    {
                        Terminal->DisplayRange = 0.f;
                        if (auto* Screen = Terminal->FindComponentByClass<UWidgetComponent>())
                        {
                            Screen->SetTintColorAndOpacity(FLinearColor(4.f, 4.f, 4.f, 1.f));
                            Screen->SetBackgroundColor(FLinearColor(.014f, .025f, .04f, 1.f));
                            Screen->SetRedrawTime(0.f);
                        }
                    }
                    Terminal->UpdateLiveDisplay(&Player);
                }
                if (auto* Fixture = Actor->FindComponentByClass<UPointLightComponent>())
                {
                    Fixture->SetIntensity(FMath::Min(Fixture->Intensity, 265.f));
                    Fixture->SetSpecularScale(.25f);
                }
                if (auto* Sequence = Cast<ALevelSequenceActor>(Actor))
                    Briefing = Sequence;
            }
        }
        if (!Seat || !Briefing || !Briefing->GetSequencePlayer())
        {
            OrionBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
            OrionBriefingRoom = nullptr;
            Seat = nullptr;
            Briefing = nullptr;
        }
    }

    static const TSoftClassPtr<AStarshatterWarsCharacter> CharacterAsset(
        FSoftObjectPath(TEXT("/Game/ThirdPerson/Blueprints/BP_ThirdPersonCharacter.BP_ThirdPersonCharacter_C")));
    UClass* CharacterClass = CharacterAsset.LoadSynchronous();
    const auto* Defaults = CharacterClass ? CharacterClass->GetDefaultObject<AStarshatterWarsCharacter>() : nullptr;
    if (!Defaults)
        return false;

    FVector SpawnLocation = Seat ? Seat->GetActorTransform().TransformPosition(
        FVector(0.0, 75.0, Defaults->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()))
        : Mezzanine.GetLocation();
    FRotator SpawnRotation = Seat ? Seat->GetActorRotation() : Mezzanine.Rotator();

    if (bGroundBase && (!Seat || !Briefing || !OrionBriefingRoom))
    {
        // A missing staged room must leave an otherwise flyable sortie accessible.
        bGroundBriefingReleased = true;
        CloseOrionReadyingRoom();
        return false;
    }

    AOrionBedActor* Bed = Orion ? Orion->ResolvePlayerBerthBed() : nullptr;
    const auto* Capsule = Defaults->GetCapsuleComponent();
    bool bRestoredWalkPosition = false;
    FRotator RestoredViewRotation = FRotator::ZeroRotator;
    if (Orion)
    if (auto* Players = GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>())
    {
        const auto& Profile = Players->GetPlayerInfo();
        const FName ShipName(UTF8_TO_TCHAR(Carrier->GetObserverName()));
        if (!Profile.OrionSavedWalkShip.IsNone() && Profile.OrionSavedWalkShip == ShipName
            && !Profile.OrionSavedWalkPosition.ContainsNaN() && !Profile.OrionSavedWalkFacing.ContainsNaN())
        {
            const FTransform ShipTransform = Orion->GetActorTransform();
            const FVector Saved = ShipTransform.TransformPositionNoScale(Profile.OrionSavedWalkPosition);
            const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
            const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), HalfHeight);
            const FVector Feet = Saved - FVector::UpVector * HalfHeight;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionRestoreWalk), false);
            FHitResult Floor;
            if (GetWorld()->LineTraceSingleByChannel(Floor, Feet + FVector::UpVector * 16.0,
                    Feet - FVector::UpVector * 25.0, ECC_Pawn, Query)
                && Orion->IsFixedWalkSurface(Floor.GetActor()) && Floor.ImpactNormal.Z >= 0.7)
            {
                const FVector Standing(Saved.X, Saved.Y, Floor.ImpactPoint.Z + HalfHeight + 3.0);
                if (!GetWorld()->OverlapBlockingTestByChannel(Standing, FQuat::Identity, ECC_Pawn, Shape, Query))
                {
                    SpawnLocation = Standing;
                    RestoredViewRotation = ShipTransform.TransformRotation(Profile.OrionSavedWalkFacing.Quaternion()).Rotator();
                    SpawnRotation = FRotator(0.0, RestoredViewRotation.Yaw, 0.0);
                    bRestoredWalkPosition = true;
                }
            }
        }
    }

    bool bStartInBed = false;
    if (!bRestoredWalkPosition && Bed)
    {
        const FTransform Anchor = Bed->GetActorTransform();
        const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
        const FCollisionShape Shape = FCollisionShape::MakeCapsule(Capsule->GetScaledCapsuleRadius(), HalfHeight);
        FCollisionQueryParams Query(SCENE_QUERY_STAT(OrionWakeUp), true);
        for (const FVector& Offset : {FVector(0, 125, 0), FVector(0, -125, 0),
                                      FVector(145, 0, 0), FVector(-145, 0, 0)})
        {
            const FVector Point = Anchor.TransformPositionNoScale(Offset);
            FHitResult Floor;
            if (!GetWorld()->LineTraceSingleByChannel(Floor, Point, Point - FVector(0, 0, 175), ECC_Pawn, Query)
                || Floor.ImpactNormal.Z < 0.7)
                continue;
            const FVector Standing = Floor.ImpactPoint + FVector(0, 0, HalfHeight + 3);
            if (GetWorld()->OverlapBlockingTestByChannel(Standing, FQuat::Identity, ECC_Pawn, Shape, Query))
                continue;
            SpawnLocation = Standing;
            SpawnRotation = (Anchor.GetLocation() - Standing).GetSafeNormal2D().Rotation();
            bStartInBed = true;
            break;
        }
    }
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButDontSpawnIfColliding;
    auto* Character = GetWorld()->SpawnActor<AStarshatterWarsCharacter>(CharacterClass, SpawnLocation, SpawnRotation, Spawn);
    if (!Character)
    {
        if (OrionBriefingRoom)
        {
            OrionBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
            OrionBriefingRoom = nullptr;
        }
        return false;
    }

    Character->Tags.AddUnique(TEXT("OrionReadyingPawn"));
    bGroundBriefingRoom = bGroundBase;
    if (bGroundBriefingRoom)
        Character->Tags.AddUnique(TEXT("GroundBriefing"));
    Character->ConfigureOrionWalkCamera();
    Character->RestoreOrionPilotOutfit();

    for (const FSortieRow& Row : ReadOrionSortieBoard(*Carrier, GetGameInstance()))
    {
        if (Row.bPlayer)
        {
            const FText PilotName = FText::FromString(Row.Pilot);
            const FText Rank = FText::FromString(Row.Rank);
            Character->SetOrionPilotInsignia(PilotName, Rank, FName(*Row.Squadron));
            if (AActor* Cabin = Bed ? Bed->GetAttachParentActor() : nullptr)
            {
                TArray<AActor*> CabinActors;
                Cabin->GetAttachedActors(CabinActors);
                for (AActor* Actor : CabinActors)
                    if (auto* Door = Cast<AOrionCabinetDoorActor>(Actor); Door && Door->IsWardrobe())
                        Door->SetWardrobeIdentity(PilotName, Rank, FText::FromString(Row.Squadron));
            }
            break;
        }
    }

    PreviousReadyingPawn = PC.GetPawn();
    OrionReadyingPawn = Character;
    PC.Possess(Character);
    if (PC.GetPawn() != Character)
    {
        CloseOrionReadyingRoom();
        return false;
    }

    Character->RestoreOrionCarryItem();
    // Leave free-mode wardrobe choices and the saved profile alone.
    if (Orion && !bStartInBed && MissionPtr && !MissionPtr->IsFreeFlight() &&
        Orion->IsAwaitingFighterBoarding(Player))
    {
        if (Character->SetOrionWardrobeHelmet(true))
            UE_LOG(LogTemp, Display, TEXT("Orion sortie pilot helmet worn"));
    }
    if (Orion)
        Orion->SpawnReadyingCrew(*CharacterClass, OrionReadyingCrew);
    if (bRestoredWalkPosition)
        Character->RestoreOrionStandingView(RestoredViewRotation);
    else
        PC.SetControlRotation(SpawnRotation);
    PC.SetViewTarget(Character);
    OrionBriefingSeat = Seat;
    OrionBriefingSequence = Briefing;
    if (bStartInBed)
        Character->BeginPoseAction(TEXT("Sleep"), Bed->PoseAnimation, Bed->GetActorTransform(), false,
                                   Bed->PoseAnimation->GetPlayLength());
    else if (!bRestoredWalkPosition && Briefing && Seat && !MissionPtr->IsFreeFlight())
        StartOrionBriefing(PC, *Character);
    if (auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC.GetLocalPlayer()))
    {
        if (bAddedMissionMenuContext && MissionMenuContext) Input->RemoveMappingContext(MissionMenuContext.Get());
        if (bAddedFighterInputContext && FighterInputContext) Input->RemoveMappingContext(FighterInputContext.Get());
        bSuspendedReadyingFlightInput = true;
    }
    if (MissionCameraRig) MissionCameraRig->RestoreVisibility(&PC);
    ClearMissionRotationInput();
    FInputModeGameAndUI Input;
    if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
        Input.SetWidgetToFocus(Viewport->GetGameViewportWidget());
    Input.SetHideCursorDuringCapture(false);
    PC.SetInputMode(Input);
    PC.bShowMouseCursor = true;
    return true;
}

namespace
{
    void PlayBriefingLipSync(ANpcPilotCharacter& Presenter, UAudioComponent& Audio,
        const FString& Speaker, const FString& RecordingPath)
    {
        const FString Name = FPackageName::GetShortName(FSoftObjectPath(RecordingPath).GetLongPackageName()) + TEXT("_Face");
        const FString Package = TEXT("/Game/Audio/MissionLipSync/") + Speaker + TEXT("/") + Name;
        if (!FPackageName::DoesPackageExist(Package)) return;
        auto* Performance = LoadObject<UAnimSequence>(nullptr, *(Package + TEXT(".") + Name));
        if (!Performance) return;

        TArray<USkeletalMeshComponent*> Parts;
        Presenter.GetComponents<USkeletalMeshComponent>(Parts, true);
        for (USkeletalMeshComponent* Face : Parts)
        {
            const auto* Mesh = Face->GetSkeletalMeshAsset();
            if (!Mesh || !Mesh->GetName().EndsWith(TEXT("_FaceMesh")) ||
                Mesh->GetSkeleton() != Performance->GetSkeleton())
                continue;
            const auto OriginalMode = Face->GetAnimationMode();
            Audio.OnAudioFinishedNative.AddWeakLambda(Face, [Face, OriginalMode](UAudioComponent*)
            {
                Face->SetAnimationMode(OriginalMode);
            });
            Face->PlayAnimation(Performance, false);
            UE_LOG(LogTemp, Display, TEXT("[MissionBriefing] Playing facial animation %s"), *Package);
            break;
        }
    }

    FString PopulateOrionMissionBriefing(ULevel& Room, Ship& PlayerShip, AStarshatterWarsCharacter& PlayerCharacter,
        const Mission& BriefingMission, bool bTraining, ANpcPilotCharacter*& Presenter)
    {
        SimElement* Flight = PlayerShip.GetElement();
        FString SpeakerPreset;

        AActor* Podium = nullptr;
        TArray<AActor*> Seats;
        for (AActor* Marker : Room.Actors)
        {
            if (!IsValid(Marker))
                continue;
            if (Marker->ActorHasTag(TEXT("Briefing.MissionPodium")))
                Podium = Marker;
            else if (Marker->ActorHasTag(TEXT("Briefing.MissionSeat")))
                Seats.Add(Marker);
        }
        Seats.Sort([](const AActor& A, const AActor& B)
        {
            return A.GetFName().LexicalLess(B.GetFName());
        });

        static const TSoftObjectPtr<UAnimSequence> Seated(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Animation/MH_MM_Orion_SittingTalking.MH_MM_Orion_SittingTalking")));
        static const TSoftObjectPtr<UAnimSequence> Standing(FSoftObjectPath(
            TEXT("/Game/OrionWardrobe/Animation/MH_MM_Idle.MH_MM_Idle")));
        UWorld* World = Room.GetWorld();
        const FString RecordedPresenter = BriefingMission.GetRadioBriefingSpeaker();
        const auto SpawnPresenter = [World, &Room, &SpeakerPreset, &Presenter, &BriefingMission, &RecordedPresenter, &PlayerShip](
                AActor* Anchor, FName Callsign, bool bAtPodium)
        {
            auto CharacterClass = ResolveOrionNpcPilotCharacter(Callsign);
            FString Preset = CharacterClass.ToSoftObjectPath().GetAssetName();
            if (!(Preset.RemoveFromStart(TEXT("BP_MH_OrionPilot_")) && Preset.RemoveFromEnd(TEXT("_C"))))
                Preset.Reset();
            if (bAtPodium && !RecordedPresenter.IsEmpty() && BriefingMission.GetBriefingVoiceOverAsset(Preset).IsEmpty())
            {
                const FName RecordedCallsign = ResolveOrionNpcPilotCallsignForPresenter(RecordedPresenter);
                if (!RecordedCallsign.IsNone())
                {
                    Callsign = RecordedCallsign;
                    CharacterClass = ResolveOrionNpcPilotCharacter(Callsign);
                    Preset = RecordedPresenter;
                }
            }
            UClass* PilotClass = CharacterClass.LoadSynchronous();
            if (!World || !Anchor || !PilotClass)
                return false;
            FActorSpawnParameters Params;
            Params.OverrideLevel = &Room;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Params.bDeferConstruction = true;
            const FTransform Transform = Anchor->GetActorTransform();
            auto* Pilot = World->SpawnActor<ANpcPilotCharacter>(PilotClass, Transform, Params);
            if (!Pilot)
                return false;
            Pilot->Callsign = Callsign;
            // Set before FinishSpawning so BeginPlay can choose helmet-free clothing.
            if (bAtPodium)
            {
                Pilot->Tags.AddUnique(TEXT("Briefing.Presenter"));
                if (PlayerShip.GetIFF()==2) Pilot->Tags.AddUnique(TEXT("Briefing.Marakan"));
            }
            Pilot->PresentationAnimation = (bAtPodium ? Standing : Seated).LoadSynchronous();
            Pilot->AutoPossessAI = EAutoPossessAI::Disabled;
            Pilot->SetActorEnableCollision(false);
            Pilot->GetCharacterMovement()->GravityScale = 0.f;
            Pilot->FinishSpawning(Transform);
            if (bAtPodium)
            {
                Presenter = Pilot;
                SpeakerPreset = MoveTemp(Preset);
            }
            return true;
        };

        if (bTraining)
            SpawnPresenter(Podium, TEXT("Harbor"), true);

        int32 NextSeat = 0;
        for (int32 Index = 0; Flight && !Flight->IsSquadron() && Index < Flight->GetNumShips(); ++Index)
        {
            Ship* Member = Flight->GetShip(Index);
            if (!Member || Member == &PlayerShip || Member->IsDead() || Member->IsDying())
                continue;
            const bool bAtPodium = !bTraining && Index == 0;
            AActor* Anchor = bAtPodium ? Podium : Seats.IsValidIndex(NextSeat) ? Seats[NextSeat++] : nullptr;
            const FName Callsign = ResolveOrionNpcPilotCallsign(*Member, PlayerCharacter.GetGameInstance());
            if (!bTraining || Callsign != TEXT("Harbor"))
                SpawnPresenter(Anchor, Callsign, bAtPodium);
        }

        if (!bTraining && Podium && Flight && !Flight->IsSquadron() && Flight->GetShip(0) == &PlayerShip)
        {
            const FVector Stand = Podium->GetActorLocation() +
                FVector(0, 0, PlayerCharacter.GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
            PlayerCharacter.SetActorLocationAndRotation(Stand, Podium->GetActorRotation(), false, nullptr,
                ETeleportType::TeleportPhysics);
        }
        else if (!Presenter && !RecordedPresenter.IsEmpty())
            SpawnPresenter(Podium, NAME_None, true);
        return SpeakerPreset;
    }
}

void UMissionBriefingDlg::StartOrionBriefing(APlayerController& PC, AStarshatterWarsCharacter& Character)
{
    auto* Briefing = OrionBriefingSequence.Get();
    const auto* Seat = OrionBriefingSeat.Get();
    auto* SequencePlayer = Briefing ? Briefing->GetSequencePlayer() : nullptr;
    if (bOrionBriefingStarted || !SequencePlayer || !Seat)
        return;
    if (MissionSceneCover.IsValid() && bBriefingWaitingForSceneReveal)
        return;
    if (!Character.IsOrionPilotDressed() && !Character.RestoreOrionPilotOutfit())
        return;

    static const TSoftObjectPtr<UAnimSequence> SeatAnimation(FSoftObjectPath(
        TEXT("/Game/ThirdPerson/Animations/Orion/SSW_A_chair_sit_01.SSW_A_chair_sit_01")));
    FTransform MeshSeat = Seat->GetActorTransform();
    MeshSeat.SetRotation((Seat->GetActorRotation() + FRotator(0.0, -90.0, 0.0)).Quaternion());
    Sim* Simulation = Sim::GetSim();
    Ship* PlayerShip = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimElement* Flight = PlayerShip ? PlayerShip->GetElement() : nullptr;
    const bool bTraining = CampaignPtr && CampaignPtr->IsTraining();
    const bool bPlayerLeads = !bTraining && Flight && Flight->GetNumShips() > 0 && Flight->GetShip(0) == PlayerShip;
    ANpcPilotCharacter* Presenter = PreparedPresenter.Get();
    FString SpeakerPreset = PreparedSpeaker;
    if (BriefingWarmupStart < 0.)
    {
        if (PlayerShip && MissionPtr && Briefing->GetLevel())
            SpeakerPreset = PopulateOrionMissionBriefing(*Briefing->GetLevel(), *PlayerShip, Character, *MissionPtr, bTraining, Presenter);
        if (SpeakerPreset.IsEmpty() && !Presenter && MissionPtr)
            SpeakerPreset = MissionPtr->GetRadioBriefingSpeaker();
    }
    // Spawn the actual cast before collecting materials. Keep camera cuts,
    // audio, captions and facial animation together after the cover fades.
    if (MissionSceneCover.IsValid())
    {
        PC.SetIgnoreMoveInput(true);
        PreparedPresenter = Presenter;
        PreparedSpeaker = SpeakerPreset;
        bBriefingWaitingForSceneReveal = true;
        BriefingWarmupStart = FPlatformTime::Seconds();
        const auto Collect = [this](AActor* Actor)
        {
            if (!IsValid(Actor) || Actor->IsHidden()) return;
            TInlineComponentArray<UPrimitiveComponent*> Parts;
            Actor->GetComponents(Parts, true);
            TArray<UMaterialInterface*> Materials;
            for (auto* Part : Parts)
            {
                if (!Part->IsVisible() || Part->bHiddenInGame) continue;
                Materials.Reset();
                Part->GetUsedMaterials(Materials);
                if (Materials.IsEmpty()) continue;
                Part->PrecachePSOs();
                if (Actor->IsA<APawn>())
                    if (auto* Mesh = Cast<UMeshComponent>(Part))
                        Mesh->PrestreamTextures(8.f, true);
                BriefingPrimitives.Add(Part);
                for (auto* Material : Materials)
                    if (Material) BriefingMaterials.Add(Material);
            }
        };
        if (ULevel* Room = Briefing->GetLevel())
            for (AActor* Actor : Room->Actors) Collect(Actor);
        Collect(&Character);
        UE_LOG(LogTemp, Display, TEXT("[OrionBriefing] Preparing %d materials before reveal"), BriefingMaterials.Num());
        return;
    }
    if (!bPlayerLeads)
        Character.BeginPoseAction(TEXT("SquadronBriefing"), SeatAnimation.LoadSynchronous(), MeshSeat, false);
    if (BriefingWarmupStart < 0. || bGroundBriefingRoom || !Briefing->bOverrideInstanceData)
    {
        auto* Data = NewObject<UDefaultLevelSequenceInstanceData>(Briefing);
        Data->TransformOrigin = OrionBriefingOrigin;
        Briefing->DefaultInstanceData = Data;
        Briefing->bOverrideInstanceData = true;
    }
    OrionBriefingPlayer = SequencePlayer;
    bOrionBriefingStarted = true;
    bOrionBriefingPlaying = true;
    Character.DisableInput(&PC);
    if (bGroundBriefingRoom)
        SequencePlayer->SetDisableCameraCuts(true);
    SequencePlayer->Play();
    ShowOrionBriefingCaptions(SpeakerPreset);
    if (Presenter && MissionPtr)
        if (UAudioComponent* Audio = OrionBriefingAudio.Get())
            PlayBriefingLipSync(*Presenter, *Audio, SpeakerPreset, MissionPtr->GetBriefingVoiceOverAsset(SpeakerPreset));
    UE_LOG(LogTemp, Display, TEXT("[OrionBriefing] Played the Deck 12 squadron sequence."));
}

void UMissionBriefingDlg::ShowOrionBriefingCaptions(const FString& SpeakerPreset)
{
    ClearOrionBriefingCaptions();
    UWorld* World = GetWorld();
    UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
    if (!Viewport || !MissionPtr)
        return;

    const FString RecordingPath = MissionPtr->GetBriefingVoiceOverAsset(SpeakerPreset);
    const bool bTemplateRecording = RecordingPath.Contains(TEXT("/VO_Template_"));
    OrionCaptionPages = MissionBriefingContent::CaptionPages(MissionText::Resolve(
        MissionPtr->GetBriefingCaptionText(!bTemplateRecording), CampaignPtr, MissionPtr->GetStart()));
    if (OrionCaptionPages.IsEmpty())
        return;

    static const FSlateRoundedBoxBrush CaptionBox(
        FLinearColor(0.01f, 0.02f, 0.04f, 0.92f), 0.f, FLinearColor(0.35f, 0.49f, 0.57f), 1.f);
    OrionBriefingCaptionOverlay = SNew(SOverlay)
        .Visibility(EVisibility::HitTestInvisible)
        + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(32, 0, 32, 56)
        [
            SNew(SBox).MaxDesiredWidth(860)
            [
                SNew(SBorder)
                .BorderImage(&CaptionBox)
                .Padding(FMargin(20, 12))
                [
                    SAssignNew(OrionBriefingCaption, STextBlock)
                    .Font(MissionUIStyle::GetCaptionFont(16))
                    .LineHeightPercentage(1.22f)
                    .ColorAndOpacity(FLinearColor::White)
                    .AutoWrapText(true)
                    .Justification(ETextJustify::Center)
                ]
            ]
        ];
    Viewport->AddViewportWidgetContent(OrionBriefingCaptionOverlay.ToSharedRef(), 1150);

    if (!RecordingPath.IsEmpty())
    {
        const TSoftObjectPtr<USoundWave> Recording{FSoftObjectPath(RecordingPath)};
        if (USoundWave* Wave = Recording.LoadSynchronous(); Wave && Wave->GetDuration() > 0.f)
            if (UAudioComponent* Audio = SSWAudioRouting::Play2D(this, Wave, EStarshatterAudioChannel::Voice))
            {
                OrionBriefingAudio = Audio;
                float TotalReadSeconds = 0.f;
                for (const FString& Page : OrionCaptionPages)
                    TotalReadSeconds += MissionBriefingContent::CaptionReadSeconds(Page);
                OrionRecordedCaptionScale = Wave->GetDuration() / TotalReadSeconds;
                OrionRecordedCaptionPages = OrionCaptionPages.Num();
                if (bTemplateRecording)
                {
                    const FString Objective = MissionText::Resolve(UTF8_TO_TCHAR(MissionPtr->GetObjective()),
                        CampaignPtr, MissionPtr->GetStart());
                    OrionCaptionPages.Append(MissionBriefingContent::CaptionPages(Objective));
                }
                AdvanceOrionBriefingCaption();
                UE_LOG(LogTemp, Display, TEXT("[MissionBriefing] Playing recorded briefing %s"), *RecordingPath);
                return;
            }
    }

    if (bTemplateRecording)
    {
        OrionCaptionPages = MissionBriefingContent::CaptionPages(
            MissionText::Resolve(MissionPtr->GetBriefingCaptionText(), CampaignPtr, MissionPtr->GetStart()));
    }
    AdvanceOrionBriefingCaption();
}

void UMissionBriefingDlg::AdvanceOrionBriefingCaption()
{
    if (!OrionCaptionPages.IsValidIndex(OrionCaptionIndex))
    {
        ClearOrionBriefingCaptions();
        return;
    }
    const FString& Page = OrionCaptionPages[OrionCaptionIndex++];
    if (OrionBriefingCaption.IsValid())
        OrionBriefingCaption->SetText(FText::FromString(Page));
    float Seconds = MissionBriefingContent::CaptionReadSeconds(Page);
    if (OrionRecordedCaptionScale > 0.f && OrionCaptionIndex <= OrionRecordedCaptionPages)
        Seconds *= OrionRecordedCaptionScale;
    GetWorld()->GetTimerManager().SetTimer(OrionCaptionTimer, this,
        &UMissionBriefingDlg::AdvanceOrionBriefingCaption, Seconds, false);
}

void UMissionBriefingDlg::ClearOrionBriefingCaptions()
{
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().ClearTimer(OrionCaptionTimer);
        if (UGameViewportClient* Viewport = World->GetGameViewport(); Viewport && OrionBriefingCaptionOverlay.IsValid())
            Viewport->RemoveViewportWidgetContent(OrionBriefingCaptionOverlay.ToSharedRef());
    }
    OrionBriefingCaptionOverlay.Reset();
    OrionBriefingCaption.Reset();
    if (UAudioComponent* Audio = OrionBriefingAudio.Get())
        Audio->Stop();
    OrionBriefingAudio.Reset();
    OrionRecordedCaptionScale = 0.f;
    OrionRecordedCaptionPages = 0;
    OrionCaptionPages.Reset();
    OrionCaptionIndex = 0;
}

bool UMissionBriefingDlg::TryLeaveGroundBriefing(AStarshatterWarsCharacter& Character, bool bExecute)
{
    Sim* Simulation = Sim::GetSim();
    Ship* Fighter = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!bGroundBriefingRoom || bOrionBriefingPlaying || !bOrionBriefingStarted ||
        OrionReadyingPawn.Get() != &Character || !Fighter || Fighter->IsDead())
        return false;

    if (bExecute)
        bGroundBriefingReleased = true;
    return true;
}

void UMissionBriefingDlg::CloseOrionReadyingRoom()
{
    bGroundBriefingRoom = false;
    ClearOrionBriefingCaptions();
    CloseOrionInformation();
    CloseOrionCabinLibrary();
    for (const TWeakObjectPtr<APawn>& Crew : OrionReadyingCrew)
        if (APawn* Walker = Crew.Get())
            Walker->Destroy();
    OrionReadyingCrew.Reset();
    if (OrionStarboardBriefingRoom)
    {
        OrionStarboardBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
        OrionStarboardBriefingRoom = nullptr;
    }
    if (auto* Sequence = OrionBriefingPlayer.Get())
        Sequence->Stop();
    OrionBriefingPlayer.Reset();
    bOrionBriefingPlaying = false;
    bAttemptedOrionBriefing = false;
    bOrionBriefingStarted = false;
    if (bBriefingWaitingForSceneReveal)
        if (auto* Owner = GetOwningPlayer())
        {
            Owner->SetIgnoreMoveInput(false);
            if (Owner->PlayerCameraManager) Owner->PlayerCameraManager->StopCameraFade();
        }
    PreparedPresenter.Reset();
    PreparedSpeaker.Reset();
    BriefingPrimitives.Reset();
    BriefingMaterials.Reset();
    BriefingTextures.Reset();
    BriefingResourceRetries.Reset();
    BriefingWarmupStart = BriefingReadySince = -1.;
    bBriefingWaitingForSceneReveal = false;
    OrionBriefingSeat.Reset();
    OrionBriefingSequence.Reset();
    if (OrionBriefingRoom)
    {
        OrionBriefingRoom->SetIsRequestingUnloadAndRemoval(true);
        OrionBriefingRoom = nullptr;
    }
    APawn* Character = OrionReadyingPawn.Get();
    OrionReadyingPawn.Reset();
    if (IsValid(Character))
    {
        if (APlayerController* PC = GetOwningPlayer(); PC && PC->GetPawn() == Character)
        {
            const auto* Walker = Cast<AStarshatterWarsCharacter>(Character);
            if (Walker && Walker->HasBoardedOrionFighter() && MissionCameraRig)
                MissionCameraRig->BeginBoardingBlend(*PC);
            PC->UnPossess();
            if (APawn* Previous = PreviousReadyingPawn.Get()) PC->Possess(Previous);
        }
        Character->Destroy();
        if (MissionCameraRig) MissionCameraRig->SetMode(FMissionCameraRig::Chase);
    }
    PreviousReadyingPawn.Reset();
    if (bSuspendedReadyingFlightInput)
    {
        bSuspendedReadyingFlightInput = false;
        if (APlayerController* PC = GetOwningPlayer())
            if (auto* Input = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer()))
            {
                if (bAddedMissionMenuContext && MissionMenuContext) Input->AddMappingContext(MissionMenuContext.Get(), 1000);
                if (bAddedFighterInputContext && FighterInputContext) Input->AddMappingContext(FighterInputContext.Get(), 1000);
            }
    }
}

void UMissionBriefingDlg::UpdateMissionTargetCamera()
{
    if (bLiveMissionStarted && MissionPtr && MissionPtr->IsTestFlight() && !bTestAgentIntroduced &&
        !MissionSceneCover.IsValid() && CanOpenFlightPanel() && FlightPanelCanvas)
    {
        if (!AgentsPopup) ToggleAgents();
        bTestAgentIntroduced = AgentsPopup != nullptr;
        if (bTestAgentIntroduced) UE_LOG(LogTemp, Display, TEXT("[Agents] Janek instructor introduction displayed"));
    }

    UWorld* World = GetWorld();
    APlayerController* PC = GetOwningPlayer();
    if (!World || !PC || !bLiveMissionStarted || bMissionCompleteHandedOff
        || !IsValid(MissionPreviewCamera)) return;
    // Docking and floating panels must not freeze the camera at its first,
    // pre-synchronization pose. Keep following the rendered parked hull too.
    if (World->IsPaused()) return;
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player) || Player->IsDead())
    {
        StationPA.Reset();
        CloseOrionReadyingRoom();
        if (MissionCameraRig)
        {
            MissionCameraRig->HideOverviewCompass();
            MissionCameraRig->RestoreVisibility(PC);
        }
        return;
    }
    const bool bWalking = UpdateOrionReadyingRoom(*PC, *Player);
    const bool bDocked = Player->GetDock() && Player->GetFlightPhase() < EOPSMode::LOCKED;
    FStationPA::Update(StationPA, *World, bDocked && PC->IsLocalController() ? Player->GetCarrier() : nullptr,
        bGroundBriefingRoom, bWalking && OrionReadyingPawn.IsValid() && PC->GetPawn()==OrionReadyingPawn.Get(),
        bOrionBriefingPlaying);
    if (bWalking)
    {
        if (MissionCameraRig)
            MissionCameraRig->HideOverviewCompass();
        return;
    }
    SyncMissionNavigationTarget();
    AShipActor* Visual = Cast<AShipActor>(MissionPlayerCameraActor.Get());
    const double Now = World->GetTimeSeconds();
    if (!IsValid(Visual) || Visual->IsActorBeingDestroyed() || Visual->GetRuntimeShip()!=Player)
    {
        MissionPlayerCameraActor.Reset();
        if (Now < MissionPlayerCameraSearchTime) return;
        MissionPlayerCameraSearchTime = Now + 0.5;
        Visual = nullptr;
        for (TActorIterator<AShipActor> It(World); It; ++It)
        {
            if (!It->IsActorBeingDestroyed() && It->GetRuntimeShip()==Player)
            {
                Visual=*It;
                MissionPlayerCameraActor=Visual;
                // Hull/visual bounds helper excludes exhaust particle bounds.
                MissionPlayerLocalBounds=MissionTargetLocalBounds(Visual);
                MissionPlayerCameraDistance=0;
                break;
            }
        }
        if (!Visual) return;
    }
    const double Delta=FMath::Clamp(Now-MissionTargetLastUpdate,0.0,0.1);
    MissionTargetLastUpdate=Now;
    if (!MissionCameraRig) MissionCameraRig = MakeShared<FMissionCameraRig>();
#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
    static const bool bReviewCockpit = FParse::Param(FCommandLine::Get(),TEXT("SSWGateCockpitQA"));
    if (bReviewCockpit && PC->GetWorld()->GetNetMode()==NM_Standalone)
        MissionCameraRig->SetMode(FMissionCameraRig::Cockpit);
#endif
    MissionCameraRig->Tick(PC, MissionPreviewCamera.Get(), Visual, Player, Region,
        Cast<AShipActor>(SelectedMissionTarget.Get()), Delta, MissionTargetZoomDistance);
}

void UMissionBriefingDlg::BindMissionCameraInput()
{
    APlayerController* PC = GetOwningPlayer();
    ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
    auto* Input = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
    if (!Input || !MissionMenuInput) return;
    MissionCameraRig = MakeShared<FMissionCameraRig>();
    MissionCameraContext = NewObject<UInputMappingContext>(this, NAME_None, RF_Transient);
    MissionCameraActions.Reset();
    UInputAction* Shift = NewObject<UInputAction>(this, NAME_None, RF_Transient);
    Shift->ValueType = EInputActionValueType::Boolean;
    Shift->bConsumeInput = false;
    MissionCameraActions.Add(Shift);
    MissionCameraContext->MapKey(Shift, EKeys::LeftShift);
    MissionCameraContext->MapKey(Shift, EKeys::RightShift);
    const TCHAR* Names[] = {
        TEXT("IA_CameraCockpit"), TEXT("IA_CameraVirtual"), TEXT("IA_CameraChase"),
        TEXT("IA_CameraDrop"), TEXT("IA_CameraOrbit"), TEXT("IA_CameraTarget"),
        TEXT("IA_CameraThreat"), TEXT("IA_ViewTarget"), TEXT("IA_CameraNextObject"),
        TEXT("IA_CameraWide"), TEXT("IA_CameraLookX"), TEXT("IA_CameraLookY"), TEXT("IA_CameraRange"),
        TEXT("SSW_CameraPanel")
    };
    const FKey Keys[] = {EKeys::F1, EKeys::F1, EKeys::F2, EKeys::F2, EKeys::F3,
        EKeys::F4, EKeys::Invalid, EKeys::V, EKeys::Invalid, EKeys::K,
        EKeys::Right, EKeys::Up, EKeys::Add, EKeys::Apostrophe};
    auto IsMapped = [this](UInputAction* Action)
    {
        const UInputMappingContext* Contexts[] = {MissionMenuContext.Get(), FighterInputContext.Get()};
        for (const UInputMappingContext* Context : Contexts)
            if (Context)
                for (const auto& Mapping : Context->GetMappings())
                    if (Mapping.Action == Action) return true;
        return false;
    };
    for (int32 Command = 0; Command < UE_ARRAY_COUNT(Names); ++Command)
    {
        // ViewTarget is shared with ship controls. The camera actions live in their own folder.
        const TCHAR* Folder = FCString::Strncmp(Names[Command], TEXT("IA_Camera"), 9) == 0
            ? TEXT("/Game/Input/Camera") : TEXT("/Game/Input");
        const FString Path = FString::Printf(TEXT("%s/%s.%s"), Folder, Names[Command], Names[Command]);
        const bool bPanel = Command == FMissionCameraRig::PanelCommand;
        const bool bAxis = Command >= 10 && !bPanel;
        UInputAction* Action = bPanel ? nullptr : LoadObject<UInputAction>(nullptr, *Path);
        const EInputActionValueType Type = bAxis ? EInputActionValueType::Axis1D : EInputActionValueType::Boolean;
        if (Action && Action->ValueType != Type)
        {
            UE_LOG(LogTemp, Warning, TEXT("[MissionCamera] %s has the wrong value type; using the default binding."), Names[Command]);
            Action = nullptr;
        }
        if (!Action)
        {
            Action = NewObject<UInputAction>(MissionCameraContext.Get(), bPanel ? FName(Names[Command]) : NAME_None, RF_Transient);
            Action->ValueType = Type;
        }
        MissionCameraActions.Add(Action);
        if (!IsMapped(Action) && Keys[Command].IsValid())
        {
            auto Map = [this, Action, Shift, Command](FKey Key, bool bNegative)
            {
                auto& Mapping = MissionCameraContext->MapKey(Action, Key);
                if (Command == 1 || Command == 3 || Command == 8 || Command == 10 || Command == 11)
                {
                    auto* Chord = NewObject<UInputTriggerChordAction>(MissionCameraContext.Get());
                    Chord->ChordAction = Shift;
                    Mapping.Triggers.Add(Chord);
                }
                if (bNegative) Mapping.Modifiers.Add(NewObject<UInputModifierNegate>(MissionCameraContext.Get()));
            };
            Map(Keys[Command], false);
            if (Command == 10) Map(EKeys::Left, true);
            if (Command == 11) Map(EKeys::Down, true);
            if (Command == 12) Map(EKeys::Subtract, true);
        }
        MissionMenuInput->BindAction(Action, bAxis ? ETriggerEvent::Triggered : ETriggerEvent::Started,
            this, &UMissionBriefingDlg::OnMissionCameraCommand, Command);
        if (bAxis)
        {
            MissionMenuInput->BindAction(Action, ETriggerEvent::Completed, this, &UMissionBriefingDlg::ReleaseMissionCameraCommand, Command);
            MissionMenuInput->BindAction(Action, ETriggerEvent::Canceled, this, &UMissionBriefingDlg::ReleaseMissionCameraCommand, Command);
        }
    }
    StarshatterInputBindings::RegisterContext(MissionCameraContext.Get()); Input->AddMappingContext(MissionCameraContext.Get(), 1002);
}

void UMissionBriefingDlg::ReleaseMissionCameraCommand(const FInputActionValue&, int32 Command)
{
    if (!MissionCameraRig) return;
    if (Command == 10) MissionCameraRig->LookX = 0.0;
    if (Command == 11) MissionCameraRig->LookY = 0.0;
    if (Command == 12) MissionCameraRig->RangeInput = 0.0;
}

void UMissionBriefingDlg::OnMissionCameraCommand(const FInputActionValue& Value, int32 Command)
{
    if (!CanUseFighterHUD() || !MissionCameraRig || !GetWorld() || GetWorld()->IsPaused()) return;
    APlayerController* PC = GetOwningPlayer();
    const bool Shift = PC && (StarshatterInputBindings::IsModifierDown(PC,TEXT("Shift")));
    // Guard the unmodified F1/F2 actions when a chord fires in another IMC.
    if ((Command == 0 || Command == 2) && Shift) return;
    if ((Command == 1 || Command == 3) && !Shift) return;
    if (Command == FMissionCameraRig::PanelCommand)
    {
        ToggleFlightCameraPanel();
        return;
    }
    if (Command >= 10)
    {
        const float Axis = Value.Get<float>();
        if (!FMath::IsFinite(Axis)) return;
        const double Amount = FMath::Clamp(double(Axis), -1.0, 1.0);
        if (Command == 10) MissionCameraRig->LookX = Amount;
        if (Command == 11) MissionCameraRig->LookY = Amount;
        if (Command == 12) MissionCameraRig->RangeInput = Amount;
        return;
    }
    ExecuteMissionCameraCommand(Command);
}

void UMissionBriefingDlg::ExecuteMissionCameraCommand(int32 Command)
{
    if (!MissionCameraRig) return;
    using Rig = FMissionCameraRig;
    const int32 LookIndex = Command - Rig::FirstLookCommand;
    if (LookIndex >= 0 && LookIndex < UE_ARRAY_COUNT(Rig::LookYaw))
    {
        MissionCameraRig->SetMode(Rig::Virtual);
        MissionCameraRig->HeadYaw = Rig::LookYaw[LookIndex];
        MissionCameraRig->HeadPitch = Rig::LookPitch[LookIndex];
        MissionCameraRig->LookX = MissionCameraRig->LookY = 0.0;
    }
    else
    switch (Command)
    {
    case 0: MissionCameraRig->SetMode(FMissionCameraRig::Cockpit); break;
    case 1: MissionCameraRig->SetMode(FMissionCameraRig::Virtual); break;
    case 2: MissionCameraRig->SetMode(FMissionCameraRig::Chase); break;
    case 3: MissionCameraRig->SetMode(FMissionCameraRig::Drop); break;
    case 4:
        MissionCameraRig->SetMode(FMissionCameraRig::Orbit);
        MissionCameraRig->ViewObject.Reset();
        break;
    case 5: MissionCameraRig->SetMode(FMissionCameraRig::Target); break;
    case 6: MissionCameraRig->SetMode(FMissionCameraRig::Threat); break;
    case 7:
        if (MissionCameraRig->Mode == FMissionCameraRig::Orbit &&
            MissionCameraRig->ViewObject.Get() == SelectedMissionTarget.Get())
            MissionCameraRig->SetMode(FMissionCameraRig::Chase);
        else if (AShipActor* Selected = Cast<AShipActor>(SelectedMissionTarget.Get()))
        {
            Sim* Simulation = Sim::GetSim();
            SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
            Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
            Ship* Data = Selected->GetRuntimeShip();
            if (!Region || !Pilot || !Region->GetShips().contains(Pilot) || !Data || !Region->GetShips().contains(Data)) return;
            SimContact* Contact = Pilot->FindContact(Data);
            if (Data->GetIFF() != Pilot->GetIFF() && (!Contact || !Contact->ActLock())) return;
            MissionCameraRig->SetMode(FMissionCameraRig::Orbit);
            MissionCameraRig->ViewObject = Selected;
        }
        break;
    case 8: CycleMissionViewObject(); break;
    case 9: MissionCameraRig->bWide = !MissionCameraRig->bWide; break;
    case Rig::OverviewCommand: MissionCameraRig->SetMode(Rig::Overview); break;
    default: return;
    }
    bMissionTargetInspection = false; // View-object and weapon-target selection are independent.
    MissionTargetZoomDistance = 1.0;
    UpdateMissionTargetCamera();
}

void UMissionBriefingDlg::CycleMissionViewObject()
{
    Sim* Simulation = Sim::GetSim();
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!MissionCameraRig || !Region || !Pilot || !Region->GetShips().contains(Pilot)) return;
    TArray<AShipActor*> Candidates;
    for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
    {
        Ship* Data = It->GetRuntimeShip();
        if (!Data || !Region->GetShips().contains(Data) || It->IsActorBeingDestroyed() || Data->IsDead() || Data->IsDying()) continue;
        SimContact* Contact = Pilot->FindContact(Data);
        if (Data == Pilot || (Contact && Contact->ActLock())) Candidates.Add(*It);
    }
    Candidates.Sort([](const AShipActor& A, const AShipActor& B) { return A.GetName() < B.GetName(); });
    if (Candidates.IsEmpty()) return;
    AShipActor* Current = MissionCameraRig->ViewObject.IsValid() ? MissionCameraRig->ViewObject.Get()
        : Cast<AShipActor>(MissionPlayerCameraActor.Get());
    const int32 Index = Candidates.IndexOfByKey(Current);
    MissionCameraRig->SetMode(FMissionCameraRig::Orbit);
    MissionCameraRig->ViewObject = Candidates[(Index + 1) % Candidates.Num()];
}

namespace
{
    template<typename WidgetType>
    UClass* ResolveFlightPopupClass(UGameInstance* Instance, FName AssetId)
    {
        if (auto* Registry = Instance ? Instance->GetSubsystem<UStarshatterAssetRegistrySubsystem>() : nullptr)
        {
            if (UClass* Registered = Registry->GetWidgetClass(AssetId).Get())
            {
                if (Registered->IsChildOf(WidgetType::StaticClass()) && !Registered->HasAnyClassFlags(CLASS_Abstract))
                    return Registered;

                UE_LOG(LogTemp, Warning, TEXT("Invalid popup class %s registered for %s"),
                    *GetNameSafe(Registered), *AssetId.ToString());
            }
        }
        return WidgetType::StaticClass();
    }
}

void UMissionBriefingDlg::ToggleFlightReference()
{
    if (ReferencePopup) { CloseFlightReference(); return; }
    OpenFlightReference();
}

void UMissionBriefingDlg::OpenFlightReference(const FString& RepairContext, const FString& RepairFilter)
{
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    if (ReferencePopup) CloseFlightReference();

    ClearMissionRotationInput();
    FlightReferenceWidget = CreateWidget<UFlightTacticalReferenceDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UFlightTacticalReferenceDlg>(GetGameInstance(), TEXT("UI.TacticalPopupClass")));
    if (!FlightReferenceWidget) return;
    FlightReferenceWidget->RepairContext = RepairContext;
    FlightReferenceWidget->RepairFilter = RepairFilter;
    AddFloatingPanel(ReferencePopup, FlightReferenceWidget->TakeWidget(), TEXT("Tactical Reference"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseFlightReference));
}

void UMissionBriefingDlg::CloseFlightReference()
{
    RemoveFloatingPanel(ReferencePopup);
    FlightReferenceWidget = nullptr;
}

void UMissionBriefingDlg::ToggleCargoManifest()
{
    if (ProductionPopup && ProductionWidget && ProductionWidget->IsShowingCargo())
    {
        CloseProduction();
        return;
    }
    if (!ProductionPopup) ToggleProduction();
    if (ProductionWidget) ProductionWidget->ShowCargo();
    if (ProductionPopup) UpdateFlightPanelInput(ProductionPopup);
}

void UMissionBriefingDlg::CloseCargoManifest()
{
    RemoveFloatingPanel(CargoManifestPopup);
    CargoManifestWidget = nullptr;
}

bool UMissionBriefingDlg::CanOpenMarketplace() const
{
    if (!bLiveMissionStarted || bMissionCompleteHandedOff || !GetWorld() || GetWorld()->IsPaused() ||
        TravelTransition || MissionSceneCover || (MissionQuitMenu && MissionQuitMenu->IsMenuShown()))
        return false;
    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return Pilot && !Pilot->IsDead() && Pilot->GetDock() && Pilot->GetCarrier() &&
        !Pilot->GetCarrier()->IsDead() && Pilot->GetFlightPhase() >= EOPSMode::DOCKED &&
        Pilot->GetFlightPhase() <= EOPSMode::LOCKED;
}

void UMissionBriefingDlg::ToggleMarketplace()
{
    if (MarketplacePopup) { CloseMarketplace(); return; }
    if (!CanOpenMarketplace() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    MarketplaceWidget = CreateWidget<UMarketplaceDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UMarketplaceDlg>(GetGameInstance(), TEXT("UI.MarketplacePopupClass")));
    if (!MarketplaceWidget) return;
    AddFloatingPanel(MarketplacePopup, MarketplaceWidget->TakeWidget(), TEXT("Marketplace"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseMarketplace), true);
}

void UMissionBriefingDlg::CloseMarketplace()
{
    RemoveFloatingPanel(MarketplacePopup);
    MarketplaceWidget = nullptr;
}

FName UMissionBriefingDlg::ResolveStationServicesTarget() const
{
    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Pilot) return NAME_None;
    const auto Eligible = [](const Ship* Base)
    {
        if (!Base || Base->IsDead() || Base->IsDying()) return false;
        const auto Kind = Base->GetClassification();
        return Kind == CLASSIFICATION::STATION || Kind == CLASSIFICATION::STARBASE || Kind == CLASSIFICATION::CARRIER;
    };
    if (Region)
    {
        const auto* Visual = Cast<AShipActor>(SelectedMissionTarget.Get());
        Ship* Selected = Visual ? Visual->GetRuntimeShip() : nullptr;
        if (Selected && Region->GetShips().contains(Selected) && Eligible(Selected))
            return FName(UTF8_TO_TCHAR(Selected->GetName()));
        for (ListIter<Ship> Ships = Region->GetShips(); ++Ships;)
            if (static_cast<SimObject*>(Ships.value()) == Pilot->GetTarget() && Eligible(Ships.value()))
                return FName(UTF8_TO_TCHAR(Ships.value()->GetName()));
    }
    const Ship* Dock = FStationServices::IsDocked() ? Pilot->GetCarrier() : nullptr;
    return Eligible(Dock) ? FName(UTF8_TO_TCHAR(Dock->GetName())) : NAME_None;
}

bool UMissionBriefingDlg::CanOpenStationServices() const
{
    if (!bLiveMissionStarted || bMissionCompleteHandedOff || !GetWorld() || GetWorld()->IsPaused() ||
        TravelTransition || MissionSceneCover || (MissionQuitMenu && MissionQuitMenu->IsMenuShown())) return false;
    Sim* Simulation = Sim::GetSim();
    const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return Pilot && !Pilot->IsDead() && !Pilot->IsDying() &&
        (StationServicesPopup.IsValid() || !ResolveStationServicesTarget().IsNone());
}

bool UMissionBriefingDlg::CanUseStationServices() const
{
    if (!CanOpenStationServices() || !FStationServices::IsDocked()) return false;
    const FName Viewed = StationServicesPopup.IsValid() ? StationServicesFacility : ResolveStationServicesTarget();
    return StationServicesAI::Context(Viewed).bDocked;
}

void UMissionBriefingDlg::ToggleStationServices()
{
    if (StationServicesPopup) { CloseStationServices(); return; }
    if (!CanOpenStationServices() || !FlightPanelCanvas) return;
    StationServicesFacility = ResolveStationServicesTarget();
    if (StationServicesFacility.IsNone()) return;
    ClearMissionRotationInput();
    StationServicesWidget = CreateWidget<UStationServicesDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UStationServicesDlg>(GetGameInstance(), TEXT("UI.StationServicesPopupClass")));
    if (!StationServicesWidget) return;
    StationServicesWidget->SetStation(StationServicesFacility);
    StationServicesWidget->OnOpenService = FOpenStationService::CreateUObject(this, &UMissionBriefingDlg::OpenStationService);
    AddFloatingPanel(StationServicesPopup, StationServicesWidget->TakeWidget(), TEXT("Station Services"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseStationServices));
}

void UMissionBriefingDlg::CloseStationServices()
{
    if (StationServicesWidget) StationServicesWidget->OnOpenService.Unbind();
    RemoveFloatingPanel(StationServicesPopup);
    StationServicesWidget = nullptr;
    StationServicesFacility = NAME_None;
}

void UMissionBriefingDlg::OpenStationService(ESSWStationService Service)
{
    if (!CanUseStationServices()) return;
    FText Unavailable;
    if (!StationServicesAI::CanUse(StationServicesAI::Context(StationServicesFacility), Service, Unavailable)) return;
    TGuardValue<bool> ServiceScope(bOpeningStationService, true);
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const FGuid AssignedHull = Players ? Players->GetPlayerInfo().AssignedHangarHull : FGuid();
    switch (Service)
    {
    case ESSWStationService::Cargo:
        if (!ProductionPopup) ToggleProduction();
        if (ProductionWidget) ProductionWidget->ShowCargo();
        if (ProductionPopup) UpdateFlightPanelInput(ProductionPopup);
        break;
    case ESSWStationService::Market:
        if (!MarketplacePopup) ToggleMarketplace(); else UpdateFlightPanelInput(MarketplacePopup);
        break;
    case ESSWStationService::Insurance:
        if (AssignedHull.IsValid()) OpenInsurance(AssignedHull);
        else if (!HangarPopup) ToggleHangar(); else UpdateFlightPanelInput(HangarPopup);
        break;
    case ESSWStationService::Loadout:
        if (AssignedHull.IsValid()) OpenHangarLoadout(AssignedHull);
        else if (!HangarPopup) ToggleHangar(); else UpdateFlightPanelInput(HangarPopup);
        break;
    case ESSWStationService::Refit:
        if (AssignedHull.IsValid()) OpenHangarFit(AssignedHull);
        else if (!HangarPopup) ToggleHangar(); else UpdateFlightPanelInput(HangarPopup);
        break;
    case ESSWStationService::Repair:
    case ESSWStationService::HullSelection:
        if (!HangarPopup) ToggleHangar(); else UpdateFlightPanelInput(HangarPopup);
        break;
    case ESSWStationService::Manufacturing:
    case ESSWStationService::Blueprints:
        if (!ProductionPopup) ToggleProduction(); else UpdateFlightPanelInput(ProductionPopup);
        if(Service==ESSWStationService::Blueprints && ProductionWidget)ProductionWidget->ShowBlueprints();
        break;
    case ESSWStationService::SkillBooks:
        if (!SkillsPopup) ToggleSkills(); else UpdateFlightPanelInput(SkillsPopup);
        break;
    }
}

void UMissionBriefingDlg::ToggleProduction()
{
    if (ProductionPopup) { CloseProduction(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    ProductionWidget = CreateWidget<UProductionDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UProductionDlg>(GetGameInstance(), TEXT("UI.ProductionPopupClass")));
    if (!ProductionWidget) return;
    AddFloatingPanel(ProductionPopup, ProductionWidget->TakeWidget(), TEXT("Logistics"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseProduction), true);
}

void UMissionBriefingDlg::CloseProduction()
{
    RemoveFloatingPanel(ProductionPopup);
    ProductionWidget = nullptr;
}

void UMissionBriefingDlg::ToggleShipStore()
{
    if (ShipStorePopup) { CloseShipStore(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    ShipStoreWidget = CreateWidget<UShipStoreDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UShipStoreDlg>(GetGameInstance(), TEXT("UI.ShipStorePopupClass")));
    if (!ShipStoreWidget) return;
    AddFloatingPanel(ShipStorePopup, ShipStoreWidget->TakeWidget(), TEXT("Ship Store"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseShipStore), true);
}

void UMissionBriefingDlg::CloseShipStore()
{
    RemoveFloatingPanel(ShipStorePopup);
    ShipStoreWidget = nullptr;
}

void UMissionBriefingDlg::TogglePlayers()
{
    if (PlayersPopup) { ClosePlayers(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    PlayersWidget = CreatePlayerLogbook();
    if (PlayersWidget)
        AddFloatingPanel(PlayersPopup, PlayersWidget->TakeWidget(), TEXT("Player Logbook"), 1,
            FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ClosePlayers));
}

UFlightLogbookDlg* UMissionBriefingDlg::CreatePlayerLogbook()
{
    auto* Logbook = CreateWidget<UFlightLogbookDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UFlightLogbookDlg>(GetGameInstance(), TEXT("UI.PlayersPopupClass")));
    if (Logbook)
        {
            Logbook->OnOpenShipSkins=FSimpleDelegate::CreateUObject(this,&UMissionBriefingDlg::ToggleShipSkins);
            Logbook->OnOpenHangar = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleHangar);
            Logbook->OnOpenSkills = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleSkills);
            Logbook->OnOpenAwards = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleAwards);
            Logbook->OnOpenWallet = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleWallet);
            Logbook->OnOpenGuilds = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleGuilds);
        }
    return Logbook;
}

void UMissionBriefingDlg::ClosePlayers()
{
    CloseGuilds();
    CloseShipSkins();
    CloseWallet();
    CloseAwards();
    RemoveFloatingPanel(PlayersPopup);
    PlayersWidget = nullptr;
}

void UMissionBriefingDlg::ToggleAwards()
{
    if (AwardsPopup) { CloseAwards(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    AwardsWidget = CreateWidget<UAwardsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UAwardsDlg>(GetGameInstance(), TEXT("UI.AwardsPopupClass")));
    if (!AwardsWidget) return;
    AddFloatingPanel(AwardsPopup, AwardsWidget->TakeWidget(), TEXT("Awards"), 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseAwards));
}

void UMissionBriefingDlg::CloseAwards()
{
    RemoveFloatingPanel(AwardsPopup);
    AwardsWidget = nullptr;
}

void UMissionBriefingDlg::ToggleWallet()
{
    if (WalletPopup) { CloseWallet(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    TransactionWidget=CreateWidget<UTransactionDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UTransactionDlg>(GetGameInstance(),TEXT("UI.TransactionPopupClass")));
    if(!TransactionWidget)return;
    TransactionWidget->OnOpenMarketplace=FSimpleDelegate::CreateWeakLambda(this,[this]()
        { if(!MarketplacePopup)ToggleMarketplace();else UpdateFlightPanelInput(MarketplacePopup); });
    TransactionWidget->OnOpenContracts=FSimpleDelegate::CreateWeakLambda(this,[this]()
        { if(!ContractsPopup)ToggleContracts();else UpdateFlightPanelInput(ContractsPopup); });
    TransactionWidget->OnOpenProduction=FSimpleDelegate::CreateWeakLambda(this,[this]()
        { if(!ProductionPopup)ToggleProduction();else UpdateFlightPanelInput(ProductionPopup); });
    TransactionWidget->OnOpenHangar=FSimpleDelegate::CreateWeakLambda(this,[this]()
        { if(!HangarPopup)ToggleHangar();else UpdateFlightPanelInput(HangarPopup); });
    AddFloatingPanel(WalletPopup,TransactionWidget->TakeWidget(),TEXT("Wallet"),2,
        FSimpleDelegate::CreateUObject(this,&UMissionBriefingDlg::CloseWallet),true);
}

void UMissionBriefingDlg::CloseWallet()
{
    RemoveFloatingPanel(WalletPopup);
    TransactionWidget=nullptr;
}

void UMissionBriefingDlg::ToggleMiningDrones()
{
    if (MiningDronesPopup) { CloseMiningDrones(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    MiningDronesWidget = CreateWidget<UMiningDronesDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UMiningDronesDlg>(GetGameInstance(), TEXT("UI.MiningDronesPopupClass")));
    if (!MiningDronesWidget) return;
    AddFloatingPanel(MiningDronesPopup, MiningDronesWidget->TakeWidget(), TEXT("Mining Drones"), 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseMiningDrones), true);
}

void UMissionBriefingDlg::CloseMiningDrones()
{
    RemoveFloatingPanel(MiningDronesPopup);
    MiningDronesWidget = nullptr;
}

void UMissionBriefingDlg::ToggleGuilds()
{
    if(GuildsPopup){CloseGuilds();return;}
    if(!CanOpenFlightPanel() || !FlightPanelCanvas)return;
    ClearMissionRotationInput();
    GuildsWidget=CreateWidget<UGuildsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UGuildsDlg>(GetGameInstance(),TEXT("UI.GuildsPopupClass")));
    if(!GuildsWidget)return;
    AddFloatingPanel(GuildsPopup,GuildsWidget->TakeWidget(),TEXT("Guilds"),2,
        FSimpleDelegate::CreateUObject(this,&UMissionBriefingDlg::CloseGuilds),true);
}

void UMissionBriefingDlg::CloseGuilds()
{
    RemoveFloatingPanel(GuildsPopup);GuildsWidget=nullptr;
}

void UMissionBriefingDlg::ToggleHangar()
{
    if (HangarPopup) { CloseHangar(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    HangarWidget = CreateWidget<UHangarDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UHangarDlg>(GetGameInstance(), TEXT("UI.HangarPopupClass")));
    if (!HangarWidget) return;
    HangarWidget->OnLoadout = FOpenShipInsurance::CreateWeakLambda(this, [this](FGuid Hull)
    {
        TGuardValue<bool> ServiceScope(bOpeningStationService, CanUseStationServices());
        OpenHangarLoadout(Hull);
    });
    HangarWidget->OnFit = FOpenShipInsurance::CreateWeakLambda(this, [this](FGuid Hull)
    {
        TGuardValue<bool> ServiceScope(bOpeningStationService, CanUseStationServices());
        OpenHangarFit(Hull);
    });
    HangarWidget->OnInsurance = FOpenShipInsurance::CreateWeakLambda(this, [this](FGuid Hull)
    {
        TGuardValue<bool> ServiceScope(bOpeningStationService, CanUseStationServices());
        OpenInsurance(Hull);
    });
    AddFloatingPanel(HangarPopup, HangarWidget->TakeWidget(), TEXT("Hangar"), 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseHangar));
}

void UMissionBriefingDlg::CloseHangar()
{
    CloseInsurance();
    CloseHangarLoadout();
    CloseFitting();
    RemoveFloatingPanel(HangarPopup);
    HangarWidget = nullptr;
}

void UMissionBriefingDlg::OpenInsurance(FGuid Hull)
{
    auto* Service = GetGameInstance()->GetSubsystem<UShipInsuranceSubsystem>();
    if (!Service || !Service->CanModifyHull(Hull) || !Service->FindShip(Hull) ||
        !CanOpenFlightPanel() || !FlightPanelCanvas) return;
    CloseInsurance();
    ClearMissionRotationInput();
    InsuranceWidget = CreateWidget<UInsuranceDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UInsuranceDlg>(GetGameInstance(), TEXT("UI.InsurancePopupClass")));
    if (!InsuranceWidget) return;
    InsuranceWidget->SetHull(Hull);
    AddFloatingPanel(InsurancePopup, InsuranceWidget->TakeWidget(), TEXT("Insurance"), 3,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseInsurance));
}

void UMissionBriefingDlg::CloseInsurance()
{
    RemoveFloatingPanel(InsurancePopup);
    InsuranceWidget = nullptr;
}

void UMissionBriefingDlg::OpenHangarLoadout(FGuid Hull)
{
    auto* Service = GetGameInstance()->GetSubsystem<UShipInsuranceSubsystem>();
    auto* Players = GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
    if (!Service || !Service->CanInsure() || !Players ||
        Players->GetPlayerInfo().AssignedHangarHull != Hull || !MissionWepPanel) return;
    CloseHangarLoadout();
    MissionWepPanel->SetParentDlg(this);
    MissionWepPanel->RemoveFromParent();
    LoadoutsWidget = CreateWidget<ULoadoutsDlg>(GetOwningPlayer());
    if (!LoadoutsWidget) return;
    LoadoutsWidget->SetEditor(MissionWepPanel);
    AddFloatingPanel(LoadoutsPopup, LoadoutsWidget->TakeWidget(), TEXT("Loadout"), 3,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseHangarLoadout), true);
    MissionWepPanel->RefreshFromMission();
}

void UMissionBriefingDlg::CloseHangarLoadout()
{
    RemoveFloatingPanel(LoadoutsPopup);
    LoadoutsWidget = nullptr;
    OrionLoadoutWidget = nullptr;
}

void UMissionBriefingDlg::OpenHangarFit(FGuid Hull)
{
    auto* Service = GetGameInstance()->GetSubsystem<UShipInsuranceSubsystem>();
    if (!Service || !Service->CanModifyHull(Hull) || !Service->FindShip(Hull)) return;
    CloseFitting();
    FittingWidget = CreateWidget<UShipFitDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UShipFitDlg>(GetGameInstance(), TEXT("UI.ShipFitPopupClass")));
    if (!FittingWidget) return;
    FittingWidget->SetHull(Hull);
    AddFloatingPanel(FittingPopup, FittingWidget->TakeWidget(), TEXT("Fitting"), 3,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseFitting));
}

void UMissionBriefingDlg::CloseFitting()
{
    RemoveFloatingPanel(FittingPopup);
    FittingWidget = nullptr;
}

void UMissionBriefingDlg::ToggleAgents()
{
    if (AgentsPopup) { CloseAgents(); return; }
    OpenAgentsPanel(false);
}

void UMissionBriefingDlg::OpenAgentsPanel(bool bOrionOnly)
{
    CloseAgents();
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    UClass* AgentClass = bOrionOnly
        ? ResolveFlightPopupClass<UOpsMissionDlg>(GetGameInstance(), TEXT("UI.OpsMissionPopupClass"))
        : ResolveFlightPopupClass<UAgentsDlg>(GetGameInstance(), TEXT("UI.AgentsPopupClass"));
    AgentsWidget = CreateWidget<UAgentsDlg>(GetOwningPlayer(), AgentClass);
    if (!AgentsWidget) return;
    AgentsWidget->SetMenuManager(manager);
    const auto CanUseOrionAssignments = [this]()
    {
        TGuardValue<bool> Terminal(bOpeningOrionTerminal, true);
        const auto* PC = GetOwningPlayer();
        auto* Simulation = Sim::GetSim();
        const Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
        const Ship* Carrier = Pilot ? Pilot->GetCarrier() : nullptr;
        return PC && Cast<AStarshatterWarsCharacter>(PC->GetPawn()) && CanOpenFlightPanel() &&
            Pilot && Pilot->GetDock() && Pilot->GetFlightPhase() < EOPSMode::LOCKED &&
            Carrier && !Carrier->IsDead() && Cast<AOrionShipActor>(Carrier->GetNativePresentation());
    };
    if (bOrionOnly)
    {
        AgentsWidget->SetOrionOnly();
        AgentsWidget->SetCanAcceptTraining(TDelegate<bool()>::CreateWeakLambda(this, CanUseOrionAssignments));
    }
    AgentsWidget->SetCanLaunch(TDelegate<bool()>::CreateWeakLambda(this, [this, bOrionOnly, CanUseOrionAssignments]()
    {
        const Sim* Simulation = Sim::GetSim();
        return MissionPtr && MissionPtr->IsFreeFlight() &&
            ((bOrionOnly && CanUseOrionAssignments()) || CanOpenMarketplace() ||
                (Simulation && FStationServices::IsDocked() && CanOpenFlightPanel()));
    }));
    AddFloatingPanel(AgentsPopup, AgentsWidget->TakeWidget(), bOrionOnly ? TEXT("Orion Assignments") : TEXT("Agents"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseAgents));
}

void UMissionBriefingDlg::CloseAgents()
{
    RemoveFloatingPanel(AgentsPopup);
    AgentsWidget = nullptr;
}

void UMissionBriefingDlg::ToggleContracts()
{
    if (ContractsPopup) { CloseContracts(); return; }
    OpenContracts({});
}

void UMissionBriefingDlg::OpenContracts(FGuid RepairJourney)
{
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    if (ContractsPopup) CloseContracts();

    ClearMissionRotationInput();
    ContractsWidget = CreateWidget<UContractsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UContractsDlg>(GetGameInstance(), TEXT("UI.ContractsPopupClass")));
    if (!ContractsWidget) return;
    ContractsWidget->InitialRepairJourney = RepairJourney;
    const TWeakObjectPtr<UMissionBriefingDlg> Briefing(this);
    ContractsWidget->OpenChart=[Briefing](const FNavigationDestination& Destination,bool bSetRoute)
    {
        if (auto* Owner=Briefing.Get())
        {
            Owner->OpenNavigationPanel({});
            if (Owner->NavigationPanelWidget)
                return Owner->NavigationPanelWidget->BrowseChart(Destination,bSetRoute);
        }
        return INVTEXT("Navigation is unavailable.");
    };
    AddFloatingPanel(ContractsPopup, ContractsWidget->TakeWidget(), TEXT("Contracts"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseContracts));
}

void UMissionBriefingDlg::CloseContracts()
{
    RemoveFloatingPanel(ContractsPopup);
    ContractsWidget = nullptr;
}

void UMissionBriefingDlg::ToggleLiveOptions()
{
    if (LiveOptionsPopup) { CloseLiveOptions(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;

    ClearMissionRotationInput();
    LiveOptionsWidget = CreateWidget<ULiveOptionsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<ULiveOptionsDlg>(GetGameInstance(), TEXT("UI.OptionsPopupClass")));
    if (!LiveOptionsWidget) return;
    AddFloatingPanel(LiveOptionsPopup, LiveOptionsWidget->TakeWidget(), TEXT("Options"), 0,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseLiveOptions));
}

void UMissionBriefingDlg::CloseLiveOptions()
{
    if (!LiveOptionsPopup) return;
    if (LiveOptionsWidget) LiveOptionsWidget->SaveSettings();
    RemoveFloatingPanel(LiveOptionsPopup);
    LiveOptionsWidget = nullptr;
}

void UMissionBriefingDlg::ToggleEngineering()
{
    if (EngineeringPopup) { CloseEngineering(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    UClass* PanelClass=LoadClass<UEngineeringDlg>(nullptr,TEXT("/Game/Screens/inGame/WBP_Engineering.WBP_Engineering_C"));
    EngineeringPanelWidget=CreateWidget<UEngineeringDlg>(PC,PanelClass?PanelClass:UEngineeringDlg::StaticClass());
    if(!EngineeringPanelWidget)return;
    EngineeringPanelWidget->OnPanelClosed=FSimpleDelegate::CreateWeakLambda(this,[this](){CloseEngineering();});
    EngineeringPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    EngineeringPanelWidget->SetVisibility(ESlateVisibility::Visible);
    const auto EngineeringContent = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(6.f)
        [
            SNew(SButton).Text(INVTEXT("Ship repair and spares"))
            .OnClicked_Lambda([this]()
            {
                if (!FleetOperationsWidget)
                    ToggleFleetOperationsPopup();
                if (FleetOperationsWidget)
                {
                    FleetOperationsWidget->ShowCurrentShipRepair();
                    CloseEngineering();
                }
                return FReply::Handled();
            })
        ]
        + SVerticalBox::Slot().FillHeight(1.f)
        [
            EngineeringPanelWidget->TakeWidget()
        ];
    AddFloatingPanel(EngineeringPopup, EngineeringContent, TEXT("Engineering"), 0,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseEngineering));
}

void UMissionBriefingDlg::CloseEngineering()
{
    if (!EngineeringPopup) return;
    RemoveFloatingPanel(EngineeringPopup);
    if (EngineeringPanelWidget) EngineeringPanelWidget->RemoveFromParent();
    EngineeringPanelWidget = nullptr;
}

void UMissionBriefingDlg::ToggleIntelPopup()
{
    if (IntelPopup) { CloseIntelPopup(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    IntelWidget = CreateWidget<UCmdIntelDlg>(GetOwningPlayer(), UCmdIntelDlg::StaticClass());
    if (!IntelWidget) return;
    IntelWidget->UseReportSubpanels();
    AddFloatingPanel(IntelPopup, IntelWidget->TakeWidget(), TEXT("Intel & News"), 4,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseIntelPopup));
    IntelWidget->ShowIntelDlg();
}

void UMissionBriefingDlg::CloseIntelPopup()
{
    if (!IntelPopup) return;
    RemoveFloatingPanel(IntelPopup);
    if (IntelWidget) IntelWidget->RemoveFromParent();
    IntelWidget = nullptr;
}

void UMissionBriefingDlg::ToggleMissionPopup()
{
    if (MissionPopup) { CloseMissionPopup(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    UClass* PanelClass = LoadClass<UObjectivesDlg>(nullptr,
        TEXT("/Game/Screens/inGame/WBP_Objectives.WBP_Objectives_C"));
    MissionPanelWidget = CreateWidget<UObjectivesDlg>(PC, PanelClass ? PanelClass : UObjectivesDlg::StaticClass());
    if (!MissionPanelWidget) return;
    MissionPanelWidget->SetMissionContext(this, true);
    MissionPanelWidget->OnPanelClosed = FSimpleDelegate::CreateWeakLambda(this, [this]() { CloseMissionPopup(); });
    MissionPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    MissionPanelWidget->SetVisibility(ESlateVisibility::Visible);
    AddFloatingPanel(MissionPopup, MissionPanelWidget->TakeWidget(), TEXT("Mission"), 5, FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseMissionPopup));
}

void UMissionBriefingDlg::CloseMissionPopup()
{
    if (!MissionPopup) return;
    RemoveFloatingPanel(MissionPopup);
    if (MissionPanelWidget) MissionPanelWidget->RemoveFromParent();
    MissionPanelWidget = nullptr;
}

void UMissionBriefingDlg::ToggleObjectivesPopup()
{
    if (ObjectivesPopup) { CloseObjectivesPopup(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    UClass* PanelClass = LoadClass<UObjectivesDlg>(nullptr,
        TEXT("/Game/Screens/inGame/WBP_Objectives.WBP_Objectives_C"));
    ObjectivesPanelWidget = CreateWidget<UObjectivesDlg>(PC, PanelClass ? PanelClass : UObjectivesDlg::StaticClass());
    if (!ObjectivesPanelWidget) return;
    ObjectivesPanelWidget->SetMissionContext(this);
    ObjectivesPanelWidget->OnPanelClosed = FSimpleDelegate::CreateWeakLambda(this, [this]() { CloseObjectivesPopup(); });
    ObjectivesPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    ObjectivesPanelWidget->SetVisibility(ESlateVisibility::Visible);
    AddFloatingPanel(ObjectivesPopup, ObjectivesPanelWidget->TakeWidget(), TEXT("Objectives"), 5, FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseObjectivesPopup));
}

void UMissionBriefingDlg::CloseObjectivesPopup()
{
    if (!ObjectivesPopup) return;
    RemoveFloatingPanel(ObjectivesPopup);
    if (ObjectivesPanelWidget) ObjectivesPanelWidget->RemoveFromParent();
    ObjectivesPanelWidget = nullptr;
}



void UMissionBriefingDlg::ToggleFlightOpsPopup()
{
    if (FlightOpsPopup)
    {
        const bool bWasCarrierOperations = FlightOpsPanelWidget != nullptr;
        CloseFlightOpsPopup();
        if (bWasCarrierOperations) return;
    }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    FlightOpsPanelWidget = CreateWidget<UCarrierOperationsDlg>(PC,
        ResolveFlightPopupClass<UCarrierOperationsDlg>(GetGameInstance(), TEXT("UI.CarrierOperationsPopupClass")));
    if (!FlightOpsPanelWidget) return;
    FlightOpsPanelWidget->OnPanelClosed = FSimpleDelegate::CreateWeakLambda(this, [this]() { CloseFlightOpsPopup(); });
    FlightOpsPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    FlightOpsPanelWidget->SetVisibility(ESlateVisibility::Visible);
    AddFloatingPanel(FlightOpsPopup, FlightOpsPanelWidget->TakeWidget(), TEXT("Carrier Operations"), 4, FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseFlightOpsPopup));
}

void UMissionBriefingDlg::ToggleFleetOperationsPopup()
{
    if (FlightOpsPopup)
    {
        const bool bWasFleetOperations = FleetOperationsWidget != nullptr;
        CloseFlightOpsPopup();
        if (bWasFleetOperations) return;
    }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas || !GetOwningPlayer()) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    FleetOperationsWidget = CreateWidget<UFleetOperationsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UFleetOperationsDlg>(GetGameInstance(), TEXT("UI.FleetOperationsPopupClass")));
    if (!FleetOperationsWidget) return;
    const TWeakObjectPtr<UMissionBriefingDlg> Briefing(this);
    FleetOperationsWidget->OpenReportOnMap = [Briefing](const FFleetRadioReport& Report)
    {
        if (auto* Owner = Briefing.Get())
        {
            Owner->OpenNavigationPanel({});
            if (Owner->NavigationPanelWidget)
                Owner->NavigationPanelWidget->BrowseChart(
                    {ENavigationDestinationKind::Sector, Report.System, Report.Sector, Report.Sector}, false);
        }
    };
    FleetOperationsWidget->OpenRecovery = [Briefing](const FFleetRadioReport& Report)
    {
        if (auto* Owner = Briefing.Get()) Owner->OpenFleetReportRecovery(Report);
    };
    FleetOperationsWidget->OpenRepairManual = [Briefing](const FString& Context, const FString& Filter)
    {
        if (auto* Owner = Briefing.Get()) Owner->OpenFlightReference(Context, Filter);
    };
    FleetOperationsWidget->OpenRepairFreight = [Briefing](FGuid Journey)
    {
        if (auto* Owner = Briefing.Get()) Owner->OpenContracts(Journey);
    };
    AddFloatingPanel(FlightOpsPopup, FleetOperationsWidget->TakeWidget(), TEXT("Fleet Operations"), 4,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseFlightOpsPopup));
}

void UMissionBriefingDlg::OpenFleetReportRecovery(const FFleetRadioReport& Report)
{
    if (!CanOpenFlightPanel() || !FlightPanelCanvas || !GetOwningPlayer())
        return;
    CloseFlightOpsPopup();
    FleetReportRecovery = CreateWidget<UCarrierRecoveryDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UCarrierRecoveryDlg>(GetGameInstance(), TEXT("UI.CarrierRecoveryPopupClass")));
    if (FleetReportRecovery)
    {
        FleetReportRecovery->FocusReport = Report;
        AddFloatingPanel(FlightOpsPopup, FleetReportRecovery->TakeWidget(), TEXT("Carrier Recovery"), 4,
            FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseFlightOpsPopup));
    }
}

void UMissionBriefingDlg::CloseFlightOpsPopup()
{
    FleetReportRecovery = nullptr;
    if (!FlightOpsPopup) return;
    RemoveFloatingPanel(FlightOpsPopup);
    if (FlightOpsPanelWidget) FlightOpsPanelWidget->RemoveFromParent();
    FlightOpsPanelWidget = nullptr;
    if (FleetOperationsWidget) FleetOperationsWidget->RemoveFromParent();
    FleetOperationsWidget = nullptr;
}



void UMissionBriefingDlg::ToggleNavigationPopup()
{
    if (NavigationPopup) { CloseNavigationPopup(); return; }
    OpenNavigationPanel({});
}

void UMissionBriefingDlg::OpenNavigationPanel(TOptional<bool> RegionView)
{
    CloseNavigationPopup();
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    APlayerController* PC=GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    UClass* PanelClass=LoadClass<UNavigationDlg>(nullptr,
        TEXT("/Game/Screens/inGame/WBP_Navigation.WBP_Navigation_C"));
    if (RegionView.IsSet())
        PanelClass = RegionView.GetValue()
            ? ResolveFlightPopupClass<UOpsSectorMapDlg>(GetGameInstance(), TEXT("UI.OpsSectorMapPopupClass"))
            : ResolveFlightPopupClass<UOpsSystemMapDlg>(GetGameInstance(), TEXT("UI.OpsSystemMapPopupClass"));
    NavigationPanelWidget=CreateWidget<UNavigationDlg>(PC,PanelClass?PanelClass:UNavigationDlg::StaticClass());
    if(!NavigationPanelWidget) { UE_LOG(LogTemp, Error, TEXT("[NavigationInput] Failed to create Navigation widget")); return; }
    UE_LOG(LogTemp, Display, TEXT("[NavigationInput] Created %s"), *NavigationPanelWidget->GetClass()->GetName());
    NavigationPanelWidget->OnPanelClosed=FSimpleDelegate::CreateWeakLambda(this,[this](){CloseNavigationPopup();});
    NavigationPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    NavigationPanelWidget->SetVisibility(ESlateVisibility::Visible);
    if (RegionView.IsSet()) NavigationPanelWidget->SetTerminalView(RegionView.GetValue());
    const TCHAR* NavigationTitle = RegionView.IsSet()
        ? (RegionView.GetValue() ? TEXT("Sector Map") : TEXT("System Map"))
        : TEXT("Navigation");
    const TSharedRef<SWidget> NavigationContent = RegionView.IsSet() && bOpeningOrionTerminal
        ? NavigationPanelWidget->MakeWallDisplay() : NavigationPanelWidget->TakeWidget();
    AddFloatingPanel(NavigationPopup, NavigationContent, NavigationTitle, 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseNavigationPopup), RegionView.IsSet());
}

void UMissionBriefingDlg::HandleMissionEscape()
{
    if (auto* PC = GetOwningPlayer(); PC && OrionReadyingPawn.IsValid() && PC->GetPawn() == OrionReadyingPawn.Get())
    {
        HandleOrionWalkthroughEscape(*PC);
        return;
    }
    ToggleMissionMenu();
}

bool UMissionBriefingDlg::HandleOrionWalkthroughEscape(APlayerController& Player)
{
    if (&Player != GetOwningPlayer())
        return false;
    if (!OrionReadyingPawn.IsValid() || Player.GetPawn() != OrionReadyingPawn.Get())
        return false;
    // Enhanced mission input and the possessed character can receive the same press.
    if (LastWalkEscapeFrame == GFrameCounter) return true;
    LastWalkEscapeFrame = GFrameCounter;
    if (OrionInformationPopup)
    {
        CloseOrionInformation();
        return true;
    }
    if (CabinLibraryPopup)
        CloseOrionCabinLibrary();
    else
        ToggleMissionMenu();
    return true;
}

namespace
{
class SOrionPulseTrace : public SLeafWidget
{
public:
    SLATE_BEGIN_ARGS(SOrionPulseTrace) {}
        SLATE_ATTRIBUTE(float, Pulse)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Pulse = Args._Pulse;
        ForceVolatile(true);
    }

private:
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(260, 46); }

    int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
        FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle&, bool) const override
    {
        const FVector2D Size = Geometry.GetLocalSize();
        const float BeatsPerSecond = Pulse.Get(68.f) / 60.f;
        if (BeatsPerSecond <= 0.f)
            return Layer;

        const double Now = FPlatformTime::Seconds();
        TArray<FVector2f> Points;
        constexpr int32 PointCount = 241;
        Points.Reserve(PointCount);
        for (int32 Index = 0; Index < PointCount; ++Index)
        {
            const double Fraction = static_cast<double>(Index) / (PointCount - 1);
            const double Phase = FMath::Frac((Now - 3.5 * (1.0 - Fraction)) * BeatsPerSecond);
            const auto Peak = [Phase](double Center, double Width)
            {
                return FMath::Max(0.0, 1.0 - FMath::Abs(Phase - Center) / Width);
            };
            const double Signal = .12 * Peak(.16, .06) - .16 * Peak(.33, .035)
                + .64 * Peak(.40, .04) - .24 * Peak(.47, .04) + .17 * Peak(.67, .10);
            Points.Emplace(static_cast<float>(Size.X * Fraction), static_cast<float>(Size.Y * (.69 - Signal)));
        }
        FSlateDrawElement::MakeLines(Elements, Layer, Geometry.ToPaintGeometry(), Points,
            ESlateDrawEffect::None, FLinearColor(.25f, .92f, .87f), true, 1.5f);
        return Layer;
    }

    TAttribute<float> Pulse;
};
}

bool UMissionBriefingDlg::ToggleOrionInformation(APlayerController& Player)
{
    if (&Player != GetOwningPlayer())
        return false;

    if (OrionInformationPopup)
    {
        CloseOrionInformation();
        return true;
    }
    if (!MissionPtr || !bLiveMissionStarted || bMissionCompleteHandedOff || !FlightPanelCanvas ||
        !MissionSystemLevel || !MissionSystemLevel->IsLevelVisible() ||
        !OrionInformationButtons || !GetWorld() || GetWorld()->IsPaused() || TravelTransition ||
        MissionSceneCover || (MissionQuitMenu && MissionQuitMenu->IsMenuShown()))
        return false;

    const TWeakObjectPtr<AStarshatterWarsCharacter> Pilot = Cast<AStarshatterWarsCharacter>(Player.GetPawn());
    using EVital = AStarshatterWarsCharacter::EOrionVital;
    const TWeakObjectPtr<USSWRuntimeSubsystem> Runtime = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
    const auto MakeVital = [Pilot, Runtime](EVital Vital, EShipSystemIcon Icon, const FText& Label, int32 FontSize)
    {
        return SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 3, 0)
            [SNew(SShipSystemIcon).Icon(Icon)]
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
            [
                SNew(STextBlock).Font(MissionUIStyle::GetInfoLabelFont(FontSize))
                .Text_Lambda([Pilot, Runtime, Label, Vital]()
                {
                    if (Vital == EVital::Temperature && Runtime.IsValid())
                    {
                        if (const FPlanetClimateSample* Ground = Runtime->GetActiveGroundClimate())
                            return FText::Format(INVTEXT("{0} {1} C"), Label, FMath::RoundToInt(Ground->TemperatureCelsius));
                    }
                    return Pilot.IsValid() ? FText::Format(INVTEXT("{0} {1}"), Label, Pilot->GetOrionVital(Vital)) : FText::GetEmpty();
                })
                .ToolTipText_Lambda([Runtime, Vital]()
                {
                    if (Vital != EVital::Temperature || !Runtime.IsValid())
                        return FText::GetEmpty();
                    const FPlanetClimateSample* Ground = Runtime->GetActiveGroundClimate();
                    if (!Ground)
                        return FText::GetEmpty();

                    static const FText WeatherLabels[] = { INVTEXT("Clear"), INVTEXT("High clouds"),
                        INVTEXT("Moderate clouds"), INVTEXT("Overcast"), INVTEXT("Fog"), INVTEXT("Storm") };
                    static_assert(UE_ARRAY_COUNT(WeatherLabels) == Weather::NUM_STATES);
                    const int32 TotalMinutes = FMath::FloorToInt(Ground->LocalHour * 60.);
                    const FText Clock = FText::FromString(FString::Printf(TEXT("%02d:%02d"), TotalMinutes / 60, TotalMinutes % 60));
                    return FText::Format(INVTEXT("{0} local  |  {1}  |  {2}"), Clock,
                        WeatherLabels[Ground->WeatherState], FText::FromName(Ground->Biome));
                })
            ];
    };
    const auto MakeStaminaAid = [Pilot](FName Item, const FText& Label)
    {
        return SNew(SButton).ButtonStyle(&OrionSystemsTileStyle()).Text(Label).ContentPadding(FMargin(8.f, 3.f))
            .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Uses one item from the active cargo hold. Repeated doses can cause sickness and injury.")))
            .Visibility_Lambda([Pilot, Item]()
            {
                return Pilot.IsValid() && Pilot->CanUseOrionStaminaAid(Item) ? EVisibility::Visible : EVisibility::Collapsed;
            })
            .OnClicked_Lambda([Pilot, Item]()
            {
                if (Pilot.IsValid()) Pilot->UseOrionStaminaAid(Item);
                return FReply::Handled();
            });
    };
    const auto Content = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(14.f, 12.f, 14.f, 0.f)
        [
            SNew(SBox).HeightOverride(2.f)
            [
                SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
                .BorderBackgroundColor_Lambda([]() { return SShipSystemIcon::GetHUDTint(); })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(14.f, 10.f, 14.f, 0.f)
        [
            SNew(SBorder).BorderImage(&FlightPanelStyle::Glass()).Padding(FMargin(10.f, 6.f))
            .Visibility(Pilot.IsValid() ? EVisibility::HitTestInvisible : EVisibility::Collapsed)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().FillWidth(1)[MakeVital(EVital::Pressure, EShipSystemIcon::PressureGauge, INVTEXT("BP"), 17)]
                    + SHorizontalBox::Slot().FillWidth(1)[MakeVital(EVital::Pulse, EShipSystemIcon::Pulse, INVTEXT("Pulse"), 17)]
                    + SHorizontalBox::Slot().FillWidth(1)[MakeVital(EVital::Temperature, EShipSystemIcon::Thermometer, INVTEXT("Temp"), 17)]
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SOrionPulseTrace).Pulse_Lambda([Pilot]() { return Pilot.IsValid() ? Pilot->GetOrionPulse() : 0.f; })
                ]
                + SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)[MakeVital(EVital::Health, EShipSystemIcon::Medical, INVTEXT("Health"), 12)]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)[MakeVital(EVital::Stamina, EShipSystemIcon::Override, INVTEXT("Stamina"), 12)]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)[MakeVital(EVital::Hunger, EShipSystemIcon::Meals, INVTEXT("Hunger"), 12)]
                    + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)[MakeVital(EVital::Hydration, EShipSystemIcon::Liquid, INVTEXT("Hydration"), 12)]
                    + SHorizontalBox::Slot().AutoWidth()[MakeVital(EVital::Cold, EShipSystemIcon::Snowflake, INVTEXT("Cold"), 12)]
                ]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(14.f, 6.f, 14.f, 0.f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 6.f, 0.f)
            [MakeStaminaAid(TEXT("stim"), INVTEXT("USE FIELD STIM"))]
            + SHorizontalBox::Slot().AutoWidth()
            [MakeStaminaAid(TEXT("stamina pack"), INVTEXT("USE STAMINA PACK"))]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(12.f, 8.f, 12.f, 12.f)
        [
            OrionInformationButtons.ToSharedRef()
        ];
    const auto Window = SNew(SFlightPanelWindow)
        .Title(Pilot.IsValid() ? INVTEXT("PERSONNEL SYSTEMS") : INVTEXT("FLIGHT SYSTEMS"))
        .OnClose(FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseOrionInformation))
        [Content];
    const FVector2D NativeSize(718.f, Pilot.IsValid() ? 354.f : 216.f);
    OrionInformationPopup = SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
        [SNew(SBox).WidthOverride(NativeSize.X).HeightOverride(NativeSize.Y)[Window]];
    FlightPanelCanvas->AddSlot()
        .Anchors(FAnchors(.5f,.46f)).Alignment(FVector2D(.5f,.5f)).ZOrder(++FlightPanelZ)
        .Offset(TAttribute<FMargin>::CreateLambda([this, NativeSize]()
        {
            const FVector2D View = FlightPanelCanvas->GetCachedGeometry().GetLocalSize();
            const double Scale = FMath::Clamp(FMath::Min(View.X * .94 / NativeSize.X, View.Y * .82 / NativeSize.Y), 0., 1.);
            return FMargin(0,0,NativeSize.X * Scale,NativeSize.Y * Scale);
        }))
        [OrionInformationPopup.ToSharedRef()];
    UpdateFlightPanelInput(Window);
    return true;
}

void UMissionBriefingDlg::CloseOrionInformation()
{
    RemoveFloatingPanel(OrionInformationPopup);
}

bool UMissionBriefingDlg::OpenOrionWardrobe(AStarshatterWarsCharacter& Character)
{
    const APlayerController* PC = GetOwningPlayer();
    if (!PC || PC->GetPawn() != &Character || OrionReadyingPawn.Get() != &Character ||
        !FlightPanelCanvas || !GetWorld() || GetWorld()->IsPaused() || bMissionCompleteHandedOff ||
        TravelTransition || MissionSceneCover || (MissionQuitMenu && MissionQuitMenu->IsMenuShown()))
        return false;

    CloseOrionCabinLibrary();
    TGuardValue<bool> TerminalFrame(bOpeningOrionTerminal, true);
    CabinWardrobe = CreateWidget<UPlayerWardrobeDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UPlayerWardrobeDlg>(GetGameInstance(), TEXT("UI.PlayerWardrobePopupClass")));
    if (!CabinWardrobe)
        return false;
    CabinWardrobe->ChangeOutfit = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)](bool bDutyJumpsuit)
    {
        return Pilot.IsValid() && Pilot->ChangeOrionPilotOutfit(bDutyJumpsuit);
    };
    if (const auto* Players = GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>())
        CabinWardrobe->OwnedClothing = Players->GetPlayerInfo().OwnedClothing;
    CabinWardrobe->ChangeArmor = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)](FName Variant)
    {
        return Pilot.IsValid() && Pilot->EquipOrionArmorVariant(Variant);
    };
    CabinWardrobe->ChangeBaseLayer = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)](bool)
    {
        return Pilot.IsValid() && Pilot->ChangeOrionPilotToBaseLayer();
    };
    CabinWardrobe->CanRemoveBoots =[Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)]()
    {
        return Pilot.IsValid() && Pilot->CanRemoveOrionWardrobeBoots();
    };
    CabinWardrobe->ChangeBoots = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)](bool bWear)
    {
        return Pilot.IsValid() && Pilot->SetOrionWardrobeBoots(bWear);
    };
    CabinWardrobe->ChangeHelmet = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)](bool bWear)
    {
        return Pilot.IsValid() && Pilot->SetOrionWardrobeHelmet(bWear);
    };
    CabinWardrobe->WearingBoots = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)]()
    {
        return Pilot.IsValid() && Pilot->PilotWardrobe->HasGarment(EOrionPilotGarment::Boots);
    };
    CabinWardrobe->WearingHelmet = [Pilot = TWeakObjectPtr<AStarshatterWarsCharacter>(&Character)]()
    {
        return Pilot.IsValid() && Pilot->PilotWardrobe->GetHelmetState() == EOrionPilotHelmetState::Worn;
    };
    AddFloatingPanel(CabinLibraryPopup, CabinWardrobe->TakeWidget(), TEXT("Wardrobe"), 1,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseOrionCabinLibrary), false, 0.5);
    return true;
}

bool UMissionBriefingDlg::OpenOrionCabinLibrary(AOrionReadyRoomTerminal* Terminal)
{
    APlayerController* PC = GetOwningPlayer();
    if (!PC || !OrionReadyingPawn.IsValid() || PC->GetPawn() != OrionReadyingPawn.Get() ||
        !FlightPanelCanvas || !GetWorld() || GetWorld()->IsPaused() || bMissionCompleteHandedOff ||
        TravelTransition || MissionSceneCover || (MissionQuitMenu && MissionQuitMenu->IsMenuShown()))
        return false;
    if (CabinLibraryPopup)
        return true;

    CabinPlayer = CreatePlayerLogbook();
    if (!CabinPlayer)
        return false;
    const auto ReferenceHost = SNew(SBox);
    const auto Pages = SNew(SWidgetSwitcher)
        + SWidgetSwitcher::Slot()[CabinPlayer->TakeWidget()]
        + SWidgetSwitcher::Slot()[ReferenceHost]
        + SWidgetSwitcher::Slot()[SNew(STextBlock).Text(INVTEXT("Select a screen")).Font(MissionUIStyle::GetRowFont(14))];
    Pages->SetActiveWidgetIndex(2);
    const auto ShowMap = [this, Monitor = TWeakObjectPtr<AOrionReadyRoomTerminal>(Terminal)](bool bSector)
    {
        if (auto* Display = Monitor.Get())
            Display->SetCabinMap(bSector);
        TGuardValue<bool> TerminalFrame(bOpeningOrionTerminal, true);
        OpenNavigationPanel(bSector);
        return FReply::Handled();
    };
    const TWeakPtr<SWidgetSwitcher> WeakPages = Pages;
    const TWeakPtr<SBox> WeakHost = ReferenceHost;
    TGuardValue<bool> TerminalFrame(bOpeningOrionTerminal, true);
    AddFloatingPanel(CabinLibraryPopup,
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
            [SNew(SButton).Text(INVTEXT("System")).OnClicked_Lambda([ShowMap]() { return ShowMap(false); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
            [SNew(SButton).Text(INVTEXT("Sector")).OnClicked_Lambda([ShowMap]() { return ShowMap(true); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
            [
                SNew(SButton).Text(INVTEXT("Player")).OnClicked_Lambda([WeakPages, WeakHost]()
                {
                    if (const auto View = WeakPages.Pin())
                    {
                        if (const auto Host = WeakHost.Pin())
                            Host->SetContent(SNullWidget::NullWidget);
                        View->SetActiveWidgetIndex(0);
                    }
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).Text(INVTEXT("Tactical Reference")).OnClicked_Lambda([WeakPages, WeakHost, Owner = TWeakObjectPtr<UMissionBriefingDlg>(this)]()
                {
                    auto* Screen = Owner.Get();
                    const auto View = WeakPages.Pin();
                    const auto Host = WeakHost.Pin();
                    if (!Screen || !View || !Host)
                        return FReply::Handled();
                    if (!Screen->CabinReference)
                        Screen->CabinReference = CreateWidget<UFlightTacticalReferenceDlg>(Screen->GetOwningPlayer(),
                            ResolveFlightPopupClass<UFlightTacticalReferenceDlg>(Screen->GetGameInstance(), TEXT("UI.TacticalPopupClass")));
                    if (Screen->CabinReference)
                    {
                        Host->SetContent(Screen->CabinReference->TakeWidget());
                        View->SetActiveWidgetIndex(1);
                    }
                    return FReply::Handled();
                })
            ]
        ]
        + SVerticalBox::Slot().FillHeight(1.f)[Pages],
        TEXT("Quarters Terminal"), 0,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseOrionCabinLibrary), true, 0.92);
    return true;
}

void UMissionBriefingDlg::CloseOrionCabinLibrary()
{
    RemoveFloatingPanel(CabinLibraryPopup);
    CabinReference = nullptr;
    CabinPlayer = nullptr;
    CabinWardrobe = nullptr;
}

bool UMissionBriefingDlg::OpenOrionReadyRoomTerminal(EOrionReadyRoomScreen Screen, AOrionReadyRoomTerminal* Terminal)
{
    if (Screen == EOrionReadyRoomScreen::CabinLibrary)
        return OpenOrionCabinLibrary(Terminal);
    TGuardValue<bool> TerminalFrame(bOpeningOrionTerminal, true);
    Sim* Simulation = Sim::GetSim();
    const Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    const Ship* Carrier = Player ? Player->GetCarrier() : nullptr;
    if (!CanOpenFlightPanel() || !FlightPanelCanvas || !Player || !Player->GetDock() ||
        Player->GetFlightPhase() >= EOPSMode::LOCKED || !Carrier ||
        !Cast<AOrionShipActor>(Carrier->GetNativePresentation()))
        return false;

    switch (Screen)
    {
    case EOrionReadyRoomScreen::ShipStore:
        if (!ShipStorePopup)
            ToggleShipStore();
        return ShipStorePopup.IsValid();
    case EOrionReadyRoomScreen::Loadout:
        if (MissionWepPanel)
        {
            CloseHangarLoadout();
            MissionWepPanel->SetParentDlg(this);
            OrionLoadoutWidget = CreateWidget<UOpsLoadoutDlg>(GetOwningPlayer(),
                ResolveFlightPopupClass<UOpsLoadoutDlg>(GetGameInstance(), TEXT("UI.OpsLoadoutPopupClass")));
            if (!OrionLoadoutWidget) return false;
            OrionLoadoutWidget->SetEditor(MissionWepPanel);
            AddFloatingPanel(LoadoutsPopup, OrionLoadoutWidget->TakeWidget(), TEXT("Fighter Loadout"), 3,
                FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseHangarLoadout));
            return true;
        }
        return false;
    case EOrionReadyRoomScreen::Agents:
        OpenAgentsPanel(true);
        return AgentsPopup.IsValid();
    case EOrionReadyRoomScreen::System:
    case EOrionReadyRoomScreen::Region:
        OpenNavigationPanel(Screen == EOrionReadyRoomScreen::Region);
        return NavigationPopup.IsValid();
    case EOrionReadyRoomScreen::SectorOOB:
        CloseOrionSortieBoard();
        OrionSortieWidget = CreateWidget<UOpsRegionOOBDlg>(GetOwningPlayer(),
            ResolveFlightPopupClass<UOpsRegionOOBDlg>(GetGameInstance(), TEXT("UI.OpsRegionOOBPopupClass")));
        if (!OrionSortieWidget) return false;
        AddFloatingPanel(OrionSortiePopup, OrionSortieWidget->TakeWidget(), TEXT("Sector Order of Battle"), 2,
            FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseOrionSortieBoard), true);
        return true;
    case EOrionReadyRoomScreen::Sorties:
        OpenOrionSortieBoard();
        return OrionSortiePopup.IsValid();
    }
    return false;
}

void UMissionBriefingDlg::OpenOrionSortieBoard()
{
    CloseOrionSortieBoard();
    OrionSortieWidget = CreateWidget<UOpsSortieDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<UOpsSortieDlg>(GetGameInstance(), TEXT("UI.OpsPilotSortiePopupClass")));
    if (!OrionSortieWidget) return;
    AddFloatingPanel(OrionSortiePopup, OrionSortieWidget->TakeWidget(), TEXT("Pilot Sortie Board"), 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseOrionSortieBoard), true);
}

void UMissionBriefingDlg::CloseOrionSortieBoard()
{
    RemoveFloatingPanel(OrionSortiePopup);
    OrionSortieWidget = nullptr;
}

void UMissionBriefingDlg::CloseNavigationPopup()
{
    if (!NavigationPopup) return;
    RemoveFloatingPanel(NavigationPopup);
    if (NavigationPanelWidget)
    {
        NavigationPanelWidget->SetMapPresentationActive(false);
        NavigationPanelWidget->RemoveFromParent();
    }
    NavigationPanelWidget = nullptr;
}



void UMissionBriefingDlg::FireMissionPrimary()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->FirePrimary();
}

void UMissionBriefingDlg::FireMissionSecondary()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->FireSecondary();
}

void UMissionBriefingDlg::FireMissionDecoy()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->FireDecoy();
}

void UMissionBriefingDlg::LaunchMissionProbe()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->LaunchProbe();
}

void UMissionBriefingDlg::CycleMissionPrimary()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->CyclePrimary();
}

void UMissionBriefingDlg::CycleMissionSecondary()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->CycleSecondary();
}

void UMissionBriefingDlg::CycleMissionPattern()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    if (auto* G=P->GetSecondaryGroup()) G->SetControlMode(static_cast<WeaponsControl>((static_cast<int32>(G->GetControlMode())+1)%3));
}

void UMissionBriefingDlg::CycleMissionSweep()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    if (auto* G=P->GetPrimaryGroup()) G->SetSweep(static_cast<WeaponsSweep>((static_cast<int32>(G->GetSweep())+1)%3));
}

void UMissionBriefingDlg::DropMissionWeaponTarget()
{
    if (Game::IsTimeCompressed()) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim();
    Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead() || P->IsDying()) return;
    P->DropTarget();
}

namespace
{
    const FVector2D ContactsDesignSize(480, 560);

    FVector2D ContactsPanelSize(const FVector2D Viewport)
    {
        const double Scale = FMath::Clamp(FMath::Min(
            (Viewport.X - 2 * FlightPanelStyle::RightPanelInset) / ContactsDesignSize.X,
            (Viewport.Y * FlightPanelStyle::RightPanelBottom - FlightPanelStyle::RightPanelTop) /
                ContactsDesignSize.Y), 0.0, 1.0);
        return ContactsDesignSize * Scale;
    }

    FVector2D ContactsDefaultPosition(FVector2D Viewport, FVector2D Size)
    {
        return FVector2D(FMath::Max(0.0, Viewport.X - Size.X - FlightPanelStyle::RightPanelInset),
            FlightPanelStyle::RightPanelTop);
    }
}

void UMissionBriefingDlg::MoveContactsPanel(FVector2D PreviousCursor, FVector2D CurrentCursor)
{
    if (!ContactsPopup) return;

    const FGeometry& Geometry = ContactsPopup->GetCachedGeometry();
    const FVector2D Viewport = Geometry.GetLocalSize();
    const FVector2D Size = ContactsPanelSize(Viewport);
    const FVector2D Room = Viewport - Size;
    if (Room.X <= 0 || Room.Y <= 0) return;

    const FVector2D Origin = ContactsPanelPosition.IsSet()
        ? ContactsPanelPosition.GetValue() * Room : ContactsDefaultPosition(Viewport, Size);
    const FVector2D Moved = Origin + Geometry.AbsoluteToLocal(CurrentCursor) - Geometry.AbsoluteToLocal(PreviousCursor);
    ContactsPanelPosition = FVector2D(FMath::Clamp(Moved.X / Room.X, 0.0, 1.0),
        FMath::Clamp(Moved.Y / Room.Y, 0.0, 1.0));
}

void UMissionBriefingDlg::ToggleContactsPanel()
{
    if (ContactsPopup) { CloseContactsPopup(); return; }
    if (!CanOpenFlightPanel() || !GetWorld() || !GetWorld()->GetGameViewport()) return;
    APlayerController* PC = GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX=MissionCameraRig->LookY=MissionCameraRig->RangeInput=0;
    if (FighterHUDDetails.IsValid()) FighterHUDDetails->CloseRadio();
    UpdateFighterRadioInput();
    UClass* PanelClass = LoadClass<UContactsDlg>(nullptr,
        TEXT("/Game/Screens/inGame/BP_ContactsList.BP_ContactsList_C"));
    ContactsPanelWidget = CreateWidget<UContactsDlg>(PC, PanelClass ? PanelClass : UContactsDlg::StaticClass());
    if (!ContactsPanelWidget) return;


    ContactsPanelWidget->SetMissionHost(this);
    ContactsPanelWidget->OnPanelClosed = FSimpleDelegate::CreateWeakLambda(this,[this](){CloseContactsPopup();});
    ContactsPanelWidget->OnExitMenuRequested = FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu);
    ContactsPanelWidget->SetVisibility(ESlateVisibility::Visible);
    const TSharedRef<SWidget> Panel = ContactsPanelWidget->TakeWidget();
    auto Window = SNew(SFlightPanelWindow).Title(INVTEXT("Contacts"))
        .OnClose(FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseContactsPopup))[Panel];
    Window->Move = [this](const FPointerEvent& Event)
    {
        MoveContactsPanel(Event.GetLastScreenSpacePosition(), Event.GetScreenSpacePosition());
    };
    ContactsPopup = SNew(SConstraintCanvas)
        .Visibility(EVisibility::SelfHitTestInvisible)
        .ForceVolatile(true)
        + SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector)
        .Offset(TAttribute<FMargin>::Create(TAttribute<FMargin>::FGetter::CreateWeakLambda(this, [this]()
        {
            const FVector2D Viewport = ContactsPopup ? ContactsPopup->GetCachedGeometry().GetLocalSize() : FVector2D::ZeroVector;
            const FVector2D Size = ContactsPanelSize(Viewport);
            const FVector2D Origin = ContactsPanelPosition.IsSet()
                ? ContactsPanelPosition.GetValue() * (Viewport - Size) : ContactsDefaultPosition(Viewport, Size);
            return FMargin(Origin.X, Origin.Y, Size.X, Size.Y);
        })))
        [
            SNew(SScaleBox)
            .Stretch(EStretch::ScaleToFit)
            .StretchDirection(EStretchDirection::DownOnly)
            [SNew(SBox).WidthOverride(ContactsDesignSize.X).HeightOverride(ContactsDesignSize.Y)
                .Clipping(EWidgetClipping::ClipToBounds)
                [Window]]
        ];
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(ContactsPopup.ToSharedRef(),1100);
    UpdateFlightPanelInput(Panel);
}

void UMissionBriefingDlg::CloseContactsPopup()
{
    if (!ContactsPopup) return;
    if (GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ContactsPopup.ToSharedRef());
    ContactsPopup.Reset();
    if (ContactsPanelWidget) ContactsPanelWidget->RemoveFromParent();
    ContactsPanelWidget = nullptr;
    UpdateFlightPanelInput();
}

void UMissionBriefingDlg::CycleMissionSensor()
{
    APlayerController* SensorPC = GetOwningPlayer();
    if (SensorPC && (StarshatterInputBindings::IsModifierDown(SensorPC,TEXT("Shift")) || StarshatterInputBindings::IsModifierDown(SensorPC,TEXT("Control")))) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    if (auto* S=P->GetSensor()) { if (S->GetMode()>=ESensorMode::PST) P->DropTarget(); else P->SetSensorMode(S->GetMode()==ESensorMode::GM?ESensorMode::PAS:static_cast<ESensorMode>(static_cast<int32>(S->GetMode())+1)); }
}

void UMissionBriefingDlg::MissionSensorGround()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    if(P->IsAirborne() && P->GetSensor() && P->GetSensorMode()<ESensorMode::PST) P->SetSensorMode(ESensorMode::GM);
}

void UMissionBriefingDlg::ReleaseSensorRangeUp() { bSensorRangeUpHeld = false; }
void UMissionBriefingDlg::ReleaseSensorRangeDown() { bSensorRangeDownHeld = false; }

void UMissionBriefingDlg::MissionSensorRangeUp()
{
    if (bSensorRangeUpHeld) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    if (auto* S=P->GetSensor()) {
        bSensorRangeUpHeld = true;
        const double Before = S->GetBeamRange();
        S->IncreaseRange();
        UE_LOG(LogTemp, Display, TEXT("[SensorRange] Up %.0f -> %.0f metres"), Before, S->GetBeamRange());
    }
}

void UMissionBriefingDlg::MissionSensorRangeDown()
{
    if (bSensorRangeDownHeld) return;
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    if (auto* S=P->GetSensor()) {
        bSensorRangeDownHeld = true;
        const double Before = S->GetBeamRange();
        S->DecreaseRange();
        UE_LOG(LogTemp, Display, TEXT("[SensorRange] Down %.0f -> %.0f metres"), Before, S->GetBeamRange());
    }
}

void UMissionBriefingDlg::MissionEMCONUp()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->SetEMCON(P->GetEMCON()+1);
}

void UMissionBriefingDlg::MissionEMCONDown()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->SetEMCON(P->GetEMCON()-1);
}

void UMissionBriefingDlg::LockMissionClosest()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->LockTarget(ESimObject::SHIP,true,false);
}

void UMissionBriefingDlg::LockMissionHostile()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->LockTarget(ESimObject::SHIP,true,true);
}

void UMissionBriefingDlg::LockMissionThreat()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->LockTarget(ESimObject::SHOT,true,true);
}

void UMissionBriefingDlg::CycleMissionSubsystem()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation=Sim::GetSim(); Ship* P=Simulation?Simulation->GetPlayerShip():nullptr;
    if (!P || P->IsDead()) return;
    P->CycleSubTarget(1);
}

void UMissionBriefingDlg::CycleMissionSubsystemPrevious()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* S=Sim::GetSim();Ship* P=S?S->GetPlayerShip():nullptr;
    if(P && !P->IsDead()){P->CycleSubTarget(-1);}
}

void UMissionBriefingDlg::LockMissionHostileThreat()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* S=Sim::GetSim();Ship* P=S?S->GetPlayerShip():nullptr;
    if(P && !P->IsDead()){P->LockTarget(ESimObject::SHOT,false,true);}
}

namespace
{
bool TrackFixedMissionContact(AActor* Actor, Ship* Player, SimRegion* Region)
{
    if (!IsValid(Actor) || !Player || !Region) return false;
    if (const auto* Waypoint = Cast<AWaypointActor>(Actor))
    {
        FMissionObjectData Data;
        if ((Waypoint->bAsteroidFieldContact || !Waypoint->NamedLocationType.IsEmpty()) &&
            ReadMissionObject(Actor, Player, Region, Data))
            return Player->SetFixedAutoTrackPoint(OtherHand(Waypoint->LegacyLocation), Data.Name);
    }
    if (const auto* Visual = Cast<ANativeAsteroidActor>(Actor))
        if (const Asteroid* Rock = Visual->ResolveContact(Region))
            return Player->SetFixedAutoTrackPoint(Rock->GetLocation(),
                FString::Printf(TEXT("Asteroid %02d"), Visual->GetContactIndex() + 1));
    if (const auto* Visual = Cast<AShipActor>(Actor))
        if (Ship* Station = Visual->GetRuntimeShip(); Station && Region->GetShips().contains(Station) &&
            Station->IsStatic() && !Station->IsDead())
            return Player->SetFixedAutoTrackPoint(Station->GetLocation(), ANSI_TO_TCHAR(Station->GetName()));
    return false;
}
}

void UMissionBriefingDlg::ToggleMissionAutoTrack()
{
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (!Player) return;
    if (Player->IsAutoTrackEngaged())
    {
        Player->SetAutoTrack(false);
        ResetTravelSpeed();
        return;
    }
    if (TrackFixedMissionContact(SelectedMissionTarget.Get(), Player, Simulation->GetActiveRegion()) ||
        Player->SetAutoTrack(true)) return;

    const auto* Contact = SimObject::ToShip(Player->GetTarget());
    if (Contact && Contact->GetRegion() != Player->GetRegion())
        RadioView::Message("Auto Track unavailable. Target is in another sector.");
    else if (Player->GetSensorMode() == ESensorMode::GM)
        RadioView::Message("Auto Track unavailable in Ground Map. Switch to Standard radar and lock the drone.");
    else if (!Contact || !Player->GetSensor() || !Player->GetSensor()->IsTracking(Player->GetTarget()))
        RadioView::Message("Auto Track unavailable. Acquire a radar lock first.");
    else
        RadioView::Message("Auto Track unavailable in the current flight state.");
}

void UMissionBriefingDlg::ToggleMissionAutoNav()
{
    UE_LOG(LogTemp, Display, TEXT("[AutoNavInput] Started; controls=%d paused=%d"),
        CanUseFighterHUD() ? 1 : 0, GetWorld() && GetWorld()->IsPaused() ? 1 : 0);
    if (!CanUseFighterHUD() || !GetWorld() || GetWorld()->IsPaused()) return;
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
    if (!Player || !Region || !Region->GetShips().contains(Player) || Player->IsDead()) return;
    if (LastAutoNavInputFrame == GFrameCounter) return;
    LastAutoNavInputFrame = GFrameCounter;
    if (Player->GetInbound())
    {
        Player->SetAutoLand(!Player->IsAutoLandEngaged());
        SyncMissionNavigationTarget();
        return;
    }
    if (Player->IsAutoNavEngaged())
    {
        Player->SetAutoNav(false);
        return;
    }
    if (Player->IsAutoTrackEngaged())
    {
        Player->SetAutoTrack(false);
        return;
    }
    if (!TrackFixedMissionContact(SelectedMissionTarget.Get(), Player, Region)) Player->SetAutoNav(true);
}


void UMissionBriefingDlg::SyncMissionNavigationTarget()
{
    if (!bLiveMissionStarted || !GetWorld()) return;
    Sim* LiveSim = Sim::GetSim();
    Ship* Pilot = LiveSim ? LiveSim->GetPlayerShip() : nullptr;
    SimRegion* ActiveRegion = LiveSim ? LiveSim->GetActiveRegion() : nullptr;
    if (!Pilot || !ActiveRegion || !ActiveRegion->GetShips().contains(Pilot) || !Pilot->GetElement()) return;
    InboundSlot* Arrival=Pilot->GetInbound();
    FlightDeck* RecoveryDeck=Arrival?Arrival->GetDeck():nullptr;
    const Ship* RecoveryCarrier=RecoveryDeck?RecoveryDeck->GetCarrier():nullptr;
    if(Arrival && Arrival->Cleared() && RecoveryCarrier)
    {
        // Recovery owns ILS guidance, not the pilot's manually selected contact.
        if(!bRecoveryTargetSelected)
            for(TActorIterator<AShipActor> It(GetWorld());It;++It)
                if(It->GetRuntimeShip()==RecoveryCarrier)
                {
                    if(SelectedMissionTarget.Get()!=*It) SelectMissionContact(*It);
                    bRecoveryTargetSelected=SelectedMissionTarget.Get()==*It;
                    break;
                }
        return;
    }
    bRecoveryTargetSelected=false;
    if (Pilot->GetFixedAutoTrackPoint()) return;
    Instruction* RoutePoint = Pilot->GetNextNavPoint();
    const bool Engaged = Pilot->IsAutoNavEngaged();
    const bool AutoChanged = Engaged && (!bAutoNavSelectionActive || AutoNavSelectedRoutePoint != RoutePoint);
    if (!Engaged) bAutoNavSelectionActive = false;
    if (!RoutePoint) { AutoNavSelectedRoutePoint = nullptr; return; }
    const int32 RouteIndex = Pilot->GetNavIndex(RoutePoint);
    AWaypointActor* SelectedWaypoint = Cast<AWaypointActor>(SelectedMissionTarget.Get());
    const bool OwnWaypoint = SelectedWaypoint && SelectedWaypoint->ElementIdentity == Pilot->GetElement()->GetIdentity();
    bool CompletedSelection = false;
    if (OwnWaypoint && SelectedWaypoint->WaypointIndex != RouteIndex) {
        List<Instruction>& Plan = Pilot->GetFlightPlan();
        const int32 PreviousIndex = SelectedWaypoint->WaypointIndex - 1;
        if (PreviousIndex >= 0 && PreviousIndex < Plan.size()) {
            Instruction* Previous = Plan.at(PreviousIndex);
            CompletedSelection = Previous && Previous->GetStatus() > INSTRUCTION_STATUS::ACTIVE;
        }
    }
    // A completed selected waypoint follows the route even in manual flight.
    // Updating target display never engages autonav or modifies the route.
    const bool InitialSelection = !SelectedMissionTarget.IsValid() && AutoNavSelectedRoutePoint != RoutePoint &&
        Pilot->GetFlightPhase() == EOPSMode::ACTIVE && RouteIndex > 0;
    if (!AutoChanged && !CompletedSelection && !InitialSelection) return;
    const TArray<AActor*> Candidates = GetSelectableMissionContacts();
    AActor* Destination = nullptr;
    if (!OwnWaypoint && RoutePoint->GetAction()!=EInstruction::Vector && RoutePoint->GetAction()!=EInstruction::RTB) {
        if (SimObject* Object = RoutePoint->GetTarget()) {
            for (TActorIterator<AShipActor> It(GetWorld()); It; ++It)
                if (It->GetRuntimeShip() == Object && Candidates.Contains(*It)) { Destination = *It; break; }
        }
    }
    if (!Destination) {
        for (TActorIterator<AWaypointActor> It(GetWorld()); It; ++It)
            if (It->ElementIdentity == Pilot->GetElement()->GetIdentity() &&
                It->WaypointIndex == RouteIndex && Candidates.Contains(*It)) { Destination = *It; break; }
    }
    if (!Destination) return;
    SelectMissionContact(Destination);
    if (SelectedMissionTarget.Get() == Destination) {
        AutoNavSelectedRoutePoint = RoutePoint;
        bAutoNavSelectionActive = Engaged;
        UE_LOG(LogTemp, Display, TEXT("[NavTargetSync] Waypoint=%d Actor=%s Auto=%d"), RouteIndex, *Destination->GetName(), Engaged ? 1 : 0);
    }
}


void UMissionBriefingDlg::ToggleQuantumTravel()
{
    if (QuantumPopup) { CloseQuantumTravel(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    Ship* QuantumPlayer = Sim::GetSim() ? Sim::GetSim()->GetPlayerShip() : nullptr;
    if (!QuantumPlayer || !QuantumPlayer->GetQuantumDrive()) return;
    APlayerController* PC = GetOwningPlayer();
    if (!PC) return;
    ClearMissionRotationInput();
    if (MissionCameraRig) MissionCameraRig->LookX = MissionCameraRig->LookY = MissionCameraRig->RangeInput = 0;
    TWeakObjectPtr<UMissionBriefingDlg> Owner(this);
    auto Content = SNew(SQuantumTravelPopup)
        .ResolveShip([Owner](){Sim* S=Sim::GetSim();return Owner.IsValid() && Owner->bLiveMissionStarted && S ? S->GetPlayerShip() : nullptr;})
        .CanOperate([Owner](){return Owner.IsValid() && Owner->bLiveMissionStarted && Owner->GetWorld() && !Owner->GetWorld()->IsPaused() && !Owner->PendingTravelLevel;})
        .OnClose(FSimpleDelegate::CreateWeakLambda(this,[this](){CloseQuantumTravel();}))
        .OnExitMenuRequested(FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::ToggleMissionMenu));
    AddFloatingPanel(QuantumPopup, Content, TEXT("Quantum / Farcaster Navigation"), 3, FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseQuantumTravel));
}

void UMissionBriefingDlg::CloseQuantumTravel()
{
    if (!QuantumPopup) return;
    RemoveFloatingPanel(QuantumPopup);
}

void UMissionBriefingDlg::ClearTravelPresentation(bool bStopUpdates)
{
    if (bStopUpdates && GetWorld()) GetWorld()->GetTimerManager().ClearTimer(TravelPresentationTimer);
    CloseQuantumTravel();
    if (QuantumCameraPresentation) QuantumCameraPresentation->Reset();
    QuantumCameraPresentation.Reset();
    bTravelPresentationUnavailable=false; PreviousPresentedWarp=1; PreviousQuantumPhase=QuantumDrive::ACTIVE_READY; PresentedQuantumTraveler=nullptr;
    if (GetWorld() && GetWorld()->GetGameViewport() && TravelTransition.IsValid()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(TravelTransition.ToSharedRef());
    TravelTransition.Reset(); PresentedTravelRegion=nullptr; PendingTravelPackage.Empty(); TravelRevealAt=0;
    AtmosphereTravelFade = 0.f;
    bAtmosphereTravel = false;
    bAtmosphereDescent = false;
    if (PendingTravelLevel)
    {
        PendingTravelLevel->OnLevelShown.RemoveDynamic(this,&UMissionBriefingDlg::HandleTravelSystemShown);
        PendingTravelLevel->SetShouldBeVisible(false); PendingTravelLevel->SetShouldBeLoaded(false); PendingTravelLevel->SetIsRequestingUnloadAndRemoval(true);
        PendingTravelLevel=nullptr;
    }
}

void UMissionBriefingDlg::UpdateTravelPresentation(float DeltaSeconds)
{
    if (!bLiveMissionStarted || !GetWorld() || MissionSceneCover.IsValid())
    { if (QuantumCameraPresentation) QuantumCameraPresentation->Reset(); return; }
    Sim* Simulation=Sim::GetSim(); Ship* Pilot=Simulation?Simulation->GetPlayerShip():nullptr;
    SimRegion* Region=Pilot?Pilot->GetRegion():nullptr;
    if (!Pilot || !Region || Pilot->IsDead() || Pilot->IsDying()) { ClearTravelPresentation(false); return; }
    if (PresentedQuantumTraveler!=Pilot)
    {
        if (QuantumCameraPresentation) QuantumCameraPresentation->Reset();
        PresentedQuantumTraveler=Pilot; PreviousPresentedWarp=1; PreviousQuantumPhase=QuantumDrive::ACTIVE_READY;
    }
    auto* Runtime=GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>();
    const FString Package=Region->GetSystem()?FString(TEXT("/Game/Maps/"))+UTF8_TO_TCHAR(Region->GetSystem()->GetName()):FString();
    const int TransitionType = Pilot->GetTransitionType();
    const bool bEnteringAtmosphere = TransitionType == Ship::TRANSITION_DROP_ORBIT;
    const bool bLeavingAtmosphere = TransitionType == Ship::TRANSITION_MAKE_ORBIT;
    const bool bOrbitTransition = bEnteringAtmosphere || bLeavingAtmosphere;
    const bool bSurfaceSwap = PresentedTravelRegion && PresentedTravelRegion != Region &&
        PresentedTravelRegion->GetSystem() == Region->GetSystem() &&
        PresentedTravelRegion->IsAirSpace() != Region->IsAirSpace();

    if (bOrbitTransition)
    {
        bAtmosphereTravel = true;
        bAtmosphereDescent = bEnteringAtmosphere;
        constexpr float FadeInSeconds = 2.0f;
        AtmosphereTravelFade = FMath::SmoothStep(0.f, FadeInSeconds,
            FadeInSeconds - Pilot->GetTransitionTimeRemaining());
    }
    else if (bSurfaceSwap)
    {
        bAtmosphereTravel = true;
        bAtmosphereDescent = Region->IsAirSpace();
        AtmosphereTravelFade = 1.f;
    }
    else if (bAtmosphereTravel && !GetWorld()->IsPaused())
    {
        constexpr float FadeOutSeconds = 2.0f;
        AtmosphereTravelFade = FMath::Max(0.f, AtmosphereTravelFade - DeltaSeconds / FadeOutSeconds);
        bAtmosphereTravel = AtmosphereTravelFade > 0.f;
    }

    if (PresentedTravelRegion != Region)
    {
        if (PresentedTravelRegion)
        {
            CloseQuantumTravel(); SelectedMissionTarget.Reset(); SelectedMissionTargetName=FText::GetEmpty(); bMissionTargetInspection=false;
            if (!bSurfaceSwap)
            {
                MissionPlayerCameraActor.Reset(); MissionPlayerCameraSearchTime=0; MissionPlayerCameraDistance=0;
                if (MissionCameraRig) MissionCameraRig->Reset(GetOwningPlayer());
            }
            if (Runtime) Runtime->RefreshTravelPresentation(nullptr, bSurfaceSwap);
            UE_LOG(LogTemp,Display,TEXT("[Travel] Presentation arrival %hs"),Region->GetName());
        }
        PresentedTravelRegion=Region;
    }
    if (!PendingTravelLevel && Package.Equals(MissionSystemPackage,ESearchCase::IgnoreCase)) bTravelPresentationUnavailable=false;
    if (!PendingTravelLevel && !Package.IsEmpty() && !Package.Equals(MissionSystemPackage,ESearchCase::IgnoreCase) && Package!=PendingTravelPackage)
    {
        PendingTravelPackage=Package;
        bTravelPresentationUnavailable=true;
        if (FPackageName::DoesPackageExist(Package))
        {
            bool Started=false;
            PendingTravelLevel=ULevelStreamingDynamic::LoadLevelInstance(GetWorld(),Package,FVector::ZeroVector,FRotator::ZeroRotator,Started);
            if (Started && PendingTravelLevel)
            {
                TravelLoadStarted=GetWorld()->GetTimeSeconds();
                PendingTravelLevel->OnLevelShown.AddDynamic(this,&UMissionBriefingDlg::HandleTravelSystemShown);
                PendingTravelLevel->SetShouldBeLoaded(true); PendingTravelLevel->SetShouldBeVisible(true);
            }
            else { PendingTravelLevel=nullptr; UE_LOG(LogTemp,Error,TEXT("[Travel] Could not stream %s"),*Package); }
        }
        else UE_LOG(LogTemp,Error,TEXT("[Travel] Destination map missing: %s"),*Package);
    }
    if (PendingTravelLevel)
    {
        if (PendingTravelLevel->IsLevelVisible()) HandleTravelSystemShown();
        if (PendingTravelLevel && GetWorld()->GetTimeSeconds()-TravelLoadStarted>30)
        {
            UE_LOG(LogTemp,Error,TEXT("[Travel] Destination presentation timed out: %s"),*PendingTravelPackage);
            PendingTravelLevel->OnLevelShown.RemoveDynamic(this,&UMissionBriefingDlg::HandleTravelSystemShown);
            PendingTravelLevel->SetShouldBeVisible(false);PendingTravelLevel->SetShouldBeLoaded(false);PendingTravelLevel->SetIsRequestingUnloadAndRemoval(true);PendingTravelLevel=nullptr;
        }
    }
    // A failed stream is not an endless loading state. Keep the live simulation
    // and panels available after timeout; the current native builder follows it.
    const bool Loading = PendingTravelLevel != nullptr;
    Ship* TravelSource = ResolveQuantumPresentationShip(Pilot);
    QuantumDrive* Drive = TravelSource->GetQuantumDrive();
    const int32 DrivePhase=Drive ? Drive->ActiveState() : QuantumDrive::ACTIVE_READY;
    const double Warp=TravelSource->GetWarpFactor();
    EQuantumPresentationPhase CameraPhase=EQuantumPresentationPhase::Idle;
    if (Loading) CameraPhase=EQuantumPresentationPhase::Loading;
    else if (DrivePhase==QuantumDrive::ACTIVE_COUNTDOWN) CameraPhase=EQuantumPresentationPhase::Countdown;
    else if (DrivePhase==QuantumDrive::ACTIVE_PREWARP) CameraPhase=EQuantumPresentationPhase::Departure;
    else if (DrivePhase==QuantumDrive::ACTIVE_POSTWARP || GetWorld()->GetTimeSeconds()<TravelRevealAt) CameraPhase=EQuantumPresentationPhase::Arrival;
    else if (Warp>1.01) CameraPhase=Warp>=PreviousPresentedWarp ? EQuantumPresentationPhase::Departure : EQuantumPresentationPhase::Arrival;
    if (!QuantumCameraPresentation) QuantumCameraPresentation=MakeShared<FQuantumCameraPresentation>();
    const bool Aborted = !Loading && DrivePhase==QuantumDrive::ACTIVE_READY && Warp<=1.01 &&
        (PreviousQuantumPhase==QuantumDrive::ACTIVE_COUNTDOWN || PreviousQuantumPhase==QuantumDrive::ACTIVE_PREWARP);
    if (Aborted || bAtmosphereTravel || (bTravelPresentationUnavailable && !PendingTravelLevel)) QuantumCameraPresentation->Reset();
    else QuantumCameraPresentation->Update(GetOwningPlayer(),GetWorld()->IsPaused()?0.f:DeltaSeconds,CameraPhase,
        MissionCameraRig ? static_cast<int32>(MissionCameraRig->Mode) : INDEX_NONE);
    PreviousPresentedWarp=Warp; PreviousQuantumPhase=DrivePhase;
    const bool Transit = bAtmosphereTravel || Warp>1.01 || Loading ||
        GetWorld()->GetTimeSeconds()<TravelRevealAt || QuantumCameraPresentation->IsVisible();
    if (Transit)
    {
        CloseQuantumTravel();
        if (!TravelTransition.IsValid() && GetWorld()->GetGameViewport())
        {
            TravelTransition=SNew(STravelTransition);
            GetWorld()->GetGameViewport()->AddViewportWidgetContent(TravelTransition.ToSharedRef(),1800);
        }
        if (TravelTransition.IsValid())
        {
            if (bAtmosphereTravel && !Loading)
                TravelTransition->UpdateAtmosphere(AtmosphereTravelFade, bAtmosphereDescent);
            else
                TravelTransition->Update(GetWorld()->IsPaused()?0.f:DeltaSeconds,Warp,
                    Loading,UTF8_TO_TCHAR(Region->GetName()),bTravelPresentationUnavailable && !PendingTravelLevel);
        }
    }
    else if (TravelTransition.IsValid())
    {
        if(GetWorld()->GetGameViewport())GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(TravelTransition.ToSharedRef());
        TravelTransition.Reset();
    }
}

void UMissionBriefingDlg::HandleTravelSystemShown()
{
    if (!PendingTravelLevel || !bLiveMissionStarted || !GetWorld()) return;
    ASystemSceneBuilder* Builder=nullptr;
    for(TActorIterator<ASystemSceneBuilder> It(GetWorld());It;++It)
        if(It->GetLevel()==PendingTravelLevel->GetLoadedLevel()){Builder=*It;break;}
    if(!Builder)return;
    auto* Simulation=Sim::GetSim();
    auto* Region=Simulation?Simulation->GetActiveRegion():nullptr;
    if(!Region || !Region->GetSystem())return;
    // Streamed maps may have no authored target names and BuildOnBeginPlay off.
    // Initialize from the arrived simulation system instead of waiting forever.
    Builder->EnsureMissionSystem(Region->GetSystem());
    if(Builder->GetSpawnedBodies().IsEmpty())return;
    if(auto* Runtime=GetGameInstance()->GetSubsystem<USSWRuntimeSubsystem>())Runtime->RefreshTravelPresentation(Builder);
    if(MissionSystemLevel)
    {
        MissionSystemLevel->OnLevelShown.RemoveDynamic(this,&UMissionBriefingDlg::HandleMissionSystemLevelShown);
        MissionSystemLevel->SetShouldBeVisible(false);MissionSystemLevel->SetShouldBeLoaded(false);MissionSystemLevel->SetIsRequestingUnloadAndRemoval(true);
    }
    MissionSystemLevel=PendingTravelLevel;
    MissionSystemPackage=PendingTravelPackage;
    bTravelPresentationUnavailable=false;
    PendingTravelLevel->OnLevelShown.RemoveDynamic(this,&UMissionBriefingDlg::HandleTravelSystemShown);
    PendingTravelLevel=nullptr;
    TravelRevealAt=GetWorld()->GetTimeSeconds()+1.5;
    UE_LOG(LogTemp,Display,TEXT("[Travel] Destination system presentation ready: %s"),*MissionSystemPackage);
}

void UMissionBriefingDlg::StartLiveSessionUpdates()
{
    if (!GetWorld()) return;
    FTimerManagerTimerParameters TimerParameters;
    TimerParameters.bLoop=true;
    TimerParameters.bMaxOncePerFrame=true;
    GetWorld()->GetTimerManager().SetTimer(TravelPresentationTimer,
        FTimerDelegate::CreateWeakLambda(this,[this]()
        {
            if (!GetWorld() || !bLiveMissionStarted) return;
            UpdateLiveMission();
            if (bLiveMissionStarted) UpdateTravelPresentation(GetWorld()->GetDeltaSeconds());
        }),0.000001f,TimerParameters);
}

void UMissionBriefingDlg::ToggleFighterInformationPanel()
{
    if(CanUseFighterHUD() && FighterHUDDetails.IsValid())FighterHUDDetails->ToggleInformationPanel();
}

void UMissionBriefingDlg::ToggleSkills()
{
    if (SkillsPopup) { CloseSkills(); return; }
    if (!CanOpenFlightPanel() || !FlightPanelCanvas) return;
    ClearMissionRotationInput();
    SkillsWidget = CreateWidget<USkillsDlg>(GetOwningPlayer(),
        ResolveFlightPopupClass<USkillsDlg>(GetGameInstance(), TEXT("UI.SkillsPopupClass")));
    if (SkillsWidget) AddFloatingPanel(SkillsPopup, SkillsWidget->TakeWidget(), TEXT("Skills"), 2,
        FSimpleDelegate::CreateUObject(this, &UMissionBriefingDlg::CloseSkills));
}
void UMissionBriefingDlg::CloseSkills()
{
    RemoveFloatingPanel(SkillsPopup); SkillsWidget = nullptr;
}

void UMissionBriefingDlg::ToggleShipSkins()
{
    if(ShipSkinPopup){CloseShipSkins();return;}
    if(!CanOpenFlightPanel() || !FlightPanelCanvas)return;
    ClearMissionRotationInput();
    ShipSkinWidget=CreateWidget<UShipSkinDlg>(GetOwningPlayer(),ResolveFlightPopupClass<UShipSkinDlg>(GetGameInstance(),TEXT("UI.ShipSkinPopupClass")));
    if(ShipSkinWidget)AddFloatingPanel(ShipSkinPopup,ShipSkinWidget->TakeWidget(),TEXT("SKIN - Spectral Khromatic Integrated Nanocoating"),2,FSimpleDelegate::CreateUObject(this,&UMissionBriefingDlg::CloseShipSkins));
}
void UMissionBriefingDlg::CloseShipSkins()
{
    RemoveFloatingPanel(ShipSkinPopup);ShipSkinWidget=nullptr;
}
