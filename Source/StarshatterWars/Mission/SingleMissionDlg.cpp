/* Starshatter Wars - modern single-mission roster.
   Uses legacy Single Missions campaign and original PREP-mode handoff.
   The existing MissionSelectDlg is intentionally not modified. */
#include "SingleMissionDlg.h"
#include "AgentsDlg.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "SSWMissionMods.h"
#include "Misc/Crc.h"
#include "MissionRankRules.h"
#include "MissionText.h"
#include "MissionCompletionStatus.h"
#include "SSWGameInstance.h"
#include "PlayerCharacter.h"
#include "YardReserve.h"
#include "StarshatterPlayerSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/ButtonSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/ScrollBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Styling/CoreStyle.h"
#include "Campaign.h"
#include "CombatEvent.h"
#include "ShipDesign.h"
#include "MissionInfo.h"
#include "ConfirmDlg.h"
#include "Mission.h"
#include "FormatUtil.h"
#include "StarshatterGameDataSubsystem.h"
#include "SSWRuntimeSubsystem.h"
#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "FormatUtil.h"
#include "MenuScreen.h"
#include "StarshatterUIStyleSubsystem.h"
#include "MissionUIStyle.h"



static bool StoryComesBefore(const FS_CampaignMission& A, const FS_CampaignMission& B)
{
    if (A.StoryCampaignId != B.StoryCampaignId) return A.StoryCampaignId < B.StoryCampaignId;
    if (A.StoryUnlockScene != B.StoryUnlockScene) return A.StoryUnlockScene < B.StoryUnlockScene;
    return A.Id < B.Id;
}

static FString StoryUnavailableReason(const FS_CampaignMission& Scenario, UGameInstance* Instance)
{
    const auto* GI = Cast<USSWGameInstance>(Instance);
    Campaign* Active = Campaign::GetCampaign();
    if (!Active || Active->GetCampaignId() != Scenario.StoryCampaignId)
        return TEXT("Select this story's campaign first.");

    const int32 RequiredRank = MissionRankRules::Required(Scenario);
    if (!MissionRankRules::Unlocked(RequiredRank))
        return MissionRankRules::Requirement(RequiredRank);
    auto* Pilot = PlayerCharacter::GetCurrentPlayer();
    if (YardReserve::IsMission(Scenario.Id))
    {
        const auto* History=GI ? GI->CampaignSave : nullptr;
        if (!Pilot || !YardReserve::Authorized(Scenario.StoryCampaignId,Scenario.Id,Pilot->GetEmpire()))
            return TEXT("Reserved for the fleet facing this crisis.");
        if (!History || History->CampaignIndex!=Scenario.StoryCampaignId || !History->HasPlayedScene(Scenario.StoryUnlockScene))
            return TEXT("Awaiting an emergency order from fleet command.");
        FCampaignFleet::Prepare(*Active);
        if (!YardReserve::Select(Active->GetPersistentFleet(),Scenario.Id).Valid())
            return TEXT("No further reactivation authorised for this crisis.");
        return FString();
    }
    auto* GameData = Instance ? Instance->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr;
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (const UDataTable* Table = GameData ? GameData->GetStoryMissionsDataTable() : nullptr)
    {
        for (const auto& Row : Table->GetRowMap())
        {
            const auto& Previous = *reinterpret_cast<const FS_CampaignMission*>(Row.Value);
            if (Previous.Id > 0 && Previous.StoryCampaignId == Scenario.StoryCampaignId &&
                !YardReserve::IsMission(Previous.Id) && StoryComesBefore(Previous, Scenario) &&
                (!Players || !Players->GetPlayerInfo().HasCompletedMission(Scenario.StoryCampaignId, Previous.Id)))
                return TEXT("Complete the earlier story mission first.");
        }
    }
    for (const FS_MissionElement& Element : Scenario.Element)
    {
        if (Element.Player <= 0) continue;
        const ShipDesign* Design = ShipDesignRegistry::FindLegacy(Element.Design);
        FRankInfo RankInfo;
        const bool bGranted = Pilot && Design && (Pilot->CanCommand(Design->type) ||
            (GameData && GameData->GetRankInfo(Pilot->GetRank(), RankInfo) &&
                (RankInfo.GrantedShipClasses & Design->type) != 0));
        if (!bGranted)
            return TEXT("Your pilot has not been granted this ship class.");
    }

    if (Scenario.StoryUnlockScene.IsEmpty())
        return FString();
    const UCampaignSave* Save = GI ? GI->CampaignSave : nullptr;
    if (Save && Save->CampaignIndex == Scenario.StoryCampaignId && Save->HasPlayedScene(Scenario.StoryUnlockScene))
        return FString();

    ListIter<CombatEvent> Events = Active->GetEvents();
    while (++Events)
    {
        const CombatEvent* Event = Events.value();
        if (Event && Event->SceneFile() && Scenario.StoryUnlockScene.Equals(ANSI_TO_TCHAR(Event->SceneFile()), ESearchCase::IgnoreCase) &&
            Event->GetTime() <= Active->GetTime())
            return FString();
    }
    return TEXT("Available when the corresponding campaign scene becomes due.");
}

namespace SingleMissionColors
{
    const FLinearColor Backdrop(0.012f, 0.025f, 0.045f, 1.0f);
    const FLinearColor Panel(0.025f, 0.055f, 0.083f, 0.97f);
    const FLinearColor Row(0.68f, 0.80f, 0.85f, 1.0f);
    const FLinearColor Selected(0.23f, 0.73f, 0.88f, 1.0f);
    const FLinearColor Accent(0.16f, 0.77f, 0.91f, 1.0f);
    const FLinearColor Primary(0.92f, 0.97f, 1.0f, 1.0f);
    const FLinearColor Muted(0.61f, 0.72f, 0.81f, 1.0f);
}

USingleMissionDlg::USingleMissionDlg(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    SetIsFocusable(true);
}

USingleMissionDlg::~USingleMissionDlg()
{
    for (Mission* OwnedModel : StandaloneBriefingModels)
        delete OwnedModel;
    StandaloneBriefingModels.Reset();
}

TSharedRef<SWidget> USingleMissionDlg::RebuildWidget()
{
    if (!WidgetTree) WidgetTree = NewObject<UWidgetTree>(this, UWidgetTree::StaticClass(), TEXT("WidgetTree"));
    BuildSingleMissionScreen();
    return Super::RebuildWidget();
}

void USingleMissionDlg::NativeConstruct()
{
    Super::NativeConstruct();
    BuildSingleMissionScreen();
}

UTextBlock* USingleMissionDlg::MakeLabel(const FString& Value, int32 Size,
    const FLinearColor& Tint, bool bWrap)
{
    UTextBlock* Label = WidgetTree->ConstructWidget<UTextBlock>();
    Label->SetText(FText::FromString(Value));
    // Match Campaign Selection's Serpentine header styling for titles.
    Label->SetFont(Size >= 22
        ? MissionUIStyle::GetHeaderFont(Size)
        : FCoreStyle::GetDefaultFontStyle("Regular", Size));
    Label->SetColorAndOpacity(FSlateColor(Tint));
    Label->SetAutoWrapText(bWrap);
    return Label;
}

UBorder* USingleMissionDlg::MakePanel(const FLinearColor& Tint)
{
    UBorder* Panel = WidgetTree->ConstructWidget<UBorder>();
    Panel->SetBrushColor(Tint);
    Panel->SetPadding(FMargin(18.f));
    return Panel;
}

UButton* USingleMissionDlg::MakeActionButton(const FString& Label, bool bEnabled, bool bRosterButton)
{
    UButton* Button = WidgetTree->ConstructWidget<UButton>();
    FButtonStyle Style = Button->GetStyle();
    Style.Normal.TintColor = FSlateColor(SingleMissionColors::Row);
    Style.Hovered.TintColor = FSlateColor(SingleMissionColors::Selected);
    Style.Pressed.TintColor = FSlateColor(SingleMissionColors::Accent);
    Button->SetStyle(Style);
    // Shared menu action styling matches Campaign Selection and other menus.
    // Roster entries retain distinct selected-state highlighting.
    if (!bRosterButton)
    {
        if (UGameInstance* GI = GetGameInstance())
        {
            if (UStarshatterUIStyleSubsystem* Styles = GI->GetSubsystem<UStarshatterUIStyleSubsystem>())
            {
                Styles->ApplyMenuButtonStyle(Button);
            }
        }
    }
    Button->SetIsEnabled(bEnabled);
    UTextBlock* Text = MakeLabel(Label, bRosterButton ? 17 : 15, FLinearColor::Black);
    if (UButtonSlot* ButtonContent = Cast<UButtonSlot>(Button->AddChild(Text)))
    {
        ButtonContent->SetPadding(FMargin(bRosterButton ? 16.f : 12.f, bRosterButton ? 11.f : 9.f));
        ButtonContent->SetHorizontalAlignment(HAlign_Left);
        ButtonContent->SetVerticalAlignment(VAlign_Center);
    }
    return Button;
}

void USingleMissionDlg::BuildSingleMissionScreen()
{
    if (!WidgetTree) return;
    if (WidgetTree->FindWidget(TEXT("SingleMission_Root"))) return;

    // Self-contained layout; WBP may remain the host class with no designer edits.
    UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("SingleMission_Root"));
    WidgetTree->RootWidget = Root;
    UBorder* Background = MakePanel(SingleMissionColors::Backdrop);
    if (UCanvasPanelSlot* BackgroundCanvas = Root->AddChildToCanvas(Background))
    {
        BackgroundCanvas->SetAnchors(FAnchors(0.f, 0.f, 1.f, 1.f));
        BackgroundCanvas->SetOffsets(FMargin(0.f));
    }
    UScaleBox* Scale = WidgetTree->ConstructWidget<UScaleBox>();
    Scale->SetStretch(EStretch::ScaleToFit);
    Scale->SetStretchDirection(EStretchDirection::DownOnly);
    Background->SetContent(Scale);
    USizeBox* FrameSize = WidgetTree->ConstructWidget<USizeBox>();
    FrameSize->SetWidthOverride(1600.f);
    FrameSize->SetHeightOverride(900.f);
    Scale->SetContent(FrameSize);
    UVerticalBox* Full = WidgetTree->ConstructWidget<UVerticalBox>();
    FrameSize->SetContent(Full);

    UVerticalBox* Heading = WidgetTree->ConstructWidget<UVerticalBox>();
    Full->AddChildToVerticalBox(Heading)->SetPadding(FMargin(5.f, 4.f, 5.f, 18.f));
    // Dark-grey title band, shared visually with the Campaign Selection header.
    UBorder* SingleTitleBand = MakePanel(FLinearColor(0.105f, 0.113f, 0.125f, 1.0f));
    SingleTitleBand->SetPadding(FMargin(18.f, 11.f, 18.f, 11.f));
    SingleTitleBand->SetContent(MakeLabel(IsStoryMissionView() ? TEXT("STORY MISSIONS") : IsCampaignMissionView() ? TEXT("CAMPAIGN MISSIONS") : (IsCustomMissionView() ? TEXT("CUSTOM MISSIONS") : TEXT("SINGLE MISSIONS")), 38, SingleMissionColors::Primary));
    Heading->AddChildToVerticalBox(SingleTitleBand)->SetPadding(FMargin(0.f, 7.f, 0.f, 7.f));
    // Mission selection hub tabs. The active tab is not clickable; Multiplayer
    // is intentionally disabled until its standalone session workflow is ready.
    UHorizontalBox* Tabs = WidgetTree->ConstructWidget<UHorizontalBox>();
    Heading->AddChildToVerticalBox(Tabs)->SetPadding(FMargin(0.f, 2.f, 0.f, 4.f));
    UButton* CampaignTab = MakeActionButton(TEXT("DYNAMIC"));
    UButton* SingleTab = MakeActionButton(TEXT("SINGLE"), IsCustomMissionView());
    UButton* CustomTab = MakeActionButton(TEXT("CUSTOM"), !IsCustomMissionView());
    Tabs->AddChildToHorizontalBox(CampaignTab)->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
    Tabs->AddChildToHorizontalBox(SingleTab)->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
    Tabs->AddChildToHorizontalBox(CustomTab)->SetPadding(FMargin(0.f, 0.f, 10.f, 0.f));
    CampaignTab->OnClicked.AddDynamic(this, &USingleMissionDlg::OnCampaignTabPressed);
    SingleTab->OnClicked.AddDynamic(this, &USingleMissionDlg::OnSingleTabPressed);
    CustomTab->OnClicked.AddDynamic(this, &USingleMissionDlg::OnCustomTabPressed);
    if (UTextBlock* ActiveText = Cast<UTextBlock>((IsCustomMissionView() ? CustomTab : SingleTab)->GetChildAt(0)))
        ActiveText->SetColorAndOpacity(FSlateColor(SingleMissionColors::Primary));
    UBorder* HeaderRule = MakePanel(SingleMissionColors::Accent);
    HeaderRule->SetPadding(FMargin(0.f));
    UVerticalBoxSlot* RuleSlot = Heading->AddChildToVerticalBox(HeaderRule);
    RuleSlot->SetPadding(FMargin(0.f, 16.f, 0.f, 0.f));
    USizeBox* RuleSize = WidgetTree->ConstructWidget<USizeBox>();
    RuleSize->SetHeightOverride(2.f);
    HeaderRule->SetContent(RuleSize);

    UHorizontalBox* Columns = WidgetTree->ConstructWidget<UHorizontalBox>();
    UVerticalBoxSlot* ColumnArea = Full->AddChildToVerticalBox(Columns);
    ColumnArea->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    ColumnArea->SetPadding(FMargin(5.f, 0.f, 5.f, 12.f));

    UBorder* LeftPanel = MakePanel(SingleMissionColors::Panel);
    UHorizontalBoxSlot* Left = Columns->AddChildToHorizontalBox(LeftPanel);
    FSlateChildSize LeftColumnSize(ESlateSizeRule::Fill);
    LeftColumnSize.Value = 0.88f;
    Left->SetSize(LeftColumnSize);
    Left->SetPadding(FMargin(0.f, 0.f, 14.f, 0.f));
    UVerticalBox* LeftContent = WidgetTree->ConstructWidget<UVerticalBox>();
    LeftPanel->SetContent(LeftContent);
    if (bTrainingView)
    {
        UButton* OverviewButton = WidgetTree->ConstructWidget<UButton>();
        UTextBlock* Caption = MakeLabel(TEXT("OPERATION OVERVIEW"), 16, FLinearColor::White);
        UButtonSlot* CaptionSlot = CastChecked<UButtonSlot>(OverviewButton->AddChild(Caption));
        CaptionSlot->SetHorizontalAlignment(HAlign_Center);
        CaptionSlot->SetVerticalAlignment(VAlign_Center);
        CaptionSlot->SetPadding(FMargin(14.f, 4.f));
        MissionUIStyle::ApplyActionButtonStyle(OverviewButton, TEXT("Cyan"));
        MissionUIStyle::SetToolTip(OverviewButton, NSLOCTEXT("Missions", "TrainingOverviewTooltip", "Show or hide the Operation Live Fire overview"));
        OverviewButton->OnClicked.AddDynamic(this, &USingleMissionDlg::ToggleTrainingOverview);

        USizeBox* OverviewSize = WidgetTree->ConstructWidget<USizeBox>();
        OverviewSize->SetMinDesiredWidth(350.f);
        OverviewSize->SetHeightOverride(40.f);
        OverviewSize->SetContent(OverviewButton);
        UVerticalBoxSlot* OverviewSlot = LeftContent->AddChildToVerticalBox(OverviewSize);
        OverviewSlot->SetHorizontalAlignment(HAlign_Left);
        OverviewSlot->SetPadding(FMargin(0.f, 0.f, 0.f, 18.f));
        TrainingOverview = MakeLabel(TEXT(""), 15, SingleMissionColors::Primary, true);
        TrainingOverview->SetVisibility(ESlateVisibility::Collapsed);
        LeftContent->AddChildToVerticalBox(TrainingOverview)->SetPadding(FMargin(0, 0, 0, 12));
        auto* AgentsButton = MakeActionButton(TEXT("AGENTS"));
        AgentsButton->OnClicked.AddUniqueDynamic(this, &USingleMissionDlg::OpenAgents);
        LeftContent->AddChildToVerticalBox(AgentsButton)->SetPadding(FMargin(0, 0, 0, 12));
    }
    LeftContent->AddChildToVerticalBox(MakeLabel(TEXT("MISSIONS"), 18, SingleMissionColors::Accent));
    MissionCountLabel = MakeLabel(TEXT(""), 13, SingleMissionColors::Muted);
    LeftContent->AddChildToVerticalBox(MissionCountLabel)->SetPadding(FMargin(0.f, 5.f, 0.f, 12.f));
    UScrollBox* RosterScroll = WidgetTree->ConstructWidget<UScrollBox>();
    LeftContent->AddChildToVerticalBox(RosterScroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
    MissionRoster = WidgetTree->ConstructWidget<UVerticalBox>();
    RosterScroll->AddChild(MissionRoster);

    UBorder* RightPanel = MakePanel(SingleMissionColors::Panel);
    UHorizontalBoxSlot* Right = Columns->AddChildToHorizontalBox(RightPanel);
    FSlateChildSize RightColumnSize(ESlateSizeRule::Fill);
    RightColumnSize.Value = 1.12f;
    Right->SetSize(RightColumnSize);
    // Constrain mission intelligence to the right column and scroll independently
    // of the roster and the action bar. Long SITREPs/objectives remain accessible.
    MissionDetailsScroll = WidgetTree->ConstructWidget<UScrollBox>(
        UScrollBox::StaticClass(), TEXT("SingleMission_DetailsScroll"));
    MissionDetailsScroll->SetOrientation(EOrientation::Orient_Vertical);
    MissionDetailsScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
    RightPanel->SetContent(MissionDetailsScroll);
    UVerticalBox* RightContent = WidgetTree->ConstructWidget<UVerticalBox>();
    MissionDetailsScroll->AddChild(RightContent);
    if (IsCampaignMissionView())
    {
        auto Card = [this, RightContent](const TCHAR* Header) -> UVerticalBox*
        {
            UBorder* CardBorder = MakePanel(FLinearColor(0.055f, 0.085f, 0.125f, 0.94f));
            CardBorder->SetPadding(FMargin(20.f, 16.f, 20.f, 18.f));
            RightContent->AddChildToVerticalBox(CardBorder)->SetPadding(FMargin(0.f, 0.f, 0.f, 14.f));
            UVerticalBox* Contents = WidgetTree->ConstructWidget<UVerticalBox>();
            CardBorder->SetContent(Contents);
            Contents->AddChildToVerticalBox(MakeLabel(Header, 13, SingleMissionColors::Accent))->SetPadding(FMargin(0.f, 0.f, 0.f, 12.f));
            return Contents;
        };
        UVerticalBox* Details = Card(TEXT("MISSION DETAILS"));
        MissionTitle = MakeLabel(TEXT("SELECT A MISSION"), 23, SingleMissionColors::Primary, true);
        MissionTitle->SetFont(MissionUIStyle::GetHeaderFont(23));
        Details->AddChildToVerticalBox(MissionTitle)->SetPadding(FMargin(0.f, 0.f, 0.f, 16.f));
        MissionRole = MakeLabel(TEXT(""), 15, SingleMissionColors::Muted);
        MissionLocation = MakeLabel(TEXT(""), 15, SingleMissionColors::Muted);
        MissionTime = MakeLabel(TEXT(""), 15, SingleMissionColors::Muted);
        Details->AddChildToVerticalBox(MissionRole)->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
        Details->AddChildToVerticalBox(MissionLocation)->SetPadding(FMargin(0.f, 0.f, 0.f, 10.f));
        Details->AddChildToVerticalBox(MissionTime);
        UVerticalBox* Location = Card(TEXT("LOCATION"));
        MissionSummary = MakeLabel(TEXT(""), 15, SingleMissionColors::Primary, true);
        Location->AddChildToVerticalBox(MissionSummary);
        UVerticalBox* Forces = Card(TEXT("FORCES"));
        MissionObjectives = MakeLabel(TEXT(""), 15, SingleMissionColors::Primary, true);
        Forces->AddChildToVerticalBox(MissionObjectives);
        UVerticalBox* Sitrep = Card(TEXT("SITUATION REPORT"));
        MissionSitrep = MakeLabel(TEXT(""), 15, SingleMissionColors::Primary, true);
        Sitrep->AddChildToVerticalBox(MissionSitrep);
    }
    else
    {
    RightContent->AddChildToVerticalBox(MakeLabel(TEXT("BRIEFING"), 18, SingleMissionColors::Accent));
    MissionTitle = MakeLabel(TEXT("SELECT A MISSION"), 26, SingleMissionColors::Primary, true);
    UBorder* MissionTitleBand = MakePanel(FLinearColor(0.105f, 0.113f, 0.125f, 1.0f));
    MissionTitleBand->SetPadding(FMargin(14.f, 10.f, 14.f, 10.f));
    MissionTitleBand->SetContent(MissionTitle);
    RightContent->AddChildToVerticalBox(MissionTitleBand)->SetPadding(FMargin(0.f, 14.f, 0.f, 14.f));
    MissionRole = MakeLabel(TEXT(""), 15, SingleMissionColors::Accent);
    MissionLocation = MakeLabel(TEXT(""), 15, SingleMissionColors::Muted);
    MissionTime = MakeLabel(TEXT(""), 15, SingleMissionColors::Muted);
    RightContent->AddChildToVerticalBox(MissionRole)->SetPadding(FMargin(0.f, 0.f, 0.f, 6.f));
    RightContent->AddChildToVerticalBox(MissionLocation)->SetPadding(FMargin(0.f, 0.f, 0.f, 6.f));
    RightContent->AddChildToVerticalBox(MissionTime)->SetPadding(FMargin(0.f, 0.f, 0.f, 18.f));
    RightContent->AddChildToVerticalBox(MakeLabel(TEXT("SITUATION"), 17, SingleMissionColors::Accent));
    MissionSummary = MakeLabel(TEXT(""), 17, SingleMissionColors::Primary, true);
    RightContent->AddChildToVerticalBox(MissionSummary)->SetPadding(FMargin(0.f, 8.f, 0.f, 20.f));
    RightContent->AddChildToVerticalBox(MakeLabel(TEXT("OBJECTIVES"), 17, SingleMissionColors::Accent));
    MissionObjectives = MakeLabel(TEXT(""), 15, SingleMissionColors::Primary, true);
    RightContent->AddChildToVerticalBox(MissionObjectives)->SetPadding(FMargin(0.f, 8.f));
    }

    if (IsCustomMissionView())
    {
    UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>();
    Full->AddChildToVerticalBox(Actions)->SetPadding(FMargin(5.f, 2.f, 5.f, 0.f));

    NewMissionButton = MakeActionButton(TEXT("NEW MISSION"), false);
    EditMissionButton = MakeActionButton(TEXT("EDIT MISSION"), false);
    DeleteMissionButton = MakeActionButton(TEXT("DELETE MISSION"), false);
    Actions->AddChildToHorizontalBox(NewMissionButton)->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
    Actions->AddChildToHorizontalBox(EditMissionButton)->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
    Actions->AddChildToHorizontalBox(DeleteMissionButton)->SetPadding(FMargin(0.f, 0.f, 8.f, 0.f));
    NewMissionButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnCreateMission);
    EditMissionButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnEditMission);
    DeleteMissionButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnDeleteMission);
    }
}

void USingleMissionDlg::Show()
{
    // Do not call UMissionSelectDlg::Show(): it switches among single/custom/multiplayer.
    UBaseScreen::Show();
    if (!MissionRoster) BuildSingleMissionScreen();
    RefreshMissionRoster();
}

Campaign* USingleMissionDlg::GetRosterCampaign()
{
    if (!bTrainingView)
    {
        Campaign* Active = Campaign::GetCampaign();
        return Active && !Active->IsTraining() ? Active : nullptr;
    }

    if (auto* Instance = Cast<USSWGameInstance>(GetGameInstance()))
        return Instance->GetAgentTrainingCampaign();
    return nullptr;
}

void USingleMissionDlg::OpenAgents()
{
    if (!bTrainingView || !GetOwningPlayer()) return;
    if (!AgentsDialog)
    {
        UClass* Class = UAgentsDlg::StaticClass();
        if (auto* Instance = GetGameInstance())
            if (auto* Assets = Instance->GetSubsystem<UStarshatterAssetRegistrySubsystem>())
                if (UClass* Registered = Assets->GetWidgetClass(TEXT("UI.AgentsPopupClass")).Get();
                    Registered && Registered->IsChildOf(Class))
                    Class = Registered;
        AgentsDialog = CreateWidget<UAgentsDlg>(GetOwningPlayer(), Class);
        if (!AgentsDialog) return;
        AgentsDialog->SetMenuManager(manager);
    }
    AgentsDialog->UseStandaloneFrame();
    if (!AgentsDialog->IsInViewport()) AgentsDialog->AddToViewport(210);
    AgentsDialog->SetKeyboardFocus();
}

void USingleMissionDlg::ToggleTrainingOverview()
{
    if (!TrainingOverview) return;
    if (TrainingOverview->GetVisibility() == ESlateVisibility::Visible)
    {
        TrainingOverview->SetVisibility(ESlateVisibility::Collapsed);
        return;
    }
    Campaign* Training = GetRosterCampaign();
    FString Description = Training ? UTF8_TO_TCHAR(Training->GetDescription()) : TEXT("");
    if (Description.TrimStartAndEnd().IsEmpty())
        Description = TEXT("Third Fleet flight training, from basic carrier operations to weapons practice and advanced ship handling.");
    TrainingOverview->SetText(FText::FromString(
        TEXT("OPERATION LIVE FIRE\n\n") + Description +
        TEXT("\n\nComplete Flight School to earn promotion to Ensign.")));
    TrainingOverview->SetVisibility(ESlateVisibility::Visible);
}

void USingleMissionDlg::RefreshDynamicRosterIfChanged()
{
    Campaign* Active = GetRosterCampaign();
    if (Active && Active->IsDynamic() && Active->GetMissionList().size() != LastCampaignRosterSize)
        RefreshMissionRoster();
}

void USingleMissionDlg::RefreshMissionRoster()
{
    if (!MissionRoster) return;
    const int32 PreviousMissionId = HasSelectedMission() ? MissionId : INDEX_NONE;
    MissionRoster->ClearChildren();
    MissionButtons.Reset();
    RowProxies.Reset();
    MissionIds.Reset();
    ScenarioRows.Reset();
    ModMissionRows.Reset();
    if (StandaloneBriefingMissionId >= 1000000000) StandaloneBriefingMissionId = INDEX_NONE;
    CustomMissionInfos.Reset();
    CustomCampaign = nullptr;
    ChosenIndex = INDEX_NONE;
    SelectedMissionIndex = INDEX_NONE;
    MissionId = 0;
    bEditable = false;

    if (IsCampaignMissionView())
    {
        Campaign* ActiveCampaign = GetRosterCampaign();
        if (ActiveCampaign)
        {
            LastCampaignRosterSize = ActiveCampaign->GetMissionList().size();
            ListIter<MissionInfo> MissionIter = ActiveCampaign->GetMissionList();
            while (++MissionIter)
            {
                MissionInfo* Info = MissionIter.value();
                if (!Info || Info->id <= 0 || ActiveCampaign->IsCutsceneMission(Info->id)
                    || Info->DisplayType == EMissionDisplayType::CutsceneOnly) continue;
                if (bTrainingView ? Info->DisplayType == EMissionDisplayType::Hidden
                                  : Info->DisplayType != EMissionDisplayType::PlayerMission ||
                                    (ActiveCampaign->IsDynamic() && Info->Source != EMissionSource::Dynamic))
                    continue;
                UButton* MissionButton = MakeActionButton(ANSI_TO_TCHAR(Info->name.data()), true, true);
                USingleMissionRowProxy* Proxy = NewObject<USingleMissionRowProxy>(this);
                Proxy->Owner = this;
                Proxy->Index = MissionButtons.Num();
                MissionButton->OnClicked.AddDynamic(Proxy, &USingleMissionRowProxy::Activate);
                RowProxies.Add(Proxy);
                MissionRoster->AddChildToVerticalBox(MissionButton)->SetPadding(FMargin(0.f, 0.f, 0.f, 7.f));
                MissionButtons.Add(MissionButton);
                MissionIds.Add(Info->id);
                ScenarioRows.Add(nullptr);
                CustomMissionInfos.Add(Info);
            }
        }
        else
        {
            UE_LOG(LogTemp, Warning, TEXT("[CampaignMissions] No active campaign"));
        }
    }
    else if (!IsCustomMissionView())
    {
    UStarshatterGameDataSubsystem* GameData = GetGameInstance()
        ? GetGameInstance()->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr;
    UDataTable* DataTable = GameData ? (IsStoryMissionView() ? GameData->GetStoryMissionsDataTable() : GameData->GetSingleMissionsDataTable()) : nullptr;
    if (!DataTable || DataTable->GetRowStruct() != FS_CampaignMission::StaticStruct())
    {
        MissionCountLabel->SetText(FText::FromString(IsStoryMissionView() ? TEXT("Story mission table unavailable") : TEXT("DT_SingleMissions unavailable or incorrect row structure")));
        RefreshMissionDetails();
        return;
    }

    const bool bStoryView = IsStoryMissionView();
    Campaign* ActiveStoryCampaign = bStoryView ? Campaign::GetCampaign() : nullptr;
    TArray<FName> RowNames = DataTable->GetRowNames();
    // Sort by authored mission ID, not by unpredictable DataTable iteration order.
    TArray<const FS_CampaignMission*> SortedRows;
    for (const FName& RowName : RowNames)
    {
        const FS_CampaignMission* Scenario = DataTable->FindRow<FS_CampaignMission>(RowName, TEXT("SingleMissionRoster"), false);
        if (!Scenario || Scenario->Id <= 0) continue;
        // Endgame belongs to the strike officers. Standalone play bypasses
        // the agent journal and cannot grant the next stage of either arc.
        if (!bStoryView && Scenario->Id >= 64 && Scenario->Id <= 69) continue;
        if (bStoryView && (!ActiveStoryCampaign || Scenario->StoryCampaignId != ActiveStoryCampaign->GetCampaignId()))
            continue;
        SortedRows.Add(Scenario);
    }
    SortedRows.Sort([bStoryView](const FS_CampaignMission& A, const FS_CampaignMission& B)
    {
        if (bStoryView) return StoryComesBefore(A, B);
        return A.Id < B.Id;
    });

    if (!bStoryView)
    {
        // Keep the original ten table missions. The native catalog also holds
        // agent jobs and faction stories, so opt in standalone sorties by ID.
        SortedRows.SetNum(FMath::Min(10, SortedRows.Num()));
        for (const auto& Mission : GameData->GetSingleMissionScenarios())
        {
            if (Mission.Id == 61 && Mission.DisplayType == EMissionDisplayType::PlayerMission &&
                !SortedRows.ContainsByPredicate([&](const auto* Existing){ return Existing->Id == Mission.Id; }))
                SortedRows.Add(&Mission);
        }
    }
    for (const FS_CampaignMission* Scenario : SortedRows)
    {
        if (!Scenario) continue;
        const int32 DisplayIndex = MissionIds.Num();
        const FString MissionLabel = Scenario->MissionName.IsEmpty()
            ? FString::Printf(TEXT("%02d  /  UNNAMED OPERATION"), Scenario->Id)
            : Scenario->MissionName;
        UButton* RowButton = MakeActionButton(MissionLabel, true, true);
        const FString StoryLock = IsStoryMissionView() ? StoryUnavailableReason(*Scenario, GetGameInstance()) : FString();
        if (!StoryLock.IsEmpty()) MissionUIStyle::SetToolTip(RowButton, FText::FromString(StoryLock));
        const int32 RequiredRank=MissionRankRules::Required(*Scenario);
        if (!MissionRankRules::Unlocked(RequiredRank)) MissionUIStyle::SetToolTip(RowButton, FText::FromString(MissionRankRules::Requirement(RequiredRank)));
        if (bStoryView || DisplayIndex >= 10)
        {
            auto* Proxy = NewObject<USingleMissionRowProxy>(this);
            Proxy->Owner = this;
            Proxy->Index = DisplayIndex;
            RowButton->OnClicked.AddDynamic(Proxy, &USingleMissionRowProxy::Activate);
            RowProxies.Add(Proxy);
        }
        else switch (DisplayIndex)
        {
        case 0: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission01Pressed); break;
        case 1: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission02Pressed); break;
        case 2: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission03Pressed); break;
        case 3: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission04Pressed); break;
        case 4: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission05Pressed); break;
        case 5: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission06Pressed); break;
        case 6: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission07Pressed); break;
        case 7: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission08Pressed); break;
        case 8: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission09Pressed); break;
        case 9: RowButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnMission10Pressed); break;
        default: break;
        }
        MissionRoster->AddChildToVerticalBox(RowButton)->SetPadding(FMargin(0.f, 0.f, 0.f, 7.f));
        MissionIds.Add(Scenario->Id);
        ScenarioRows.Add(Scenario);
        CustomMissionInfos.Add(nullptr);
        MissionButtons.Add(RowButton);
    }
    }
    // Custom missions reside in the writable legacy mission campaign, not the
    // cooked DT_SingleMissions asset. Never allow editing of DataTable entries.
    if (IsCustomMissionView())
    {
    if (auto* Data = GetGameInstance() ? GetGameInstance()->GetSubsystem<UStarshatterGameDataSubsystem>() : nullptr)
    {
        for (const auto& Pack : SSWMissionMods::Discover())
        {
            if (!Pack.bEnabled) continue;
            for (const FString& Filename : Pack.Missions)
            {
                TSharedPtr<FS_CampaignMission> Scenario = MakeShared<FS_CampaignMission>();
                if (!Data->ReadLooseMission(Filename, *Scenario)) continue;
                const FString Key = (Pack.Name / FPaths::GetCleanFilename(Filename)).ToLower();
                Scenario->Id = 1000000000 + int32(FCrc::StrCrc32(*Key) % 1000000000u);
                if (MissionIds.Contains(Scenario->Id)) continue;
                UButton* Button = MakeActionButton(
                    FString::Printf(TEXT("%s: %s"), *Pack.Name, *Scenario->MissionName), true, true);
                Button->OnClicked.AddDynamic(this, &USingleMissionDlg::OnCustomMissionChosen);
                MissionRoster->AddChildToVerticalBox(Button)->SetPadding(FMargin(0.f, 0.f, 0.f, 7.f));
                MissionButtons.Add(Button);
                MissionIds.Add(Scenario->Id);
                ScenarioRows.Add(Scenario.Get());
                CustomMissionInfos.Add(nullptr);
                ModMissionRows.Add(MoveTemp(Scenario));
            }
        }
    }
    ListIter<Campaign> CustomCampaignIter = Campaign::GetAllCampaigns();
    while (++CustomCampaignIter)
    {
        Campaign* CandidateCampaign = CustomCampaignIter.value();
        if (CandidateCampaign && CandidateCampaign->GetCampaignId() == Campaign::CUSTOM_MISSIONS)
        {
            CustomCampaign = CandidateCampaign;
            break;
        }
    }
    if (CustomCampaign)
    {
        ListIter<MissionInfo> CustomIter = CustomCampaign->GetMissionList();
        while (++CustomIter)
        {
            MissionInfo* CustomInfo = CustomIter.value();
            if (!CustomInfo || CustomInfo->id <= 0) continue;
            UButton* CustomButton = MakeActionButton(
                FString::Printf(TEXT("CUSTOM: %s"), ANSI_TO_TCHAR(CustomInfo->name.data())), true, true);
            CustomButton->OnClicked.AddDynamic(this, &USingleMissionDlg::OnCustomMissionChosen);
            MissionRoster->AddChildToVerticalBox(CustomButton)->SetPadding(FMargin(0.f, 0.f, 0.f, 7.f));
            MissionButtons.Add(CustomButton);
            MissionIds.Add(CustomInfo->id);
            ScenarioRows.Add(nullptr);
            CustomMissionInfos.Add(CustomInfo);
        }
    }
    }
    if (NewMissionButton) { NewMissionButton->SetVisibility(IsCustomMissionView() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed); NewMissionButton->SetIsEnabled(IsCustomMissionView() && CustomCampaign != nullptr && manager != nullptr); }
    if (EditMissionButton) EditMissionButton->SetVisibility(IsCustomMissionView() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    if (DeleteMissionButton) DeleteMissionButton->SetVisibility(IsCustomMissionView() ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
    MissionCountLabel->SetText(FText::Format(
        NSLOCTEXT("SingleMissionDlg", "MissionCount", "{0} {0}|plural(one=mission,other=missions)"),
        MissionIds.Num()));
    if (!MissionIds.IsEmpty())
    {
        const int32 PreviousIndex = MissionIds.IndexOfByKey(PreviousMissionId);
        SelectMissionAt(PreviousIndex == INDEX_NONE ? 0 : PreviousIndex);
    }
    else
    {
        if (EditMissionButton) EditMissionButton->SetIsEnabled(false);
        if (DeleteMissionButton) DeleteMissionButton->SetIsEnabled(false);
        RefreshMissionDetails();
    }
}

void USingleMissionDlg::SelectMissionAt(int32 Index)
{
    if (!MissionIds.IsValidIndex(Index)) return;
    ChosenIndex = Index;
    SelectedMissionIndex = Index;
    MissionId = MissionIds[Index];
    for (int32 i = 0; i < MissionButtons.Num(); ++i)
    {
        if (UButton* Button = MissionButtons[i])
        {
            FButtonStyle Style = Button->GetStyle();
            Campaign* Active = IsCampaignMissionView() ? GetRosterCampaign() : CustomCampaign;
            const FS_CampaignMission* Scenario = ScenarioRows.IsValidIndex(i) ? ScenarioRows[i] : nullptr;
            const int32 Scope = IsStoryMissionView() && Scenario ? Scenario->StoryCampaignId :
                Active ? Active->GetCampaignId() : Campaign::SINGLE_MISSIONS;
            const auto* GI = Cast<USSWGameInstance>(GetGameInstance());
            const auto* Players = GI ? GI->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
            const bool bCompleted = MissionCompletionStatus::IsCompleted(GI ? GI->CampaignSave : nullptr,
                Players ? &Players->GetPlayerInfo() : nullptr, Scope, MissionIds[i]);
            const bool bUnavailable = IsStoryMissionView() && Scenario ? !StoryUnavailableReason(*Scenario, GetGameInstance()).IsEmpty() : IsCampaignMissionView()
                ? (!Active || !Active->IsMissionRankUnlocked(MissionIds[i]))
                : (!IsCustomMissionView() && (!Scenario || !MissionRankRules::Unlocked(MissionRankRules::Required(*Scenario))));
            const FLinearColor Tint = bCompleted ? FLinearColor(0.25f, 1.f, 0.35f)
                : bUnavailable ? FLinearColor(1.f, 0.2f, 0.2f)
                : i == Index ? SingleMissionColors::Selected : SingleMissionColors::Row;
            Style.Normal.TintColor = FSlateColor(Tint);
            Style.Hovered.TintColor = FSlateColor(bCompleted ? FLinearColor(0.58f, 1.f, 0.65f)
                : bUnavailable ? Tint : SingleMissionColors::Selected);
            Style.Pressed.TintColor = FSlateColor(bCompleted || bUnavailable ? Tint : SingleMissionColors::Accent);
            Button->SetStyle(Style);
        }
    }
    bEditable = IsCustomMissionView() && CustomMissionInfos.IsValidIndex(Index) && CustomMissionInfos[Index] != nullptr;
    if (EditMissionButton) EditMissionButton->SetIsEnabled(bEditable && manager != nullptr);
    if (DeleteMissionButton) DeleteMissionButton->SetIsEnabled(bEditable && manager != nullptr);
    RefreshMissionDetails();
    // Each selected operation opens at the top of its intelligence report.
    if (MissionDetailsScroll) MissionDetailsScroll->ScrollToStart();
}

void USingleMissionDlg::RefreshMissionDetails()
{
    const FS_CampaignMission* Scenario = ScenarioRows.IsValidIndex(ChosenIndex)
        ? ScenarioRows[ChosenIndex] : nullptr;
    MissionInfo* CustomInfo = CustomMissionInfos.IsValidIndex(ChosenIndex) ? CustomMissionInfos[ChosenIndex] : nullptr;
    if (CustomInfo)
    {
        char StartTime[64] = { 0 };
        FormatDayTime(StartTime, CustomInfo->start);
        FString TypeName = TEXT("Mission");
        switch (CustomInfo->type)
        {
        case (int)EMissionType::PATROL: TypeName = TEXT("Patrol"); break;
        case (int)EMissionType::STRIKE: TypeName = TEXT("Strike"); break;
        case (int)EMissionType::ESCORT: TypeName = TEXT("Escort"); break;
        case (int)EMissionType::DEFEND: TypeName = TEXT("Defend"); break;
        case (int)EMissionType::TRAINING: TypeName = TEXT("Training"); break;
        default: TypeName = FString::Printf(TEXT("Type %d"), CustomInfo->type); break;
        }
        if (CustomInfo->mission)
            TypeName = UTF8_TO_TCHAR(CustomInfo->mission->GetTypeName());
        const auto* GI=Cast<USSWGameInstance>(GetGameInstance());
        const auto* Players=GI?GI->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
        Campaign* CompletionScope=IsCampaignMissionView()?GetRosterCampaign():CustomCampaign;
        const int32 CampaignId=CompletionScope?CompletionScope->GetCampaignId():Campaign::SINGLE_MISSIONS;
        const bool Completed=MissionCompletionStatus::IsCompleted(GI?GI->CampaignSave:nullptr,
            Players?&Players->GetPlayerInfo():nullptr,CampaignId,MissionId);
        const FString Status = Completed ? TEXT("Completed")
            : CustomInfo->mission && CustomInfo->mission->IsActive() ? TEXT("Active") : TEXT("Available");
        if (MissionTitle) MissionTitle->SetText(FText::FromString(ANSI_TO_TCHAR(CustomInfo->name.data())));
        if (MissionRole) MissionRole->SetText(FText::FromString(FString::Printf(TEXT("TYPE:  %s"), *TypeName)));
        if (MissionLocation) MissionLocation->SetText(FText::FromString(FString::Printf(TEXT("STATUS:  %s"), *Status)));
        if (MissionTime) MissionTime->SetText(FText::FromString(FString::Printf(TEXT("START TIME:  %s"), ANSI_TO_TCHAR(StartTime))));
        if (MissionSummary) MissionSummary->SetText(FText::FromString(
            FString::Printf(TEXT("SYSTEM:  %s\nREGION:  %s"),
                ANSI_TO_TCHAR(CustomInfo->system.data()), ANSI_TO_TCHAR(CustomInfo->region.data()))));
        if (MissionObjectives) MissionObjectives->SetText(FText::FromString(
            CustomInfo->player_info.length()
            ? ANSI_TO_TCHAR(CustomInfo->player_info.data())
            : TEXT("")));
        if (MissionSitrep) MissionSitrep->SetText(FText::FromString(ANSI_TO_TCHAR(CustomInfo->description.data())));
        Campaign* Active=CompletionScope;
        const bool bRankUnlocked=!IsCampaignMissionView() || (Active && Active->IsMissionRankUnlocked(MissionId));
        if (!bRankUnlocked && Active && MissionObjectives) MissionObjectives->SetText(FText::FromString(Active->MissionRankRequirement(MissionId)));
        return;
    }
    if (MissionTitle) MissionTitle->SetText(FText::FromString(Scenario
        ? Scenario->MissionName : TEXT("NO MISSION SELECTED")));
    if (MissionRole) MissionRole->SetText(FText::FromString(Scenario
        ? FString::Printf(TEXT("TYPE: %s"),
            *FString(Mission::GetRoleName(static_cast<int32>(Scenario->MissionType)))) : TEXT("")));
    if (MissionLocation) MissionLocation->SetText(FText::FromString(Scenario
        ? FString::Printf(TEXT("%s / %s"),
            *Scenario->MissionSystem, *Scenario->MissionRegion) : TEXT("")));
    if (MissionTime) MissionTime->SetText(FText::FromString(Scenario
        ? FString::Printf(TEXT("%s  /  %d elements"),
            *Scenario->StartTime, Scenario->Element.Num()) : TEXT("")));
    const FString Situation = Scenario
        ? (!Scenario->Sitrep.IsEmpty() ? Scenario->Sitrep : Scenario->Desc) : FString();
    if (MissionSummary) MissionSummary->SetText(FText::FromString(Scenario
        ? MissionText::Resolve(Situation.Replace(TEXT("\\n"), TEXT("\n"))) : TEXT("")));
    FString Objectives = Scenario && !Scenario->Objective.IsEmpty()
        ? MissionText::Resolve(Scenario->Objective.Replace(TEXT("\\n"), TEXT("\n")))
        : TEXT("Full objectives and loadout are available in Mission Briefing.");
    const int32 RequiredRank=Scenario?MissionRankRules::Required(*Scenario):6;
    const bool bRankUnlocked=Scenario && MissionRankRules::Unlocked(RequiredRank);
    if (!bRankUnlocked && Scenario)
        Objectives += TEXT("\n\n") + MissionRankRules::Requirement(RequiredRank);
    if (MissionObjectives) MissionObjectives->SetText(FText::FromString(Objectives));
}

void USingleMissionDlg::LaunchSelected()
{
    UE_LOG(LogTemp, Warning,
        TEXT("[SingleMissions][BRIEFING] clicked manager=%s index=%d id=%d count=%d"),
        manager ? TEXT("YES") : TEXT("NO"), ChosenIndex, MissionId, MissionIds.Num());
    if (!manager || !MissionIds.IsValidIndex(ChosenIndex) || MissionId <= 0)
    {
        UE_LOG(LogTemp, Error, TEXT("[SingleMissions][BRIEFING] invalid selection or manager"));
        return;
    }

    if (IsCampaignMissionView())
    {
        Campaign* ActiveCampaign = GetRosterCampaign();
        if (!ActiveCampaign || !ActiveCampaign->GetMissionInfo(MissionId) || !ActiveCampaign->IsMissionRankUnlocked(MissionId))
        {
            UE_LOG(LogTemp, Error, TEXT("[CampaignMissions] Invalid active campaign mission ID=%d"), MissionId);
            return;
        }
        if (!bTrainingView) ActiveCampaign->SetMissionId(MissionId);
        Mission* Model = ActiveCampaign->GetMission(MissionId);
        if (!Model)
        {
            UE_LOG(LogTemp, Error, TEXT("[CampaignMissions] Failed to load mission ID=%d"), MissionId);
            return;
        }
        if (UGameInstance* GI = GetGameInstance())
            if (USSWRuntimeSubsystem* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>())
                Runtime->SetGameMode(EGameMode::PREP);
        if (bTrainingView) manager->ShowStandaloneMissionDlg(Model, ActiveCampaign);
        else manager->ShowMissionDlg();
        return;
    }

    const bool bCustom = CustomMissionInfos.IsValidIndex(ChosenIndex)
        && CustomMissionInfos[ChosenIndex] != nullptr;

    // Standalone DataTable missions do not require a legacy SINGLE_MISSIONS
    // repository. Requiring one here prevented the briefing from opening.
    Campaign* Repository = bCustom ? CustomCampaign : nullptr;
    if (bCustom && !Repository)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SingleMissions] Custom mission %d has no repository"), MissionId);
        return;
    }
    if (!bCustom)
    {
        // The active campaign remains the repository context. Never call
        // SelectCampaign() or Load() while transitioning to a briefing.
        Repository = Campaign::GetCampaign();
        if (!Repository)
        {
            ListIter<Campaign> CampaignIter = Campaign::GetAllCampaigns();
            while (++CampaignIter)
            {
                Campaign* Candidate = CampaignIter.value();
                if (Candidate && Candidate->GetCampaignId() == Campaign::SINGLE_MISSIONS)
                {
                    Repository = Candidate;
                    break;
                }
            }
        }
    }
    if (!Repository)
    {
        UE_LOG(LogTemp, Error,
            TEXT("[SingleMissions] No campaign context available to open briefing ID=%d"), MissionId);
        return;
    }

    // Resolve the standalone model without using SelectCampaign(), SetMissionId(),
    // or the inherited campaign OnAcceptClicked(). Active story campaign is unchanged.
    // Do not invoke Repository->Load() here.  The selected DT_SingleMissions
    // row is already authoritative and Load() can reset the legacy singleton
    // while its pointer is still in use (the previous crash at this line).n
    // DT_SingleMissions and legacy SINGLE_MISSIONS are separate registries.
    // A cooked DataTable mission can be selected without a legacy MissionInfo.
    // In that case construct directly from the selected, authoritative row.
    Mission* Model = nullptr;
    const FS_CampaignMission* SelectedRow = ScenarioRows.IsValidIndex(ChosenIndex)
        ? ScenarioRows[ChosenIndex] : nullptr;
    if (!bCustom && (!SelectedRow || (!IsCustomMissionView() &&
        !MissionRankRules::Unlocked(MissionRankRules::Required(*SelectedRow))))) return;
    if (IsStoryMissionView() && SelectedRow && !StoryUnavailableReason(*SelectedRow, GetGameInstance()).IsEmpty()) return;
    if (SelectedRow && !bCustom)
    {
        const int32 StoryCampaignId = IsStoryMissionView() ? SelectedRow->StoryCampaignId : INDEX_NONE;
        if (!StandaloneBriefingMission || StandaloneBriefingMissionId != MissionId ||
            StandaloneBriefingStoryCampaignId != StoryCampaignId)
        {
            // Retain previously opened models for the lifetime of this widget, since
            // the mission briefing may still reference them while navigating.
            Mission* NewModel = new Mission(MissionId);
            if (!NewModel->LoadFromCampaignMissionData(*SelectedRow))
            {
                UE_LOG(LogTemp, Error, TEXT("[SingleMissions] DataTable mission %d failed validation: %s"),
                    MissionId, ANSI_TO_TCHAR(NewModel->ErrorMessage().data()));
                delete NewModel;
                return;
            }
            if (IsStoryMissionView()) NewModel->SetStoryMission(SelectedRow->StoryPoints);
            StandaloneBriefingModels.Add(NewModel);
            StandaloneBriefingMission = NewModel;
            StandaloneBriefingMissionId = MissionId;
            StandaloneBriefingStoryCampaignId = StoryCampaignId;
        }
        Model = StandaloneBriefingMission;
    }
    else
    {
        MissionInfo* Info = Repository->GetMissionInfo(MissionId);
        if (!Info)
        {
            UE_LOG(LogTemp, Error, TEXT("[SingleMissions] No MissionInfo for standalone mission %d"), MissionId);
            return;
        }
        Model = Repository->GetMission(MissionId);
    }
    if (!Model)
    {
        UE_LOG(LogTemp, Error, TEXT("[SingleMissions] Could not instantiate standalone mission %d"), MissionId);
        return;
    }

    if (UGameInstance* GI = GetGameInstance())
    {
        if (USSWRuntimeSubsystem* Runtime = GI->GetSubsystem<USSWRuntimeSubsystem>())
            Runtime->SetGameMode(EGameMode::PREP);
    }

    UE_LOG(LogTemp, Log, TEXT("[SingleMissions] Launching standalone ID=%d custom=%d"), MissionId, bCustom ? 1 : 0);
    UE_LOG(LogTemp, Warning,
        TEXT("[SingleMissions][BRIEFING] routing to ShowStandaloneMissionDlg mission=%p repository=%p"),
        Model, Repository);
    manager->ShowStandaloneMissionDlg(Model, Repository);
}
void USingleMissionDlg::HandleAccept() { LaunchSelected(); }
void USingleMissionDlg::HandleCancel() { OnBackPressed(); }
void USingleMissionDlg::OnBackPressed()
{
    // The inherited OnCancelClicked only hides this widget and broadcasts a
    // delegate. The main menu route must be invoked explicitly here.
    if (manager)
    {
        manager->ShowMenuDlg();
    }
    else
    {
        // Fallback for an uninitialized menu manager.
        OnCancelClicked();
    }
}
void USingleMissionDlg::OnCampaignTabPressed()
{
    if (manager) manager->ReturnFromMissionBriefing();
}
void USingleMissionDlg::OnSingleTabPressed()
{
    if (manager) manager->ShowSingleMissionDlg();
}
void USingleMissionDlg::OnCustomTabPressed()
{
    if (manager) manager->ShowCustomMissionDlg();
}
void USingleMissionDlg::OnMission01Pressed() { SelectMissionAt(0); }
void USingleMissionDlg::OnMission02Pressed() { SelectMissionAt(1); }
void USingleMissionDlg::OnMission03Pressed() { SelectMissionAt(2); }
void USingleMissionDlg::OnMission04Pressed() { SelectMissionAt(3); }
void USingleMissionDlg::OnMission05Pressed() { SelectMissionAt(4); }
void USingleMissionDlg::OnMission06Pressed() { SelectMissionAt(5); }
void USingleMissionDlg::OnMission07Pressed() { SelectMissionAt(6); }
void USingleMissionDlg::OnMission08Pressed() { SelectMissionAt(7); }
void USingleMissionDlg::OnMission09Pressed() { SelectMissionAt(8); }
void USingleMissionDlg::OnMission10Pressed() { SelectMissionAt(9); }

void USingleMissionRowProxy::Activate()
{
    if (Owner) Owner->SelectMissionAt(Index);
}

void USingleMissionDlg::OnCustomMissionChosen()
{
    // Unlike built-in missions, the number of custom entries is unrestricted.
    for (int32 Index = 0; Index < MissionButtons.Num(); ++Index)
    {
        UButton* EntryButton = MissionButtons[Index];
        if (EntryButton && IsCustomMissionView()
            && (EntryButton->IsHovered() || EntryButton->HasKeyboardFocus()))
        {
            SelectMissionAt(Index);
            return;
        }
    }
}

void USingleMissionDlg::OnCreateMission()
{
    if (!manager || !CustomCampaign || CustomCampaign->GetCampaignId() != Campaign::CUSTOM_MISSIONS)
    {
        UE_LOG(LogTemp, Error, TEXT("[CustomMissions] New Mission: custom campaign unavailable"));
        return;
    }

    // Custom scenario IDs begin at 1000 and are never allocated from the
    // built-in single-player or multiplayer mission ID ranges.
    int32 NextId = 1000;
    ListIter<MissionInfo> Existing = CustomCampaign->GetMissionList();
    while (++Existing)
    {
        const MissionInfo* ExistingInfo = Existing.value();
        if (ExistingInfo && ExistingInfo->id >= NextId)
        {
            NextId = ExistingInfo->id + 1;
        }
    }

    const FString CustomDir = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GameData/Custom"));
    if (!IFileManager::Get().MakeDirectory(*CustomDir, true))
    {
        UE_LOG(LogTemp, Error, TEXT("[CustomMissions] Failed to create %s"), *CustomDir);
        return;
    }

    // A mission already saved on disk may not have been ingested into the
    // legacy campaign list. Do not overwrite it when assigning a new ID.
    FString ScriptFilename;
    FString FullFilename;
    do
    {
        ScriptFilename = FString::Printf(TEXT("custom%04d.json"), NextId);
        FullFilename = FPaths::Combine(CustomDir, ScriptFilename);
        if (!IFileManager::Get().FileExists(*FullFilename))
        {
            break;
        }
        ++NextId;
    } while (NextId < MAX_int32);

    if (NextId == MAX_int32 && IFileManager::Get().FileExists(*FullFilename))
    {
        UE_LOG(LogTemp, Error, TEXT("[CustomMissions] No available mission ID"));
        return;
    }

    // Mission::Save() writes directly to the Mission's path and filename.
    // Use the same folder that the Custom DataTable importer will scan.
    FString MissionDirectory = CustomDir;
    MissionDirectory += TEXT("/");
    FTCHARToUTF8 FilenameUtf8(*ScriptFilename);
    FTCHARToUTF8 DirectoryUtf8(*MissionDirectory);

    MissionInfo* NewInfo = new MissionInfo;
    if (!NewInfo)
    {
        return;
    }
    NewInfo->id = NextId;
    // Legacy MsnSelectDlg::OnNew creates a new MissionInfo and Mission rather
    // than copying a preset mission. Match that blank starting framework.
    // Mission() defaults to 01:00 on day 2 (33 hours), IFF/team 1 and type 0.
    NewInfo->name = "New Custom Mission";
    NewInfo->description = "";
    NewInfo->situation = "Mission Unknown";
    NewInfo->objective = "Mission Unspecified";
    NewInfo->system = "";
    NewInfo->region = "";
    NewInfo->type = 0;
    NewInfo->start = 33 * 3600;
    NewInfo->script = FilenameUtf8.Get();
    NewInfo->script.setSensitive(false);
    NewInfo->mission = new Mission(NextId, FilenameUtf8.Get(), DirectoryUtf8.Get());
    if (!NewInfo->mission)
    {
        delete NewInfo;
        return;
    }
    NewInfo->mission->SetName(NewInfo->name.data());
    NewInfo->mission->SetDescription(NewInfo->description.data());
    NewInfo->mission->SetObjective(NewInfo->objective.data());
    NewInfo->mission->SetMissionType(NewInfo->type);
    NewInfo->mission->SetStart(NewInfo->start);
    NewInfo->mission->SetTeam(1);
    // Do not assign a system, region, elements or events until the editor
    // supplies them. That is also how the original New Mission starts.
    CustomCampaign->GetMissionList().append(NewInfo);
    CampaignPtr = CustomCampaign;
    UE_LOG(LogTemp, Display, TEXT("[CustomMissions] Creating mission id=%d file=%s"), NextId, *FullFilename);
    manager->EditMission(NewInfo->mission, NewInfo);
}

void USingleMissionDlg::OnEditMission()
{
    if (!manager || !CustomCampaign || !CustomMissionInfos.IsValidIndex(ChosenIndex)) return;
    MissionInfo* Info = CustomMissionInfos[ChosenIndex];
    if (!Info) return; // Built-in missions are read-only.
    // CustomCampaign was resolved from Campaign::GetAllCampaigns() during roster refresh.
    // Do not perform a redundant name-based lookup: it can dereference invalid
    // legacy ANSI name storage inside Campaign::SelectCampaign().
    CampaignPtr = CustomCampaign;
    Mission* Model = CustomCampaign->GetMission(Info->id);
    if (!Model) return;
    manager->EditMission(Model, Info);
}

void USingleMissionDlg::OnDeleteMission()
{
    if (!manager || !CustomCampaign || !CustomMissionInfos.IsValidIndex(ChosenIndex)) return;
    MissionInfo* Info = CustomMissionInfos[ChosenIndex];
    if (!Info) return;
    UConfirmDlg* Dialog = manager->GetConfirmDlg();
    if (!Dialog) return;
    PendingCustomDeleteId = Info->id;
    Dialog->OnConfirmed.RemoveDynamic(this, &USingleMissionDlg::OnCustomDeleteConfirmed);
    Dialog->OnCanceled.RemoveDynamic(this, &USingleMissionDlg::OnCustomDeleteCanceled);
    Dialog->OnConfirmed.AddDynamic(this, &USingleMissionDlg::OnCustomDeleteConfirmed);
    Dialog->OnCanceled.AddDynamic(this, &USingleMissionDlg::OnCustomDeleteCanceled);
    Dialog->SetTitle(TEXT("Delete mission"));
    Dialog->SetMessage(FString::Printf(TEXT("Delete '%s'?"), ANSI_TO_TCHAR(Info->name.data())));
    manager->ShowConfirmDlg();
}

void USingleMissionDlg::OnCustomDeleteConfirmed()
{
    const int32 IdToDelete = PendingCustomDeleteId;
    OnCustomDeleteCanceled();
    if (!CustomCampaign || IdToDelete <= 0 || !CustomCampaign->GetMissionInfo(IdToDelete)) return;
    CustomCampaign->DeleteMission(IdToDelete);
    RefreshMissionRoster();
    if (manager) manager->ShowCustomMissionDlg(); // Keep custom operations on the Custom tab.
}

void USingleMissionDlg::OnCustomDeleteCanceled()
{
    PendingCustomDeleteId = INDEX_NONE;
    if (manager)
    {
        if (UConfirmDlg* Dialog = manager->GetConfirmDlg())
        {
            Dialog->OnConfirmed.RemoveDynamic(this, &USingleMissionDlg::OnCustomDeleteConfirmed);
            Dialog->OnCanceled.RemoveDynamic(this, &USingleMissionDlg::OnCustomDeleteCanceled);
        }
    }
}
