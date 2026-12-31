#pragma once
#include "CampaignFleet.h"
#include "GameStructs.h"

// Zero means normal service. Stored hulls carry -1 until a specific story
// assignment commissions them. Keep that receipt even after combat losses.
namespace YardReserve
{
    constexpr int32 Stored = -1;
    inline int32 Crisis(int32 CampaignId)
    {
        switch (CampaignId)
        {
        case 2: return 2291;
        case 3: return 3291;
        case 5: return 5291;
        default: return 0;
        }
    }
    inline bool IsMission(int32 Id) { return Id==2291 || Id==3291 || Id==5291; }
    inline int32 FleetNumber(int32 Id) { return Id==3291 ? 91 : 92; }
    inline bool Authorized(int32 CampaignId, int32 Id, EEMPIRE_NAME Empire)
    {
        if (!IsMission(Id) || Crisis(CampaignId)!=Id) return false;
        return Empire==(Id==2291 ? EEMPIRE_NAME::Dantari : Id==3291 ? EEMPIRE_NAME::Terellian : EEMPIRE_NAME::Marakan);
    }

    struct FSelection
    {
        FGuid Carrier, Escort;
        bool Valid() const { return Carrier.IsValid() && Escort.IsValid(); }
    };

    inline FSelection Select(const FCampaignFleetState& Fleet, int32 Id)
    {
        if (!IsMission(Id) || Crisis(Fleet.CampaignId)!=Id) return {};
        FSelection Result;
        for (const auto& Pair : Fleet.Hulls)
        {
            const auto& Hull=Pair.Value;
            if (Hull.ReserveMission==Id) return {};
            if (Hull.ReserveMission!=Stored || Hull.bDestroyed || Hull.bTransferred || Hull.bRepairing ||
                Hull.Region!=(Id==3291 ? TEXT("Jarnell") : TEXT("Marak"))) continue;
            const bool Carrier=Hull.Design==(Id==3291 ? FName(TEXT("AvengerCVL")) : FName(TEXT("VarkeshFCL")));
            if (!Carrier && !(Id==3291 ? (Hull.Design==TEXT("Asher") || Hull.Design==TEXT("Berents")) :
                (Hull.Design==TEXT("Volnaris") || Hull.Design==TEXT("Tiger")))) continue;
            FGuid& Slot=Carrier ? Result.Carrier : Result.Escort;
            if (!Slot.IsValid() || Hull.UnitKey < Fleet.Hulls.FindChecked(Slot).UnitKey) Slot=Pair.Key;
        }
        return Result;
    }

    inline FSelection Commission(FCampaignFleetState& Fleet, int32 Id, EEMPIRE_NAME Empire, bool CrisisPresented, bool Success)
    {
        if (!Success || !CrisisPresented || !Authorized(Fleet.CampaignId, Id, Empire)) return {};
        const auto Selected=Select(Fleet,Id);
        if (!Selected.Valid()) return {};
        for (const auto Key : {Selected.Carrier, Selected.Escort})
            Fleet.Hulls.FindChecked(Key).ReserveMission=Id;
        Fleet.bDirty=true;
        return Selected;
    }
}
