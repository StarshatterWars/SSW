#include "AirfieldOperations.h"
#include "JanekOperations.h"
#include "CampaignFleet.h"
#include "SimRegion.h"
#include "StarSystem.h"

namespace AirfieldOperations
{
using namespace JanekOperations;

static FlightDeck* Primary(const Ship& Base)
{
    return Base.IsGroundUnit() ? Base.GetFlightDeck(0) : nullptr;
}

bool Capture(Ship& Base, int32 Side)
{
    auto* Deck=Primary(Base);
    if (!Deck || Side<=0 || Base.IsDead() || Base.IsDying() || Base.GetIFF()==Side) return false;
    Base.SetIFF(Side);
    Deck->bFacilityChanged=true;
    return true;
}

bool Change(Ship& Base, int32 Mask, int32 RepairSide)
{
    auto* Deck=Primary(Base);
    if (!Deck || Mask<=0 || Mask>15 || RepairSide<0 || Base.IsDead() || Base.IsDying()) return false;
    FJanekAirfield Field{Base.GetIFF(),Deck->FacilityDamage};
    for (const auto Part : {EFacility::Runway,EFacility::Power,EFacility::Fuel,EFacility::Magazine})
    {
        if (!(Mask & uint8(Part))) continue;
        if (RepairSide) Field.Repair(RepairSide,Part);
        else Field.Disable(Part);
    }
    if (Field.Damage==Deck->FacilityDamage) return false;
    Deck->FacilityDamage=Field.Damage;
    Deck->bFacilityChanged=true;
    return true;
}

const TCHAR* Denial(const Ship& Base, int32 Side, bool Fuel, bool Magazine)
{
    const auto* Deck=Primary(Base);
    if (!Deck || !Deck->bFacilityChanged) return nullptr;
    return FJanekAirfield{Base.GetIFF(),Deck->FacilityDamage}.Restriction(Side,Fuel,Magazine);
}

static FString Key(const Ship& Base)
{
    const auto* Region=Base.GetRegion();
    if (!Region || !Region->GetSystem()) return {};
    return FString::Printf(TEXT("%hs/%hs/%hs"),Region->GetSystem()->GetName(),Region->GetName(),Base.GetName());
}

void Save(FCampaignFleetState& Fleet, const Ship& Base)
{
    const auto* Deck=Primary(Base);
    if (!Deck || !Deck->bFacilityChanged || Base.IsDead() || Base.IsDying()) return;
    const FString Id=Key(Base);
    if (Id.IsEmpty()) return;
    auto& Row=Fleet.Airfields.FindOrAdd(Id);
    Row.Owner=Base.GetIFF();
    Row.Damage=Deck->FacilityDamage;
}

void Restore(const FCampaignFleetState& Fleet, Ship& Base)
{
    auto* Deck=Primary(Base);
    if (!Deck || Fleet.Airfields.IsEmpty()) return;
    const auto* Row=Fleet.Airfields.Find(Key(Base));
    if (!Row || Row->Owner<0 || Row->Damage>15) return;
    if (Base.GetIFF()!=Row->Owner) Base.SetIFF(Row->Owner);
    Deck->FacilityDamage=Row->Damage;
    Deck->bFacilityChanged=true;
}
}
