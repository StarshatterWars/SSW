#pragma once
#include "Campaign.h"
#include "CampaignFleet.h"
#include "CombatGroup.h"
#include "CombatUnit.h"

namespace HighlandBlockade
{
struct FProgress
{
    uint8 Cleared = 0;
    bool bUdelDestroyed = false;
    bool Complete() const { return Cleared == 31 && bUdelDestroyed; }
    FString Status() const
    {
        FString Remaining;
        for (int32 I=0; I<5; ++I)
            if (!(Cleared & (1 << I))) Remaining += FString::Printf(TEXT(" %c"),'A'+I);
        return FString::Printf(TEXT("Break the Blockade\nTrellis minefields remaining%s\nUdel (805)    %s"),
            Remaining.IsEmpty() ? TEXT("    None") : *Remaining,
            bUdelDestroyed ? TEXT("Destroyed") : TEXT("Outstanding"));
    }
};

inline FProgress Read(Campaign& Story)
{
    FProgress Result;
    const auto& Fleet = Story.GetPersistentFleet();
    for (int32 I=0; I<5; ++I)
    {
        auto* Group = Story.FindGroup(2,int32(ECOMBATGROUP_TYPE::MINEFIELD),I+1);
        if (!Group) continue;
        const FString Name = FString::Printf(TEXT("Minefield %c"),'A'+I);
        auto* Unit = Group->FindUnit(TCHAR_TO_UTF8(*Name));
        if (Unit && (Fleet.ClearedMinefields.Contains(FCampaignFleet::UnitKey(*Unit)) ||
                     (Unit->GetCount()>0 && Unit->DeadCount()>=Unit->GetCount())))
            Result.Cleared |= uint8(1 << I);
    }
    auto* Group = Story.FindGroup(2,int32(ECOMBATGROUP_TYPE::DESTROYER_SQUADRON),6);
    auto* Udel = Group ? Group->FindUnit("Udel") : nullptr;
    if (Udel && FCStringAnsi::Strcmp(Udel->GetRegistryNumber().data(),"805")==0)
    {
        Result.bUdelDestroyed = Udel->GetCount()==1 && Udel->DeadCount()==1;
        if (const auto* Slots=Fleet.Units.Find(FCampaignFleet::UnitKey(*Udel)))
            for (const FGuid& Key:Slots->HullIds)
                if (const auto* Hull=Fleet.Hulls.Find(Key); Hull && Hull->bDestroyed && Hull->Name==TEXT("Udel"))
                    Result.bUdelDestroyed=true;
    }
    return Result;
}
}
