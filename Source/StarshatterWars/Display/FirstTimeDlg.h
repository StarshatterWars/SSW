/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (c) 2025–2026.

    DIALOG:      FirstTimeDlg
    FILE:        FirstTimeDlg.h
    AUTHOR:      Carlos Bott

    OVERVIEW
    ========
    First-time player setup dialog.

    Authoritative-only implementation:
      - Reads/writes FS_PlayerGameInfo via UStarshatterPlayerSubsystem
      - Saves via UStarshatterPlayerSubsystem::SavePlayer(true)
      - Does NOT touch legacy PlayerCharacter or player.cfg
*/

#pragma once

#include "CoreMinimal.h"
#include "BaseScreen.h"
#include "GameStructs.h"                 // FS_PlayerGameInfo + EEMPIRE_NAME
#include "Components/ComboBoxString.h"
#include "FirstTimeDlg.generated.h"

// UMG forward declarations:
class UButton;
class UEditableTextBox;
class UComboBoxString;

class UStarshatterPlayerSubsystem;

UCLASS(BlueprintType, Blueprintable)
class STARSHATTERWARS_API UFirstTimeDlg : public UBaseScreen
{
    GENERATED_BODY()
    friend class FFirstRunPresentationTest;

public:
    UFirstTimeDlg(const FObjectInitializer& ObjectInitializer);

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeConstruct() override;
    virtual void HandleAccept() override;
    virtual void HandleCancel() override;

    UFUNCTION()
    void OnAcceptClicked();

    UFUNCTION()
    void OnCancelClicked();

private:
    UPROPERTY(Transient) TObjectPtr<class UImage> FactionLogo;
    void BuildModernDialog();
    UFUNCTION() void OpenAppearanceEditor();
    void CloseAppearanceEditor();
    UPROPERTY(Transient) TObjectPtr<class UPilotAppearanceDlg> AppearanceEditor;
    UPROPERTY(Transient) TObjectPtr<class UBorder> AppearancePanel;
    UPROPERTY(Transient) TObjectPtr<class UHorizontalBox> ApplicationLayout;
    UPROPERTY(Transient) TObjectPtr<class UButton> OpenAppearanceButton;
    void ShowWelcomeLetter(const FS_PlayerGameInfo& Info);
    UFUNCTION() void ContinueFromWelcomeLetter();
    bool bShowingWelcomeLetter = false;
    UPROPERTY(Transient) TObjectPtr<UWidget> DeniedApplicationForm;
    void BuildBirthCalendar(class UVerticalBox& Parent);
    void RefreshBirthCalendar();
    UFUNCTION() void OnBirthMonthOrYearChanged(FString Option, ESelectInfo::Type SelectionType);
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> HomeSystemCombo;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> GraduatingInstitutionCombo;
    UPROPERTY(Transient) TObjectPtr<UEditableTextBox> NextOfKinEdit;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> BirthYear;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> BirthMonth;
    UPROPERTY(Transient) TObjectPtr<class UNativeWidgetHost> BirthCalendar;
    UPROPERTY(Transient) TObjectPtr<class UTextBlock> BirthDateLabel;
    FDateTime LatestBirthDate = FDateTime(2228, 1, 1);
    FDateTime SelectedBirthDate;
    UFUNCTION() void OnMaleChecked(bool bChecked);
    UFUNCTION() void OnFemaleChecked(bool bChecked);
    void RefreshPilotPreview();
    UFUNCTION() void OnPilotPresetSelected(FString Selection, ESelectInfo::Type SelectionType);
    void UpdatePilotPreviewTransform();
    UFUNCTION() void FocusPilotFace();
    UFUNCTION() void FocusPilotBody();
    UFUNCTION() void AdjustIrisHue(float Value);
    UFUNCTION() void AdjustSkinDetail(float Value);
    UFUNCTION() void AdjustHairMelanin(float Value);
    UFUNCTION() void AdjustHairRedness(float Value);
    UFUNCTION() void SetPilotShaved(bool bShaved);
    void SetPilotPreviewFraming();
    FOrionPilotFaceHair FaceHair;
    bool bPilotFaceCloseUp = false;
    float PilotPreviewZoom = 1.f;
    UPROPERTY(Transient) TObjectPtr<class UVerticalBox> FaceHairControls;
    UFUNCTION() void PreviousPilotPreset();
    UFUNCTION() void NextPilotPreset();
    UFUNCTION() void RotatePilotPreview(float Value);
    UFUNCTION() void AdjustPilotHeight(float Value);
    UFUNCTION() void AdjustPilotBuild(float Value);
    UFUNCTION() void ResetPilotShape();
    UPROPERTY(Transient) TObjectPtr<class UViewport> PilotPreview;
    UPROPERTY(Transient) TObjectPtr<class UTextBlock> PilotPresetLabel;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> PilotPresetPicker;
    bool bRefreshingPilotPresetPicker = false;
    UPROPERTY(Transient) TObjectPtr<class USlider> PilotHeightSlider;
    UPROPERTY(Transient) TObjectPtr<class USlider> PilotBuildSlider;
    UPROPERTY(Transient) TObjectPtr<class USlider> PilotRotationSlider;
    TWeakObjectPtr<AActor> PilotPreviewActor;
    FName PilotPreset;
    int32 PilotPresetIndex = 0;
    UPROPERTY(Transient) TObjectPtr<class UCheckBox> MaleChoice;
    UPROPERTY(Transient) TObjectPtr<class UCheckBox> FemaleChoice;
    UPROPERTY(Transient) TObjectPtr<UEditableTextBox> LastNameEdit;
    UPROPERTY(Transient) TObjectPtr<class UTextBlock> NameError;
    UFUNCTION() UWidget* GenerateEmpireOption(FString Item);
    UFUNCTION() void OnEmpireLogoChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    // UComboBoxString keeps the generated Slate row, not its backing UWidget.
    // Retain those widgets so their brush attributes survive garbage collection.
    UPROPERTY(Transient) TMap<FString, TObjectPtr<UWidget>> EmpireOptionWidgets;
    bool bModernDialogBuilt = false;

    // Helpers
    UStarshatterPlayerSubsystem* GetPlayerSubsystem() const;

    void PopulateDefaultsIfNeeded();
    void PopulateEmpireOptionsIfNeeded();

    // Apply UI -> PlayerInfo (authoritative)
    void ApplyUiToPlayerInfo(FS_PlayerGameInfo& Info) const;

    // Optional: ensure a save exists on first run
    void EnsureMinimalFirstRunDefaults(FS_PlayerGameInfo& Info) const;

    // Map empire combobox index -> EEMPIRE_NAME
    EEMPIRE_NAME EmpireFromComboIndex(int32 Index) const;

private:
    // ------------------------------------------------------------
    // BindWidget controls (must match names in WBP_FirstTimeDlg)
    // ------------------------------------------------------------

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UEditableTextBox> NameEdit;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UEditableTextBox> CallsignEdit;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> EmpireCombo;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UComboBoxString> PlayStyleCombo;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> AcceptBtn;

    UPROPERTY(meta = (BindWidgetOptional))
    TObjectPtr<UButton> CancelBtn;
};
