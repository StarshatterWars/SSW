#pragma once
#include "EscortTactics.h"
#include "Ship.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "WeaponDesign.h"

namespace SSWEscort
{
// A dorsal battery covers the carrier from below. A ventral one covers
// from above. A mixed battery can use either half of the screen.
inline int CloseInSide(Ship& Hull)
{
    int Mask=0;
    for (ListIter<WeaponGroup> Groups=Hull.GetWeapons(); ++Groups;)
        for (ListIter<Weapon> Guns=Groups->GetWeapons(); ++Guns;)
            if (Guns->Design() && Guns->Design()->name=="Phalanx Cannon")
            {
                const double Height=Guns->GetMountRelativeLocation().Y;
                Mask |= Height>0. ? 1 : Height<0. ? 2 : 3;
            }
    return Mask==1 ? -1 : Mask==2 ? 1 : 0;
}

inline FVector StationOffset(const Ship& Hull, const Ship& Lead, int SectorIndex, double FormationRange)
{
    FVector D=Sector(SectorIndex);
    if (Lead.GetClassification()!=CLASSIFICATION::CARRIER) return D*FormationRange;
    // Clear the incoming plane by the escort collision envelope. Keep
    // transverse spacing for neighbouring stations and respect large hulls.
    // The inner screen must reach across the carrier centre with a
    // 5 km Phalanx. Preserve safety separation when large hulls cannot.
    const double Height=FMath::Max(Hull.GetRadius()+175.,FMath::Abs(D.Y)*FMath::Min(FormationRange,4200.));
    const double MinRange=Hull.GetRadius()+Lead.GetRadius()+350.;
    const double Horizontal=FMath::Max(MinRange,FMath::Clamp(FormationRange*.8,3400.,3700.));
    const double Factor=Horizontal/FMath::Sqrt(1.-D.Y*D.Y);
    return FVector(D.X*Factor,FMath::Sign(D.Y)*Height,D.Z*Factor);
}

inline int ReserveStation(Ship& Hull, uint16 Covered, uint16& Taken)
{
    const int Side=CloseInSide(Hull);
    const uint16 WrongSide=Side<0 ? 0xff00 : Side>0 ? 0x00ff : 0;
    const uint16 Opposite=uint16((Taken>>8)|(Taken<<8));
    int Index=GapForSlot(Covered|Taken|WrongSide|Opposite,0);
    if (Index<0) Index=GapForSlot(Covered|Taken|WrongSide,0);
    if (Index<0 && Side) Index=GapForSlot(Taken|WrongSide,0);
    if (Index<0) Index=GapForSlot(Covered|Taken,0);
    if (Index>=0) Taken|=uint16(1u<<Index);
    return Index;
}
}
