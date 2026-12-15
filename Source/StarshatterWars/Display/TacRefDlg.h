/*=============================================================================
    Project:        Starshatter Wars (Unreal Port)
    Studio:         Fractal Dev Studios
    Copyright:      (c) 2025-2026.

    SUBSYSTEM:      UI / Tactical Reference
    FILE:           TacRefDlg.h
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    UTacRefDlg implements the Tactical Reference screen.

    KEY FEATURES
    ============
    - Single shared dropdown (ComboBoxString: ShipCombo)
    - Category buttons filter the dropdown contents:
        STATION   -> EShipCategory::Station
        SHIP      -> EShipCategory::CapitalShip
        FIGHTER   -> EShipCategory::Fighter
        TRANSPORT -> EShipCategory::Transport
        FACILITY  -> EShipCategory::Building
    - Weapon button switches to the weapon reference browser

    IMPORTANT
    =========
    - CancelButton is provided by UBaseScreen (not declared here).
    - This class expects EShipCategory and DeriveShipCategoryFromClass() to live in
      GameStructs_System.h (as you described).
    - BindWidgetOptional names MUST match your WBP widget names exactly:
        ShipCombo, StationButton, ShipButton, FighterButton, TransportButton,
        BuildingButton, WeaponButton, TitleText, TxtCaption, TxtStats, TxtDescription

=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "BaseScreen.h"
#include "Engine/DataTable.h"

// EShipCategory + DeriveShipCategoryFromClass(...)
#include "GameStructs_System.h"

#include "TacRefDlg.generated.h"

class WeaponDesign;
class UImage;
class UButton;
class UTextBlock;
class URichTextBlock;
class UComboBoxString;
class UMenuScreen;

struct FShipDesign;
struct FShipWeapon;

UCLASS()
class STARSHATTERWARS_API UTacRefDlg : public UBaseScreen
{
    GENERATED_BODY()

public:
    static void BuildWeaponTexts(const WeaponDesign& Design, FString& Caption, FString& Stats, FString& Description);
    static FString GetGazetteerDisplayName(const FString& Entry);
    static FString GetGazetteerSystemName(const FString& Entry);
    static FString BuildGazetteerDetails(const FString& Entry, const UGameInstance* Instance);
    static void LoadGazetteer(TArray<FString>& Titles, TMap<FString, FString>& Entries, TMap<FString, TArray<FString>>* Images = nullptr, TMap<FString,int32>* Cells = nullptr);
    static void BuildShipTexts(const FShipDesign& Design, FString& Caption, FString& Stats, FString& Description);
    UTacRefDlg(const FObjectInitializer& ObjectInitializer);

    // Menu manager hookup (matches your existing pattern)
    virtual void SetMenuManager(UMenuScreen* InManager);
    virtual void InitializeDlg(UMenuScreen* InManager);

    // Screen lifecycle
    void Show();
    virtual TSharedRef<SWidget> RebuildWidget() override;
    void BuildModernShell();
    void BuildGazetteer(class UVerticalBox& Body);
    void StyleReferenceCombo(UComboBoxString& Combo);
    UFUNCTION() UWidget* MakeReferenceComboItem(FString Item);
    void SetGazetteerVisible(bool bVisible);
    UFUNCTION() void HandleRepairManualClicked();
    UPROPERTY(Transient) TObjectPtr<UButton> RepairManualButton;
    UPROPERTY(Transient) TObjectPtr<UWidget> RepairManualPanel;
    UFUNCTION() void HandleOrionOpsClicked();
    UPROPERTY(Transient) TObjectPtr<UButton> OrionOpsButton;
    UPROPERTY(Transient) TObjectPtr<UWidget> OrionOpsPanel;
    void ShowManual(UWidget* Panel, UButton* Button);
    enum class EGazetteerSection : uint8 { Systems, Factions, Figures };
    static EGazetteerSection GetGazetteerSection(const FString& LoreTitle);
    void SelectGazetteerSection(EGazetteerSection Section);
    UFUNCTION() void HandleGazetteerClicked();
    UFUNCTION() void HandleGazetteerSystems();
    UFUNCTION() void HandleGazetteerFactions();
    UFUNCTION() void HandleGazetteerFigures();
    UFUNCTION() void HandleGazetteerEntry(FString Entry, ESelectInfo::Type Selection);
    UPROPERTY(Transient) TObjectPtr<UWidget> GazetteerPanel;
    UPROPERTY(Transient) TObjectPtr<UWidget> EquipmentSelectors;
    UPROPERTY(Transient) TObjectPtr<UWidget> EquipmentPanel;
    UPROPERTY(Transient) TObjectPtr<UButton> GazetteerButton;
    UPROPERTY(Transient) TObjectPtr<URichTextBlock> GazetteerText;
    UPROPERTY(Transient) TObjectPtr<UTextBlock> GazetteerMapTitle;
    UPROPERTY(Transient) TObjectPtr<class USystemMapPanel> GazetteerMap;
    UPROPERTY(Transient) TObjectPtr<class UScrollBox> GazetteerScroll;
    UPROPERTY(Transient) TObjectPtr<UComboBoxString> GazetteerSelector;
    UPROPERTY(Transient) TArray<TObjectPtr<UButton>> GazetteerSectionButtons;
    UPROPERTY(Transient) TObjectPtr<UWidget> GazetteerMapColumn;
    TArray<FString> GazetteerTitles;
    TMap<FString, FString> GazetteerEntries;
    TMap<FString,TArray<FString>> GazetteerImages;
    TMap<FString,int32> GazetteerCells;
    UPROPERTY(Transient) TObjectPtr<class UUniformGridPanel> GazetteerGallery;
    void RefreshCategoryStyles();
    friend class FModernReferenceScreensTest;
    UPROPERTY(Transient) TObjectPtr<UWidget> ModernShell=nullptr;
    virtual void ExecFrame(double DeltaTime = 0.0) override;

protected:
    UPROPERTY(Transient) TObjectPtr<class UImage> FactionLogo;
    virtual void NativeOnInitialized() override;
    virtual void NativeConstruct() override;
    virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

protected:
    // ---------------------------------------------------------------------
    // Data
    // ---------------------------------------------------------------------
    UPROPERTY(EditDefaultsOnly, Category = "TacRef|Data")
    TObjectPtr<UDataTable> ShipDesignTable = nullptr;

    // Dropdown option index -> DataTable RowName mapping (FILTERED list)
    UPROPERTY(Transient)
    TArray<FName> ShipRowNames;

    UPROPERTY(Transient)
    int32 SelectedShipIndex = INDEX_NONE;

    // Current category filter for ShipCombo
    UPROPERTY(Transient)
    EShipCategory ActiveCategory = EShipCategory::Unknown;
    
    UPROPERTY(Transient)
    EShipEmpire ActiveEmpire = EShipEmpire::NONE;

    // Dropdown option index -> Empire value mapping
    UPROPERTY(Transient)
    TArray<EShipEmpire> EmpireValues;

    // 0 = ship/facility/etc pages, 1 = weapon page
    int32 Mode = 0;

protected:
    // ---------------------------------------------------------------------
    // Widgets (BindWidgetOptional names MUST match the WBP)
    // ---------------------------------------------------------------------

    UPROPERTY(meta = (BindWidgetOptional)) UTextBlock* TitleText = nullptr;

    // Shared dropdown for ships/facilities/etc
    UPROPERTY(meta = (BindWidgetOptional)) UComboBoxString* ShipCombo = nullptr;

    UPROPERTY(meta = (BindWidgetOptional)) UComboBoxString* EmpireCombo = nullptr;

    // Category buttons
    UPROPERTY(meta = (BindWidgetOptional)) UButton* StationButton = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UButton* ShipButton = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UButton* FighterButton = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UButton* TransportButton = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UButton* BuildingButton = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UButton* WeaponButton = nullptr;

    // Output fields (optional; only used if present in WBP)

    UPROPERTY(meta = (BindWidgetOptional)) UTextBlock* TxtDisplayName = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) UTextBlock* TxtCaption = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) URichTextBlock* TxtStats = nullptr;
    UPROPERTY(meta = (BindWidgetOptional)) URichTextBlock* TxtDescription = nullptr;

    UPROPERTY(EditAnywhere, Category = "TacRef|Filters")
    bool bShowSecretDesigns = false;   // dev/debug toggle
protected:
    // ---------------------------------------------------------------------
    // Events
    // ---------------------------------------------------------------------
    UFUNCTION() void HandleCloseClicked();

    UFUNCTION() bool PassesSecretFilter(const FShipDesign& Row) const;

    UFUNCTION() bool PassesEmpireFilter(const FShipDesign& Row) const;

    void PopulateEmpireDropdown();

    UFUNCTION() void HandleStationModeClicked();
    UFUNCTION() void HandleShipModeClicked();
    UFUNCTION() void HandleFighterModeClicked();
    UFUNCTION() void HandleTransportModeClicked();
    UFUNCTION() void HandleBuildingModeClicked();

    UFUNCTION() void HandleWeaponModeClicked();
    UFUNCTION() void HandleShipComboChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    UFUNCTION() void HandleEmpireComboChanged(FString SelectedItem, ESelectInfo::Type SelectionType);
    UFUNCTION() void PopulateEmpireDropdown_AutoDetect(bool bRespectCategory = true, bool bRespectSecret = true);

protected:
    // ---------------------------------------------------------------------
    // Internals
    // ---------------------------------------------------------------------
    friend class FWeaponReferenceTest;
    friend class FFreightManifestTest;
    TArray<FName> WeaponNames;
    bool bPopulatingReference = false;
    void PopulateWeaponDropdown();
    void SelectWeaponByIndex(int32 Index);
    UPROPERTY(meta=(BindWidgetOptional)) UImage* WeaponBeauty = nullptr;
    void PopulateShipDropdown();
    bool PassesCategoryFilter(const FShipDesign& Row) const;

    void SelectShipByIndex(int32 Index);

protected:
    UPROPERTY(Transient)
    TObjectPtr<UMenuScreen> manager = nullptr;
};
