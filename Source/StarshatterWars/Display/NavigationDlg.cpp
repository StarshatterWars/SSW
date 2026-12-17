#include "NavigationDlg.h"
#include "MissionNavDlg.h"
#include "NavigationPopup.h"
#include "Engine/World.h"
#include "Sim.h"
#include "Ship.h"
#include "Mission.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "MissionUIStyle.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Blueprint/WidgetTree.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "PilotChart.h"
#include "SSWRuntimeSubsystem.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SNullWidget.h"

TSharedRef<SWidget> UNavigationDlg::CreatePanelContent()
{
    // Earlier WBP defaults serialized bFrameOnly=true. Live navigation now
    // always supplies content, including those existing Blueprint instances.
    bFrameOnly = false;
    if(!NavigationMapClass) {
        NavigationMapClass=LoadClass<UMissionNavDlg>(nullptr,
            TEXT("/Game/Screens/Mission/MissionNavPanel.MissionNavPanel_C"));
    }
    UClass* MapClass=NavigationMapClass?NavigationMapClass.Get():UMissionNavDlg::StaticClass();
    NavigationMap=CreateWidget<UMissionNavDlg>(GetOwningPlayer(),MapClass);
    if(!NavigationMap) {
        UE_LOG(LogTemp,Error,TEXT("NavigationDlg: failed to create %s"),*GetNameSafe(MapClass));
        return SNew(STextBlock).Text(FText::FromString(TEXT("Navigation map could not be created.")));
    }
    NavigationMap->SetInMissionNavigation(true);
    NavigationMap->SetMapPresentationActive(bMapPresentationActive);
    NavigationMap->SetVisibility(ESlateVisibility::Visible);
    if (TerminalRegionView.IsSet())
    {
        NavigationMap->PrepareTerminalView(TerminalRegionView.GetValue());
        auto Map = NavigationMap->TakeWidget();
        NavigationMap->SelectTerminalView(TerminalRegionView.GetValue());
        return SNew(SBox).Visibility(EVisibility::HitTestInvisible)[Map];
    }
    UButton* WaypointStyle = WidgetTree->ConstructWidget<UButton>();
    MissionUIStyle::ApplyActionButtonStyle(WaypointStyle, TEXT("Blue"));
    FooterButtonStyle = WaypointStyle->GetStyle();
    const auto Results=SNew(SScrollBox);
    const TWeakObjectPtr<UNavigationDlg> Chart(this);
    const TSharedRef<SWidget> MapBody = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8, 6)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)
            [
                SNew(SSearchBox).HintText(INVTEXT("Search, * for bookmarks or ! for avoided systems"))
                .OnTextChanged_Lambda([Chart,Results](const FText& Input)
                {
                    Results->ClearChildren();
                    const FString Query=Input.ToString().TrimStartAndEnd();
                    Results->SetVisibility(Query.IsEmpty()?EVisibility::Collapsed:EVisibility::Visible);
                    if (!Chart.IsValid() || !Chart->NavigationMap || Query.IsEmpty()) return;
                    const FPilotChart Pilot(Chart->GetGameInstance());
                    int32 Count=0;
                    for (const auto& Destination : Chart->NavigationMap->GetChartDestinations())
                    {
                        if (Query == TEXT("*") ? !Pilot.Marks.Contains(FPilotChart::Key(Destination)) :
                            Query == TEXT("!") ? Destination.Kind != ENavigationDestinationKind::System || !Pilot.Blocks(Destination.System)
                            : !Destination.Matches(Query)) continue;
                        Results->AddSlot()
                        [
                            SNew(SButton).HAlign(HAlign_Left)
                            .OnClicked_Lambda([Chart,Destination,WeakResults=TWeakPtr<SScrollBox>(Results)]()
                            {
                                if (Chart.IsValid()) Chart->BrowseChart(Destination,false);
                                if (auto List=WeakResults.Pin()) List->SetVisibility(EVisibility::Collapsed);
                                return FReply::Handled();
                            })
                            [SNew(STextBlock).Text(FText::FromString(Destination.Label()))]
                        ];
                        if (++Count==20 && Query!=TEXT("*") && Query!=TEXT("!")) break;
                    }
                    if (Count==0)
                        Results->AddSlot()[SNew(STextBlock).Text(INVTEXT("No charted locations match."))];
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(4,0)
            [SNew(SButton).Text(INVTEXT("Toggle bookmark")).OnClicked_Lambda([Chart]()
            {
                if (Chart.IsValid() && Chart->NavigationMap)
                    Chart->ChartStatus = FPilotChart(Chart->GetGameInstance()).Toggle(Chart->NavigationMap->GetChartSelection(), false);
                return FReply::Handled();
            })]
            + SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).Text(INVTEXT("Avoid / allow system")).OnClicked_Lambda([Chart]()
            {
                if (Chart.IsValid() && Chart->NavigationMap)
                {
                    auto* Instance = Chart->GetGameInstance();
                    FPilotChart Pilot(Instance);
                    const auto Selection = Chart->NavigationMap->GetChartSelection();
                    Chart->ChartStatus = Pilot.Toggle(Selection, true);
                    if (Instance && Pilot.Blocks(Selection.System))
                        if (auto* Runtime = Instance->GetSubsystem<USSWRuntimeSubsystem>())
                            if (Runtime->GetSelectedJumpRoute().Find(Selection.System) > 0) Runtime->SetSelectedJumpRoute({});
                }
                return FReply::Handled();
            })]
            + SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)
            [
                SNew(SButton).Text(INVTEXT("Set Route")).ButtonStyle(&FooterButtonStyle)
                .OnClicked_Lambda([Chart]()
                {
                    if (Chart.IsValid() && Chart->NavigationMap)
                        Chart->ChartStatus=Chart->NavigationMap->PlanRoute(Chart->NavigationMap->GetChartSelection());
                    return FReply::Handled();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8,0)
        [SNew(SBox).MaxDesiredHeight(130)[Results]]
        + SVerticalBox::Slot().AutoHeight().Padding(8,2)
        [SNew(STextBlock).Text_Lambda([Chart](){return Chart.IsValid()?Chart->ChartStatus:FText::GetEmpty();})]
        + SVerticalBox::Slot().AutoHeight().Padding(8.f, 4.f)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
            [
                SNew(STextBlock).AutoWrapText(true).Text_Lambda([Chart]() { return Chart.IsValid() && Chart->NavigationMap && Chart->NavigationMap->CanEditFlightPlan() ?
                    INVTEXT("Drag to move  |  Ctrl+ship to follow  |  Ctrl+point to delete  |  Shift+click to add") :
                    INVTEXT("Route locked. Requires a qualified flight lead."); })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).ButtonStyle(&FooterButtonStyle)
                .IsEnabled_Lambda([Chart]() { return Chart.IsValid() && Chart->NavigationMap && Chart->NavigationMap->CanEditFlightPlan(); })
                .Text_Lambda([Chart]() { return Chart.IsValid() && Chart->NavigationMap && Chart->NavigationMap->IsPlacing() ? INVTEXT("Cancel placement") : INVTEXT("Place waypoint"); })
                .OnClicked_Lambda([Chart]() { if (Chart.IsValid() && Chart->NavigationMap) Chart->NavigationMap->TogglePlacement(); return FReply::Handled(); })
            ]
            + SHorizontalBox::Slot().AutoWidth()
            [
                SNew(SButton).ButtonStyle(&FooterButtonStyle).ContentPadding(FMargin(16, 5))
                .IsEnabled_Lambda([Chart]() { return Chart.IsValid() && Chart->NavigationMap && Chart->NavigationMap->CanEditFlightPlan(); })
                .OnClicked_Lambda([Map = TWeakObjectPtr<UMissionNavDlg>(NavigationMap)]()
                {
                    if (Map.IsValid()) Map->DeleteSelectedLiveNavPoint();
                    return FReply::Handled();
                })
                [SNew(STextBlock).Text(INVTEXT("DELETE WAYPOINT"))
                    .Font(MissionUIStyle::GetInfoLabelFont(13)).ColorAndOpacity(FLinearColor::White)]
            ]
        ]
        + SVerticalBox::Slot().FillHeight(1.f)[NavigationMap->TakeWidget()];
    NavigationMap->RefreshFromMission();
    Results->SetVisibility(EVisibility::Collapsed);
    const TWeakObjectPtr<UNavigationDlg> Owner(this);
    return SNew(SNavigationPopup).Embedded(true).MapWidget(MapBody)
        .FooterHost(FooterContent)
        .ResolveShip([Owner]()->Ship*{return Owner.IsValid()?Owner->ResolvePanelShip():nullptr;})
        .CanOperate([Owner](){return Owner.IsValid() && Owner->GetWorld() && !Owner->GetWorld()->IsPaused();})
        .OnClose(FSimpleDelegate::CreateWeakLambda(this,[this](){RequestPanelClose();}));
}

FText UNavigationDlg::BrowseChart(const FNavigationDestination& Destination,bool bSetRoute)
{
    if (!NavigationMap || TerminalRegionView.IsSet())
        return INVTEXT("Navigation is unavailable.");
    NavigationMap->BrowseDestination(Destination);
    ChartStatus=bSetRoute?NavigationMap->PlanRoute(Destination):FText::FromString(Destination.Label());
    return ChartStatus;
}

TSharedRef<SWidget> UNavigationDlg::MakeWallDisplay()
{
    const TSharedRef<SWidget> WallRoot = CreatePanelContent();
    if (NavigationMap)
        if (TSharedPtr<SWidget> Surface = NavigationMap->TakeTerminalMapSurface())
            return Surface.ToSharedRef();
    return WallRoot;
}

void UNavigationDlg::SetMapPresentationActive(bool bActive)
{
    bMapPresentationActive = bActive;
    if (NavigationMap)
        NavigationMap->SetMapPresentationActive(bActive);
}

void UNavigationDlg::RefreshTerminalMap()
{
    if (bMapPresentationActive && IsValid(NavigationMap))
        NavigationMap->RefreshFromMission();
}

FText UNavigationDlg::GetPanelCaption() const
{
    return FText::FromString(TEXT("NAVIGATION"));
}

void UNavigationDlg::NativeConstruct()
{
    Super::NativeConstruct();
    UCanvasPanel* TitleCanvas = PanelTitle ? Cast<UCanvasPanel>(PanelTitle->GetParent()) : nullptr;
    UCanvasPanelSlot* TitleSlot = PanelTitle ? Cast<UCanvasPanelSlot>(PanelTitle->Slot) : nullptr;
    if (!WidgetTree || !TitleCanvas || !TitleSlot) return;

    auto AddLocationTitle = [this, TitleCanvas, TitleSlot](TObjectPtr<UTextBlock>& Label, bool bRight)
    {
        if (!Label) Label = WidgetTree->ConstructWidget<UTextBlock>();
        Label->SetFont(PanelTitle->GetFont());
        Label->SetColorAndOpacity(PanelTitle->GetColorAndOpacity());
        Label->SetJustification(bRight ? ETextJustify::Right : ETextJustify::Left);
        Label->SetAutoWrapText(false);
        Label->SetClipping(EWidgetClipping::ClipToBounds);
        Label->SetVisibility(ESlateVisibility::HitTestInvisible);
        UCanvasPanelSlot* LocationSlot = Cast<UCanvasPanelSlot>(Label->Slot);
        if (!LocationSlot) LocationSlot = TitleCanvas->AddChildToCanvas(Label.Get());
        FAnchorData Layout = TitleSlot->GetLayout();
        // Share the Blueprint title's vertical position, but anchor to the bar edges.
        Layout.Anchors.Minimum.X = bRight ? 0.68f : 0.0f;
        Layout.Anchors.Maximum.X = bRight ? 1.0f : 0.32f;
        Layout.Alignment.X = 0.0f;
        Layout.Offsets.Left = 8.0f;
        Layout.Offsets.Right = 8.0f;
        if (Layout.Anchors.Minimum.Y == Layout.Anchors.Maximum.Y && Layout.Offsets.Bottom <= 0.0f)
            Layout.Offsets.Bottom = PanelTitle->GetFont().Size + 12.0f;
        LocationSlot->SetLayout(Layout);
        LocationSlot->SetAutoSize(false);
        LocationSlot->SetZOrder(TitleSlot->GetZOrder() + 1);
    };
    AddLocationTitle(SystemTitleText, false);
    AddLocationTitle(SectorTitleText, true);
    PanelTitle->SetVisibility(ESlateVisibility::Collapsed);
    UpdateLocationTitles();
}

void UNavigationDlg::UpdateLocationTitles()
{
    // Resolve through the live simulation each time; never retain simulation pointers.
    auto* LiveSim = Sim::GetSim();
    auto* LiveMission = LiveSim ? LiveSim->GetMission() : nullptr;
    Ship* Player = ResolvePanelShip();
    SimRegion* Region = Player ? Player->GetRegion() : nullptr;
    const char* SystemName = Region && Region->GetSystem() ? Region->GetSystem()->GetName()
        : (LiveMission ? LiveMission->GetSystem() : nullptr);
    const char* SectorName = Region ? Region->GetName()
        : (LiveMission ? LiveMission->GetRegion() : nullptr);
    const FString SystemText = SystemName && *SystemName ? UTF8_TO_TCHAR(SystemName) : TEXT("Unknown");
    const FString SectorText = SectorName && *SectorName ? UTF8_TO_TCHAR(SectorName) : TEXT("Unknown");
    const FText SystemCaption = FText::FromString(SystemText + TEXT(" System"));
    const FText SectorCaption = FText::FromString(SectorText + TEXT(" Sector"));
    if (SystemTitleText && !SystemTitleText->GetText().EqualTo(SystemCaption)) SystemTitleText->SetText(SystemCaption);
    if (SectorTitleText && !SectorTitleText->GetText().EqualTo(SectorCaption)) SectorTitleText->SetText(SectorCaption);
}

void UNavigationDlg::NativeDestruct()
{
    // Release the Slate content before releasing its UMG map owner.
    Super::NativeDestruct();
    if(NavigationMap)NavigationMap->RemoveFromParent();
    NavigationMap=nullptr;
}

void UNavigationDlg::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
    Super::NativeTick(MyGeometry, InDeltaTime);
    UpdateLocationTitles();
}
