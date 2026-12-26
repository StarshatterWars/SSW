#include "FleetOperationsDlg.h"
#include "ContactImages.h"

#include "Campaign.h"
#include "CampaignFleet.h"
#include "CampaignFleetTransit.h"
#include "EconomyRuntime.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "FleetRepairSubsystem.h"
#include "GalaxyTrafficSubsystem.h"
#include "FlightDeck.h"
#include "FlightOpsAccessRules.h"
#include "Instruction.h"
#include "MissionUIStyle.h"
#include "Misc/ConfigCacheIni.h"
#include "Power.h"
#include "QuantumDrive.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "RepairAI.h"
#include "Ship.h"
#include "ShipDesignRegistry.h"
#include "ShipVisualCatalog.h"
#include "Engine/Texture2D.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Sim.h"
#include "SimElement.h"
#include "Game.h"
#include "SimContact.h"
#include "SimRegion.h"
#include "SimSystem.h"
#include "SimComponent.h"
#include "StarshatterSystemDesignSubsystem.h"
#include "Sensor.h"
#include "Drive.h"
#include "Widgets/Input/SComboBox.h"
#include "SSWGameInstance.h"
#include "StarshatterAssetRegistrySubsystem.h"
#include "StarshatterPlayerSubsystem.h"
#include "TaskforceDlg.h"
#include "TimerSubsystem.h"
#include "WeaponGroup.h"
#include "GunneryReport.h"
#include "Widgets/Layout/SExpandableArea.h"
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

bool MatchesOrder(Instruction* Current, RadioMessageAction Action, const Ship* Target)
{
    if (!Current)
        return false;

    switch (Action)
    {
    case RadioMessageAction::GO_DIAMOND: return Current->GetFormation() == INSTRUCTION_FORMATION::DIAMOND;
    case RadioMessageAction::GO_SPREAD: return Current->GetFormation() == INSTRUCTION_FORMATION::SPREAD;
    case RadioMessageAction::GO_BOX: return Current->GetFormation() == INSTRUCTION_FORMATION::BOX;
    case RadioMessageAction::GO_TRAIL: return Current->GetFormation() == INSTRUCTION_FORMATION::TRAIL;
    case RadioMessageAction::RESUME_MISSION: return Current->GetRadioAction() == RadioMessageAction::NONE;
    case RadioMessageAction::ATTACK:
    case RadioMessageAction::COVER_ME:
    case RadioMessageAction::ESCORT:
        return Target && Current->GetRadioAction() == Action && Current->GetTarget() == Target;
    default: return Current->GetRadioAction() == Action;
    }
}

bool ReflectsOrder(Instruction* Current, RadioMessageAction Action, const Ship* Target, uint32 Before)
{
    return Current && Current->GetOrderRevision()!=Before && MatchesOrder(Current,Action,Target);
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
    FleetViews = Views;
    const FText Titles[] = {INVTEXT("Task Forces"), INVTEXT("Orders"), INVTEXT("Transit & Formation"), INVTEXT("Fleet Readiness"), INVTEXT("Watchlist"), INVTEXT("Incoming Reports"), INVTEXT("Damage Control"), INVTEXT("Power")};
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
    Formations->AddSlot().AutoWidth().Padding(3)
        [SNew(SButton).Text_Lambda([this](){ return FText::Format(INVTEXT("Next spacing {0}x"), FText::AsNumber(FormationInterval)); })
        .OnClicked_Lambda([this](){ FormationInterval = FormationInterval >= 2. ? 1. : FormationInterval + .5; return FReply::Handled(); })];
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
    Broadcasts->AddSlot().AutoWidth().Padding(3)
        [SNew(SButton).Text(INVTEXT("Forget absent pins")).OnClicked_Lambda([this]()
        {
            Ship* Commander = FleetPlayer();
            const FString Key = WatchlistConfigKey();
            if (!Commander || !GConfig || Key.IsEmpty()) return FReply::Handled();
            TSet<FGuid> Present;
            for (Ship* Member : CommandedGroup(*Commander)) Present.Add(Member->GetHullId());
            TArray<FString> Kept;
            for (const auto& Id : ReadWatchedHulls()) if (Present.Contains(Id)) Kept.Add(Id.ToString());
            GConfig->SetArray(TEXT("Starshatter.FleetWatchlist"), *Key, Kept, GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
            return FReply::Handled();
        })];
    AddOrder(*Broadcasts, INVTEXT("Rally"), RadioMessageAction::MOVE_PATROL);
    AddOrder(*Broadcasts, INVTEXT("Order cover"), RadioMessageAction::COVER_ME);
    Broadcasts->AddSlot().AutoWidth().Padding(3)
    [
        SNew(SButton).Text(INVTEXT("Request support"))
        .ToolTipText(INVTEXT("Flag the selected hostile to local flights for 15 seconds. Current orders stay in force."))
        .IsEnabled_UObject(this,&UFleetOperationsDlg::CanIssueOrders)
        .OnClicked_Lambda([this]()
        {
            Ship* Sender=FleetPlayer();
            if (!Sender || !CanIssueOrders()) return FReply::Handled();
            auto* SelectedContact=Sender->GetTarget();
            Ship* Enemy=SelectedContact && SelectedContact->GetType()==ESimObject::SHIP ? static_cast<Ship*>(SelectedContact) : nullptr;
            const auto* Report=Enemy ? Sender->FindContact(Enemy) : nullptr;
            int32 Count=0;
            const uint32 Now=Game::GetGameTime();
            if (Enemy && Enemy->GetRegion()==Sender->GetRegion() && Report && Report->HasFix() &&
                Sender->CanShareTracks() && Sender->IsHostileTo(Enemy) && !Enemy->IsDead() && !Enemy->IsDying())
            {
                for (Ship* Receiver : CommandedGroup(*Sender))
                {
                    if (Receiver==Sender || Receiver->GetClassification()!=CLASSIFICATION::FIGHTER || Receiver->GetIFF()!=Sender->GetIFF() ||
                        Receiver->GetRegion()!=Sender->GetRegion() || !Receiver->CanShareTracks() ||
                        Receiver->IsDead() || Receiver->IsDying()) continue;
                    if (auto* Flight=Receiver->GetElement())
                        Count+=Flight->CoverRequests.Add(Sender->GetIdentity(),Enemy->GetIdentity(),Now) ? 1 : 0;
                }
                OrderHistory.Insert(FString::Printf(TEXT("Support for %hs against %hs | %d new local flight notices"),
                    Sender->GetName(),Enemy->GetName(),Count),0);
            }
            else OrderHistory.Insert(TEXT("Support requires communications and a confirmed local hostile."),0);
            if (OrderHistory.Num()>32) OrderHistory.Pop();
            return FReply::Handled();
        })
    ];
    AddOrder(*Broadcasts, INVTEXT("Attack priority target"), RadioMessageAction::ATTACK);
    Views->AddSlot()
    [
        SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(5)[Broadcasts]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SScrollBox)
            + SScrollBox::Slot().Padding(8)
            [SNew(SExpandableArea).InitiallyCollapsed(true).HeaderContent()
                [SNew(STextBlock).Text(INVTEXT("Gunnery & Ordnance"))]
                .BodyContent()[SNew(SOrdnanceReport).Read([]() -> FString {
                    auto* Player=FleetPlayer();
                    if (!Player) return TEXT("No active command.");
                    TArray<FString> Reports;
                    for (auto* Member : CommandedGroup(*Player))
                        if (Member && !Member->IsDead()) Reports.Add(SSWGunnery::Vessel(*Member));
                    return Reports.Num()?FString::Join(Reports,TEXT("\n\n")):FString(TEXT("No assigned vessels."));
                })]]
            + SScrollBox::Slot().Padding(8)
            [SNew(STextBlock).Text_UObject(this, &UFleetOperationsDlg::DescribeWatchlist)]
        ]
    ];

    Views->AddSlot()[BuildReportsView()];
    Views->AddSlot()[BuildDamageControlView()];
    Views->AddSlot()[BuildFleetPowerView()];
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
        const uint32 Before = Member->GetRadioOrders() ? Member->GetRadioOrders()->GetOrderRevision() : 0;
        RadioTraffic::Transmit(Message);
        ++Count;
        auto* Active = Member->GetRadioOrders();
        const bool bConfirmed = ReflectsOrder(Active, Action, AttackTarget ? AttackTarget : EscortTarget, Before);
        const bool bShape = Action == RadioMessageAction::GO_BOX || Action == RadioMessageAction::GO_DIAMOND ||
            Action == RadioMessageAction::GO_TRAIL || Action == RadioMessageAction::GO_SPREAD;
        const bool bRepeat = !bConfirmed && !bShape && Active && Active->GetOrderRevision()==Before &&
            Action!=RadioMessageAction::RESUME_MISSION && Active->GetStatus()<=INSTRUCTION_STATUS::ACTIVE &&
            MatchesOrder(Active,Action,AttackTarget ? AttackTarget : EscortTarget);
        if (bShape && bConfirmed && Active) Active->SetIntervalScale(FormationInterval);
        const bool bTrack = !bShape && bConfirmed && Active && Active->GetRadioAction() == Action &&
            Active->GetOrderRevision() != Before && Active->GetStatus() <= INSTRUCTION_STATUS::ACTIVE;
        Issued.Insert(FIssuedOrder{Member->GetHullId(), Member->GetIdentity(), Active ? Active->GetOrderRevision() : 0, Action,
            FString::Printf(TEXT("%s UTC  %hs  %hs  %s"), *FDateTime::UtcNow().ToString(TEXT("%H:%M:%S")),
                Member->GetName(), RadioMessage::ActionName(Action), bConfirmed ? TEXT("acknowledged") : bRepeat ? TEXT("already active") : TEXT("sent")),
            bTrack ? FString() : FString(TEXT("no completion report"))}, 0);
        if (Issued.Num() > 64) Issued.Pop();
        Acknowledged += bConfirmed ? 1 : 0;
        LatestShipOrders.Add(Member->GetIdentity(), FString::Printf(TEXT("%hs (%s)"), RadioMessage::ActionName(Action),
            bConfirmed ? TEXT("acknowledged") : bRepeat ? TEXT("already active") : TEXT("awaiting confirmation")));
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

FString UFleetOperationsDlg::WatchlistConfigKey() const
{
    const UGameInstance* Instance = GetGameInstance();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    if (!Players || !Players->HasLoaded())
        return {};
    const FString ActiveSlot = Players->GetActiveSavedPlayerSlot();
    return ActiveSlot.IsEmpty() ? Players->GetSlotName() : ActiveSlot;
}

TArray<FGuid> UFleetOperationsDlg::ReadWatchedHulls() const
{
    TArray<FGuid> Hulls;
    const FString Key = WatchlistConfigKey();
    if (GConfig && !Key.IsEmpty())
    {
        TArray<FString> Entries;
        GConfig->GetArray(TEXT("Starshatter.FleetWatchlist"), *Key, Entries, GGameUserSettingsIni);
        for (const FString& Entry : Entries)
        {
            FGuid Hull;
            if (FGuid::Parse(Entry, Hull) && Hull.IsValid())
                Hulls.AddUnique(Hull);
        }
    }
    return Hulls;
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
        const FString Key = WatchlistConfigKey();
        if (GConfig && !Key.IsEmpty())
        {
            TArray<FGuid> WatchedHulls = ReadWatchedHulls();
            if (!WatchedHulls.Remove(Hull))
                WatchedHulls.AddUnique(Hull);

            TArray<FString> Entries;
            for (const FGuid& WatchedHull : WatchedHulls)
                Entries.Add(WatchedHull.ToString());

            GConfig->SetArray(TEXT("Starshatter.FleetWatchlist"), *Key, Entries, GGameUserSettingsIni);
            GConfig->Flush(false, GGameUserSettingsIni);
        }
        break;
    }
    return FReply::Handled();
}

FText UFleetOperationsDlg::DescribeWatchlist() const
{
    Ship* Player = FleetPlayer();
    if (!Player) return INVTEXT("No fleet in the current sector.");
    auto Ships = CommandedGroup(*Player);
    const TArray<FGuid> WatchedHulls = ReadWatchedHulls();
    TMap<FGuid, int32> Rank;
    for (int32 Index = 0; Index < WatchedHulls.Num(); ++Index) Rank.Add(WatchedHulls[Index], Index);
    Ships.StableSort([&Rank](const Ship& A, const Ship& B)
    {
        const auto* Left = Rank.Find(A.GetHullId());
        const auto* Right = Rank.Find(B.GetHullId());
        return Left && (!Right || *Left < *Right);
    });

    TArray<FString> Rows;
    for (const FGuid& Id : WatchedHulls)
        Rows.Add(FString::Printf(TEXT("[Pinned] %s  |  Unavailable"), *Id.ToString().Left(8)));
    for (Ship* Member : Ships)
    {
        int64 Ammo = 0;
        for (ListIter<WeaponGroup> Group = Member->GetWeapons(); ++Group;)
            Ammo += FMath::Max(Group->Ammo(), 0);
        const Instruction* Order = Member->GetRadioOrders();
        const FString OrderName = Order && Order->GetRadioAction() != RadioMessageAction::NONE
            ? UTF8_TO_TCHAR(RadioMessage::ActionName(Order->GetRadioAction())) : TEXT("Mission assignment");
        const int32* Pin = Rank.Find(Member->GetHullId());
        FString& Row = Pin ? Rows[*Pin] : Rows.AddDefaulted_GetRef();
        Row = FString::Printf(TEXT("%s%hs  |  Hull %d%%  |  Fuel %d%%  |  Ammo %lld  |  %s"),
            WatchedHulls.Contains(Member->GetHullId()) ? TEXT("[Pinned] ") : TEXT(""),
            Member->GetName(), FMath::Clamp(Member->GetHullStrength(), 0, 100),
            Member->GetFuelLevel(), Ammo, *OrderName);
    }
    return FText::FromString(FString::Join(Rows, TEXT("\n")));
}

FText UFleetOperationsDlg::DescribeOrderHistory() const
{
    if (EscortStatus.IsEmpty() && OrderHistory.IsEmpty())
        return INVTEXT("No orders sent from this screen.");
    TArray<FString> Details;
    Ship* Commander = FleetPlayer();
    TMap<int32, Ship*> Members;
    if (Commander) for (Ship* Member : CommandedGroup(*Commander)) Members.Add(Member->GetIdentity(), Member);
    for (auto& Event : Issued)
    {
        Ship* Member = Members.FindRef(Event.Identity);
        if (Member && Member->GetHullId() != Event.Hull) Member = nullptr;
        const auto* Current = Member ? Member->GetRadioOrders() : nullptr;
        if (Event.Outcome.IsEmpty() && Current)
        {
            if (Current->GetOrderRevision() != Event.Revision || Current->GetRadioAction() != Event.Action)
                Event.Outcome = TEXT("superseded");
            else if (Current->GetStatus() > INSTRUCTION_STATUS::ACTIVE)
                Event.Outcome = StaticEnum<INSTRUCTION_STATUS>()->GetNameStringByValue(int64(Current->GetStatus()));
        }
        Details.Add(Event.Label + TEXT("  /  ") + (Event.Outcome.IsEmpty() ?
            (Current ? FString(TEXT("tracking")) : FString(TEXT("unavailable"))) : Event.Outcome));
    }
    if (!Details.IsEmpty()) Details.Insert(TEXT("ORDER LOG"), 0);
    return FText::FromString(EscortStatus.ToString() +
        (EscortStatus.IsEmpty() || OrderHistory.IsEmpty() ? FString() : TEXT("\n")) +
        FString::Join(OrderHistory, TEXT("\n")) + TEXT("\n") + FString::Join(Details, TEXT("\n")));
}

FText UFleetOperationsDlg::DescribeTransit() const
{
    Ship* Player = FleetPlayer();
    if (!Player || !Player->GetHangar())
        return INVTEXT("Take command of a carrier to deploy its group.");

    FString Lines = TEXT("GROUP DRIVE READINESS");
    for (Ship* Member : CommandedGroup(*Player))
    {
        const FText Wait = CampaignFleetTransit::DriveWaitReason(*Member);
        const auto* Current = Member->GetRadioOrders();
        const auto* Last = LatestShipOrders.Find(Member->GetIdentity());
        Lines += FString::Printf(TEXT("\n%hs | %s | %s%s%s"), Member->GetName(),
            Member == Player ? TEXT("Lead") : *FString::Printf(TEXT("Flight slot %d"), Member->GetElementIndex() + 1),
            Wait.IsEmpty() ? TEXT("Ready") : *Wait.ToString(), Last ? TEXT(" | ") : TEXT(""), Last ? **Last : TEXT(""));
        if (Current && Current->GetRadioAction() != RadioMessageAction::NONE)
            Lines += FString::Printf(TEXT(" | Current: %hs (%s)"), RadioMessage::ActionName(Current->GetRadioAction()),
                *StaticEnum<INSTRUCTION_STATUS>()->GetDisplayNameTextByValue(static_cast<int64>(Current->GetStatus())).ToString());
    }
    for (ListIter<FlightDeck> Deck = Player->GetFlightDecks(); ++Deck;)
    {
        if (!Deck->IsRecoveryDeck()) continue;
        for (ListIter<InboundSlot> Entry = Deck->GetRecoveryQueue(); ++Entry;)
            if (const Ship* Fighter = Entry->GetShip())
                Lines += FString::Printf(TEXT("\n%hs | Recovery bay %d | %s | Rides carrier after landing"),
                    Fighter->GetName(), Deck->GetIndex() + 1, Entry->Final() ? TEXT("Final approach")
                    : Entry->Cleared() ? TEXT("Cleared") : TEXT("Waiting for clearance"));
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
                if (Job.FleetId != Fleet.FleetId || Job.HullId != Hull.HullId || Job.IsFinished()) continue;
                if (Job.DurationSeconds > 0)
                    Repair += FString::Printf(TEXT("\n    %.1f min work remaining, excluding delays"), FMath::Max(0., Job.DurationSeconds - Job.WorkedSeconds) / 60.);
                if (Job.State != EFleetRepairState::Supplies)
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

void UFleetOperationsDlg::RefreshReports()
{
    ReportOptions.Reset();
    const auto Reports = RadioTraffic::IncomingFleetReports();
    for (int32 Index = Reports.Num() - 1; Index >= 0; --Index)
    {
        const FFleetRadioReport& Report = Reports[Index];
        if ((bRecoveryReportsOnly && !Report.bRecovery) || (bExcludeRecoveryReports && Report.bRecovery)
            || (!ReportTaskForce.IsEmpty() && !Report.TaskForce.Contains(ReportTaskForce)))
            continue;
        ReportOptions.Add(MakeShared<FFleetRadioReport>(Report));
    }
    if (SelectedReport)
    {
        const uint64 Sequence = SelectedReport->Sequence;
        const auto* Updated = ReportOptions.FindByPredicate([Sequence](const TSharedPtr<FFleetRadioReport>& Report)
        {
            return Report->Sequence == Sequence;
        });
        SelectedReport = Updated ? *Updated : nullptr;
    }
    if (const auto Combo = ReportCombo.Pin())
    {
        Combo->RefreshOptions();
        Combo->SetSelectedItem(SelectedReport);
    }
}

TSharedRef<SWidget> UFleetOperationsDlg::BuildReportsView()
{
    ReportCombo.Reset();
    RefreshReports();
    TSharedPtr<SComboBox<TSharedPtr<FFleetRadioReport>>> Combo;
    const TSharedRef<SWidget> View = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [
                SNew(SButton).Text_Lambda([this]()
                {
                    return bRecoveryReportsOnly ? INVTEXT("Reports: Recovery")
                        : bExcludeRecoveryReports ? INVTEXT("Reports: Other") : INVTEXT("Reports: All");
                })
                .OnClicked_Lambda([this]()
                {
                    if (bRecoveryReportsOnly) { bRecoveryReportsOnly = false; bExcludeRecoveryReports = true; }
                    else if (bExcludeRecoveryReports) bExcludeRecoveryReports = false;
                    else bRecoveryReportsOnly = true;
                    RefreshReports();
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().FillWidth(1).Padding(3)
            [
                SNew(SEditableTextBox).HintText(INVTEXT("Filter by task force"))
                .Text_Lambda([this]() { return FText::FromString(ReportTaskForce); })
                .OnTextChanged_Lambda([this](const FText& Text)
                {
                    ReportTaskForce = Text.ToString().TrimStartAndEnd();
                    RefreshReports();
                })
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SAssignNew(Combo, SComboBox<TSharedPtr<FFleetRadioReport>>)
            .OptionsSource(&ReportOptions)
            .OnComboBoxOpening_UObject(this, &UFleetOperationsDlg::RefreshReports)
            .OnSelectionChanged_Lambda([this](TSharedPtr<FFleetRadioReport> Report, ESelectInfo::Type)
            { SelectedReport = MoveTemp(Report); })
            .OnGenerateWidget_Lambda([](TSharedPtr<FFleetRadioReport> Report) -> TSharedRef<SWidget>
            {
                return SNew(STextBlock).Text(Report ? FText::FromString((Report->bAcknowledged ? TEXT("[Acknowledged] ") : TEXT("")) + Report->Message) : FText::GetEmpty());
            })
            [SNew(STextBlock).Text_Lambda([this]()
            { return SelectedReport ? FText::FromString(SelectedReport->Message) : INVTEXT("Select an incoming report"); })]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [
                SNew(SButton).Text(INVTEXT("Target reporting ship"))
                .IsEnabled_Lambda([this]() { return SelectedReport.IsValid() && FleetPlayer() && FleetPlayer()->GetRegion(); })
                .OnClicked_Lambda([this]()
                {
                    Ship* Player = FleetPlayer();
                    SimRegion* Region = Player ? Player->GetRegion() : nullptr;
                    if (Region && SelectedReport && SelectedReport->Sector == UTF8_TO_TCHAR(Region->GetName()))
                        for (ListIter<Ship> It = Region->GetShips(); ++It;)
                            if (Ship* Vessel = It.value(); Vessel != Player && Vessel->GetIFF() == Player->GetIFF() &&
                                !Vessel->IsDead() && !Vessel->IsDying() && Vessel->GetIdentity() == SelectedReport->ShipId &&
                                SelectedReport->ShipName == UTF8_TO_TCHAR(Vessel->GetName()))
                            { Player->SetTarget(Vessel); break; }
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [
                SNew(SButton).Text(INVTEXT("Show sector on map"))
                .IsEnabled_Lambda([this]() { return OpenReportOnMap && SelectedReport && !SelectedReport->System.IsEmpty(); })
                .OnClicked_Lambda([this]()
                {
                    if (OpenReportOnMap && SelectedReport)
                        OpenReportOnMap(*SelectedReport);
                    return FReply::Handled();
                })
            ]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [
                SNew(SButton).Text_Lambda([this]()
                {
                    return SelectedReport && SelectedReport->bRecovery ? INVTEXT("Open ship recovery") : INVTEXT("Open ship damage control");
                })
                .IsEnabled_Lambda([this]() { return SelectedReport && (!SelectedReport->bRecovery || !!OpenRecovery); })
                .OnClicked_Lambda([this]()
                {
                    if (!SelectedReport) return FReply::Handled();
                    if (SelectedReport->bRecovery)
                    {
                        const auto Action = OpenRecovery;
                        const FFleetRadioReport Report = *SelectedReport;
                        if (Action) Action(Report);
                    }
                    else if (const auto Views = FleetViews.Pin())
                    {
                        DamageReport = *SelectedReport;
                        DamageShipName = SelectedReport->ShipName;
                        bShowShipRepair = true;
                        DamageSystemName.Reset();
                        Views->SetActiveWidgetIndex(6);
                    }
                    return FReply::Handled();
                })
            ]
        ];
    ReportCombo = Combo;
    Combo->SetSelectedItem(SelectedReport);
    return View;
}

FText UFleetOperationsDlg::DescribeDamageControl() const
{
    if (bShowShipRepair)
        return DescribeShipParts();

    Ship* Player = FleetPlayer();
    if (!Player)
        return INVTEXT("No live fleet damage-control data.");
    FString Lines;
    TMap<FName, int64> PartTotals;
    const auto* Instance = GetGameInstance();
    const auto* Catalog = Instance ? Instance->GetSubsystem<UStarshatterSystemDesignSubsystem>() : nullptr;
    for (Ship* Vessel : CommandedGroup(*Player))
    {
        auto& Queue = Vessel->RepairQueue();
        const FText DriveWait = CampaignFleetTransit::DriveWaitReason(*Vessel);
        Lines += FString::Printf(TEXT("%hs | Transit: %s\n"), Vessel->GetName(),
            DriveWait.IsEmpty() ? TEXT("Jump ready") : *DriveWait.ToString());
        Lines += FString::Printf(TEXT("%hs  |  %d repair teams  |  %d jobs\n"),
            Vessel->GetName(), Vessel->RepairTeams(), Queue.size());
        for (int32 Index = 0; Index < Queue.size(); ++Index)
            if (auto* System = Queue[Index])
            {
                if (Catalog)
                    for (ListIter<SimComponent> Parts(System->GetComponents()); ++Parts;)
                        if (const SimComponent* Component = Parts.value(); Component && Component->GetStatus() < SYSTEM_STATUS::NOMINAL)
                            if (const auto Design = Catalog->FindComponentGrade(System->GetDesignKey(),
                                Component->GetBaseName(), Component->GetLevel()))
                                for (const auto& Part : Design->Subcomponents)
                                    PartTotals.FindOrAdd(Part.Id) += Part.Quantity;

                Lines += FString::Printf(TEXT("  %d. %hs  |  %.0f%% available  |  %s\n"), Index + 1,
                    System->GetName(), System->GetAvailability(),
                    Vessel->AutoRepair() && Index < Vessel->RepairTeams() ? TEXT("Assigned") : TEXT("Waiting"));
                if (System == Vessel->GetQuantumDrive())
                    Lines += TEXT("    Restores jump capability when nominal and charged.\n");
                else if (System == Vessel->GetSensor())
                    Lines += TEXT("    Restores sensor tracking for approach and recovery.\n");
                else if (System == Vessel->GetMainDrive())
                    Lines += TEXT("    Restores propulsion to hold formation.\n");
            }
    }
    if (!PartTotals.IsEmpty())
    {
        Lines += TEXT("\nParts in damaged assemblies (installed quantities)\n");
        TArray<FName> Ids;
        PartTotals.GenerateKeyArray(Ids);
        Ids.Sort(FNameLexicalLess());
        for (FName Id : Ids)
            if (const auto* Part = Catalog->FindSubcomponent(Id))
                Lines += FString::Printf(TEXT("  %s x %lld\n"), *Part->Name, PartTotals[Id]);
    }
    return Lines.IsEmpty() ? INVTEXT("No live fleet damage-control entries.") : FText::FromString(Lines);
}

FText UFleetOperationsDlg::DescribeShipParts() const
{
    Ship* Player = FleetPlayer();
    if (!Player)
        return INVTEXT("No live ship damage-control data.");

    Ship* Selected = ResolveDamageShip();
    if (!Selected)
        return INVTEXT("Enter the name of a ship in the commanded group.");

    const auto* Instance = GetGameInstance();
    const auto* Catalog = Instance ? Instance->GetSubsystem<UStarshatterSystemDesignSubsystem>() : nullptr;
    FString Lines = FString::Printf(TEXT("%hs  |  %d repair teams  |  %d queued systems\n"),
        Selected->GetName(), Selected->RepairTeams(), Selected->RepairQueue().size());
    for (ListIter<SimSystem> Systems(Selected->GetSystems()); ++Systems;)
    {
        SimSystem* System = Systems.value();
        if (!System || System->GetComponents().isEmpty())
            continue;
        Lines += FString::Printf(TEXT("\n%hs  |  %.0f%% available\n"), System->GetName(), System->GetAvailability());
        for (ListIter<SimComponent> Components(System->GetComponents()); ++Components;)
        {
            const SimComponent* Component = Components.value();
            if (!Component)
                continue;
            const bool bQueued = Selected->RepairQueue().contains(System);
            Lines += FString::Printf(TEXT("  %hs  |  %.0f%%  |  %d assembly spares%s\n"), Component->Name(),
                Component->Availability(), Component->SpareCount(), bQueued ? TEXT("  |  System queued") : TEXT(""));
            if (!Catalog)
                continue;
            const auto Design = Catalog->FindComponentGrade(System->GetDesignKey(), Component->GetBaseName(), Component->GetLevel());
            if (Design)
            {
                TArray<FString> Parts;
                for (const auto& Requirement : Design->Subcomponents)
                    if (const auto* Part = Catalog->FindSubcomponent(Requirement.Id))
                        Parts.Add(FString::Printf(TEXT("%s x %d"), *Part->Name, Requirement.Quantity));
                if (!Parts.IsEmpty())
                    Lines += TEXT("    ") + FString::Join(Parts, TEXT(", ")) + TEXT("\n");
            }
        }
    }
    return FText::FromString(Lines);
}

FGuid UFleetOperationsDlg::FindRepairFreight() const
{
    const auto* Instance = GetGameInstance();
    const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    const auto* Traffic = Instance ? Instance->GetSubsystem<UGalaxyTrafficSubsystem>() : nullptr;
    Ship* Player = FleetPlayer();
    if (!Players || !Players->HasLoaded() || !Traffic || !Player) return {};
    FGuid Hull;
    for (const Ship* Member : CommandedGroup(*Player))
        if (DamageShipName.Equals(UTF8_TO_TCHAR(Member->GetName()), ESearchCase::IgnoreCase)
            && (!DamageReport || !DamageReport->HullId.IsValid() || DamageReport->HullId == Member->GetHullId()))
            Hull = Member->GetHullId();
    if (!Hull.IsValid()) return {};

    const auto& Info = Players->GetPlayerInfo();
    const auto Offers = Traffic->GetRepairHaulOffers();
    for (const auto& Pair : Info.Economy.FleetRepairOrders)
    {
        const auto& Job = Pair.Value;
        if (Job.HullId != Hull || Job.State != EFleetRepairState::Supplies) continue;
        for (const auto& Trip : Info.Traffic.Journeys)
            if (Trip.DestinationInventory == Job.Depot && Job.Materials.Contains(Trip.Item) &&
                Offers.ContainsByPredicate([&Trip](const auto& Offer) { return Offer.JourneyId == Trip.Id; }))
                return Trip.Id;
    }
    return {};
}

FReply UFleetOperationsDlg::AdjustDamagePriority(int32 Direction)
{
    Ship* Player = FleetPlayer();
    if (!Player || !CanIssueOrders())
        return FReply::Handled();
    for (Ship* Vessel : CommandedGroup(*Player))
    {
        if (!DamageShipName.Equals(UTF8_TO_TCHAR(Vessel->GetName()), ESearchCase::IgnoreCase))
            continue;
        auto& Queue = Vessel->RepairQueue();
        for (int32 Index = 0; Index < Queue.size(); ++Index)
            if (auto* System = Queue[Index]; System && DamageSystemName.Equals(UTF8_TO_TCHAR(System->GetName()), ESearchCase::IgnoreCase))
            {
                if (Index + Direction >= 0 && Index + Direction < Queue.size())
                {
                    if (Direction < 0)
                        Vessel->IncreaseRepairPriority(Index);
                    else
                        Vessel->DecreaseRepairPriority(Index);
                    DamageFeedback = INVTEXT("Repair priority updated.");
                }
                else
                    DamageFeedback = INVTEXT("This job is already at that end of the queue.");
                return FReply::Handled();
            }
    }
    DamageFeedback = INVTEXT("Enter a commanded ship and a system shown in its repair queue.");
    return FReply::Handled();
}

void UFleetOperationsDlg::ShowCurrentShipRepair()
{
    DamageShipName.Reset();
    DamageReport.Reset();
    bShowShipRepair = true;
    if (const auto Views = FleetViews.Pin())
        Views->SetActiveWidgetIndex(6);
}

Ship* UFleetOperationsDlg::ResolveDamageShip() const
{
    Ship* Player = FleetPlayer();
    if (!Player) return nullptr;
    Ship* Selected = DamageShipName.IsEmpty() ? Player : nullptr;
    for (Ship* Vessel : CommandedGroup(*Player))
        if (DamageShipName.Equals(UTF8_TO_TCHAR(Vessel->GetName()), ESearchCase::IgnoreCase)
            && (!DamageReport || (DamageReport->HullId.IsValid() ? DamageReport->HullId == Vessel->GetHullId()
                : DamageReport->ShipId == Vessel->GetIdentity())))
        {
            Selected = Vessel;
            break;
        }
    return Selected;
}

TSharedRef<SWidget> UFleetOperationsDlg::BuildDamageControlView()
{
    struct FDamageOutline
    {
        FString Path;
        TStrongObjectPtr<UTexture2D> Texture;
        FSlateBrush Brush;
    };
    const auto Outline = MakeShared<FDamageOutline>();
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [SNew(SButton).Text(INVTEXT("Fleet")).IsEnabled_Lambda([this] { return bShowShipRepair; })
                .OnClicked_Lambda([this] { bShowShipRepair = false; return FReply::Handled(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [SNew(SButton).Text(INVTEXT("Ship")).IsEnabled_Lambda([this] { return !bShowShipRepair; })
                .OnClicked_Lambda([this] { bShowShipRepair = true; return FReply::Handled(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
            [SNew(SButton).Text(INVTEXT("Repair Manual / Crafting"))
                .IsEnabled_Lambda([this] { return !!OpenRepairManual; })
                .OnClicked_Lambda([this]
                {
                    FString Context = bShowShipRepair ? TEXT("Ship Repair") : TEXT("Fleet Repair");
                    if (!DamageShipName.IsEmpty()) Context += TEXT(" / ") + DamageShipName;
                    FString Filter = DamageSystemName;
                    // Copy the callback in case the owning panel changes during navigation.
                    const auto Open = OpenRepairManual;
                    if (Open) Open(Context, Filter);
                    return FReply::Handled();
                })]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1).Padding(3)
                [SNew(SEditableTextBox).HintText(INVTEXT("Ship name")).Text_Lambda([this]() { return FText::FromString(DamageShipName); }).OnTextChanged_Lambda(
                    [this](const FText& Text) { DamageShipName = Text.ToString().TrimStartAndEnd(); DamageReport.Reset(); })]
            + SHorizontalBox::Slot().FillWidth(1).Padding(3)
                [SNew(SEditableTextBox).HintText(INVTEXT("Queued system")).OnTextChanged_Lambda(
                    [this](const FText& Text) { DamageSystemName = Text.ToString().TrimStartAndEnd(); })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
                [SNew(SButton).Text(INVTEXT("Raise priority")).IsEnabled_UObject(this, &UFleetOperationsDlg::CanIssueOrders)
                    .OnClicked_UObject(this, &UFleetOperationsDlg::AdjustDamagePriority, -1)]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
                [SNew(SButton).Text(INVTEXT("Lower priority")).IsEnabled_UObject(this, &UFleetOperationsDlg::CanIssueOrders)
                    .OnClicked_UObject(this, &UFleetOperationsDlg::AdjustDamagePriority, 1)]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(1)
                [SNew(STextBlock).Text_Lambda([this]() { return DamageFeedback; })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
                [SNew(SButton).Text(INVTEXT("Open repair freight"))
                    .IsEnabled_Lambda([this]() { return OpenRepairFreight && !DamageShipName.IsEmpty(); })
                    .OnClicked_Lambda([this]()
                    {
                        const FGuid Journey = FindRepairFreight();
                        if (Journey.IsValid()) OpenRepairFreight(Journey);
                        else DamageFeedback = INVTEXT("No available repair freight booking for this hull.");
                        return FReply::Handled();
                    })]
            + SHorizontalBox::Slot().AutoWidth().Padding(3)
                [SNew(SButton).Text(INVTEXT("Acknowledge report"))
                    .IsEnabled_Lambda([this]() { return DamageReport && !DamageReport->bAcknowledged; })
                    .OnClicked_Lambda([this]()
                    {
                        if (DamageReport && RadioTraffic::AcknowledgeFleetReport(DamageReport->Sequence))
                        {
                            DamageReport->bAcknowledged = true;
                            DamageFeedback = INVTEXT("Report acknowledged.");
                        }
                        return FReply::Handled();
                    })]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(SBox).HeightOverride(220.f)
            .Visibility_Lambda([this] { return bShowShipRepair && ResolveDamageShip() ? EVisibility::Visible : EVisibility::Collapsed; })
            [
                SNew(SScaleBox).Stretch(EStretch::ScaleToFit)
                [
                    SNew(SImage).Image_Lambda([this, Outline]() -> const FSlateBrush*
                    {
                        const Ship* Vessel = ResolveDamageShip();
                        if (!Vessel || !Vessel->Design()) return nullptr;
                        const auto* Design = ShipDesignRegistry::Find(Vessel->Design()->name);
                        const FString Path = ContactImages::ShipPath(Design, ANSI_TO_TCHAR(Vessel->Design()->name), 0, false);
                        if (Outline->Path != Path)
                        {
                            Outline->Path = Path;
                            Outline->Texture.Reset(LoadObject<UTexture2D>(nullptr, *Path, nullptr, LOAD_NoWarn));
                            if (!Outline->Texture.IsValid())
                                Outline->Texture.Reset(LoadObject<UTexture2D>(nullptr, TEXT("/Game/UI/HUD/hud_icon.hud_icon")));
                            Outline->Brush.SetResourceObject(Outline->Texture.Get());
                            if (Outline->Texture.IsValid())
                                Outline->Brush.SetImageSize(FVector2D(Outline->Texture->GetSizeX(), Outline->Texture->GetSizeY()));
                        }
                        return &Outline->Brush;
                    })
                ]
            ]
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8, 0)
        [
            SNew(STextBlock)
            .Visibility_Lambda([this] { return bShowShipRepair && ResolveDamageShip() ? EVisibility::Visible : EVisibility::Collapsed; })
            .Text_Lambda([this]
            {
                const Ship* Vessel = ResolveDamageShip();
                return Vessel ? FText::Format(INVTEXT("Hull integrity {0}%"), FText::AsNumber(Vessel->GetHullStrength())) : FText::GetEmpty();
            })
        ]
        + SVerticalBox::Slot().FillHeight(1)
            [SNew(SScrollBox) + SScrollBox::Slot().Padding(8)
                [SNew(STextBlock).AutoWrapText(true).Text_UObject(this, &UFleetOperationsDlg::DescribeDamageControl)]];
}

Ship* UFleetOperationsDlg::ResolvePowerShip() const
{
    Ship* Player = FleetPlayer();
    return FlightOpsAccessRules::CanCommand(Player,Player) ? Player : nullptr;
}

FReply UFleetOperationsDlg::SetFleetPower(FVector Shares)
{
    if (CanIssueOrders())
        if (Ship* Member = ResolvePowerShip())
        {
            if (Shares.IsNearlyZero())
                Member->ResetCombatAllocation();
            else
                Member->SetCombatAllocation(Shares);
        }
    return FReply::Handled();
}

TSharedRef<SWidget> UFleetOperationsDlg::BuildFleetPowerView()
{
    const TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
    const TSharedRef<SHorizontalBox> Full = SNew(SHorizontalBox);
    const auto AddPreset = [this, &Buttons, &Full](const FText& Label, FVector Allocation, bool Exclusive=false)
    {
        (Exclusive ? Full : Buttons)->AddSlot().AutoWidth().Padding(3)
        [
            SNew(SButton).Text(Label)
            .IsEnabled_Lambda([this,Allocation]() {
                auto* Hull=ResolvePowerShip();
                return CanIssueOrders() && Hull && (Allocation.Z==0. || Allocation.X>0. || Hull->GetShield());
            })
            .OnClicked_UObject(this, &UFleetOperationsDlg::SetFleetPower, Allocation)
        ];
    };
    AddPreset(INVTEXT("Auto"), FVector::ZeroVector);
    AddPreset(INVTEXT("Balanced"), FVector(1));
    AddPreset(INVTEXT("Engines"), FVector(6, 2, 2));
    AddPreset(INVTEXT("Weapons"), FVector(2, 6, 2));
    AddPreset(INVTEXT("Shields"), FVector(2, 2, 6));
    AddPreset(INVTEXT("All Engines"),FVector(1,0,0),true);
    AddPreset(INVTEXT("All Weapons"),FVector(0,1,0),true);
    AddPreset(INVTEXT("All Shields"),FVector(0,0,1),true);

    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [
            SNew(STextBlock).AutoWrapText(true).Text_Lambda([this]()
            {
                Ship* Member = ResolvePowerShip();
                if (!Member)
                    return INVTEXT("Automatic power management. Manual routing requires direct command.");

                const FVector Allocation = Member->GetCombatAllocation() * 100.0;
                FString Status = Member->HasManualCombatAllocation()
                    ? FString::Printf(TEXT("Manual  |  Engines %.0f%%  |  Weapons %.0f%%  |  Shields %.0f%%"),
                        Allocation.X, Allocation.Y, Allocation.Z)
                    : FString(TEXT("Auto  |  Reactor supplies subsystem demand"));
                if (auto* Screen=Member->GetShield())
                    Status+=TEXT("\n")+Screen->FacingReport();
                int32 Online = 0;
                for (ListIter<PowerSource> Reactor = Member->GetReactors(); ++Reactor;)
                    if (Reactor->IsPowerOn() && Reactor->GetRatedOutput() > 0.0)
                        ++Online;
                if (!Online)
                    Status += TEXT("\nNo reactor is online.");
                if (const QuantumDrive* Drive = Member->GetQuantumDrive(); Drive)
                {
                    if (!Drive->IsPowerOn())
                        Status += TEXT("\nTransit blocked: quantum drive is offline.");
                    else if (Drive->GetEnergy() < Drive->GetCapacity())
                        Status += TEXT("\nTransit waiting: quantum drive is charging.");
                }
                return FText::FromString(FString::Printf(TEXT("%hs\n%s"), Member->GetName(), *Status));
            })
        ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [ Buttons ]
        + SVerticalBox::Slot().AutoHeight().Padding(8)[Full]
        + SVerticalBox::Slot().AutoHeight().Padding(8)
        [SNew(STextBlock).AutoWrapText(true).Text(INVTEXT("All assigns the entire combat budget to one system. Other combat systems receive no new power. Auto restores demand-based routing."))];
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "ShipDesign.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWFleetReceiptTest,"Starshatter.Operations.FleetReceipt",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWFleetReceiptTest::RunTest(const FString&)
{
    ShipDesign Hull;
    Hull.type = static_cast<int>(CLASSIFICATION::FIGHTER);
    Hull.radius = 10.;
    Ship A("Alpha","",&Hull,2,0,nullptr,false);
    Ship B("Bravo","",&Hull,2,0,nullptr,false);
    Instruction Order("Test", FVector::ZeroVector);
    constexpr auto Attack = RadioMessageAction::ATTACK;
    Order.SetTarget(&A);
    Order.SetRadioAction(Attack);
    const uint32 Before = Order.GetOrderRevision();
    TestTrue(TEXT("Already active on A"), MatchesOrder(&Order, Attack, &A));
    TestFalse(TEXT("Different target cannot be a repeat"), MatchesOrder(&Order, Attack, &B));
    TestFalse(TEXT("Dropped repeat"), ReflectsOrder(&Order, Attack, &A, Before));
    Order.SetRadioAction(Attack);
    TestFalse(TEXT("Wrong target even on new revision"), ReflectsOrder(&Order, Attack, &B, Before));
    Order.ClearTarget();
    Order.SetTarget(&B);
    TestTrue(TEXT("Delivered B"), ReflectsOrder(&Order, Attack, &B, Before));
    const uint32 Prev = Order.GetOrderRevision();
    Order.SetFormation(INSTRUCTION_FORMATION::BOX);
    TestTrue(TEXT("Formation independently confirmed"), ReflectsOrder(&Order, RadioMessageAction::GO_BOX, nullptr, Prev));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWAdvisoryTest,"Starshatter.Operations.SupportNotice",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWAdvisoryTest::RunTest(const FString&)
{
    FSSWCoverRequests Flight, Other;
    uint32 Start=0xfffffff0u;
    TestTrue(TEXT("First"),Flight.Add(1,2,Start));
    TestFalse(TEXT("Deduplicate"),Flight.Add(1,2,Start+1));
    TestTrue(TEXT("Independent target"),Flight.Add(1,3,Start+2));
    TestFalse(TEXT("Different group"),Other.Requests(2,Start+3));
    TestTrue(TEXT("Clock wrap"),Flight.Requests(2,Start+14999));
    TestFalse(TEXT("Expired"),Flight.Requests(2,Start+15000));
    TestTrue(TEXT("Second still visible"),Flight.Requests(3,Start+15000));
    return true;
}
#endif
