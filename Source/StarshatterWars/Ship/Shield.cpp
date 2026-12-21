/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	ORIGINAL AUTHOR AND STUDIO: John DiCamillo / Destroyer Studios LLC

	SUBSYSTEM:    Stars.exe
	FILE:         Shield.cpp
	AUTHOR:       Carlos Bott


	OVERVIEW
	========
	Shield system class
*/

#include "Shield.h"

#include "Math/UnrealMathUtility.h"
#include "Logging/LogMacros.h"

#include "SimShot.h"
#include "Ship.h"
#include "WeaponDesign.h"
#include "Game.h"
#include "GameStructs_System.h"

// +----------------------------------------------------------------------+

static int shield_value[] = {
	0, 2, 2, 3
};

// +----------------------------------------------------------------------+

Shield::Shield(EShieldType shield_type)
	: SimSystem(
		SYSTEM_CATEGORY::SHIELD,
		static_cast<int>(shield_type),
		"shield",
		shield_value[static_cast<int>(shield_type)],
		100,
		0)
	, shield_capacitor(false)
	, shield_bubble(false)
	, shield_factor(0.0f)
	, shield_level(0.0f)
	, shield_curve(0.05f)
	, shield_cutoff(0.0f)
	, requested_power_level(0.0f)
	, deflection_cost(1.0f)
{
    for (float& V:Charge) V=1.f;
	const int32 ShieldIndex = static_cast<int32>(shield_type);

	if (name.length() == 0)
	{
		name = "Shield";
	}

	if (abrv.length() == 0)
	{
		abrv = "SHLD";
	}

	power_flags = POWER_WATTS | POWER_CRITICAL;
	energy = 0.0f;
	power_level = 0.0f;
	shield_level = 0.0f;

	switch (shield_type)
	{
	case EShieldType::GRAV_SHIELD:
		capacity = 7.0e3f;
		sink_rate = 7.0e3f;
		SetShieldFactor(0.01f);
		break;

	case EShieldType::HYPER_SHIELD:
		capacity = 10.0e3f;
		sink_rate = 10.0e3f;
		SetShieldFactor(0.003f);
		break;

	case EShieldType::DEFLECTOR:
	default:
		capacity = 2.0e3f;
		sink_rate = 2.0e3f;
		SetShieldFactor(0.05f);
		break;
	}

	emcon_power[0] = 0;
	emcon_power[1] = 0;
	emcon_power[2] = 100;
}
// +----------------------------------------------------------------------+

Shield::Shield(const Shield& s)
	: SimSystem(s)
	, shield_capacitor(s.shield_capacitor)
	, shield_bubble(s.shield_bubble)
	, shield_factor(s.shield_factor)
	, shield_level(0.0f)
	, shield_curve(s.shield_curve)
	, shield_cutoff(s.shield_cutoff)
	, requested_power_level(0.0f)
	, deflection_cost(s.deflection_cost)
{
    Reserve=shield_capacitor ? 0.f : 2.f;
    if (!shield_capacitor) for (float& V:Charge) V=1.f;
	power_flags = s.power_flags;
	energy = 0.0f;
	power_level = 0.0f;
	shield_level = 0.0f;

	Mount(s);
}

// +--------------------------------------------------------------------+

Shield::~Shield()
{
}

void
Shield::SetShieldCapacitor(bool c)
{
    if (shield_capacitor != c) {
        Reserve=c ? 0.f : 2.f;
        for (float& V:Charge) V=c ? 0.f : 1.f;
    }
    shield_capacitor = c;

	if (shield_capacitor) {
		power_flags = POWER_CRITICAL;
		shield_curve = 0.05f;
	}
	else {
		power_flags = POWER_WATTS | POWER_CRITICAL;
		shield_curve = 0.25f;
	}
}

// +--------------------------------------------------------------------+

void
Shield::ExecFrame(double seconds)
{
	SimSystem::ExecFrame(seconds);

	if (power_level < requested_power_level) {
		power_level += (float)(seconds * 0.10);     // ten seconds to charge up

		if (power_level > requested_power_level)
			power_level = (float)requested_power_level;
	}
	else if (power_level > requested_power_level) {
		power_level -= (float)(seconds * 0.20);     // five seconds to power down

		if (power_level < requested_power_level)
			power_level = (float)requested_power_level;
	}

	if (power_level < 0.01f && !shield_capacitor) {
		shield_level = 0.0f;
        Supply = 0.f;
		energy = 0.0f;
	}
}

// +----------------------------------------------------------------------+

EShieldFacing Shield::Facing(const FVector& Local)
{
    const FVector Size=Local.GetAbs();
    if (Size.Z>=Size.X && Size.Z>=Size.Y) return Local.Z>=0 ? EShieldFacing::Bow : EShieldFacing::Stern;
    if (Size.X>=Size.Y) return Local.X>=0 ? EShieldFacing::Starboard : EShieldFacing::Port;
    return Local.Y>=0 ? EShieldFacing::Dorsal : EShieldFacing::Ventral;
}

EShieldFacing Shield::Incoming(Ship& Hull,SimShot* Shot,const FVector& Impact)
{
    FVector Approach=Impact-Hull.GetLocation();
    if (Shot) {
        const FVector From=Shot->IsBeam() ? Shot->GetOrigin()-Shot->GetLocation() :
            Hull.GetVelocity()-Shot->GetVelocity();
        if (!From.IsNearlyZero()) Approach=From;
    }
    const auto& Frame=Hull.GetCam();
    return Facing(FVector(FVector::DotProduct(Approach,Frame.vrt()),FVector::DotProduct(Approach,Frame.vup()),
        FVector::DotProduct(Approach,Frame.vpn())));
}

double Shield::FacingLevel(EShieldFacing Face) const
{
    const float Raw=Charge[static_cast<uint8>(Face)];
    if (!shield_capacitor) return 100.*FMath::Min(Supply,Raw);
    const double Cut=shield_cutoff>0 && shield_cutoff<.999f ? shield_cutoff : 0.;
    return 100.*FMath::Max(0.,(Raw-Cut)/(1.-Cut));
}

void Shield::RefreshLevel()
{
    double Sum=0.;
    for (int I=0;I<6;++I) Sum+=FacingLevel(EShieldFacing(I));
    shield_level=float(Sum/600.);
}

FString Shield::FacingReport() const
{
    return FString::Printf(TEXT("Shield %%    Bow %.0f    Stern %.0f    Port %.0f    Starboard %.0f    Dorsal %.0f    Ventral %.0f    Reserve %.0f"),
        FacingLevel(EShieldFacing::Bow),FacingLevel(EShieldFacing::Stern),FacingLevel(EShieldFacing::Port),
        FacingLevel(EShieldFacing::Starboard),FacingLevel(EShieldFacing::Dorsal),FacingLevel(EShieldFacing::Ventral),ReservePercent());
}

TArray<float> Shield::SaveFacings() const
{
    TArray<float> Result(Charge,6);
    Result.Add(.5f*Reserve);
    return Result;
}

void Shield::RestoreFacings(const TArray<float>& Values)
{
    if (Values.Num()!=6 && Values.Num()!=7) return;
    for (float V:Values) if (!FMath::IsFinite(V) || V<0.f || V>1.f) return;
    double Sum=0.;
    for (int I=0;I<6;++I) {Charge[I]=Values[I]; Sum+=Values[I];}
    Reserve=Values.Num()==7 ? 2.f*Values[6] : float(Sum/3.);
    if (shield_capacitor) energy=float(capacity*(Sum+Reserve)/8.);
    RefreshLevel();
}

void Shield::Reinforce(double Seconds)
{
    // Transfer up to one face per second across all breaches. Split simultaneous
    // requests proportionally rather than always reinforcing the bow first.
    float Need[6]{};
    float Total=0.f;
    for (int I=0;I<6;++I) {
        Need[I]=FMath::Max(0.f,1.f-Charge[I]);
        Total+=Need[I];
    }
    if (Total<=UE_SMALL_NUMBER || Seconds<=0.) return;
    const float Budget=FMath::Min(Total,float(Seconds));
    const float Shared=FMath::Min(Reserve,Budget);
    Reserve-=Shared;
    float Requests[6]{};
    float Demand[6][6]{};
    for (int I=0;I<6;++I) {
        const float Weight=Need[I]/Total;
        Charge[I]=FMath::Min(1.f,Charge[I]+Shared*Weight);
        if (Budget<=Shared || Charge[I]>=.75f) continue;
        const float Want=FMath::Min(.75f-Charge[I],(Budget-Shared)*Weight);
        float Available=0.f;
        for (int J=0;J<6;++J)
            if (I/2!=J/2) Available+=FMath::Max(0.f,Charge[J]-.75f);
        if (Available<=0.f) continue;
        for (int J=0;J<6;++J) {
            if (I/2==J/2) continue; // neither self nor opposite
            Demand[I][J]=FMath::Max(0.f,Charge[J]-.75f)*FMath::Min(1.f,Want/Available);
            Requests[J]+=Demand[I][J];
        }
    }
    for (int J=0;J<6;++J) {
        if (Requests[J]<=0.f) continue;
        const float Give=FMath::Min(Requests[J],FMath::Max(0.f,Charge[J]-.75f));
        Charge[J]-=Give;
        for (int I=0;I<6;++I) Charge[I]+=Give*(Demand[I][J]/Requests[J]);
    }
}

void Shield::Distribute(double Delivered,double Seconds)
{
    if (Game::Paused()) return;
    SimSystem::Distribute(Delivered,Seconds);
    double Total=Reserve;
    for (float V:Charge) Total+=V;
    if (!shield_capacitor) {
        Supply=sink_rate>0 ? FMath::Clamp(energy/sink_rate,0.f,1.f) : 0.f;
        energy=0.f;
    }
    const double Goal=shield_capacitor
        ? (capacity>0 ? FMath::Clamp(8.*energy/capacity,0.,8.) : 0.)
        : FMath::Min(8.,Total+FMath::Max(0.,Seconds)*Supply*.8);
    if (Goal>Total && Total<8.) {
        const double Gain=(Goal-Total)/(8.-Total);
        for (float& V:Charge) V+=float((1.-V)*Gain);
        Reserve+=float((2.-Reserve)*Gain);
    } else if (Goal<Total) {
        const float Scale=float(Goal/Total);
        for (float& V:Charge) V*=Scale;
        Reserve*=Scale;
    }
    if (Goal<8. && Goal>0.) Reinforce(Seconds*(shield_capacitor ? power_level : Supply));
    RefreshLevel();
}

double Shield::DeflectDamage(SimShot* Shot,double Damage,EShieldFacing Face)
{
    if (Damage<=0.) return Damage;
    const double Strength=FacingLevel(Face)*.01;
    if (Strength<=0.) return Damage;
    const double Pen=Shot && Shot->GetDesign() ? Shot->GetDesign()->GetPenetration() : 5.;
    const double Filter=FMath::Clamp(1.-GetShieldFactor()*Pen,0.,1.);
    const double Predicted=Damage*FMath::Pow(Strength,double(shield_curve))*Filter*FMath::Clamp(GetOperatingAvailability(),0.,1.);
    float& V=Charge[static_cast<uint8>(Face)];
    const double Pool=capacity/8.;
    if (Pool<=0.) return Damage;
    const double Cost=FMath::Max(0.,double(deflection_cost));
    // A direct generator is rated in watts, not a fixed packet of damage.
    // A fresh emitter retains its original filter. A depleted emitter can
    // only block its recovered fraction. Capacitor stores are finite joules.
    const double Absorbed=shield_capacitor
        ? (Cost>0. ? FMath::Min(Predicted,V*Pool/Cost) : Predicted)
        : FMath::Min(Predicted,Damage*double(V));
    V=float(FMath::Max(0.,V-Absorbed*Cost/Pool));
    if (shield_capacitor) energy=FMath::Max(0.f,energy-float(Absorbed*Cost));
    RefreshLevel();
    return Damage-Absorbed;
}

void
Shield::SetPowerLevel(double level)
{
	if (level > 100)      level = 100;
	else if (level < 0)   level = 0;

	level /= 100.0;

	if (requested_power_level != level) {
		// if the system is on emergency override power,
		// do not let the EMCON system use this method
		// to drop it back to normal power:
		if (power_level > 1.0f && level == 1.0) {
			requested_power_level = (float)power_level;
			return;
		}

		requested_power_level = (float)level;
	}
}

void
Shield::SetNetShieldLevel(int level)
{
	if (level > 100)      level = 100;
	else if (level < 0)   level = 0;

	requested_power_level = (float)(level / 100.0);
    power_level = requested_power_level;
    Supply = power_level;
    Reserve = shield_capacitor ? 2.f*power_level : 2.f;
    for (float& V:Charge) V=shield_capacitor ? power_level : 1.f;
    if (shield_capacitor) energy=capacity*power_level;
    RefreshLevel();
}

void
Shield::DoEMCON(int index)
{
	int e = GetEMCONPower(index);

	if (power_level * 100 > e || emcon != index) {
		if (e == 0) {
			SetPowerOff();
		}
		else if (emcon != index) {
			SetPowerOn();

			if (power_level * 100 > e)
				SetPowerLevel(e);
		}
	}

	emcon = index;
}
