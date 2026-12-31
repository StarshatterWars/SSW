/*=============================================================================
    Project:        Starshatter Wars
    Studio:         Fractal Dev Studios
    Copyright:      (c) 2025-2026.

    SUBSYSTEM:      Stars.exe
    FILE:           MenuDlg.h
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    Main Menu dialog (legacy MenuDlg) implementation for Unreal UMG.

    CHANGE NOTE (OPTIONS HUB)
    =========================
    Audio/Video/Controls/Keyboard/Joystick/Mods are now managed exclusively by
    UOptionsScreen via a WidgetSwitcher. Therefore:

      - MenuDlg no longer binds or routes any "Video", "Controls", or "Mod" buttons.
      - MenuDlg exposes ONLY one Options entry point: ShowOptionsScreen().
      - Sub-option navigation is handled entirely within OptionsScreen.

=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "BaseScreen.h"
#include "MenuDlg.generated.h"

class UButton;
class UTextBlock;
class UWidgetTree;

// Legacy forward decls:
class Starshatter;
class Campaign;
class UMenuScreen;
class UMultiplayerDlg;

UCLASS()
class STARSHATTERWARS_API UMenuDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    UMenuDlg(const FObjectInitializer& ObjectInitializer);

protected:
    // Bind once (preferred for delegates)
    virtual void NativeOnInitialized() override;

    // Use for per-show refresh / gating re-eval
    virtual void NativeConstruct() override;
    virtual void NativeDestruct() override;
    TSharedPtr<SWidget> Operations;
    void CloseOperations();
    void StartAttractVideo();
    void StopAttractVideo();
    void ApplyModernActionStyles();
    UFUNCTION() void OnAttractOpened(FString Url);
    UFUNCTION() void OnAttractFailed(FString Url);
    UPROPERTY(Transient) TObjectPtr<class UMediaPlayer> AttractPlayer;
    UPROPERTY(Transient) TObjectPtr<class UMediaTexture> AttractTexture;
    UPROPERTY(Transient) TObjectPtr<UImage> AttractPicture;
    bool bAttractOpenRequested=false;
    virtual TSharedRef<SWidget> RebuildWidget() override;
    void BuildModernMenu();
    void RefreshIdentityLabels();
    void RefreshClockLabels();
    void HandleMenuClock(uint64 UniverseSecondsNow);
    void BindMenuClock();

public:
    void Show() override;
    virtual void Hide() override;
    virtual void SetVisibility(ESlateVisibility InVisibility) override;
    virtual void ExecFrame(double DeltaTime) override;

    void RefreshFromPlayerState();
    void ApplyMenuGating();
    void EnableMenuButtons(bool bEnable);

    // Manager/router (set this when you create the widget)
    UPROPERTY(BlueprintReadWrite, Category = "Menu", meta = (ExposeOnSpawn = "true"))
    TObjectPtr<UMenuScreen> Manager = nullptr;

protected:
    // ------------------------------------------------------------
    // UMG Widgets (names must match Blueprint widget names exactly)
    // ------------------------------------------------------------

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnStart;
    UPROPERTY(Transient) TObjectPtr<UButton> BtnFreeMode;
    UPROPERTY(Transient) TObjectPtr<UButton> BtnTestMission;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnCampaign;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnMission;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnPlayer;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnMulti;

    // Deprecated Blueprint binding; removed from the main menu at runtime:
    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnOptions;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnTac;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> BtnQuit;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> DescriptionText;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UTextBlock> VersionText;

    UPROPERTY(Transient) TObjectPtr<UTextBlock> PlayerIdentityText = nullptr;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> CampaignIdentityText = nullptr;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> UniverseTimeText = nullptr;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> CampaignTimeText = nullptr;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> UnitText = nullptr;

protected:
    // ------------------------------------------------------------
    // Runtime state
    // ------------------------------------------------------------

    Starshatter* Stars = nullptr;
    Campaign* CampaignPtr = nullptr;

    bool bFirstRun_NoPlayerSave = false;
    bool bHasCampaignSelected = true;
    bool bDelegatesBound = false;
    bool bDesignerGameButton = false;
    bool bDesignerTacButton = false;
    bool bDesignerExitButton = false;

    UPROPERTY(Transient)
    TObjectPtr<UMultiplayerDlg> MultiplayerScreen = nullptr;

    // Hover “alt text”
    FString AltStart;
    FString AltCampaign;
    FString AltMission;
    FString AltMulti;
    FString AltPlayer;
    FString AltOptions;
    FString AltTac;
    FString AltQuit;

protected:
    // ------------------------------------------------------------
    // Binding + lifecycle helpers
    // ------------------------------------------------------------

    void BindUMGDelegates();

    void SetButtonEnabled(UButton* Button, bool bEnable);

    void ClearDescription();
    void SetDescription(const FString& Text);

protected:
    // ------------------------------------------------------------
    // Click handlers (MUST be UFUNCTION for AddDynamic/AddUniqueDynamic)
    // ------------------------------------------------------------

    UFUNCTION() void OnStart();
    UFUNCTION() void OnFreeMode();
    UFUNCTION() void OnTestMission();
    UFUNCTION() void OnCampaign();
    UFUNCTION() void OnMission();
    UFUNCTION() void OnPlayer();
    UFUNCTION() void OnMultiplayer();

    // SINGLE entry point:
    UFUNCTION() void OnOptions();

    UFUNCTION() void OnTacReference();
    UFUNCTION() void OnQuit();

    // ------------------------------------------------------------
    // Hover handlers (MUST be UFUNCTION for AddDynamic/AddUniqueDynamic)
    // ------------------------------------------------------------

    UFUNCTION() void OnButtonEnter_Start();
    UFUNCTION() void OnButtonExit_Start();

    UFUNCTION() void OnButtonEnter_Campaign();
    UFUNCTION() void OnButtonExit_Campaign();

    UFUNCTION() void OnButtonEnter_Mission();
    UFUNCTION() void OnButtonExit_Mission();

    UFUNCTION() void OnButtonEnter_Player();
    UFUNCTION() void OnButtonExit_Player();

    UFUNCTION() void OnButtonEnter_Multi();
    UFUNCTION() void OnButtonExit_Multi();

    UFUNCTION() void OnButtonEnter_Options();
    UFUNCTION() void OnButtonExit_Options();

    UFUNCTION() void OnButtonEnter_Tac();
    UFUNCTION() void OnButtonExit_Tac();

    UFUNCTION() void OnButtonEnter_Quit();
    UFUNCTION() void OnButtonExit_Quit();
};
