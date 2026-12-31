/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         MissionEvent.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR: John DiCamillo
	ORIGINAL STUDIO: Destroyer Studios LLC

	OVERVIEW
	========
	Events for mission scripting
*/

#include "MissionEvent.h"
#include "../Mission/AirfieldOperations.h"
#include "RadioView.h"
#include "Misc/PackageName.h"
#include "SimContact.h"
#include "Shield.h"
#include "SimSystem.h"

// Age() is remaining confidence, with zero at expiry. Detect permits bearings.
bool MissionEvent::MatchesDetection(const SimContact* Report, int Trigger)
{
    return Report && Report->Age() > 0. &&
        (Trigger == MissionEvent::TRIGGER_DETECT || Report->HasFix());
}
#include "MissionText.h"

// NOTE: This file is legacy Starshatter core code being ported.
// Keep includes as-is unless they cause Unreal build issues; remove unsupported debug headers.
#include "Mission.h"
#include "StarSystem.h"
#include "Galaxy.h"
#include "Starshatter.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "ShipActor.h"
#include "Graphic.h"
#include "SimElement.h"
#include "DisplayView.h"
#include "HUDView.h"
#include "Instruction.h"
#include "QuantumDrive.h"
#include "Sim.h"
#include "AudioConfig.h"
#include "CameraManager.h"
#include "RadioMessage.h"
#include "RadioTraffic.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "PlayerCharacter.h"
#include "Campaign.h"
#include "CombatGroup.h"

#include "Game.h"
#include "AudioRouting.h"
#include "SystemFont.h"
#include "FontManager.h"
#include "Sound.h"
#include "ParseUtil.h"
#include "FormatUtil.h"
#include "Random.h"
#include "Video.h"
#include "GameStructs.h"

// Minimal Unreal logging support:
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogTempMissionEvent, Log, All);

const char* FormatGameTime();

namespace
{
// The cue supplies a hull-relative aim point in fractions of the ship's radius.
// X selects the side, with zero using the camera-facing side. The ray resolves the actual hull surface.
void PlayScriptedHullImpact(Sim& Simulation, Ship& Craft, const FVector& Cue, float Strength)
{
    if (!Simulation.HasSimulationAuthority() || Craft.IsDead() || Craft.IsDying() ||
        !Craft.GetRegion() || !FMath::IsFinite(Strength) || Strength <= 0.f || Cue.ContainsNaN())
        return;

    const double HullRadius = Craft.GetRadius();
    if (!FMath::IsFinite(HullRadius) || HullRadius <= 0.0) return;
    const Camera& Pose = Craft.GetCam();
    const FVector Right = Pose.vrt();
    double Side = Cue.X;
    if (FMath::IsNearlyZero(Side))
        if (auto* Director = CameraManager::GetInstance())
            if (const Camera* View = Director->GetCamera())
                Side = FVector::DotProduct(Right, View->Pos() - Craft.GetLocation());
    const FVector Outward = (Side < 0.0 ? -1.0 : 1.0) * Right;
    const FVector AlongHull = (Pose.vup() * Cue.Y + Pose.vpn() * Cue.Z) * HullRadius;
    const double Reach = 2.0 * HullRadius;
    const FVector Origin = Craft.GetLocation() + AlongHull + Reach * Outward;
    FVector Impact;
    Weapon* Mount = nullptr;
    auto* Visual = Craft.GetNativePresentation();
    const int32 HullHit = Visual ? Visual->QueryNativeHullRay(Pose, Origin, -Outward, 2.0 * Reach, Impact, Mount) : -1;
    auto* LegacyHull = Craft.GetRep();
    if (HullHit != 1 && !(HullHit < 0 && LegacyHull &&
        LegacyHull->CheckRayIntersection(Origin, -Outward, 2.0 * Reach, Impact)))
        return;

    const FVector Velocity = Craft.GetVelocity();
    const FVector VisibleImpact = Impact + Outward * (HullRadius * .01);
    const float Scale = FMath::Clamp(Strength, .2f, 12.f);
    Simulation.CreateExplosion(VisibleImpact, Velocity, EExplosionType::HULL_FLASH, .32f * Scale, Scale, Craft.GetRegion());
    Simulation.CreateExplosion(VisibleImpact, Velocity + Outward * (HullRadius * .45),
        EExplosionType::HULL_BURST, .5f * Scale, Scale, Craft.GetRegion(), &Craft);
    Simulation.CreateExplosion(VisibleImpact, Velocity + Outward * (HullRadius * .12),
        EExplosionType::SMALL_EXPLOSION, Scale, .5f * Scale, Craft.GetRegion());
    UE_LOG(LogTempMissionEvent, Display, TEXT("Scripted hull impact on '%hs' at %s"), Craft.GetName(), *Impact.ToCompactString());
}
}

// +--------------------------------------------------------------------+

MissionEvent::MissionEvent()
	: id(0),
	status(INSTRUCTION_STATUS::PENDING),
	time(0),
	delay(0),
	event(0),
	event_nparams(0),
	event_chance(100),
	trigger(0),
	trigger_nparams(0)
{
	ZeroMemory(event_param, sizeof(event_param));
	ZeroMemory(trigger_param, sizeof(trigger_param));
}

MissionEvent::~MissionEvent()
{
	if (auto* Audio = SoundPlayback.Get()) Audio->Stop();
}

// +--------------------------------------------------------------------+

void
MissionEvent::ExecFrame(double seconds)
{
	Sim* sim = Sim::GetSim();

	if (!sim) {
		status = INSTRUCTION_STATUS::PENDING;
		return;
	}

	if (status == INSTRUCTION_STATUS::PENDING)
	{
        // T1's flight lessons must not run while the player waits in the bay.
        // Keep the initial "Please wait" cue and every other mission unchanged.
        const bool bT1FlightLesson = trigger == TRIGGER_TIME && time >= 35.0 &&
            FString(ANSI_TO_TCHAR(event_sound.data())).StartsWith(TEXT("Train-01-"));
        if (bT1FlightLesson)
        {
            Ship* Player = sim->GetPlayerShip();
            const CameraManager* Camera = CameraManager::GetInstance();
            if (!Player || Player->GetFlightPhase() != EOPSMode::ACTIVE ||
                (Camera && Camera->IsCarrierLaunchCameraHeld()))
                return;
            trainingFlightSeconds += seconds;
        }
		CheckTrigger();
    }

	if (status == INSTRUCTION_STATUS::ACTIVE) {
		if (delay > 0)
			delay -= seconds;
		else
			Execute();
	}
}

// +--------------------------------------------------------------------+

void
MissionEvent::Activate()
{
	if (status == INSTRUCTION_STATUS::PENDING) {
		if (event_chance > 0 && event_chance < 100) {
			const int32 Roll = FMath::RandRange(0, 100);
			if (Roll < event_chance)
				status = INSTRUCTION_STATUS::ACTIVE;
			else
				status = INSTRUCTION_STATUS::SKIPPED;
		}
		else {
			status = INSTRUCTION_STATUS::ACTIVE;
		}

		if (status == INSTRUCTION_STATUS::SKIPPED) {
			Sim::GetSim()->ProcessEventTrigger(TRIGGER_SKIPPED, id);
		}
	}
}

void
MissionEvent::Skip()
{
	if (status == INSTRUCTION_STATUS::PENDING) {
		status = INSTRUCTION_STATUS::SKIPPED;
	}
}

// +--------------------------------------------------------------------+

// A pending event needs a healthy sample before loss. Activate is one-shot.
static bool LossEdge(bool& Healthy, bool Operational, bool Lost)
{
    if (Operational) Healthy = true;
    if (!Healthy || !Lost) return false;
    Healthy = false;
    return true;
}

bool
MissionEvent::CheckTrigger()
{
	Sim* sim = Sim::GetSim();

    const bool bT1FlightLesson = trigger == TRIGGER_TIME && time >= 35.0 &&
        FString(ANSI_TO_TCHAR(event_sound.data())).StartsWith(TEXT("Train-01-"));
    const double EventClock = bT1FlightLesson ? trainingFlightSeconds + 33.0 : sim->MissionClock();
	if (time > 0 && time > EventClock)
		return false;

	switch (trigger) {
	case TRIGGER_TIME: {
		if (time <= EventClock)
			Activate();
	}
					 break;

	case TRIGGER_DAMAGE: {
		Ship* ship = sim->FindShip(trigger_ship);
		if (ship) {
			double damage = 100.0 * (ship->Design()->integrity - ship->GetIntegrity()) /
				(ship->Design()->integrity);

			if (damage >= trigger_param[0])
				Activate();
		}
	}
					   break;

	case TRIGGER_CONFIRMED_FIX:
	case TRIGGER_DETECT: {
		Ship* ship = sim->FindShip(trigger_ship);
		Ship* tgt = sim->FindShip(trigger_target);

		if (ship && tgt) {
			if (MatchesDetection(ship->FindContact(tgt), trigger))
				Activate();
		}
		else {
			Skip();
		}
	}
					   break;

	case TRIGGER_FACING_DOWN:
    case TRIGGER_SYSTEM_DISABLED:
    {
        Ship* Hull=sim->FindShip(trigger_ship);
        if (!Hull || !trigger_nparams || trigger_param[0]<1) { Skip(); break; }
        if (trigger==TRIGGER_FACING_DOWN)
        {
            Shield* Screen=Hull->GetShield();
            if (!Screen || trigger_param[0]>6) { Skip(); break; }
            const double Level=Screen->FacingLevel(static_cast<EShieldFacing>(trigger_param[0]-1));
            if (LossEdge(bObservedHealthy,Level>=5.,Level<=0.)) Activate();
        }
        else
        {
            SimSystem* Part=Hull->GetSystem(trigger_param[0]-1);
            if (!Part || Part->GetID()!=trigger_param[0]-1) { Skip(); break; }
            const auto State=Part->GetStatus();
            if (LossEdge(bObservedHealthy,State==SYSTEM_STATUS::NOMINAL || State==SYSTEM_STATUS::DEGRADED,
                         State==SYSTEM_STATUS::DESTROYED || State==SYSTEM_STATUS::CRITICAL)) Activate();
        }
        break;
    }

    case TRIGGER_RANGE: {
		Ship* ship = sim->FindShip(trigger_ship);
		Ship* tgt = sim->FindShip(trigger_target);

		if (ship && tgt) {
			double range = (ship->GetLocation() - tgt->GetLocation()).Length();
			double min_range = 0;
			double max_range = 1e12;

			if (trigger_param[0] > 0)
				min_range = trigger_param[0];
			else
				max_range = -trigger_param[0];

			if (range < min_range || range > max_range)
				Activate();
		}
		else {
			Skip();
		}
	}
					  break;

	case TRIGGER_SHIPS_LEFT: {
		int alive = 0;
		int count = 0;
		int iff = -1;
		int nparams = NumTriggerParams();

		if (nparams > 0) count = TriggerParam(0);
		if (nparams > 1) iff = TriggerParam(1);

		ListIter<SimRegion> iter = sim->GetRegions();
		while (++iter) {
			SimRegion* rgn = iter.value();

			ListIter<Ship> s_iter = rgn->GetShips();
			while (++s_iter) {
				Ship* ship = s_iter.value();

				if (ship->GetClassification() >= CLASSIFICATION::STATION)
					continue;

				if (ship->GetLife() == 0 && ship->GetRespawnCount() < 1)
					continue;

				if (iff < 0 || ship->GetIFF() == iff)
					alive++;
			}
		}

		if (alive + sim->CountPendingArenaRespawns(iff) <= count)
			Activate();
	}
						   break;

	case TRIGGER_EVENT_ALL: {
		bool  all = true;
		int   nparams = NumTriggerParams();
		for (int i = 0; all && i < nparams; i++) {
			int trigger_id = TriggerParam(i);

			ListIter<MissionEvent> iter = sim->GetEvents();
			while (++iter) {
				MissionEvent* e = iter.value();
				if (e->EventID() == trigger_id) {
					if (e->GetStatus() != INSTRUCTION_STATUS::COMPLETE)
						all = false;
					break;
				}
				else if (e->EventID() == -trigger_id) {
					if (e->GetStatus() == INSTRUCTION_STATUS::COMPLETE)
						all = false;
					break;
				}
			}
		}

		if (all)
			Activate();
	}
						  break;

	case TRIGGER_EVENT_ANY: {
		bool  any = false;
		int   nparams = NumTriggerParams();
		for (int i = 0; !any && i < nparams; i++) {
			int trigger_id = TriggerParam(i);

			ListIter<MissionEvent> iter = sim->GetEvents();
			while (++iter) {
				MissionEvent* e = iter.value();
				if (e->EventID() == trigger_id) {
					if (e->GetStatus() == INSTRUCTION_STATUS::COMPLETE)
						any = true;
					break;
				}
			}
		}

		if (any)
			Activate();
	}
						  break;
	}

	return status == INSTRUCTION_STATUS::ACTIVE;
}

// +--------------------------------------------------------------------+

void
MissionEvent::Execute(bool silent)
{
	Starshatter* stars = Starshatter::GetInstance();
	HUDView* hud = HUDView::GetInstance();
	Sim* sim = Sim::GetSim();
	Ship* player = sim->GetPlayerShip();
	Ship* ship = 0;
	Ship* src = 0;
	Ship* tgt = 0;
	SimElement* elem = 0;
	int            pan = 0;

	if (event_ship.length())
		ship = sim->FindShip(event_ship);
	else
		ship = player;

	if (event_source.length())
		src = sim->FindShip(event_source);

	if (event_target.length())
		tgt = sim->FindShip(event_target);

	if (ship)
		elem = ship->GetElement();
	else if (event_ship.length()) {
		elem = sim->FindElement(event_ship);

		if (elem)
			ship = elem->GetShip(1);
	}

	// expire the delay, if any remains
	delay = 0;

	// fire the event action
	switch (event) {
	case MESSAGE:
		if (event_message.length() > 0) {
			Text Message = event_message;
			if (Message.contains('$')) {
				const FString Resolved = MissionText::Resolve(UTF8_TO_TCHAR(Message.data()));
				Message = TCHAR_TO_UTF8(*Resolved);
			}
			if (!ship && !elem && !silent && sim->GetMission() &&
                sim->GetMission()->GetMissionType() == int(EMissionType::TRAINING))
                RadioView::Message(Message.data());
            if (ship) {
				const auto Action = static_cast<RadioMessageAction>(event_param[0]);
				RadioMessage* msg = new RadioMessage(ship, src, Action);

				msg->SetInfo(Message);
				msg->SetChannel(ship->GetIFF());
				if (tgt)
					msg->AddTarget(tgt);
				RadioTraffic::Transmit(msg);
			}
			else if (elem) {
				const auto Action = static_cast<RadioMessageAction>(event_param[0]);
				RadioMessage* msg = new RadioMessage(ship, src, Action);

				msg->SetInfo(Message);
				msg->SetChannel(elem->GetIFF());
				if (tgt)
					msg->AddTarget(tgt);
				RadioTraffic::Transmit(msg);
			}
		}

		if (event_sound.length() > 0) {
			pan = event_param[0];
		}
		break;

	case OBJECTIVE:
	{
		if (!elem)
			break;

		// Clear existing objectives if requested
		if (event_param[0]) {
			elem->ClearInstructions();
			elem->ClearObjectives();
		}

		// Create new objective instruction
		Instruction* obj = new Instruction(
			static_cast<EInstruction>(event_param[0]),
			nullptr
		);

		// Set target name (UTF-8 safe)
		if (!event_target) {
			obj->SetTarget(UTF8_TO_TCHAR(event_target.data()));
		}

		elem->AddObjective(obj);

		// If this affects the player, update HUD
		if (elem->Contains(player)) {
			if (HUDView* hud_local = HUDView::GetInstance()) {
				hud_local->ShowHUDInst();
			}
		}
	}
	break;

	case INSTRUCTION:
		if (elem) {
			if (event_param[0])
				elem->ClearInstructions();

			elem->AddInstruction(event_message);

			if (elem->Contains(player) && event_message.length() > 0) {
				HUDView* hud_local = HUDView::GetInstance();
				if (hud_local)
					hud_local->ShowHUDInst();
			}
		}
		break;

	case SPAWN:
        sim->SpawnMissionElement(event_ship.data());
        break;

	case IFF:
        if (ship && ship->IsGroundUnit() && ship->NumFlightDecks() && event_param[0]>0)
        {
            if (!sim->HasSimulationAuthority()) break;
            const int Count=elem ? elem->GetNumShips() : 1;
            for (int I=1; I<=Count; ++I)
            {
                Ship* Site=elem ? elem->GetShip(I) : ship;
                if (!Site) continue;
                if (!Site->IsGroundUnit() || !Site->NumFlightDecks()) Site->SetIFF(event_param[0]);
                else if (AirfieldOperations::Capture(*Site,event_param[0]) && !silent)
                    RadioView::Message("Airfield captured. Check runway and service availability.");
            }
            break;
        }
        if (elem) {
			elem->SetIFF(event_param[0]);
		}
		else if (ship) {
			ship->SetIFF(event_param[0]);
		}
		break;

	case DAMAGE:
        // Explicit facility event. Ordinary hull damage retains its original units.
        if (event_message == "Airfield")
        {
            if (!ship || !event_ship.length() || !sim->HasSimulationAuthority() || event_nparams!=2) break;
            if (AirfieldOperations::Change(*ship,event_param[0],event_param[1]) && !silent)
            {
                const TCHAR* Status=AirfieldOperations::Denial(*ship,ship->GetIFF(),true,true);
                const FString Report=FString::Printf(TEXT("%hs: %s"),ship->GetName(),Status ? Status : TEXT("All flight services restored"));
                RadioView::Message(TCHAR_TO_UTF8(*Report));
            }
            break;
        }
        if (ship) {
            if (event_message == "Hull Impact")
            {
                PlayScriptedHullImpact(*sim, *ship, event_point, static_cast<float>(event_param[1]));
                if (event_param[0] <= 0) break;
            }
			ship->InflictDamage(event_param[0]);

			if (ship->GetIntegrity() < 1) {
				//NetUtil::SendObjKill(ship, 0, NetObjKill::KILL_MISC);
				ship->DeathSpiral();

				UE_LOG(LogTempMissionEvent, Log,
					TEXT("Ship '%hs' killed by scripted event %d (%hs)"),
					(const char*)ship->GetName(), id, FormatGameTime());
			}
		}
		else {
			UE_LOG(LogTempMissionEvent, Warning,
				TEXT("EVENT %d: Could not apply damage to ship '%hs' (not found)."),
				id, (const char*)event_ship);
		}
		break;

	case JUMP:
		if (ship) {
			SimRegion* rgn = sim->FindRegion(event_target);

			if (rgn && ship->GetRegion() != rgn) {
				if (rgn->IsOrbital()) {
					QuantumDrive* quantum_drive = ship->GetQuantumDrive();
					if (quantum_drive) {
						quantum_drive->SetDestination(rgn, Point(0, 0, 0));
						quantum_drive->Engage(true); // request immediate jump
					}
					else if (ship->IsAirborne()) {
						ship->MakeOrbit();
					}
				}
				else {
					ship->DropOrbit();
				}
			}
		}
		break;

	case HOLD:
		if (elem)
			elem->SetHoldTime(event_param[0]);
		break;

	case SKIP: {
		for (int i = 0; i < event_nparams; i++) {
			int skip_id = event_param[i];

			ListIter<MissionEvent> iter = sim->GetEvents();
			while (++iter) {
				MissionEvent* e = iter.value();
				if (e->EventID() == skip_id) {
					if (e->status != INSTRUCTION_STATUS::COMPLETE)
						e->status = INSTRUCTION_STATUS::SKIPPED;
				}
			}
		}
	}
			 break;

	case END_MISSION:
		if (Mission* ActiveMission = sim->GetMission(); !silent && ActiveMission && !sim->IsComplete()) {
			// An omitted or zero result leaves outcome assessment to the debrief.
			const int Result = EventParam();
			ActiveMission->EndFromScript(Result == 0 ? TOptional<bool>{} : TOptional<bool>{Result > 0});
			UE_LOG(LogTempMissionEvent, Display, TEXT("END MISSION by scripted event %d (result %d)"), id, Result);
		}
		break;

		//
		// NOTE: CUTSCENE EVENTS DO NOT APPLY IN MULTIPLAYER
		//
	case BEGIN_SCENE:
		UE_LOG(LogTempMissionEvent, Log, TEXT("------------------------------------"));
		UE_LOG(LogTempMissionEvent, Log, TEXT("Begin Cutscene '%hs'"), event_message.data());
		stars->BeginCutscene();
		break;

	case END_SCENE:
		UE_LOG(LogTempMissionEvent, Log, TEXT("End Cutscene '%hs'"), event_message.data());
		UE_LOG(LogTempMissionEvent, Log, TEXT("------------------------------------"));
		stars->EndCutscene();
		break;

	case CAMERA:
		if (stars->InCutscene()) {
			CameraManager* cam_dir = CameraManager::GetInstance();

			if (!cam_dir->GetShip())
				cam_dir->SetShip(player);

			switch (event_param[0]) {
			case 1:
				if (cam_dir->GetMode() != CameraManager::MODE_COCKPIT)
					cam_dir->SetMode(CameraManager::MODE_COCKPIT, event_rect.x);
				break;

			case 2:
				if (cam_dir->GetMode() != CameraManager::MODE_CHASE)
					cam_dir->SetMode(CameraManager::MODE_CHASE, event_rect.x);
				break;

			case 3:
				if (cam_dir->GetMode() != CameraManager::MODE_ORBIT)
					cam_dir->SetMode(CameraManager::MODE_ORBIT, event_rect.x);
				break;

			case 4:
				if (cam_dir->GetMode() != CameraManager::MODE_TARGET)
					cam_dir->SetMode(CameraManager::MODE_TARGET, event_rect.x);
				break;
			}

			if (event_target.length()) {
				UE_LOG(LogTempMissionEvent, Verbose,
					TEXT("Mission Event %d: setting camera target to %hs"),
					id, (const char*)event_target);

				Ship* s_tgt = 0;

				if (event_target.indexOf("body:") < 0)
					s_tgt = sim->FindShip(event_target);

				if (s_tgt) {
					UE_LOG(LogTempMissionEvent, Verbose,
						TEXT("   found ship %hs"), s_tgt->GetName());

					cam_dir->SetViewOrbital(0);

					if (event_param[0] == 2) {
						cam_dir->SetScriptedChaseView(s_tgt, event_point);
					}
					else if (cam_dir->GetViewObject() != s_tgt) {

						if (event_param[0] == 6) {
							s_tgt->DropCam(event_param[1], event_param[2]);
							cam_dir->SetShip(s_tgt);
							cam_dir->SetMode(CameraManager::MODE_DROP, 0);
						}
						else {
							Ship* cam_ship = cam_dir->GetShip();

							if (cam_ship && cam_ship->IsDropCam()) {
								cam_ship->CompleteTransition();
							}

							if (cam_dir->GetShip() != sim->GetPlayerShip())
								cam_dir->SetShip(sim->GetPlayerShip());
							cam_dir->SetViewObject(s_tgt, true); // immediate, no transition
						}
					}
				}
				else {
					const char* body_name = event_target.data();

					if (!strncmp(body_name, "body:", 5))
						body_name += 5;

					Orbital* orb = sim->FindOrbitalBody(body_name);

					if (orb) {
						UE_LOG(LogTempMissionEvent, Verbose,
							TEXT("   found body %hs"), orb->GetName());
						cam_dir->SetViewOrbital(orb);
					}
				}
			}

			if (event_param[0] == 3) {
				cam_dir->SetOrbitPoint(event_point.X, event_point.Y, event_point.Z);
			}
			else if (event_param[0] == 5) {
				cam_dir->SetOrbitRates(event_point.X, event_point.Y, event_point.Z);
			}
		}
		break;

	case VOLUME:
		if (stars->InCutscene()) {
			AudioConfig* audio_cfg = AudioConfig::GetInstance();

			audio_cfg->SetEfxVolume(event_param[0]);
			audio_cfg->SetWrnVolume(event_param[0]);
		}
		break;

	case DISPLAY:
		if (stars->InCutscene()) {
			DisplayView* disp_view = DisplayView::GetInstance();

			if (disp_view) {
				FColor color;
				if (disp_view) {
					color = FColor(event_param[0]);
				}

				if (event_message.length() && event_source.length()) {

					const FString DisplayText = MissionText::Resolve(UTF8_TO_TCHAR(event_message.data()));

					disp_view->AddText(TCHAR_TO_UTF8(*DisplayText),
						FontManager::Find(event_source),
						color,
						event_rect,
						event_point.Y,
						event_point.X,
						event_point.Z);

				}
			}
		}
		break;

	case FIRE_WEAPON:
		if (ship) {
            if (event_target.length()) {
                if (!tgt || tgt->GetRegion() != ship->GetRegion()) break;
                ship->SetTarget(tgt);
            }
			// fire single weapon:
			if (event_param[0] >= 0) {
				ship->FireWeapon(event_param[0]);
			}
			// fire all weapons:
			else {
				ListIter<WeaponGroup> g_iter = ship->GetWeapons();
				while (++g_iter) {
					ListIter<Weapon> w_iter = g_iter->GetWeapons();
					while (++w_iter) {
						Weapon* w = w_iter.value();
						w->Fire();
					}
				}
			}
		}
		break;

	default:
		break;
	}

	sim->ProcessEventTrigger(TRIGGER_EVENT, id);

    if (!silent && !SoundPlayback.IsValid() && event_sound.length())
    {
        const FString Take = UTF8_TO_TCHAR(event_sound.data());
        // Revised school calls stay caption-only until the matching Audiate take is imported.
        const bool Pending = (Take.Contains(TEXT("-Mentor-")) || Take.Contains(TEXT("-Varkesh-"))) &&
            !FPackageName::DoesPackageExist(TEXT("/Game/Audio/Vox/Train/") + Take);
        USoundBase* Asset = Pending ? nullptr : SSWAudioRouting::LoadAsset(Take, true);
        UWorld* World = USound::GetWorldFromContext();
        if (Asset && World)
        {
            const auto Channel = SSWAudioRouting::InferChannel(Asset->GetPathName());
            if (const auto* Emitter = pan && ship ? ship->GetNativePresentation() : nullptr)
            {
                const float UnitsPerMetre = static_cast<float>(Emitter->GetPresentationUnitsPerMeter());
                SoundPlayback = SSWAudioRouting::PlaySpatial(World, Asset, Emitter->GetActorLocation(),
                    Channel, 1.f, 200.f * UnitsPerMetre, 4000.f * UnitsPerMetre);
            }
            else
                SoundPlayback = SSWAudioRouting::Play2D(World, Asset, Channel);
        }
    }

	status = INSTRUCTION_STATUS::COMPLETE;

}

// +--------------------------------------------------------------------+

Text
MissionEvent::TriggerParamStr() const
{
	Text result;
	char buffer[8];

	if (trigger_param[0] == 0) {
		// nothing
	}
	else if (trigger_param[1] == 0) {
		sprintf_s(buffer, "%d", trigger_param[0]);
		result = buffer;
	}
	else {
		result = "(";

		for (int i = 0; i < 8; i++) {
			if (trigger_param[i] == 0)
				break;

			if (i < 7 && trigger_param[i + 1] != 0)
				sprintf_s(buffer, "%d, ", trigger_param[i]);
			else
				sprintf_s(buffer, "%d", trigger_param[i]);

			result += buffer;
		}

		result += ")";
	}

	return result;
}

// +--------------------------------------------------------------------+

int
MissionEvent::EventParam(int index) const
{
	if (index >= 0 && index < NumEventParams())
		return event_param[index];

	return 0;
}

int
MissionEvent::NumEventParams() const
{
	return event_nparams;
}

// +--------------------------------------------------------------------+

int
MissionEvent::TriggerParam(int index) const
{
	if (index >= 0 && index < NumTriggerParams())
		return trigger_param[index];

	return 0;
}

int
MissionEvent::NumTriggerParams() const
{
	return trigger_nparams;
}

// +--------------------------------------------------------------------+

static const char* event_names[] = {
	"Message",
	"Objective",
	"Instruction",
	"IFF",
	"Damage",
	"Jump",
	"Hold",
	"Skip",
	"Exit",

	"BeginScene",
	"Camera",
	"Volume",
	"Display",
	"Fire",
	"EndScene",
	"Spawn"
};

static const char* trigger_names[] = {
	"Time",
	"Damage",
	"Destroyed",
	"Jump",
	"Launch",
	"Dock",
	"Navpoint",
	"Event",
	"Skipped",
	"Target",
	"Ships Left",
	"Detect",
	"Range",
	"Event (ALL)",
	"Event (ANY)",
	"Confirmed Fix",
	"Facing Down",
	"System Disabled"
};

const char*
MissionEvent::EventName() const
{
	return event_names[event];
}

const char*
MissionEvent::EventName(int n)
{
	return event_names[n];
}

int
MissionEvent::EventForName(const char* n)
{
	for (int i = 0; i < NUM_EVENTS; i++)
		if (!_stricmp(n, event_names[i]))
			return i;

	return 0;
}

const char*
MissionEvent::TriggerName() const
{
	return trigger_names[trigger];
}

const char*
MissionEvent::TriggerName(int n)
{
	return trigger_names[n];
}

int
MissionEvent::TriggerForName(const char* n)
{
	for (int i = 0; i < NUM_TRIGGERS; i++)
		if (!_stricmp(n, trigger_names[i]))
			return i;

	return 0;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWDetectionRule,"Starshatter.Operations.DetectionRule",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWDetectionRule::RunTest(const FString&)
{
    TestEqual(TEXT("Legacy index"), MissionEvent::TriggerForName("Detect"), 11);
    TestEqual(TEXT("Fix roundtrip"), MissionEvent::TriggerForName("Confirmed Fix"), int(MissionEvent::TRIGGER_CONFIRMED_FIX));
    TestFalse(TEXT("Absent contact"), MissionEvent::MatchesDetection(nullptr, MissionEvent::TRIGGER_DETECT));
    SimContact Empty;
    TestFalse(TEXT("Unsampled"), MissionEvent::MatchesDetection(&Empty, MissionEvent::TRIGGER_DETECT));
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWSectorTrigger,"Starshatter.Operations.SectorTrigger",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWSectorTrigger::RunTest(const FString&)
{
    bool Ready=false;
    TestFalse(TEXT("No false loss at spawn"),LossEdge(Ready,false,true));
    TestFalse(TEXT("Arm"),LossEdge(Ready,true,false));
    TestTrue(TEXT("Collapse"),LossEdge(Ready,false,true));
    TestFalse(TEXT("Ignore fluctuations"),LossEdge(Ready,false,false));
    TestFalse(TEXT("No duplicate"),LossEdge(Ready,false,true));
    TestEqual(TEXT("Facing schema"),MissionEvent::TriggerForName("Facing Down"),int(MISSIONEVENT_TRIGGER::TRIGGER_FACING_DOWN));
    TestEqual(TEXT("System schema"),MissionEvent::TriggerForName("System Disabled"),int(MISSIONEVENT_TRIGGER::TRIGGER_SYSTEM_DISABLED));
    return true;
}
#endif
