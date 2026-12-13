#include "CarrierRecoveryDlg.h"

#include "FlightDeck.h"
#include "FlightOpsDlg.h"
#include "Hangar.h"
#include "MissionUIStyle.h"
#include "Ship.h"
#include "Sim.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UCarrierRecoveryDlg::RebuildWidget()
{
    return SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10)
        [
            SNew(SButton).Text_Lambda([this]()
            {
                return FocusReport && FocusReport->bAcknowledged ? INVTEXT("Report acknowledged") : INVTEXT("Acknowledge report");
            })
            .Visibility_Lambda([this]() { return FocusReport ? EVisibility::Visible : EVisibility::Collapsed; })
            .IsEnabled_Lambda([this]() { return FocusReport && !FocusReport->bAcknowledged; })
            .OnClicked_Lambda([this]()
            {
                if (FocusReport)
                    FocusReport->bAcknowledged = RadioTraffic::AcknowledgeFleetReport(FocusReport->Sequence);
                return FReply::Handled();
            })
        ]
        + SVerticalBox::Slot().FillHeight(1)
        [
            SNew(SScrollBox)
        + SScrollBox::Slot().Padding(10)
        [
            SNew(STextBlock).Font(MissionUIStyle::GetRowFont(13)).AutoWrapText(true)
            .Text_UObject(this, &UCarrierRecoveryDlg::DescribeRecovery)
        ]
        ];
}

FText UCarrierRecoveryDlg::DescribeRecovery() const
{
    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    Ship* Carrier = Player && Player->GetHangar() ? Player : Player ? Player->GetCarrier() : nullptr;
    if (!Carrier || Carrier->IsDead())
        return INVTEXT("No carrier recovery data in this mission.");

    if (FocusReport)
    {
        const auto Matches = [this](const Ship& Fighter)
        {
            return FocusReport->HullId.IsValid() ? Fighter.GetHullId() == FocusReport->HullId
                : Fighter.GetIdentity() == FocusReport->ShipId && FocusReport->ShipName == UTF8_TO_TCHAR(Fighter.GetName());
        };
        const FString Heading = FocusReport->ShipName + TEXT("\n") + FocusReport->Message;
        for (ListIter<FlightDeck> Deck = Carrier->GetFlightDecks(); ++Deck;)
        {
            if (!Deck->IsRecoveryDeck()) continue;
            int32 Position = 0;
            for (ListIter<InboundSlot> Entry = Deck->GetRecoveryQueue(); ++Entry;)
            {
                ++Position;
                if (const Ship* Fighter = Entry->GetShip(); Fighter && Matches(*Fighter))
                    return FText::FromString(FString::Printf(TEXT("%s\n\nBay %d | Queue position %d | %s"),
                        *Heading, Deck->GetIndex() + 1, Position, Entry->Final() ? TEXT("Final approach")
                        : Entry->Cleared() ? TEXT("Cleared") : TEXT("Waiting for clearance")));
            }
            for (int32 Index = 0; Index < Deck->NumSlots(); ++Index)
                if (Ship* Fighter = Deck->GetShip(Index); Fighter && Matches(*Fighter) && Deck->State(Index) != FlightDeck::CLEAR)
                    return FText::FromString(Heading + TEXT("\n\n") + DescribeFlightOpsLocation(*Carrier, *Fighter));
        }
        return FText::FromString(Heading + TEXT("\n\nNo active recovery entry for this ship."));
    }

    FString Lines = FString::Printf(TEXT("%hs  |  CARRIER RECOVERY"), Carrier->GetName());
    if (Hangar* Bay = Carrier->GetHangar())
    {
        Lines += TEXT("\n\nAIR WING READINESS");
        for (int32 Squadron = 0; Squadron < Bay->NumSquadrons(); ++Squadron)
        {
            Lines += FString::Printf(TEXT("\n%hs  |  %d ready  |  %d in turnaround"),
                Bay->SquadronName(Squadron).data(), Bay->NumShipsReady(Squadron), Bay->NumShipsMaint(Squadron));
        }
    }

    for (ListIter<FlightDeck> Deck = Carrier->GetFlightDecks(); ++Deck;)
    {
        if (!Deck->IsRecoveryDeck())
            continue;

        const int32 QueueSize = Deck->GetRecoveryQueue().size();
        int32 Occupied = 0;
        for (int32 Index = 0; Index < Deck->NumSlots(); ++Index)
            if (Deck->GetShip(Index) && Deck->State(Index) != FlightDeck::CLEAR)
                ++Occupied;

        Lines += FString::Printf(TEXT("\n\nRECOVERY BAY %d  |  %d queued  |  %d of %d slots occupied"),
            Deck->GetIndex() + 1, QueueSize, Occupied, Deck->NumSlots());
        int32 Position = 0;
        for (ListIter<InboundSlot> Entry = Deck->GetRecoveryQueue(); ++Entry;)
        {
            ++Position;
            if (Ship* Fighter = Entry->GetShip())
                Lines += FString::Printf(TEXT("\n%d. %hs  |  %s"), Position, Fighter->GetName(),
                    Entry->Final() ? TEXT("Final approach") : Entry->Cleared() ? TEXT("Cleared") : TEXT("Waiting for clearance"));
        }
        for (int32 Index = 0; Index < Deck->NumSlots(); ++Index)
        {
            if (Ship* Fighter = Deck->GetShip(Index); Fighter && Deck->State(Index) != FlightDeck::CLEAR)
                Lines += FString::Printf(TEXT("\n%hs  |  %s"), Fighter->GetName(), *DescribeFlightOpsLocation(*Carrier, *Fighter));
        }
    }
    return FText::FromString(Lines);
}
