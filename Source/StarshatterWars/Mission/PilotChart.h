#pragma once
#include "NavigationDestination.h"
#include "Engine/GameInstance.h"
#include "Misc/ConfigCacheIni.h"
#include "StarshatterPlayerSubsystem.h"

struct FPilotChart
{
    FString Slot;
    TArray<FString> Avoid, Marks;
    explicit FPilotChart(const UGameInstance* Instance)
    {
        const auto* Players = Instance ? Instance->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
        if (!Players || !Players->HasLoaded() || !GConfig) return;
        Slot = Players->GetActiveSavedPlayerSlot();
        if (Slot.IsEmpty()) Slot = Players->GetSlotName();
        if (Slot.IsEmpty()) return;
        GConfig->GetArray(TEXT("Starshatter.ChartAvoid"), *Slot, Avoid, GGameUserSettingsIni);
        GConfig->GetArray(TEXT("Starshatter.ChartMarks"), *Slot, Marks, GGameUserSettingsIni);
    }
    static FString Key(const FNavigationDestination& D)
    {
        return FString::Printf(TEXT("%d/%s/%s/%s"), int32(D.Kind), *D.System, *D.Sector, *D.Name);
    }
    bool Blocks(const FString& Name) const
    {
        return Avoid.ContainsByPredicate([&](const FString& S){ return S.Equals(Name, ESearchCase::IgnoreCase); });
    }
    FText Toggle(const FNavigationDestination& D, bool bAvoid)
    {
        if (Slot.IsEmpty() || D.System.IsEmpty()) return INVTEXT("Load a pilot and select a destination first.");
        auto& List = bAvoid ? Avoid : Marks;
        const FString Value = bAvoid ? D.System : Key(D);
        const bool bAdded = !List.Remove(Value);
        if (bAdded) List.Add(Value);
        GConfig->SetArray(bAvoid ? TEXT("Starshatter.ChartAvoid") : TEXT("Starshatter.ChartMarks"), *Slot, List, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
        return FText::Format(bAvoid ? (bAdded ? INVTEXT("Avoiding {0}. Set a new route.") : INVTEXT("Allowed {0}. Set a new route.")) :
            (bAdded ? INVTEXT("Bookmarked {0}.") : INVTEXT("Removed bookmark for {0}.")), FText::FromString(bAvoid ? D.System : D.Label()));
    }
};
