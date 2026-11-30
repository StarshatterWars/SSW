#include "OpsTerminalDialogs.h"

#include "OrionSortieBoard.h"
#include "Ship.h"
#include "Sim.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

TSharedRef<SWidget> UOpsSortieDlg::RebuildWidget()
{
    auto Panel = SNew(SVerticalBox)
        + SVerticalBox::Slot().AutoHeight().Padding(10)
        [SNew(STextBlock).Text(IsSectorOrderOfBattle() ? INVTEXT("ALLIED SHIPS IN THIS SECTOR")
            : INVTEXT("ORION PILOT ROSTER"))]
        + SVerticalBox::Slot().FillHeight(1)
        [SNew(SScrollBox) + SScrollBox::Slot()[SAssignNew(Rows, SVerticalBox)]];
    LastSnapshot.Reset();
    RefreshRows(0, 0);
    Panel->RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateUObject(this, &UOpsSortieDlg::RefreshRows));
    return Panel;
}

EActiveTimerReturnType UOpsSortieDlg::RefreshRows(double, float)
{
    if (!Rows)
        return EActiveTimerReturnType::Stop;

    Sim* Simulation = Sim::GetSim();
    Ship* Player = Simulation ? Simulation->GetPlayerShip() : nullptr;
    if (IsSectorOrderOfBattle())
    {
        const TArray<FString> Ships = Player ? ReadOrionSectorOOB(*Player) : TArray<FString>();
        FString Snapshot = FString::Join(Ships, TEXT("\n"));
        if (Ships.IsEmpty()) Snapshot = TEXT("No allied ships in this sector.");
        if (Snapshot != LastSnapshot)
        {
            LastSnapshot = MoveTemp(Snapshot);
            Rows->ClearChildren();
            Rows->AddSlot().AutoHeight().Padding(10)
            [SNew(STextBlock).Text(FText::FromString(LastSnapshot))];
        }
        return EActiveTimerReturnType::Continue;
    }

    const TArray<FSortieRow> Live = Player && Player->GetCarrier()
        ? ReadOrionSortieBoard(*Player->GetCarrier(), GetGameInstance()) : TArray<FSortieRow>();
    FString Snapshot;
    for (const auto& Row : Live)
        Snapshot += FString::Printf(TEXT("%s|%s|%s|%s|%s|%s|%d|%d\n"), *Row.Pilot, *Row.Callsign, *Row.Rank, *Row.Fighter, *Row.Squadron, *Row.Status, Row.Kills, Row.Sorties);
    if (Live.IsEmpty())
        Snapshot = TEXT("No pilots assigned");
    if (Snapshot == LastSnapshot)
        return EActiveTimerReturnType::Continue;
    LastSnapshot = MoveTemp(Snapshot);

    FillOrionRosterTable(*Rows, Live);
    return EActiveTimerReturnType::Continue;
}

void UOpsSortieDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Rows.Reset();
}
