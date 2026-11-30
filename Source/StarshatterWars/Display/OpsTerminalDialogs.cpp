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
            : INVTEXT("PILOT / AI CALLSIGN     |     KILLS     |     SORTIES FLOWN"))]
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

    const TArray<FSortieRow> Live = Player
        ? ReadOrionSortieBoard(Player->GetIFF(), GetGameInstance()) : TArray<FSortieRow>();
    FString Snapshot;
    for (const auto& Row : Live)
        Snapshot += FString::Printf(TEXT("%s|%d|%d\n"), *Row.Pilot, Row.Kills, Row.Sorties);
    if (Live.IsEmpty())
        Snapshot = TEXT("No pilot sorties recorded");
    if (Snapshot == LastSnapshot)
        return EActiveTimerReturnType::Continue;
    LastSnapshot = MoveTemp(Snapshot);

    Rows->ClearChildren();
    for (const auto& Row : Live)
        Rows->AddSlot().AutoHeight().Padding(10, 4)
        [SNew(SHorizontalBox)
            + SHorizontalBox::Slot().FillWidth(2)[SNew(STextBlock).Text(FText::FromString(Row.Pilot))]
            + SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text(FText::AsNumber(Row.Kills))]
            + SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text(FText::AsNumber(Row.Sorties))]];
    if (Live.IsEmpty())
        Rows->AddSlot().AutoHeight().Padding(10)[SNew(STextBlock).Text(INVTEXT("No pilot sorties recorded."))];
    return EActiveTimerReturnType::Continue;
}

void UOpsSortieDlg::ReleaseSlateResources(bool bReleaseChildren)
{
    Super::ReleaseSlateResources(bReleaseChildren);
    Rows.Reset();
}
