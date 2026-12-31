#pragma once
#include "Ship.h"
#include "SimShot.h"
#include "WeaponDesign.h"

namespace SSWPointDefence
{
// Test the relative path against the hull, not just the seeker lock. A
// missile fired down the boresight can hit a class it cannot lock onto.
inline bool Inbound(const Ship& Hull, const SimShot& Round)
{
    if (Round.IsPrimary() || Round.GetLife() <= 0 || Round.GetRegion()!=Hull.GetRegion() ||
        Round.IsDrone() || Round.IsDecoy() || Round.IsProbe() || Round.GetIFF()==Hull.GetIFF())
        return false;
    const auto* Spec=Round.GetDesign();
    if (!Spec || !Spec->guided || Spec->damage<=0 || Spec->decoy_type || !Hull.IsHostileTo(&Round))
        return false;
    const FVector Offset=Round.GetLocation()-Hull.GetLocation();
    const FVector Relative=Round.GetVelocity()-Hull.GetVelocity();
    const double Closing=-FVector::DotProduct(Offset,Relative);
    if (Closing<=0.) return false;
    if (Round.HasSeekerAssignment(&Hull)) return true;
    const double SpeedSq=Relative.SizeSquared();
    if (SpeedSq<UE_SMALL_NUMBER) return false;
    const double Time=FMath::Min(Closing/SpeedSq,double(Round.GetLife()));
    // Ship::HitBy can detonate an armed overshoot outside the hull.
    // Anticipate that envelope before arming so the mount can traverse.
    const double Envelope=Hull.GetRadius()+FMath::Max(double(Round.GetRadius()),double(Spec->GetLethalRadius()));
    if ((Offset+Relative*Time).SizeSquared()<=Envelope*Envelope) return true;
    // Just after release the inherited launcher velocity is a poor
    // predictor. Also test the powered flight path along the motor axis.
    if (Spec->thrust<=0. || Round.GetThrust()>=Spec->thrust || Round.GetMass()<=0.) return false;
    const double Horizon=FMath::Min(1.,double(Round.GetLife()));
    const double Force=FMath::Min(double(Spec->thrust),Round.GetThrust()+2500.*Horizon);
    const FVector Boosted=Relative+Round.GetCam().vpn()*(.5*Force*Horizon/Round.GetMass());
    const double T=FMath::Clamp(-FVector::DotProduct(Offset,Boosted)/FMath::Max(1.,Boosted.SizeSquared()),0.,double(Round.GetLife()));
    return T>0. && (Offset+Boosted*T).SizeSquared()<=Envelope*Envelope;
}

// An escort can screen its assigned hull even when a boresight launch
// has no seeker lock. Never use a stale assignment across region changes.
inline bool InboundToWard(const Ship& Escort, const SimShot& Round)
{
    const Ship* Ward=Escort.GetWard();
    return Ward && Ward!=&Escort && Ward->GetIFF()==Escort.GetIFF() &&
        Ward->GetRegion()==Escort.GetRegion() && !Ward->IsDead() && !Ward->IsDying() &&
        Inbound(*Ward,Round);
}
}
