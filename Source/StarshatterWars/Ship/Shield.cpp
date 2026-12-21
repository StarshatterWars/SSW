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
	if (shield_capacitor != c)
        for (float& V:Charge) V=c ? 0.f : 1.f;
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
    return FString::Printf(TEXT("Shield %%    Bow %.0f    Stern %.0f    Port %.0f    Starboard %.0f    Dorsal %.0f    Ventral %.0f"),
        FacingLevel(EShieldFacing::Bow),FacingLevel(EShieldFacing::Stern),FacingLevel(EShieldFacing::Port),
        FacingLevel(EShieldFacing::Starboard),FacingLevel(EShieldFacing::Dorsal),FacingLevel(EShieldFacing::Ventral));
}

TArray<float> Shield::SaveFacings() const
{
    return TArray<float>(Charge,6);
}

void Shield::RestoreFacings(const TArray<float>& Values)
{
    if (Values.Num()!=6) return;
    for (float V:Values) if (!FMath::IsFinite(V) || V<0.f || V>1.f) return;
    double Sum=0.;
    for (int I=0;I<6;++I) {Charge[I]=Values[I]; Sum+=Values[I];}
    if (shield_capacitor) energy=float(capacity*Sum/6.);
    RefreshLevel();
}

void Shield::Distribute(double Delivered,double Seconds)
{
    if (Game::Paused()) return;
    SimSystem::Distribute(Delivered,Seconds);
    if (shield_capacitor) {
        double Total=0.;
        for (float V:Charge) Total+=V;
        const double Goal=capacity>0 ? FMath::Clamp(6.*energy/capacity,0.,6.) : 0.;
        // Distribute only the energy change. Unstruck sectors retain their charge.
        if (Goal>Total && Total<6.) {
            const double Gain=(Goal-Total)/(6.-Total);
            for (float& V:Charge) V+=float((1.-V)*Gain);
        } else if (Goal<Total) {
            for (float& V:Charge) V*=float(Goal/Total);
        }
    } else {
        Supply=sink_rate>0 ? FMath::Clamp(energy/sink_rate,0.f,1.f) : 0.f;
        energy=0.f;
        // Direct-powered shields restore a breached face over the normal ten-second ramp.
        for (float& V:Charge) V=FMath::Min(1.f,V+float(FMath::Max(0.,Seconds)*Supply*.1));
    }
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
    const double Pool=capacity/6.;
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
