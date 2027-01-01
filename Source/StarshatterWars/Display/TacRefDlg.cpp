/*=============================================================================
    Project:        Starshatter Wars (Unreal Port)
    Studio:         Fractal Dev Studios
    Copyright:      (c) 2025-2026.

    SUBSYSTEM:      UI / Tactical Reference
    FILE:           TacRefDlg.cpp
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    Implements UTacRefDlg.

    FILTERING MODEL
    ===============
    - All category buttons re-use the same dropdown (ShipCombo).
    - The dropdown is repopulated from ShipDesignTable each time the category
      changes, filtering rows by:
          DeriveShipCategoryFromClass(FShipDesign::ShipClass)

    NOTES
    =====
    - CancelButton is owned by UBaseScreen; this file binds to it safely.
    - This preserves your existing workflow:
        Show() -> PopulateShipDropdown() -> SelectShipByIndex()
    - Weapon mode browses the runtime weapon registry and legacy catalog.

=============================================================================*/

#include "TacRefDlg.h"
#include "AtmosphereDisplay.h"
#include "FleetRegister.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Engine/Texture2D.h"
#include "Components/NativeWidgetHost.h"
#include "ShipSystemIcon.h"
#include "Brushes/SlateColorBrush.h"
#include "FactionInsignia.h"
#include "ModernMenuLayout.h"
#include "MissionUIStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/ScaleBox.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "WeaponDesign.h"
#include "WeaponDesignRegistry.h"
#include "Bitmap.h"
#include "Ship.h"
#include "Components/Image.h"
#include "TacticalReferenceActor.h"
#include "SystemMapPanel.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "StarSystem.h"
#include "OrbitalRegion.h"
#include "Engine/GameInstance.h"
#include "Engine/DataTable.h"
#include "RepairManual.h"
#include "OrionOpsManual.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/Paths.h"
#include "EngineUtils.h"

#include "MenuScreen.h"
#include "GameStructs.h"
#include "GameStructs_System.h"

// UMG
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/RichTextBlock.h"
#include "Components/ComboBoxString.h"

DEFINE_LOG_CATEGORY_STATIC(LogTacRefDlg, Log, All);

// -----------------------------------------------------------------------------
// Minimal weapon grouping helpers (optional)
// -----------------------------------------------------------------------------
static FString NormalizeWeaponGroupLabel(const FShipWeapon& W)
{
    if (!W.GroupName.IsEmpty())
        return W.GroupName.ToUpper();

    const FString Type = W.DesignName.ToLower();
    const FString Wep = W.WeaponType.ToLower();

    if (Type.Contains(TEXT("beam")) || Wep.Contains(TEXT("laser")))
        return TEXT("LASER");

    if (Type.Contains(TEXT("missile")) || Wep.Contains(TEXT("mk")) || Wep.Contains(TEXT("nike")))
        return TEXT("MISSILE");

    if (Type.Contains(TEXT("bolt")) || Wep.Contains(TEXT("phalanx")) || Wep.Contains(TEXT("vanguard")))
        return TEXT("PDB");

    return TEXT("WEAPON");
}

// -----------------------------------------------------------------------------

UTacRefDlg::UTacRefDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    Mode = 0;
    SelectedShipIndex = INDEX_NONE;
    ActiveCategory = EShipCategory::Unknown;
}

void UTacRefDlg::SetMenuManager(UMenuScreen* InManager)
{
    manager = InManager;
}

void UTacRefDlg::InitializeDlg(UMenuScreen* InManager)
{
    manager = InManager;

    UE_LOG(LogTacRefDlg, Warning, TEXT("[TacRefDlg] InitializeDlg: manager=%s ShipDesignTable=%s ShipCombo=%s"),
        manager ? TEXT("VALID") : TEXT("NULL"),
        ShipDesignTable ? TEXT("VALID") : TEXT("NULL"),
        ShipCombo ? TEXT("VALID") : TEXT("NULL"));
}

void UTacRefDlg::NativeOnInitialized()
{
    Super::NativeOnInitialized();

    // CancelButton is inherited from BaseScreen:
    if (CancelButton)     CancelButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleCloseClicked);

    // Category buttons (names match your WBP)
    if (StationButton)    StationButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleStationModeClicked);
    if (ShipButton)       ShipButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleShipModeClicked);
    if (FighterButton)    FighterButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleFighterModeClicked);
    if (TransportButton)  TransportButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleTransportModeClicked);
    if (BuildingButton)   BuildingButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleBuildingModeClicked);

    if (WeaponButton)     WeaponButton->OnClicked.AddDynamic(this, &UTacRefDlg::HandleWeaponModeClicked);

    // Dropdown
    if (ShipCombo)
        ShipCombo->OnSelectionChanged.AddDynamic(this, &UTacRefDlg::HandleShipComboChanged);

    if (EmpireCombo)
    {
        EmpireCombo->OnSelectionChanged.AddDynamic(this, &UTacRefDlg::HandleEmpireComboChanged);
        PopulateEmpireDropdown_AutoDetect(true, true);
    }

    UE_LOG(LogTacRefDlg, Log, TEXT("[TacRefDlg] NativeOnInitialized: Bound buttons/combobox (where available)"));
}

void UTacRefDlg::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
    Super::NativeTick(MyGeometry, InDeltaTime);
    ExecFrame();
}

void UTacRefDlg::Show()
{
    UE_LOG(LogTacRefDlg, Warning, TEXT("[TacRefDlg] Show: BEGIN"));

    // Default to SHIP category (capital ships) on open:
    Mode = 0;
    ActiveCategory = EShipCategory::CapitalShip;

    PopulateShipDropdown();

    if (SelectedShipIndex == INDEX_NONE && ShipRowNames.Num() > 0)
        SelectedShipIndex = 0;

    SelectShipByIndex(SelectedShipIndex);

    UE_LOG(LogTacRefDlg, Warning, TEXT("[TacRefDlg] Show: DONE options=%d sel=%d cat=%d"),
        ShipRowNames.Num(), SelectedShipIndex, (int32)ActiveCategory);
}

void UTacRefDlg::ExecFrame(double /*DeltaTime*/)
{
    // Optional per-frame logic
}

bool UTacRefDlg::PassesCategoryFilter(const FShipDesign& Row) const
{
    // Unknown means "no filter"
    if (ActiveCategory == EShipCategory::Unknown)
        return true;

    return (Row.Category == ActiveCategory);
}

// -----------------------------------------------------------------------------
// Dropdown population (filtered by ActiveCategory)
// -----------------------------------------------------------------------------
void UTacRefDlg::PopulateShipDropdown()
{
    RefreshCategoryStyles();
    if (EmpireCombo) EmpireCombo->SetIsEnabled(true);
    if (WeaponBeauty) WeaponBeauty->SetVisibility(ESlateVisibility::Collapsed);
    ShipRowNames.Reset();

    if (!ShipCombo)
    {
        UE_LOG(LogTacRefDlg, Error, TEXT("[TacRefDlg] PopulateShipDropdown: ShipCombo is NULL (BindWidget failed)"));
        return;
    }

    ShipCombo->ClearOptions();

    if (!ShipDesignTable)
    {
        UE_LOG(LogTacRefDlg, Error, TEXT("[TacRefDlg] PopulateShipDropdown: ShipDesignTable is NULL"));
        return;
    }

    TArray<FName> RowNames = ShipDesignTable->GetRowNames();
    if (RowNames.Num() == 0)
    {
        UE_LOG(LogTacRefDlg, Warning, TEXT("[TacRefDlg] PopulateShipDropdown: no rows"));
        return;
    }

    // Sort by DisplayName (preserves your current behavior)
    RowNames.Sort([this](const FName& A, const FName& B)
        {
            const FShipDesign* RA = ShipDesignTable->FindRow<FShipDesign>(A, TEXT("Sort"), false);
            const FShipDesign* RB = ShipDesignTable->FindRow<FShipDesign>(B, TEXT("Sort"), false);

            const FString SA = RA ? RA->DisplayName : A.ToString();
            const FString SB = RB ? RB->DisplayName : B.ToString();
            return SA < SB;
        });

    // Build filtered options
    for (const FName& RowName : RowNames)
    {
        const FShipDesign* Row = ShipDesignTable->FindRow<FShipDesign>(RowName, TEXT("PopulateShipDropdown"), false);
        if (!Row)
            continue;

        if (!PassesCategoryFilter(*Row))
            continue;

        if (!PassesSecretFilter(*Row))
            continue;

        if (!PassesEmpireFilter(*Row))     // if you already added empire filtering
            continue;

        // Label format: "CR COURAGEOUS" (or just DisplayName)
        const FString Label =
            Row->Abrv.IsEmpty()
            ? Row->DisplayName
            : FString::Printf(TEXT("%s %s"), *Row->Abrv, *Row->DisplayName);

        ShipCombo->AddOption(Label);
        ShipRowNames.Add(RowName);
    }

    // Ensure selection valid
    if (ShipRowNames.Num() > 0)
    {
        if (!ShipRowNames.IsValidIndex(SelectedShipIndex))
            SelectedShipIndex = 0;

        ShipCombo->SetSelectedIndex(SelectedShipIndex);
    }
    else
    {
        SelectedShipIndex = INDEX_NONE;
    }

    UE_LOG(LogTacRefDlg, Log, TEXT("[TacRefDlg] PopulateShipDropdown: cat=%d options=%d"),
        (int32)ActiveCategory, ShipRowNames.Num());
}

void UTacRefDlg::HandleShipComboChanged(FString SelectedItem, ESelectInfo::Type SelectionType)
{
    (void)SelectedItem;
    (void)SelectionType;

    if (!ShipCombo || bPopulatingReference)
        return;

    // Resolve index from the selected option label
    const FString Current = ShipCombo->GetSelectedOption();
    const int32 Index = ShipCombo->FindOptionIndex(Current);
    if (Index == INDEX_NONE)
        return;

    if (Mode == 1) { SelectWeaponByIndex(Index); return; }
    SelectedShipIndex = Index;
    SelectShipByIndex(Index);
}

void UTacRefDlg::SelectShipByIndex(int32 Index)
{
    if (!ShipDesignTable)
        return;

    if (!ShipRowNames.IsValidIndex(Index))
        return;

    const FName RowName = ShipRowNames[Index];
    const FShipDesign* Row = ShipDesignTable->FindRow<FShipDesign>(RowName, TEXT("SelectShipByIndex"), false);
    if (!Row)
        return;

    FString Caption, Stats, Desc;
    BuildShipTexts(*Row, Caption, Stats, Desc);
    FString Hulls = FleetRegister::ClassList(FleetRegister::PilotEmpire(GetGameInstance()), RowName);
    if (!Hulls.IsEmpty())
    {
        Hulls.ReplaceInline(TEXT("&"), TEXT("&amp;"));
        Hulls.ReplaceInline(TEXT("<"), TEXT("&lt;"));
        Hulls.ReplaceInline(TEXT(">"), TEXT("&gt;"));
        Desc += TEXT("<Default>") + Hulls + TEXT("</>");
    }
    
    FString FullName;

    if (Row->Abrv.IsEmpty())
    {
        FullName = Row->DisplayName;
    }
    else
    {
        FullName = FString::Printf(TEXT("%s-%s"), *Row->Abrv, *Row->DisplayName);
    }
    if (TxtDisplayName) TxtDisplayName->SetText(FText::FromString(FullName));
    if (TxtCaption)     TxtCaption->SetText(FText::FromString(Caption));
    if (TxtStats)       TxtStats->SetText(FText::FromString(Stats));
    if (TxtDescription) TxtDescription->SetText(FText::FromString(Desc));

    // Show the ship in the tactical viewer.
    if (UWorld* World = GetWorld())
    {
        TActorIterator<ATacticalReferenceActor> Existing(World);
        ATacticalReferenceActor* Viewer = Existing ? *Existing : nullptr;
        if (!Viewer)
        {
            FActorSpawnParameters Params;
            Viewer = World->SpawnActor<ATacticalReferenceActor>(
                ATacticalReferenceActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
        }
        if (Viewer)
        {
            Viewer->ShowShipDesign(*Row);
            if (APlayerController* PC = GetOwningPlayer())
                PC->SetViewTarget(Viewer);
        }
    }
}

void UTacRefDlg::BuildShipTexts(const FShipDesign& Dsn, FString& OutCaption, FString& OutStats, FString& OutDesc)
{
    OutCaption = Dsn.Abrv.IsEmpty()
        ? Dsn.DisplayName
        : FString::Printf(TEXT("%s %s"), *Dsn.Abrv, *Dsn.DisplayName);

    OutDesc = !Dsn.Description.IsEmpty()
        ? Dsn.Description
        : TEXT("NO DESCRIPTION AVAILABLE.");

    auto Num0 = [](double V) { return FString::Printf(TEXT("%.0f"), V); };
    auto Num1 = [](double V) { return FString::Printf(TEXT("%.1f"), V); };

    OutCaption = Dsn.Abrv.IsEmpty()
        ? Dsn.DisplayName
        : FString::Printf(TEXT("%s %s"), *Dsn.Abrv, *Dsn.DisplayName);

    // Description panel: keep simple but styled
    OutDesc = !Dsn.Description.IsEmpty()
        ? FString::Printf(TEXT("<Default>%s</>"), *Dsn.Description)
        : TEXT("<HUD_Muted>NO DESCRIPTION AVAILABLE.</>");

    // Stats panel
    FString S;

    // Big header
    //S += FString::Printf(TEXT("<HUD_Title>%s</>\n\n"), *OutCaption);

    // Overview
    S += TEXT("<HUD_Section>OVERVIEW</>\n");
    S += FString::Printf(TEXT("<HUD_Label>CLASS:</>      <HUD_Value>%s</>\n"), *Dsn.ShipClass);
    S += FString::Printf(TEXT("<HUD_Label>MASS:</>       <HUD_Value>%s</>\n"), *Num0(Dsn.Mass));
    S += FString::Printf(TEXT("<HUD_Label>SCALE:</>      <HUD_Value>%s</>\n"), *Num1(Dsn.Scale));
    S += FString::Printf(TEXT("<HUD_Label>V LIMIT:</>    <HUD_Value>%s</>\n"), *Num0(Dsn.Vlimit));
    S += FString::Printf(TEXT("<HUD_Label>AGILITY:</>    <HUD_Value>%s</>\n"), *Num1(Dsn.Agility));
    S += FString::Printf(TEXT("<HUD_Label>DETECT:</>     <HUD_Value>%s</>\n"), *Num0(Dsn.Detet));
    S += FString::Printf(TEXT("<HUD_Label>REPAIR:</>     <HUD_Value>%d TEAMS</>\n"), Dsn.RepairTeams);

    if (Dsn.CargoCapacity.Tonnes > 0.0)
    {
        FNumberFormattingOptions CapacityFormat;
        CapacityFormat.MaximumFractionalDigits = 2;
        S += FString::Printf(TEXT("<HUD_Label>CARGO CAPACITY:</> <HUD_Value>%s t</>\n"),
            *FText::AsNumber(Dsn.CargoCapacity.Tonnes, &CapacityFormat).ToString());
    }
    if (Dsn.CargoCapacity.PassengerBerths > 0)
        S += FString::Printf(TEXT("<HUD_Label>PASSENGER BERTHS:</> <HUD_Value>%d</>\n"),
            Dsn.CargoCapacity.PassengerBerths);

    // Weapons summary
    if (Dsn.Weapon.Num() > 0)
    {
        TMap<FString, int32> GroupCounts;
        for (const FShipWeapon& W : Dsn.Weapon)
        {
            const FString G = NormalizeWeaponGroupLabel(W);
            GroupCounts.FindOrAdd(G)++;
        }

        S += TEXT("\n<HUD_Section>WEAPONS</>\n");
        for (const auto& KVP : GroupCounts)
        {
            S += FString::Printf(TEXT("<HUD_Indent>%s:</> <HUD_Value>%d</>\n"), *KVP.Key, KVP.Value);
        }
    }
    else
    {
        S += TEXT("\n<HUD_Muted>NO WEAPONS DATA.</>\n");
    }

    OutStats = MoveTemp(S);
}

// -----------------------------------------------------------------------------
// Mode / Category buttons
// -----------------------------------------------------------------------------
void UTacRefDlg::HandleStationModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 0;
    ActiveCategory = EShipCategory::Station;
    PopulateEmpireDropdown_AutoDetect(true, true);
    PopulateShipDropdown();
    SelectShipByIndex(SelectedShipIndex);
}

void UTacRefDlg::HandleShipModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 0;
    ActiveCategory = EShipCategory::CapitalShip;
    PopulateShipDropdown();
    PopulateEmpireDropdown_AutoDetect(true, true);
    SelectShipByIndex(SelectedShipIndex);
}

void UTacRefDlg::HandleFighterModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 0;
    ActiveCategory = EShipCategory::Fighter;
    PopulateShipDropdown();
    PopulateEmpireDropdown_AutoDetect(true, true);
    SelectShipByIndex(SelectedShipIndex);
}

void UTacRefDlg::HandleTransportModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 0;
    ActiveCategory = EShipCategory::Transport;
    PopulateShipDropdown();
    PopulateEmpireDropdown_AutoDetect(true, true);
    SelectShipByIndex(SelectedShipIndex);
}

void UTacRefDlg::HandleBuildingModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 0;
    ActiveCategory = EShipCategory::Building;
    PopulateShipDropdown();
    PopulateEmpireDropdown_AutoDetect(true, true);
    SelectShipByIndex(SelectedShipIndex);
}

void UTacRefDlg::HandleWeaponModeClicked()
{
    SetGazetteerVisible(false);
    Mode = 1;

    PopulateWeaponDropdown();
}

// -----------------------------------------------------------------------------
// Close
// -----------------------------------------------------------------------------
void UTacRefDlg::HandleCloseClicked()
{
    if (manager)
    {
        manager->ShowMenuDlg();
        return;
    }

    RemoveFromParent();
}

bool UTacRefDlg::PassesSecretFilter(const FShipDesign& Row) const
{
    // Non-secret rows always show
    if (!Row.Secret)          // <-- use your actual bool name
        return true;

    // For now: hide all secret designs unless debug toggle enabled
    return bShowSecretDesigns;

    // Later:
    // return bShowSecretDesigns || IsShipClassDiscovered(Row);
}

// -----------------------------------------------------------------------------
// Empire Filtering
// -----------------------------------------------------------------------------
bool UTacRefDlg::PassesEmpireFilter(const FShipDesign& Row) const
{
    if (ActiveEmpire == EShipEmpire::NONE)
        return true;

    // Ships marked as All are visible to every empire filter
    if (Row.ShipEmpire == EShipEmpire::Civilian || Row.ShipEmpire == EShipEmpire::Neutral)
        return true;

    if (Row.ShipEmpire == EShipEmpire::All)
        return true;

    return (Row.ShipEmpire == ActiveEmpire);
}

// -----------------------------------------------------------------------------
// Empire Combo Population
// -----------------------------------------------------------------------------
void UTacRefDlg::PopulateEmpireDropdown()
{
    if (!EmpireCombo)
        return;

    EmpireCombo->ClearOptions();

    // First entry = ALL (no filter)
    EmpireCombo->AddOption(TEXT("ALL"));
    ActiveEmpire = EShipEmpire::NONE;

    // Pull enum values dynamically
    const UEnum* EnumPtr = StaticEnum<EShipEmpire>();
    if (!EnumPtr)
        return;

    const int32 NumEnums = EnumPtr->NumEnums();

    for (int32 i = 0; i < NumEnums - 1; ++i) // -1 skips _MAX
    {
        const EShipEmpire Value = static_cast<EShipEmpire>(EnumPtr->GetValueByIndex(i));

        if (Value == EShipEmpire::NONE)
            continue;

        const FString DisplayName = EnumPtr->GetDisplayNameTextByIndex(i).ToString();
        EmpireCombo->AddOption(DisplayName);
    }

    EmpireCombo->SetSelectedIndex(0);
}

void UTacRefDlg::HandleEmpireComboChanged(FString SelectedItem, ESelectInfo::Type SelectionType)
{
    (void)SelectedItem;
    (void)SelectionType;

    if (!EmpireCombo || Mode == 1)
        return;

    const int32 Index = EmpireCombo->FindOptionIndex(EmpireCombo->GetSelectedOption());
    if (!EmpireValues.IsValidIndex(Index))
        return;

    ActiveEmpire = EmpireValues[Index];
    FactionInsignia::Set(FactionLogo,EmpireCombo->GetSelectedOption(),44.f);

    PopulateShipDropdown();       // ship list respects ActiveEmpire via PassesEmpireFilter
    // Optionally: SelectShipByIndex(SelectedShipIndex);
}

// -----------------------------------------------------------------------------
// Empire Combo (Auto-Detect)
// -----------------------------------------------------------------------------
void UTacRefDlg::PopulateEmpireDropdown_AutoDetect(bool bRespectCategory, bool bRespectSecret)
{
    if (!EmpireCombo || !ShipDesignTable)
        return;

    EmpireCombo->ClearOptions();
    EmpireValues.Reset();

    // Always provide ALL
    EmpireCombo->AddOption(TEXT("ALL"));
    EmpireValues.Add(EShipEmpire::NONE);

    // Gather empires present in the table (optionally respecting other filters)
    TSet<EShipEmpire> Present;

    const TArray<FName> RowNames = ShipDesignTable->GetRowNames();
    for (const FName& RowName : RowNames)
    {
        const FShipDesign* Row = ShipDesignTable->FindRow<FShipDesign>(RowName, TEXT("EmpireDetect"), false);
        if (!Row)
            continue;

        // Respect secret/visibility if your struct has it:
        if (bRespectSecret)
        {
            // If your field name differs, change this line:
            if (Row->Secret) // legacy "secret" flag
                continue;
        }

        // Respect category filter if requested:
        if (bRespectCategory)
        {
            if (!PassesCategoryFilter(*Row))
                continue;
        }

        // Pull the empire (assumes you added a real field in FShipDesign)
        // If your field name differs, change this line:
        const EShipEmpire Emp = Row->ShipEmpire;

        if (Emp != EShipEmpire::NONE)
            Present.Add(Emp);
    }

    // Sort by display name
    const UEnum* EnumPtr = StaticEnum<EShipEmpire>();
    TArray<EShipEmpire> Sorted = Present.Array();

    Sorted.Sort([EnumPtr](const EShipEmpire A, const EShipEmpire B)
        {
            const int64 VA = (int64)A;
            const int64 VB = (int64)B;

            const FString SA = EnumPtr ? EnumPtr->GetDisplayNameTextByValue(VA).ToString() : FString::FromInt((int32)A);
            const FString SB = EnumPtr ? EnumPtr->GetDisplayNameTextByValue(VB).ToString() : FString::FromInt((int32)B);
            return SA < SB;
        });

    // Add options
    for (const EShipEmpire Emp : Sorted)
    {
        const FString Label = EnumPtr
            ? EnumPtr->GetDisplayNameTextByValue((int64)Emp).ToString()
            : FString::Printf(TEXT("Empire %d"), (int32)Emp);

        EmpireCombo->AddOption(Label);
        EmpireValues.Add(Emp);
    }

    // Preserve selection if still valid, otherwise ALL
    int32 SelectIndex = 0;
    for (int32 i = 0; i < EmpireValues.Num(); ++i)
    {
        if (EmpireValues[i] == ActiveEmpire)
        {
            SelectIndex = i;
            break;
        }
    }

    EmpireCombo->SetSelectedIndex(SelectIndex);
}


void UTacRefDlg::PopulateWeaponDropdown()
{
    RefreshCategoryStyles();
    TSet<FName> Names;
    for (const auto& Pair : WeaponDesignRegistry::GetAll()) Names.Add(Pair.Key);
    WeaponNames.Reset();
    for (FName Name : Names)
        if (const auto* D=WeaponDesign::Find(TCHAR_TO_ANSI(*Name.ToString())))
            if (!D->secret || bShowSecretDesigns) WeaponNames.Add(Name);
    WeaponNames.Sort([](FName A,FName B){return A.ToString()<B.ToString();});
    bPopulatingReference = true;
    if (EmpireCombo) EmpireCombo->SetIsEnabled(false);
    if (ShipCombo)
    {
        ShipCombo->ClearOptions();
        for (FName Name : WeaponNames) ShipCombo->AddOption(Name.ToString());
        if (!WeaponNames.IsEmpty()) ShipCombo->SetSelectedIndex(0);
    }
    bPopulatingReference = false;
    // Remove the previous ship preview: legacy weapon pages display weapon artwork.
    if (GetWorld()) for (TActorIterator<ATacticalReferenceActor> It(GetWorld()); It; ++It)
    { It->SetDisplayMesh(nullptr); It->ShowUnavailableMessage(false); }
    SelectWeaponByIndex(WeaponNames.IsEmpty() ? INDEX_NONE : 0);
}

void UTacRefDlg::BuildWeaponTexts(const WeaponDesign& D,FString& Caption,FString& Stats,FString& Description)
{
    Caption=ANSI_TO_TCHAR(D.name.data());
    const TCHAR* Kind=D.damage<1 ? TEXT("OTHER") : D.beam ? TEXT("BEAM") : D.primary ? TEXT("BOLT") :
        D.drone ? TEXT("DRONE") : D.guided ? TEXT("GUIDED MISSILE") : TEXT("MISSILE");
    TArray<FString> Targets;
    if (D.target_type & int32(CLASSIFICATION::DROPSHIPS)) Targets.Add(TEXT("Fighters"));
    if (D.target_type & int32(CLASSIFICATION::STARSHIPS)) Targets.Add(TEXT("Starships"));
    if (D.target_type & int32(CLASSIFICATION::GROUND_UNITS)) Targets.Add(TEXT("Ground units"));
    const FString Damage=D.damage>0 ? FString::Printf(TEXT("%.0f%s"),D.damage*D.charge,D.beam?TEXT("/s"):TEXT("")) : TEXT("None");
    Stats=FString::Printf(TEXT("NAME: %s\nTYPE: %s%s\nTARGETS: %s\nSPEED: %.0f m/s\nRANGE: %.0f m\nDAMAGE: %s"),
        *Caption,Kind,D.turret.length()>0&&D.damage>=1?TEXT(" TURRET"):TEXT(""),
        *FString::Join(Targets,TEXT(", ")),D.speed,D.max_range,*Damage);
    if (!D.primary && D.damage>0) Stats+=FString::Printf(TEXT("\nKILL RADIUS: %.0f m"),D.lethal_radius);
    Description=D.description.length() ? ANSI_TO_TCHAR(D.description.data()) : TEXT("NO DESCRIPTION AVAILABLE.");
}

void UTacRefDlg::SelectWeaponByIndex(int32 Index)
{
    const WeaponDesign* D=WeaponNames.IsValidIndex(Index) ? WeaponDesign::Find(TCHAR_TO_ANSI(*WeaponNames[Index].ToString())) : nullptr;
    FString Caption=TEXT("NO WEAPONS AVAILABLE"),Stats,Description;
    if (D) BuildWeaponTexts(*D,Caption,Stats,Description);
    if (TxtDisplayName) TxtDisplayName->SetText(FText::FromString(Caption));
    if (TxtCaption) TxtCaption->SetText(FText::FromString(Caption));
    if (TxtStats) TxtStats->SetText(FText::FromString(Stats));
    if (TxtDescription) TxtDescription->SetText(FText::FromString(Description));
    if (WeaponBeauty)
    {
        UTexture2D* Image=D&&D->beauty_img ? D->beauty_img->GetTexture() : nullptr;
        WeaponBeauty->SetBrushFromTexture(Image);
        WeaponBeauty->SetVisibility(Image?ESlateVisibility::Visible:ESlateVisibility::Collapsed);
    }
}

TSharedRef<SWidget> UTacRefDlg::RebuildWidget()
{
    BuildModernShell();return Super::RebuildWidget();
}
void UTacRefDlg::BuildModernShell()
{
    if(ModernShell || !WidgetTree || !ShipCombo) return;
    auto Shell=ModernMenuLayout::Build(WidgetTree,TEXT("TACTICAL REFERENCE"),true);
    CancelButton=ModernMenuLayout::AddArrow(WidgetTree,Shell.Actions,CancelButton.Get(),false);
    CancelButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleCloseClicked);
    const auto AddCategoryButton = [&](UButton* Existing, const TCHAR* Caption, EShipSystemIcon Icon)
    {
        UButton* Button = ModernMenuLayout::AddButton(WidgetTree, Shell.Actions, Existing, Caption);
        auto* Host = WidgetTree->ConstructWidget<UNativeWidgetHost>();
        Host->SetContent(SNew(SShipSystemIcon).Icon(Icon));
        Button->SetContent(Host);
        auto* Tip=WidgetTree->ConstructWidget<UTextBlock>();Tip->SetText(FText::FromString(Caption));Tip->SetFont(MissionUIStyle::GetRowFont(13));Tip->SetColorAndOpacity(FLinearColor::White);
        auto* TipFrame=WidgetTree->ConstructWidget<UBorder>();TipFrame->SetBrushColor(MissionUIStyle::PanelBG);TipFrame->SetPadding(FMargin(10,7));TipFrame->SetContent(Tip);Button->SetToolTip(TipFrame);
        return Button;
    };
    StationButton = AddCategoryButton(StationButton, TEXT("Stations"), EShipSystemIcon::Station);
    ShipButton = AddCategoryButton(ShipButton, TEXT("Ships"), EShipSystemIcon::Ship);
    FighterButton = AddCategoryButton(FighterButton, TEXT("Fighters"), EShipSystemIcon::Fighter);
    TransportButton = AddCategoryButton(TransportButton, TEXT("Transports"), EShipSystemIcon::Transport);
    BuildingButton = AddCategoryButton(BuildingButton, TEXT("Buildings"), EShipSystemIcon::Building);
    WeaponButton = AddCategoryButton(WeaponButton, TEXT("Weapons"), EShipSystemIcon::Weapon);
    GazetteerButton = AddCategoryButton(nullptr, TEXT("Gazetteer"), EShipSystemIcon::Gazetteer);
    GazetteerButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleGazetteerClicked);
    StationButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleStationModeClicked);
    ShipButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleShipModeClicked);
    FighterButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleFighterModeClicked);
    TransportButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleTransportModeClicked);
    BuildingButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleBuildingModeClicked);
    WeaponButton->OnClicked.AddUniqueDynamic(this,&UTacRefDlg::HandleWeaponModeClicked);
    auto* Selectors=WidgetTree->ConstructWidget<UHorizontalBox>();
    FactionLogo=WidgetTree->ConstructWidget<UImage>();FactionLogo->SetDesiredSizeOverride(FVector2D(44.f));auto* FactionSlot=Selectors->AddChildToHorizontalBox(FactionLogo);FactionSlot->SetPadding(FMargin(8,0));FactionSlot->SetVerticalAlignment(VAlign_Center);
    auto AddSelector=[&](const TCHAR* Caption,UWidget* Selector)
    {
        if(!Selector) return;
        auto* Label=WidgetTree->ConstructWidget<UTextBlock>();Label->SetText(FText::FromString(Caption));Label->SetFont(MissionUIStyle::GetRowFont(18));Label->SetColorAndOpacity(FLinearColor::White);
        auto* LabelCell=Selectors->AddChildToHorizontalBox(Label);LabelCell->SetVerticalAlignment(VAlign_Center);LabelCell->SetPadding(FMargin(12,0));
        Selector->RemoveFromParent();auto* Cell=Selectors->AddChildToHorizontalBox(Selector);Cell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));Cell->SetPadding(FMargin(0,6,12,6));
    };
    if (EmpireCombo) StyleReferenceCombo(*EmpireCombo);
    StyleReferenceCombo(*ShipCombo);
    AddSelector(TEXT("FACTION"),EmpireCombo);AddSelector(TEXT("DESIGN"),ShipCombo);
    auto* SelectorBand=WidgetTree->ConstructWidget<UBorder>();SelectorBand->SetBrushColor(FLinearColor(0.015f,0.025f,0.038f,1));SelectorBand->SetPadding(FMargin(8));SelectorBand->SetContent(Selectors);
    Shell.Body->AddChildToVerticalBox(SelectorBand)->SetPadding(FMargin(0,0,0,12));
    auto* Main=WidgetTree->ConstructWidget<UHorizontalBox>();Shell.Body->AddChildToVerticalBox(Main)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    EquipmentSelectors=SelectorBand;
    EquipmentPanel=Main;
    // The transparent center preserves the existing world-rendered ship and orbit/zoom controls.
    auto* PreviewFrame=WidgetTree->ConstructWidget<UBorder>();PreviewFrame->SetBrushColor(FLinearColor(0.01f,0.015f,0.02f,1));PreviewFrame->SetPadding(FMargin(5));
    auto* Preview=WidgetTree->ConstructWidget<UVerticalBox>();
    if(!TxtDisplayName) TxtDisplayName=WidgetTree->ConstructWidget<UTextBlock>();else TxtDisplayName->RemoveFromParent();
    TxtDisplayName->SetFont(MissionUIStyle::GetHeaderFont(26));TxtDisplayName->SetColorAndOpacity(FLinearColor::White);TxtDisplayName->SetJustification(ETextJustify::Center);
    auto* NameBand=WidgetTree->ConstructWidget<UBorder>();NameBand->SetBrushColor(FLinearColor(0.015f,0.025f,0.038f,1));NameBand->SetContent(TxtDisplayName);Preview->AddChildToVerticalBox(NameBand);
    auto* Cutout=WidgetTree->ConstructWidget<UBorder>();Cutout->SetBrushColor(FLinearColor::Transparent);Cutout->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    if(!WeaponBeauty) WeaponBeauty=WidgetTree->ConstructWidget<UImage>();else WeaponBeauty->RemoveFromParent();
    WeaponBeauty->SetVisibility(ESlateVisibility::Collapsed);
    auto* ArtScale=WidgetTree->ConstructWidget<UScaleBox>();ArtScale->SetStretch(EStretch::ScaleToFit);ArtScale->SetContent(WeaponBeauty);Cutout->SetContent(ArtScale);Preview->AddChildToVerticalBox(Cutout)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    // Border only: four opaque strips enclose a transparent preview, never covering the model.
    PreviewFrame->SetBrushColor(FLinearColor::Transparent);PreviewFrame->SetContent(Preview);
    auto* FramedPreview=WidgetTree->ConstructWidget<UOverlay>();
    auto* PreviewOverlaySlot=FramedPreview->AddChildToOverlay(PreviewFrame);PreviewOverlaySlot->SetHorizontalAlignment(HAlign_Fill);PreviewOverlaySlot->SetVerticalAlignment(VAlign_Fill);
    for(int32 Edge=0;Edge<4;++Edge)
    {
        auto* Line=WidgetTree->ConstructWidget<UBorder>();Line->SetBrushColor(FLinearColor(0.01f,0.015f,0.02f,1));
        auto* Thickness=WidgetTree->ConstructWidget<USizeBox>();Thickness->SetContent(Line);
        if(Edge<2) Thickness->SetWidthOverride(5);else Thickness->SetHeightOverride(5);
        auto* EdgeSlot=FramedPreview->AddChildToOverlay(Thickness);
        EdgeSlot->SetHorizontalAlignment(Edge==0?HAlign_Left:Edge==1?HAlign_Right:HAlign_Fill);
        EdgeSlot->SetVerticalAlignment(Edge==2?VAlign_Top:Edge==3?VAlign_Bottom:VAlign_Fill);
    }
    auto* PreviewCell=Main->AddChildToHorizontalBox(FramedPreview);PreviewCell->SetSize(FSlateChildSize(ESlateSizeRule::Fill));PreviewCell->SetPadding(FMargin(0,0,16,0));
    auto* DetailsWidth=WidgetTree->ConstructWidget<USizeBox>();DetailsWidth->SetWidthOverride(760);
    auto* Details=WidgetTree->ConstructWidget<UBorder>();Details->SetBrushColor(FLinearColor(0.015f,0.025f,0.038f,1));Details->SetPadding(FMargin(22));
    auto* Scroll=WidgetTree->ConstructWidget<UScrollBox>();auto* TextColumn=WidgetTree->ConstructWidget<UVerticalBox>();Scroll->AddChild(TextColumn);Details->SetContent(Scroll);DetailsWidth->SetContent(Details);Main->AddChildToHorizontalBox(DetailsWidth);
    if(!TxtCaption) TxtCaption=WidgetTree->ConstructWidget<UTextBlock>();else TxtCaption->RemoveFromParent();
    TxtCaption->SetFont(MissionUIStyle::GetHeaderFont(24));TxtCaption->SetColorAndOpacity(FLinearColor(0.16f,0.77f,0.91f,1));TxtCaption->SetAutoWrapText(true);TextColumn->AddChildToVerticalBox(TxtCaption)->SetPadding(FMargin(0,0,0,18));
    if(!TxtStats) TxtStats=WidgetTree->ConstructWidget<URichTextBlock>();else TxtStats->RemoveFromParent();
    if(!TxtDescription) TxtDescription=WidgetTree->ConstructWidget<URichTextBlock>();else TxtDescription->RemoveFromParent();
    UDataTable* ReferenceStyles = TxtStats->GetTextStyleSet();
    if (!ReferenceStyles) ReferenceStyles = TxtDescription->GetTextStyleSet();
    if (!ReferenceStyles)
    {
        ReferenceStyles = NewObject<UDataTable>(this);
        ReferenceStyles->RowStruct = FRichTextStyleRow::StaticStruct();
        const auto AddStyle = [&](FName Name, FLinearColor Color)
        {
            FRichTextStyleRow Row;
            Row.TextStyle.SetFont(MissionUIStyle::GetRowFont(18));
            Row.TextStyle.SetColorAndOpacity(Color);
            ReferenceStyles->AddRow(Name, Row);
        };
        AddStyle(TEXT("HUD_Label"), FLinearColor(.16f,.77f,.91f));
        AddStyle(TEXT("HUD_Value"), FLinearColor::White);
        AddStyle(TEXT("HUD_Muted"), FLinearColor(.53f,.67f,.76f));
    }
    for(auto* Text:{TxtStats,TxtDescription})
    {
        if (!Text->GetTextStyleSet()) Text->SetTextStyleSet(ReferenceStyles);
        FTextBlockStyle TextStyle;TextStyle.SetFont(MissionUIStyle::GetRowFont(18));TextStyle.SetColorAndOpacity(FLinearColor::White);Text->SetDefaultTextStyle(TextStyle);Text->SetAutoWrapText(true);
        TextColumn->AddChildToVerticalBox(Text)->SetPadding(FMargin(0,0,0,22));
    }
    BuildGazetteer(*Shell.Body);
    RepairManualButton = AddCategoryButton(nullptr, TEXT("Repair Manual / Crafting"), EShipSystemIcon::Repair);
    RepairManualButton->OnClicked.AddUniqueDynamic(this, &UTacRefDlg::HandleRepairManualClicked);
    auto* ManualHost = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    ManualHost->SetContent(RepairManual::Build(GetGameInstance()));
    ManualHost->SetVisibility(ESlateVisibility::Collapsed);
    Shell.Body->AddChildToVerticalBox(ManualHost)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    RepairManualPanel = ManualHost;
    OrionOpsButton = AddCategoryButton(nullptr, TEXT("Orion Ops Manual"), EShipSystemIcon::Deck);
    OrionOpsButton->OnClicked.AddUniqueDynamic(this, &UTacRefDlg::HandleOrionOpsClicked);
    auto* OpsHost = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    OpsHost->SetContent(OrionOpsManual::Build());
    OpsHost->SetVisibility(ESlateVisibility::Collapsed);
    Shell.Body->AddChildToVerticalBox(OpsHost)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    OrionOpsPanel = OpsHost;
    WidgetTree->RootWidget=Shell.Root;ModernShell=Shell.Root;RefreshCategoryStyles();
}
void UTacRefDlg::RefreshCategoryStyles()
{
    if (GazetteerPanel && GazetteerPanel->GetVisibility() == ESlateVisibility::Visible) return;
    ModernMenuLayout::SetSelected(StationButton,Mode==0 && ActiveCategory==EShipCategory::Station);
    ModernMenuLayout::SetSelected(ShipButton,Mode==0 && ActiveCategory==EShipCategory::CapitalShip);
    ModernMenuLayout::SetSelected(FighterButton,Mode==0 && ActiveCategory==EShipCategory::Fighter);
    ModernMenuLayout::SetSelected(TransportButton,Mode==0 && ActiveCategory==EShipCategory::Transport);
    ModernMenuLayout::SetSelected(BuildingButton,Mode==0 && ActiveCategory==EShipCategory::Building);
    ModernMenuLayout::SetSelected(WeaponButton,Mode==1);
}

void UTacRefDlg::BuildGazetteer(UVerticalBox& Body)
{
    auto* Frame = WidgetTree->ConstructWidget<UBorder>();
    Frame->SetBrushColor(FLinearColor(.015f,.025f,.038f,1.f));
    Frame->SetPadding(FMargin(22));
    auto* Split = WidgetTree->ConstructWidget<UHorizontalBox>();
    auto* Content = WidgetTree->ConstructWidget<UVerticalBox>();
    Frame->SetContent(Content);
    auto* SectionBar = WidgetTree->ConstructWidget<UHorizontalBox>();
    Content->AddChildToVerticalBox(SectionBar)->SetPadding(FMargin(0,0,0,14));
    Content->AddChildToVerticalBox(Split)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    GazetteerSectionButtons.Reset();
    const auto AddSection = [&](const TCHAR* Label, EShipSystemIcon Icon)
    {
        auto* Button = ModernMenuLayout::AddButton(WidgetTree, SectionBar, nullptr, Label);
        auto* Host = WidgetTree->ConstructWidget<UNativeWidgetHost>();
        Host->SetContent(SNew(SShipSystemIcon).Icon(Icon));
        Button->SetContent(Host);
        auto* Tip=WidgetTree->ConstructWidget<UTextBlock>();Tip->SetText(FText::FromString(Label));Tip->SetFont(MissionUIStyle::GetRowFont(13));Tip->SetColorAndOpacity(FLinearColor::White);
        auto* TipFrame=WidgetTree->ConstructWidget<UBorder>();TipFrame->SetBrushColor(MissionUIStyle::PanelBG);TipFrame->SetPadding(FMargin(10,7));TipFrame->SetContent(Tip);Button->SetToolTip(TipFrame);
        GazetteerSectionButtons.Add(Button);
        return Button;
    };
    AddSection(TEXT("Systems and worlds"), EShipSystemIcon::PlanetMoon)
        ->OnClicked.AddUniqueDynamic(this, &UTacRefDlg::HandleGazetteerSystems);
    AddSection(TEXT("Factions and field guide"), EShipSystemIcon::Gazetteer)
        ->OnClicked.AddUniqueDynamic(this, &UTacRefDlg::HandleGazetteerFactions);
    AddSection(TEXT("People"), EShipSystemIcon::Agent)
        ->OnClicked.AddUniqueDynamic(this, &UTacRefDlg::HandleGazetteerFigures);

    auto* MapColumn = WidgetTree->ConstructWidget<UVerticalBox>();
    GazetteerMapColumn = MapColumn;
    auto* MapSlot = Split->AddChildToHorizontalBox(MapColumn);
    FSlateChildSize MapWidth(ESlateSizeRule::Fill);
    MapWidth.Value = 1.55f;
    MapSlot->SetSize(MapWidth);
    MapSlot->SetPadding(FMargin(0,0,22,0));
    GazetteerMapTitle = WidgetTree->ConstructWidget<UTextBlock>();
    GazetteerMapTitle->SetFont(MissionUIStyle::GetHeaderFont(22));
    MapColumn->AddChildToVerticalBox(GazetteerMapTitle)->SetPadding(FMargin(0,0,0,10));
    GazetteerGallery = WidgetTree->ConstructWidget<UUniformGridPanel>();
    GazetteerGallery->SetSlotPadding(FMargin(3.f));
    MapColumn->AddChildToVerticalBox(GazetteerGallery)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    GazetteerMap = WidgetTree->ConstructWidget<USystemMapPanel>();
    if (GazetteerMap)
    {
        GazetteerMap->SetClipping(EWidgetClipping::ClipToBounds);
        GazetteerMap->EnableMissionBodyMeshes();
        MapColumn->AddChildToVerticalBox(GazetteerMap)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    }
    auto* Column = WidgetTree->ConstructWidget<UVerticalBox>();
    Split->AddChildToHorizontalBox(Column)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    GazetteerPanel = Frame;
    Body.AddChildToVerticalBox(Frame)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    Frame->SetVisibility(ESlateVisibility::Collapsed);

    auto* Entries = WidgetTree->ConstructWidget<UComboBoxString>();
    StyleReferenceCombo(*Entries);
    FComboBoxStyle EntriesStyle = Entries->GetWidgetStyle();
    FButtonStyle& SelectionStyle = EntriesStyle.ComboButtonStyle.ButtonStyle;
    const FSlateColorBrush BlackBackground(FLinearColor::Black);
    SelectionStyle.SetNormal(BlackBackground)
        .SetHovered(BlackBackground)
        .SetPressed(BlackBackground)
        .SetNormalForeground(FLinearColor::White)
        .SetHoveredForeground(FLinearColor::White)
        .SetPressedForeground(FLinearColor::White);
    Entries->SetWidgetStyle(EntriesStyle);
    Column->AddChildToVerticalBox(Entries)->SetPadding(FMargin(0,0,0,14));
    GazetteerScroll = WidgetTree->ConstructWidget<UScrollBox>();
    Column->AddChildToVerticalBox(GazetteerScroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    GazetteerText = WidgetTree->ConstructWidget<URichTextBlock>();
    GazetteerText->SetAutoWrapText(true);
    GazetteerText->SetTextStyleSet(TxtStats->GetTextStyleSet());
    FTextBlockStyle BodyStyle;
    BodyStyle.SetFont(MissionUIStyle::GetRowFont(18));
    BodyStyle.SetColorAndOpacity(FLinearColor::White);
    GazetteerText->SetDefaultTextStyle(BodyStyle);
    GazetteerScroll->AddChild(GazetteerText);

    GazetteerSelector = Entries;
    Entries->OnSelectionChanged.AddUniqueDynamic(this, &UTacRefDlg::HandleGazetteerEntry);
    LoadGazetteer(GazetteerTitles, GazetteerEntries, &GazetteerImages, &GazetteerCells);
    HandleGazetteerSystems();
}

void UTacRefDlg::HandleGazetteerSystems() { SelectGazetteerSection(EGazetteerSection::Systems); }
void UTacRefDlg::HandleGazetteerFactions() { SelectGazetteerSection(EGazetteerSection::Factions); }
void UTacRefDlg::HandleGazetteerFigures() { SelectGazetteerSection(EGazetteerSection::Figures); }

UTacRefDlg::EGazetteerSection UTacRefDlg::GetGazetteerSection(const FString& LoreTitle)
{
    if (LoreTitle.StartsWith(TEXT("System — ")) || LoreTitle.StartsWith(TEXT("World — ")))
        return EGazetteerSection::Systems;
    if (LoreTitle.StartsWith(TEXT("Figure — ")) || LoreTitle.StartsWith(TEXT("Major Figures")))
        return EGazetteerSection::Figures;
    return EGazetteerSection::Factions;
}

void UTacRefDlg::SelectGazetteerSection(EGazetteerSection Section)
{
    if (!GazetteerSelector) return;
    for (int32 Index = 0; Index < GazetteerSectionButtons.Num(); ++Index)
        ModernMenuLayout::SetSelected(GazetteerSectionButtons[Index], Index == static_cast<int32>(Section));

    const FString Previous = GazetteerSelector->GetSelectedOption();
    GazetteerSelector->ClearOptions();
    for (const FString& LoreTitle : GazetteerTitles)
    {
        if (GetGazetteerSection(LoreTitle) == Section) GazetteerSelector->AddOption(LoreTitle);
    }

    if (GazetteerSelector->GetOptionCount() == 0)
    {
        GazetteerMapColumn->SetVisibility(ESlateVisibility::Collapsed);
        GazetteerText->SetText(FText::FromString(TEXT("Gazetteer data unavailable.")));
        return;
    }

    int32 Selection = GazetteerSelector->FindOptionIndex(Previous);
    if (Selection == INDEX_NONE && Section == EGazetteerSection::Systems)
        Selection = GazetteerSelector->FindOptionIndex(TEXT("System — Janus"));
    GazetteerSelector->SetSelectedIndex(Selection == INDEX_NONE ? 0 : Selection);
    HandleGazetteerEntry(GazetteerSelector->GetSelectedOption(), ESelectInfo::Direct);
}

void UTacRefDlg::LoadGazetteer(TArray<FString>& Titles, TMap<FString, FString>& Entries, TMap<FString,TArray<FString>>* Images, TMap<FString,int32>* Cells)
{
    if (Images) Images->Reset();
    if (Cells) Cells->Reset();
    Titles.Reset();
    Entries.Reset();
    const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Lore/BlueDrift.json");
    FString Source;
    TSharedPtr<FJsonObject> Document;
    if (!FFileHelper::LoadFileToString(Source, *Path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Document) || !Document)
    {
        UE_LOG(LogTemp, Warning, TEXT("Could not load Gazetteer JSON: %s"), *Path);
        return;
    }

    int32 SchemaVersion = 0;
    const TArray<TSharedPtr<FJsonValue>>* Records = nullptr;
    if (!Document->TryGetNumberField(TEXT("SchemaVersion"), SchemaVersion) || SchemaVersion != 1 ||
        !Document->TryGetArrayField(TEXT("Entries"), Records) || Records->IsEmpty())
    {
        UE_LOG(LogTemp, Warning, TEXT("Unsupported or empty Gazetteer JSON: %s"), *Path);
        return;
    }

    TArray<FString> ParsedTitles;
    TMap<FString, FString> ParsedEntries;
    for (const auto& Record : *Records)
    {
        const TSharedPtr<FJsonObject>* Entry = nullptr;
        FString Title;
        FString Body;
        if (!Record->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("Title"), Title) ||
            Title.TrimStartAndEnd().IsEmpty() || ParsedEntries.Contains(Title) ||
            !(*Entry)->TryGetStringField(TEXT("Body"), Body))
        {
            UE_LOG(LogTemp, Warning, TEXT("Malformed or duplicate Gazetteer entry at index %d in %s"), ParsedTitles.Num(), *Path);
            return;
        }
        TArray<FString> Art;
        int32 Cell = INDEX_NONE;
        if (Images && (*Entry)->TryGetStringArrayField(TEXT("Images"), Art)) Images->Add(Title,MoveTemp(Art));
        if (Cells && (*Entry)->TryGetNumberField(TEXT("PortraitCell"),Cell) && Cell >= 0 && Cell < 9) Cells->Add(Title,Cell);
        ParsedTitles.Add(Title);
        ParsedEntries.Add(MoveTemp(Title), MoveTemp(Body));
    }
    Titles = MoveTemp(ParsedTitles);
    Entries = MoveTemp(ParsedEntries);
}

void UTacRefDlg::StyleReferenceCombo(UComboBoxString& Combo)
{
    Combo.SetWidgetStyle(ShipCombo->GetWidgetStyle());
    Combo.SetItemStyle(ShipCombo->GetItemStyle());
    Combo.SetContentPadding(ShipCombo->GetContentPadding());
    Combo.OnGenerateWidgetEvent.BindDynamic(this, &UTacRefDlg::MakeReferenceComboItem);
}

UWidget* UTacRefDlg::MakeReferenceComboItem(FString Item)
{
    auto* Label = NewObject<UTextBlock>(this);
    Label->SetFont(ShipCombo->GetFont());
    Label->SetColorAndOpacity(FLinearColor::White);
    Label->SetText(FText::FromString(GetGazetteerDisplayName(Item)));
    return Label;
}

void UTacRefDlg::SetGazetteerVisible(bool bVisible)
{
    if (!GazetteerPanel) return;
    if (OrionOpsPanel) OrionOpsPanel->SetVisibility(ESlateVisibility::Collapsed);
    ModernMenuLayout::SetSelected(OrionOpsButton, false);
    if (RepairManualPanel) RepairManualPanel->SetVisibility(ESlateVisibility::Collapsed);
    ModernMenuLayout::SetSelected(RepairManualButton, false);
    GazetteerPanel->SetVisibility(bVisible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    EquipmentPanel->SetVisibility(bVisible ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    EquipmentSelectors->SetVisibility(bVisible ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    ModernMenuLayout::SetSelected(GazetteerButton, bVisible);
    if (bVisible)
        for (auto* Button : {StationButton, ShipButton, FighterButton,
            TransportButton, BuildingButton, WeaponButton})
            ModernMenuLayout::SetSelected(Button, false);
}

void UTacRefDlg::HandleRepairManualClicked()
{
    ShowManual(RepairManualPanel, RepairManualButton);
}

void UTacRefDlg::HandleOrionOpsClicked()
{
    ShowManual(OrionOpsPanel, OrionOpsButton);
}

void UTacRefDlg::ShowManual(UWidget* Panel, UButton* SelectedButton)
{
    if (!Panel) return;
    SetGazetteerVisible(false);
    EquipmentPanel->SetVisibility(ESlateVisibility::Collapsed);
    EquipmentSelectors->SetVisibility(ESlateVisibility::Collapsed);
    for (UButton* Button : {StationButton, ShipButton, FighterButton, TransportButton, BuildingButton, WeaponButton})
        ModernMenuLayout::SetSelected(Button, false);
    Panel->SetVisibility(ESlateVisibility::Visible);
    ModernMenuLayout::SetSelected(SelectedButton, true);
}

void UTacRefDlg::HandleGazetteerClicked()
{
    SetGazetteerVisible(true);
}

FString UTacRefDlg::GetGazetteerDisplayName(const FString& Entry)
{
    if (Entry.StartsWith(TEXT("System — ")) || Entry.StartsWith(TEXT("World — ")) ||
        Entry.StartsWith(TEXT("Faction — ")) || Entry.StartsWith(TEXT("Figure — ")) ||
        Entry.StartsWith(TEXT("Field Guide — ")) || Entry.StartsWith(TEXT("Major Figures — ")))
        return Entry.Mid(Entry.Find(TEXT(" — ")) + 3);
    return Entry;
}

FString UTacRefDlg::GetGazetteerSystemName(const FString& Entry)
{
    FString SystemName;
    if (Entry.StartsWith(TEXT("System — ")))
        SystemName = Entry.RightChop(9);
    else if (Entry.StartsWith(TEXT("World — ")) && Entry.EndsWith(TEXT(")")))
    {
        int32 OpenParen = INDEX_NONE;
        if (Entry.FindLastChar(TEXT('('), OpenParen))
            SystemName = Entry.Mid(OpenParen + 1, Entry.Len() - OpenParen - 2);
    }
    return SystemName;
}

FString UTacRefDlg::BuildGazetteerDetails(const FString& Entry, const UGameInstance* Instance)
{
    const FString SystemName = GetGazetteerSystemName(Entry);
    FString Details = FString::Printf(TEXT("<HUD_Label>%s</>\n\n"), *GetGazetteerDisplayName(Entry).ToUpper());
    const auto AddFact = [&](const TCHAR* Label, const FString& Value)
    {
        if (!Value.IsEmpty())
            Details += FString::Printf(TEXT("<HUD_Label>%s:</>   <HUD_Value>%s</>\n"), Label, *Value);
    };
    if (!SystemName.IsEmpty())
    {
        const auto* Env = Instance ? Instance->GetSubsystem<UStarshatterEnvironmentSubsystem>() : nullptr;
        if (const FS_Galaxy* System = Env ? Env->FindGalaxyByName(SystemName) : nullptr)
        {
            TArray<FString> Planets;
            TArray<FString> Surveys;
            TArray<FString> Cities;
            TArray<FString> Production;
            int64 Population = 0;
            const auto AddBody = [&](const auto& Body,const FPlanet& Parent,double Year)
            {
                const auto Survey=UHyperClimateLibrary::GetPlanetSurvey(SystemName,Body.Name);
                if(Survey.AtmosphereType!=EAtmosphereType::Unknown)
                {
                    const FString Code=StaticEnum<EPlanetSurveyClass>()->GetNameStringByValue(static_cast<int64>(Survey.Classification));
                    Surveys.Add(FString::Printf(TEXT("%s  /  Class %s  /  %.1f C\n%s  /  %s\n%s%s"),
                        *Body.Name,*Code,Survey.MeanCelsius,*AtmosphereDisplay::Pressure(Survey),
                        *AtmosphereDisplay::Climate(Survey),*AtmosphereDisplay::Day(Survey),
                        Survey.bRequiresSealedHabitat?TEXT("  /  Sealed habitat required"):TEXT("")));
                    const auto Local=AtmosphereDisplay::Date(Instance,Body.Name,Year,Parent.Eccentricity,Survey.SolarHourSeconds,System->Empire==EEMPIRE_NAME::Marakan);
                    if (!Local.IsEmpty()) Surveys.Last()+=TEXT("  /  ")+Local;
                }
                Population += Body.Population;
                if (!Body.Production.IsEmpty()) Production.AddUnique(Body.Production);
                for (const auto& Site : Body.Locations)
                    if (Site.Type == ELocationType::City)
                        Cities.Add(FString::Printf(TEXT("%s (%s, %s residents)"), *Site.Name, *Body.Name,
                            *FText::AsNumber(Site.Population).ToString()));
            };
            for (const FStarSystem& Star : System->Stellar)
                for (const FPlanet& Planet : Star.Planet)
                {
                    Planets.AddUnique(Planet.Name);
                    const double Year=OrbitalCalendar::Tau*FMath::Sqrt(Planet.Orbit*Planet.Orbit*Planet.Orbit/
                        (GRAV*(Star.Mass+Planet.Mass)));
                    AddBody(Planet,Planet,Year);
                    for (const FMoon& Moon : Planet.Moon) AddBody(Moon,Planet,Year);
                }
            AddFact(TEXT("POPULATION"), FText::AsNumber(Population).ToString());
            AddFact(TEXT("CITIES AND SETTLEMENTS"), FString::Join(Cities, TEXT(" · ")));
            AddFact(TEXT("PRODUCTION"), FString::Join(Production, TEXT(" · ")));
            AddFact(TEXT("TYPICAL ASTEROIDS"), System->AsteroidType);
            AddFact(TEXT("PRIMARY STAR"), System->Star);
            AddFact(TEXT("PLANETS"), FString::Join(Planets, TEXT(", ")));
            AddFact(TEXT("PLANET AND MOON SURVEYS"), FString::Join(Surveys, TEXT("\n\n")));
            AddFact(TEXT("SYSTEM LINKS"), FString::Join(System->Link, TEXT(", ")));
            for (StarSystem* RuntimeSystem : Env->GetRuntimeStarSystems())
            {
                if (!RuntimeSystem || !SystemName.Equals(UTF8_TO_TCHAR(RuntimeSystem->GetName()), ESearchCase::IgnoreCase))
                    continue;
                TArray<FString> Belts;
                for (ListIter<OrbitalRegion> Regions = RuntimeSystem->GetAllRegions(); ++Regions;)
                    if (const OrbitalRegion* Region = Regions.value(); Region && Region->GetAsteroids() > 0)
                        Belts.AddUnique(UTF8_TO_TCHAR(Region->GetName()));
                AddFact(TEXT("ASTEROID SECTORS"), FString::Join(Belts, TEXT(", ")));
                break;
            }
            Details += TEXT("\n");
        }
    }
    return Details;
}

void UTacRefDlg::HandleGazetteerEntry(FString Entry, ESelectInfo::Type)
{
    const FString* Lore = GazetteerEntries.Find(Entry);
    if (!Lore) return;
    const FString SystemName = GetGazetteerSystemName(Entry);
    GazetteerGallery->ClearChildren();
    const TArray<FString>* Art = GazetteerImages.Find(Entry);
    if (SystemName.IsEmpty() && Art)
    {
        for (const FString& Path : *Art)
        {
            if (!Path.StartsWith(TEXT("/Game/UI/"))) continue;
            auto* Tex = LoadObject<UTexture2D>(nullptr,*Path,nullptr,LOAD_NoWarn);
            if (!Tex) continue;
            auto* Image = WidgetTree->ConstructWidget<UImage>();
            FSlateBrush Brush;
            Brush.SetResourceObject(Tex);
            Brush.ImageSize = FVector2D(Tex->GetSizeX(),Tex->GetSizeY());
            if (const int32* Cell = GazetteerCells.Find(Entry))
            {
                const FVector2f Corner(float(*Cell % 3)/3.f,float(*Cell / 3)/3.f);
                Brush.SetUVRegion(FBox2f(Corner+FVector2f(.003f,.003f),Corner+FVector2f(.330f,.330f)));
                Brush.ImageSize = FVector2D(412,412);
            }
            Image->SetBrush(Brush);
            auto* Fit = WidgetTree->ConstructWidget<UScaleBox>();
            Fit->SetStretch(EStretch::ScaleToFit);
            Fit->AddChild(Image);
            int32 Index = GazetteerGallery->GetChildrenCount();
            auto* SlotEntry = GazetteerGallery->AddChildToUniformGrid(Fit,Index/2,Index%2);
            SlotEntry->SetHorizontalAlignment(HAlign_Fill);
            SlotEntry->SetVerticalAlignment(VAlign_Fill);
        }
    }
    const bool bHasArt = GazetteerGallery->GetChildrenCount() > 0;
    GazetteerGallery->SetVisibility(bHasArt ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
    if (GazetteerMap) GazetteerMap->SetVisibility(SystemName.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    if (bHasArt) GazetteerMapTitle->SetText(FText::FromString(GetGazetteerDisplayName(Entry)));
    GazetteerMapColumn->SetVisibility(SystemName.IsEmpty() && !bHasArt ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
    if (!SystemName.IsEmpty())
    {
        GazetteerMapTitle->SetText(FText::FromString(SystemName.ToUpper()));
        if (GazetteerMap) GazetteerMap->SetViewedSystemName(SystemName);
    }
    const FString Details = BuildGazetteerDetails(Entry, GetGameInstance());
    GazetteerText->SetText(FText::FromString(Details + Lore->TrimStartAndEnd()));
    GazetteerScroll->ScrollToStart();
}

void UTacRefDlg::NativeConstruct()
{
    Super::NativeConstruct();
    MissionUIStyle::ApplyActionButtonStyle(CancelButton.Get(),TEXT("Red"));
    if(Mode==0)
    {
        const bool WasPopulating=bPopulatingReference;bPopulatingReference=true;
        PopulateEmpireDropdown_AutoDetect(true,true);bPopulatingReference=WasPopulating;
    }
    RefreshCategoryStyles();
}
