#include "ProductionDlg.h"
#include "OrbitalRegion.h"
#include "SkillsSubsystem.h"
#include "MiningReportRange.h"
#include "FractalVerseGameMode.h"
#include "JsonObjectConverter.h"
#include "ManufacturingAI.h"
#include "ChangeDrivenPanel.h"
#include "EconomyServiceSubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "CargoCatalogSubsystem.h"
#include "GeneratedShipNames.h"
#include "Misc/Paths.h"
#include "GameStructs_traffic.h"
#include "Engine/GameInstance.h"

#include "ProductionCatalog.h"
#include "EconomyRuntime.h"
#include "RecordDetails.h"
#include "ModifierProvenance.h"
#include "BlueprintsDlg.h"
#include "CargoManifestDlg.h"
#include "IndustryJobsPanel.h"
#include "GalaxyTrafficSubsystem.h"
#include "Widgets/SNullWidget.h"
#include "ShipSystemIcon.h"
#include "ReprocessingAI.h"

#include "GameStructs_products.h"
#include "MissionUIStyle.h"
#include "Sim.h"
#include "Ship.h"
#include "SimRegion.h"
#include "StarSystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Framework/Text/TextDecorators.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SRichTextBlock.h"

namespace
{
struct FFreightCell
{
    FText Primary;
    FText Secondary;
    FText Detail;
    TArray<FName> Hops;
    int32 CurrentHop = INDEX_NONE;
};
using FFreightRow = TSharedPtr<TArray<FFreightCell>>;

constexpr FLinearColor FreightCurrentColor(.35f, .92f, 1.f);

const FSlateStyleSet& FreightRouteStyles()
{
    static const auto Styles = []()
    {
        auto Result = MakeUnique<FSlateStyleSet>(TEXT("Transport.Route"));
        FTextBlockStyle Route;
        Route.SetFont(MissionUIStyle::GetRowFont(10)).SetColorAndOpacity(MissionUIStyle::InfoValueText);
        Result->Set(TEXT("Route"), Route);
        Result->Set(TEXT("Current"), Route.SetColorAndOpacity(FreightCurrentColor));
        return Result;
    }();
    return *Styles;
}

FText FreightPlaceName(FString Text)
{
    bool bStartOfWord = true;
    for (TCHAR& Character : Text)
    {
        if (bStartOfWord) Character = FChar::ToUpper(Character);
        bStartOfWord = FChar::IsWhitespace(Character) || Character == TEXT('-') || Character == TEXT('/');
    }
    return FText::FromString(MoveTemp(Text));
}

FFreightCell FreightLocation(FName Name)
{
    if (Name.IsNone()) return {INVTEXT("Unavailable"), {}, {}};
    const FString Full = Name.ToString();
    FString System, Location;
    if (!Full.Split(TEXT("/"), &System, &Location)) return {FreightPlaceName(Full), {}, {}};
    FString Site, Compartment;
    if (Location.Split(TEXT("/"), &Site, &Compartment, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
        Location = MoveTemp(Site);
    return {FreightPlaceName(MoveTemp(Location)), FreightPlaceName(MoveTemp(System)), FText::FromName(Name)};
}

FFreightCell FreightCurrentLocation(const FGalaxyTrafficJourney& Trip, Sim* Simulation)
{
    if (Trip.Phase == EGalaxyTrafficPhase::Completed)
        return FreightLocation(Trip.bTradeSettled ? Trip.DestinationInventory : Trip.SourceInventory);
    if (Trip.Phase == EGalaxyTrafficPhase::Waiting || Trip.Phase == EGalaxyTrafficPhase::Loading)
        return FreightLocation(Trip.SourceInventory);
    if (Trip.Phase == EGalaxyTrafficPhase::Unloading)
        return FreightLocation(Trip.DestinationInventory);
    if (Trip.Phase == EGalaxyTrafficPhase::Lost) return {INVTEXT("Unavailable"), {}, {}};
    const auto* Craft = Simulation && Trip.HullId.IsValid() ? Simulation->FindShipByHullId(Trip.HullId) : nullptr;
    auto* Region = Craft ? Craft->GetRegion() : nullptr;
    const auto* System = Region ? Region->GetSystem() : nullptr;
    if (System)
    {
        const auto Area=FreightPlaceName(UTF8_TO_TCHAR(Region->GetName()));
        const auto SystemName=FreightPlaceName(UTF8_TO_TCHAR(System->GetName()));
        return {Area, SystemName, FText::Format(INVTEXT("{0} / {1}"), SystemName, Area)};
    }
    return {INVTEXT("En Route"), {}, {}};
}

class SFreightRow : public SMultiColumnTableRow<FFreightRow>
{
public:
    SLATE_BEGIN_ARGS(SFreightRow) {}
        SLATE_ARGUMENT(FFreightRow, Cells)
    SLATE_END_ARGS()
    void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& Owner)
    {
        Cells = Args._Cells;
        SMultiColumnTableRow<FFreightRow>::Construct(FSuperRowType::FArguments().Style(&MissionUIStyle::FlightTableRowStyle()), Owner);
    }
    TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
    {
        const auto& Cell = (*Cells)[FCString::Atoi(*Column.ToString())];
        const FText Tooltip = !Cell.Detail.IsEmpty() ? Cell.Detail : Cell.Secondary.IsEmpty() ? Cell.Primary
            : FText::Format(INVTEXT("{0}\n{1}"), Cell.Primary, Cell.Secondary);
        if (!Cell.Hops.IsEmpty())
        {
            // Slate places the ellipsis opposite the justification, keeping that end of the route visible.
            const bool bNearDestination = Cell.Hops.Num() > 1 && Cell.CurrentHop >= Cell.Hops.Num() / 2;
            FString Path;
            for (int32 Index = 0; Index < Cell.Hops.Num(); ++Index)
            {
                FString System, Location;
                const FString Key = Cell.Hops[Index].ToString();
                const FString Label = Key.Split(TEXT("/"), &System, &Location) ? Location : Key;
                FString Stop = FreightPlaceName(Label).ToString();
                Stop.ReplaceInline(TEXT("&"), TEXT("&amp;"));
                Stop.ReplaceInline(TEXT("<"), TEXT("&lt;"));
                Stop.ReplaceInline(TEXT(">"), TEXT("&gt;"));
                if (Index > 0) Path += TEXT("<RouteLink/>");
                if (Index == Cell.CurrentHop) Path += TEXT("<Current>") + Stop + TEXT("</>");
                else Path += Stop;
            }
            static const auto RouteLink = FWidgetDecorator::Create(TEXT("RouteLink"),
                FWidgetDecorator::FCreateWidget::CreateLambda([](const FTextRunInfo&, const ISlateStyle*)
                {
                    return FSlateWidgetRun::FWidgetRunInfo(
                        SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                        [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Play)], -2, FVector2D(10, 10));
                }));
            return SNew(SVerticalBox).ToolTip(MissionUIStyle::MakeToolTip(Tooltip))
                + SVerticalBox::Slot().AutoHeight().Padding(5, 4, 5, 0)
                [SNew(STextBlock).Text(Cell.Primary).Font(MissionUIStyle::GetRowFont(13))
                    .ColorAndOpacity(FreightCurrentColor)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
                + SVerticalBox::Slot().AutoHeight().Padding(5, 0, 5, 4)
                [SNew(SRichTextBlock).Text(FText::FromString(Path))
                    .TextStyle(&FreightRouteStyles().GetWidgetStyle<FTextBlockStyle>(TEXT("Route")))
                    .DecoratorStyleSet(&FreightRouteStyles())
                    .Decorators({RouteLink})
                    .Justification(bNearDestination ? ETextJustify::Right : ETextJustify::Left)
                    .TextFlowDirection(ETextFlowDirection::LeftToRight)
                    .OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
        }
        return SNew(SVerticalBox).ToolTip(MissionUIStyle::MakeToolTip(Tooltip))
            + SVerticalBox::Slot().AutoHeight().Padding(5, 4, 5, Cell.Secondary.IsEmpty() ? 4 : 0)
            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13)).Text(Cell.Primary).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
            + SVerticalBox::Slot().AutoHeight().Padding(5, 0, 5, 4)
            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(11)).Text(Cell.Secondary)
                .ColorAndOpacity(MissionUIStyle::InfoLabelText).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
                .Visibility(Cell.Secondary.IsEmpty() ? EVisibility::Collapsed : EVisibility::HitTestInvisible)];
    }
private:
    FFreightRow Cells;
};
TSharedRef<SWidget> MakeNpcFreightPanel(UGameInstance* Instance)
{
    const TWeakObjectPtr<UGameInstance> Game(Instance);
    const auto Rows = MakeShared<TArray<FFreightRow>>();
    const auto Range = MakeShared<int32>(2);
    struct FFreightView
    {
        int32 Window=0, Generation=0;
        int64 Cursor=0;
        bool Pending=false;
        FString Error, World;
        FGalaxyTrafficState Page;
    };
    const auto Query=MakeShared<FFreightView>();
    const auto Names = MakeShared<FGeneratedShipNames>();
    FString NameError;
    Names->Load(FPaths::ProjectContentDir()/TEXT("GameData/Ships/generated_ship_names.json"),NameError);
    auto Header = SNew(SHeaderRow);
    const FText Columns[] = {INVTEXT("FREIGHTER"), INVTEXT("CARGO"), INVTEXT("AMOUNT"), INVTEXT("SOURCE"), INVTEXT("DESTINATION"), INVTEXT("ROUTE")};
    constexpr float Widths[] = {1.4f, 1.2f, 1.25f, 1.55f, 1.55f, 2.4f};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Columns); ++Index)
        Header->AddColumn(SHeaderRow::Column(FName(*FString::FromInt(Index))).DefaultLabel(Columns[Index]).FillWidth(Widths[Index]));
    auto List = SNew(SListView<FFreightRow>).ListItemsSource(&Rows.Get()).SelectionMode(ESelectionMode::None)
        .HeaderRow(Header)
        .OnGenerateRow_Lambda([](FFreightRow Row, const TSharedRef<STableViewBase>& Owner)
        { return SNew(SFreightRow, Owner).Cells(Row); });
    auto Status = SNew(STextBlock);
    const auto Refresh = [Game, Rows, Range, Query, Names, WeakList=TWeakPtr<SListView<FFreightRow>>(List), WeakStatus=TWeakPtr<STextBlock>(Status)]()
    {
        const auto View = WeakList.Pin();
        const auto Text = WeakStatus.Pin();
        if (!View || !Text) return;
        const auto* GI = Game.Get();
        const auto* Service = GI ? GI->GetSubsystem<UEconomyServiceSubsystem>() : nullptr;
        const auto* Players = GI ? GI->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        const auto* Cargo = GI ? GI->GetSubsystem<UCargoCatalogSubsystem>() : nullptr;
        Rows->Reset();
        if (Service && Service->HasCachedProjection() && Players && Players->HasLoaded())
        {
            auto* Simulation = Sim::GetSim();
            auto* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
            auto* System = Region ? Region->GetSystem() : nullptr;
            const FString LocalSystem = System ? UTF8_TO_TCHAR(System->GetName()) : TEXT("");
            const FName Sector = Region && System
                ? FName(*(LocalSystem + TEXT("/") + UTF8_TO_TCHAR(Region->GetName()))) : NAME_None;
            TSet<FName> Nearby;
            if (*Range == 2 && System)
            {
                Nearby.Add(FName(*LocalSystem));
                if (const auto* Environment = UStarshatterEnvironmentSubsystem::Get())
                    for (auto* Other : Environment->GetRuntimeStarSystems())
                        if (Other && Other != System && System->HasLinkTo(Other))
                            Nearby.Add(FName(UTF8_TO_TCHAR(Other->GetName())));
            }
            const auto InNearbySystem = [&Nearby](FName Inventory)
            {
                FString SystemName, Rest;
                return Inventory.ToString().Split(TEXT("/"), &SystemName, &Rest) && Nearby.Contains(FName(*SystemName));
            };
            const bool Remote=Query->Window!=0 || (*Range==0 && Service->SupportsFreightLookup() && !Query->World.IsEmpty());
            if(Query->Pending||!Query->Error.IsEmpty()||(Remote&&Query->World!=Service->Status().WorldId))
            {
                Text->SetText(Query->Pending?INVTEXT("RETRIEVING TRANSPORT RECORDS..."):
                    Query->Error.IsEmpty()?INVTEXT("WORLD CHANGED - REFRESH"):FText::FromString(Query->Error));
                View->RequestListRefresh();
                return;
            }
            int32 InTransit = 0;
            for (const auto& Trip : (Remote?Query->Page:Players->GetPlayerInfo().Traffic).Journeys)
            {
                if (!Trip.IsCargo() || Trip.bPatrol) continue;
                const bool bHistorical = Trip.Phase == EGalaxyTrafficPhase::Completed || Trip.Phase == EGalaxyTrafficPhase::Lost;
                if (bHistorical != (Query->Window!=0)) continue;
                if (*Range == 1 && (!System || (!Trip.SourceInventory.ToString().StartsWith(LocalSystem+TEXT("/")) &&
                    !Trip.DestinationInventory.ToString().StartsWith(LocalSystem+TEXT("/")) && !Trip.ServerRoute.Contains(FName(*LocalSystem)) &&
                    Trip.CurrentSector!=Sector && !Trip.Route.Contains(Sector)))) continue;
                if (*Range == 2 && !InNearbySystem(Trip.SourceInventory) && !InNearbySystem(Trip.DestinationInventory) &&
                    !Trip.ServerRoute.ContainsByPredicate([&](FName Hop){return Nearby.Contains(Hop)||InNearbySystem(Hop);})) continue;
                const FText Phases[] = {INVTEXT("WAITING"), INVTEXT("LOADING"), INVTEXT("IN TRANSIT"), INVTEXT("UNLOADING"), INVTEXT("COMPLETE"), INVTEXT("LOST"), INVTEXT("BLOCKED")};
                const int32 Phase = static_cast<int32>(Trip.Phase);
                FGuid DisplayedId;
                const bool bNeedsName = Trip.ShipName.IsEmpty() || Trip.ShipName.StartsWith(TEXT("Traffic ")) ||
                    FGuid::Parse(Trip.ShipName, DisplayedId);
                const FString Name = bNeedsName
                    ? Names->ForHull(Trip.HullId.IsValid() ? Trip.HullId : Trip.Id) : Trip.ShipName;
                const auto* Commodity = Cargo ? Cargo->FindCargoByKey(Trip.Item) : nullptr;
                const FText CargoName = Commodity && !Commodity->DisplayName.IsEmpty()
                    ? FText::FromString(Commodity->DisplayName) : FText::FromName(Trip.Item);
                const auto Current = FreightCurrentLocation(Trip, Simulation);
                const bool bSystemRoute = !Trip.ServerRoute.IsEmpty() && !Trip.ServerRoute[0].ToString().Contains(TEXT("/"));
                const auto& Hops = Trip.ServerRoute.IsEmpty() ? Trip.Route : Trip.ServerRoute;
                TArray<FText> RouteLabels;
                for (FName Hop : Hops)
                    RouteLabels.Add(FText::FromName(Hop));
                const FText RouteText = RouteLabels.IsEmpty()
                    ? INVTEXT("ROUTE UNAVAILABLE") : FText::Join(INVTEXT(" → "), RouteLabels);
                const FText CurrentLabel = Current.Secondary.IsEmpty() ? Current.Primary
                    : FText::Format(INVTEXT("{0} · {1}"), Current.Primary, Current.Secondary);
                FFreightCell RouteCell{CurrentLabel, RouteText, FText::Format(INVTEXT("{0}\n{1}"), CurrentLabel, RouteText)};
                if (!Hops.IsEmpty())
                {
                    RouteCell.Hops = Hops;
                    if (!Current.Secondary.IsEmpty() && !Current.Detail.IsEmpty())
                    {
                        const FString SystemName = Current.Secondary.ToString();
                        const FString CurrentStop = bSystemRoute ? SystemName : SystemName + TEXT("/") + Current.Primary.ToString();
                        RouteCell.CurrentHop = Hops.Find(FName(*CurrentStop));
                    }
                }
                InTransit += Trip.Phase == EGalaxyTrafficPhase::Traveling ? 1 : 0;
                Rows->Add(MakeShared<TArray<FFreightCell>>(TArray<FFreightCell>{
                    {Name.IsEmpty() ? INVTEXT("Freighter") : FText::FromString(Name), {}, {}},
                    {CargoName, {}, {}},
                    {FText::Format(INVTEXT("{0} {0}|plural(one=unit,other=units) · {1} t"),
                        Trip.Quantity, FText::AsNumber(Trip.Quantity * Trip.UnitTonnes)), {}, {}},
                    FreightLocation(Trip.SourceInventory),
                    FreightLocation(Trip.DestinationInventory), MoveTemp(RouteCell),
                    {Phase >= 0 && Phase < UE_ARRAY_COUNT(Phases) ? Phases[Phase] : INVTEXT("UNKNOWN"), {}, {}}
                }));
            }
            if (Remote)
                Text->SetText(FText::Format(Query->Window == 0 ? INVTEXT("{0} ACTIVE ON THIS PAGE") :
                    INVTEXT("{0} HISTORICAL RECORDS ON THIS PAGE"), FText::AsNumber(Rows->Num())));
            else
            {
                const FText Counts = Rows->IsEmpty() ? INVTEXT("NO ACTIVE NPC TRANSPORT IN THIS VIEW")
                    : FText::Format(INVTEXT("{0} IN TRANSIT · {1} ACTIVE"), FText::AsNumber(InTransit), FText::AsNumber(Rows->Num()));
                Text->SetText(FText::Format(INVTEXT("{0} · SNAPSHOT RECEIVED {1} GMT"), Counts,
                    FText::FromString(Service->ProjectionReceivedUtc().ToString(TEXT("%Y-%m-%d %H:%M:%S")))));
            }
        }
        else
        {
            const FString Detail = Service ? Service->Status().Error : FString();
            Text->SetText(Detail.IsEmpty() ? INVTEXT("WAITING FOR ECONOMY SERVER DATA")
                : FText::Format(INVTEXT("TRANSPORT DATA UNAVAILABLE · {0}"), FText::FromString(Detail)));
        }
        if (Service && Service->HasCachedProjection() && (!Service->IsReady() || !Service->Status().Error.IsEmpty()))
            Text->SetText(FText::Format(INVTEXT("{0} | LAST KNOWN DATA"), Text->GetText()));
        View->RequestListRefresh();
    };
    Header->AddColumn(SHeaderRow::Column(TEXT("6")).FillWidth(1.2f).DefaultLabel(INVTEXT("STATUS")));
    const auto Fetch=[Game,Range,Query,Refresh](bool Next)
    {
        auto* GI=Game.Get();
        auto* Service=GI?GI->GetSubsystem<UEconomyServiceSubsystem>():nullptr;
        const int32 Ticket=++Query->Generation;
        Query->Error.Reset();
        Query->Pending=false;
        Query->World.Reset();
        Query->Page.Journeys.Reset();
        if(!Next)Query->Cursor=0;
        if(Query->Window==0 && (*Range!=0 || !Service || !Service->SupportsFreightLookup())){Refresh();return;}
        if(!Service||!Service->SupportsFreightLookup())
        {
            Query->Error=TEXT("FREIGHT HISTORY UNAVAILABLE ON THIS SERVER");
            Refresh();return;
        }
        const TCHAR* Windows[]={TEXT("active"),TEXT("day"),TEXT("week"),TEXT("archive")};
        auto Body=MakeShared<FJsonObject>();
        Query->World=Service->Status().WorldId;
        Body->SetStringField(TEXT("action"),TEXT("freight_lookup"));
        Body->SetStringField(TEXT("worldId"),Query->World);
        Body->SetStringField(TEXT("window"),Windows[Query->Window]);
        if(Next)Body->SetNumberField(TEXT("cursor"),double(Query->Cursor));
        if(*Range!=0)
        {
            auto* Simulation=Sim::GetSim();
            auto* Region=Simulation?Simulation->GetActiveRegion():nullptr;
            auto* System=Region?Region->GetSystem():nullptr;
            if(!System){Query->Error=TEXT("CURRENT SYSTEM UNAVAILABLE");Refresh();return;}
            TArray<TSharedPtr<FJsonValue>> Scope;
            Scope.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(System->GetName())));
            if(*Range==2)
                if(const auto* Env=UStarshatterEnvironmentSubsystem::Get())
                    for(auto* Other:Env->GetRuntimeStarSystems())
                        if(Other&&Other!=System&&System->HasLinkTo(Other))
                            Scope.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(Other->GetName())));
            Body->SetArrayField(TEXT("systems"),Scope);
        }
        Query->Pending=true;
        Refresh();
        FString Reason;
        if(!Service->Command(Body,[Query,Ticket,Refresh](bool Ok,TSharedPtr<FJsonObject> Reply,const FString& Error)
        {
            if(Query->Generation!=Ticket)return;
            Query->Pending=false;
            FString World;
            double Cursor=0;
            const TArray<TSharedPtr<FJsonValue>>* Records=nullptr;
            if(Ok&&Reply&&Reply->TryGetStringField(TEXT("worldId"),World)&&World==Query->World&&
                Reply->TryGetNumberField(TEXT("cursor"),Cursor)&&Cursor>=0&&Cursor<=9007199254740991.&&
                Reply->TryGetArrayField(TEXT("journeys"),Records)&&Records->Num()<=100&&
                FJsonObjectConverter::JsonObjectToUStruct(Reply.ToSharedRef(),FGalaxyTrafficState::StaticStruct(),&Query->Page,0,0))
                Query->Cursor=int64(Cursor);
            else Query->Error=Error.IsEmpty()?TEXT("INVALID TRANSPORT RESPONSE"):Error;
            Refresh();
        },Reason)){Query->Pending=false;Query->Error=Reason;Refresh();}
    };
    Refresh();
    auto Filters = SNew(SHorizontalBox);
    const TCHAR* Labels[]={TEXT("ACTIVE"),TEXT("24 HOURS"),TEXT("7 DAYS"),TEXT("ARCHIVE")};
    for(int32 W=0;W<4;++W)
        Filters->AddSlot().AutoWidth().Padding(3,0)
        [SNew(SButton).Text(FText::FromString(Labels[W]))
            .ButtonColorAndOpacity_Lambda([Query,W](){return Query->Window==W?FLinearColor(.18f,.52f,.82f):FLinearColor::White;})
            .OnClicked_Lambda([Query,Fetch,W](){Query->Window=W;Fetch(false);return FReply::Handled();})];
    Filters->AddSlot().AutoWidth().Padding(4,0,16,0)
        [SNew(SButton).Text(INVTEXT("OLDER")).IsEnabled_Lambda([Query](){return Query->Cursor>0&&!Query->Pending;})
            .OnClicked_Lambda([Fetch](){Fetch(true);return FReply::Handled();})];
    const FText FilterLabels[] = {INVTEXT("SHOW ALL"), INVTEXT("CURRENT SYSTEM"), INVTEXT("WITHIN 1 JUMP")};
    const EShipSystemIcon FilterIcons[] = {EShipSystemIcon::Gazetteer, EShipSystemIcon::Navigation, EShipSystemIcon::Jump};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(FilterLabels); ++Index)
        Filters->AddSlot().AutoWidth().Padding(0, 0, 8, 0)
        [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(FilterLabels[Index])).OnClicked_Lambda([Range, Fetch, Index]()
            { *Range = Index; Fetch(false); return FReply::Handled(); })
            [SNew(SShipSystemIcon).Icon(FilterIcons[Index])]];
    auto Panel = SNew(SChangeDrivenPanel).OnChanged(FSimpleDelegate::CreateLambda(Refresh))
        [SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(8)[Filters]
            + SVerticalBox::Slot().AutoHeight().Padding(8)[Status]
            + SVerticalBox::Slot().FillHeight(1)[List]];
    if(auto* Service=Instance ? Instance->GetSubsystem<UEconomyServiceSubsystem>() : nullptr)
        Service->OnStatusChanged.AddSP(Panel,&SChangeDrivenPanel::InvalidateData);
    return Panel;
}

TSharedRef<SWidget> MakeEconomyStockPanel(UGameInstance* Instance, bool bMining)
{
    const TWeakObjectPtr<UGameInstance> Game(Instance);
    const auto Rows = MakeShared<TArray<FFreightRow>>();
    const auto Range = MakeShared<int32>(0);
    const auto MaxRange=[Game]()
    {
        const auto* Skills=Game.IsValid()?Game->GetSubsystem<USkillsSubsystem>():nullptr;
        return Skills?MiningReportRange::Unlocked(Skills->GetLevel(TEXT("surveying"))):0;
    };
    const auto RangeLabel=[](int32 Index)
    {
        if (Index==0) return INVTEXT("CURRENT REGION");
        if (Index==1) return INVTEXT("CURRENT SYSTEM");
        if (Index==2) return INVTEXT("WITHIN 1 JUMP");
        return FText::Format(INVTEXT("WITHIN {0} JUMPS"),FText::AsNumber(Index-1));
    };
    auto Header = SNew(SHeaderRow);
    const TArray<FText> Columns = bMining
        ? TArray<FText>{INVTEXT("SYSTEM"), INVTEXT("MINING SITE"), INVTEXT("ORE"), INVTEXT("EXTRACTED"), INVTEXT("RESERVE"), INVTEXT("STATUS")}
        : TArray<FText>{INVTEXT("SYSTEM"), INVTEXT("WAREHOUSE"), INVTEXT("CARGO"), INVTEXT("AMOUNT"), INVTEXT("CAPACITY USED"), INVTEXT("STATUS")};
    for (int32 Index = 0; Index < Columns.Num(); ++Index)
        Header->AddColumn(SHeaderRow::Column(FName(*FString::FromInt(Index))).DefaultLabel(Columns[Index])
            .FillWidth(Index == 1 ? 2.f : 1.f));
    auto List = SNew(SListView<FFreightRow>).ListItemsSource(&Rows.Get()).SelectionMode(ESelectionMode::None)
        .HeaderRow(Header).OnGenerateRow_Lambda([](FFreightRow Row, const TSharedRef<STableViewBase>& Owner)
        { return SNew(SFreightRow, Owner).Cells(Row); });
    auto Status = SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12));
    const auto Refresh = [Game, Rows, Range, bMining, MaxRange, RangeLabel, WeakList = TWeakPtr<SListView<FFreightRow>>(List),
        WeakStatus = TWeakPtr<STextBlock>(Status)]()
    {
        const auto View = WeakList.Pin();
        const auto Text = WeakStatus.Pin();
        if (!View || !Text) return;

        Rows->Reset();
        const auto* GI = Game.Get();
        const auto* Service = GI ? GI->GetSubsystem<UEconomyServiceSubsystem>() : nullptr;
        const auto* Players = GI ? GI->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        if (!GI || (!bMining && (!Players || !Players->HasLoaded())))
        {
            const FString Error = Service ? Service->Status().Error : FString();
            Text->SetText(Error.IsEmpty() ? INVTEXT("WAITING FOR ECONOMY SERVER DATA") : FText::FromString(Error));
            View->RequestListRefresh();
            return;
        }

        const FEconomyState EmptyEconomy;
        const auto& Economy = Players && Players->HasLoaded() ? Players->GetPlayerInfo().Economy : EmptyEconomy;
        bool bUsesInitialData = false;
        auto* Simulation = Sim::GetSim();
        auto* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
        const auto* System = Region ? Region->GetSystem() : nullptr;
        FName LocalRegion=Region?FName(UTF8_TO_TCHAR(Region->GetName())):NAME_None;
        const auto* Environment=UStarshatterEnvironmentSubsystem::Get();
        // In managed flight the owning controller receives its position from the worker.
        if (bMining)
        {
            *Range=FMath::Clamp(*Range,0,MaxRange());
            if (const auto* Flight=Cast<AFractalVerseController>(GI->GetFirstLocalPlayerController()))
            {
                LocalRegion=FName(*Flight->FlightRegion());
                System=nullptr;
                if (Environment && !Flight->FlightSystem().IsEmpty())
                    for (auto* Candidate:Environment->GetRuntimeStarSystems())
                        if (Candidate && Flight->FlightSystem().Equals(UTF8_TO_TCHAR(Candidate->GetName()),ESearchCase::IgnoreCase))
                        { System=Candidate; break; }
            }
            if (!System || (*Range==0 && LocalRegion.IsNone()))
            {
                Text->SetText(INVTEXT("WAITING FOR PILOT LOCATION"));
                View->RequestListRefresh();
                return;
            }
        }
        TSet<FName> VisibleSystems;
        if (System && (bMining || *Range!=0))
        {
            VisibleSystems.Add(FName(UTF8_TO_TCHAR(System->GetName())));
            TArray<const StarSystem*> Frontier{System};
            const int32 Limit=bMining ? MiningReportRange::Hops(*Range) : (*Range==2?1:0);
            if (Environment)
                MiningReportRange::Expand(MoveTemp(Frontier),Environment->GetRuntimeStarSystems(),Limit,
                    [&VisibleSystems](const StarSystem* From,StarSystem* To)
                    {
                        const FName Name(UTF8_TO_TCHAR(To->GetName()));
                        if (VisibleSystems.Contains(Name) || !From->HasLinkTo(To)) return false;
                        VisibleSystems.Add(Name);
                        return true;
                    });
        }
        const auto Matches = [&](FName Name) { return (!bMining && *Range==0) || VisibleSystems.Contains(Name); };
        const auto* Cargo = GI->GetSubsystem<UCargoCatalogSubsystem>();
        const auto CargoName = [Cargo](FName Item)
        {
            const auto* Definition = Cargo ? Cargo->FindCargoByKey(Item) : nullptr;
            return Definition && !Definition->DisplayName.IsEmpty()
                ? FText::FromString(Definition->DisplayName) : FreightPlaceName(Item.ToString());
        };
        const auto Tonnes = [](double Count) { return FText::Format(INVTEXT("{0} t"), FText::AsNumber(Count)); };
        const auto Add = [&](std::initializer_list<FFreightCell> Cells) { Rows->Add(MakeShared<TArray<FFreightCell>>(Cells)); };
        if (bMining)
        {
            TSet<FName> Reported;
            auto* Traffic = GI->GetSubsystem<UGalaxyTrafficSubsystem>();
            if (Traffic && Traffic->LoadEconomyCatalogs())
                for (const auto& Mine : Traffic->GetBackgroundMines())
                {
                    const double* Remaining = Economy.BackgroundOreRemaining.Find(Mine.Id);
                    if (!Matches(Mine.System) || (*Range==0 && LocalRegion!=Mine.Region && LocalRegion!=Mine.SurfaceRegion)) continue;
                    Reported.Add(Mine.Region);
                    const double Reserve = Remaining ? *Remaining : Mine.Reserve;
                    bUsesInitialData |= !Remaining;
                    const FName Site = Mine.SurfaceRegion.IsNone() ? Mine.Region : Mine.SurfaceRegion;
                    const FName Hold = FEconomyRuntime::Warehouse(Mine.System.ToString(), Site.ToString(), TEXT("Ore"));
                    const auto* Output = Economy.Inventories.Find(Hold);
                    const double Extracted = FMath::Max(0.0, Mine.Reserve - Reserve);
                    FText State = Extracted > UE_SMALL_NUMBER ? INVTEXT("EXTRACTING") : INVTEXT("SCHEDULED");
                    if (!Remaining) State = INVTEXT("INITIAL PLAN");
                    else if (Output && !Output->bOperational) State = INVTEXT("OFFLINE");
                    else if (Reserve <= UE_SMALL_NUMBER) State = INVTEXT("DEPLETED");
                    else if (Output && FEconomyLedger::Used(*Output) >= Output->CapacityTonnes - UE_SMALL_NUMBER)
                        State = INVTEXT("OUTPUT FULL");
                    FFreightCell SiteCell{FreightPlaceName(Site.ToString())};
                    if (!Mine.SurfaceRegion.IsNone())
                    {
                        const FText Transfer = FreightPlaceName(Mine.Region.ToString());
                        SiteCell.Secondary = FText::Format(INVTEXT("Via {0}"), Transfer);
                        SiteCell.Detail = FText::Format(INVTEXT("Mining area: {0}\nTransfer station: {1}"),
                            SiteCell.Primary, Transfer);
                    }
                    Add({{FreightPlaceName(Mine.System.ToString())}, SiteCell,
                        {CargoName(Mine.Item)}, {Tonnes(Extracted)}, {Tonnes(Reserve)}, {State}});
                }
            // Survey-only fields have no NPC mine and therefore no reported tonnage.
            if (Environment)
                for (auto* Candidate:Environment->GetRuntimeStarSystems())
                {
                    if (!Candidate) continue;
                    const FName Star(UTF8_TO_TCHAR(Candidate->GetName()));
                    if (!Matches(Star)) continue;
                    for (ListIter<OrbitalRegion> It=Candidate->GetAllRegions(); ++It;)
                    {
                        const auto* Area=It.value();
                        if (!Area || Area->GetAsteroids()<=0) continue;
                        const FName Belt(UTF8_TO_TCHAR(Area->GetName()));
                        if (Reported.Contains(Belt) || (*Range==0 && Belt!=LocalRegion)) continue;
                        Add({{FreightPlaceName(Star.ToString())},{FreightPlaceName(Belt.ToString())},
                            {},{},{},{INVTEXT("NO MINE REPORT")}});
                    }
                }
        }
        else
        {
            for (const auto& Entry : Economy.Inventories)
            {
                const auto& Inventory = Entry.Value;
                const FString Key = Entry.Key.ToString();
                if (Inventory.Owner != FEconomyRuntime::IndustryOwner() || !Matches(Inventory.System)
                    || !Key.StartsWith(Inventory.System.ToString() + TEXT("/")) || Inventory.bHullStorage
                    || Key.EndsWith(TEXT("/NPC Market/Stock"))) continue;
                auto Location = FreightLocation(Entry.Key);
                Location.Secondary = FreightPlaceName(Key.RightChop(Key.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromEnd) + 1));
                const double Used = FEconomyLedger::Used(Inventory);
                const double Capacity = Inventory.CapacityTonnes;
                const double Reserved = Inventory.ReservedOutputTonnes;
                const FFreightCell Fill{Capacity > 0 ? FText::AsPercent(Used / Capacity) : INVTEXT("�"),
                    FText::Format(INVTEXT("{0} / {1}"), Tonnes(Used), Tonnes(Capacity)),
                    FText::Format(INVTEXT("Stored: {0}\nReserved capacity: {1}\nUnreserved space: {2}"),
                        Tonnes(Used), Tonnes(Reserved), Tonnes(FMath::Max(0.0, Capacity - Used - Reserved)))};
                const FFreightCell State{Inventory.bOperational ? INVTEXT("OPERATIONAL") : INVTEXT("OFFLINE")};
                const FFreightCell SystemName{FreightPlaceName(Inventory.System.ToString())};
                TMap<FName, double> Stock;
                for (const auto& Item : Inventory.Items) Stock.FindOrAdd(Item.Type) += Item.Quantity;
                for (const auto& Item : Stock)
                    Add({SystemName, Location, {CargoName(Item.Key)}, {FText::AsNumber(Item.Value)}, Fill, State});
                if (Stock.IsEmpty()) Add({SystemName, Location, {INVTEXT("EMPTY")}, {}, Fill, State});
            }
        }
        Rows->StableSort([](const FFreightRow& A, const FFreightRow& B)
        {
            for (int32 Index = 0; Index < 3; ++Index)
            {
                const int32 Order = (*A)[Index].Primary.CompareTo((*B)[Index].Primary);
                if (Order != 0) return Order < 0;
            }
            return (*A)[1].Secondary.CompareTo((*B)[1].Secondary) < 0;
        });
        const bool bHasProjection = Service && Service->HasCachedProjection();
        if (Rows->IsEmpty())
            Text->SetText(INVTEXT("NO RECORDS IN THIS VIEW"));
        else if (bUsesInitialData)
            Text->SetText(INVTEXT("INCLUDES INITIAL CATALOG DATA"));
        else if (bHasProjection)
            Text->SetText(FText::Format(INVTEXT("{0} ROWS | SNAPSHOT RECEIVED {1} GMT"), FText::AsNumber(Rows->Num()),
                FText::FromString(Service->ProjectionReceivedUtc().ToString(TEXT("%Y-%m-%d %H:%M:%S")))));
        else
            Text->SetText(INVTEXT("CACHED ECONOMY DATA"));
        if (bHasProjection && (!Service->IsReady() || !Service->Status().Error.IsEmpty()))
            Text->SetText(FText::Format(INVTEXT("{0} | LAST KNOWN DATA"), Text->GetText()));
        if (bMining)
        {
            const FText Scope=*Range==0?FText::FromName(LocalRegion):*Range==1?
                FText::FromString(UTF8_TO_TCHAR(System->GetName())):RangeLabel(*Range);
            Text->SetText(FText::Format(INVTEXT("{0} | {1}"),Scope,Text->GetText()));
        }
        View->RequestListRefresh();
    };
    auto Filters = SNew(SHorizontalBox);
    if (bMining)
    {
        for (int32 Index=0;Index<=MiningReportRange::MaxIndex;++Index)
        {
            const FText Hint=FText::Format(INVTEXT("{0} | Surveying level {1}"),RangeLabel(Index),FText::AsNumber(MiningReportRange::Required(Index)));
            Filters->AddSlot().AutoWidth().Padding(2,0)
                [SNew(SButton).ContentPadding(FMargin(7,4)).ToolTip(MissionUIStyle::MakeToolTip(Hint))
                    .Text(Index==0?INVTEXT("REGION"):Index==1?INVTEXT("SYSTEM"):FText::Format(INVTEXT("{0}J"),FText::AsNumber(Index-1)))
                    .ButtonColorAndOpacity_Lambda([Range,Index](){return *Range==Index?FLinearColor(.18f,.52f,.82f):FLinearColor::White;})
                    .IsEnabled_Lambda([MaxRange,Index](){return Index<=MaxRange();})
                    .OnClicked_Lambda([Range,MaxRange,Refresh,Index](){
                        if(Index<=MaxRange()){ *Range=Index; Refresh(); }
                        return FReply::Handled();
                    })];
        }
    }
    else
    {
    const FText Labels[] = {INVTEXT("ALL SYSTEMS"),INVTEXT("CURRENT SYSTEM"),INVTEXT("WITHIN 1 JUMP")};
    const EShipSystemIcon Icons[] = {EShipSystemIcon::Gazetteer, EShipSystemIcon::Navigation, EShipSystemIcon::Jump};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Labels); ++Index)
        Filters->AddSlot().AutoWidth().Padding(0, 0, 8, 0)
        [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(Labels[Index]))
            .IsEnabled_Lambda([Range, Index]() { return *Range != Index; })
            .OnClicked_Lambda([Range, Refresh, Index]() { *Range = Index; Refresh(); return FReply::Handled(); })
            [SNew(SShipSystemIcon).Icon(Icons[Index])]];
    }
    auto Panel = SNew(SChangeDrivenPanel)
        .Domains(ESimDataDomain::Inventory | ESimDataDomain::Other)
        .OnChanged(FSimpleDelegate::CreateLambda(Refresh))
        [SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(8)[Filters]
            + SVerticalBox::Slot().AutoHeight().Padding(8)[Status]
            + SVerticalBox::Slot().FillHeight(1)[List]];
    if (auto* Service = Instance ? Instance->GetSubsystem<UEconomyServiceSubsystem>() : nullptr)
        Service->OnStatusChanged.AddSP(Panel, &SChangeDrivenPanel::InvalidateData);
    Refresh();
    return Panel;
}

using FFacilityPtr = TSharedPtr<FSSWProductionFacility>;

struct FRecipeLabels
{
    FText Minerals;
    FText Product;
    FText ProcessingTime;
    FName Image;
};

TOptional<FSSWProductionStock> GetLiveStock(const FSSWProductionFacility& Facility, UGameInstance* Game)
{
    const auto* Players = Game ? Game->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players || !Players->HasLoaded())
    {
        if (auto* Simulation = Sim::GetSim())
            if (const auto* Stock = Simulation->GetProductionStock(Facility)) return *Stock;
        return {};
    }
    const auto& Economy = Players->GetPlayerInfo().Economy;
    const auto Input = FEconomyRuntime::Warehouse(Facility.System, Facility.Facility, TEXT("Input"));
    const auto Output = FEconomyRuntime::Warehouse(Facility.System, Facility.Facility, TEXT("Output"));
    if (!Economy.Inventories.Contains(Input) && !Economy.Inventories.Contains(Output)) return {};
    FName Identity(*Facility.Facility);
    if (Facility.bSurface)
        for (const auto& Site : SSWProductionCatalog::Facilities())
            if (Site.Value.System == Facility.System && Site.Value.Facility == Facility.Facility)
            {
                Identity = Site.Key;
                break;
            }
    return ManufacturingAI::Describe(Economy, Identity, Input, Output);
}

FText GetProductionStatus(const FSSWProductionStock* Stock)
{
    if (!Stock) return INVTEXT("INITIAL PLAN | STOCK PENDING");
    if (Stock->RemainingSeconds > 0) return INVTEXT("PRODUCING");
    if (Stock->ReservedOutput > 0) return INVTEXT("OUTPUT BLOCKED");
    if (Stock->GetTonnes(FName(TEXT("Finished Goods Storage"))) > 0) return INVTEXT("OUTPUT READY");
    return INVTEXT("AWAITING MATERIALS");
}

FText GetFacilityStatus(const FSSWProductionFacility& Site)
{
    if(const auto* Simulation=Sim::GetSim())
    {
        const auto& Economy=Simulation->ReadEconomy();
        for(const auto& Pair:SSWProductionCatalog::Facilities())
            if(Pair.Value.System==Site.System && Pair.Value.Facility==Site.Facility && Economy.OfflineFacilities.Contains(Pair.Key))return INVTEXT("OFFLINE");
        if(Site.FacilityType==ESSWProductionFacilityType::Storage)
        {
            const auto* Inventory=Economy.Inventories.Find(FEconomyRuntime::Warehouse(Site.System,Site.Facility,TEXT("Stock")));
            if(!Inventory)return INVTEXT("STORAGE INITIALIZING");
            return Inventory->bOperational?FText::Format(INVTEXT("STORAGE: {0} / {1} T"),FText::AsNumber(FEconomyLedger::Used(*Inventory)),FText::AsNumber(Inventory->CapacityTonnes)):INVTEXT("OFFLINE");
        }
    }
    const auto Stock = GetLiveStock(Site, nullptr);
    return GetProductionStatus(Stock ? &Stock.GetValue() : nullptr);
}

class SProductionRow : public SMultiColumnTableRow<FFacilityPtr>
{
public:
    SLATE_BEGIN_ARGS(SProductionRow) {}
        SLATE_ARGUMENT(FFacilityPtr, Facility)
        SLATE_ARGUMENT(FText, Minerals)
        SLATE_ARGUMENT(FText, Product)
        SLATE_ARGUMENT(FText, ProcessingTime)
        SLATE_ARGUMENT(FName, Image)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& Owner)
    {
        Facility = Args._Facility;
        Minerals = Args._Minerals;
        Product = Args._Product;
        ProcessingTime = Args._ProcessingTime;
        Image = Args._Image;
        SMultiColumnTableRow<FFacilityPtr>::Construct(FSuperRowType::FArguments().Style(&MissionUIStyle::FlightTableRowStyle()), Owner);
    }

    TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
    {
        if (Column == "Facility")
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(4,2)[SNew(SShipSystemIcon).Icon(SShipSystemIcon::ForCatalogImage(Facility->Image))]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12)).Text(FText::FromString(Facility->Facility).ToUpper()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
        if (Column == "Product")
            return SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(4,2)[SNew(SShipSystemIcon).Icon(SShipSystemIcon::ForCatalogImage(Image))]
                + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12)).Text(Product.ToUpper()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)];
        if (Column == "Status")
            return SNew(SChangeDrivenText).Font(MissionUIStyle::GetRowFont(12))
                .Text_Lambda([Site = Facility]() { return GetFacilityStatus(*Site); });

        FText Label;
        if (Column == "Facility") Label = FText::FromString(Facility->Facility);
        else if (Column == "System") Label = FText::FromString(Facility->System);
        else if (Column == "Planet") Label = FText::FromString(Facility->Planet);
        else if (Column == "Region") Label = FText::FromString(Facility->Region);
        else if (Column == "Empire") Label = FText::FromString(Facility->Empire);
        else if (Column == "Type") Label = FText::FromString(StaticEnum<ESSWProductionFacilityType>()->GetNameStringByValue(int64(Facility->FacilityType)));
        else if (Column == "Location") Label = Facility->bSurface ? INVTEXT("SURFACE") : INVTEXT("ORBITAL");
        else if (Column == "Minerals") Label = Minerals;
        else if (Column == "Product") Label = Product;
        else if (Column == "ProcessingTime") Label = ProcessingTime;
        else if (Column == "Capacity")
            Label = FText::Format(INVTEXT("{0} t"), FText::AsNumber(Facility->CapacityTonnes));
        return SNew(STextBlock).Margin(FMargin(5, 4)).Font(MissionUIStyle::GetRowFont(12))
            .Text(Label.ToUpper()).ToolTip(MissionUIStyle::MakeToolTip(Label)).OverflowPolicy(ETextOverflowPolicy::Ellipsis);
    }

private:
    FFacilityPtr Facility;
    FText Minerals;
    FText Product;
    FText ProcessingTime;
    FName Image;
};
}

TSharedRef<SWidget> UProductionDlg::RebuildWidget()
{
    const auto Rows = MakeShared<TArray<FFacilityPtr>>();
    const auto RecipeLabels = MakeShared<TMap<FName, FRecipeLabels>>();
    for(const auto& Pair:SSWProductionCatalog::Facilities())Rows->Add(MakeShared<FSSWProductionFacility>(Pair.Value));
    if (Rows->IsEmpty())
        return SNew(STextBlock).Margin(FMargin(12)).Text(INVTEXT("NO PRODUCTION FACILITIES AVAILABLE"));

    Rows->Sort([](const FFacilityPtr& A, const FFacilityPtr& B)
    {
        const int32 SystemOrder = A->System.Compare(B->System);
        return SystemOrder == 0 ? A->Facility < B->Facility : SystemOrder < 0;
    });
    for(const auto& Pair:SSWProductionCatalog::Recipes())
    {
        const FName Name=Pair.Key;const auto& Recipe=Pair.Value;

                TArray<FText> Minerals;
                for (const ESSWMineral Mineral : Recipe.Minerals)
                {
                    FSSWAsteroidResource Resource;
                    Resource.Mineral = Mineral;
                    Minerals.Add(Resource.GetMineralName());
                }
                if (!Recipe.Inputs.IsEmpty())
                {
                    Minerals.Reset();
                    for (const auto& Input : Recipe.Inputs)
                        Minerals.Add(Input.bWholeUnits
                            ? FText::Format(INVTEXT("{0} UNITS {1} ({2} T)"),FText::AsNumber(Input.Quantity),FText::FromName(Input.Item),FText::AsNumber(Input.Quantity*Input.UnitTonnes))
                            : FText::Format(INVTEXT("{0} T {1}"),FText::AsNumber(Input.Quantity*Input.UnitTonnes),FText::FromName(Input.Item)));
                }
                TArray<FCommodityAmount> Products;Recipe.ResolveOutputs(Products);TArray<FText> ProductLabels;
                for(const auto& Product:Products)ProductLabels.Add(FText::Format(INVTEXT("{0} {1} ({2} T)"),FText::AsNumber(Product.Quantity),FText::FromName(Product.Item),FText::AsNumber(Product.Quantity*Product.UnitTonnes)));
                RecipeLabels->Add(Name, FRecipeLabels{
                    FText::Format(INVTEXT("{0} t: {1}"),FText::AsNumber(Recipe.InputTonnes),FText::Join(INVTEXT(", "),Minerals)),
                    FText::Join(INVTEXT(" / "),ProductLabels),
                    FText::Format(INVTEXT("{0} s | {1} t residue"), FText::AsNumber(Recipe.SecondsPerBatch),
                        FText::AsNumber(ReprocessingAI::Calculate(Recipe).WasteTonnes)), Recipe.Image
                });
        }

    const auto VisibleRows=MakeShared<TArray<FFacilityPtr>>(*Rows);
    const auto ListHandle=MakeShared<TWeakPtr<SListView<FFacilityPtr>>>();
    const auto SortColumn=MakeShared<FName>(TEXT("System"));const auto SortMode=MakeShared<EColumnSortMode::Type>(EColumnSortMode::Ascending);
    auto Header = SNew(SHeaderRow);
    const auto Column = [&Header,VisibleRows,ListHandle,SortColumn,SortMode](FName Id, FText Label, float Weight)
    {
        Header->AddColumn(SHeaderRow::Column(Id).DefaultLabel(Label).FillWidth(Weight)
            .SortMode_Lambda([Id,SortColumn,SortMode](){return *SortColumn==Id?*SortMode:EColumnSortMode::None;})
            .OnSort_Lambda([VisibleRows,ListHandle,SortColumn,SortMode](EColumnSortPriority::Type,const FName& Id,EColumnSortMode::Type Mode)
            {
                *SortColumn=Id;*SortMode=Mode;
                VisibleRows->Sort([Id,Mode](const FFacilityPtr& A,const FFacilityPtr& B)
                {
                    const auto Key=[Id](const auto& S)->FString
                    {if(Id=="Type")return StaticEnum<ESSWProductionFacilityType>()->GetNameStringByValue(int64(S.FacilityType));if(Id=="System")return S.System;if(Id=="Planet")return S.Planet;if(Id=="Region")return S.Region;if(Id=="Empire")return S.Empire;if(Id=="Location")return S.bSurface?TEXT("SURFACE"):TEXT("ORBITAL");if(Id=="Product" || Id=="Minerals" || Id=="ProcessingTime")return S.Recipe.ToString();if(Id=="Status")return GetFacilityStatus(S).ToString();return S.Facility;};
                    int32 Order=Id=="Capacity"?(A->CapacityTonnes<B->CapacityTonnes?-1:(A->CapacityTonnes>B->CapacityTonnes?1:0)):Key(*A).Compare(Key(*B));
                    if(Order==0)Order=A->Facility.Compare(B->Facility);return Mode==EColumnSortMode::Descending?Order>0:Order<0;
                });
                if(const auto View=ListHandle->Pin())View->RequestListRefresh();
            })
            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12)).Text(Label.ToUpper())]);
    };
    Column("Facility", INVTEXT("FACILITY"), 2.5f);
    Column("System", INVTEXT("SYSTEM"), 1.f);
    Column("Planet", INVTEXT("PLANET"), 1.f);
    Column("Region", INVTEXT("REGION"), 1.f);
    Column("Empire", INVTEXT("EMPIRE"), 1.6f);
    Column("Type", INVTEXT("FACILITY TYPE"), 1.1f);
    Column("Location", INVTEXT("LOCATION"), .8f);
    Column("Minerals", INVTEXT("INPUT / BATCH"), 2.1f);
    Column("Product", INVTEXT("OUTPUT / BATCH"), 2.1f);
    Column("ProcessingTime", INVTEXT("BATCH TIME"), 1.1f);
    Column("Capacity", INVTEXT("MAX STORAGE"), 1.3f);
    Column("Status", INVTEXT("STATUS"), 1.2f);

    const auto Selected = MakeShared<FFacilityPtr>();
    auto Screens = SNew(SWidgetSwitcher);
    ProductionPages=Screens;
    const auto OpenFactory = [Selected, WeakScreens = TWeakPtr<SWidgetSwitcher>(Screens)](FFacilityPtr Site)
    {
        if (Site)
        {
            *Selected = MoveTemp(Site);
            if (const auto View = WeakScreens.Pin()) View->SetActiveWidgetIndex(1);
        }
    };

    auto List = SNew(SListView<FFacilityPtr>).ListItemsSource(&*VisibleRows).HeaderRow(Header)
        .SelectionMode(ESelectionMode::Single)
        .OnMouseButtonDoubleClick_Lambda(OpenFactory)
        .OnSelectionChanged_Lambda([Selected](FFacilityPtr Site, ESelectInfo::Type)
        {
            *Selected = MoveTemp(Site);
        })
        .OnGenerateRow_Lambda([VisibleRows, RecipeLabels](FFacilityPtr Site, const TSharedRef<STableViewBase>& Owner)
            -> TSharedRef<ITableRow>
        {
            const FRecipeLabels* Recipe = RecipeLabels->Find(Site->Recipe);
            return SNew(SProductionRow, Owner).Facility(Site)
                .Image(Recipe ? Recipe->Image : FName(TEXT("Production")))
                .Minerals(Recipe ? Recipe->Minerals : INVTEXT("UNASSIGNED"))
                .Product(Recipe ? Recipe->Product : (Site->FacilityType==ESSWProductionFacilityType::Storage?INVTEXT("STORAGE"):INVTEXT("UNASSIGNED")))
                .ProcessingTime(Recipe ? Recipe->ProcessingTime : INVTEXT("—"));
        });

    *ListHandle=List;
    const auto TypeFilter=MakeShared<int32>(-1);const auto RangeFilter=MakeShared<int32>(0);
    const auto ApplyRange = [Rows, VisibleRows, Selected,TypeFilter,RangeFilter, WeakList = TWeakPtr<SListView<FFacilityPtr>>(List)](int32 Range)
    {
        const auto View = WeakList.Pin();
        if (!View) return FReply::Handled();
        *RangeFilter=Range;View->ClearSelection();
        Selected->Reset();

        Sim* Simulation = Sim::GetSim();
        SimRegion* Region = Simulation ? Simulation->GetActiveRegion() : nullptr;
        StarSystem* LocalSystem = Region ? Region->GetSystem() : nullptr;
        TSet<FName> Nearby;
        if (LocalSystem)
        {
            Nearby.Add(FName(ANSI_TO_TCHAR(LocalSystem->GetName())));
            if (const auto* Environment = UStarshatterEnvironmentSubsystem::Get())
                for (StarSystem* System : Environment->GetRuntimeStarSystems())
                    if (System && System != LocalSystem && LocalSystem->HasLinkTo(System))
                        Nearby.Add(FName(ANSI_TO_TCHAR(System->GetName())));
        }

        VisibleRows->Reset();
        for (const auto& Site : *Rows)
        {
            if(*TypeFilter>=0 && int32(Site->FacilityType)!=*TypeFilter)continue;
            const bool bCurrentRegion = Region && LocalSystem &&
                Site->System.Equals(ANSI_TO_TCHAR(LocalSystem->GetName()), ESearchCase::IgnoreCase) &&
                Site->Region.Equals(ANSI_TO_TCHAR(Region->GetName()), ESearchCase::IgnoreCase);
            if (Range == 0 || (Range == 1 && bCurrentRegion) ||
                (Range == 2 && Nearby.Contains(FName(*Site->System))))
                VisibleRows->Add(Site);
        }
        View->RequestListRefresh();
        return FReply::Handled();
    };
    auto Filters = SNew(SHorizontalBox);
    const FText FilterLabels[] = {INVTEXT("SHOW ALL"), INVTEXT("CURRENT REGION"), INVTEXT("WITHIN 1 JUMP")};
    const EShipSystemIcon FilterIcons[] = {EShipSystemIcon::Gazetteer, EShipSystemIcon::Navigation, EShipSystemIcon::Jump};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(FilterLabels); ++Index)
        Filters->AddSlot().AutoWidth().Padding(0, 0, 8, 0)
        [
            SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(FilterLabels[Index]))
            .OnClicked_Lambda([ApplyRange, Index]() { return ApplyRange(Index); })
            [SNew(SShipSystemIcon).Icon(FilterIcons[Index])]
        ];

    auto TypeButtons=SNew(SHorizontalBox);
    const FText Types[]={INVTEXT("ALL"),INVTEXT("FACTORIES"),INVTEXT("REFINERIES"),INVTEXT("SHIPYARDS"),INVTEXT("STORAGE")};
    const int32 Values[]={-1,1,0,2,3};
    const EShipSystemIcon TypeIcons[]={EShipSystemIcon::Gazetteer,EShipSystemIcon::Building,EShipSystemIcon::Production,EShipSystemIcon::ShipStore,EShipSystemIcon::Cargo};
    for(int32 Index=0;Index<UE_ARRAY_COUNT(Types);++Index)
        TypeButtons->AddSlot().AutoWidth().Padding(0,0,8,0)[SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(Types[Index])).OnClicked_Lambda([TypeFilter,RangeFilter,ApplyRange,Value=Values[Index]](){*TypeFilter=Value;return ApplyRange(*RangeFilter);})[SNew(SShipSystemIcon).Icon(TypeIcons[Index])]];
    auto Browser = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(12, 8)
        [Filters]
        + SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(12,0,12,8)[TypeButtons]
        + SVerticalBox::Slot().FillHeight(0.65f).Padding(12, 0)
        [MissionUIStyle::MakeDataPane(List, FMargin(0))]
        + SVerticalBox::Slot().FillHeight(0.35f).Padding(12, 8, 12, 10)
        [
            MissionUIStyle::MakeDataPane(
            SNew(SScrollBox)
            + SScrollBox::Slot().Padding(0, 6)
            [
                SNew(SButton).Text(INVTEXT("OPEN FACTORY"))
                .Visibility_Lambda([Selected]() { return *Selected && (*Selected)->FacilityType!=ESSWProductionFacilityType::Storage ? EVisibility::Visible : EVisibility::Collapsed; })
                .OnClicked_Lambda([OpenFactory, Selected]() { OpenFactory(*Selected); return FReply::Handled(); })
            ]
            + SScrollBox::Slot().Padding(0, 6)
            [
                SNew(SRecordDetails).EventDriven(true).SelectionRevision_Lambda([Selected](){return *Selected?GetTypeHash((*Selected)->Facility):0;}).Record_Lambda([Selected, RecipeLabels, Game = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    FRecordDetails D; D.Icon=EShipSystemIcon::Production;
                    if(!*Selected){D.Title=INVTEXT("SELECT A PRODUCTION FACILITY");D.Description=INVTEXT("Choose a facility above to inspect its storage, recipe and live production status.");return D;}
                    const auto& Site=**Selected;const auto* Recipe=RecipeLabels->Find(Site.Recipe);const auto Stock=GetLiveStock(Site, Game.Get());
                    D.Title=FText::FromString(Site.Facility);D.Status=GetFacilityStatus(Site);
                    D.Subtitle=FText::Format(INVTEXT("{0} / {1} / {2}"),FText::FromString(Site.System),FText::FromString(Site.Planet),FText::FromString(Site.Region));
                    D.Fact(INVTEXT("EMPIRE"),FText::FromString(Site.Empire)).Fact(INVTEXT("FACILITY"),Site.bSurface?INVTEXT("SURFACE"):INVTEXT("ORBITAL"));
                    D.Fact(INVTEXT("TYPE"),FText::FromString(StaticEnum<ESSWProductionFacilityType>()->GetNameStringByValue(int64(Site.FacilityType))));
                    D.Fact(INVTEXT("MAX STORAGE"),FText::Format(INVTEXT("{0} T"),FText::AsNumber(Site.CapacityTonnes)));
                    D.Fact(INVTEXT("INSTALLATION"),FText::Format(INVTEXT("{0} CR + {1} CR / RUN"),FText::AsNumber(Site.InstallationFeeCredits),FText::AsNumber(Site.PerRunFeeCredits)));
                    D.Fact(INVTEXT("SERVICE PROFILE"),FText::FromName(Site.ServiceProfile)).Fact(INVTEXT("MAX BATCH"),FText::Format(INVTEXT("{0} RUNS"),FText::AsNumber(Site.MaximumPlayerRuns)));
                    D.Fact(INVTEXT("MATERIAL MODIFIER"),FText::Format(INVTEXT("{0}%"),FText::AsNumber(Site.PlayerMaterialMultiplier*100)));
                    D.Fact(INVTEXT("TIME MODIFIER"),FText::Format(INVTEXT("{0}%"),FText::AsNumber(Site.PlayerTimeMultiplier*100)));
                    int32 Running=0,Queued=0;
                    if(const auto* S=Sim::GetSim())for(const auto& J:S->ReadEconomy().Jobs)if(J.Facility==FName(*Site.Facility) || (Site.bSurface && J.Facility.ToString().EndsWith(TEXT("/")+Site.Facility)))
                    {Running+=J.State==EIndustryJobState::Running;Queued+=J.State==EIndustryJobState::Queued || J.State==EIndustryJobState::Blocked;}
                    D.Fact(INVTEXT("LIVE LANES"),FText::Format(INVTEXT("{0} / {1} RUNNING"),FText::AsNumber(Running),FText::AsNumber(Site.ProductionLanes)),INVTEXT("Running jobs from SSW's current simulation; capacity is authored by the facility."));
                    D.Fact(INVTEXT("QUEUED JOBS"),FText::AsNumber(Queued),INVTEXT("Waiting jobs do not reserve a running lane or consume materials until they start."));
                    TArray<FText> Activities;for(FName Activity:Site.AllowedActivities)Activities.Add(FText::FromName(Activity));D.Section(INVTEXT("PERMITTED ACTIVITIES"),FText::Join(INVTEXT(" / "),Activities));
                    if(const auto* NativeRecipe=SSWProductionCatalog::Recipes().Find(Site.Recipe))ModifierProvenance::Industry(D,*NativeRecipe,Site);
                    if(Recipe){D.Fact(INVTEXT("BATCH TIME"),Recipe->ProcessingTime);D.Section(INVTEXT("REQUIRED INPUT / BATCH"),Recipe->Minerals);D.Section(INVTEXT("FINISHED OUTPUT / BATCH"),Recipe->Product);}
                    else if(Site.FacilityType==ESSWProductionFacilityType::Storage)
                    {
                        D.Fact(INVTEXT("STORAGE TYPE"),FText::FromString(Site.StorageRole));
                        TArray<FString> Allowed;for(FName Item:Site.AllowedItems)Allowed.Add(Item.ToString().ToUpper());
                        D.Section(INVTEXT("ACCEPTED CARGO"),FText::FromString(Allowed.IsEmpty()?TEXT("GENERAL CARGO"):FString::Join(Allowed,TEXT(", "))));
                        if(auto* Simulation=Sim::GetSim())
                        {
                            const auto& Economy=Simulation->ReadEconomy();const FName Key=FEconomyRuntime::Warehouse(Site.System,Site.Facility,TEXT("Stock"));
                            if(const auto* Inventory=Economy.Inventories.Find(Key))
                            {
                                D.Status=Inventory->bOperational?INVTEXT("STORAGE AVAILABLE"):INVTEXT("OFFLINE");
                                D.Fact(INVTEXT("USED STORAGE"),FText::Format(INVTEXT("{0} T"),FText::AsNumber(FEconomyLedger::Used(*Inventory))));
                                TArray<FString> Contents;for(const auto& Item:Inventory->Items)if(Item.Quantity>0)Contents.Add(FString::Printf(TEXT("%s: %.2f"),*Item.Type.ToString(),Item.Quantity));
                                D.Section(INVTEXT("CONTENTS"),FText::FromString(Contents.IsEmpty()?TEXT("EMPTY"):FString::Join(Contents,TEXT("\n"))));
                            }
                        }
                    }
                    else D.Section(INVTEXT("RECIPE"),INVTEXT("No recipe assigned."));return D;
                })
            ]
            )
        ];
    const auto FactoryColumn = [Selected](const FText& Header, TAttribute<FText> Body)
    {
        return SNew(SBorder).Padding(14).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(MissionUIStyle::PanelBG.CopyWithNewOpacity(1.0f))
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
                [SNew(STextBlock).Text(Header).Font(MissionUIStyle::GetRowFont(16))]
                + SVerticalBox::Slot().FillHeight(1)
                [SNew(SScrollBox) + SScrollBox::Slot()
                    [SNew(SChangeDrivenText).Text(Body).Font(MissionUIStyle::GetRowFont(14)).SelectionRevision_Lambda([Selected](){return *Selected?GetTypeHash((*Selected)->Facility):0;})]]
            ];
    };
    auto Factory = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(12, 10)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 16, 0)
            [
                SNew(SButton).Text(INVTEXT("FACILITIES"))
                .OnClicked_Lambda([WeakScreens = TWeakPtr<SWidgetSwitcher>(Screens)]()
                {
                    if (const auto View = WeakScreens.Pin()) View->SetActiveWidgetIndex(0);
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [
                SNew(STextBlock).Font(MissionUIStyle::GetRowFont(18))
                .Text_Lambda([Selected]() { return *Selected ? FText::FromString((*Selected)->Facility).ToUpper() : FText::GetEmpty(); })
            ]
        ]
        + SVerticalBox::Slot().FillHeight(1).Padding(12, 0, 12, 12)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(2).Padding(0, 0, 8, 0)
            [
                FactoryColumn(INVTEXT("BLUEPRINT / MATERIALS"), TAttribute<FText>::CreateLambda([Selected, RecipeLabels, Game = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    if (!*Selected) return FText::GetEmpty();
                    const auto* Recipe = RecipeLabels->Find((*Selected)->Recipe);
                    if (!Recipe) return INVTEXT("NO BLUEPRINT ASSIGNED");
                    const auto Stock = GetLiveStock(**Selected, Game.Get());
                    return FText::Format(INVTEXT("{0}\n\nINPUT PER BATCH\n{1}\n\nAVAILABLE INPUT\n{2}"),
                        FText::FromName((*Selected)->Recipe), Recipe->Minerals,
                        Stock ? FText::Format(INVTEXT("{0} t"), FText::AsNumber(Stock->GetTonnes(TEXT("Ore Storage"))))
                              : INVTEXT("NO LIVE INVENTORY"));
                }))
            ]
            + SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 8, 0)
            [
                FactoryColumn(INVTEXT("OUTPUT"), TAttribute<FText>::CreateLambda([Selected, RecipeLabels, Game = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    if (!*Selected) return FText::GetEmpty();
                    const auto* Recipe = RecipeLabels->Find((*Selected)->Recipe);
                    if (!Recipe) return INVTEXT("NO PRODUCT ASSIGNED");
                    return FText::Format(INVTEXT("{0}\n\nBATCH TIME\n{1}"), Recipe->Product, Recipe->ProcessingTime);
                }))
            ]
            + SHorizontalBox::Slot().FillWidth(1)
            [
                FactoryColumn(INVTEXT("ACTIVE JOBS"), TAttribute<FText>::CreateLambda([Selected, Game = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    if (!*Selected) return FText::GetEmpty();
                    const auto Stock = GetLiveStock(**Selected, Game.Get());
                    if (!Stock || Stock->RemainingSeconds <= 0) return GetProductionStatus(Stock ? &Stock.GetValue() : nullptr);
                    return FText::Format(INVTEXT("BATCH RUNNING\n\n{0} S ALLOCATED\nCOMPLETION IS AUTOMATIC"),
                        FText::AsNumber(FMath::CeilToInt(Stock->RemainingSeconds)));
                }))
            ]
        ];
    Screens->AddSlot()[Browser];
    Screens->AddSlot()[Factory];
    BlueprintBrowser = CreateWidget<UBlueprintsDlg>(GetOwningPlayer());
    Screens->AddSlot()[BlueprintBrowser ? BlueprintBrowser->TakeWidget() : SNullWidget::NullWidget];
    Screens->AddSlot()[MakePlayerIndustryJobsPanel(GetGameInstance())];
    Screens->AddSlot()[MakeNpcFreightPanel(GetGameInstance())];
    CargoBrowser = CreateWidget<UCargoManifestDlg>(GetOwningPlayer());
    Screens->AddSlot()[CargoBrowser ? CargoBrowser->TakeWidget() : SNullWidget::NullWidget];
    Screens->AddSlot()[MakeEconomyStockPanel(GetGameInstance(), true)];
    Screens->AddSlot()[MakeEconomyStockPanel(GetGameInstance(), false)];
    const auto HasEconomyDisplayData = [Game = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
    {
        auto* Instance = Game.Get();
        const auto* Service = Instance ? Instance->GetSubsystem<UEconomyServiceSubsystem>() : nullptr;
        return Service && Service->HasCachedProjection();
    };
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Production — Production facilities")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]() { if (auto View=Weak.Pin()) View->SetActiveWidgetIndex(0); return FReply::Handled(); }) [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Production)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Cargo — Cargo manifest")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]() { if (auto View=Weak.Pin()) View->SetActiveWidgetIndex(5); return FReply::Handled(); }) [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Cargo)]]
            + SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("NPC blueprint catalogue and your blueprint library")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]() { if (auto View=Weak.Pin(); View && View->GetNumWidgets()>2) View->SetActiveWidgetIndex(2); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Reference)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Your manufacturing jobs, progress and cancellation")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]() { if(auto View=Weak.Pin())View->SetActiveWidgetIndex(3);return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::MissionPackage)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).IsEnabled_Lambda(HasEconomyDisplayData).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Transport — Read-only NPC transport across all systems")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]() { if(auto View=Weak.Pin())View->SetActiveWidgetIndex(4);return FReply::Handled(); }) [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Transport)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("NPC Mining — Regional crews and ore reserves")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]()
                { if (auto View = Weak.Pin()) View->SetActiveWidgetIndex(6); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Mineral)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0,0,0)
            [SNew(SButton).IsEnabled_Lambda(HasEconomyDisplayData).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Warehouses — Stored cargo and capacity")))
                .OnClicked_Lambda([Weak=TWeakPtr<SWidgetSwitcher>(Screens)]()
                { if (auto View = Weak.Pin()) View->SetActiveWidgetIndex(7); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Building)]]]
        + SVerticalBox::Slot().FillHeight(1)[Screens];
}


void UProductionDlg::ShowBlueprints()
{
    if(auto Pages=ProductionPages.Pin();Pages && Pages->GetNumWidgets()>2)Pages->SetActiveWidgetIndex(2);
}

void UProductionDlg::ShowCargo()
{
    if (const auto Pages = ProductionPages.Pin(); Pages && Pages->GetNumWidgets() > 5)
        Pages->SetActiveWidgetIndex(5);
}

bool UProductionDlg::IsShowingCargo() const
{
    const auto Pages = ProductionPages.Pin();
    return Pages && Pages->GetActiveWidgetIndex() == 5;
}
