#include "FleetOperationsDlg.h"

#include "Campaign.h"
#include "CampaignFleet.h"
#include "CampaignFleetTransit.h"
#include "EconomyRuntime.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "FleetRepairSubsystem.h"
#include "FlightDeck.h"
#include "FlightOpsAccessRules.h"
#include "Instruction.h"
#include "MissionUIStyle.h"
#include "QuantumDrive.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "RepairAI.h"
#include "Ship.h"
#include "Sim.h"
#include "SimElement.h"
#include "SSWGameInstance.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "TaskforceDlg.h"
#include "TimerSubsystem.h"
#include "WeaponGroup.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
Ship* FleetPlayer()
{
    Sim* Simulation = Sim::GetSim();
    return Simulation ? Simulation->GetPlayerShip() : nullptr;
}

TArray<Ship*> CommandedGroup(Ship& Carrier)
{
    TArray<Ship*> Ships = CampaignFleetTransit::Group(Carrier);
    SimElement* Commander = Carrier.GetElement();
    Ships.RemoveAll([&](Ship* Member)
    {
        return Member != &Carrier && (!Commander || !Member->GetElement() || !Commander->CanCommand(Member->GetElement()));
    });
    return Ships;
}

const FGalaxyTrafficJourney* RepairFreight(const Ship& Commander, const Ship& Freighter, UGameInstance* Instance)
{
    Campaign* Story = Campaign::GetCampaign();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Story || !Players || !Players->HasLoaded() || !Freighter.GetHullId().IsValid())
        return nullptr;

    const auto& Info = Players->GetPlayerInfo();
    return Info.Traffic.Journeys.FindByPredicate([&](const auto& Journey)
    {
        if (Journey.HullId != Freighter.GetHullId() || !Journey.IsCargo() || Journey.IsFinished() || Journey.bReturning)
            return false;
        const auto* Depot = Info.Economy.Inventories.Find(Journey.DestinationInventory);
        return Depot && Journey.DestinationInventory ==
            RepairAI::Depot(Story->GetPersistentFleet(), Commander.GetIFF(), Depot->System);
    });
}

Ship* TargetedConvoy(Ship& Commander, UGameInstance* Instance)
{
    SimObject* Target = Commander.GetTarget();
    auto* Freighter = Target && Target->GetType() == ESimObject::SHIP ? static_cast<Ship*>(Target) : nullptr;
    if (!Freighter || Freighter == &Commander || Freighter->GetClassification() != CLASSIFICATION::FREIGHTER ||
        Freighter->GetRegion() != Commander.GetRegion())
        return nullptr;
    if (Freighter->GetIFF() == Commander.GetIFF())
        return Freighter;
    return Freighter->GetIFF() == 0 && RepairFreight(Commander, *Freighter, Instance) ? Freighter : nullptr;
}

bool ReflectsOrder(const Ship& Member, RadioMessageAction Action, const Ship* Target)
{
    Instruction* Current = Member.GetRadioOrders();
    if (!Current)
        return false;

    switch (Action)
    {
    case RadioMessageAction::GO_DIAMOND: return Current->GetFormation() == INSTRUCTION_FORMATION::DIAMOND;
    case RadioMessageAction::GO_SPREAD: return Current->GetFormation() == INSTRUCTION_FORMATION::SPREAD;
    case RadioMessageAction::GO_BOX: return Current->GetFormation() == INSTRUCTION_FORMATION::BOX;
    case RadioMessageAction::GO_TRAIL: return Current->GetFormation() == INSTRUCTION_FORMATION::TRAIL;
    case RadioMessageAction::RESUME_MISSION: return Current->GetRadioAction() == RadioMessageAction::NONE;
    case RadioMessageAction::ESCORT: return Current->GetRadioAction() == Action && Current->GetTarget() == Target;
    default: return Current->GetRadioAction() == Action;
    }
}
}

bool UFleetOperationsDlg::CanIssueOrders() const
{
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    return GetWorld() && !GetWorld()->IsPaused() && Simulation && Simulation->HasSimulationAuthority()
        && FlightOpsAccessRules::CanCommand(Player, Player);
}

TSharedRef<SWidget> UFleetOperationsDlg::RebuildWidget()
{
    UClass* TaskforceClass = UTaskforceDlg::StaticClass();
    if (UGameInstance* Instance = GetGameInstance())
        if (auto* Registry = Instance->GetSubsystem<UStarshatterAssetRegistrySubsystem>())
            if (UClass* Registered = Registry->GetWidgetClass(TEXT("UI.TaskforcePopupClass")).Get();
                Registered && Registered->IsChildOf(TaskforceClass) && !Registered->HasAnyClassFlags(CLASS_Abstract))
                TaskforceClass = Registered;
    TaskforcePanel = CreateWidget<UTaskforceDlg>(GetOwningPlayer(), TaskforceClass);

    auto Tabs = SNew(SHorizontalBox);
    auto Views = SNew(SWidgetSwitcher);
    const FText Titles[] = {INVTEXT("Task Forces"), INVTEXT("Orders"), INVTEXT("Transit & Formation"), INVTEXT("Fleet Readiness"), INVTEXT("Watchlist")};
    for (int32 Index = 0; Index < UE_ARRAY_COUNT(Titles); ++Index)
        Tabs->AddSlot().AutoWidth().Padding(3)
            [SNew(SButton).Text(Titles[Index]).OnClicked_Lambda([Views, Index]()
            { Views->SetActiveWidgetIndex(Index); return FReply::Handled(); })];

    Views->AddSlot()[TaskforcePanel ? TaskforcePanel->TakeWidget() : SNullWidget::NullWidget];

    auto Orders = SNew(SHorizontalBox);
    const auto AddOrder = [this](SHorizontalBox& Bar, FText Label, RadioMessageAction Action)
    {
        Bar.AddSlot().AutoWidth().Padding(3)
        [
            SNew(SButton).Text(Label)
            .IsEnabled_UObject(this, &UFleetOperationsDlg::CanIssueOrders)
            .OnClicked_UObject(this, &UFleetOperationsDlg::IssueOrder, Action, false, false)
        ];
    };
    AddOrder(*Orders, INVTEXT("Rally at flagship"), RadioMessageAction::MOVE_PATROL);
    AddOrder(*Orders, INVTEXT("Escort flagship"), RadioMessageAction::ESCORT);
    Orders->AddSlot().AutoWidth().Padding(3)
    [
        SNew(SButton).Text(INVTEXT("Accept repair convoy escort"))
        .IsEnabled_UObject(this, &UFleetOperationsDlg::CanAcceptRepairEscort)
        .OnClicked_UObject(this, &UFleetOperationsDlg::AcceptRepairEscort)
    ];
    Orders->AddSlot().AutoWidth().Padding(3)
    [
        SNew(SButton).Text(INVTEXT("Escort targeted freighter"))
        .IsEnabled_Lambda([this]() { return CanIssueOrders() && TargetedConvoy(*FleetPlayer(), GetGameInstance()); })
        .OnClicked_UObject(this, &UFleetOperationsDlg::IssueOrder, RadioMessageAction::ESCORT, true, false)
    ];
    AddOrder(*Orders, INVTEXT("Hold fire"), RadioMessageAction::WEP_HOLD);
    AddOrder(*Orders, INVTEXT("Resume assignments"), RadioMessageAction::RESUME_MISSION);
    auto CapitalPresets = SNew(SHorizontalBox);
    CapitalPresets->AddSlot().AutoWidth().Padding(3)
    [
        SNew(SButton).Text(INVTEXT("Capital ships: screen targeted convoy"))
        .IsEnabled_Lambda([this]() { return CanIssueOrders() && TargetedConvoy(*FleetPlayer(), GetGameInstance()); })
        .OnClicked_UObject(this, &UFleetOperationsDlg::IssueOrder, RadioMessageAction::ESCORT, true, true)
    ];
    CapitalPresets->AddSlot().AutoWidth().Padding(3)
    [
        SNew(SButton).Text(INVTEXT("Capital ships: cover flagship withdrawal"))
        .IsEnabled_UObject(this, &UFleetOperationsDlg::CanIssueOrders)
        .OnClicked_UObject(this, &UFleetOperationsDlg::IssueOrder, RadioMessageAction::COVER_ME, false, true)
    ];
    Views->AddSlot()
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)[SNew(STextBlock).Text(INVTEXT("Orders apply to the flagship's authorized ships in the current sector."))]
        + SVerticalBox::Slot().AutoHeight().Padding(5)[Orders]
        + SVerticalBox::Slot().AutoHeight().Padding(5)[CapitalPresets]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SScrollBox) + SScrollBox::Slot().Padding(8)
            [SNew(STextBlock).AutoWrapText(true).Text_UObject(this, &UFleetOperationsDlg::DescribeOrderHistory)]
        ]
    ];

    auto Formations = SNew(SHorizontalBox);
    AddOrder(*Formations, INVTEXT("Diamond"), RadioMessageAction::GO_DIAMOND);
    AddOrder(*Formations, INVTEXT("Spread"), RadioMessageAction::GO_SPREAD);
    AddOrder(*Formations, INVTEXT("Box"), RadioMessageAction::GO_BOX);
    AddOrder(*Formations, INVTEXT("Trail"), RadioMessageAction::GO_TRAIL);
    Views->AddSlot()
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(5)[Formations]
        + SVerticalBox::Slot().AutoHeight().Padding(5)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).Padding(3)
            [SNew(SEditableTextBox).HintText(INVTEXT("Destination system"))
                .OnTextChanged_Lambda([this](const FText& Value) { DestinationSystem = Value.ToString().TrimStartAndEnd(); })]
            + SHorizontalBox::Slot().FillWidth(1).Padding(3)
            [SNew(SEditableTextBox).HintText(INVTEXT("Destination sector"))
                .OnTextChanged_Lambda([this](const FText& Value) { DestinationRegion = Value.ToString().TrimStartAndEnd(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [SNew(SButton).Text(INVTEXT("Deploy group"))
                .IsEnabled_Lambda([this]() { return CanIssueOrders() && !DestinationSystem.IsEmpty() && !DestinationRegion.IsEmpty(); })
                .OnClicked_UObject(this, &UFleetOperationsDlg::DeployGroup)]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return TransitStatus; })]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SScrollBox) + SScrollBox::Slot().Padding(8)
            [SNew(STextBlock).AutoWrapText(true).Text_UObject(this, &UFleetOperationsDlg::DescribeTransit)]
        ]
    ];

    auto Repairs = SNew(SVerticalBox);
    Ship* Player = FleetPlayer();
    Campaign* Story = Campaign::GetCampaign();
    if (Player && Story)
    {
        for (const auto& Entry : Story->GetPersistentFleet().Hulls)
        {
            const auto& Hull = Entry.Value;
            if (Hull.Faction != Player->GetIFF() || Hull.bStatic || Hull.bTransferred
                || (!Hull.bRepairing && !Hull.bDestroyed && !RepairAI::NeedsRepair(Hull.Condition)))
                continue;

            Repairs->AddSlot().AutoHeight().Padding(3)
            [
                SNew(SButton).IsEnabled_UObject(this, &UFleetOperationsDlg::CanIssueOrders)
                .Text(FText::Format(INVTEXT("Toggle repair priority for {0}"), FText::FromString(Hull.Name)))
                .OnClicked_UObject(this, &UFleetOperationsDlg::PrioritizeRepair, Entry.Key)
            ];
        }
    }
    Views->AddSlot()
    [
        SNew(SScrollBox)
        + SScrollBox::Slot().Padding(8)
        [SNew(STextBlock).AutoWrapText(true).Text_UObject(this, &UFleetOperationsDlg::DescribeReadiness)]
        + SScrollBox::Slot().Padding(8)
        [SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]() { return RepairStatus; })]
        + SScrollBox::Slot().Padding(8)[Repairs]
    ];

    auto Broadcasts = SNew(SHorizontalBox);
    Broadcasts->AddSlot().AutoWidth().Padding(3)
        [SNew(SButton).Text(INVTEXT("Toggle pin for targeted ship")).OnClicked_UObject(this, &UFleetOperationsDlg::ToggleWatchedShip)];
    AddOrder(*Broadcasts, INVTEXT("Rally"), RadioMessageAction::MOVE_PATROL);
    AddOrder(*Broadcasts, INVTEXT("Request cover"), RadioMessageAction::COVER_ME);
    AddOrder(*Broadcasts, INVTEXT("Attack priority target"), RadioMessageAction::ATTACK);
    Views->AddSlot()
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(5)[Broadcasts]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SScrollBox) + SScrollBox::Slot().Padding(8)
            [SNew(STextBlock).Text_UObject(this, &UFleetOperationsDlg::DescribeWatchlist)]
        ]
    ];

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(5)[Tabs]
        + SVerticalBox::Slot().FillHeight(1)[Views];
}

FReply UFleetOperationsDlg::IssueOrder(RadioMessageAction Action, bool bEscortConvoy, bool bCapitalOnly)
{
    if (!CanIssueOrders())
        return FReply::Handled();

    Ship* Player = FleetPlayer();
    Ship* EscortTarget = bEscortConvoy ? TargetedConvoy(*Player, GetGameInstance()) : Player;
    if (!EscortTarget)
        return FReply::Handled();
    Ship* AttackTarget = nullptr;
    if (Action == RadioMessageAction::ATTACK)
    {
        SimObject* Selected = Player->GetTarget();
        AttackTarget = Selected && Selected->GetType() == ESimObject::SHIP ? static_cast<Ship*>(Selected) : nullptr;
        if (!AttackTarget || AttackTarget->GetIFF() == Player->GetIFF() || AttackTarget->GetIFF() <= 0 ||
            AttackTarget->GetRegion() != Player->GetRegion() || AttackTarget->IsDead() || AttackTarget->IsDying())
        {
            OrderHistory.Insert(TEXT("Select a hostile ship in the current sector."), 0);
            if (OrderHistory.Num() > 32) OrderHistory.Pop();
            return FReply::Handled();
        }
    }
    int32 Count = 0;
    int32 Acknowledged = 0;
    for (Ship* Member : CommandedGroup(*Player))
    {
        if (Member == Player || (bEscortConvoy && Member == EscortTarget) || (bCapitalOnly && !Member->IsStarship()))
            continue;
        auto* Message = new RadioMessage(Member, Player, Action);
        if (Action == RadioMessageAction::ESCORT)
            Message->AddTarget(EscortTarget);
        if (AttackTarget)
            Message->AddTarget(AttackTarget);
        if (Action == RadioMessageAction::MOVE_PATROL)
            Message->SetLocation(Player->GetLocation());
        RadioTraffic::Transmit(Message);
        ++Count;
        Acknowledged += ReflectsOrder(*Member, Action, EscortTarget) ? 1 : 0;
    }
    const FString OrderName = bEscortConvoy ? FString::Printf(TEXT("Escort %hs"), EscortTarget->GetName())
        : FString(UTF8_TO_TCHAR(RadioMessage::ActionName(Action)));
    OrderHistory.Insert(FString::Printf(TEXT("%s sent to %d ships  |  %d confirmed in current orders"),
        *OrderName, Count, Acknowledged), 0);
    if (OrderHistory.Num() > 32)
        OrderHistory.Pop();
    return FReply::Handled();
}

bool UFleetOperationsDlg::CanAcceptRepairEscort() const
{
    if (!CanIssueOrders())
        return false;
    UGameInstance* Instance = GetGameInstance();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players || !Players->HasLoaded() || Players->GetPlayerInfo().RepairEscort.IsActive())
        return false;
    Ship& Commander = *FleetPlayer();
    const Ship* Target = TargetedConvoy(Commander, Instance);
    return Target && RepairFreight(Commander, *Target, Instance);
}

FReply UFleetOperationsDlg::AcceptRepairEscort()
{
    if (!CanAcceptRepairEscort())
        return FReply::Handled();
    UGameInstance* Instance = GetGameInstance();
    Ship& Commander = *FleetPlayer();
    const Ship* Target = TargetedConvoy(Commander, Instance);
    const auto* Journey = RepairFreight(Commander, *Target, Instance);
    auto* Players = Instance->GetSubsystem<UStarshatterPlayerSubsystem>();
    auto& Assignment = Players->GetMutablePlayerInfo().RepairEscort;
    const auto Previous = Assignment;
    Assignment.JourneyId = Journey->Id;
    Assignment.Freighter = UTF8_TO_TCHAR(Target->GetName());
    Assignment.Depot = Journey->DestinationInventory;
    Assignment.Item = Journey->Item;
    Assignment.Outcome = EGalaxyTrafficPhase::Waiting;
    if (!Players->SaveActivePlayerProgress())
    {
        Assignment = Previous;
        EscortStatus = INVTEXT("Could not save the escort assignment.");
        return FReply::Handled();
    }
    EscortStatus = INVTEXT("Repair escort accepted. Track the shipment in Contracts.");
    return IssueOrder(RadioMessageAction::ESCORT, true);
}

FReply UFleetOperationsDlg::DeployGroup()
{
    if (CanIssueOrders() && !DestinationSystem.IsEmpty() && !DestinationRegion.IsEmpty())
        CampaignFleetTransit::StartCommandedGroup(*Sim::GetSim(), *FleetPlayer(), DestinationSystem, DestinationRegion, TransitStatus);
    return FReply::Handled();
}

FReply UFleetOperationsDlg::PrioritizeRepair(FGuid HullId)
{
    if (!CanIssueOrders() || Sim::GetSim()->IsNetworked())
        return FReply::Handled();

    Campaign* Story = Campaign::GetCampaign();
    auto* Game = Cast<USSWGameInstance>(GetGameInstance());
    if (!Story || !Game || !Game->CampaignSave)
        return FReply::Handled();

    auto& Fleet = Story->GetPersistentFleet();
    FCampaignFleetHull* Hull = Fleet.Hulls.Find(HullId);
    if (!Hull || Hull->Faction != FleetPlayer()->GetIFF() || Hull->bTransferred || Hull->bStatic)
        return FReply::Handled();

    const bool bPrevious = Hull->bRepairPriority;
    Hull->bRepairPriority = !bPrevious;
    if (!Game->SaveCampaign())
    {
        if (FCampaignFleetHull* Current = Story->GetPersistentFleet().Hulls.Find(HullId))
            Current->bRepairPriority = bPrevious;
        RepairStatus = INVTEXT("Repair priority could not be saved.");
        return FReply::Handled();
    }

    if (auto* Repairs = Game->GetSubsystem<UFleetRepairSubsystem>())
        Repairs->Request();
    RepairStatus = bPrevious ? INVTEXT("Repair priority cleared.") : INVTEXT("Repair priority set.");
    return FReply::Handled();
}

FReply UFleetOperationsDlg::ToggleWatchedShip()
{
    Ship* Player = FleetPlayer();
    if (!Player) return FReply::Handled();
    SimObject* Selected = Player->GetTarget();
    for (Ship* ShipInGroup : CommandedGroup(*Player))
    {
        if (ShipInGroup != Selected || !ShipInGroup->GetHullId().IsValid()) continue;
        const FGuid Hull = ShipInGroup->GetHullId();
        if (!WatchedHulls.Remove(Hull)) WatchedHulls.Add(Hull);
        break;
    }
    return FReply::Handled();
}

FText UFleetOperationsDlg::DescribeWatchlist() const
{
    Ship* Player = FleetPlayer();
    if (!Player) return INVTEXT("No fleet in the current sector.");
    auto Ships = CommandedGroup(*Player);
    Ships.StableSort([this](const Ship& A, const Ship& B)
    {
        return WatchedHulls.Contains(A.GetHullId()) && !WatchedHulls.Contains(B.GetHullId());
    });

    TArray<FString> Rows;
    for (Ship* Member : Ships)
    {
        int64 Ammo = 0;
        for (ListIter<WeaponGroup> Group = Member->GetWeapons(); ++Group;)
            Ammo += FMath::Max(Group->Ammo(), 0);
        const Instruction* Order = Member->GetRadioOrders();
        const FString OrderName = Order && Order->GetRadioAction() != RadioMessageAction::NONE
            ? UTF8_TO_TCHAR(RadioMessage::ActionName(Order->GetRadioAction())) : TEXT("Mission assignment");
        Rows.Add(FString::Printf(TEXT("%s%hs  |  Hull %d%%  |  Fuel %d%%  |  Ammo %lld  |  %s"),
            WatchedHulls.Contains(Member->GetHullId()) ? TEXT("[Pinned] ") : TEXT(""),
            Member->GetName(), FMath::Clamp(Member->GetHullStrength(), 0, 100),
            Member->GetFuelLevel(), Ammo, *OrderName));
    }
    return FText::FromString(FString::Join(Rows, TEXT("\n")));
}

FText UFleetOperationsDlg::DescribeOrderHistory() const
{
    if (EscortStatus.IsEmpty() && OrderHistory.IsEmpty())
        return INVTEXT("No orders sent from this screen.");
    return FText::FromString(EscortStatus.ToString() +
        (EscortStatus.IsEmpty() || OrderHistory.IsEmpty() ? FString() : TEXT("\n")) +
        FString::Join(OrderHistory, TEXT("\n")));
}

FText UFleetOperationsDlg::DescribeTransit() const
{
    Ship* Player = FleetPlayer();
    if (!Player || !Player->GetHangar())
        return INVTEXT("Take command of a carrier to deploy its group.");

    FString Lines = TEXT("GROUP DRIVE READINESS");
    for (Ship* Member : CommandedGroup(*Player))
    {
        const auto* Drive = Member->GetQuantumDrive();
        const bool bReady = Drive && Drive->IsPowerOn() && Drive->ActiveState() == QuantumDrive::ACTIVE_READY
            && Drive->GetStatus() == SYSTEM_STATUS::NOMINAL && Drive->GetEnergy() == Drive->GetCapacity();
        Lines += FString::Printf(TEXT("\n%hs  |  %s"), Member->GetName(),
            bReady ? TEXT("Ready") : Drive ? TEXT("Busy, offline or charging") : TEXT("No quantum drive"));
    }
    return FText::FromString(Lines);
}

FText UFleetOperationsDlg::DescribeReadiness() const
{
    Ship* Player = FleetPlayer();
    Campaign* Story = Campaign::GetCampaign();
    if (!Player || !Story)
        return INVTEXT("No allied fleet readiness data.");

    const auto& Fleet = Story->GetPersistentFleet();
    UGameInstance* Instance = GetGameInstance();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const auto* Timer = Instance ? Instance->GetSubsystem<UTimerSubsystem>() : nullptr;
    const double Now = Timer ? static_cast<double>(Timer->GetUniverseTimeSeconds()) : 0.0;
    TArray<FString> Lines;
    for (const auto& Entry : Fleet.Hulls)
    {
        const auto& Hull = Entry.Value;
        if (Hull.Faction != Player->GetIFF() || Hull.bStatic)
            continue;
        FString Repair;
        if (Players && Players->HasLoaded())
        {
            const auto& Info = Players->GetPlayerInfo();
            Repair = RepairAI::Describe(Fleet, Info.Economy, Hull.HullId, Now);
            for (const auto& Pair : Info.Economy.FleetRepairOrders)
            {
                const auto& Job = Pair.Value;
                if (Job.FleetId != Fleet.FleetId || Job.HullId != Hull.HullId || Job.State != EFleetRepairState::Supplies)
                    continue;

                for (const auto& Material : Job.Materials)
                {
                    const double Available = FEconomyLedger::Available(Info.Economy, Job.Depot, Material.Key);
                    double InTransit = 0;
                    for (const auto& Trip : Info.Traffic.Journeys)
                    {
                        if (!Trip.IsFinished() && !Trip.bReturning && Trip.DestinationInventory == Job.Depot &&
                            Trip.Item == Material.Key)
                            InTransit += FEconomyLedger::Quantity(Info.Economy, Trip.Hold, Material.Key);
                    }
                    Repair += FString::Printf(TEXT("\n    %s: %g / %g available, %g aboard inbound freight"),
                        *Material.Key.ToString(), Available, Material.Value, InTransit);
                }
            }
        }
        Lines.Add(FString::Printf(TEXT("%s  |  %s  |  %s%s%s"), *Hull.Name, *Hull.Region,
            *FCampaignFleet::Status(Hull), Hull.bRepairPriority ? TEXT("  |  Priority") : TEXT(""),
            Repair.IsEmpty() ? TEXT("") : *(TEXT("  |  ") + Repair)));
    }
    Lines.Sort();
    return Lines.IsEmpty() ? INVTEXT("No allied fleet hulls are available.")
        : FText::FromString(FString::Join(Lines, TEXT("\n")));
}
