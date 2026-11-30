#include "OrionSortieBoard.h"

#include "Engine/GameInstance.h"
#include "Ship.h"
#include "SimEvent.h"
#include "SimRegion.h"
#include "StarshatterPlayerSubsystem.h"

TArray<FSortieRow> ReadOrionSortieBoard(int AlliedIFF, UGameInstance* Instance)
{
    TArray<FSortieRow> Rows;
    for (int32 Index = 0; Index < ShipStats::NumStats(); ++Index)
    {
        ShipStats* Stats = ShipStats::GetStats(Index);
        if (!Stats || Stats->GetIFF() != AlliedIFF)
            continue;
        const auto Class = static_cast<CLASSIFICATION>(Stats->GetShipClass());
        if (!Stats->IsPlayer() && Class != CLASSIFICATION::FIGHTER && Class != CLASSIFICATION::LCA)
            continue;
        int32 Kills = 0;
        int32 Sorties = 0;
        for (int32 EventIndex = 0; EventIndex < Stats->GetEvents().size(); ++EventIndex)
        {
            const SimEvent* Event = Stats->GetEvents().at(EventIndex);
            if (!Event) continue;
            if (Event->GetEvent() == ESimEvent::LAUNCH) ++Sorties;
            if (Event->GetEvent() == ESimEvent::GUNS_KILL || Event->GetEvent() == ESimEvent::MISSILE_KILL) ++Kills;
        }
        FString Name = UTF8_TO_TCHAR(Stats->GetName());
        if (Stats->IsPlayer())
            if (const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr)
                Name = Players->GetPlayerInfo().GetRankedDisplayName();
        Rows.Add({MoveTemp(Name), Kills, Sorties});
    }

    Rows.Sort([](const FSortieRow& A, const FSortieRow& B)
    {
        if (A.Kills != B.Kills) return A.Kills > B.Kills;
        if (A.Sorties != B.Sorties) return A.Sorties > B.Sorties;
        return A.Pilot < B.Pilot;
    });

    return Rows;
}

TArray<FString> ReadOrionSectorOOB(Ship& Observer)
{
    TArray<FString> Rows;
    SimRegion* Sector = Observer.GetRegion();
    if (!Sector)
        return Rows;

    ListIter<Ship> Ships = Sector->GetShips();
    while (++Ships)
    {
        const Ship* Vessel = Ships.value();
        if (Vessel && !Vessel->IsDead() && Vessel->GetIFF() == Observer.GetIFF() &&
            !Vessel->IsStatic())
            Rows.Add(FString::Printf(TEXT("%s  /  %s"), UTF8_TO_TCHAR(Vessel->GetName()),
                UTF8_TO_TCHAR(Vessel->GetShipClassName())));
    }
    Rows.Sort();
    return Rows;
}
