#pragma once
#include <cmath>

namespace ShipTactics
{
    // Reserve turning distance inside 5 km and avoid switching on consecutive frames.
    constexpr bool RejoinEscort(double Range, double Outward, bool Returning)
    {
        if (Returning) return Range > 1800.;
        return Range >= 3600. || (Range >= 2200. && Range + 5.*Outward >= 4000.);
    }

    // A returning fighter can line up on an inbound threat without leaving
    // the screen. Preserve the original outbound and predicted turn limits.
    constexpr bool CanCoverOnReturn(double Gap, double Outward, double InwardCosine)
    {
        return Gap < 5000. && Outward < 0. &&
            (InwardCosine > .5 || !RejoinEscort(Gap, Outward, false));
    }

    // An omitted catalog value must not turn an opportunity scan into a zero-radius search.
    constexpr double CommitRange(double Authored) { return Authored > 0. ? Authored : 80000.; }

    // Solve |relative position + relative velocity * t| = projectile speed * t.
    // Return zero when no positive intercept exists within the round's travel budget.
    inline double LeadSeconds(double RangeSq, double RadialDot, double RelativeSpeedSq,
                              double Speed, double MaxRange)
    {
        if (!(Speed > 0. && RangeSq > 0. && MaxRange > 0.)) return 0.;
        const double D = RadialDot*RadialDot + (Speed*Speed-RelativeSpeedSq)*RangeSq;
        if (!(D >= 0.)) return 0.;
        const double Denominator = std::sqrt(D) - RadialDot;
        if (!(Denominator > 0.)) return 0.;
        const double Time = RangeSq / Denominator;
        return Time * Speed <= MaxRange ? Time : 0.;
    }

    // Compare actual threats before distance. Keep the current lock on close ties.
    constexpr double Priority(double Range, double Limit, bool OnWard, bool OnSelf,
                              bool SharedTarget, bool Current)
    {
        if (Range < 0. || Range > Limit || Limit <= 0.) return 0.;
        return (OnWard ? 7. : OnSelf ? 5. : SharedTarget ? 3. : 1.)
            + 1. - Range/Limit + (Current ? .15 : 0.);
    }

    // A feasible shot breaks ties inside a threat class. Never revive a rejected target.
    constexpr double WithSolution(double PriorityScore, double ForwardCosine)
    {
        if (PriorityScore <= 0. || ForwardCosine <= .5) return PriorityScore;
        return PriorityScore + .7 * (ForwardCosine - .5);
    }

    constexpr double LaunchFraction(bool Mine, bool Dropship, int Skill)
    {
        return Mine ? .75 : Dropship ? .5 + .2 * (2 - Skill) : .9;
    }

    // Prefer a sufficient salvo with little waste. Avoid expending the longest
    // range weapon or the final round for a marginal improvement.
    constexpr double MissileScore(double Range, double Minimum, double Reach, double Salvo,
                                  double Remaining, int Ammo, bool Current)
    {
        if (Ammo <= 0 || Range < Minimum || Range >= Reach || Range <= 0. ||
            Salvo <= 0. || Remaining <= 0.) return 0.;
        const double Useful = Salvo < Remaining ? Salvo : Remaining;
        return 3.*(Useful/Remaining) + Useful/Salvo + .3*(Range/Reach)
            + (Ammo > 1 ? .1 : 0.) + (Current ? .05 : 0.);
    }

    constexpr bool PreferIncoming(bool Threat, double Eta, double Range,
                                  bool OldThreat, double OldEta, double OldRange)
    {
        if (Threat != OldThreat) return Threat;
        if (Threat && Eta != OldEta) return Eta < OldEta;
        return Range < OldRange;
    }

    template<class Shot, class Vessel>
    bool MoreUrgent(Shot* Next, Shot* Current, Vessel* Observer)
    {
        if (!Next || Next->GetLife() <= 0) return false;
        if (!Current || Current->GetLife() <= 0) return true;
        return PreferIncoming(Next->IsTracking(Observer), Next->GetEta(),
            (Next->GetLocation()-Observer->GetLocation()).SizeSquared(),
            Current->IsTracking(Observer), Current->GetEta(),
            (Current->GetLocation()-Observer->GetLocation()).SizeSquared());
    }
}
