#include "CargoManifestDlg.h"
#include "ChangeDrivenPanel.h"
#include "RecordDetails.h"
#include "StationServices.h"
#include "Algo/AllOf.h"
#include "MissionUIStyle.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipRefueling.h"
#include "ShipSystemIcon.h"
#include "Sim.h"
#include "CargoCatalogSubsystem.h"
#include "Engine/GameInstance.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    Ship* CargoShip()
    {
        Sim* Simulation = Sim::GetSim();
        Ship* Pilot = Simulation ? Simulation->GetPlayerShip() : nullptr;
        return Pilot && !Pilot->IsDead() ? Pilot : nullptr;
    }

    using FCargoItem = TSharedPtr<FS_Cargo>;

    class SCargoRow : public SMultiColumnTableRow<FCargoItem>
    {
    public:
        SLATE_BEGIN_ARGS(SCargoRow) {}
            SLATE_ARGUMENT(FCargoItem, Item)
        SLATE_END_ARGS()

        void Construct(const FArguments& Args, const TSharedRef<STableViewBase>& Owner)
        {
            Item = Args._Item;
            SMultiColumnTableRow<FCargoItem>::Construct(FSuperRowType::FArguments().Style(&MissionUIStyle::FlightTableRowStyle()), Owner);
        }

        TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
        {
            if (Column == "Name")
                return SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(4,2)[SNew(SShipSystemIcon).Icon(SShipSystemIcon::ForCatalogImage(Item->Image))]
                    + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12)).Text(FText::FromString(Item->DisplayName).ToUpper())];
            if (Column == "Illicit")
                return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
                    .ToolTip(MissionUIStyle::MakeToolTip(Item->bIllicit ? INVTEXT("Illicit cargo") : INVTEXT("Legal cargo")))
                    [SNew(SCheckBox).IsFocusable(false).Visibility(EVisibility::HitTestInvisible)
                        .IsChecked(Item->bIllicit ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)];

            FText Text;
            if (Column == "Name") Text = FText::FromString(Item->DisplayName);
            else if (Column == "Type") Text = StaticEnum<ECargoType>()->GetDisplayNameTextByValue(int64(Item->Type));
            else if (Column == "Size")
                Text = Item->Size > 0 ? FText::Format(INVTEXT("{0} t"), FText::AsNumber(Item->Size)) : INVTEXT("-");
            else if (Column == "Quantity") Text = FText::AsNumber(Item->Quantity);
            else if (Column == "Rarity") Text = StaticEnum<ESSWAsteroidRarity>()->GetDisplayNameTextByValue(int64(Item->Rarity));
            else if (Column == "Unit") Text = FText::FromString(Item->Unit);
            else
            {
                const double Credits = Column == "Value" ? Item->Value : Item->TotalValue;
                Text = Credits >= 0 ? FText::Format(INVTEXT("{0} cr"), FText::AsNumber(Credits)) : INVTEXT("-");
            }
            return SNew(STextBlock).Margin(FMargin(6, 4)).Font(MissionUIStyle::GetRowFont(12)).Text(Text.ToUpper());
        }

    private:
        FCargoItem Item;
    };

    struct FCargoTable
    {
        TArray<FCargoItem> Rows;
        TWeakPtr<SListView<FCargoItem>> List;
        TWeakObjectPtr<UCargoCatalogSubsystem> Catalog;
        FName SortColumn = "Name";
        EColumnSortMode::Type SortMode = EColumnSortMode::Ascending;
        const Ship* LastShip = nullptr;
        FString Compartment;
        FText ServiceMessage;
        TWeakObjectPtr<UGameInstance> Instance;
        FString SelectedName;
        FText Inspection;

        FReply Inspect()
        {
            Inspection = INVTEXT("Cargo or contract no longer available.");
            Ship* Craft = CargoShip();
            if (!Craft || SelectedName.IsEmpty()) return FReply::Handled();
            const auto& State = Sim::GetSim()->ReadEconomy();
            const FName Item(*SelectedName);
            const FName Hold = Craft->GetCargoInventoryKey();
            const FName Source = Compartment.IsEmpty() ? Hold : FStationServices::Inventory(*Compartment);
            if (FEconomyLedger::Quantity(State, Source, Item) <= 0) return FReply::Handled();
            if (SelectedName.StartsWith(TEXT("Courier/")))
            {
                const FName Id(*SelectedName.Mid(8));
                const auto* Contract = State.Contracts.Find(Id);
                if (Source == Hold && Contract && Contract->State == EContractState::InProgress &&
                    Contract->Acceptor == Sim::TrainingContractPilot && Contract->Terms.Type == ESSWContractType::Courier)
                {
                    const auto& T = Contract->Terms;
                    Inspection = FText::Format(INVTEXT("{0}  |  In progress  |  {1} to {2}  |  Reward {3} CR  |  Collateral {4} CR  |  Due {5} UTC"),
                        FText::FromString(T.Title), FText::FromName(T.PickupStationId), FText::FromName(T.DestinationStationId),
                        FText::AsNumber(T.RewardCredits), FText::AsNumber(T.CollateralCredits), FText::FromString(Contract->DeliverBy.ToIso8601()));
                }
                return FReply::Handled();
            }
            TSet<FName> Local;
            if (FStationServices::IsDocked())
                for (const TCHAR* Bin : {TEXT("Player Storage"), TEXT("Player Input"), TEXT("Player Output")})
                    Local.Add(FStationServices::Inventory(Bin));
            double Aboard = 0., Dock = 0., Other = 0.;
            for (const auto& Pair : State.Inventories)
            {
                if (Pair.Value.Owner != FEconomyLedger::Pilot()) continue;
                const double Amount = FEconomyLedger::Quantity(State, Pair.Key, Item);
                if (Pair.Key == Hold) Aboard += Amount;
                else if (Local.Contains(Pair.Key)) Dock += Amount;
                else Other += Amount;
            }
            Inspection = FText::Format(INVTEXT("Personal inventory  |  Aboard {0}  |  Current dock {1}  |  Elsewhere {2}"),
                FText::AsNumber(Aboard), FText::AsNumber(Dock), FText::AsNumber(Other));
            return FReply::Handled();
        }
        double Quantity=1,Maximum=0,InputMaximum=0;

        void UpdateLimits()
        {
            Maximum=InputMaximum=0;
            auto View=List.Pin();const auto Selected=View?View->GetSelectedItems():TArray<FCargoItem>{};
            if(Selected.IsEmpty())return;
            FText Reason;const FName Item(*Selected[0]->Name);
            Maximum=FStationServices::CargoTransferLimit(Instance.Get(),Item,Compartment.IsEmpty(),Compartment.IsEmpty()?TEXT("Player Storage"):*Compartment,Reason);
            if(Compartment.IsEmpty())InputMaximum=FStationServices::CargoTransferLimit(Instance.Get(),Item,true,TEXT("Player Input"),Reason);
        }

        void Sort()
        {
            Rows.StableSort([this](const FCargoItem& A, const FCargoItem& B)
            {
                if (SortMode == EColumnSortMode::Descending) return Less(*B, *A);
                return Less(*A, *B);
            });
            if (auto View = List.Pin()) View->RequestListRefresh();
        }

        bool Less(const FS_Cargo& A, const FS_Cargo& B) const
        {
            if (SortColumn == "Type") return A.Type < B.Type;
            if (SortColumn == "Size") return A.Size < B.Size;
            if (SortColumn == "Quantity") return A.Quantity < B.Quantity;
            if (SortColumn == "Rarity") return A.Rarity < B.Rarity;
            if (SortColumn == "Illicit") return A.bIllicit < B.bIllicit;
            if (SortColumn == "Unit") return A.Unit.Compare(B.Unit, ESearchCase::IgnoreCase) < 0;
            if (SortColumn == "Value") return A.Value < B.Value;
            if (SortColumn == "TotalValue") return A.TotalValue < B.TotalValue;
            return A.DisplayName.Compare(B.DisplayName, ESearchCase::IgnoreCase) < 0;
        }

        void Refresh()
        {
            Inspection = FText::GetEmpty();
            UpdateLimits();
            const Ship* Pilot = CargoShip();
            TArray<FS_Cargo> Current;
            if (auto* Craft = CargoShip())
            {
                Craft->SyncCargoInventory();
                const auto& State = Sim::GetSim()->ReadEconomy();
                const FName Key = Compartment.IsEmpty() ? Craft->GetCargoInventoryKey() : FStationServices::Inventory(*Compartment);
                if (const auto* Inventory = State.Inventories.Find(Key))
                    for (const auto& Stack : Inventory->Items)
                    {
                        if (Stack.Quantity <= 0) continue;
                        FS_Cargo Row; Row.Name = Stack.Type.ToString(); Row.DisplayName = Row.Name;
                        Row.Size = Stack.UnitTonnes; Row.Quantity = Stack.Quantity;
                        if (Catalog.IsValid()) if(const auto* Definition=Catalog->FindCargoByKey(Stack.Type))
                        {Row.DisplayName=Definition->DisplayName;Row.Type=Definition->Type;Row.Unit=Definition->Unit;Row.Value=Definition->Value;Row.Rarity=Definition->Rarity;Row.bIllicit=Definition->bIllicit;Row.Image=Definition->Image;}
                        if (Row.Name.StartsWith(TEXT("Courier/"))) { Row.DisplayName = TEXT("Sealed Courier Package"); Row.Unit = TEXT("crate"); }
                        Row.UpdateTotalValue(); Current.Add(MoveTemp(Row));
                    }
            }

            // Passenger berths remain separate from mass-based inventories.
            if (Pilot && Catalog.IsValid())
                if (const auto* Load = Pilot->GetCargoManifest().GetPtrOrNull(); Load && Load->bPassengers)
                {
                    FS_Cargo Passengers;
                    if (Catalog->DescribeCargo(*Pilot, Passengers))
                    { Passengers.Image = TEXT("Passengers"); Current.Add(MoveTemp(Passengers)); }
                }

            if (LastShip == Pilot && Current.Num() == Rows.Num() &&
                Algo::AllOf(Current, [this](const FS_Cargo& Item)
                {
                    return Rows.ContainsByPredicate([&Item](const FCargoItem& Row)
                    {
                        return Item.Name == Row->Name && Item.DisplayName == Row->DisplayName &&
                            Item.Unit == Row->Unit && Item.Rarity == Row->Rarity && Item.Type == Row->Type &&
                            Item.Size == Row->Size && Item.Quantity == Row->Quantity &&
                            Item.Value == Row->Value && Item.bIllicit == Row->bIllicit;
                    });
                }))
                return;

            auto View = List.Pin();
            const auto Previous = View && LastShip == Pilot ? View->GetSelectedItems() : TArray<FCargoItem>{};
            if (View) View->ClearSelection();
            LastShip = Pilot;
            Rows.Reset();
            for (auto& Item : Current)
                Rows.Add(MakeShared<FS_Cargo>(MoveTemp(Item)));
            Sort();
            if (!Previous.IsEmpty())
                if (const auto* Match = Rows.FindByPredicate([&Previous](const FCargoItem& Item)
                    { return Item->Name == Previous[0]->Name; }))
                    View->SetSelection(*Match);
            UpdateLimits();
        }
    };

}

TSharedRef<SWidget> UCargoManifestDlg::RebuildWidget()
{
    const auto Table = MakeShared<FCargoTable>();
    Table->Instance=GetGameInstance();
    if (UGameInstance* Instance = GetGameInstance())
        Table->Catalog = Instance->GetSubsystem<UCargoCatalogSubsystem>();
    auto Header = SNew(SHeaderRow);
    const auto AddColumn = [Header, Table](FName Id, const FText& Label, float Width)
    {
        Header->AddColumn(SHeaderRow::Column(Id).DefaultLabel(Label.ToUpper()).FillWidth(Width)
            .SortMode_Lambda([Table, Id]()
            {
                return Table->SortColumn == Id ? Table->SortMode : EColumnSortMode::None;
            })
            .OnSort_Lambda([Table](EColumnSortPriority::Type, const FName& Column, EColumnSortMode::Type Mode)
            {
                Table->SortColumn = Column;
                Table->SortMode = Mode;
                Table->Sort();
            })
            [SNew(STextBlock).Font(MissionUIStyle::GetRowFont(12)).Text(Label.ToUpper())]);
    };
    AddColumn("Name", INVTEXT("Name"), 2.f);
    AddColumn("Type", INVTEXT("Type"), 1.4f);
    AddColumn("Size", INVTEXT("Size"), 1.f);
    AddColumn("Quantity", INVTEXT("Quantity"), 1.f);
    AddColumn("Rarity", INVTEXT("RARITY"), 1.1f);
    AddColumn("Illicit", INVTEXT("ILLICIT"), 0.8f);
    AddColumn("Unit", INVTEXT("Unit"), 1.f);
    AddColumn("Value", INVTEXT("Unit value"), 1.f);
    AddColumn("TotalValue", INVTEXT("Total value"), 1.f);
    auto List = SNew(SListView<FCargoItem>).ListItemsSource(&Table->Rows).HeaderRow(Header)
        .SelectionMode(ESelectionMode::Single)
        .OnSelectionChanged_Lambda([Table](FCargoItem Item,ESelectInfo::Type)
        {
            if(Item && Table->SelectedName!=Item->Name)
            {Table->Inspection=FText::GetEmpty();Table->SelectedName=Item->Name;Table->Quantity=FMath::Min(1.0,Item->Quantity);}
            Table->UpdateLimits();
        })
        .OnGenerateRow_Lambda([Table](FCargoItem Item, const TSharedRef<STableViewBase>& Owner)
            -> TSharedRef<ITableRow>
        {
            return SNew(SCargoRow, Owner).Item(Item);
        });
    Table->List = List;
    Table->Refresh();
    const auto Font = MissionUIStyle::GetRowFont(13);
    return SNew(SChangeDrivenPanel).Domains(ESimDataDomain::Inventory).Inventory_Lambda([](){const auto* Ship=CargoShip();return Ship?Ship->GetCargoInventoryKey():NAME_None;}).OnChanged_Lambda([Table](){Table->Refresh();})[SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(20, 18, 20, 8)
        [
            SNew(STextBlock).Font(MissionUIStyle::GetHeaderFont(20))
            .Text_Lambda([]()
            {
                const Ship* Pilot = CargoShip();
                return Pilot ? FText::FromString(UTF8_TO_TCHAR(Pilot->GetName())).ToUpper() : INVTEXT("NO CRAFT AVAILABLE");
            })
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(20, 0, 20, 18)
        [
            SNew(STextBlock).Font(Font)
            .Text_Lambda([]()
            {
                const Ship* Pilot = CargoShip();
                if (!Pilot || !Pilot->Design()) return FText::GetEmpty();
                const auto& Capacity = Pilot->Design()->CargoCapacity;
                const FText Mass = FText::Format(INVTEXT("CARGO  {0} / {1} t"), FText::AsNumber(Pilot->GetCargoUsedTonnes()),
                    FText::AsNumber(Capacity.Tonnes));
                return Capacity.PassengerBerths > 0
                    ? FText::Format(INVTEXT("{0}    PASSENGER BERTHS  {1}"), Mass, FText::AsNumber(Capacity.PassengerBerths))
                    : Mass;
            })
        ]
        + SVerticalBox::Slot().FillHeight(1).Padding(20, 0)
        [MissionUIStyle::MakeDataPane(List, FMargin(0))]
        + SVerticalBox::Slot().AutoHeight().Padding(20,8)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth()
            [SNew(SButton).Text_Lambda([Table]() { return Table->SelectedName.StartsWith(TEXT("Courier/")) ?
                INVTEXT("View contract") : INVTEXT("Check stock"); })
                .IsEnabled_Lambda([Table]() { return !Table->SelectedName.IsEmpty(); })
                .OnClicked_Lambda([Table]() { return Table->Inspect(); })]
            + SHorizontalBox::Slot().FillWidth(1).Padding(8,0)
            [SNew(STextBlock).AutoWrapText(true).Font(Font).Text_Lambda([Table]() { return Table->Inspection; })]]
        + SVerticalBox::Slot().AutoHeight().Padding(20,4)
        [SNew(SBox).MaxDesiredHeight(190)[MissionUIStyle::MakeDataPane(SNew(SScrollBox)+SScrollBox::Slot()
            [SNew(SRecordDetails).EventDriven(true).SelectionRevision_Lambda([Table](){return GetTypeHash(Table->SelectedName);}).Record_Lambda([Table]() {
                FRecordDetails D;D.Icon=EShipSystemIcon::Cargo;
                const FCargoItem* Found=Table->Rows.FindByPredicate([Table](const FCargoItem& Row){return Row && Row->Name==Table->SelectedName;});
                if(!Found){D.Title=INVTEXT("SELECT CARGO");D.Description=INVTEXT("Select an entry to inspect its quantity, mass and value.");return D;}
                const auto& Row=**Found;D.Title=FText::FromString(Row.DisplayName.IsEmpty()?Row.Name:Row.DisplayName);D.Icon=SShipSystemIcon::ForCatalogImage(Row.Image);D.Status=Row.bIllicit?INVTEXT("ILLICIT"):INVTEXT("LEGAL");
                if(Table->Catalog.IsValid())if(const auto* Entry=Table->Catalog->FindCargo(Row.Name,Row.Unit))D.Description=FText::FromString(Entry->Description);
                D.Fact(INVTEXT("QUANTITY"),FText::Format(INVTEXT("{0} {1}"),FText::AsNumber(Row.Quantity),FText::FromString(Row.Unit)));
                D.Fact(INVTEXT("TOTAL MASS"),FText::Format(INVTEXT("{0} T"),FText::AsNumber(Row.Size*Row.Quantity)));
                D.Fact(INVTEXT("UNIT VALUE"),Row.Value>=0?FText::Format(INVTEXT("{0} CR"),FText::AsNumber(Row.Value)):INVTEXT("UNQUOTED"));
                D.Fact(INVTEXT("TOTAL VALUE"),Row.TotalValue>=0?FText::Format(INVTEXT("{0} CR"),FText::AsNumber(Row.TotalValue)):INVTEXT("UNQUOTED"));return D;
            })])]]
        + SVerticalBox::Slot().AutoHeight().Padding(20, 4)
        [
            SNew(STextBlock).Font(Font)
            .Visibility_Lambda([Table]() { return Table->Rows.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
            .Text(INVTEXT("CARGO HOLD EMPTY"))
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(20,8,20,0)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0,0,10,0)
            [SNew(STextBlock).Font(Font).Text(INVTEXT("QUANTITY"))]
            + SHorizontalBox::Slot().AutoWidth()
            [SNew(SBox).WidthOverride(130)[SNew(SSpinBox<double>).MinValue(.001).MaxValue(1.e12)
                .MinFractionalDigits(0).MaxFractionalDigits(3).Delta(.1)
                .Value_Lambda([Table](){return Table->Quantity;})
                .OnValueChanged_Lambda([Table](double Value){Table->Quantity=Value;})
                .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Quantity to transfer. Finished goods require whole units; tonnes may be fractional.")))]]
            + SHorizontalBox::Slot().AutoWidth().Padding(6,0)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Use the maximum transferable quantity")))
                .IsEnabled_Lambda([Table](){return Table->Maximum>UE_SMALL_NUMBER;})
                .OnClicked_Lambda([Table](){Table->Quantity=Table->Maximum;return FReply::Handled();})[SNew(SShipSystemIcon).Icon(EShipSystemIcon::Up)]]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
            [SNew(STextBlock).Font(Font).Text_Lambda([Table](){return FText::Format(INVTEXT("MAXIMUM  {0}"),FText::AsNumber(Table->Maximum));})]]
        + SVerticalBox::Slot().AutoHeight().Padding(20,8)
        [SNew(STextBlock).Font(Font).AutoWrapText(true).Text_Lambda([Table]() { return Table->ServiceMessage; })]
        + SVerticalBox::Slot().AutoHeight().Padding(20,0,20,8)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).Text(INVTEXT("Refuel"))
                .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Refuel at the deck or connect to a friendly tanker.")))
                .OnClicked_Lambda([Table, WeakInstance = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    Table->ServiceMessage = ShipRefueling::Request(WeakInstance.Get(), false);
                    Table->Refresh();
                    return FReply::Handled();
                })]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).Text(INVTEXT("Replenish Orion aviation fuel"))
                .ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Transfer IM1906 propellant into Orion's flight-deck reserve.")))
                .OnClicked_Lambda([Table, WeakInstance = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    Table->ServiceMessage = ShipRefueling::Request(WeakInstance.Get(), true);
                    Table->Refresh();
                    return FReply::Handled();
                })]]
        + SVerticalBox::Slot().AutoHeight().Padding(20)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Ship cargo")))
                .OnClicked_Lambda([Table]() { Table->Compartment.Empty(); Table->Refresh(); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Cargo)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Local station storage"))) .IsEnabled_Lambda([](){return FStationServices::IsDocked();})
                .OnClicked_Lambda([Table]() { Table->Compartment = TEXT("Player Storage"); Table->Refresh(); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Hangar)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Facility input inventory"))) .IsEnabled_Lambda([](){return FStationServices::HasIndustry();})
                .OnClicked_Lambda([Table]() { Table->Compartment = TEXT("Player Input"); Table->Refresh(); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Production)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Collect completed facility output"))) .IsEnabled_Lambda([](){return FStationServices::HasIndustry();})
                .OnClicked_Lambda([Table]() { Table->Compartment = TEXT("Player Output"); Table->Refresh(); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Accept)]]
            + SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(8,0)
            [SNew(STextBlock).Font(Font).Text_Lambda([Table]() { return FText::FromString(Table->Compartment.IsEmpty() ? TEXT("SHIP CARGO") : Table->Compartment.ToUpper()); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Transfer selected cargo: ship to local storage, or selected station inventory to ship")))
                .IsEnabled_Lambda([Table](){return FStationServices::IsDocked() && Table->Quantity>0 && Table->Quantity<=Table->Maximum+1.e-9;})
                .OnClicked_Lambda([Table, WeakInstance = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    if (auto View = Table->List.Pin(); View && !View->GetSelectedItems().IsEmpty())
                        FStationServices::RequestCargoTransfer(WeakInstance.Get(), FName(*View->GetSelectedItems()[0]->Name), Table->Compartment.IsEmpty(),
                            Table->Compartment.IsEmpty() ? TEXT("Player Storage") : Table->Compartment, Table->Quantity,
                            [WeakTable=TWeakPtr<FCargoTable>(Table)](bool,const FText& Why,FGuid){if(auto T=WeakTable.Pin()){T->ServiceMessage=Why;T->Refresh();}},Table->ServiceMessage);
                    Table->Refresh(); return FReply::Handled();
                })[SNew(SShipSystemIcon).Icon(EShipSystemIcon::Replace)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(INVTEXT("Supply selected ship cargo to this facility input inventory")))
                .IsEnabled_Lambda([Table](){return Table->Compartment.IsEmpty() && FStationServices::HasIndustry() && Table->Quantity>0 && Table->Quantity<=Table->InputMaximum+1.e-9;})
                .OnClicked_Lambda([Table, WeakInstance = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                {
                    if (auto View = Table->List.Pin(); View && !View->GetSelectedItems().IsEmpty())
                        FStationServices::RequestCargoTransfer(WeakInstance.Get(), FName(*View->GetSelectedItems()[0]->Name), true, TEXT("Player Input"), Table->Quantity,
                            [WeakTable=TWeakPtr<FCargoTable>(Table)](bool,const FText& Why,FGuid){if(auto T=WeakTable.Pin()){T->ServiceMessage=Why;T->Refresh();}},Table->ServiceMessage);
                    Table->Refresh(); return FReply::Handled();
                })[SNew(SShipSystemIcon).Icon(EShipSystemIcon::Production)]]
            + SHorizontalBox::Slot().AutoWidth().Padding(2)
            [SNew(SButton).ToolTip(MissionUIStyle::MakeToolTip(TAttribute<FText>::CreateLambda([](){return FText::Format(INVTEXT("Full repair: {0} credits. Restores hull and installed components while docked."), FText::AsNumber(FStationServices::FullRepairCost()));})))
                .IsEnabled_Lambda([](){return FStationServices::FullRepairCost() > 0;})
                .OnClicked_Lambda([Table, WeakInstance = TWeakObjectPtr<UGameInstance>(GetGameInstance())]()
                { FStationServices::RequestRepair(WeakInstance.Get(),[WeakTable=TWeakPtr<FCargoTable>(Table)](bool,const FText& Why,FGuid){if(auto T=WeakTable.Pin()){T->ServiceMessage=Why;T->Refresh();}},Table->ServiceMessage); return FReply::Handled(); })
                [SNew(SShipSystemIcon).Icon(EShipSystemIcon::Repair)]]
        ]];
}
