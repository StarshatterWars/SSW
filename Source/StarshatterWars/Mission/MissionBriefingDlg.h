#pragma once

#include "CoreMinimal.h"
#include "BaseScreen.h"
#include "GameStructs.h"
#include "PanelAttentionState.h"
#include "MissionBriefingDlg.generated.h"

enum class ESSWStationService : uint8;
class UEnhancedInputComponent;
class UInputMappingContext;
class UInputAction;
class SFighterHUDDetails;
class SEngineeringPopup;
class UEngineeringDlg;
class UWeaponsDlg; class UInMissionPanelBase;
class SWeaponsPopup;
class UObjectivesDlg;
class UFlightOpsDlg;
class SNavigationPopup;
class STravelTransition;
class SimRegion;
class UNavigationDlg;
struct FMissionCameraRig;
struct FQuantumCameraPresentation;
struct FInputActionValue;
class QuitView;
class UQuitMissionMenu;
class ACameraActor;
class ULevelStreamingDynamic;
class ULevelSequencePlayer;
class SWidget;
class AActor;
class UMissionPlanner;
class UMenuButton;
class UMenuScreen;
class USizeBox;
class USelectableButtonGroup;
class UPanelWidget;
class UWidgetSwitcher;
class UButton;
class UTextBlock;
class Campaign;
class Mission;
class MissionInfo;

class UMissionObjectiveDlg;
class UMissionPackageDlg;
class UMissionNavDlg;
class UMissionWeaponDlg;

UENUM()
enum class EMissionBriefingMode : uint8
{
    SIT = 0,
    PKG,
    NAV,
    WEP
};

enum class EOrionReadyRoomScreen : uint8;

UCLASS()
class STARSHATTERWARS_API UMissionBriefingDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    bool IsMissionSceneCovered() const { return MissionSceneCover.IsValid(); }
    UMissionWeaponDlg* GetOrionLoadoutEditor() const { return MissionWepPanel; }
    bool OpenOrionReadyRoomTerminal(EOrionReadyRoomScreen Screen, class AOrionReadyRoomTerminal* Terminal = nullptr);
    bool OpenOrionWardrobe(class AStarshatterWarsCharacter& Character);
    bool TryLeaveGroundBriefing(class AStarshatterWarsCharacter& Character, bool bExecute);
    bool HandleOrionWalkthroughEscape(APlayerController& Player);
    bool ToggleOrionInformation(APlayerController& Player);
    bool IsOrionInformationOpen() const { return OrionInformationPopup.IsValid(); }
    bool HandleContactsRadioKey(const FKey& Key);
    void MoveContactsPanel(FVector2D PreviousCursor, FVector2D Cursor);
    UMissionBriefingDlg(const FObjectInitializer& ObjectInitializer);
    TArray<AActor*> GetSelectableMissionContacts() const;
    void SelectMissionContact(AActor* Selected);
    AActor* GetSelectedMissionContact() const { return SelectedMissionTarget.Get(); }

    void SetManager(UMissionPlanner* InManager) { Manager = InManager; }

    virtual void ShowMsnDlg();
    virtual void OnCommit();
    virtual void OnCancel();
    virtual void ExecFrame(double DeltaTime = 0.0) override;

    void SetCampaign(Campaign* InCampaign) { CampaignPtr = InCampaign; }
    void SetMission(Mission* InMission) { MissionPtr = InMission; }
    // Standalone missions are supplied directly, without modifying Campaign::GetCampaign().
    void SetStandaloneMission(Mission* InMission, Campaign* InRepository);
    void ClearStandaloneMission();
    bool IsStandaloneMission() const { return bStandaloneMission; }

    // Menu manager hookup (matches your existing pattern)
    virtual void SetMenuManager(UMenuScreen* InManager);
    virtual void InitializeDlg(UMenuScreen* InManager);

    Mission* GetMissionPtr() const { return MissionPtr; }

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativePreConstruct() override;
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;


    virtual int32 CalcTimeOnTarget() const;

    void SetMode(EMissionBriefingMode NewMode);
    void RefreshHeader();
    void ApplyBriefingPresentation();
    void BuildBriefingChrome();
    void RefreshBriefingTabStyles();
    void ActivateBriefingTab(EMissionBriefingMode Mode);
    UFUNCTION() void HandleBriefingTabHovered();
    UFUNCTION() void OpenBriefingSituation();
    UFUNCTION() void OpenBriefingPackage();
    UFUNCTION() void OpenBriefingNavigation();
    UFUNCTION() void OpenBriefingWeapons();
    UPROPERTY(Transient) TObjectPtr<class USizeBox> BriefingFrame = nullptr;
    UPROPERTY(Transient) TArray<TObjectPtr<UButton>> BriefingTabs;


    // Presentation only: existing Blueprint widget bindings and tab IDs are retained.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MissionBriefing|Presentation")
    bool bModernBriefingPresentation = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MissionBriefing|Presentation", meta = (ClampMin = "32.0", ClampMax = "80.0"))
    float BriefingTabHeight = 48.f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MissionBriefing|Presentation", meta = (ClampMin = "12", ClampMax = "24"))
    int32 BriefingTabFontSize = 16;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MissionBriefing|Presentation")
    FLinearColor BriefingAccentColor = FLinearColor(0.35f, 0.8f, 1.f, 1.f);

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MissionBriefing|Presentation")
    FLinearColor BriefingTextColor = FLinearColor(0.88f, 0.93f, 0.98f, 1.f);

    void CloseEmptySectorPreview(bool bPreserveSimulation = false);
    void HandleSimulationUnloading();
    bool bClosingMissionPreview = false;
    bool StartLiveMission();
    bool bLiveMissionStarted = false;
    bool bTestAgentIntroduced = false;
    bool bPrimaryObjectivesAnnounced = false;
    void CheckStoryFlightEnding();
    FTimerHandle StoryFlightEndingTimer;
    bool bMissionCompleteHandedOff = false;
    bool EnableMissionMenuInput();
    void DisableMissionMenuInput();
    void ToggleMissionMenu();
    void HandleMissionEscape();
    uint64 LastWalkEscapeFrame = MAX_uint64;
    bool bPreviousTargetHeld = false;
    void ReleasePreviousMissionTarget();
    UPROPERTY(Transient) TObjectPtr<UInputAction> EngineeringAction;
    TSharedPtr<SWidget> EngineeringPopup;
    UPROPERTY(Transient) TObjectPtr<UEngineeringDlg> EngineeringPanelWidget;
    void ToggleEngineering();
    void CloseEngineering();
    TSharedPtr<SWidget> WeaponsPopup;
    TSharedPtr<SWidget> FlightPanelToolbar;
    TSharedPtr<SWidget> OrionInformationButtons;
    TSharedPtr<SWidget> OrionInformationPopup;
    void CloseOrionInformation();
    void InstallFlightPanelToolbar();
    TSharedPtr<SWidget> ReferencePopup;
    TSharedPtr<SWidget> LiveOptionsPopup;
    TSharedPtr<SWidget> CargoManifestPopup;
    UPROPERTY(Transient) TObjectPtr<class UCargoManifestDlg> CargoManifestWidget;
    void ToggleCargoManifest();
    void CloseCargoManifest();
    TSharedPtr<SWidget> StationServicesPopup;
    UPROPERTY(Transient) TObjectPtr<class UStationServicesDlg> StationServicesWidget;
    bool bOpeningStationService = false;
    FName StationServicesFacility;
    FName ResolveStationServicesTarget() const;
    bool CanOpenStationServices() const;
    bool CanUseStationServices() const;
    void ToggleStationServices();
    void CloseStationServices();
    void OpenStationService(ESSWStationService Service);
    TSharedPtr<SWidget> ProductionPopup;
    UPROPERTY(Transient) TObjectPtr<class UProductionDlg> ProductionWidget;
    void ToggleProduction();
    void CloseProduction();
    TSharedPtr<SWidget> ShipStorePopup;
    UPROPERTY(Transient) TObjectPtr<class UShipStoreDlg> ShipStoreWidget;
    void ToggleShipStore();
    void CloseShipStore();
    TSharedPtr<SWidget> PlayersPopup;
    TSharedPtr<SWidget> AwardsPopup;
    UPROPERTY(Transient) TObjectPtr<class UAwardsDlg> AwardsWidget;
    void ToggleAwards();
    void CloseAwards();
    TSharedPtr<SWidget> WalletPopup;
    UPROPERTY(Transient) TObjectPtr<class UTransactionDlg> TransactionWidget;
    void ToggleWallet();
    void CloseWallet();
    TSharedPtr<SWidget> GuildsPopup;
    UPROPERTY(Transient) TObjectPtr<class UGuildsDlg> GuildsWidget;
    void ToggleGuilds();
    void CloseGuilds();
    TSharedPtr<SWidget> ShipSkinPopup;
    UPROPERTY(Transient) TObjectPtr<class UShipSkinDlg> ShipSkinWidget;
    void ToggleShipSkins();
    void CloseShipSkins();
    TSharedPtr<SWidget> MiningDronesPopup;
    UPROPERTY(Transient) TObjectPtr<class UMiningDronesDlg> MiningDronesWidget;
    void ToggleMiningDrones();
    void CloseMiningDrones();
    UPROPERTY(Transient) TObjectPtr<class UFlightLogbookDlg> PlayersWidget;
    void TogglePlayers();
    UFlightLogbookDlg* CreatePlayerLogbook();
    void ClosePlayers();
    void ToggleSkills();
    void CloseSkills();
    TSharedPtr<SWidget> SkillsPopup;
    UPROPERTY(Transient) TObjectPtr<class USkillsDlg> SkillsWidget;
    void ToggleHangar();
    void CloseHangar();
    void OpenInsurance(FGuid Hull);
    void CloseInsurance();
    void OpenHangarLoadout(FGuid Hull);
    void OpenHangarFit(FGuid Hull);
    void CloseHangarLoadout();
    void CloseFitting();
    TSharedPtr<SWidget> FittingPopup;
    UPROPERTY(Transient) TObjectPtr<class UShipFitDlg> FittingWidget;
    TSharedPtr<SWidget> LoadoutsPopup;
    UPROPERTY(Transient) TObjectPtr<class ULoadoutsDlg> LoadoutsWidget;
    TSharedPtr<SWidget> HangarPopup;
    TSharedPtr<SWidget> InsurancePopup;
    UPROPERTY(Transient) TObjectPtr<class UHangarDlg> HangarWidget;
    UPROPERTY(Transient) TObjectPtr<class UInsuranceDlg> InsuranceWidget;
    TSharedPtr<SWidget> AgentsPopup;
    UPROPERTY(Transient) TObjectPtr<class UAgentsDlg> AgentsWidget;
    void ToggleAgents();
    void OpenAgentsPanel(bool bOrionOnly);
    void CloseAgents();
    TSharedPtr<SWidget> ContractsPopup;
    UPROPERTY(Transient) TObjectPtr<class UContractsDlg> ContractsWidget;
    void ToggleContracts();
    void CloseContracts();
    TSharedPtr<SWidget> MarketplacePopup;
    UPROPERTY(Transient) TObjectPtr<class UMarketplaceDlg> MarketplaceWidget;
    bool CanOpenMarketplace() const;
    void ToggleMarketplace();
    void CloseMarketplace();
    UPROPERTY(Transient) TObjectPtr<class UFlightTacticalReferenceDlg> FlightReferenceWidget;
    UPROPERTY(Transient) TObjectPtr<class ULiveOptionsDlg> LiveOptionsWidget;
    void ToggleFlightReference();
    void OpenFlightReference(const FString& RepairContext = {}, const FString& RepairFilter = {});
    void CloseFlightReference();
    bool OpenOrionCabinLibrary(class AOrionReadyRoomTerminal* Terminal = nullptr);
    void CloseOrionCabinLibrary();
    TSharedPtr<SWidget> CabinLibraryPopup;
    UPROPERTY(Transient) TObjectPtr<class UFlightTacticalReferenceDlg> CabinReference;
    UPROPERTY(Transient) TObjectPtr<class UFlightLogbookDlg> CabinPlayer;
    UPROPERTY(Transient) TObjectPtr<class UPlayerWardrobeDlg> CabinWardrobe;
    void ToggleLiveOptions();
    void CloseLiveOptions();
    bool CanOpenFlightPanel() const;
    bool CanOpenCameraAndRadio() const;
    void UpdateFlightPanelInput(TSharedPtr<SWidget> Focus = nullptr);
    void AddFloatingPanel(TSharedPtr<SWidget>& Panel, TSharedRef<SWidget> Content, const TCHAR* Title,
        int32 Index, FSimpleDelegate Close, bool bWide = false, double MaxViewportWidthFraction = 1.0);
    void RemoveFloatingPanel(TSharedPtr<SWidget>& Panel);
    TSharedPtr<class SConstraintCanvas> FlightPanelCanvas;
    int32 FlightPanelZ = 0;
    bool bOpeningOrionTerminal = false;
    bool bFlightPanelInput = false;
    bool bFlightPanelPreviousCursor = false;
    TSharedPtr<SWidget> ContactsPopup;
    UPROPERTY(Transient) TObjectPtr<class UContactsDlg> ContactsPanelWidget;
    void CloseContactsPopup();
    TOptional<FVector2D> ContactsPanelPosition;
    UPROPERTY(Transient) TObjectPtr<UInMissionPanelBase> WeaponsPanelWidget;
    void CloseWeaponsPopup();
    UPROPERTY(Transient) TObjectPtr<UInputAction> ObjectivesPanelAction;
    TSharedPtr<SWidget> ObjectivesPopup;
    UPROPERTY(Transient) TObjectPtr<UObjectivesDlg> ObjectivesPanelWidget;
    TSharedPtr<SWidget> IntelPopup;
    UPROPERTY(Transient) TObjectPtr<class UCmdIntelDlg> IntelWidget;
    void ToggleIntelPopup();
    void CloseIntelPopup();
    TSharedPtr<SWidget> MissionPopup;
    UPROPERTY(Transient) TObjectPtr<UObjectivesDlg> MissionPanelWidget;
    void ToggleMissionPopup();
    void CloseMissionPopup();
    UPROPERTY(Transient) TObjectPtr<UFlightOpsDlg> FlightOpsPanelWidget;
    UPROPERTY(Transient) TObjectPtr<UInputAction> FlightOpsPanelAction;
    TSharedPtr<SWidget> FlightOpsPopup;
    void ToggleFlightOpsPopup();
    void OpenFleetReportRecovery(const struct FFleetRadioReport& Report);
    void OpenContracts(FGuid RepairJourney);
    UPROPERTY(Transient) TObjectPtr<class UCarrierRecoveryDlg> FleetReportRecovery;
    void ToggleFleetOperationsPopup();

    UPROPERTY(Transient)
    TObjectPtr<class UFleetOperationsDlg> FleetOperationsWidget;
    void CloseFlightOpsPopup();
    void ToggleObjectivesPopup();
    void CloseObjectivesPopup();
    UPROPERTY(Transient) TObjectPtr<UInputAction> NavMapAction;
    UPROPERTY(Transient) TObjectPtr<UNavigationDlg> NavigationPanelWidget;
    TSharedPtr<SWidget> NavigationPopup;
    void ToggleNavigationPopup();
    void OpenNavigationPanel(TOptional<bool> RegionView);
    void OpenOrionSortieBoard();
    void CloseOrionSortieBoard();
    TSharedPtr<SWidget> OrionSortiePopup;

    UPROPERTY(Transient)
    TObjectPtr<class UOpsSortieDlg> OrionSortieWidget;

    UPROPERTY(Transient)
    TObjectPtr<class UOpsLoadoutDlg> OrionLoadoutWidget;
    void CloseNavigationPopup();
    void ToggleQuantumTravel();
    void CloseQuantumTravel();
    void UpdateTravelPresentation(float DeltaSeconds);
    void StartLiveSessionUpdates();
    void UpdateLiveMission();
    void UpdatePanelAttention();
    FPanelAttentionState PanelAttention;
    bool bPanelAttentionDirty = true;
    double NextPanelAttentionDispatch=0;
    FDelegateHandle PanelDataHandle,PanelAgentHandle;
    void OnPanelDataChanged(const FEconomyState& State);
    friend class FMissionHiddenLiveTickTest;
    friend class FAutolandTargetSelectionTest;
    void ClearTravelPresentation(bool bStopUpdates = true);
    UFUNCTION() void HandleTravelSystemShown();
    UPROPERTY(Transient) TObjectPtr<UInputAction> QuantumMenuAction;
    UPROPERTY(Transient) TObjectPtr<ULevelStreamingDynamic> PendingTravelLevel;
    TSharedPtr<SWidget> QuantumPopup;
    TSharedPtr<STravelTransition> TravelTransition;
    TSharedPtr<FQuantumCameraPresentation> QuantumCameraPresentation;
    bool bTravelPresentationUnavailable = false;
    double PreviousPresentedWarp = 1;
    int32 PreviousQuantumPhase = 0;
    const class Ship* PresentedQuantumTraveler = nullptr;
    FTimerHandle TravelPresentationTimer;
    SimRegion* PresentedTravelRegion = nullptr;
    FString PendingTravelPackage;
    double TravelLoadStarted = 0;
    double TravelRevealAt = 0;
    float AtmosphereTravelFade = 0.f;
    bool bAtmosphereTravel = false;
    bool bAtmosphereDescent = false;
    UPROPERTY(Transient) TObjectPtr<UInputAction> RadioMenuAction;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> RadioChoiceContext;
    UPROPERTY(Transient) TArray<TObjectPtr<UInputAction>> RadioChoiceActions;
    void ToggleFighterRadio();
    void ToggleFlightCameraPanel();
    void ToggleTravelSpeedMenu();
    void ResetTravelSpeed();
    void UpdateFighterRadioInput();
    void SelectFighterRadio(int32 Number);
    void SelectFighterRadio0();
    void SelectFighterRadio1();
    void SelectFighterRadio2();
    void SelectFighterRadio3();
    void SelectFighterRadio4();
    void SelectFighterRadio5();
    void SelectFighterRadio6();
    void SelectFighterRadio7();
    void SelectFighterRadio8();
    void SelectFighterRadio9();
    UPROPERTY(Transient) TObjectPtr<UInputAction> GearToggleAction;
    void ToggleMissionGear();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionThrottleAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionThrottleZeroAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionThrottleFullAction;
    void OnMissionThrottleStep(const FInputActionValue& Value);
    void OnMissionThrottleZero();
    void ApplyMissionRotation(int32 Axis, float Value);
    void ApplyMissionTranslation(int32 Axis, float Value);
    void ApplyMissionAugmenter(bool Enabled);
    void ClearMissionRotationInput();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionStrafeAction;
    void OnMissionStrafe(const FInputActionValue& Value);
    void ReleaseMissionStrafe();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionForwardThrustAction;
    void OnMissionForwardThrust(const FInputActionValue& Value);
    void ReleaseMissionForwardThrust();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionVerticalThrustAction;
    void OnMissionVerticalThrust(const FInputActionValue& Value);
    void ReleaseMissionVerticalThrust();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionAugmenterAction;
    void OnMissionAugmenter();
    void ReleaseMissionAugmenter();

    void ApplyMissionShields(int32 Command);
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionShieldsUpAction;
    void OnMissionShieldsUp();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionShieldsDownAction;
    void OnMissionShieldsDown();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionShieldsFullAction;
    void OnMissionShieldsFull();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionShieldsZeroAction;
    void OnMissionShieldsZero();

    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionPitchAction;
    void OnMissionPitch(const FInputActionValue& Value);
    void ReleaseMissionPitch();
    void ToggleMouseSteering();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionYawAction;
    void OnMissionYaw(const FInputActionValue& Value);
    void ReleaseMissionYaw();
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionRollAction;
    void OnMissionRoll(const FInputActionValue& Value);
    void ReleaseMissionRoll();

    void OnMissionThrottleFull();
    void ApplyMissionThrottle(double Amount, bool bRelative);

    void PreviousMissionTarget();
    void NextMissionTarget();
    void CycleMissionTarget(int32 Direction);
    void UpdateMissionTargetCamera();
    TSharedPtr<class FStationPA> StationPA;
    bool UpdateOrionReadyingRoom(APlayerController& PC, Ship& Player);
    void CloseOrionReadyingRoom();
    void StartOrionBriefing(APlayerController& PC, class AStarshatterWarsCharacter& Character);
    void ShowOrionBriefingCaptions(const FString& SpeakerPreset);
    void AdvanceOrionBriefingCaption();
    void ClearOrionBriefingCaptions();
    TSharedPtr<SWidget> OrionBriefingCaptionOverlay;
    TSharedPtr<class STextBlock> OrionBriefingCaption;
    TWeakObjectPtr<class UAudioComponent> OrionBriefingAudio;
    float OrionRecordedCaptionScale = 0.f;
    int32 OrionRecordedCaptionPages = 0;
    TArray<FString> OrionCaptionPages;
    int32 OrionCaptionIndex = 0;
    FTimerHandle OrionCaptionTimer;
    void BindMissionCameraInput();
    void OnMissionCameraCommand(const FInputActionValue& Value, int32 Command);
    void ExecuteMissionCameraCommand(int32 Command);
    void ReleaseMissionCameraCommand(const FInputActionValue& Value, int32 Command);
    void CycleMissionViewObject();
    TSharedPtr<FMissionCameraRig> MissionCameraRig;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> MissionCameraContext;
    UPROPERTY(Transient) TArray<TObjectPtr<UInputAction>> MissionCameraActions;
    void ToggleMissionCameraView();
    bool bMissionTargetInspection = false;
    TWeakObjectPtr<AActor> MissionPlayerCameraActor;
    TWeakObjectPtr<APawn> OrionReadyingPawn;
    TArray<TWeakObjectPtr<APawn>> OrionReadyingCrew;
    UPROPERTY(Transient) TObjectPtr<ULevelStreamingDynamic> OrionBriefingRoom;
    UPROPERTY(Transient) TObjectPtr<ULevelStreamingDynamic> OrionStarboardBriefingRoom;
    TWeakObjectPtr<ULevelSequencePlayer> OrionBriefingPlayer;
    FTransform OrionBriefingOrigin;
    double OrionBriefingLoadDeadline = 0.0;
    bool bAttemptedOrionBriefing = false;
    bool bOrionBriefingPlaying = false;
    bool bOrionBriefingStarted = false;
    bool bBriefingWaitingForSceneReveal = false;
    bool BriefingMaterialsReady(double Now);
    TWeakObjectPtr<class ANpcPilotCharacter> PreparedPresenter;
    FString PreparedSpeaker;
    TArray<TWeakObjectPtr<class UPrimitiveComponent>> BriefingPrimitives;
    TSet<TWeakObjectPtr<class UMaterialInterface>> BriefingMaterials;
    TSet<TWeakObjectPtr<class UTexture>> BriefingTextures;
    TSet<TWeakObjectPtr<class UTexture>> BriefingResourceRetries;
    double BriefingWarmupStart = -1.;
    double BriefingReadySince = -1.;
    TWeakObjectPtr<class ALevelSequenceActor> OrionBriefingSequence;
    TWeakObjectPtr<AActor> OrionBriefingSeat;
    TWeakObjectPtr<APawn> PreviousReadyingPawn;
    bool bGroundBriefingReleased = false;
    bool bGroundBriefingRoom = false;
    bool bSuspendedReadyingFlightInput = false;
    FBox MissionPlayerLocalBounds = FBox(ForceInit);
    double MissionPlayerCameraSearchTime = 0;
    double MissionPlayerCameraDistance = 0;
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionCameraViewAction;
    void OnTargetZoom(const FInputActionValue& Value);
    void ToggleFighterHUD();
    void ToggleFighterCautionPanel();
    void ToggleFighterInformationPanel();
    UPROPERTY(Transient) TObjectPtr<UInputAction> HUDInformationAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> HUDWarningsAction;
    void ToggleFighterWeaponsPanel();
    UPROPERTY(Transient) TObjectPtr<UInputAction> WeaponsPanelAction;
    void CycleFighterMFDLeft();
    void CycleFighterMFDRight();
    void CycleFighterWeapon();
    void CycleMissionSensor();
    void MissionSensorGround();
    bool bSensorRangeUpHeld = false;
    bool bSensorRangeDownHeld = false;
    void ReleaseSensorRangeUp();
    void ReleaseSensorRangeDown();
    void MissionSensorRangeUp();
    void MissionSensorRangeDown();
    void MissionEMCONUp();
    void MissionEMCONDown();
    void LockMissionClosest();
    void LockMissionHostile();
    void LockMissionThreat();
    void CycleMissionSubsystem();
    void CycleMissionSubsystemPrevious();
    void LockMissionHostileThreat();
    void FireMissionPrimary();
    void FireMissionSecondary();
    void FireMissionDecoy();
    void LaunchMissionProbe();
    void CycleMissionPrimary();
    void CycleMissionSecondary();
    void CycleMissionPattern();
    void CycleMissionSweep();
    void DropMissionWeaponTarget();
    void ToggleContactsPanel();
    void ToggleMissionAutoNav();
    void ToggleMissionAutoTrack();
    void SyncMissionNavigationTarget();
    uint64 LastRadioInputFrame = MAX_uint64;
    uint64 LastAutoNavInputFrame = MAX_uint64;
    class Instruction* AutoNavSelectedRoutePoint = nullptr; // comparison only
    bool bRecoveryTargetSelected = false;
    bool bAutoNavSelectionActive = false;
    UPROPERTY(Transient) TArray<TObjectPtr<UInputAction>> MissionWeaponActions;
    bool CanUseFighterHUD() const;
    bool CanShowFighterHUD() const;
    TSharedPtr<SFighterHUDDetails> FighterHUDDetails;
    UPROPERTY(Transient) TObjectPtr<UInputAction> FighterMFDLeftAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> FighterMFDRightAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> FighterWeaponCycleAction;
    bool bFighterHUDVisible = true;
    TSharedPtr<SWidget> FighterHUDPanels;
    UPROPERTY(Transient) TObjectPtr<UInputAction> FighterHUDToggleAction;
    double MissionTargetZoomDistance = 1.0;
    UPROPERTY(Transient) TObjectPtr<UInputAction> MissionTargetZoomAction;
    TWeakObjectPtr<AActor> SelectedMissionTarget;
    FText SelectedMissionTargetName;
    FBox SelectedMissionTargetLocalBounds = FBox(ForceInit);
    TSharedPtr<SWidget> MissionTargetOverlay;
    FTimerHandle MissionTargetCameraTimer;
    double MissionTargetLastUpdate = 0.0;
    void HandleMissionMenuAction(uintptr_t Action);
    UPROPERTY(Transient) TObjectPtr<UEnhancedInputComponent> MissionMenuInput;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> MissionMenuContext;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> MissionTargetContext;
    UPROPERTY(Transient) TObjectPtr<UInputAction> PreviousMissionTargetAction;
    UPROPERTY(Transient) TObjectPtr<UInputAction> NextMissionTargetAction;
    bool bAddedMissionMenuContext = false;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> FighterInputContext;
    UPROPERTY(Transient) TObjectPtr<UInputMappingContext> AutoNavInputContext;
    bool bAddedFighterInputContext = false;
    UPROPERTY(EditDefaultsOnly, Category="Mission|Pause Menu")
    TSubclassOf<UQuitMissionMenu> QuitMissionMenuClass;
    QuitView* MissionQuitMenu = nullptr;

    UFUNCTION()
    void HandleMissionSystemLevelShown();
    void PrepareMissionSystem();
    void FailMissionStartup();
    void RevealMissionSunWhenCameraReady();
    void ResumeMissionLoadingGC();
    void CloseMissionLoadingMovie();
    bool IsMissionCameraReady(APlayerController* PC, double Now);
    FTimerHandle MissionSystemPrepareTimer;
    FTimerHandle MissionSunRevealTimer;
    TArray<TWeakObjectPtr<AActor>> MissionSunHiddenActors;
    int32 MissionCameraReadyChecks = 0;
    double MissionCameraStableSince = -1.0;
    double MissionSceneFadeSince = -1.0;
    float MissionLoadProgress = 0.f;
    bool bOwnsMissionLoadingGCPause = false;

    UPROPERTY(Transient)
    TObjectPtr<ULevelStreamingDynamic> MissionSystemLevel = nullptr;
    UPROPERTY(Transient)
    TObjectPtr<ACameraActor> MissionPreviewCamera = nullptr;
    TWeakObjectPtr<AActor> PreviousMissionViewTarget;
    FString MissionSystemPackage;
    TSharedPtr<SWidget> MissionSceneCover;
    UPROPERTY(Transient) TObjectPtr<class UMediaPlayer> MissionLoadingPlayer;
    UPROPERTY(Transient) TObjectPtr<class UMediaTexture> MissionLoadingTexture;
    TSharedPtr<class IInputProcessor> MissionLoadingMovieInput;
    bool bMissionLoadingMovieSkipped = false;
    TArray<TWeakObjectPtr<AActor>> PreviewHiddenActors;
    void BuildMenuButtons();
    void RefreshMenuSelection();
    void InitializeSubPanels();

    UFUNCTION()
    void OnMenuToggleSelected(UMenuButton* SelectedButton);

    UFUNCTION()
    void OnMenuToggleHovered(UMenuButton* HoveredButton);

    UFUNCTION()
    void HandleAcceptClicked();

    UFUNCTION()
    void HandleCancelClicked();

protected:
    UPROPERTY(Transient)
    TObjectPtr<UMenuScreen> manager = nullptr;

protected:
    UPROPERTY(BlueprintReadOnly, Category = "Campaign")
    FS_Campaign CurrentCampaignData;

    UPROPERTY(BlueprintReadOnly, Category = "Campaign")
    bool bHasCurrentCampaign = false;

protected:
    UPROPERTY(meta = (BindWidgetOptional))
    USizeBox* RootSizeBox = nullptr;
    
    UPROPERTY(meta = (BindWidgetOptional))
    class UTextBlock* TitleText;
    
    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionNameText = nullptr;

    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionSystemText = nullptr;

    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionSectorText = nullptr;

    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionTimeStartText = nullptr;

    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionTimeTargetText = nullptr;

    UPROPERTY(BlueprintReadOnly, Category = "MissionBriefing|Widgets", meta = (BindWidgetOptional))
    UTextBlock* MissionTimeTargetLabelText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* PlayerNameText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* GameTimeText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* MissionTPlusText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* CurrentLocationText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* CurrentUnitText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* PlayerScoreText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UWidgetSwitcher* MissionSwitcher = nullptr;

    UPROPERTY(EditAnywhere, Category = "MissionBriefing|UI")
    TSubclassOf<UMenuButton> MenuButtonClass;

    UPROPERTY(meta = (BindWidgetOptional))
    USelectableButtonGroup* MenuToggleGroup = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UVerticalBox* MenuButtonContainer = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UButton* MissionButton = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UButton* ReturnButton = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* MissionButtonText = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UTextBlock* ReturnButtonText = nullptr;

    // Switcher child panels
    UPROPERTY(meta = (BindWidgetOptional))
    UMissionObjectiveDlg* MissionSituationPanel = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UMissionPackageDlg* MissionPackagePanel = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UMissionNavDlg* MissionNavPanel = nullptr;

    UPROPERTY(meta = (BindWidgetOptional))
    UMissionWeaponDlg* MissionWepPanel = nullptr;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MissionBriefing|Options")
    bool bDisableWeaponTabInNetLobby = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MissionBriefing|Options")
    bool bDisableTabsWhenMissionNotOK = true;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MissionBriefing|Options")
    bool bShowTimeOnTarget = true;

    UPROPERTY()
    TArray<UMenuButton*> AllMenuButtons;

    UPROPERTY()
    TArray<FString> MenuItems = { TEXT("SIT"), TEXT("PKG"), TEXT("NAV"), TEXT("WEP") };

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MissionBriefing|State")
    EMissionBriefingMode CurrentMode = EMissionBriefingMode::SIT;

    UMissionPlanner* Manager = nullptr;
    Campaign* CampaignPtr = nullptr;
    Mission* MissionPtr = nullptr;
    MissionInfo* InfoPtr = nullptr;
    bool bStandaloneMission = false;
    Campaign* StandaloneRepository = nullptr;
    int32 PackageIndex = -1;

private:
    static FText ToTextFromUtf8(const char* Utf8);
    UMissionPlanner* MissionScreen = nullptr;
    EMissionBriefingMode CurrentScreen = EMissionBriefingMode::SIT;

    UFUNCTION() void HandleGameTimers();
    UFUNCTION() void HandleUniverseSecondTick(uint64 UniverseSecondsNow);
    UFUNCTION() void HandleUniverseMinuteTick(uint64 UniverseSecondsNow);
    UFUNCTION() void HandleCampaignTPlusChanged(uint64 UniverseSecondsNow, uint64 TPlusSeconds);
};
