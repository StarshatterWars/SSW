#pragma once

#include "CoreMinimal.h"
#include "Serialization/Archive.h"
#include "Ship.h"
#include "FlightDeck.h"

// Mission-local state. Times are simulation seconds and cargo uses whole kg.
// Never write capture, damage or deliveries back to permanent ship designs.
namespace JanekOperations
{
// Apron-local metres. Use the measured, fully configured aircraft envelope,
// including any projecting stores and lowered landing gear supplied by the caller.
struct FDepartureRoute
{
    FVector Stand;
    FVector Boarding;
    double LaneWidth;
    double Height;
    double TurnRadius;

    static TOptional<FDepartureRoute> Select(const FVector& Size)
    {
        if (Size.ContainsNaN() || Size.GetMin()<=0.) return {};
        const double Radius=.5*FMath::Sqrt(Size.X*Size.X+Size.Y*Size.Y);
        if (Size.X<=24.2 && Size.Y<=19. && Size.Z<=7. && Radius<=15.5)
            return FDepartureRoute{{-20.75,-75.,0.},{12.,-75.,0.},22.,8.,15.5};
        if (Size.X<=112. && Size.Y<=84. && Size.Z<=22. && Radius<=70.)
            return FDepartureRoute{{-236.,-212.,0.},{-85.,-212.,0.},96.,24.,70.};
        return {};
    }

    FVector TowPosition(double Progress) const
    {
        const double T=FMath::Clamp(Progress,0.,1.);
        return FMath::Lerp(Stand,Boarding,T*T*(3.-2.*T));
    }
};

struct FPatrol
{
    int32 Id;
    int32 Side;
    double DistanceMetres;
    bool Available;
    bool SensorReady;
    bool CanShare;
};

struct FCoverage
{
    int32 Side;
    int32 Assigned=0;
    bool RelayOnline=true;
    double LastDetection=-1.;

    void SetRelay(bool Online)
    {
        if (RelayOnline==Online) return;
        RelayOnline=Online;
        Assigned=0;
        LastDetection=-1.;
    }

    void Assign(TConstArrayView<FPatrol> Candidates)
    {
        const FPatrol* Best=nullptr;
        if (!RelayOnline)
            for (const auto& P:Candidates)
            {
                if (!P.Available || !P.SensorReady || !P.CanShare || P.Side!=Side || P.Id<=0 ||
                    !FMath::IsFinite(P.DistanceMetres) || P.DistanceMetres<0.) continue;
                if (!Best || P.DistanceMetres<Best->DistanceMetres ||
                    (P.DistanceMetres==Best->DistanceMetres && P.Id<Best->Id)) Best=&P;
            }
        const int32 Next=Best ? Best->Id : 0;
        if (Next!=Assigned) LastDetection=-1.;
        Assigned=Next;
    }

    bool Report(int32 Source,double Time,bool Detected)
    {
        if (!Detected || !FMath::IsFinite(Time) || Time<0. || Time<LastDetection ||
            (RelayOnline ? Source!=0 : !Assigned || Source!=Assigned)) return false;
        LastDetection=Time;
        return true;
    }

    bool Fresh(double Now,double Lifetime) const
    {
        return LastDetection>=0. && Now>=LastDetection && Now-LastDetection<Lifetime;
    }
};

struct FConsignment
{
    int64 Journey;
    int32 Side;
    FString Destination;
    int32 LoadKg;
    double Deadline;
    int32 UnloadedKg=0;
    int32 CreditedKg=0;
    int32 LostKg=0;
    int32 DivertedKg=0;
    double LastUpdate=-1.;

    int32 Remaining() const { return LoadKg-UnloadedKg-LostKg-DivertedKg; }

    // The server reports cumulative unloads. Only the delta may enter stock.
    int32 Receive(int64 Id,int32 Owner,const FString& Port,int32 Total,double Now)
    {
        if (Id!=Journey || Owner!=Side || Port!=Destination || Total<=UnloadedKg ||
            Total>LoadKg-LostKg-DivertedKg || !FMath::IsFinite(Now) || Now<0. || Now<LastUpdate) return 0;
        const int32 Delta=Total-UnloadedKg;
        LastUpdate=Now;
        UnloadedKg=Total;
        if (Now<=Deadline) CreditedKg+=Delta;
        return Delta;
    }

    void Close(bool Diverted)
    {
        const int32 Left=Remaining();
        if (Diverted) DivertedKg+=Left;
        else LostKg+=Left;
    }

    friend FArchive& operator<<(FArchive& Ar,FConsignment& C)
    {
        return Ar << C.Journey << C.Side << C.Destination << C.LoadKg << C.Deadline
            << C.UnloadedKg << C.CreditedKg << C.LostKg << C.DivertedKg << C.LastUpdate;
    }
};

enum class EFacility : uint8 { Runway=1, Power=2, Fuel=4, Magazine=8 };
struct FJanekAirfield
{
    int32 Owner;
    uint8 Damage=0;
    void Disable(EFacility Facility) { Damage|=uint8(Facility); }
    void Capture(int32 Side) { Owner=Side; }
    void Repair(int32 Side,EFacility Facility)
    {
        if (Side==Owner) Damage&=~uint8(Facility);
    }
    const TCHAR* Restriction(int32 Side,bool Refuel,bool Rearm) const
    {
        if (Side!=Owner) return TEXT("Airfield controlled by opposing forces");
        if (Damage & uint8(EFacility::Runway)) return TEXT("Runway closed for repairs");
        if (Damage & uint8(EFacility::Power)) return TEXT("Ground power offline");
        if (Refuel && (Damage & uint8(EFacility::Fuel))) return TEXT("Fuel supply unavailable");
        if (Rearm && (Damage & uint8(EFacility::Magazine))) return TEXT("Magazine unavailable");
        return nullptr;
    }
    bool QueueSortie(FlightDeck& Deck,int32 Slot,bool Refuel,bool Rearm,FString& Denial) const
    {
        Denial.Reset();
        const Ship* Base=Deck.GetCarrier();
        const Ship* Fighter=Slot>=0 && Slot<Deck.NumSlots() ? Deck.GetShip(Slot) : nullptr;
        if (!Base || !Base->IsGroundUnit() || !Fighter || Base->GetIFF()!=Owner)
        {
            Denial=TEXT("No friendly aircraft and runway assigned");
            return false;
        }
        if (const TCHAR* Reason=Restriction(Fighter->GetIFF(),Refuel,Rearm))
        {
            Denial=Reason;
            return false;
        }
        if (Deck.Launch(Slot)) return true;
        Denial=TEXT("Runway or aircraft not ready");
        return false;
    }
    friend FArchive& operator<<(FArchive& Ar,FJanekAirfield& F) { return Ar << F.Owner << F.Damage; }
};
}
