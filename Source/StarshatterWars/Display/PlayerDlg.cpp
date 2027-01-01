/*=============================================================================
    Project:        Starshatter Wars (nGenEx Unreal Port)
    Studio:         Fractal Dev Games
    Copyright:      (C) 2024�2026. All Rights Reserved.

    DIALOG:         PlayerDlg
    FILE:           PlayerDlg.cpp
    AUTHOR:         Carlos Bott

    OVERVIEW
    ========
    Player profile dialog (authoritative-only).

    - Reads/writes FS_PlayerGameInfo via UStarshatterPlayerSubsystem
    - Uses the live pilot for the read-only mission logbook
    - DOES NOT use lambdas
    - Fixes common �nothing shows up� issues:
        * edt_callsign was never created
        * empire row incorrectly used txt_rank
        * callsign was being written into edt_squadron
        * RootCanvas fallback robustness
=============================================================================*/

#include "PlayerDlg.h"
#include "TrainingLessons.h"
#include "OrionCharacterViewer.h"
#include "PlayerWardrobeDlg.h"
#include "PlatformAvatarWidget.h"
#include "FractalVerseStatusWidget.h"
#include "EconomyServiceStatusWidget.h"
#include "GuildCatalogSubsystem.h"
#include "GuildCareerProgression.h"
#include "TransactionAI.h"
#include "AgentAI.h"
#include "AgentCatalogSubsystem.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Styling/CoreStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Input/SButton.h"
#include "ShipSystemIcon.h"
#include "Widgets/Text/STextBlock.h"

#include "ModernMenuLayout.h"
#include "MissionUIStyle.h"

// UMG
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/EditableTextBox.h"
#include "Components/SizeBox.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/Image.h"
#include "Components/ButtonSlot.h"
#include "Components/Border.h"
#include "Components/NativeWidgetHost.h"
#include "Components/WidgetSwitcher.h"
#include "Components/ScaleBox.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/World.h"
#include "Engine/TextureRenderTarget2D.h"
#include "GameFramework/PlayerController.h"

// Helpers
#include "FormattingUtils.h"
#include "AwardInfoRegistry.h"
#include "FactionInsignia.h"
#include "Campaign.h"
#include "CombatGroup.h"
#include "PlayerCharacter.h"
#include "Sim.h"
#include "TimerSubsystem.h"
#include "SSWGameInstance.h"
#include "SSWRuntimeSubsystem.h"
#include "CampaignPresentationRules.h"
#include "Ship.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "Mission.h"

// Manager
#include "MenuScreen.h"

// Subsystem + data
#include "StarshatterPlayerSubsystem.h"
#include "StarshatterGameDataSubsystem.h"
#include "GameStructs.h"

DEFINE_LOG_CATEGORY_STATIC(LogPlayerDlg, Log, All);

static UStarshatterGameDataSubsystem* GetGameDataSS(const UObject* WorldContext)
{
    if (!WorldContext) return nullptr;
    if (const UGameInstance* GI = WorldContext->GetWorld() ? WorldContext->GetWorld()->GetGameInstance() : nullptr)
        return GI->GetSubsystem<UStarshatterGameDataSubsystem>();
    return nullptr;
}

static void SetImageTextureFixed64(UImage* Img, UTexture2D* Tex)
{
    if (!Img) return;

    FSlateBrush Brush = Img->GetBrush();

    Brush.SetResourceObject(Tex);
    Brush.DrawAs = ESlateBrushDrawType::Image;
    Brush.ImageSize = FVector2D(64.f, 64.f);   // <- lock brush size

    Img->SetBrush(Brush);

    Img->SetDesiredSizeOverride(FVector2D(64.f, 64.f)); 
}

static int32 MedalFlagToSlotIndex(uint32 MedalFlag)
{
    // MedalFlag must be power-of-two: 1,2,4,8...
    if (MedalFlag == 0 || (MedalFlag & (MedalFlag - 1)) != 0)
        return INDEX_NONE;

    // log2 for power-of-two:
    return FMath::CountTrailingZeros(MedalFlag); // 1->0, 2->1, 4->2, 8->3 ...
}

UPlayerDlg::UPlayerDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    SetDialogInputEnabled(true);
}

void UPlayerDlg::InitializeDlg(UMenuScreen* InManager)
{
    manager = InManager;
}

void UPlayerDlg::NativeOnInitialized()
{
    Super::NativeOnInitialized();
}

void UPlayerDlg::NativePreConstruct()
{
    Super::NativePreConstruct();

    EnsureLayout();
    EnsureScrollHostsStats();
}

void UPlayerDlg::NativeConstruct()
{
    Super::NativeConstruct();

    // Bind base buttons (from BaseScreen)
    if (ApplyButton)
    {
        ApplyButton->OnClicked.RemoveAll(this);
        ApplyButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnApply);
    }

    if (CancelButton)
    {
        CancelButton->OnClicked.RemoveAll(this);
        CancelButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnCancel);
    }

    if (AddPlayerButton)
        AddPlayerButton->SetVisibility(ESlateVisibility::Collapsed);

    if (DeletePlayerButton)
    {
        DeletePlayerButton->OnClicked.RemoveAll(this);
        DeletePlayerButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnDel);
    }

    BuildMedalsGrid(4, 4); 


    RefreshUIFromSubsystem(); 

    EnsureLayout();
    EnsureScrollHostsStats();

    BuildRosterPanel();
    BuildStatsRows();

    RefreshUIFromSubsystem();
    MissionUIStyle::ApplyActionButtonStyle(ApplyButton.Get(),TEXT("Green"));
    MissionUIStyle::ApplyActionButtonStyle(CancelButton.Get(),TEXT("Red"));
}

void UPlayerDlg::NativeDestruct()
{
    ReleasePlayerView();
    if (DeletePlayerButton) DeletePlayerButton->OnClicked.RemoveAll(this);
    if (ApplyButton)        ApplyButton->OnClicked.RemoveAll(this);
    if (CancelButton)       CancelButton->OnClicked.RemoveAll(this);

    Super::NativeDestruct();
}

void UPlayerDlg::HandleAccept() { OnApply(); }
void UPlayerDlg::HandleCancel() { OnCancel(); }

void UPlayerDlg::ShowDlg()
{
    SetVisibility(ESlateVisibility::Visible);
    RefreshUIFromSubsystem();
    RefreshSavedPlayerList();
}

void UPlayerDlg::HideDlg()
{
    ReleasePlayerView();
    SetVisibility(ESlateVisibility::Collapsed);
}

// ------------------------------------------------------------------------
// Subsystem access
// ------------------------------------------------------------------------

UStarshatterPlayerSubsystem* UPlayerDlg::GetPlayerSS() const
{
    if (!GetGameInstance())
        return nullptr;

    return GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>();
}

// ------------------------------------------------------------------------
// Layout
// ------------------------------------------------------------------------

void UPlayerDlg::EnsureLayout()
{
    if (!WidgetTree)
        return;

    // Prefer BaseScreen::RootCanvas if available; else attempt alternate bind.
    if (!RootCanvas)
    {
        RootCanvas = RootCanvasPlayer;

        if (!RootCanvas)
            RootCanvas = Cast<UCanvasPanel>(GetRootWidget());

        if (!RootCanvas)
            RootCanvas = Cast<UCanvasPanel>(WidgetTree->FindWidget(TEXT("RootCanvas")));

        if (!RootCanvas)
            RootCanvas = Cast<UCanvasPanel>(WidgetTree->FindWidget(TEXT("RootCanvasPlayer")));
    }

    if (!RootCanvas)
    {
        UE_LOG(LogPlayerDlg, Error, TEXT("[PlayerDlg] EnsureLayout: RootCanvas is NULL"));
        return;
    }

    if (MainRow)
        return;

    MainRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MainRow"));
    if (!MainRow)
        return;

    if (UCanvasPanelSlot* S = RootCanvas->AddChildToCanvas(MainRow))
    {
        S->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
        S->SetAlignment(FVector2D(0.f, 0.f));
        S->SetOffsets(FMargin(24.f, ModernShell?18.f:64.f, 24.f, 24.f));
        S->SetAutoSize(false);
        S->SetZOrder(100);
    }

    LeftPanel = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LeftPanel"));
    StatsScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("StatsScroll"));
    StatsVBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("StatsVBox"));

    if (!LeftPanel || !StatsScroll || !StatsVBox)
        return;

    auto* LeftWidth=WidgetTree->ConstructWidget<USizeBox>();LeftWidth->SetWidthOverride(320);LeftWidth->SetContent(LeftPanel);
    if (UHorizontalBoxSlot* L = MainRow->AddChildToHorizontalBox(LeftWidth))
    {
        L->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
        L->SetHorizontalAlignment(HAlign_Left);
        L->SetVerticalAlignment(VAlign_Fill);
        L->SetPadding(FMargin(0.f, 0.f, 20.f, 0.f));
    }

    if (UHorizontalBoxSlot* R = MainRow->AddChildToHorizontalBox(StatsScroll))
    {
        R->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        R->SetHorizontalAlignment(HAlign_Fill);
        R->SetVerticalAlignment(VAlign_Fill);
        R->SetPadding(FMargin(0.f));
    }

    StatsScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
    StatsScroll->SetAnimateWheelScrolling(true);
    StatsScroll->SetScrollBarVisibility(ESlateVisibility::Visible);

    // BaseScreen helper target (if you use it elsewhere)
    AutoVBox = StatsVBox;
}

void UPlayerDlg::EnsureScrollHostsStats()
{
    if (!StatsScroll || !StatsVBox)
        return;

    if (StatsVBox->GetParent())
        StatsVBox->RemoveFromParent();

    StatsScroll->ClearChildren();
    StatsScroll->AddChild(StatsVBox);

    StatsVBox->SetVisibility(ESlateVisibility::Visible);
}

// ------------------------------------------------------------------------
// Options-style row builders
// ------------------------------------------------------------------------

UTextBlock* UPlayerDlg::MakeValueText()
{
    if (!WidgetTree)
        return nullptr;

    UTextBlock* T = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
    if (!T)
        return nullptr;

    T->SetJustification(ETextJustify::Right);
    return T;
}

UEditableTextBox* UPlayerDlg::MakeEditBox(bool bPassword)
{
    if (!WidgetTree)
        return nullptr;

    UEditableTextBox* E = WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass());
    if (!E)
        return nullptr;

    if (bPassword)
        E->SetIsPassword(true);

    return E;
}

UHorizontalBox* UPlayerDlg::AddStatRow(const FText& Label, UWidget* RightWidget, float RightWidth, float RowPadY)
{
    if (!WidgetTree || !StatsVBox || !RightWidget)
        return nullptr;

    UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
    if (!Row)
        return nullptr;

    if (UVerticalBoxSlot* VSlot = StatsVBox->AddChildToVerticalBox(Row))
    {
        VSlot->SetHorizontalAlignment(HAlign_Fill);
        VSlot->SetVerticalAlignment(VAlign_Top);
        VSlot->SetPadding(FMargin(0.f, RowPadY, 0.f, RowPadY));
    }

    UTextBlock* Lbl = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
    if (Lbl)
    {
        Lbl->SetText(Label);
        Lbl->SetJustification(ETextJustify::Left);

        if (UHorizontalBoxSlot* LS = Row->AddChildToHorizontalBox(Lbl))
        {
            LS->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
            LS->SetHorizontalAlignment(HAlign_Left);
            LS->SetVerticalAlignment(VAlign_Center);
            LS->SetPadding(FMargin(0.f, 0.f, 12.f, 0.f));
        }
    }

    USizeBox* Wrap = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
    if (Wrap)
    {
        Wrap->SetWidthOverride(RightWidth);
        Wrap->AddChild(RightWidget);

        if (UHorizontalBoxSlot* RS = Row->AddChildToHorizontalBox(Wrap))
        {
            RS->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
            RS->SetHorizontalAlignment(HAlign_Right);
            RS->SetVerticalAlignment(VAlign_Center);
        }
    }

    return Row;
}

// ------------------------------------------------------------------------
// Left panel
// ------------------------------------------------------------------------

void UPlayerDlg::BuildRosterPanel()
{
    if (!WidgetTree || !LeftPanel)
        return;

    LeftPanel->ClearChildren();

    UTextBlock* Hdr = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("ProfileHdr"));
    if (Hdr)
    {
        Hdr->SetText(FText::FromString(TEXT("CURRENT PROFILE")));
        if (UVerticalBoxSlot* S = LeftPanel->AddChildToVerticalBox(Hdr))
            S->SetPadding(FMargin(0.f, 0.f, 0.f, 8.f));
    }

    txt_profile_name = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("ProfileName"));
    if (txt_profile_name)
    {
        txt_profile_name->SetText(FText::FromString(TEXT("")));
        if (UVerticalBoxSlot* S = LeftPanel->AddChildToVerticalBox(txt_profile_name))
            S->SetPadding(FMargin(0.f, 0.f, 0.f, 12.f));
    }
    BuildSavedPlayerControls();

    EmpireLogo = WidgetTree->ConstructWidget<UImage>();
    if (UVerticalBoxSlot* LogoSlot = LeftPanel->AddChildToVerticalBox(EmpireLogo))
    {
        LogoSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
        LogoSlot->SetHorizontalAlignment(HAlign_Left);
        LogoSlot->SetVerticalAlignment(VAlign_Bottom);
        LogoSlot->SetPadding(FMargin(0.f, 16.f, 0.f, 12.f));
    }
}

// ------------------------------------------------------------------------
// Right panel
// ------------------------------------------------------------------------

void UPlayerDlg::BuildStatsRows()
{
    if (!WidgetTree || !StatsVBox)
        return;

    StatsVBox->ClearChildren();
    MedalImages.Reset();
    MacroEdits.Reset();

    // EDITABLES (FIXED: Callsign edit is created)
    edt_name = MakeEditBox(false);
    edt_callsign = MakeEditBox(false);
    txt_current_unit = MakeValueText();
    edt_signature = MakeEditBox(false);

    txt_surname = MakeValueText();
    txt_pilot_sex = MakeValueText();
    txt_birth_date = MakeValueText();
    AddStatRow(INVTEXT("GIVEN NAME"), edt_name);
    AddStatRow(INVTEXT("SURNAME"), txt_surname);
    AddStatRow(INVTEXT("SEX"), txt_pilot_sex);
    AddStatRow(INVTEXT("DATE OF BIRTH"), txt_birth_date);
    txt_home_system = MakeValueText();
    AddStatRow(INVTEXT("HOME SYSTEM"), txt_home_system);
    DantariJoinButton = WidgetTree->ConstructWidget<UButton>();
    DantariJoinLabel = MakeValueText();
    DantariJoinLabel->SetText(INVTEXT("Join the Dantari Separatists"));
    DantariJoinButton->SetContent(DantariJoinLabel);
    MissionUIStyle::ApplyActionButtonStyle(DantariJoinButton, TEXT("Blue"));
    DantariJoinButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnJoinDantariSeparatists);
    DantariJoinButton->SetVisibility(ESlateVisibility::Collapsed);
    StatsVBox->AddChildToVerticalBox(DantariJoinButton);
    AddStatRow(FText::FromString(TEXT("CALLSIGN")), edt_callsign);
    AddStatRow(FText::FromString(TEXT("CURRENT UNIT")), txt_current_unit);
    AddStatRow(FText::FromString(TEXT("SIGNATURE")), edt_signature);


    ApplyDefaultEditBoxStyle(edt_name, 18);
    ApplyDefaultEditBoxStyle(edt_callsign, 18);
    ApplyDefaultEditBoxStyle(edt_signature, 18);

    // READ-ONLY FIELDS
    txt_created = MakeValueText();
    txt_flighttime = MakeValueText();
    txt_missions = MakeValueText();
    txt_kills = MakeValueText();
    txt_losses = MakeValueText();
    txt_points = MakeValueText();

    AddStatRow(FText::FromString(TEXT("CREATED")), txt_created);
    AddStatRow(FText::FromString(TEXT("FLIGHT TIME")), txt_flighttime);
    AddStatRow(FText::FromString(TEXT("MISSIONS")), txt_missions);
    AddStatRow(FText::FromString(TEXT("KILLS")), txt_kills);
    AddStatRow(FText::FromString(TEXT("LOSSES")), txt_losses);
    AddStatRow(FText::FromString(TEXT("POINTS")), txt_points);
    GuildAttributeBonuses = MakeValueText();
    AddStatRow(INVTEXT("GUILD BONUSES"), GuildAttributeBonuses);
    AwarenessValue = MakeValueText();
    AwarenessValue->SetText(FText::AsNumber(0));
    if (auto* AwarenessRow = AddStatRow(INVTEXT("AWARENESS"), AwarenessValue))
        AwarenessRow->SetToolTipText(INVTEXT("Measures overall experience. Gain one point for each career level earned."));

    img_rank = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RankImage"));
    if (img_rank)
        AddStatRow(FText::FromString(TEXT("INSIGNIA")), img_rank, 64.0f);

    // MEDALS
    {
        UTextBlock* MedalsHdr = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("MedalsHdr"));
        if (MedalsHdr)
        {
            MedalsHdr->SetText(FText::FromString(TEXT("MEDALS")));
            if (UVerticalBoxSlot* S = StatsVBox->AddChildToVerticalBox(MedalsHdr))
                S->SetPadding(FMargin(0.f, 18.f, 0.f, 8.f));
        }

        medals_grid = WidgetTree->ConstructWidget<UUniformGridPanel>(UUniformGridPanel::StaticClass(), TEXT("MedalsGrid"));

        if (medals_grid)
        {
            // Wrap grid to prevent stretching
            USizeBox* GridBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MedalsGridBox"));

            // 4 medals � 64px + spacing (let's assume 4px spacing)
            GridBox->SetWidthOverride(4 * 128.0f + 3 * 4.f);

            GridBox->AddChild(medals_grid);

            if (UVerticalBoxSlot* S = StatsVBox->AddChildToVerticalBox(GridBox))
            {
                S->SetHorizontalAlignment(HAlign_Right);  // prevents full width stretch
                S->SetPadding(FMargin(0.f, 0.f, 0.f, 18.f));
            }
        }
        BuildMedalsGrid(4, 4);
    }

    // CHAT MACROS
    {
        UTextBlock* MacroHdr = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("MacroHdr"));
        if (MacroHdr)
        {
            MacroHdr->SetText(FText::FromString(TEXT("CHAT MACROS")));
            if (UVerticalBoxSlot* S = StatsVBox->AddChildToVerticalBox(MacroHdr))
                S->SetPadding(FMargin(0.f, 8.f, 0.f, 8.f));
        }

        BuildChatMacrosRows();
    }
}

void UPlayerDlg::BuildMedalsGrid(int32 Cols, int32 Rows)
{
    if (!medals_grid || !WidgetTree)
        return;

    medals_grid->ClearChildren();
    MedalImages.Reset();

    const int32 Total = Cols * Rows; // 16

    for (int32 i = 0; i < Total; ++i)
    {
        USizeBox* SB = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
        UImage* Img = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass());

        if (!SB || !Img)
            continue;

        SB->SetWidthOverride(128.0f);
        SB->SetHeightOverride(64.f);
        SB->AddChild(Img);

        // Optional: start dim/empty
        Img->SetOpacity(0.2f);
        Img->SetVisibility(ESlateVisibility::HitTestInvisible);

        // Force brush size
        FSlateBrush B = Img->GetBrush();
        B.ImageSize = FVector2D(128.0f, 64.f);
        Img->SetBrush(B);

        const int32 Row = i / Cols;
        const int32 Col = i % Cols;

        if (UUniformGridSlot* CSlot = medals_grid->AddChildToUniformGrid(SB, Row, Col))
        {
            CSlot->SetHorizontalAlignment(HAlign_Center);
            CSlot->SetVerticalAlignment(VAlign_Center);
        }

        MedalImages.Add(Img);
    }
}

void UPlayerDlg::BuildChatMacrosRows()
{
    if (!WidgetTree || !StatsVBox)
        return;

    MacroEdits.SetNum(10);

    // 1..9 then 0 (NO LAMBDAS)
    for (int32 i = 1; i <= 9; ++i)
    {
        UEditableTextBox* E = MakeEditBox(false);
        MacroEdits[i] = E;

        AddStatRow(FText::FromString(FString::FromInt(i)), E);
    }

    {
        UEditableTextBox* E = MakeEditBox(false);
        MacroEdits[0] = E;

        AddStatRow(FText::FromString(TEXT("0")), E);
    }
}

// ------------------------------------------------------------------------
// Model <-> UI (SUBSYSTEM)
// ------------------------------------------------------------------------

bool UPlayerDlg::UpdatePlayerFromUI_Subsystem()
{
    UStarshatterPlayerSubsystem* SS = GetPlayerSS();
    if (!SS)
        return false;

    // Make sure it has loaded at least once
    if (!SS->HasLoaded())
        SS->LoadPlayer();

    FS_PlayerGameInfo& Info = SS->GetMutablePlayerInfo();
    if (edt_callsign && !Info.bCallsignFromPlatform)
        Info.Callsign = edt_callsign->GetText().ToString().TrimStartAndEnd();


    if (edt_signature)
        Info.Signature = edt_signature->GetText().ToString().TrimStartAndEnd();

    // Chat macros (10)
    if (MacroEdits.Num() == 10)
    {
        Info.ChatMacros.SetNum(10);
        for (int32 i = 0; i < 10; ++i)
        {
            if (MacroEdits[i])
                Info.ChatMacros[i] = MacroEdits[i]->GetText().ToString();
        }
    }

    return true;
}

void UPlayerDlg::RefreshUIFromSubsystem()
{
    UStarshatterPlayerSubsystem* SS = GetPlayerSS();
    if (!SS)
    {
        if(GetWorld() && GetWorld()->IsGameWorld()) UE_LOG(LogPlayerDlg,Warning,TEXT("[PlayerDlg] RefreshUIFromSubsystem: PlayerSubsystem is NULL"));
        return;
    }

    if (!SS->HasLoaded())
        SS->LoadPlayer();

    const FS_PlayerGameInfo& Info = SS->GetPlayerInfo();

    UE_LOG(LogPlayerDlg, Warning, TEXT("[PlayerDlg] Refresh: Name='%s' Callsign='%s' Empire=%d Rank=%d"),
        *Info.Name, *Info.Callsign, Info.Empire, Info.Rank);

    // ------------------------------------------------------------
    // Left panel
    // ------------------------------------------------------------
    if (txt_profile_name)
        txt_profile_name->SetText(FText::FromString(Info.Name.IsEmpty() ? TEXT("<UNNAMED>") : Info.GetRankedDisplayName()));

    if (edt_name)
    {
        edt_name->SetIsReadOnly(true);
        edt_name->SetText(FText::FromString(Info.PilotFirstName.IsEmpty() ? Info.Name : Info.PilotFirstName));
    }
    if (txt_surname)
        txt_surname->SetText(FText::FromString(Info.PilotLastName));
    if (txt_pilot_sex)
        txt_pilot_sex->SetText(Info.PilotSex.IsNone() ? FText::GetEmpty() : FText::FromName(Info.PilotSex));
    if (txt_birth_date)
        txt_birth_date->SetText(Info.PilotDateOfBirth.GetTicks() > 0
            ? FText::FromString(Info.PilotDateOfBirth.ToString(TEXT("%Y-%m-%d"))) : FText::GetEmpty());
    if (txt_home_system)
        txt_home_system->SetText(Info.HomeSystem.IsNone() ? FText::GetEmpty() : FText::FromName(Info.HomeSystem));
    bConfirmDantariJoin = false;
    if (DantariJoinLabel)
        DantariJoinLabel->SetText(INVTEXT("Join the Dantari Separatists"));
    if (DantariJoinButton)
    {
        const auto* Game = GetGameInstance();
        const auto* Runtime = Game ? Game->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
        const bool bEligible = MenuManager && Runtime && Runtime->GetGameMode() == EGameMode::MENU &&
            CampaignPresentationRules::CanJoinDantariSeparatists(Info);
        DantariJoinButton->SetVisibility(bEligible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    }
    if (edt_callsign)
    {
        edt_callsign->SetIsReadOnly(Info.bCallsignFromPlatform);
        edt_callsign->SetText(FText::FromString(Info.Callsign));
    }
    if (txt_current_unit)
    {
        FString UnitName = TEXT("UNASSIGNED");
        if (Campaign* Live = Campaign::GetCampaign())
            if (CombatGroup* Group = Live->GetPlayerGroup())
                UnitName = Group->GetDescription();
        txt_current_unit->SetText(FText::FromString(UnitName));
    }
    if (edt_signature) edt_signature->SetText(FText::FromString(Info.Signature));

    // Read-only
    if (txt_created)    txt_created->SetText(FText::FromString(UFormattingUtils::FormatDateFromUnixSeconds(Info.CreateTime)));
    if (txt_flighttime) txt_flighttime->SetText(FText::FromString(UFormattingUtils::FormatTimeHMS((double)Info.FlightTime)));
    if (txt_missions)   txt_missions->SetText(FText::AsNumber(Info.PlayerMissions));
    if (txt_kills)      txt_kills->SetText(FText::AsNumber(Info.PlayerKills));
    if (txt_losses)     txt_losses->SetText(FText::AsNumber(Info.PlayerLosses));
    if (txt_points)     txt_points->SetText(FText::AsNumber(Info.PlayerPoints));
    if (GuildAttributeBonuses)
    {
        const auto Bonus = GuildCareerProgression::Attributes(Info);
        GuildAttributeBonuses->SetText(FText::Format(INVTEXT("DEX +{0}  INT +{1}  CHA +{2}"),
            FText::AsNumber(Bonus.Dexterity), FText::AsNumber(Bonus.Intelligence), FText::AsNumber(Bonus.Charisma)));
    }
    if (AwarenessValue)
    {
        int32 Awareness = 0;
        for (const auto& Career : Info.Guilds.CareerExperience)
            Awareness += GuildCareerProgression::Level(Career.Value);
        AwarenessValue->SetText(FText::AsNumber(Awareness));
    }

    const UEnum* EmpireEnum = StaticEnum<EEMPIRE_NAME>();
    const FString EmpireName = EmpireEnum && EmpireEnum->IsValidEnumValue(Info.Empire)
        ? EmpireEnum->GetDisplayNameTextByValue(Info.Empire).ToString() : FString();
    FactionInsignia::Set(EmpireLogo, EmpireName, 96.f);

    if (img_rank)
    {
        const bool bEnsignFloor = Info.bStartedAsEnsign || TrainingLessons::Passed(Info);
        const int32 RankId = bEnsignFloor
            ? FMath::Max(Info.Rank, UAwardInfoRegistry::RankFromName(TEXT("Ensign"))) : Info.Rank;
        const FRankInfo* Rank = UAwardInfoRegistry::FindRank(RankId, static_cast<EEMPIRE_NAME>(Info.Empire));
        UTexture2D* Texture = Rank ? Rank->SmallImage.LoadSynchronous() : nullptr;
        img_rank->SetBrushFromTexture(Texture, true);
        SetImageTextureFixed64(img_rank, Texture);
        img_rank->SetVisibility(Texture ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
    }
    ApplyMedalsMask(static_cast<uint32>(Info.MedalsMask), static_cast<EEMPIRE_NAME>(Info.Empire));

    // ------------------------------------------------------------
    // Macros
    // ------------------------------------------------------------
    if (MacroEdits.Num() == 10)
    {
        for (int32 i = 0; i < 10; ++i)
        {
            if (!MacroEdits[i])
                continue;

            const FString V = Info.ChatMacros.IsValidIndex(i) ? Info.ChatMacros[i] : FString();
            MacroEdits[i]->SetText(FText::FromString(V));
        }
    }
}

// ------------------------------------------------------------------------
// Actions
// ------------------------------------------------------------------------

void UPlayerDlg::OnDel()
{
    if(!SelectedSavedSlot.IsEmpty() && DeleteSavedConfirmation) DeleteSavedConfirmation->SetVisibility(ESlateVisibility::Visible);
}

void UPlayerDlg::OnApply()
{
    if(!SaveSelectedPlayer()) return;

    if (OnEmbeddedClose.IsBound())
    {
        OnEmbeddedClose.Execute();
        return;
    }

    if (manager)
        manager->ShowMenuDlg();
    else
        HideDlg();
}

void UPlayerDlg::OnCancel()
{
    RefreshUIFromSubsystem();

    if (OnEmbeddedClose.IsBound())
    {
        OnEmbeddedClose.Execute();
        return;
    }

    if (manager)
        manager->ShowMenuDlg();
    else
        HideDlg();
}

void UPlayerDlg::ApplyMedalsMask(uint32 MedalsMask, EEMPIRE_NAME Empire)
{
    // Safety
    if (MedalImages.Num() == 0)
        return;

    // ------------------------------------------------------------
    // Clear all 16 slots first
    // ------------------------------------------------------------
   // Clear all slots to transparent
    for (int32 i = 0; i < MedalImages.Num(); ++i)
    {
        if (UImage* Img = MedalImages[i])
        {
            Img->SetBrushFromTexture(nullptr, true);
            Img->SetOpacity(0.f);   // fully transparent
            Img->SetVisibility(ESlateVisibility::HitTestInvisible);

            // Still force 64x64 so layout doesn't collapse
            FSlateBrush B = Img->GetBrush();
            B.ImageSize = FVector2D(64.f, 64.f);
            Img->SetBrush(B);
        }
    }

    // ------------------------------------------------------------
    // For each of the 16 possible medal flags
    // ------------------------------------------------------------
    const int32 MaxSlots = FMath::Min(16, MedalImages.Num());

    for (int32 XSlot = 0; XSlot < MaxSlots; ++XSlot)
    {
        const uint32 MedalFlag = (1u << XSlot);

        // Player does not have this medal
        if ((MedalsMask & MedalFlag) == 0)
            continue;

        const FMedalInfo* Row = UAwardInfoRegistry::FindMedal(MedalFlag, Empire);
        if (!Row)
        {
            UE_LOG(LogTemp, Warning,
                TEXT("[ApplyMedalsMask] Owned medal flag %u but no row found."),
                MedalFlag);
            continue;
        }

        UTexture2D* Tex = nullptr;
        if (!Row->SmallImage.IsNull())
            Tex = Row->SmallImage.LoadSynchronous();

        if (UImage* Img = MedalImages[XSlot])
        {
            Img->SetOpacity(1.0f);
            Img->SetBrushFromTexture(Tex, true);

            FSlateBrush B = Img->GetBrush();
            B.ImageSize = FVector2D(64.f, 64.f);
            Img->SetBrush(B);
        }
    }
}

void UPlayerDlg::Debug_ShowAllMedals()
{
    const int32 Count = FMath::Min(MedalImages.Num(), 16);

    UStarshatterGameDataSubsystem* GD = nullptr;
    if (UWorld* W = GetWorld())
        if (UGameInstance* GI = W->GetGameInstance())
            GD = GI->GetSubsystem<UStarshatterGameDataSubsystem>();

    for (int32 i = 0; i < Count; ++i)
    {
        UImage* Img = MedalImages[i];
        if (!Img) continue;

        const int32 MedalId = i + 1;

        UTexture2D* MedalTex = nullptr;

        if (GD)
        {
            FMedalInfo Row;
            if (GD->GetMedalInfo(MedalId, Row))
            {
                if (Row.SmallImage.IsValid())
                {
                    MedalTex = Row.SmallImage.Get();
                }
                else if (!Row.SmallImage.IsNull())
                {
                    MedalTex = Row.SmallImage.LoadSynchronous();
                }

                UE_LOG(LogTemp, Warning, TEXT("[MedalTest] MedalId=%d Soft=%s Tex=%s"),
                    MedalId,
                    *Row.SmallImage.ToSoftObjectPath().ToString(),
                    MedalTex ? *MedalTex->GetName() : TEXT("NULL"));
            }
            else
            {
                UE_LOG(LogTemp, Warning, TEXT("[MedalTest] MedalId=%d NOT FOUND in cache/table"), MedalId);
            }
        }

        Img->SetVisibility(ESlateVisibility::HitTestInvisible);
        Img->SetOpacity(1.0f);
        Img->SetBrushFromTexture(MedalTex, true);

        // Enforce 64x64 brush size
        FSlateBrush B = Img->GetBrush();
        B.ImageSize = FVector2D(64.f, 64.f);
        Img->SetBrush(B);
    }
}




TSharedRef<SWidget> UPlayerDlg::RebuildWidget()
{
    BuildModernShell();return Super::RebuildWidget();
}
static TSharedRef<SWidget> BuildPersonalArms(const FS_PlayerGameInfo& Pilot)
{
    auto PersonalArms=SNew(SVerticalBox);
    PersonalArms->AddSlot().AutoHeight().Padding(0,0,0,8)
        [SNew(STextBlock).Text(INVTEXT("PERSONAL ARMS")).Font(MissionUIStyle::GetHeaderFont(16))];
    const bool bHasSidearm=Pilot.OwnedPersonalArms.Contains(TEXT("PersonalArms/OrionPPG"));
    PersonalArms->AddSlot().AutoHeight()
        [SNew(SHorizontalBox)
            +SHorizontalBox::Slot().AutoWidth().Padding(0,0,8,0)[SNew(SShipSystemIcon).Icon(EShipSystemIcon::Gun)]
            +SHorizontalBox::Slot().FillWidth(1)
                [SNew(STextBlock).Text(bHasSidearm
                    ? (Pilot.bOrionSidearmInCabinSafe ? INVTEXT("Orion PPG Sidearm - Cabin safe") : INVTEXT("Orion PPG Sidearm"))
                    : INVTEXT("No personal arms owned."))
                    .Font(MissionUIStyle::GetRowFont(13))]];
    PersonalArms->AddSlot().AutoHeight().Padding(0,8,0,0)
        [SNew(STextBlock).Text(Pilot.CanOwnOrionSidearm()
            ? INVTEXT("Sidearms are available through the Ship Store.")
            : INVTEXT("Sidearms are restricted to Security, Command staff, and pilots.")).AutoWrapText(true)];
    return PersonalArms;
}

void UPlayerDlg::BuildModernShell()
{
    if(ModernShell || !WidgetTree) return;
    auto Shell=ModernMenuLayout::Build(WidgetTree,TEXT("PLAYER LOGBOOK"));
    CancelButton=ModernMenuLayout::AddArrow(WidgetTree,Shell.Actions,CancelButton.Get(),false);
    auto* Profile=ModernMenuLayout::AddButton(WidgetTree,Shell.Actions,nullptr,TEXT("PROFILE"));
    auto* Service=ModernMenuLayout::AddButton(WidgetTree,Shell.Actions,nullptr,TEXT("SERVICE RECORD"));
    auto* Awards=ModernMenuLayout::AddButton(WidgetTree,Shell.Actions,nullptr,TEXT("AWARDS"));
    auto* Macros=ModernMenuLayout::AddButton(WidgetTree,Shell.Actions,nullptr,TEXT("CHAT MACROS"));
    Profile->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnProfileSection);
    Service->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnServiceSection);
    Awards->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnAwardsSection);
    Macros->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnMacrosSection);
    auto* Wardrobe = ModernMenuLayout::AddButton(WidgetTree, Shell.Actions, nullptr, TEXT("WARDROBE"));
    Wardrobe->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnWardrobeSection);
    auto* PlayerView = ModernMenuLayout::AddButton(WidgetTree, Shell.Actions, nullptr, TEXT("LIVE VIEW"));
    PlayerView->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnPlayerViewSection);
    auto* CharacterView = ModernMenuLayout::AddButton(WidgetTree, Shell.Actions, nullptr, TEXT("CHARACTER"));
    CharacterView->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnCharacterViewSection);
    auto* Arms = ModernMenuLayout::AddButton(WidgetTree, Shell.Actions, nullptr, TEXT("PERSONAL ARMS"));
    Arms->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnPersonalArmsSection);
    ApplyButton=ModernMenuLayout::AddArrow(WidgetTree,Shell.Actions,ApplyButton.Get(),true);
    RootCanvas=WidgetTree->ConstructWidget<UCanvasPanel>();
    auto* Content=WidgetTree->ConstructWidget<UBorder>();Content->SetBrushColor(FLinearColor(0.015f,0.025f,0.038f,1));Content->SetPadding(FMargin(0));Content->SetContent(RootCanvas);
    PlayerPages = WidgetTree->ConstructWidget<UWidgetSwitcher>();
    PlayerPages->AddChild(Content);
    auto* Catalog = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    Catalog->SetContent(UPlayerWardrobeDlg::BuildCatalog());
    PlayerPages->AddChild(Catalog);

    auto* View = WidgetTree->ConstructWidget<UVerticalBox>();
    PlayerViewPage = View;
    PlayerViewStatus = WidgetTree->ConstructWidget<UTextBlock>();
    PlayerViewStatus->SetText(INVTEXT("Live view is available during gameplay."));
    PlayerViewStatus->SetJustification(ETextJustify::Center);
    View->AddChildToVerticalBox(PlayerViewStatus);
    auto* Frame = WidgetTree->ConstructWidget<UScaleBox>();
    Frame->SetStretch(EStretch::ScaleToFit);
    auto* PreviewSize = WidgetTree->ConstructWidget<USizeBox>();
    PreviewSize->SetWidthOverride(640.f);
    PreviewSize->SetHeightOverride(360.f);
    PlayerViewImage = WidgetTree->ConstructWidget<UImage>();
    PreviewSize->AddChild(PlayerViewImage);
    Frame->AddChild(PreviewSize);
    View->AddChildToVerticalBox(Frame)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    PlayerPages->AddChild(View);
    PlayerPages->AddChild(WidgetTree->ConstructWidget<UNativeWidgetHost>());
    auto* CharacterPage = WidgetTree->ConstructWidget<UNativeWidgetHost>();
    CharacterPage->SetContent(MakeOrionCharacterViewer(GetGameInstance()));
    PlayerPages->AddChild(CharacterPage);
    Shell.Body->AddChildToVerticalBox(PlayerPages)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    WidgetTree->RootWidget=Shell.Root;ModernShell=Shell.Root;
}
void UPlayerDlg::ScrollToSection(UWidget* Widget)
{
    if (PlayerPages) PlayerPages->SetActiveWidgetIndex(0);
    if(StatsScroll && Widget) StatsScroll->ScrollWidgetIntoView(Widget,true,EDescendantScrollDestination::TopOrLeft);
}
void UPlayerDlg::OnProfileSection() {ScrollToSection(edt_name);}
void UPlayerDlg::OnServiceSection() {ScrollToSection(txt_created);}
void UPlayerDlg::OnAwardsSection() {ScrollToSection(medals_grid);}
void UPlayerDlg::OnMacrosSection() {if(MacroEdits.IsValidIndex(1)) ScrollToSection(MacroEdits[1]);}

void UPlayerDlg::OnWardrobeSection()
{
    if (PlayerPages) PlayerPages->SetActiveWidgetIndex(1);
}

void UPlayerDlg::OnPersonalArmsSection()
{
    if (!PlayerPages)
        return;
    auto* Arms = Cast<UNativeWidgetHost>(PlayerPages->GetChildAt(3));
    auto* Players = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (Arms && Players && Players->HasLoaded())
    {
        Arms->SetContent(BuildPersonalArms(Players->GetPlayerInfo()));
        PlayerPages->SetActiveWidget(Arms);
    }
}

void UPlayerDlg::OnPlayerViewSection()
{
    if (!PlayerPages || !PlayerViewPage)
        return;
    PlayerPages->SetActiveWidget(PlayerViewPage);
    if (UWorld* World = GetWorld())
    {
        World->GetTimerManager().SetTimer(PlayerViewTimer, this, &UPlayerDlg::UpdatePlayerView, 0.1f, true);
        UpdatePlayerView();
    }
}

void UPlayerDlg::OnCharacterViewSection()
{
    if (PlayerPages)
        PlayerPages->SetActiveWidgetIndex(4);
}

void UPlayerDlg::ReleasePlayerView()
{
    if (UWorld* World = GetWorld())
        World->GetTimerManager().ClearTimer(PlayerViewTimer);
    if (PlayerViewImage)
        PlayerViewImage->SetBrush(FSlateBrush{});
    if (IsValid(PlayerViewCapture))
        PlayerViewCapture->Destroy();
    PlayerViewCapture = nullptr;
    PlayerViewTarget = nullptr;
    if (PlayerViewStatus)
        PlayerViewStatus->SetVisibility(ESlateVisibility::Visible);
}

void UPlayerDlg::UpdatePlayerView()
{
    if (!PlayerPages || !PlayerViewPage || !IsVisible() ||
        PlayerPages->GetActiveWidget() != PlayerViewPage)
    {
        ReleasePlayerView();
        return;
    }

    const APlayerController* PC = GetOwningPlayer();
    const APlayerCameraManager* Camera = PC ? PC->PlayerCameraManager.Get() : nullptr;
    UWorld* World = GetWorld();
    if (!World || !World->IsGameWorld() || !Camera || !PC->GetPawn())
    {
        ReleasePlayerView();
        return;
    }

    if (!IsValid(PlayerViewCapture))
    {
        FActorSpawnParameters Params;
        Params.ObjectFlags |= RF_Transient;
        PlayerViewCapture = World->SpawnActor<ASceneCapture2D>(Params);
        if (!PlayerViewCapture)
            return;

        USceneCaptureComponent2D* Capture = PlayerViewCapture->GetCaptureComponent2D();
        Capture->bCaptureEveryFrame = false;
        Capture->bCaptureOnMovement = false;
        Capture->CaptureSource = SCS_FinalColorLDR;

        PlayerViewTarget = NewObject<UTextureRenderTarget2D>(this);
        PlayerViewTarget->RenderTargetFormat = RTF_RGBA8_SRGB;
        PlayerViewTarget->InitAutoFormat(640, 360);
        Capture->TextureTarget = PlayerViewTarget;
        FSlateBrush Brush;
        Brush.SetResourceObject(PlayerViewTarget);
        Brush.SetImageSize(FVector2D(640.f, 360.f));
        PlayerViewImage->SetBrush(Brush);
        PlayerViewStatus->SetVisibility(ESlateVisibility::Collapsed);
    }

    const FMinimalViewInfo& View = Camera->GetCameraCacheView();
    PlayerViewCapture->SetActorLocationAndRotation(View.Location, View.Rotation);
    USceneCaptureComponent2D* Capture = PlayerViewCapture->GetCaptureComponent2D();
    Capture->FOVAngle = View.FOV;
    Capture->PostProcessSettings = View.PostProcessSettings;
    Capture->PostProcessBlendWeight = View.PostProcessBlendWeight;
    Capture->CaptureScene();
}

void UPlayerDlg::BuildSavedPlayerControls()
{
    auto* Heading=WidgetTree->ConstructWidget<UTextBlock>();Heading->SetText(FText::FromString(TEXT("SAVED GAMES")));Heading->SetFont(MissionUIStyle::GetHeaderFont(22));Heading->SetColorAndOpacity(FLinearColor::White);
    LeftPanel->AddChildToVerticalBox(Heading)->SetPadding(FMargin(0,20,0,10));
    SavedPlayersCombo=WidgetTree->ConstructWidget<UComboBoxString>();
    SavedPlayersCombo->OnSelectionChanged.AddUniqueDynamic(this,&UPlayerDlg::OnSavedPlayerChanged);LeftPanel->AddChildToVerticalBox(SavedPlayersCombo)->SetPadding(FMargin(0,0,0,12));
    auto* Row = WidgetTree->ConstructWidget<UHorizontalBox>();
    auto* Height = WidgetTree->ConstructWidget<USizeBox>();
    Height->SetHeightOverride(48);
    Height->SetContent(Row);
    LeftPanel->AddChildToVerticalBox(Height)->SetPadding(FMargin(0, 4));

    auto Add = [&](UButton* Existing, const TCHAR* Caption, const TCHAR* Color, const TCHAR* IconPath)
    {
        auto* Button = ModernMenuLayout::AddButton(WidgetTree, Row, Existing, Caption);
        MissionUIStyle::ApplyActionButtonStyle(Button, Color);
        MissionUIStyle::SetToolTip(Button, FText::FromString(Caption));
        if (auto* Texture = LoadObject<UTexture2D>(nullptr, IconPath))
        {
            auto* Icon = WidgetTree->ConstructWidget<UImage>();
            Icon->SetBrushFromTexture(Texture);
            Icon->SetVisibility(ESlateVisibility::HitTestInvisible);
            auto* Size = WidgetTree->ConstructWidget<USizeBox>();
            Size->SetWidthOverride(24);
            Size->SetHeightOverride(24);
            Size->SetContent(Icon);
            Button->SetContent(Size);
            if (auto* Slot = Cast<UButtonSlot>(Size->Slot))
            {
                Slot->SetHorizontalAlignment(HAlign_Center);
                Slot->SetVerticalAlignment(VAlign_Center);
            }
        }
        return Button;
    };

    SaveSavedButton = Add(nullptr, TEXT("Save Game"), TEXT("Green"),
        TEXT("/Game/SciFiUIComponents/Textures/Icons3/T_Icon_Save.T_Icon_Save"));
    SaveSavedButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnSaveSavedPlayer);
    DeletePlayerButton = Add(DeletePlayerButton.Get(), TEXT("Delete Game"), TEXT("Red"),
        TEXT("/Game/SciFiUIComponents/Textures/Icons1/T_ICON_Delete.T_ICON_Delete"));
    DeletePlayerButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnDel);
    LoadSavedButton = Add(nullptr, TEXT("Load Game"), TEXT("Blue"),
        TEXT("/Game/SciFiUIComponents/Textures/Icons3/T_Icon_Folder.T_Icon_Folder"));
    LoadSavedButton->OnClicked.AddUniqueDynamic(this, &UPlayerDlg::OnLoadSavedPlayer);
    SavedPlayerStatus=WidgetTree->ConstructWidget<UTextBlock>();SavedPlayerStatus->SetFont(MissionUIStyle::GetRowFont(17));SavedPlayerStatus->SetColorAndOpacity(FLinearColor(0.16f,0.77f,0.91f,1));SavedPlayerStatus->SetWrapTextAt(310);LeftPanel->AddChildToVerticalBox(SavedPlayerStatus)->SetPadding(FMargin(0,14));
    DeleteSavedConfirmation=WidgetTree->ConstructWidget<UVerticalBox>();
    auto* Question=WidgetTree->ConstructWidget<UTextBlock>();Question->SetText(FText::FromString(TEXT("Delete the selected saved game?")));Question->SetAutoWrapText(true);Question->SetFont(MissionUIStyle::GetRowFont(18));Question->SetColorAndOpacity(FLinearColor::White);DeleteSavedConfirmation->AddChildToVerticalBox(Question);
    auto* Actions=WidgetTree->ConstructWidget<UHorizontalBox>();DeleteSavedConfirmation->AddChildToVerticalBox(Actions)->SetPadding(FMargin(0,10));
    auto* Delete=ModernMenuLayout::AddButton(WidgetTree,Actions,nullptr,TEXT("DELETE"));MissionUIStyle::ApplyActionButtonStyle(Delete,TEXT("Red"));Delete->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnConfirmDeleteSavedPlayer);
    auto* Keep=ModernMenuLayout::AddButton(WidgetTree,Actions,nullptr,TEXT("CANCEL"));Keep->OnClicked.AddUniqueDynamic(this,&UPlayerDlg::OnKeepSavedPlayer);
    DeleteSavedConfirmation->SetVisibility(ESlateVisibility::Collapsed);LeftPanel->AddChildToVerticalBox(DeleteSavedConfirmation);
    RefreshSavedPlayerList();
}
void UPlayerDlg::RefreshSavedPlayerList()
{
    if(!SavedPlayersCombo) return;
    bRefreshingSavedPlayers=true;SavedPlayersCombo->ClearOptions();SavedPlayerSlots.Reset();
    if(auto* SS=GetPlayerSS())
    {
        if(SelectedSavedSlot.IsEmpty()) SelectedSavedSlot=SS->GetActiveSavedPlayerSlot();
        const auto Saved=SS->GetSavedPlayers();
        // First access may import the pre-existing single pilot save.
        if(SelectedSavedSlot.IsEmpty()) SelectedSavedSlot=SS->GetActiveSavedPlayerSlot();
        for (const auto& Entry : Saved)
        {
            const FString Timestamp = Entry.SavedAt.GetTicks() > 0
                ? Entry.SavedAt.ToString(TEXT("%Y-%m-%d %H:%M:%S UTC"))
                : TEXT("Time unknown");
            const FString Label = Entry.Slot.StartsWith(TEXT("SV_"))
                ? Entry.Slot + TEXT(".sav")
                : FString::Printf(TEXT("%s  |  %s"), *Entry.DisplayName, *Timestamp);
            SavedPlayersCombo->AddOption(Label);
            SavedPlayerSlots.Add(Entry.Slot);
        }
        const int32 Selected=SavedPlayerSlots.IndexOfByKey(SelectedSavedSlot);
        if(Selected!=INDEX_NONE) SavedPlayersCombo->SetSelectedIndex(Selected);else SelectedSavedSlot.Reset();
    }
    bRefreshingSavedPlayers=false;
    if(LoadSavedButton) LoadSavedButton->SetIsEnabled(!SelectedSavedSlot.IsEmpty());
    if(DeletePlayerButton) DeletePlayerButton->SetIsEnabled(!SelectedSavedSlot.IsEmpty());
    if(DeleteSavedConfirmation) DeleteSavedConfirmation->SetVisibility(ESlateVisibility::Collapsed);
}
void UPlayerDlg::OnSavedPlayerChanged(FString Selected,ESelectInfo::Type SelectionType)
{
    if(bRefreshingSavedPlayers || !SavedPlayersCombo) return;
    const int32 Index=SavedPlayersCombo->GetSelectedIndex();SelectedSavedSlot=SavedPlayerSlots.IsValidIndex(Index)?SavedPlayerSlots[Index]:FString();
    if(LoadSavedButton) LoadSavedButton->SetIsEnabled(!SelectedSavedSlot.IsEmpty());
    if(DeletePlayerButton) DeletePlayerButton->SetIsEnabled(!SelectedSavedSlot.IsEmpty());
    OnKeepSavedPlayer();
}
bool UPlayerDlg::SaveSelectedPlayer(bool bTimestampedSnapshot)
{
    auto* SS = GetPlayerSS();
    if (!SS) return false;

    const FString Name = SS->GetPlayerInfo().Name;

    const FS_PlayerGameInfo BeforeSave=SS->GetPlayerInfo();
    if(!UpdatePlayerFromUI_Subsystem() || !(bTimestampedSnapshot ? SS->SavePlayerAs(Name, FString(), true) : SS->SaveActivePlayerProgress()))
    {SS->GetMutablePlayerInfo()=BeforeSave;if(SavedPlayerStatus) SavedPlayerStatus->SetText(FText::FromString(TEXT("Unable to save game. Please retry.")));return false;}
    SelectedSavedSlot=SS->GetActiveSavedPlayerSlot();RefreshSavedPlayerList();RefreshUIFromSubsystem();
    if(SavedPlayerStatus) SavedPlayerStatus->SetText(FText::FromString(TEXT("Game saved")));return true;
}
void UPlayerDlg::OnSaveSavedPlayer() {SaveSelectedPlayer(true);}
void UPlayerDlg::OnLoadSavedPlayer()
{
    auto* SS=GetPlayerSS();if(!SS || SelectedSavedSlot.IsEmpty()) return;
    const bool Loaded=SS->LoadSavedPlayer(SelectedSavedSlot);
    if(Loaded){RefreshUIFromSubsystem();OnKeepSavedPlayer();}
    if(SavedPlayerStatus) SavedPlayerStatus->SetText(FText::FromString(Loaded?TEXT("Game loaded"):TEXT("Unable to load selected save")));
}
void UPlayerDlg::OnConfirmDeleteSavedPlayer()
{
    auto* SS=GetPlayerSS();if(!SS || SelectedSavedSlot.IsEmpty()) return;
    const bool Deleted=SS->DeleteSavedPlayer(SelectedSavedSlot);
    if(Deleted){SelectedSavedSlot.Reset();RefreshSavedPlayerList();}
    OnKeepSavedPlayer();if(SavedPlayerStatus) SavedPlayerStatus->SetText(FText::FromString(Deleted?TEXT("Saved game deleted"):TEXT("Unable to delete selected save")));
}
void UPlayerDlg::OnJoinDantariSeparatists()
{
    auto* Game = Cast<USSWGameInstance>(GetGameInstance());
    auto* Players = GetPlayerSS();
    const auto* Runtime = Game ? Game->GetSubsystem<USSWRuntimeSubsystem>() : nullptr;
    if (!Players || !MenuManager || !Runtime || Runtime->GetGameMode() != EGameMode::MENU ||
        !CampaignPresentationRules::CanJoinDantariSeparatists(Players->GetPlayerInfo()))
        return;

    if (!bConfirmDantariJoin)
    {
        bConfirmDantariJoin = true;
        DantariJoinLabel->SetText(INVTEXT("Confirm transfer to the Dantari Separatists"));
        return;
    }

    FS_PlayerGameInfo& Profile = Players->GetMutablePlayerInfo();
    const FS_PlayerGameInfo Previous = Profile;
    Profile.Empire = static_cast<int32>(EEMPIRE_NAME::Dantari);
    Profile.Campaign = 0;
    Profile.CampaignRowName = NAME_None;
    Profile.PendingFleetDeploymentCampaign = 0;
    if (!Players->SaveActivePlayerProgress())
    {
        Profile = Previous;
        DantariJoinLabel->SetText(INVTEXT("Transfer could not be saved. Try again."));
        bConfirmDantariJoin = false;
        return;
    }

    Game->ClearCampaignAssignment();
    if (auto* Pilot = PlayerCharacter::GetCurrentPlayer())
        Pilot->FromPlayerInfo(Profile);
    RefreshUIFromSubsystem();
}

void UPlayerDlg::OnKeepSavedPlayer()
{
    if(DeleteSavedConfirmation) DeleteSavedConfirmation->SetVisibility(ESlateVisibility::Collapsed);
}

TSharedRef<SWidget> UPlayerDlg::BuildFlightStatistics(UGameInstance* Instance)
{
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    FS_PlayerGameInfo Pilot = Players ? Players->GetPlayerInfo() : FS_PlayerGameInfo{};
    if (const auto* Live = PlayerCharacter::GetCurrentPlayer();
        Live && (Pilot.Name.IsEmpty() || Pilot.Name.Equals(Live->GetName(), ESearchCase::IgnoreCase)))
    {
        Live->ToPlayerInfo(Pilot);
        Pilot.Empire = static_cast<int32>(Live->GetEmpire());
    }
    if (Pilot.Name.IsEmpty())
        return MissionUIStyle::MakeDataPane(SNew(STextBlock).Text(INVTEXT("No active pilot record.")));

    const auto Overview = SNew(SVerticalBox);
    const auto ServiceRecord = SNew(SVerticalBox);
    const auto Awards = SNew(SVerticalBox);
    const auto History = SNew(SVerticalBox);
    const auto Radio = SNew(SVerticalBox);
    TSharedRef<SVerticalBox> Rows = Overview;
    const auto Display = [](FString Value)
    {
        Value.TrimStartAndEndInline();
        if (Value.IsEmpty()) return INVTEXT("Unassigned");
        Value[0] = FChar::ToUpper(Value[0]);
        return FText::FromString(Value);
    };

    const auto AddSection = [&Rows](FText SectionTitle)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 12, 0, 4)
            [SNew(STextBlock).Text(SectionTitle).Font(MissionUIStyle::GetHeaderFont(14))
                .ColorAndOpacity(FLinearColor(.46f, .77f, .9f))];
    };
    const auto AddStat = [&Rows](FText Label, TAttribute<FText> Value)
    {
        Rows->AddSlot().AutoHeight().Padding(0, 1)
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(MissionUIStyle::RowBG).Padding(FMargin(10, 6))
            [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(.45f).Padding(0, 0, 10, 0)
            [SNew(STextBlock).Text(Label).Font(MissionUIStyle::GetRowFont(12)).AutoWrapText(true)]
            + SHorizontalBox::Slot().FillWidth(.55f)
            [SNew(STextBlock).Text(Value).Font(MissionUIStyle::GetRowFont(12))
                .Justification(ETextJustify::Right).AutoWrapText(true)]
            ]
        ];
    };
    const auto* EmpireEnum = StaticEnum<EEMPIRE_NAME>();
    FString Unit = Pilot.Squadron;
    if (auto* Active = Campaign::GetCampaign())
        if (auto* Group = Active->GetPlayerGroup()) Unit = UTF8_TO_TCHAR(Group->GetDescription());

    AddSection(INVTEXT("Pilot overview"));
    AddStat(INVTEXT("Callsign"), Display(Pilot.Callsign));
    AddStat(INVTEXT("Home system"),Display(Pilot.HomeSystem.IsNone()?TEXT("Janus"):Pilot.HomeSystem.ToString()));
    AddStat(INVTEXT("Home sector"),Display(Pilot.HomeRegion.IsNone()?TEXT("Janek"):Pilot.HomeRegion.ToString()));
    AddStat(INVTEXT("University graduated from"), Pilot.PilotGraduatingInstitution.IsEmpty()
        ? INVTEXT("Not specified") : FText::FromString(Pilot.PilotGraduatingInstitution));
    AddStat(INVTEXT("Next of kin"), Pilot.PilotNextOfKin.IsEmpty()
        ? INVTEXT("Not specified") : FText::FromString(Pilot.PilotNextOfKin));
    AddStat(INVTEXT("Faction"), EmpireEnum->IsValidEnumValue(Pilot.Empire)
        ? EmpireEnum->GetDisplayNameTextByValue(Pilot.Empire) : INVTEXT("Unassigned"));
    const TWeakObjectPtr<UGameInstance> WeakInstance(Instance);
    AddStat(INVTEXT("Guild"),TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Guilds=WeakInstance.IsValid()?WeakInstance->GetSubsystem<UGuildCatalogSubsystem>():nullptr;
        TArray<FString> Names;
        if (Guilds)
        {
            const auto Context = Guilds->GetContext();
            const auto& State = Guilds->GetState();
            for (const auto& Pair : State.Organizations)
            {
                const auto& Guild = Pair.Value;
                if (Guild.bDisbanded || !Guild.Members.Contains(Context.Pilot))
                    continue;
                if (Guild.Kind == EGuildKind::Career)
                {
                    if (Guild.Empire != Context.Empire)
                        continue;
                    const int32 XP = State.CareerExperience.FindRef(Guild.Definition);
                    const int32 Level = GuildCareerProgression::Level(XP);
                    Names.Add(FText::Format(Level == GuildCareerProgression::MaxLevel
                        ? INVTEXT("{0} (Level {1}, max)") : INVTEXT("{0} (Level {1}, {2}/{3} XP)"),
                        FText::FromString(Guild.DisplayName), FText::AsNumber(Level),
                        FText::AsNumber(FMath::Max(0, XP)), FText::AsNumber(GuildCareerProgression::RequiredExperience(Level + 1))).ToString());
                }
                else
                    Names.Add(Guild.DisplayName);
            }
        }
        Names.Sort();return Names.IsEmpty()?INVTEXT("No guild membership"):FText::FromString(FString::Join(Names,TEXT(" / ")));
    }));
    AddStat(INVTEXT("Guild attribute bonuses"), TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Players = WeakInstance.IsValid() ? WeakInstance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        const auto Bonus = Players ? GuildCareerProgression::Attributes(Players->GetPlayerInfo()) : FGuildCharacterAttributes{};
        return FText::Format(INVTEXT("Dexterity +{0}  /  Intelligence +{1}  /  Charisma +{2}"),
            FText::AsNumber(Bonus.Dexterity), FText::AsNumber(Bonus.Intelligence), FText::AsNumber(Bonus.Charisma));
    }));
    AddStat(INVTEXT("Wallet"),TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Players=WeakInstance.IsValid()?WeakInstance->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
        return FText::Format(INVTEXT("{0} CR"),FText::AsNumber(Players?TransactionAI::BalanceIncludingLegacy(Players->GetPlayerInfo().Economy,Players->GetPlayerInfo().InsuranceCredits):0));
    }));
    AddStat(INVTEXT("Universe time (GMT)"), TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Timer = WeakInstance.IsValid() ? WeakInstance->GetSubsystem<UTimerSubsystem>() : nullptr;
        return Timer && Timer->GetUniverseTimeSeconds() > 0
            ? FText::FromString(Timer->GetUniverseDateTimeString() + TEXT(" GMT")) : INVTEXT("Clock unavailable");
    }));
    AddStat(INVTEXT("Campaign elapsed"), TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Game = WeakInstance.IsValid() ? Cast<USSWGameInstance>(WeakInstance.Get()) : nullptr;
        return Game && Game->GetSubsystem<UTimerSubsystem>()
            ? FText::FromString(Game->GetCampaignTPlusString()) : INVTEXT("No active campaign clock");
    }));
    AddStat(INVTEXT("Current group"), TAttribute<FText>::CreateLambda([Fallback=Unit,Display]()
    {
        auto* Active = Campaign::GetCampaign();
        auto* Group = Active ? Active->GetPlayerGroup() : nullptr;
        return Display(Group ? FString(UTF8_TO_TCHAR(Group->GetDescription())) : Fallback);
    }));
    AddStat(INVTEXT("Campaign"), TAttribute<FText>::CreateLambda([WeakInstance]()
    {
        const auto* Catalog=WeakInstance.IsValid()?WeakInstance->GetSubsystem<UAgentCatalogSubsystem>():nullptr;
        return Catalog?Catalog->GetCurrentOperationName():INVTEXT("Unassigned");
    }));
    AddStat(INVTEXT("Enforcement"), FText::AsNumber(Pilot.EnforcementStanding));
    AddStat(INVTEXT("Team score"), TAttribute<FText>::CreateLambda([]()
    {
        auto* Active = Campaign::GetCampaign();
        return FText::AsNumber(Active ? Active->GetPlayerTeamScore() : 0);
    }));
    if (!Pilot.Squadron.IsEmpty() && Pilot.Squadron != Unit) AddStat(INVTEXT("Squadron"), Display(Pilot.Squadron));
    if (Pilot.CreateTime > 0)
        AddStat(INVTEXT("Service began"), FText::FromString(UFormattingUtils::FormatDateFromUnixSeconds(Pilot.CreateTime)));
    if (!Pilot.Signature.IsEmpty()) AddStat(INVTEXT("Signature"), Display(Pilot.Signature));

    if (auto* Simulation = Sim::GetSim())
    {
        if (auto* Mission = Simulation->GetMission())
            AddStat(INVTEXT("Current assignment"), Display(UTF8_TO_TCHAR(Mission->GetName())));
        if (auto* Ship = Simulation->GetPlayerShip())
            AddStat(INVTEXT("Current ship"), Display(UTF8_TO_TCHAR(Ship->GetName())));
        if (auto* Region = Simulation->GetActiveRegion())
        {
            if (auto* System = Region->GetSystem())
                AddStat(INVTEXT("Current system"), Display(UTF8_TO_TCHAR(System->GetName())));
            AddStat(INVTEXT("Current sector"), Display(UTF8_TO_TCHAR(Region->GetName())));
        }
    }

    Rows = ServiceRecord;
    AddSection(INVTEXT("Service record"));
    AddStat(INVTEXT("Flight training"), TrainingLessons::Passed(Pilot)
        ? INVTEXT("Graduate") : INVTEXT("In progress"));
    AddStat(INVTEXT("Flight time"), FText::FromString(UFormattingUtils::FormatTimeHMS(static_cast<double>(Pilot.FlightTime))));
    AddStat(INVTEXT("Missions flown"), FText::AsNumber(Pilot.PlayerMissions));
    AddStat(INVTEXT("Assignments completed"), FText::AsNumber(Pilot.CompletedMissions.Num()));
    AddStat(INVTEXT("Wins"), FText::AsNumber(Pilot.PlayerWins));
    AddStat(INVTEXT("Losses"), FText::AsNumber(Pilot.PlayerLosses));
    AddStat(INVTEXT("Kills"), FText::AsNumber(Pilot.PlayerKills));
    AddStat(INVTEXT("Deaths"), FText::AsNumber(Pilot.PlayerDeaths));
    AddStat(INVTEXT("Career points"), FText::AsNumber(Pilot.PlayerPoints));

    Rows = Awards;
    AddSection(INVTEXT("Decorations"));
    const auto* Data = Instance ? Instance->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr;
    const uint32 Medals = static_cast<uint32>(Pilot.MedalsMask);
    AddStat(INVTEXT("Awards earned"), FText::AsNumber(FMath::CountBits64(static_cast<uint64>(Medals))));
    if (Data)
        for (uint32 Bit = 0; Bit < 32; ++Bit)
        {
            const uint32 Flag = 1u << Bit;
            if ((Medals & Flag) != 0)
                if (const auto* Medal = UAwardInfoRegistry::FindMedal(Flag, static_cast<EEMPIRE_NAME>(Pilot.Empire));
                    Medal && !Medal->Name.IsEmpty())
                    Rows->AddSlot().AutoHeight().Padding(0, 3)
                        [SNew(STextBlock).Text(Display(Medal->Name)).Font(MissionUIStyle::GetRowFont(12))];
        }

    if (!Pilot.CompletedMissions.IsEmpty())
    {
        Rows = History;
        AddSection(INVTEXT("Recent completions"));
        const int32 First = FMath::Max(0, Pilot.CompletedMissions.Num() - 10);
        for (int32 Index = Pilot.CompletedMissions.Num() - 1; Index >= First; --Index)
        {
            const auto& Record = Pilot.CompletedMissions[Index];
            const auto* CampaignData = Data ? Data->GetCampaignByIndex1Based(Record.CampaignId) : nullptr;
            const FS_CampaignMission* Scene = CampaignData
                ? CampaignData->Missions.FindByPredicate([&Record](const auto& Entry) { return Entry.Id == Record.MissionId; })
                : nullptr;
            if (!Scene && Data && Record.CampaignId == Campaign::SINGLE_MISSIONS &&
                Record.MissionId > Mission::RegionalAgentMissionOffset)
                Scene = Data->FindSingleMissionScenario(Record.MissionId - Mission::RegionalAgentMissionOffset);
            const FText MissionTitle = Scene && !Scene->MissionName.IsEmpty()
                ? Display(Scene->MissionName)
                : FText::Format(INVTEXT("Assignment {0}"), FText::AsNumber(Record.MissionId));
            AddStat(MissionTitle, INVTEXT("Complete"));
        }
    }

    if (Pilot.ChatMacros.ContainsByPredicate([](const FString& Value) { return !Value.IsEmpty(); }))
    {
        Rows = Radio;
        AddSection(INVTEXT("Radio macros"));
        for (int32 Index = 0; Index < Pilot.ChatMacros.Num(); ++Index)
            if (!Pilot.ChatMacros[Index].IsEmpty())
                AddStat(FText::AsNumber(Index + 1), Display(Pilot.ChatMacros[Index]));
    }

    else
    {
        Radio->AddSlot().AutoHeight()[SNew(STextBlock).Text(INVTEXT("No chat macros configured.")).AutoWrapText(true)];
    }
    auto Pages=SNew(SWidgetSwitcher);
    Pages->AddSlot()[SNew(SScrollBox)+SScrollBox::Slot()
        [SNew(SHorizontalBox)
            +SHorizontalBox::Slot().FillWidth(1).Padding(0,0,8,0)
                [SNew(SVerticalBox)+SVerticalBox::Slot().AutoHeight()[Overview]+SVerticalBox::Slot().AutoHeight()[Awards]]
            +SHorizontalBox::Slot().FillWidth(1).Padding(8,0,0,0)
                [SNew(SVerticalBox)+SVerticalBox::Slot().AutoHeight()[ServiceRecord]+SVerticalBox::Slot().AutoHeight()[History]]]];
    Pages->AddSlot()[SNew(SScrollBox)+SScrollBox::Slot()[Radio]];
    Pages->AddSlot()[SNew(SScrollBox)+SScrollBox::Slot()[SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[SNew(SEconomyServiceStatusPanel).GameInstance(Instance)]
        +SVerticalBox::Slot().AutoHeight()[SNew(SFractalVerseStatusPanel).GameInstance(Instance)]]];
    Pages->AddSlot()[UPlayerWardrobeDlg::BuildCatalog()];
    Pages->AddSlot()[BuildPersonalArms(Pilot)];
    Pages->AddSlot()[MakeOrionCharacterViewer(Instance)];

    auto Tabs=SNew(SHorizontalBox);
    const auto AddTab=[&](int32 Index,EShipSystemIcon Icon,FText Caption)
    {
        Tabs->AddSlot().AutoWidth().Padding(0,0,8,0)
        [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(Caption)).ContentPadding(FMargin(12,6))
            .ButtonColorAndOpacity_Lambda([Pages,Index](){return Pages->GetActiveWidgetIndex()==Index?MissionUIStyle::RowSelectedBG:MissionUIStyle::RowBG;})
            .OnClicked_Lambda([Pages,Index](){Pages->SetActiveWidgetIndex(Index);return FReply::Handled();})
            [SNew(SHorizontalBox)
                +SHorizontalBox::Slot().AutoWidth().Padding(0,0,8,0)[SNew(SShipSystemIcon).Icon(Icon)]
                +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(Caption).Font(MissionUIStyle::GetRowFont(13)).ColorAndOpacity(FLinearColor::White)]]];
    };
    AddTab(0,EShipSystemIcon::Agent,INVTEXT("LOGBOOK"));
    AddTab(1,EShipSystemIcon::Radio,INVTEXT("CHAT MACROS"));
    AddTab(2,EShipSystemIcon::Sensor,INVTEXT("SERVER"));
    AddTab(3,EShipSystemIcon::Appearance,INVTEXT("WARDROBE"));
    AddTab(4,EShipSystemIcon::Gun,INVTEXT("PERSONAL ARMS"));
    AddTab(5,EShipSystemIcon::Appearance,INVTEXT("CHARACTER"));
    return MissionUIStyle::MakeDataPane(SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)
            [SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(0,0,14,0)
                    [SNew(SPlatformAvatarWidget).GameInstance(Instance)]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [SNew(STextBlock).Text(Display(Pilot.GetRankedDisplayName())).Font(MissionUIStyle::GetHeaderFont(18)).AutoWrapText(true)]]
        +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,10)[Tabs]
        +SVerticalBox::Slot().FillHeight(1)[Pages]);
}
