#pragma once
#include "CoreMinimal.h"

class Ship;
class SimSystem;

namespace SSWEscort
{
    // Acquire the required escort in the same simulation turn as the strike.
    // Rollback must return every held airframe before trying the next request.
    template<class Flight, class Acquire, class Release>
    bool CompletePackage(Flight*& Strike, bool NeedsCover, Flight*& Cover, Acquire ReservePair, Release Cancel)
    {
        Cover = nullptr;
        if (!Strike) return false;
        if (!NeedsCover) return true;
        Cover = ReservePair();
        if (Cover) return true;
        Cancel(Strike);
        Strike = nullptr;
        return false;
    }

    enum class EPatrolDecision : uint8 { Monitor, HostileHold, Engage };

    // A patrol boundary limits pursuit. It never turns a neutral into an enemy.
    inline EPatrolDecision PatrolDecision(bool Fresh, bool Hostile, double DistanceSq,
        bool Immediate, bool Returning, bool Authorized)
    {
        if (!Hostile) return EPatrolDecision::Monitor;
        if (!Fresh || !Authorized || (!Immediate && (Returning || DistanceSq > 50000. * 50000.)))
            return EPatrolDecision::HostileHold;
        return EPatrolDecision::Engage;
    }

    SimSystem* SelectFighterAimPoint(Ship* Victim, Ship* Ward);

    // Prefer imminent threats to the carrier over a more distant strike.
    // All kinematics are observations relative to the defended ship.
    inline double DispatchPriority(FVector Offset,FVector RelativeVelocity,bool Attacking,bool Objective)
    {
        const double Range=Offset.Size();
        const double Closing=-FVector::DotProduct(Offset.GetSafeNormal(),RelativeVelocity);
        const bool Imminent=Closing>0. && Range<Closing*60. &&
            (Offset+RelativeVelocity*(Range/Closing)).Size()<5000.;
        return (Attacking ? 8. : 0.) + (Imminent ? 4. : 0.) +
            (Objective ? 2. : 0.) + 1./(1.+Range/10000.);
    }

    // Slots are recomputed from surviving, active aircraft. One pair probes;
    // with only two left, one always remains on station.
    inline bool MayInvestigate(int32 Slot, int32 Available)
    {
        return Slot >= 0 && Slot < FMath::Min(2, Available - 1);
    }

    inline bool MayPursue(bool Scout, bool Rejoining, double Separation, double Radius, bool Immediate)
    {
        if (Immediate) return true;
        return Scout && Radius > 0. && Separation <= Radius * (Rejoining ? .35 : .85);
    }

    // Eight bearings per hemisphere. Stable tie breaks keep escorts on station.
    inline FVector Sector(int32 I)
    {
        const double Angle = (I % 8) * UE_PI / 4.;
        const double Pitch = (I < 8 ? -1. : 1.) * UE_PI / 9.;
        return FVector(FMath::Sin(Angle)*FMath::Cos(Pitch),FMath::Sin(Pitch),FMath::Cos(Angle)*FMath::Cos(Pitch));
    }

    inline int32 GapForSlot(uint16 Covered, int32 Slot)
    {
        // Distribute adjacent slots across opposite sides before adjacent bearings.
        for (int I : {2,6,0,4,10,14,8,12,1,5,3,7,9,13,11,15})
            if (!(Covered & (1u << I)) && Slot-- == 0) return I;
        return -1;
    }

    inline bool SectorInArc(FVector Local, double Height, double Left, double Right, double Bottom, double Top)
    {
        if (Height*Local.Y < 0.) return false;
        const double Az=FMath::Atan2(Local.X,Local.Z);
        const double El=FMath::Asin(FMath::Clamp(Local.Y,-1.,1.));
        return Az >= Left && Az <= Right && El >= Bottom && El <= Top;
    }

    // Simulation axes: lateral, vertical, longitudinal. Spread successive pairs around the hull.
    inline FVector Station(int32 Index, double HullRadius)
    {
        const int32 Slot = FMath::Max(0, Index - 1);
        const double Side = Slot % 2 ? 1. : -1.;
        const double End = (Slot / 2) % 2 ? -1. : 1.;
        const double Range = HullRadius + 1800. + 900. * (Slot / 4);
        return FVector(Side * Range, Side * End * 350., End * Range * .75);
    }

    inline double Threat(double Distance, double WardDistance, double Limit, bool AttackingWard,
                         bool AttackingSelf, bool Closing, bool Current)
    {
        if (Limit <= 0 || Distance > Limit || WardDistance > Limit)
            return 0;
        const double Priority = AttackingWard ? 6. : AttackingSelf ? 3. :
            (Closing && WardDistance < FMath::Min(8000., Limit * .5)) ? 1. : 0.;
        return Priority > 0 ? Priority + 1. - (.7 * WardDistance + .3 * Distance) / Limit +
            (Current ? .15 : 0.) : 0.;
    }
}
