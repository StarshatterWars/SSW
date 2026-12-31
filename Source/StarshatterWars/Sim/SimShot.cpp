/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         SimShot.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Laser and Missile class
*/

#include "SimShot.h"
#include "SimRegion.h"

// Unreal logging:
#include "Logging/LogMacros.h"

// Minimal Unreal include for FVector math:
#include "Math/UnrealMathUtility.h"

// Starshatter / nGen includes:
#include "Weapon.h"
#include "SeekerAI.h"
#include "Sim.h"
#include "Ship.h"
#include "SimEvent.h"
#include "WeaponGroup.h"
#include "ShipActor.h"
#include "WorldPresentationScale.h"
#include "AudioConfig.h"
#include "AudioRouting.h"
#include "Components/AudioComponent.h"
#include "TerrainRegion.h"
#include "Terrain.h"
#include "Game.h"
#include "Bolt.h"
#include "BeamWeaponActor.h"
#include "MiningCrystalCatalog.h"
#include "Solid.h"
#include "SimLight.h"
#include "Sound.h"

// NOTE: Bitmap removed (render assets are Unreal-side in SSW_UE55).

// +--------------------------------------------------------------------+

DEFINE_LOG_CATEGORY_STATIC(LogStarshatterSimShot, Log, All);

bool SimShot::SetMiningCrystal(FName Crystal)
{
    if(!design || !design->IsMiningLaser() || (Sim::GetSim() && !Sim::GetSim()->HasSimulationAuthority()))return false;
    if(!Crystal.IsNone() && !FMiningCrystalCatalog::Get().Find(Crystal))return false;
    MiningCrystal=Crystal;return true;
}

// Helper: Starshatter-style random in [Min, Max], inclusive-ish.
// (Replaces Random.h / Random(...) from legacy code.)
static double SSRandRange(const double Min, const double Max)
{
	return Min + (Max - Min) * (double)FMath::FRand();
}

// +--------------------------------------------------------------------+

SimShot::SimShot(const FVector& pos, const Camera& shot_cam, WeaponDesign* dsn, const Ship* ship)
	: owner(ship),
	charge(1.0f),
	offset(1.0e5f),
	altitude_agl(-1.0e6f),
	eta(0),
	first_frame(true),
	hit_target(false),
	design(dsn)
{
	obj_type = ESimObject::SHOT;
	type = design->type;
	primary = design->primary;
	beam = design->beam;
	base_damage = design->damage;
	armed = false;

	radius = 10.0f;

	if (primary || design->decoy_type || !design->guided) {
		straight = true;
		armed = true;
	}

	cam.Clone(shot_cam);

	life = design->life;
	velocity = cam.vpn() * (double)design->speed;

	MoveTo(pos);
	// FVector's default constructor does not initialize coordinates. Collision
	// queries can run before the first movement step, so start with a valid segment.
	origin = pos;

	if (beam)
		origin = pos + (shot_cam.vpn() * -design->length);

    // Niagara actors own bolts, beams and sprite-style projectiles. Retain only
    // authored solid geometry whose radius participates in legacy collision.
    if(design->graphic_type==Graphic::SOLID && design->shot_model)
    {
        Solid* Model=new Solid;Model->UseModel(design->shot_model);
        rep=Model;radius=rep->Radius();rep->MoveTo(pos);
    }

    // Unreal bolt presentation is owned by the runtime subsystem, using this
    // shot's converted position, impact and lifetime. Do not spawn an independent
    // moving actor here in legacy simulation coordinates.

	light = 0;

	if (design->light > 0) {
		light = new SimLight(design->light);
		light->SetColor(design->light_color);
	}

	mass = design->mass;
	drag = design->drag;
	thrust = 0.0f;

	dr_drg = design->roll_drag;
	dp_drg = design->pitch_drag;
	dy_drg = design->yaw_drag;

	SetAngularRates((float)design->roll_rate, (float)design->pitch_rate, (float)design->yaw_rate);

	if (owner) {
		iff_code = (BYTE)owner->GetIFF();
		Observe((SimObject*)owner);
	}

	sprintf_s(name, "SimShot(%s)", design->name.data());
}

// +--------------------------------------------------------------------+

SimShot::~SimShot()
{

	if (auto* Audio = BeamAudio.Get()) Audio->Stop();
}

// +--------------------------------------------------------------------+

const char*
SimShot::GetDesignName() const
{
	return design->name;
}

// +--------------------------------------------------------------------+

void
SimShot::SetCharge(float c)
{
	charge = c;

	// trim beam life to amount of energy available:
	if (beam)
		life = design->life * charge / design->charge;
}

void
SimShot::SetFuse(double seconds)
{
	if (seconds > 0 && !beam)
		life = seconds;
}

// +--------------------------------------------------------------------+

void
SimShot::SeekTarget(SimObject* target, SimSystem* sub)
{
	if (dir && !primary) {
		SeekerAI* seeker = (SeekerAI*)dir;
		SimObject* old_target = seeker->GetTarget();

		if (old_target && old_target->GetType() == ESimObject::SHIP) {
			Ship* tgt_ship = (Ship*)old_target;
			tgt_ship->DropThreat(this);
		}
	}

	delete dir;
	dir = 0;

	if (target && life>0) {
		SeekerAI* seeker = new SeekerAI(this);
		seeker->SetTarget(target, sub);
		seeker->SetPursuit(design->guided);
		seeker->SetDelay(1);

		dir = seeker;

		if (!primary && target->GetType() == ESimObject::SHIP) {
			Ship* tgt_ship = (Ship*)target;
			tgt_ship->AddThreat(this);
		}
	}
}

// Salvo reservations begin at launch, before guidance activates.
SimObject* SimShot::SeekerAssignment() const
{
    // A launch-delay assignment also needs uninterrupted collision steps.
    return dir && !primary ? static_cast<SeekerAI*>(dir)->GetTarget() : nullptr;
}

bool SimShot::HasSeekerAssignment(const Ship* Target) const
{
    return Target && SeekerAssignment() == Target;
}

bool
SimShot::IsTracking(Ship* tgt) const
{
	return tgt && (GetTarget() == tgt);
}

SimObject*
SimShot::GetTarget() const
{
	if (dir) {
		SeekerAI* seeker = (SeekerAI*)dir;

		if (seeker->GetDelay() <= 0)
			return seeker->GetTarget();
	}

	return 0;
}

bool
SimShot::IsFlak() const
{
	return design && design->flak;
}

// +--------------------------------------------------------------------+

bool
SimShot::IsHostileTo(const SimObject* o) const
{
	if (o) {
		if (o->GetType() == ESimObject::SHIP) {
			Ship* s = (Ship*)o;

			if (s->IsRogue())
				return true;

			if (s->GetIFF() > 0 && s->GetIFF() != GetIFF())
				return true;
		}

		else if (o->GetType() == ESimObject::SHOT || o->GetType() == ESimObject::DRONE) {
			SimShot* s = (SimShot*)o;

			if (s->GetIFF() > 0 && s->GetIFF() != GetIFF())
				return true;
		}
	}

	return false;
}

// +--------------------------------------------------------------------+

const char* SimShot::ScreenOutcome(int Side) const
{
    static const char* const Reason[] = {
        "No defensive track", "No eligible threat", "Outside range",
        "Deck blocked", "Outside arc", "Passed over", "Tracked, no release", "Engaged, got through"
    };
    const int Stage = Side > 0 && Side < int(UE_ARRAY_COUNT(ScreenStage)) ? ScreenStage[Side] : 0;
    return Reason[FMath::Min(Stage,7)];
}

void SimShot::ReportScreenImpact(Ship* Victim) const
{
    if (!Victim || primary || !design || !design->guided || design->probe || design->decoy_type ||
        design->damage <= 0 || Victim->GetIFF()==GetIFF()) return;
#if UE_SERVER && UE_BUILD_DEVELOPMENT
    static const bool RangeTest=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineCombat"));
    if (RangeTest)
        UE_LOG(LogTemp,Display,TEXT("[ScreenImpact] %hs %hs victim=%hs"),design->name.data(),ScreenOutcome(Victim->GetIFF()),Victim->GetName());
#endif
    if (auto* Stats=ShipStats::Find(Victim->GetName())) {
        const FString Detail = FString::Printf(TEXT("#%d  %hs"),GetIdentity(),ScreenOutcome(Victim->GetIFF()));
        Stats->AddEvent(ESimEvent::POINT_DEFENCE,TCHAR_TO_UTF8(*Detail));
    }
}

void SimShot::AssignInterceptor(SimShot* Incoming)
{
    if (!Incoming || Incoming==this || Incoming->IsDrone() || Incoming->IsPrimary() ||
        Incoming->IsDecoy() || !Incoming->GetDesign() || !Incoming->GetDesign()->guided ||
        Incoming->GetDesign()->probe || Incoming->GetDesign()->decoy_type || Incoming->GetDesign()->damage<=0 ||
        !(design->target_type & static_cast<uint32>(CLASSIFICATION::DRONE))) return;
    if (GetIFF() != Incoming->GetIFF())
    {
        const double Flight = beam ? 0.0 : FVector::Distance(GetLocation(), Incoming->GetLocation()) /
            FMath::Max(1.0, double(design->speed));
        // A miss must not suppress close-in backup all the way to impact.
        Incoming->NoteScreen(GetIFF(),7);
#if UE_SERVER && UE_BUILD_DEVELOPMENT
        static const bool TraceRange=FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineCombat"));
        if (TraceRange && owner)
            UE_LOG(LogTemp,Display,TEXT("[ScreenFire] %hs from=%hs range=%.1f target=%d"),
                design->name.data(),owner->GetName(),FVector::Distance(GetLocation(),Incoming->GetLocation()),Incoming->GetIdentity());
#endif
        if (owner) {
            if (auto* Stats=ShipStats::Find(owner->GetName())) {
                const FString Detail=FString::Printf(TEXT("#%d  %hs  fired %d"),Incoming->GetIdentity(),design->name.data(),GetIdentity());
                Stats->AddEvent(ESimEvent::POINT_DEFENCE,TCHAR_TO_UTF8(*Detail));
            }
        }
        Incoming->DefenseIFF = GetIFF();
        Incoming->DefenseHold = FMath::Clamp(float(Flight + .04), .04f, primary ? .25f : .65f);
    }
    InterceptTarget=Incoming;
    Observe(Incoming);
}

bool SimShot::TryIntercept()
{
    SimShot* Incoming=InterceptTarget;
    if (!Incoming || !GetRegion() || Incoming->GetRegion()!=GetRegion() || Incoming->GetLife()<=0 ||
        life<=0 || !IsArmed() || GetIFF()==Incoming->GetIFF() || Damage()<=0 ||
        (Sim::GetSim() && !Sim::GetSim()->HasSimulationAuthority())) return false;
    // A pulse persists across the incoming round's frame of motion. A bolt
    // instead needs simultaneous overlap, computed in relative coordinates.
    // Only an armed Mk7 has a proximity warhead here. Bolts and beams
    // still have to touch the incoming round. Test the swept relative path.
    const bool Proximity = !primary && design->guided && design->name=="Mk7 Interceptor";
    const double RadiusSq = FMath::Square(Proximity
        ? FMath::Max(double(Incoming->GetRadius()),double(design->lethal_radius))
        : double(Incoming->GetRadius()));
    if (beam)
    {
        FVector OnBeam, OnRound;
        FMath::SegmentDistToSegmentSafe(origin, GetLocation(), Incoming->GetOrigin(),
            Incoming->GetLocation(), OnBeam, OnRound);
        if (FVector::DistSquared(OnBeam, OnRound) > RadiusSq) return false;
    }
    else if (FMath::PointDistToSegmentSquared(FVector::ZeroVector,
        origin-Incoming->GetOrigin(), GetLocation()-Incoming->GetLocation()) > RadiusSq)
        return false;
    if (auto* WorldSim = Sim::GetSim())
        WorldSim->CreateExplosion(Incoming->GetLocation(), Incoming->GetVelocity(),
            EExplosionType::SHOT_BLAST, 20.f, 1.f, GetRegion());
#if UE_SERVER && UE_BUILD_DEVELOPMENT
    if (FParse::Param(FCommandLine::Get(),TEXT("SSWOfflineCombat")))
        UE_LOG(LogTemp,Display,TEXT("[ScreenKill] %hs target=%d source=%hs"),design->name.data(),Incoming->GetIdentity(),owner ? owner->GetName() : "unknown");
#endif
#if WITH_EDITOR
    if (FParse::Param(FCommandLine::Get(), TEXT("SSWOrionSalvo")))
        UE_LOG(LogTemp, Display, TEXT("[SalvoHit] %s gun=%s target=%s incoming=%d round=%d"),
            owner ? ANSI_TO_TCHAR(owner->GetName()) : TEXT("unknown"),
            ANSI_TO_TCHAR(design->name.data()), ANSI_TO_TCHAR(Incoming->GetDesignName()), Incoming->GetIdentity(), GetIdentity());
#endif
    if (owner) {
        // Compare identities against live mounts. A released shot can outlast its launcher.
        int32 Station=INDEX_NONE;
        Ship* LiveOwner=nullptr;
        if (source_weapon) {
            for (ListIter<Ship> Ships=GetRegion()->GetShips(); ++Ships;)
                if (Ships.value()==owner) { LiveOwner=Ships.value(); break; }
        }
        if (LiveOwner) {
            for (ListIter<WeaponGroup> Groups=LiveOwner->GetWeapons(); ++Groups && Station==INDEX_NONE;)
                for (ListIter<Weapon> Guns=Groups->GetWeapons(); ++Guns;)
                    if (Guns.value()==source_weapon) {
                        Guns->CreditIntercept();
                        Station=Guns->GetIndex();
                        break;
                    }
        }
        if (auto* Stats=ShipStats::Find(owner->GetName())) {
            FString Detail=FString::Printf(TEXT("#%d  intercepted by %d"),Incoming->GetIdentity(),GetIdentity());
            if (Station!=INDEX_NONE) Detail+=FString::Printf(TEXT("  mount %d"),Station);
            Stats->AddEvent(ESimEvent::POINT_DEFENCE,TCHAR_TO_UTF8(*Detail));
        }
    }
    Incoming->SeekTarget(nullptr);
    Incoming->SetLife(0);
    GetRegion()->RecordCombat(SimRegion::ECombatKind::Intercept,owner?owner->GetIdentity():0,
        Incoming->GetIdentity(),GetIdentity());
    InterceptTarget=nullptr;
    if (!beam) life=0;
    return true;
}

void SimShot::SetBoltAssistTarget(Ship* Target)
{
    BoltAssistTarget = Target;
    if (Target) Observe(Target);
}

void SimShot::SteerAssistedBolt(double Seconds)
{
    if (!BoltAssistTarget || BoltAssistTarget->IsDead() || BoltAssistTarget->IsDying() ||
        BoltAssistTarget->GetRegion() != GetRegion())
        return;

    const FVector CurrentVelocity = GetVelocity();
    const double Speed = CurrentVelocity.Size();
    if (Speed <= UE_SMALL_NUMBER) return;

    const FVector CurrentDirection = CurrentVelocity / Speed;
    const FVector DesiredDirection = (BoltAssistTarget->GetLocation() - GetLocation()).GetSafeNormal();
    const double Alignment = FVector::DotProduct(CurrentDirection, DesiredDirection);
    // Assist near the reticle and let the bolt continue straight after a miss.
    if (Alignment < 0.866 || Alignment >= 1.0 - UE_SMALL_NUMBER) return;

    const double Angle = FMath::Acos(Alignment);
    const double MaxTurn = FMath::DegreesToRadians(35.0) * Seconds;
    const FVector Axis = FVector::CrossProduct(CurrentDirection, DesiredDirection).GetSafeNormal();
    SetVelocity(FQuat(Axis, FMath::Min(Angle, MaxTurn)).RotateVector(CurrentVelocity));
}

void SimShot::BeginRackRelease(const FVector& CarrierVelocity, const FVector& CarrierUp)
{
    constexpr double DropDistance = 1.0;
    constexpr double DropSeconds = 0.2;
    RackReleaseRemaining = DropSeconds;
    armed = false;
    thrust = 0.0f;
    SetVelocity(CarrierVelocity - CarrierUp.GetSafeNormal() * (DropDistance / DropSeconds));
}

void
SimShot::ExecFrame(double seconds)
{
    BeamDamageSeconds=Game::Paused()?0.0:FMath::Max(0.0,seconds);
	altitude_agl = -1.0e6f;

    if (DefenseHold > 0.f) DefenseHold -= float(BeamDamageSeconds);
    if (TrackSeconds > 0.f) TrackSeconds -= float(BeamDamageSeconds);
    // Flicker is presentation-owned; it must not allocate sprites or consume the simulation RNG.
	if (Game::Paused())
		return;

    if (IsReleasingFromRack()) {
        origin = GetLocation();
        if (first_frame) {
            first_frame = false;
            return;
        }

        const double DropStep = FMath::Min(seconds, RackReleaseRemaining);
        RackReleaseRemaining -= DropStep;
        MoveTo(GetLocation() + GetVelocity() * DropStep);
        life = FMath::Max(0.0, life - DropStep);
        if (RackReleaseRemaining > 0.0 || life <= 0.0)
            return;

        seconds -= DropStep;
        thrust = FMath::Min(design->thrust, 1.0f);
        if (!dir) armed = true;
        if (seconds <= 0.0) return;
    }

	if (beam) {
		if (!first_frame) {
			if (life > 0) {
				life -= seconds;

				if (life < 0)
					life = 0;
			}
		}
	}
	else {
		origin = GetLocation();

        // Defence bolts are aimed at the incoming round's pre-step position.
        // Advance both over the same interval, including the firing frame.
        if (!first_frame || (primary && InterceptTarget)) {
            SteerAssistedBolt(seconds);
            // Legacy bolts can be massless and still move at their defined velocity.
            // Physical's port safety guard rejects zero mass before updating life.
            if (primary && design->graphic_type == Graphic::BOLT && mass == 0) {
                if (life > 0) life -= seconds;
                LinearFrame(seconds);
                MoveTo(GetLocation() + velocity * seconds);
            }
            else Physical::ExecFrame(seconds);
        }
		else
			Physical::ExecFrame(0);

		if (!armed) {
			SeekerAI* seeker = (SeekerAI*)dir;

			if (seeker && seeker->GetDelay() <= 0)
				armed = true;
		}

		// handle submunitions:
		else if (design->det_range > 0 && design->det_count > 0) {
			if (dir && !primary) {
				SeekerAI* seeker = (SeekerAI*)dir;
				SimObject* target = seeker->GetTarget();

				if (target) {
					double range = (FVector(GetLocation() - target->GetLocation())).Size();

					if (range < design->det_range) {
						life = 0;

						Sim* sim = Sim::GetSim();
						WeaponDesign* child_design = WeaponDesign::Find(design->det_child);

                        // Owner retirement clears this observed pointer before the
                        // missile expires. Do not dereference it for submunitions.
						if (sim && child_design && GetRegion()) {
							double spread = design->det_spread;

							Camera aim_cam;
							aim_cam.Clone(GetCam());
							aim_cam.LookAt(target->GetLocation());

							for (int i = 0; i < design->det_count; i++) {
								SimShot* child = (SimShot*)sim->CreateShot(GetLocation(), aim_cam, child_design,
									owner, GetRegion());

                                if (!child) continue;
								child->SetCharge(child_design->charge);

								if (child_design->guided)
									child->SeekTarget(target, seeker->GetSubTarget());

								if (child_design->beam)
									child->SetBeamPoints(GetLocation(), target->GetLocation());

								if (i) aim_cam.LookAt(target->GetLocation());
								aim_cam.Pitch(SSRandRange(-spread, spread));
								aim_cam.Yaw(SSRandRange(-spread, spread));
							}
						}
					}
				}
			}
		}

		if (thrust < design->thrust)
			thrust += (float)(seconds * 5.0e3);
		else
			thrust = design->thrust;
	}

	first_frame = 0;
}

// +--------------------------------------------------------------------+

void
SimShot::Disarm()
{
	if (armed && !primary) {
		armed = false;
		delete dir;
		dir = 0;
	}
}

void
SimShot::Destroy()
{
	if (BeamActor && IsValid(BeamActor)) { BeamActor->Destroy(); BeamActor = nullptr; }
	life = 0;
}

// +--------------------------------------------------------------------+

void
SimShot::BindBeamActor(ABeamWeaponActor* Actor)
{
	BeamActor = Actor;
}

void
SimShot::SetBeamPoints(const FVector& from, const FVector& to)
{
	if (beam) {
		MoveTo(to);
		origin = from;

		if (auto* Audio = BeamAudio.Get()) Audio->SetWorldLocation(from);

		if (rep) {
			Bolt* s = (Bolt*)rep;
			s->SetEndPoints(from, to);

			double len = (FVector(to - from)).Size() / 500;
			s->SetTextureOffset(offset, offset + len);
		}

		// Drive the Blueprint beam actor (replaces sprite bolt visual)
		if (BeamActor && IsValid(BeamActor))
		{
			BeamActor->SetBeamPoints(from, to);
		}
        // Unbound beams are presented once by the runtime in converted coordinates.

	}
}

// +--------------------------------------------------------------------+

double
SimShot::AltitudeMSL() const
{
	// Starshatter convention used Y as vertical:
	return GetLocation().Y;
}

double
SimShot::AltitudeAGL() const
{
	if (altitude_agl < -1000) {
		SimShot* pThis = (SimShot*)this; // cast-away const
		FVector  loc = GetLocation();

		Terrain* terrain = region ? region->GetTerrain() : 0;

		if (terrain)
			pThis->altitude_agl = (float)(loc.Y - terrain->Height(loc.X, loc.Z));
		else
			pThis->altitude_agl = (float)loc.Y;

		if (!FMath::IsFinite(pThis->altitude_agl)) {
			pThis->altitude_agl = 0.0f;
		}
	}

	return altitude_agl;
}

// +--------------------------------------------------------------------+

void
SimShot::Initialize()
{
}

void
SimShot::Close()
{
}

// +--------------------------------------------------------------------+

double
SimShot::Damage() const
{
	if (design && design->IsMiningLaser()) return 0.0;
	double damage = 0;

	// beam damage based on length:
	if (beam) {
		double fade = 1;

		if (design) {
			// linear fade with distance:
			double len = (FVector(origin - GetLocation())).Size();

			if (len > design->min_range)
				fade = (design->length - len) / (design->length - design->min_range);
		}

		damage = base_damage * charge * fade * BeamDamageSeconds;
	}

	// energy wep damage based on time:
	else if (primary) {
		damage = base_damage * charge * life;
	}

	// missile damage is constant:
	else {
		damage = base_damage * charge;
	}

	return damage;
}

double
SimShot::GetLength() const
{
	if (design)
		return design->length;

	return 500;
}

// +--------------------------------------------------------------------+

void SimShot::Activate(SimScene& Scene)
{
    SimObject::Activate(Scene);
    if (!first_frame || !design) return;

    const long Volume = FMath::Min(-1000, AudioConfig::EfxVolume());
    const auto* Presentation = owner ? owner->GetNativePresentation() : nullptr;
    const float UnitsPerMetre = Presentation ? static_cast<float>(Presentation->GetPresentationUnitsPerMeter()) : 1.f;
    if (auto* Audio = SSWAudioRouting::PlaySpatial(USound::GetWorldFromContext(),
        design->ResolveSoundResource(), GetSoundWorldLocation(beam ? origin : GetLocation()),
        EStarshatterAudioChannel::Effects, SSWAudioRouting::VolumeMultiplier(Volume),
        design->sound_min_distance * UnitsPerMetre, design->sound_max_distance * UnitsPerMetre))
    {
        if (beam) BeamAudio = Audio;
    }
}

// +--------------------------------------------------------------------+

int
SimShot::GetIFF() const
{
	return iff_code;
}

// +--------------------------------------------------------------------+

FColor
SimShot::MarkerColor() const
{
	return Ship::IFFColor(GetIFF());
}

// +--------------------------------------------------------------------+

const char*
SimShot::GetObserverName() const
{
	return name;
}

// +--------------------------------------------------------------------+

bool
SimShot::Update(SimObject* obj)
{
	if (obj == (SimObject*)owner)
		owner = 0;
    if (InterceptTarget && obj == InterceptTarget) {
        InterceptTarget = nullptr;
        // Another station can destroy the threat during the interceptor's flight.
        // Leave observer teardown to normal shot disposal during notification.
        if (!primary && design && design->guided && design->name == "Mk7 Interceptor") {
            armed = false;
            life = 0;
        }
    }
    if (obj == BoltAssistTarget)
        BoltAssistTarget = nullptr;

	return SimObserver::Update(obj);
}

FVector SimShot::GetSoundWorldLocation(const FVector& Point) const
{
 if(owner)if(auto* Actor=owner->GetNativePresentation())
  return SSWWorldPresentation::ProjectRegionPoint(Actor->GetActorLocation(),
      Point-owner->GetLocation(),Actor->GetPresentationUnitsPerMeter());
 return SSWWorldPresentation::ToUnrealAxes(Point);
}
