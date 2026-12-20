#pragma once
#include "CoreMinimal.h"
#include "Mission.h"
#include "MissionElement.h"
#include "Instruction.h"
#include "GameStructs_System.h"

namespace SSWPackage
{
    struct FFlight
    {
        MissionElement* Element = nullptr;
        FString Name, Objective, EscortOf, Carrier;
        TArray<FString> Hulls;
        int32 Ready = 0, Required = 1, Hold = 0, Delay = 0;
        double Distance = 0., Elapsed = 0., Attack = -1., Hours = 0.;
        bool Boost = false;
        TArray<double> Arrival;
        FString Problem;

        void Warn(const TCHAR* Reason) { if (Problem.IsEmpty()) Problem = Reason; }
        void Leg(double Metres, double Speed, double Cruise, double Limit, double Wait, bool OnTarget)
        {
            if (!FMath::IsFinite(Metres) || Metres < 0. || !FMath::IsFinite(Wait) || Wait < 0.) {
                Warn(TEXT("Invalid route")); return;
            }
            if (Metres > 1.) {
                if (!FMath::IsFinite(Speed) || Speed <= 0.) { Warn(TEXT("Missing leg speed")); return; }
                if (Limit > 0. && Speed > Limit + .01) Warn(TEXT("Speed above flight envelope"));
                Boost |= Cruise > 0. && Speed > Cruise;
                Elapsed += Metres / Speed;
                Distance += Metres;
            }
            if (OnTarget && Attack < 0.) Attack = Elapsed;
            Elapsed += Wait;
        }
        double Reserve() const { return Hours > 0. ? 100. * (1. - (Hold + Delay + Elapsed)/(Hours * 3600.)) : -1.; }
    };

    struct FPlan
    {
        TArray<FFlight> Flights;
        double TimeOnTarget = 0.;
        bool Ready = false;
        FString Problem;

        void Schedule(int32 ExtraSeconds = 0)
        {
            Ready = false;
            Problem.Reset();
            TimeOnTarget = 0.;
            TSet<FString> Assigned;
            for (auto& F : Flights) {
                F.Delay = 0;
                if (F.Ready < F.Required) F.Warn(TEXT("Insufficient ready aircraft"));
                for (const auto& ID : F.Hulls) {
                    if (ID.IsEmpty()) continue;
                    if (Assigned.Contains(ID)) F.Warn(TEXT("Hull assigned twice"));
                    Assigned.Add(ID);
                }
                if (F.Attack >= 0.) TimeOnTarget = FMath::Max(TimeOnTarget, F.Attack + F.Hold);
            }
            if (!FMath::IsFinite(TimeOnTarget) || TimeOnTarget > 604800.) {
                Problem = TEXT("Route exceeds seven-day planning horizon"); return;
            }
            TimeOnTarget = FMath::CeilToDouble(TimeOnTarget) + FMath::Clamp(ExtraSeconds,0,3600);
            for (auto& F : Flights) {
                if (F.Attack >= 0.) F.Delay = FMath::Max(0,FMath::RoundToInt(TimeOnTarget - F.Attack) - F.Hold);
            }
            for (auto& F : Flights) {
                if (!F.EscortOf.IsEmpty() && F.Attack < 0.) {
                    for (const auto& Parent : Flights)
                        if (Parent.Name.Equals(F.EscortOf,ESearchCase::IgnoreCase) && Parent.Attack >= 0.) {
                            F.Delay = FMath::Max(0, Parent.Hold + Parent.Delay - F.Hold);
                            if (F.Hold > Parent.Hold + Parent.Delay) F.Warn(TEXT("Escort cannot join in time"));
                            F.Elapsed = FMath::Max(F.Elapsed,Parent.Elapsed);
                            break;
                        }
                }
                if (F.Hours > 0. && F.Reserve() < 20.) F.Warn(TEXT("Below 20% estimated reserve"));
                if (Problem.IsEmpty() && !F.Problem.IsEmpty()) Problem = F.Name + TEXT(" - ") + F.Problem;
            }
            Ready = Problem.IsEmpty() && Flights.Num() > 0;
        }
    };

    inline FString Label(const char* Value)
    {
        return Value ? FString(UTF8_TO_TCHAR(Value)).TrimStartAndEnd() : FString();
    }

    inline FFlight Describe(MissionElement& Element)
    {
        FFlight F;
        F.Element = &Element;
        F.Name = Label(Element.GetName());
        F.Carrier = Label(Element.GetCarrier());
        F.Ready = FMath::Max(0,Element.Count() - Element.DeadCount() - Element.MaintCount());
        F.Hold = FMath::Max(0,Element.HoldTime());
        for (int32 I=0; I<Element.Count(); ++I) {
            const FString ID = Label(Element.GetRegistry(I)).ToUpper();
            if (!ID.IsEmpty() && ID != TEXT("0") && ID != TEXT("-")) F.Hulls.Add(ID);
        }
        const auto* Design = Element.GetShipDesign();
        if (!Design) { F.Warn(TEXT("Missing design")); return F; }
        for (const auto& Source : Design->Power) {
            if (Source.Fuel > 0. && Source.Type != EPowerSource::BATTERY &&
                Source.Type != EPowerSource::AUXILIARY) {
                F.Hours = Source.Fuel;
                break;
            }
        }
        const double Cruise = Design->Vlimit;
        const bool HasBoost = Design->Drive.ContainsByPredicate([](const FShipDrive& D) { return D.Augmenter > 0.f; });
        const double Limit = Design->ShipName.Equals(TEXT("Falcon"),ESearchCase::IgnoreCase) ?
            500. : HasBoost ? Cruise*1.5 : Cruise;
        FVector From = Element.GetLocation();
        FString Region = Label(Element.GetRegion());
        ListIter<Instruction> Orders = Element.GetObjectives();
        while (++Orders) {
            if (Orders->GetAction()==EInstruction::Escort || Orders->GetAction()==EInstruction::Defend)
                F.EscortOf=Label(Orders->GetTargetName());
        }
        ListIter<Instruction> It = Element.NavList();
        while (++It) {
            const auto* N = It.value();
            if (!N) continue;
            const auto Action = N->GetAction();
            const FString NextRegion = Label(N->GetRegionName());
            const bool Transfer = Action == EInstruction::Quantum || Action == EInstruction::Farcast ||
                (!NextRegion.IsEmpty() && !Region.IsEmpty() && !NextRegion.Equals(Region, ESearchCase::IgnoreCase));
            const bool Attack = Action == EInstruction::Strike || Action == EInstruction::Assault ||
                Action == EInstruction::Intercept || Action == EInstruction::Recon || Action == EInstruction::Target;
            if (Action == EInstruction::Escort || Action == EInstruction::Defend)
                F.EscortOf = Label(N->GetTargetName());
            if (Attack && F.Attack < 0.) F.Objective = Label(N->GetTargetName());
            const FVector To = N->GetLocation();
            if (Transfer) F.Warn(TEXT("Transfer time unknown"));
            else F.Leg(FVector::Distance(From,To), N->GetSpeed(), Cruise, Limit, N->GetHoldTime(), Attack);
            if (!NextRegion.IsEmpty()) Region = NextRegion;
            F.Arrival.Add(F.Problem.IsEmpty() ? F.Elapsed - FMath::Max(0.,N->GetHoldTime()) : -1.);
            From = To;
        }
        return F;
    }

    inline FPlan Build(Mission& Assignment, MissionElement& Selected, int32 ExtraSeconds)
    {
        FPlan Plan;
        const FFlight Focus = Describe(Selected);
        TArray<FFlight> Candidates;
        ListIter<MissionElement> It = Assignment.GetElements();
        while (++It) {
            auto* E = It.value();
            if (!E || E == &Selected || E->GetIFF() != Selected.GetIFF() || E->IsSquadron() ||
                E->IsGroundUnit() || E->IsStatic() || !E->NavList().size()) continue;
            Candidates.Add(Describe(*E));
        }
        Plan.Flights.Add(Focus);
        if (!Focus.Objective.IsEmpty()) {
            for (auto& F : Candidates)
                if (F.Objective.Equals(Focus.Objective, ESearchCase::IgnoreCase)) Plan.Flights.Add(F);
        }
        for (const auto& F : Candidates) {
            if (F.EscortOf.IsEmpty() || F.Attack >= 0.) continue;
            if (Plan.Flights.ContainsByPredicate([&](const FFlight& Lead){
                return Lead.Attack >= 0. && Lead.Name.Equals(F.EscortOf,ESearchCase::IgnoreCase);
            })) Plan.Flights.Add(F);
        }
        Plan.Schedule(ExtraSeconds);
        return Plan;
    }

    inline bool CanApply(const Mission& Assignment, const FPlan& Plan)
    {
        if (!Plan.Ready || Plan.Flights.IsEmpty() || Plan.Flights[0].Attack < 0. ||
            Assignment.IsScripted() || Assignment.IsStoryMission() || Assignment.IsActive() ||
            Assignment.IsComplete() || Assignment.GetIdentity()==102) return false;
        return Assignment.IsTemplate() || Assignment.IsRegionalAgentMission() || Assignment.IsFreeFlight();
    }

    // Rebuild and validate before calling. Never partially update a package.
    inline bool Apply(Mission& Assignment, const FPlan& Plan)
    {
        if (!CanApply(Assignment, Plan)) return false;
        for (const auto& F : Plan.Flights)
            if (!F.Element || !Assignment.GetElements().contains(F.Element) || F.Element->HoldTime() != F.Hold ||
                F.Element->GetIFF() != Plan.Flights[0].Element->GetIFF()) return false;
        for (const auto& F : Plan.Flights) F.Element->SetHoldTime(F.Hold + F.Delay);
        return true;
    }
}

namespace SSWPackage
{
    inline FString Clock(double Seconds)
    {
        if (!FMath::IsFinite(Seconds) || Seconds < 0. || Seconds > 604800.) return TEXT("--");
        const int32 T = FMath::RoundToInt(Seconds);
        return FString::Printf(TEXT("T+%02d:%02d:%02d"),T/3600,(T/60)%60,T%60);
    }

    inline FString DescribePlan(const FPlan& Plan, bool Authorized, bool Editable)
    {
        if (Plan.Flights.IsEmpty()) return TEXT("No scheduled flights");
        const auto& Lead = Plan.Flights[0];
        const bool Timed = Lead.Attack >= 0.;
        FString Note;
        if (!Plan.Problem.IsEmpty()) Note = TEXT("CHECK   ") + Plan.Problem;
        else if (!Timed) Note = TEXT("Route preview only");
        else if (!Authorized) Note = TEXT("Preview only. A qualified flight lead on the host can synchronise.");
        else if (!Editable) Note = TEXT("Authored or active schedule locked");
        else Note = TEXT("SYNC sets departure holds for the listed flights.");
        FString Report = Note + TEXT("\n");
        if (Timed && Plan.Ready) Report += TEXT("On target   ") + Clock(Plan.TimeOnTarget) + TEXT("\n");
        if (!Lead.Objective.IsEmpty()) Report += TEXT("Objective   ") + Lead.Objective + TEXT("\n");
        for (const auto& F : Plan.Flights) {
            Report += FString::Printf(TEXT("\n%s    %d ready\n"),*F.Name,F.Ready);
            if (!F.EscortOf.IsEmpty()) Report += TEXT("Escort   ") + F.EscortOf + TEXT("\n");
            if (!F.Problem.IsEmpty()) { Report += F.Problem + TEXT("\n"); continue; }
            if (F.Arrival.IsEmpty()) { Report += TEXT("No waypoints\n"); continue; }
            Report += FString::Printf(TEXT("Depart %s    %.1f km%s\n"),*Clock(F.Hold+F.Delay),
                F.Distance*.001,F.Boost ? TEXT("    AUG") : TEXT(""));
            Report += F.Hours > 0. ? FString::Printf(TEXT("Est. fuel after route   %.0f%%\n"),F.Reserve()) :
                FString(TEXT("Fuel estimate unavailable\n"));
        }
        if (!Lead.Arrival.IsEmpty()) {
            Report += TEXT("\nSELECTED FLIGHT   /   ETA\n");
            for (int32 I=0; I<Lead.Arrival.Num(); ++I) {
                const double ETA = Lead.Arrival[I];
                Report += FString::Printf(TEXT("%02d    %s\n"), I+1, *Clock(ETA < 0. ? -1. : Lead.Hold+Lead.Delay+ETA));
            }
        }
        return Report + TEXT("\nEstimates use planned speeds and full-power endurance. Deck queues and combat may change arrival.");
    }
}
