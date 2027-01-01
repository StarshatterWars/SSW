/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Sim.cpp
	AUTHOR:       Carlos Bott
	ORIGINAL:     John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Simulation Universe and Region classes
*/

#include "Sim.h"
#include "../Mission/AirfieldOperations.h"
#include "JanekStationShipActor.h"
#include "TrafficThreat.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "NativeSimulationWorker.h"
#include "GalaxyTrafficSubsystem.h"
#include "LedgerCommandAI.h"
#include "StationServices.h"
#include "OwnedHullCondition.h"
#include "OwnedHullLocation.h"
#include "MissionHullAccessRules.h"
#include "ShipInsuranceSubsystem.h"
#include "ShipCommerceAI.h"
#include "FractalVerseSubsystem.h"
#include "ProductionCatalog.h"
#include "SimDataEvents.h"
#include "LocalGameStateSubsystem.h"
#include "SplashDamageRules.h"
#include "RadioView.h"
#include "PlayerFlightAccess.h"
#include "FreeFlightAssignment.h"
#include "AcceptanceAI.h"
#include "AgentCatalogSubsystem.h"
#include "ContractLedger.h"
#include "ContractSaveTransaction.h"
#include "StarshatterPlayerSubsystem.h"
#include "OrionSortieBoard.h"
#include "OrionShipActor.h"
#include "CargoCatalogSubsystem.h"
#include "EconomyRuntime.h"
#include "EconomyAI.h"
#include "Misc/ScopeExit.h"
#include "BiddingAI.h"
#include "SettlementAI.h"
#include "SSWSessionLobbyGameMode.h"
#include "SSWGameInstance.h"
#include "CampaignSave.h"
#include "CampaignFleet.h"
#include "Campaign.h"
#include "MissionInfo.h"
#include "Templates/UnrealTemplate.h"
#include "RadioVox.h"
#include "RadioView.h"
#include "HUDSounds.h"
#include "SimEvent.h"
#include "SimObject.h"
#include "SimRegion.h"
#include "Starshatter.h"
#include "OfflineCutsceneExport.h"
#include "StarSystem.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "CampaignFleetTransit.h"
#include "Engine/DataTable.h"
#include "SimContact.h"
#include "Ship.h"
#include "ShipDesign.h"
#include "SimElement.h"
#include "Instruction.h"
#include "Computer.h"
#include "RadioTraffic.h"
#include "SimShot.h"
#include "WeaponDesignRegistry.h"
#include "Drone.h"
#include "Explosion.h"
#include "Debris.h"
#include "Asteroid.h"
#include "MiningAI.h"
#include "TrafficAI.h"
#include "TransportAI.h"
#include "ProductionAI.h"
#include "Drive.h"
#include "QuantumDrive.h"
#include "QuantumTravel.h"
#include "Sensor.h"
#include "NavLight.h"
#include "Shield.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "Hangar.h"
#include "FlightDeck.h"
#include "Sky.h"
#include "Grid.h"
#include "MFDView.h"
#include "AudioConfig.h"
#include "Mission.h"
#include "MissionEvent.h"
#include "CameraManager.h"
#include "TerrainRegion.h"
#include "MusicManager.h"
#include "Combatant.h"
#include "CombatGroup.h"
#include "CombatUnit.h"
#include "HUDView.h"
#include "SeekerAI.h"
#include "ShipAI.h"
#include "Power.h"
#include "Callsign.h"
#include "GameScreen.h"
#include "Terrain.h"
#include "TerrainPatch.h"
#include "SimScene.h"
#include "Game.h"
#include "Sound.h"
#include "Bolt.h"
#include "Solid.h"
#include "ShipLoad.h"
#include "Sprite.h"
#include "SimLight.h"
#include "ParseUtil.h"
#include "MouseController.h"
#include "PlayerCharacter.h"
#include "Random.h"
#include "SimModel.h"
#include "Video.h"
#include "Graphic.h"
#include "GameStructs.h"
#include "MissionLoad.h"
#include "MissionShip.h"

#include "ShipDesignRegistry.h"
#include "CombatGroupRegistry.h"
#include "GameStructs_System.h"

#include "SSWRuntimeSubsystem.h"
#include "ShipActor.h"
#include "OfflineCutsceneExport.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"


// Minimal Unreal includes (logging + FVector):
#include "CoreMinimal.h"
#include "Logging/LogMacros.h"
#include "Math/Vector.h"
#include "Math/RandomStream.h"
#include "HAL/PlatformString.h"
#include "Containers/StringConv.h"

#include "SSWRuntimeSubsystem.h"

// Phase 14: Hide staged wingmen visuals without removing their legacy Ship
// objects, deck occupancy, or combat-group membership.
static void SetStagedWingmanVisualHidden(Ship* Wingman, bool bHidden)
{
    if (!Wingman || !GEngine) return;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        UWorld* World = Context.World();
        if (!World) continue;
        for (TActorIterator<AShipActor> It(World); It; ++It)
        {
            AShipActor* Visual = *It;
            if (IsValid(Visual) && Visual->GetRuntimeShip() == Wingman &&
                Visual->IsHidden() != bHidden)
            {
                Visual->SetActorHiddenInGame(bHidden);
                UE_LOG(LogTemp, Display,
                    TEXT("[CarrierLaunch][WINGMAN_VISUAL] Ship='%hs' Hidden=%d"),
                    Wingman->GetName(), bHidden ? 1 : 0);
            }
        }
    }
}

// --------------------------------------------------------------------
// FVector helpers
// --------------------------------------------------------------------

static USSWRuntimeSubsystem* GetSSWRuntimeSubsystem()
{
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World =
				Context.World();

			if (!World)
			{
				continue;
			}

			UGameInstance* GI =
				World->GetGameInstance();

			if (!GI)
			{
				continue;
			}

			USSWRuntimeSubsystem* RuntimeSS =
				GI->GetSubsystem<USSWRuntimeSubsystem>();

			if (RuntimeSS)
			{
				return RuntimeSS;
			}
		}
	}

	return nullptr;
}


static FORCEINLINE double VecLen(const FVector& V)
{
	return V.Size();
}

// Normalizes V in-place; returns original length (legacy Point::Normalize semantics)
static FORCEINLINE double NormalizeRetLen(FVector& V)
{
	const double Len = V.Size();
	if (Len > SMALL_NUMBER)
	{
		V /= Len;
	}
	else
	{
		V = FVector::ZeroVector;
	}
	return Len;
}

const char* FormatGameTime();

// +--------------------------------------------------------------------+

class SimHyper
{
public:
	SimHyper(Ship* o, SimRegion* r, const FVector& l, int t, bool h, Ship* fc1, Ship* fc2, bool Stop)
		: bStopOnArrival(Stop), ship(o), rgn(r), loc(l), type(t), hyperdrive(h), fc_src(fc1), fc_dst(fc2) {
	}

    bool bStopOnArrival;
	Ship* ship;
	SimRegion* rgn;
	FVector     loc;
	int         type;
	bool        hyperdrive;
	Ship* fc_src;
	Ship* fc_dst;
};

// +--------------------------------------------------------------------+

class SimSplash
{
public:
	SimSplash(SimRegion* r, const FVector& l, double d, double n)
		: owner_name("Collateral Damage"), loc(l), damage(d), range(n), rgn(r), missile(false) {
	}

	Text        owner_name;
    int SourceId=0, ProjectileId=0;
	FVector     loc;
	double      damage;
	double      range;
	SimRegion* rgn;
	bool        missile;
};

// +--------------------------------------------------------------------+

static bool first_frame = true;

static ShipDesign*
ResolveLegacyShipDesign(
	const FShipDesign* DesignRow,
	const Text& PathHint = Text())
{
	if (!DesignRow)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[ResolveLegacyShipDesign] DesignRow is null"));

		return nullptr;
	}

	//-------------------------------------------------------------
	// 1. ShipName
	//-------------------------------------------------------------

	if (!DesignRow->ShipName.IsEmpty())
	{
		ShipDesign* Design =
			ShipDesignRegistry::FindLegacy(
				DesignRow->ShipName);

		if (Design)
		{
			UE_LOG(LogTemp, Verbose,
				TEXT("[ResolveLegacyShipDesign] Resolved by ShipName='%s'"),
				*DesignRow->ShipName);

			return Design;
		}
	}

	//-------------------------------------------------------------
	// 2. DisplayName
	//-------------------------------------------------------------

	if (!DesignRow->DisplayName.IsEmpty())
	{
		ShipDesign* Design =
			ShipDesignRegistry::FindLegacy(
				DesignRow->DisplayName);

		if (Design)
		{
			UE_LOG(LogTemp, Verbose,
				TEXT("[ResolveLegacyShipDesign] Resolved by DisplayName='%s'"),
				*DesignRow->DisplayName);

			return Design;
		}
	}

	//-------------------------------------------------------------
	// 3. Model
	//-------------------------------------------------------------

	if (!DesignRow->Model.IsEmpty())
	{
		ShipDesign* Design =
			ShipDesignRegistry::FindLegacy(
				DesignRow->Model);

		if (Design)
		{
			UE_LOG(LogTemp, Verbose,
				TEXT("[ResolveLegacyShipDesign] Resolved by Model='%s'"),
				*DesignRow->Model);

			return Design;
		}
	}

	UE_LOG(LogTemp, Error,
		TEXT("[ResolveLegacyShipDesign] FAILED ShipName='%s' DisplayName='%s' Model='%s' PathHint='%s'"),
		*DesignRow->ShipName,
		*DesignRow->DisplayName,
		*DesignRow->Model,
		ANSI_TO_TCHAR(PathHint.data()));

	return nullptr;
}

static const FShipDesign* ResolveRowFromLegacyShipDesign(const ShipDesign* LegacyDesign)
{
	if (!LegacyDesign)
		return nullptr;

	return ShipDesignRegistry::Find(LegacyDesign->name);
}

Sim* Sim::sim = 0;

Sim::Sim(MotionController* InCtrl)
	: 
    active_region(nullptr),
    star_system(nullptr),
    dust(nullptr),
    cam_dir(nullptr),
    ctrl(InCtrl),
    test_mode(false),
    grid_shown(false),
    mission(nullptr),
    start_time(0)
{
    MarketChangeHandle=FSimDataEvents::Changed().AddLambda([this](const FEconomyState& State){if(&ReadEconomy()==&State){bMarketDirty=true;bContractDirty=true;++EconomyRevision;}});
	Drive::Initialize();
	FlightDeck::Initialize();
	NavLight::Initialize();
	SimShot::Initialize();
	MFDView::Initialize();
	Asteroid::Initialize();

	scene = new SimScene();
	// Singleton hookup:
	if (!sim)
	{
		sim = this;
		UE_LOG(LogTemp, Log, TEXT("Sim singleton set (Sim::sim = this)."));
	}
	else if (sim != this)
	{
		UE_LOG(LogTemp, Warning, TEXT("Sim singleton already set; new Sim instance created but not assigned."));
	}

	cam_dir = CameraManager::GetInstance();
	if (!cam_dir)
	{
		UE_LOG(LogTemp, Warning, TEXT("CameraManager::GetInstance() returned null."));
	}
}

Sim::~Sim()
{
    FSimDataEvents::Changed().Remove(MarketChangeHandle);
	UnloadMission();

	SimShot::Close();
	FlightDeck::Close();
	NavLight::Close();
	Token::close();
	Asteroid::Close();

	delete scene;
	scene = nullptr;

	if (sim == this)
		sim = 0;
}

// +--------------------------------------------------------------------+

void
Sim::CommitMission()
{
    // Commit is also called when aborting. Persist only a completed campaign
    // assignment, and use mission ownership to exclude standalone missions.
    const auto* RuntimeContext = GetSSWRuntimeSubsystem();
    const auto* GameContext = RuntimeContext ? Cast<USSWGameInstance>(RuntimeContext->GetGameInstance()) : nullptr;
    const bool bTrainingTest = GameContext && GameContext->IsTrainingTestSession();
    Campaign* ActiveCampaign = Campaign::GetCampaign();
    if(!bTrainingTest && mission && ActiveCampaign && ActiveCampaign->OwnsMission(mission))
        if(auto* Runtime=GetSSWRuntimeSubsystem())if(auto* GI=Cast<USSWGameInstance>(Runtime->GetGameInstance()))
        {FCampaignFleet::CommitObjectives(*ActiveCampaign,*mission);FCampaignFleet::Capture(*ActiveCampaign,*this);GI->SaveCampaign();}
    if (!bTrainingTest && mission && ActiveCampaign && ActiveCampaign->OwnsMission(mission))
        if (auto* Runtime = GetSSWRuntimeSubsystem())
            if (auto* Instance = Runtime->GetGameInstance())
                if (Ship* Pilot = GetPlayerShip(); Pilot && Pilot->GetCarrier())
                    SaveOrionSortieHistory(*Pilot->GetCarrier(), *Instance);

    if (!bTrainingTest && mission && mission->IsComplete() && ActiveCampaign &&
        ActiveCampaign->OwnsMission(mission) &&
        !ActiveCampaign->IsCutsceneMission(mission->GetIdentity()))
    {
        if (USSWRuntimeSubsystem* Runtime = GetSSWRuntimeSubsystem())
        {
            if (USSWGameInstance* GI = Cast<USSWGameInstance>(Runtime->GetGameInstance()))
            {
                UCampaignSave* Save = GI->CampaignSave;
                if (Save && Save->CampaignIndex == ActiveCampaign->GetCampaignId() &&
                    Save->RecordCompletedMission(ActiveCampaign, mission))
                {
                    Save->RestoreProgress(ActiveCampaign);
                    GI->SaveCampaign();
                }
            }
        }
    }
	for (int i = 0; i < regions.size(); i++)
		regions[i]->CommitMission();

	if (ShipStats::NumStats() > 0) {
		UE_LOG(LogTemp, Log,
			TEXT("\n\nFINAL SCORE '%s'"),
			ANSI_TO_TCHAR(mission->GetName()));

		UE_LOG(LogTemp, Log,
			TEXT("Name              Kill1  Kill2  Died   Colls  Points  Cmd Pts"));

		UE_LOG(LogTemp, Log,
			TEXT("----------------  -----  -----  -----  -----  ------  ------"));

		int tk1 = 0;
		int tk2 = 0;
		int td = 0;
		int tc = 0;

		for (int i = 0; i < ShipStats::NumStats(); i++) {
			ShipStats* s = ShipStats::GetStats(i);
			s->Summarize();

			UE_LOG(LogTemp, Log,
				TEXT("%-16s  %5d  %5d  %5d  %5d  %6d  %6d"),
				ANSI_TO_TCHAR(s->GetName()),
				s->GetGunKills(),
				s->GetMissileKills(),
				s->GetDeaths(),
				s->GetColls(),
				s->GetPoints(),
				s->GetCommandPoints());

			tk1 += s->GetGunKills();
			tk2 += s->GetMissileKills();
			td += s->GetDeaths();
			tc += s->GetColls();

			CombatGroup* group = s->GetCombatGroup();

			if (group && !bTrainingTest) {
				Combatant* c = group->GetCombatant();

				if (c)
					c->AddScore(s->GetPoints());

				if (s->GetElementIndex() == 1)
					group->SetSorties(group->GetSorties() + 1);

				group->SetKills(group->GetKills() + s->GetGunKills() + s->GetMissileKills());
				group->SetPoints(group->GetPoints() + s->GetPoints());
			}

			if (s->IsPlayer() && !bTrainingTest) {
				PlayerCharacter* p = PlayerCharacter::GetCurrentPlayer();
				p->ProcessStats(s, start_time);

				if (mission && mission->GetMissionType() == (int)EMissionType::TRAINING &&
					s->GetDeaths() == 0 && s->GetColls() == 0)
					p->SetTrained(mission->GetIdentity());

				PlayerCharacter::Save(); // save training state right now before we forget!
			}
		}

		UE_LOG(LogTemp, Verbose, TEXT("--------------------------------------------"));

		UE_LOG(LogTemp, Verbose,
			TEXT("TOTAL             %5d  %5d  %5d  %5d"),
			tk1, tk2, td, tc);

		ShipStats::Initialize();
	}
}

// +--------------------------------------------------------------------+

void Sim::UnloadMission()
{
    PreparedSceneGate.Reset();
    if (bUnloadingMission) return;
    TGuardValue<bool> UnloadGuard(bUnloadingMission, true);
    if(auto* World=NetworkWorld.Get())if(auto* Instance=World->GetGameInstance())if(auto* Insurance=Instance->GetSubsystem<UShipInsuranceSubsystem>())Insurance->FlushLossBeforeTransition();
    const int RegionCount = regions.size();
    const int JumpCount = jumplist.size();
    const int SplashCount = splashlist.size();
    if (!AssignedAgentPilot.IsNone() && mission)
    {
        if (auto* Runtime = GetSSWRuntimeSubsystem())
            if (auto* Instance = Cast<USSWGameInstance>(Runtime->GetGameInstance()))
                Instance->GetTrainingAgent().Interrupt(AssignedAgentPilot, AssignedAgentMissionId);
    }
    if(auto* Runtime=GetSSWRuntimeSubsystem())if(auto* Instance=Runtime->GetGameInstance())if(auto* State=Instance->GetSubsystem<ULocalGameStateSubsystem>())State->CaptureBeforeMissionUnload();
    AssignedAgentPilot = NAME_None;
    AssignedAgentMissionId = INDEX_NONE;
    bPlayerDocked = false;
    DeferredPlayerWingmen.Reset();
    for (auto& Run : JanekMiningRuns) Run.Value.Contract.Release(GetEconomy());
    JanekMiningRuns.Reset();
    TrainingContracts.Reset();bContractDirty=true;bContractWorkerPending=false;bMarketWorkerPending=false;NextContractMaintenanceUtc=0;
    TrainingContractAccounts.Reset();
    JanekRefinery = {};
    GetEconomy().MiningLeases.Reset();
    ProductionViews.Reset();
    IndustrySeconds = 0;
    MarketSeconds = 0;
    DeferredLaunchPlayer = nullptr;
    PendingLaunchPlayer = nullptr;
    bPlayerLaunchRequested = false;
    OrionTrainingLeaderHoldSeconds = 0.0;
    ++SimulationEpoch;
    SimulationWorker.Reset(); // joins outstanding immutable work before mission objects retire
    OnMissionUnloading.Broadcast();

    // Jobs and audio must not retain pointers to the regions being destroyed.
    jumplist.destroy();
    splashlist.destroy();
    RadioVox::DiscardMessages();
    RadioTraffic::DiscardMessages();
    RadioView::ClearMessages();
    if (RadioView* Radio = RadioView::GetInstance()) Radio->CloseMenu();
    HUDSounds::StopSound(HUDSounds::SND_RED_ALERT);
    cam_dir = CameraManager::GetInstance();
    if (cam_dir) cam_dir->SetShip(nullptr);
	// Non-owning scheduler entries must not survive their regions.
	rgn_queue.clear();
	HUDView* hud = HUDView::GetInstance();
	if (hud)
	{
		hud->HideAll();
        hud->SetTarget(nullptr);
        hud->SetShip(nullptr);
	}

	ShipStats::Initialize();

	events.destroy();
	mission_elements.destroy();
	elements.destroy();
	finished.destroy();

	if (active_region)
	{
		active_region->Deactivate();
	}

	if (star_system)
	{
		star_system->Deactivate();
	}

	if (mission)
	{
		mission->SetActive(false);
		mission->SetComplete(true);
	}

    // All regions release transients and visual bindings before any ship
    // storage disappears. Cross-region observers and carrier links stay valid.
    TSet<Ship*> OwnedShips;
    for (int i = 0; i < regions.size(); ++i)
        if (regions[i]) regions[i]->ReleaseMissionObjects(OwnedShips);
    for (Ship* OwnedShip : OwnedShips) OwnedShip->Destroy();
    for (Ship* OwnedShip : OwnedShips) delete OwnedShip;
    regions.destroy();
    UE_LOG(LogTemp, Log, TEXT("[MissionCleanup] Released Regions=%d Ships=%d PendingJumps=%d PendingSplashes=%d"),
        RegionCount, OwnedShips.Num(), JumpCount, SplashCount);

	if (scene)
	{
		scene->Collect();
	}

	GRAPHIC_DESTROY(dust);

	star_system = nullptr;
	active_region = nullptr;
	mission = nullptr;

	RadioTraffic::DiscardMessages();

	cam_dir = CameraManager::GetInstance();
	if (cam_dir)
	{
		cam_dir->SetShip(nullptr);
	}

    start_time = 0;
    first_frame = true;
    bResolvingTimeSkip = false;
    grid_shown = false;
    AudioConfig::SetTraining(false);
}

bool
Sim::IsActive() const
{
	return mission && mission->IsActive();
}

bool
Sim::IsComplete() const
{
	return mission && (mission->IsComplete() || mission->HasReachedScriptedEnd());
}

// +--------------------------------------------------------------------+

void
Sim::LoadMission(Mission* m, bool preload_textures)
{
	cam_dir = CameraManager::GetInstance();

	if (!mission) {
		mission = m;
		mission->SetComplete(false);
		mission->ResetScriptedEnding();
		mission->SetActive(true);

		if (preload_textures) {
			Video* video = Game::GetVideo();
			List<SimModel>    all_models;
			// Textures are Unreal assets now (e.g., UTexture2D*), so legacy Bitmap preload is disabled.

			ListIter<MissionElement> elem_iter = mission->GetElements();
			while (++elem_iter) {
				MissionElement* elem = elem_iter.value();
				ShipDesign* design = ResolveLegacyShipDesign(elem->GetShipDesign(), elem->GetPath());

				if (design) {
					for (int i = 0; i < 4; i++) {
						List<SimModel>& models = (List<SimModel>&) design->models[i]; // cast-away const

						ListIter<SimModel> model_iter = models;
						while (++model_iter) {
							SimModel* model = model_iter.value();
							if (!all_models.contains(model)) {
								all_models.append(model);

								ListIter<Surface> surf_iter = model->GetSurfaces();
								while (++surf_iter) {
									Surface* surface = surf_iter.value();
									video->PreloadSurface(surface);
								}
							}
						}
					}
				}
			}
		}
	}
}

void
Sim::ExecMission()
{
    if(auto* Runtime=GetSSWRuntimeSubsystem())if(auto* Instance=Runtime->GetGameInstance())
        if(auto* State=Instance->GetSubsystem<ULocalGameStateSubsystem>();State && !State->PrepareHullRegistry(HullRegistry))
        {UE_LOG(LogTemp,Error,TEXT("[HullRegistry] Invalid checkpoint registry; mission provisioning stopped."));return;}
	cam_dir =
		CameraManager::GetInstance();

	//-------------------------------------------------------------
	// UE PORT SAFETY:
	// Legacy sim still expects a valid SimScene object.
	//-------------------------------------------------------------
	if (!scene)
	{
		scene =
			new SimScene();

		UE_LOG(LogTemp, Warning,
			TEXT("[Sim::ExecMission] Created missing SimScene"));
	}

	//-------------------------------------------------------------
	// Validate mission
	//-------------------------------------------------------------
	if (!mission)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[Sim::ExecMission] No mission to execute"));

		return;
	}

	//-------------------------------------------------------------
	// Already executing?
	//-------------------------------------------------------------
	if (elements.size() || finished.size())
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[Sim::ExecMission] Mission already executing '%hs'"),
			mission->GetName());

		return;
	}

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ExecMission] BEGIN Mission='%hs'"),
		mission->GetName());

	//-------------------------------------------------------------
	// Reset camera manager
	//-------------------------------------------------------------
	if (cam_dir)
	{
		cam_dir->Reset();
	}

	//-------------------------------------------------------------
	// Stardate
	//-------------------------------------------------------------
	if (mission->GetStardate() > 0)
	{
		StarSystem::SetBaseTime(
			mission->GetStardate(),
			true);
	}

	//-------------------------------------------------------------
	// UE PORT:
	//
	// DO NOT access mission->GetStarSystem().
	//
	// FS_CampaignMission-created Mission objects do not currently
	// initialize legacy Mission::star_system safely.
	//
	// Unreal already created SimRegions separately.
	//-------------------------------------------------------------
	star_system =
		nullptr;

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ExecMission] UE mission path: skipping legacy StarSystem activation"));

	//-------------------------------------------------------------
	// Ensure regions exist
	//-------------------------------------------------------------
	if (regions.size() <= 0)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[Sim::ExecMission] No SimRegions available"));

		return;
	}

	//-------------------------------------------------------------
	// Build region links only
	//-------------------------------------------------------------
	BuildLinks();

	//-------------------------------------------------------------
	// Activate mission region
	//-------------------------------------------------------------
	if (!active_region)
	{
		const char* MissionRegion =
			mission->GetRegion();

		if (MissionRegion &&
			MissionRegion[0])
		{
			SimRegion* Region =
				FindRegion(
					MissionRegion);

			if (Region)
			{
				ActivateRegion(
					Region);

				UE_LOG(LogTemp, Verbose,
					TEXT("[Sim::ExecMission] Activated MissionRegion '%hs'"),
					Region->GetName());
			}
		}
	}

	//-------------------------------------------------------------
	// Fallback region
	//-------------------------------------------------------------
	if (!active_region &&
		regions.size() > 0)
	{
		ActivateRegion(
			regions[0]);

		UE_LOG(LogTemp, Warning,
			TEXT("[Sim::ExecMission] Activated fallback region '%hs'"),
			regions[0]->GetName());
	}

	//-------------------------------------------------------------
	// Fatal if still no region
	//-------------------------------------------------------------
	if (!active_region)
	{
		UE_LOG(LogTemp, Error,
			TEXT("[Sim::ExecMission] No active region available"));

		return;
	}

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ExecMission] ActiveRegion='%hs'"),
		active_region->GetName());

	//-------------------------------------------------------------
	// Create runtime entities
	//-------------------------------------------------------------
    if(auto* Story=Campaign::GetCampaign();Story && Story->OwnsMission(mission))FCampaignFleet::Prepare(*Story);
	CreateElements();

    // The offline shot uses the authored cast. Do not instantiate the
    // persistent roster's facilities across every loaded star system.
    if (!OfflineCutsceneExport::IsRequested())
    {
        if (mission->IsFreeFlight())
            CampaignFleetTransit::EnsureUniverseGates(*this);

        // Campaign missions may already include the roster station. Scripted
        // missions use the same placement when they load its orbital region.
        for (ListIter<SimRegion> Regions = regions; ++Regions;)
        {
            SimRegion* Region = Regions.value();
            if (!Region || !Region->IsOrbital()) continue;
            for (const FS_CombatGroup* Group : CombatGroupRegistry::FindByRegion(UTF8_TO_TCHAR(Region->GetName())))
            {
                if (!Group) continue;
                const FString& Name = Group->Name;
                const auto* Unit = Group->Unit.FindByPredicate([](const FS_CombatGroupUnit& Entry)
                {
                    return Entry.UnitDesign.Equals(TEXT("GOD")) || Entry.UnitDesign.StartsWith(TEXT("Station"),ESearchCase::IgnoreCase) || Entry.UnitDesign.Equals(TEXT("Processing Facility"),ESearchCase::IgnoreCase) || Entry.UnitDesign.Equals(TEXT("Shipyard"),ESearchCase::IgnoreCase);
                });
                if (!Unit) continue;
                const auto StationName = StringCast<ANSICHAR>(*Name);
                Ship* Station = FindShip(StationName.Get(), Region->GetName());
                if (!Station)
                {
                    ShipDesign* Design = ShipDesignRegistry::FindLegacy(Unit->UnitDesign);
                    if (!Design) continue;
                    Station = CreateShip(StationName.Get(), "", Design, Region->GetName(), Group->Location, Group->Iff, 0);
                }
                if (Hangar* GuestHangar = Station ? Station->GetHangar() : nullptr)
                    if (const ShipDesign* Fighter = ShipDesignRegistry::FindLegacy("Falcon"))
                        GuestHangar->CreateSquadron("Transient Flights", nullptr, Fighter, 4, Group->Iff, nullptr, 0, 4);
            }
        }
    }

    // T1 patrols on the other side of Archon. Keep this practice field
    // mission-local so the shared Janek region and T2 route stay intact.
    if (mission->GetIdentity() == 101 &&
        (FCStringAnsi::Stricmp(mission->GetSystem(), "Janus") == 0 ||
         FCStringAnsi::Stricmp(mission->GetSystem(), "Janus System") == 0) &&
        FCStringAnsi::Stricmp(active_region->GetName(), "Janek") == 0)
    {
        const FVector Center(-30000, 0, 0);
        const FVector AsteroidBase(-42000, 0, 0);
        active_region->SetTrainingAsteroidField(OtherHand(Center));
        FRandomStream Field(101);
        for (int Index = 0; Index < 48;)
        {
            const double Angle = Field.FRandRange(0.0, 2.0 * PI);
            const double Radius = FMath::Sqrt(Field.FRand());
            const double Height = Field.FRandRange(-2000.0, 2000.0);
            const FVector Position = Center + FVector(12000.0 * Radius * FMath::Cos(Angle),
                6500.0 * Radius * FMath::Sin(Angle), Height);
            // Keep the central station and the base's approach corridor clear.
            if (FVector::DistSquared(Position, Center) < FMath::Square(2500.0) ||
                (FMath::Abs(Position.X - AsteroidBase.X) < 3000.0 && FMath::Abs(Position.Z) < 1500.0))
                continue;
            CreateAsteroid(OtherHand(Position), Index++, 5e7, active_region);
        }
    }

	// The authored player element, not its design name or Unreal visual,
	// owns the mission camera. Bind only after CreateElements has created
	// the corresponding legacy Ship and registered it in a SimRegion.
	if (MissionElement* AuthoredPlayer = mission->GetPlayer())
	{
		Ship* PlayerShip = nullptr;
		const int32 PlayerIndex = AuthoredPlayer->GetPlayerIndex();
		if (SimElement* PlayerElement = FindElement(AuthoredPlayer->GetName()))
		{
			PlayerShip = PlayerElement->GetShip(PlayerIndex > 0 ? PlayerIndex : 1);
		}
		if (!PlayerShip && PlayerIndex == 1)
		{
			PlayerShip = FindShip(AuthoredPlayer->GetName());
		}

		if (PlayerShip && PlayerShip->GetRegion())
		{
			PlayerShip->GetRegion()->SetPlayerShip(PlayerShip);
			if (cam_dir)
			{
				cam_dir->SetShip(PlayerShip);
                // Exterior view of the fighter parked in its launch bay.
                // Leave the carrier and legacy deck coordinate systems intact.
                if (PlayerShip->GetFlightPhase() == EOPSMode::ALERT)
                {
                    cam_dir->SetMode(CameraManager::MODE_CHASE, 0.0);
                    cam_dir->ExecFrame(0.0);
                    UE_LOG(LogTemp, Display,
                        TEXT("[CarrierLaunch][CAMERA_STAGED] Ship='%hs' Mode=CHASE"),
                        PlayerShip->GetName());
                }
			}
			UE_LOG(LogTemp, Log,
				TEXT("[MissionPlayer][BOUND] Element='%hs' Instance='%hs' Region='%hs' PlayerIndex=%d CameraDirector=%s"),
				AuthoredPlayer->GetName().data(), PlayerShip->GetName(),
				PlayerShip->GetRegion()->GetName(), PlayerIndex,
				cam_dir ? TEXT("YES") : TEXT("NO"));
		}
		else
		{
			UE_LOG(LogTemp, Error,
				TEXT("[MissionPlayer][SPAWN_FAILED] Element='%hs' Region='%hs' PlayerIndex=%d Ship=%p"),
				AuthoredPlayer->GetName().data(), AuthoredPlayer->GetRegion().data(),
				PlayerIndex, PlayerShip);
		}
	}
	else
	{
		UE_LOG(LogTemp, Error, TEXT("[MissionPlayer][NO_AUTHORED_PLAYER]"));
	}

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ExecMission] CreateElements complete"));

	ResolveInstructionTargets();

	//-------------------------------------------------------------
	// Mission events
	//-------------------------------------------------------------
	CopyEvents();

	//-------------------------------------------------------------
	// Runtime state
	//-------------------------------------------------------------
	first_frame =
		true;

	start_time =
		Game::GetGameTime();

	AudioConfig::SetTraining(
		mission->GetMissionType() ==
		(int)EMissionType::TRAINING);

    if (!IsNetworked() && GetPlayerShip())
        if (auto* Runtime = GetSSWRuntimeSubsystem())
            if (auto* Instance = Cast<USSWGameInstance>(Runtime->GetGameInstance()))
                if (const auto* Pilot = PlayerCharacter::GetCurrentPlayer())
                {
                    const FName PilotId = AgentAI::PilotKey(*Pilot);
                    const auto* Queued = Instance->GetTrainingAgent().Find(PilotId);
                    auto* Catalog = Instance->GetSubsystem<UAgentCatalogSubsystem>();
                    if (Queued && Catalog && Catalog->CanAccept(Queued->MissionId, Queued->Issuer) &&
                        Catalog->GetMission(Queued->MissionId) == mission)
                    {
                        const int32 JournalId = Queued->MissionId;
                        if (Instance->GetTrainingAgent().Start(PilotId, JournalId))
                        {
                            AssignedAgentPilot = PilotId;
                            AssignedAgentMissionId = JournalId;
                        }
                    }
                }

    if(auto* Runtime=GetSSWRuntimeSubsystem())if(auto* Instance=Runtime->GetGameInstance())if(auto* State=Instance->GetSubsystem<ULocalGameStateSubsystem>())
        if(State->RestoreWorld(*this) && GetPlayerShip() && GetPlayerShip()->GetFlightPhase()>EOPSMode::ALERT)
        {PendingLaunchPlayer=nullptr;DeferredLaunchPlayer=nullptr;bPlayerLaunchRequested=true;}

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ExecMission] COMPLETE Mission='%hs' Regions=%d Elements=%d"),
		mission->GetName(),
		regions.size(),
		elements.size());
}

// +--------------------------------------------------------------------+

void
Sim::CreateRegions()
{
	const char* active_region_name = 0;

	if (mission)
		active_region_name = mission->GetRegion();
	else return;

	ListIter<StarSystem> iter = mission->GetSystemList();
	while (++iter) {
		StarSystem* sys = iter.value();

		// insert objects from star system:
		ListIter<OrbitalBody> star = sys->GetBodies();
		while (++star) {
			ListIter<OrbitalBody> planet = star->Satellites();
			while (++planet) {
				ListIter<OrbitalBody> moon = planet->Satellites();
				while (++moon) {
					ListIter<OrbitalRegion> rgn = moon->Regions();
					while (++rgn) {
						SimRegion* sim_region = new SimRegion(this, rgn.value());
						regions.append(sim_region);
						if (!strcmp(active_region_name, sim_region->GetName())) {
							ActivateRegion(sim_region);
						}
					}
				}

				ListIter<OrbitalRegion> rgn = planet->Regions();
				while (++rgn) {
					SimRegion* sim_region = new SimRegion(this, rgn.value());
					regions.append(sim_region);
					if (!strcmp(active_region_name, sim_region->GetName())) {
						ActivateRegion(sim_region);
					}
				}
			}

			ListIter<OrbitalRegion> rgn = star->Regions();
			while (++rgn) {
				SimRegion* sim_region = new SimRegion(this, rgn.value());
				regions.append(sim_region);
				if (!strcmp(active_region_name, sim_region->GetName())) {
					ActivateRegion(sim_region);
				}
			}
		}
	}
}

// +--------------------------------------------------------------------+

void
Sim::BuildLinks()
{
	ListIter<SimRegion> iter = regions;
	while (++iter) {
		SimRegion* rgn = iter.value();
		OrbitalRegion* orb = rgn->GetOrbitalRegion();

		if (orb) {
			ListIter<Text> lnk_iter = orb->GetLinks();
			while (++lnk_iter) {
				Text* t = lnk_iter.value();

				SimRegion* tgt = FindRegion(*t);

				if (tgt && !rgn->GetLinks().contains(tgt))
					rgn->GetLinks().append(tgt);
			}
		}
	}
}


static bool IsLeaderFirstTraining(const Mission* MissionDef)
{
    return MissionDef && MissionDef->GetMissionType() == int(EMissionType::TRAINING) &&
        (MissionDef->GetIdentity() == 101 || MissionDef->GetIdentity() == 102);
}

void
Sim::SpawnMissionElement(const char* Name)
{
    if (mission && Name && *Name && !FindElement(Name))
        CreateElements(Name);
}

static bool IsMilitaryCargoObjective(Mission& MissionDef, MissionElement& CargoElement, const char* ShipName)
{
    const auto Type = static_cast<EMissionType>(MissionDef.GetMissionType());
    if (Type == EMissionType::ESCORT_FREIGHT || Type == EMissionType::ESCORT_SHUTTLE)
        if (const MissionElement* Player = MissionDef.GetPlayer(); Player && Player->GetIFF() == CargoElement.GetIFF())
            return true;

    for (ListIter<MissionElement> Element = MissionDef.GetElements(); ++Element;)
    {
        for (ListIter<Instruction> Objective = Element->GetObjectives(); ++Objective;)
        {
            switch (Objective->GetAction())
            {
            case EInstruction::Escort:
            case EInstruction::Defend:
            case EInstruction::Intercept:
            case EInstruction::Strike:
            case EInstruction::Assault:
                if (const char* Target = Objective->GetTargetName(); Target && *Target &&
                    (FCStringAnsi::Stricmp(Target, ShipName) == 0 ||
                     FCStringAnsi::Stricmp(Target, CargoElement.GetName().data()) == 0))
                    return true;
                break;
            default:
                break;
            }
        }
    }
    return false;
}

void
Sim::CreateElements(const char* SpawnName)
{
    TArray<Text> DeferredNames;
    if (!SpawnName) {
        ListIter<MissionEvent> EventIter = mission->GetEvents();
        while (++EventIter) {
            const MissionEvent* Event = EventIter.value();
            if (Event && Event->Event() == MissionEvent::SPAWN)
                DeferredNames.Add(Event->EventShip());
        }
    }
    TSet<MissionElement*> SeenEntries;
    TArray<MissionElement*> SeenSingleUnits;

    TArray<MissionElement*> OrderedElements;
    for (int SpawnPass=0; SpawnPass<3; ++SpawnPass) {
        ListIter<MissionElement> SourceIter=mission->GetElements();
        while (++SourceIter) {
            MissionElement* Entry=SourceIter.value();
            if (!Entry) continue;
            if (SpawnName ? Entry->GetName() != SpawnName : DeferredNames.Contains(Entry->GetName()))
                continue;
            const int EntryPass=Entry->IsSquadron() ? 1 :
                ((Entry->GetSquadron().length() || Entry->GetCarrier().length()) ? 2 : 0);
            if (EntryPass==SpawnPass) OrderedElements.Add(Entry);
        }
    }
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    if (const TCHAR* QA=JanekOperations::ProbeDesign(); QA && mission->IsFreeFlight())
        if (const auto* Design=ShipDesignRegistry::Find(FName(QA)))
            for (auto* Entry:OrderedElements)
            {
                if (!Entry || Entry->GetIFF()!=1 || Entry->GetPlayerIndex()<=0) continue;
                // Alpha inherits the airfield from its squadron. Use the same
                // test airframe on both sides of the inventory reservation.
                auto* Squadron=mission->FindElement(Entry->GetSquadron());
                if (!Squadron || !Squadron->IsSquadron() ||
                    FCStringAnsi::Stricmp(Squadron->GetCarrier().data(),"Janek Station")!=0) continue;
                for (auto* Item : {Squadron,Entry})
                {
                    Item->SetShipDesign(Design);
                    Item->SetPath(TCHAR_TO_ANSI(QA));
                }
            }
#endif
    for (MissionElement* MissionElem : OrderedElements) {
		if (!MissionElem)
			continue;

        if(auto* Story=Campaign::GetCampaign();Story && Story->OwnsMission(mission) &&
           Story->GetPersistentFleet().ClearedMinefields.Contains(FCampaignFleet::MinefieldKey(*MissionElem)))continue;

        if (SeenEntries.Contains(MissionElem))
        {
            UE_LOG(LogTemp, Warning, TEXT("[MissionDuplicate] Skipped repeated mission entry '%hs' Ptr=%p"),
                MissionElem->GetName().data(), MissionElem);
            continue;
        }
        SeenEntries.Add(MissionElem);
        // Only single-ship entries for the same actual campaign unit qualify.
        // Squadron inventory and fighter packages can legitimately share a unit.
        if (!MissionElem->IsSquadron() && MissionElem->Count()==1 && MissionElem->GetCombatUnit())
        {
            bool Duplicate=false;
            for (MissionElement* Previous : SeenSingleUnits)
            {
                if (Previous->GetCombatUnit()==MissionElem->GetCombatUnit() &&
                    Previous->GetName()==MissionElem->GetName() &&
                    Previous->GetRegion()==MissionElem->GetRegion() &&
                    Previous->GetIFF()==MissionElem->GetIFF() &&
                    Previous->IsPlayer()==MissionElem->IsPlayer())
                {
                    UE_LOG(LogTemp, Warning, TEXT("[MissionDuplicate] Skipped repeated campaign unit '%hs' Unit=%p Entries=%p/%p"),
                        MissionElem->GetName().data(), MissionElem->GetCombatUnit(), Previous, MissionElem);
                    Duplicate=true;
                    break;
                }
            }
            if (Duplicate) continue;
            SeenSingleUnits.Add(MissionElem);
        }
        UE_LOG(LogTemp, Log, TEXT("[MissionSpawnEntry] Name='%hs' Entry=%p Unit=%p Count=%d Squadron=%d"),
            MissionElem->GetName().data(), MissionElem, MissionElem->GetCombatUnit(),
            MissionElem->Count(), MissionElem->IsSquadron());

		// add element to a carrier?
		if (MissionElem->IsSquadron()) {
            Ship* Carrier = FindShip(MissionElem->GetCarrier());
            if (!Carrier)
                if (SimElement* CarrierElement = FindElement(MissionElem->GetCarrier())) Carrier = CarrierElement->GetShip(1);

			if (Carrier) {
				Hangar* HangarPtr = Carrier->GetHangar();

				if (HangarPtr) {
					int32* DefaultLoadout = nullptr;

					if (MissionElem->GetLoadouts().size()) {
						MissionLoad* MissionLoadPtr = MissionElem->GetLoadouts().at(0);

						if (MissionLoadPtr) {
							if (MissionLoadPtr->GetName().length()) {
								ShipDesign* LegacyDesign =
									ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

								if (LegacyDesign) {
									ListIter<ShipLoad> ShipLoadIter = LegacyDesign->loadouts;

									while (++ShipLoadIter) {
										ShipLoad* ShipLoadPtr = ShipLoadIter.value();

										if (!ShipLoadPtr)
											continue;

										if (MissionLoadPtr->GetName() == ShipLoadPtr->GetName()) {
											DefaultLoadout = ShipLoadPtr->GetLoad();
											break;
										}
									}
								}
							}

							if (!DefaultLoadout) {
								DefaultLoadout = MissionLoadPtr->GetStations();
							}
						}
					}

					ShipDesign* LegacyDesign =
						ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

					HangarPtr->CreateSquadron(
						MissionElem->GetName(),
						MissionElem->GetCombatGroup(),
						LegacyDesign,
						MissionElem->Count(),
						MissionElem->GetIFF(),
						DefaultLoadout,
						MissionElem->MaintCount(),
						MissionElem->DeadCount());

					SimElement* Element = CreateElement(
						MissionElem->GetName(),
						MissionElem->GetIFF(),
						MissionElem->MissionRole());

					Element->SetCarrier(Carrier);
					Element->SetCombatGroup(MissionElem->GetCombatGroup());
					Element->SetCombatUnit(MissionElem->GetCombatUnit());
					Element->SetCount(MissionElem->Count());
					Element->SetRogue(false);
					Element->SetPlayable(false);
					Element->SetLoadout(DefaultLoadout);
				}
			}
		}

		// create the element in space:
		else {
			Ship* Carrier = nullptr;
			Hangar* HangarPtr = nullptr;
			int32 SquadronIndex = -1;
			int32 SlotIndex = 0;

			SimElement* Element = CreateElement(
				MissionElem->GetName(),
				MissionElem->GetIFF(),
				MissionElem->MissionRole());

			Element->SetPlayer(MissionElem->GetPlayerIndex());
			Element->SetCombatGroup(MissionElem->GetCombatGroup());
			Element->SetCombatUnit(MissionElem->GetCombatUnit());
			Element->SetCommandAILevel(MissionElem->GetCommandAI());
            Element->Doctrine = MissionElem->Doctrine;
			Element->SetHoldTime(MissionElem->HoldTime());
			Element->SetZoneLock(MissionElem->GetZoneLock() ? true : false);
			Element->SetRogue(MissionElem->IsRogue());
			Element->SetPlayable(MissionElem->IsPlayable());
			Element->SetIntelLevel(MissionElem->GetIntelLevel());

			if (MissionElem->IsPlayer()) {
				SimRegion* Region = FindRegion(MissionElem->GetRegion());

				if (Region && Region != active_region)
					ActivateRegion(Region);
			}

			if (MissionElem->GetSquadron().length() > 0) {
				MissionElement* SquadronElem = mission->FindElement(MissionElem->GetSquadron());

				if (SquadronElem) {
					Element->SetSquadron(MissionElem->GetSquadron());

					SimElement* Commander = FindElement(SquadronElem->GetCarrier());

					if (Commander) {
						Element->SetCommander(Commander);
						Carrier = Commander->GetShip(1);

						if (Carrier) {
							Element->SetCarrier(Carrier);
							HangarPtr = Carrier->GetHangar();

							if (HangarPtr) {
								for (int32 s = 0; s < HangarPtr->NumSquadrons(); s++) {
									if (HangarPtr->SquadronName(s) == MissionElem->GetSquadron()) {
										SquadronIndex = s;
										break;
									}
								}
							}
						}
					}
				}
			}

			else if (MissionElem->GetCommander().length() > 0) {
				SimElement* Commander = FindElement(MissionElem->GetCommander());

				if (Commander) {
					Element->SetCommander(Commander);
				}
			}

            if (!Carrier)
            {
                Text CarrierName = MissionElem->GetCarrier();
                if (!CarrierName.length()) CarrierName = MissionElem->GetCommander();
                if (CarrierName.length())
                {
                    Ship* Candidate = FindShip(CarrierName);
                    if (!Candidate)
                        if (SimElement* CarrierElement = FindElement(CarrierName)) Candidate = CarrierElement->GetShip(1);
                    if (Candidate && Candidate->GetHangar() && Candidate->NumFlightDecks() > 0)
                    {
                        Carrier = Candidate;
                        HangarPtr = Carrier->GetHangar();
                        Element->SetCarrier(Carrier);
                        Element->SetCommander(Carrier->GetElement());
                        for (int32 Sq = 0; Sq < HangarPtr->NumSquadrons(); ++Sq)
                            if (HangarPtr->SquadronName(Sq) == MissionElem->GetSquadron()) { SquadronIndex = Sq; break; }
                    }
                }
            }

			ListIter<Instruction> ObjectiveIter = MissionElem->GetObjectives();

			while (++ObjectiveIter) {
				Instruction* Objective = ObjectiveIter.value();

				if (!Objective)
					continue;

				Instruction* NewInstruction = new Instruction(*Objective);
				Element->AddObjective(NewInstruction);
			}

			if (MissionElem->GetInstructions().size() > 0) {
				ListIter<Text> InstructionIter = MissionElem->GetInstructions();

				while (++InstructionIter) {
					Element->AddInstruction(*InstructionIter);
				}
			}

			ListIter<Instruction> NavIter = MissionElem->NavList();

			while (++NavIter) {
				SimRegion* Region = FindRegion(NavIter->GetRegionName());

				if (!Region)
					Region = FindRegion(MissionElem->GetRegion());

				if (Region) {
					Instruction* NavPoint = new Instruction(
						Region,
						NavIter->GetLocation(),     // LEGACY: keep raw map/navpoint location here
						NavIter->GetAction());

					NavPoint->SetStatus(NavIter->GetStatus());
					NavPoint->SetEMCON(NavIter->GetEMCON());
					NavPoint->SetFormation(NavIter->GetFormation());
					NavPoint->SetSpeed(NavIter->GetSpeed());
					NavPoint->SetTarget(NavIter->GetTargetName());
					NavPoint->SetHoldTime(NavIter->GetHoldTime());
					NavPoint->SetFarcast(NavIter->GetFarcast());

					Element->AddNavPoint(NavPoint);
				}
			}

			bool bAlertPrep = false;
			int32* Loadout = nullptr;
			int32 Respawns = MissionElem->RespawnCount();

            PlayerCharacter* LaunchPlayer = PlayerCharacter::GetCurrentPlayer();
            const bool PlayerCarrierStart = MissionElem->GetPlayerIndex() > 0 && Carrier &&
                (!LaunchPlayer || !LaunchPlayer->FlyingStart());
            // The generated .def's alert:true is authoritative, even when
            // the user's flying-start preference is enabled.
            const bool WantsDeckStart = MissionElem->IsAlert() || PlayerCarrierStart;
            const bool bRequiredPlayerDeckStart =
                MissionElem->GetPlayerIndex() > 0 && WantsDeckStart;
            if (MissionElem->GetPlayerIndex() > 0)
                UE_LOG(LogTemp, Verbose, TEXT("[CarrierLaunch] PlayerFlight='%hs' Squadron='%hs' Carrier='%hs' FlyingStart=%d DeckStart=%d Hangar=%d Decks=%d"),
                    MissionElem->GetName().data(), MissionElem->GetSquadron().data(), Carrier ? Carrier->GetName() : "MISSING",
                    LaunchPlayer ? LaunchPlayer->FlyingStart() : 0, WantsDeckStart ? 1 : 0,
                    HangarPtr ? 1 : 0, Carrier ? Carrier->NumFlightDecks() : 0);
            int32 PreparedCount = 0;
            if (HangarPtr && Element && MissionElem->Count() > 0 && WantsDeckStart) {
                // A flight may occupy multiple launch decks. The Orion has two
                // two-ship launch decks, so a four-ship package must be split.
                TArray<FlightDeck*> AssignedDecks;
                int32 FreeDeckSlots = 0;
                ShipDesign* ShipDesignPtr =
                    ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

                if (ShipDesignPtr && Carrier) {
                    for (int32 DeckIndex = 0; DeckIndex < Carrier->NumFlightDecks(); ++DeckIndex) {
                        FlightDeck* Candidate = Carrier->GetFlightDeck(DeckIndex);
                        if (!Candidate || !Candidate->IsLaunchDeck()) continue;
                        const int32 Available = Candidate->SpaceLeft(ShipDesignPtr->type);
                        const int32 Queued = HangarPtr->PreflightQueue(Candidate);
                        UE_LOG(LogTemp, Verbose,
                            TEXT("[CarrierLaunch][DECK_CHECK] Flight='%hs' Deck='%hs' Available=%d Queue=%d Type=0x%08X"),
                            MissionElem->GetName().data(), Candidate->GetName(), Available, Queued,
                            static_cast<uint32>(ShipDesignPtr->type));
                        // Pre-existing preflight assignments may consume deck capacity
                        // asynchronously. Do not claim those spots twice.
                        const int32 Reservable = FMath::Max(0, Available - Queued);
                        FreeDeckSlots += Reservable;
                        for (int32 Slot = 0; Slot < Reservable; ++Slot)
                            AssignedDecks.Add(Candidate);
                    }
                }

                FlightDeck* Deck = AssignedDecks.IsEmpty() ? nullptr : AssignedDecks[0];
                // Reserve before mutation: a shortage must not duplicate a partly prepared group.
                TArray<FIntPoint> LaunchInventory;HangarPtr->RefreshCampaignFleet();
                if (ShipDesignPtr) {
                    for (int Sq=0; Sq<HangarPtr->NumSquadrons(); ++Sq) {
                        if (SquadronIndex>=0 && Sq!=SquadronIndex) continue;
                        if (HangarPtr->SquadronDesign(Sq)!=ShipDesignPtr) continue;
                        for (int Slot=0; Slot<HangarPtr->SquadronSize(Sq); ++Slot)
                            if (HangarPtr->GetState(HangarPtr->GetSlot(Sq, Slot))==Hangar::STORAGE)
                            {
                                auto* Story=Campaign::GetCampaign();auto* Unit=MissionElem->GetCombatUnit();
                                if(Story && Story->OwnsMission(mission) && Unit)
                                {const FGuid Id=FCampaignFleet::ResolveSlot(*Story,Unit,Slot);if(!Id.IsValid() || FindShipByHullId(Id))continue;}
                                LaunchInventory.Add(FIntPoint(Sq, Slot));
                            }
                    }
                }
                UE_LOG(LogTemp, Verbose, TEXT("[CarrierLaunch] Flight='%hs' Deck='%hs' Inventory=%d Required=%d"),
                    MissionElem->GetName().data(), Deck ? Deck->GetName() : "MISSING",
                    LaunchInventory.Num(), MissionElem->Count());
                UE_LOG(LogTemp, Verbose,
                    TEXT("[CarrierLaunch] Flight='%hs' Carrier='%hs' Squadron='%hs' MatchedSq=%d FreeDeckSlots=%d ShipDesign=%p"),
                    MissionElem->GetName().data(), Carrier ? Carrier->GetName() : "MISSING",
                    MissionElem->GetSquadron().data(), SquadronIndex, FreeDeckSlots, ShipDesignPtr);
                if (AssignedDecks.Num() >= MissionElem->Count() &&
                    LaunchInventory.Num() >= MissionElem->Count()) {
                    bAlertPrep=true;

					if (MissionElem->GetLoadouts().size()) {
						MissionLoad* MissionLoadPtr = MissionElem->GetLoadouts().at(0);

						if (MissionLoadPtr) {
							if (MissionLoadPtr->GetName().length()) {
								ShipDesign* LocalShipDesignPtr =
									ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

								if (LocalShipDesignPtr) {
									ListIter<ShipLoad> ShipLoadIter = LocalShipDesignPtr->loadouts;

									while (++ShipLoadIter) {
										ShipLoad* ShipLoadPtr = ShipLoadIter.value();

										if (ShipLoadPtr &&
											!_stricmp(ShipLoadPtr->GetName(), MissionLoadPtr->GetName())) {
											Loadout = ShipLoadPtr->GetLoad();
											break;
										}
									}
								}
							}
							else {
								Loadout = MissionLoadPtr->GetStations();
							}
						}
					}

					Element->SetLoadout(Loadout);

					const int32 PlayerSlot = MissionElem->GetPlayerIndex() > 0
						? MissionElem->GetPlayerIndex() - 1 : INDEX_NONE;
					TArray<int32> LaunchOrder;
                    const bool bTrainingLeaderFirst = PlayerSlot == 1 && IsLeaderFirstTraining(mission);
					if (!bTrainingLeaderFirst && PlayerSlot >= 0 && PlayerSlot < MissionElem->Count())
						LaunchOrder.Add(PlayerSlot);
					for (int32 i = 0; i < MissionElem->Count(); i++)
						if (bTrainingLeaderFirst || i != PlayerSlot)
							LaunchOrder.Add(i);

                    for (int32 Order = 0; Order < LaunchOrder.Num(); Order++) {
						const int32 i = LaunchOrder[Order];
						int32 SquadronLocal = -1;
						int32 SlotLocal = -1;

						ShipDesign* LegacyDesign =
							ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

						if (LegacyDesign) {
                            SquadronLocal=LaunchInventory[i].X;
                            SlotLocal=LaunchInventory[i].Y;
                            FlightDeck* AssignedDeck = AssignedDecks[Order];
                            // pkg=false sets alert_hold=true. Otherwise
                            // Hangar::ExecFrame automatically launches READY aircraft,
                            // bypassing the player LAUNCH button.
                            const bool bPlayerFlightHold = PlayerSlot >= 0 && bRequiredPlayerDeckStart;
                            const bool bPrepareRequested = HangarPtr->GotoAlert(
                                SquadronLocal, SlotLocal, AssignedDeck, Element, Loadout,
                                !bPlayerFlightHold, true);

                            const HangarSlot* HangarSlotPtr =
                                HangarPtr->GetSlot(SquadronLocal, SlotLocal);
                            Ship* AlertShip = HangarPtr->GetShip(HangarSlotPtr);
                            const bool bActuallyReady = bPrepareRequested && AlertShip &&
                                HangarPtr->GetState(HangarSlotPtr) == Hangar::ALERT &&
                                HangarPtr->GetFlightDeck(HangarSlotPtr) == AssignedDeck;
                            if (!bActuallyReady) {
                                bAlertPrep = false;
                                UE_LOG(LogTemp, Error,
                                    TEXT("[CarrierLaunch][PREP_FAILED] Flight='%hs' Squad=%d Slot=%d Deck='%hs' Requested=%d Ship=%p State=%d"),
                                    MissionElem->GetName().data(), SquadronLocal, SlotLocal,
                                    AssignedDeck->GetName(), bPrepareRequested ? 1 : 0, AlertShip,
                                    HangarPtr->GetState(HangarSlotPtr));
                                continue;
                            }
                            ++PreparedCount;
                            // The player requests clearance using the legacy LAUNCH control.
                            // Keep the player and wingmen at ALERT until the player
                            // presses LAUNCH; the player departs first.
                            if (i == PlayerSlot) {
                                if (bRequiredPlayerDeckStart)
                                {
                                    PendingLaunchPlayer = AlertShip;
                                }
                                UE_LOG(LogTemp, Display,
                                    TEXT("[CarrierLaunch][PLAYER_AWAIT_LAUNCH] Ship='%hs' Carrier='%hs' Deck='%hs' Slot=%d"),
                                    AlertShip->GetName(), Carrier->GetName(), AssignedDeck->GetName(),
                                    HangarPtr->GetFlightDeckSlot(HangarSlotPtr));
                            }
                            else if (PlayerSlot >= 0 && bRequiredPlayerDeckStart && !(bTrainingLeaderFirst && i == 0)) {
                                // Stage AI wingmen, but do not queue their deck timers.
                                // The first actual launch must be the player fighter.
                                DeferredPlayerWingmen.Add(AlertShip);
                                SetStagedWingmanVisualHidden(AlertShip, false);
                                UE_LOG(LogTemp, Display,
                                    TEXT("[CarrierLaunch][WINGMAN_HELD] Ship='%hs' PlayerFlight='%hs'"),
                                    AlertShip->GetName(), MissionElem->GetName().data());
                            }
                            else if (bTrainingLeaderFirst && i == 0 && bRequiredPlayerDeckStart &&
                                !IsNetworked() && Carrier->Design() && !_stricmp(Carrier->Design()->name, "Orion")) {
                                // Stage the instructor with the player flight. Launch authorization
                                // starts only when the player presses the Launch button.
                                SetStagedWingmanVisualHidden(AlertShip, false);
                            }
                            else if (!HangarPtr->Launch(SquadronLocal, SlotLocal)) {
                                UE_LOG(LogTemp, Warning,
                                    TEXT("[CarrierLaunch][QUEUE_PENDING] Ship='%hs' deck slot=%d; remains at ALERT"),
                                    AlertShip->GetName(), HangarPtr->GetFlightDeckSlot(HangarSlotPtr));
                            }

							if (AlertShip) {
								AlertShip->SetRespawnCount(Respawns);

								if (i == PlayerSlot) {
									if (AlertShip->GetRegion()) {
										AlertShip->GetRegion()->SetPlayerShip(AlertShip);
									}
									else {
										UE_LOG(LogTemp, Warning,
											TEXT("WARNING: alert ship '%s' region is null"),
											ANSI_TO_TCHAR(AlertShip->GetName()));
									}
								}
							}
						}
					}
				}
                    bAlertPrep = bAlertPrep && PreparedCount == MissionElem->Count();
			}

            if (WantsDeckStart) {
                UE_LOG(LogTemp, Verbose, TEXT("[CarrierLaunch] Group='%hs' Carrier='%hs' Prepared=%d Count=%d"),
                    MissionElem->GetName().data(), Carrier ? Carrier->GetName() : "MISSING",
                    bAlertPrep ? 1 : 0, MissionElem->Count());
            }
            // A generated mission with alert:true must not silently become a
            // flying start. This is a mission authoring/runtime data failure.
            // Do not spawn duplicate space ships if preparation partially succeeded.
            if (bRequiredPlayerDeckStart && !bAlertPrep) {
                UE_LOG(LogTemp, Error,
                    TEXT("[CarrierLaunch][START_BLOCKED] Player flight '%hs' requires a carrier deck. "
                         "Resolve carrier/squadron/legacy design/deck slots before spawning."),
                    MissionElem->GetName().data());
            }
            if (!bAlertPrep && !bRequiredPlayerDeckStart) {
				for (int32 i = 0; i < MissionElem->Count(); i++) {
					MissionShip* MissionShipPtr = nullptr;
					Text ShipName = MissionElem->GetShipName(i);
					Text RegistryNum = MissionElem->GetRegistry(i);
					Text RegionName = MissionElem->GetRegion();

					if (MissionElem->GetShips().size() > i) {
						MissionShipPtr = MissionElem->GetShips()[i];

						if (MissionShipPtr) {
							ShipName = MissionShipPtr->GetName();
							RegistryNum = MissionShipPtr->GetRegNum();
							RegionName = MissionShipPtr->GetRegion();
						}
					}

					// LEGACY: keep mission/map-authored spawn location raw here.
					// CreateShip is the correct place to perform map-to-sim conversion
					// if your port requires it.
					FVector SpawnLocation = MissionElem->GetLocation();

					if (MissionShipPtr && fabs(MissionShipPtr->GetLocation().X) < 1e9) {
						SpawnLocation = MissionShipPtr->GetLocation();
					}
					else if (i) {
						FVector Offset = FVector(
							FMath::FRandRange(-1.f, 1.f),
							FMath::FRandRange(-1.f, 1.f),
							0.f);

						Offset.Z = FMath::FRandRange(-1000.f, 1000.f);

						if (MissionElem->Count() < 5)
							Offset *= 0.3f;

						SpawnLocation += Offset;
					}

					ListIter<MissionLoad> LoadIter = MissionElem->GetLoadouts();

					while (++LoadIter) {
						if ((LoadIter->GetShip() == i) ||
							(LoadIter->GetShip() < 0 && Loadout == nullptr)) {
							if (LoadIter->GetName().length()) {
								ShipDesign* ShipDesignPtr =
									ResolveLegacyShipDesign(MissionElem->GetShipDesign(), MissionElem->GetPath());

								if (ShipDesignPtr) {
									ListIter<ShipLoad> ShipLoadIter = ShipDesignPtr->loadouts;

									while (++ShipLoadIter) {
										ShipLoad* ShipLoadPtr = ShipLoadIter.value();

										if (ShipLoadPtr &&
											!_stricmp(ShipLoadPtr->GetName(), LoadIter->GetName())) {
											Loadout = ShipLoadPtr->GetLoad();
											break;
										}
									}
								}
							}
							else {
								Loadout = LoadIter->GetStations();
							}
						}
					}

					Element->SetLoadout(Loadout);

					ShipDesign* LegacyDesign =
						ResolveLegacyShipDesign(
							MissionElem->GetShipDesign(),
							MissionElem->GetPath());

					if (!LegacyDesign) {
						UE_LOG(LogTemp, Error,
							TEXT("[Sim::CreateElements] Failed resolving legacy design Ship='%s'"),
							ANSI_TO_TCHAR(ShipName));

						continue;
					}

                    FGuid FleetHull;
                    auto* FleetCampaign=Campaign::GetCampaign();
                    auto* FleetUnit=MissionElem->GetCombatUnit();
                    const bool FleetBound=HasSimulationAuthority() && FleetCampaign && FleetCampaign->OwnsMission(mission) && FleetUnit && FleetUnit->GetShipClass()!=int32(CLASSIFICATION::MINE);
                    if(FleetBound)
                    {
                        FleetHull=FCampaignFleet::Resolve(*FleetCampaign,FleetUnit,i,false);
                        if(!FleetHull.IsValid())continue;
                        if(const auto* Saved=FleetCampaign->GetPersistentFleet().Hulls.Find(FleetHull);Saved && !FCampaignFleet::CanMove(*Saved))
                        {if(!Saved->Region.IsEmpty())RegionName=TCHAR_TO_UTF8(*Saved->Region);SpawnLocation=Saved->Position;}
                    }
					Ship* NewShip = CreateShip(
						ShipName,
						RegistryNum,
						LegacyDesign,
						RegionName,
						SpawnLocation,
						MissionElem->GetIFF(),
						MissionElem->GetCommandAI(),
						Loadout,FleetHull);

					if (NewShip) {
						const bool CanCarrySupplies = !LegacyDesign->CargoManifest.IsEmpty() ||
							FCStringAnsi::Stricmp(LegacyDesign->name, "Zodiac") == 0;
						const auto& Policy=Element->Doctrine;
                        if (!Policy.CargoItem.IsEmpty() && !mission->IsFreeFlight() && !FleetBound &&
                            MissionElem->GetPlayerIndex()!=i+1 && !IsNetworked())
                        {
                            // No synthesis of arbitrary items, new inventory IDs or campaign stock.
                            const auto* Option=LegacyDesign->CargoManifest.FindByPredicate([&](const FSSWCargoOption& Row)
                            {
                                return !Row.bPassengers && Row.Unit==TEXT("t") && Row.Item.Equals(Policy.CargoItem,ESearchCase::IgnoreCase);
                            });
                            if (Option && Policy.AllowsCargoAmount(Option->Minimum,Option->Maximum,LegacyDesign->CargoCapacity.Tonnes))
                            {
                                SSWFreightManifest::FLoad Cargo;
                                Cargo.Item=Option->Item;
                                Cargo.FinishedItem=Option->FinishedItem;
                                Cargo.Unit=Option->Unit;
                                Cargo.Quantity=Policy.CargoTonnes;
                                if (auto* Origin=NewShip->GetRegion()) Cargo.CaptureOrigin(*Origin,NewShip->GetLocation());
                                NewShip->SetSimulatedCargo(MoveTemp(Cargo));
                            }
                            else UE_LOG(LogTemp,Warning,TEXT("[Mission] Rejected cargo override for %hs"),NewShip->GetName());
                        }
                        else if (CanCarrySupplies && IsMilitaryCargoObjective(*mission, *MissionElem, ShipName))
							NewShip->AssignMilitaryCargo();

						double Heading = MissionElem->GetHeading();
						const Skin* SkinPtr = MissionElem->GetSkin();

						if (MissionShipPtr) {
							Heading = MissionShipPtr->GetHeading();

							if (MissionShipPtr->GetSkin())
								SkinPtr = MissionShipPtr->GetSkin();
						}

						NewShip->SetRogue(MissionElem->IsRogue());
						NewShip->SetInvulnerable(MissionElem->IsInvulnerable());
						NewShip->SetHeading(0, 0, Heading + PI);
						NewShip->SetRespawnCount(Respawns);
						NewShip->UseSkin(SkinPtr);

						const int32 SeedValue = 123456;
						FRandomStream RandomStream(SeedValue);

						// Legacy used RandomPoint() * 2 directly.
						// Do not convert this unless your respawn system expects map-authored space.
						NewShip->SetRespawnLoc(RandomStream.VRand() * 2.f);

						if (NewShip->IsStarship()) {
							NewShip->SetHelmHeading(Heading);
						}
						else if (NewShip->IsAirborne() && NewShip->GetAltitudeAGL() > 25) {
							// Legacy used ship->Heading() directly here.
							NewShip->SetVelocity(NewShip->GetHeading() * 250);
						}

						if (Element)
							Element->AddShip(NewShip);

						if (HangarPtr)
							HangarPtr->FindSlot(NewShip, SquadronIndex, SlotIndex, Hangar::ACTIVE);

						if (NewShip->GetRegion() && MissionElem->GetPlayerIndex() == i+1)
							NewShip->GetRegion()->SetPlayerShip(NewShip);

						if (NewShip->NumFlightDecks()) {
							for (int32 FlightDeckIndex = 0;
								FlightDeckIndex < NewShip->NumFlightDecks();
								FlightDeckIndex++) {
								FlightDeck* ShipDeck = NewShip->GetFlightDeck(FlightDeckIndex);

								if (ShipDeck)
									ShipDeck->Orient(NewShip);
							}
						}

						if (MissionShipPtr) {
							// Legacy saved mission velocity is map-authored and converted here.
							const auto& Velocity = MissionShipPtr->GetVelocity();
                            if (!Velocity.ContainsNaN() && Velocity.GetAbsMax()<1.e9)
                                NewShip->SetVelocity(OtherHand(Velocity));
                            if (MissionShipPtr->GetIntegrity()>=0)
                                NewShip->SetIntegrity((float)MissionShipPtr->GetIntegrity());
                            if (MissionShipPtr->GetRespawns()>=0)
                                NewShip->SetRespawnCount(MissionShipPtr->GetRespawns());

                            MissionShipPtr->ForEachStoreOverride(
                                [NewShip](int Index,int Amount)
                                {
                                    if (auto* Mount=NewShip->GetWeaponByIndex(Index))
                                        Mount->SetAmmo(Amount);
                                },
                                [NewShip](int Index,int Amount)
                                {
                                    if (Index<NewShip->GetReactors().size())
                                        if (auto* Reactor=NewShip->GetReactors()[Index])
                                            Reactor->SetCapacity(Amount);
                                });

                            if (MissionShipPtr->GetDecoys() > -10) {
								Weapon* DecoyWeapon = NewShip->GetDecoy();

								if (DecoyWeapon)
									DecoyWeapon->SetAmmo(MissionShipPtr->GetDecoys());
							}

							if (MissionShipPtr->GetProbes() > -10) {
								Weapon* ProbeWeapon = NewShip->GetProbeLauncher();

								if (ProbeWeapon)
									ProbeWeapon->SetAmmo(MissionShipPtr->GetProbes());
							}
						}

                        if(FleetBound)FCampaignFleet::Apply(*FleetCampaign,*NewShip);
                        if(NewShip->NumFlightDecks() && NewShip->IsGroundUnit() && HasSimulationAuthority() &&
                           FleetCampaign && FleetCampaign->OwnsMission(mission))
                            AirfieldOperations::Restore(FleetCampaign->GetPersistentFleet(),*NewShip);
                        if (Element->Doctrine.InitialEMCON>=1 && Element->Doctrine.InitialEMCON<=3)
                            NewShip->SetEMCON(Element->Doctrine.InitialEMCON);
						Shield* ShieldPtr = NewShip->GetShield();

						if (ShieldPtr)
							ShieldPtr->SetPowerLevel(50);

						if (NewShip->GetClassification() > CLASSIFICATION::FRIGATE) {
							ListIter<WeaponGroup> WeaponGroupIter = NewShip->GetWeapons();

							while (++WeaponGroupIter) {
								WeaponGroup* WeaponGroupPtr = WeaponGroupIter.value();

								if (!WeaponGroupPtr || !WeaponGroupPtr->GetDesign())
									continue;

								if (WeaponGroupPtr->GetDesign()->target_type & (int)CLASSIFICATION::DRONE) {
									WeaponGroupPtr->SetFiringOrders(WeaponsOrders::POINT_DEFENSE);
								}
								else {
									WeaponGroupPtr->SetFiringOrders(WeaponsOrders::MANUAL);
								}
							}
						}

						if (NewShip->GetClassification() > CLASSIFICATION::DRONE &&
							NewShip->GetClassification() < CLASSIFICATION::STATION) {
							ShipStats* Stats = ShipStats::Find(ShipName);

							if (Stats) {
								char DesignName[64];
								sprintf_s(
									DesignName,
									"%s %s",
									NewShip->Abbreviation(),
									NewShip->Design()->display_name);

								Stats->SetType(DesignName);
								Stats->SetShipClass((int)NewShip->GetClassification());
								Stats->SetRole(Mission::GetRoleName(MissionElem->MissionRole()));
								Stats->SetIFF(NewShip->GetIFF());
								Stats->SetRegion(MissionElem->GetRegion());
								Stats->SetCombatGroup(MissionElem->GetCombatGroup());
								Stats->SetCombatUnit(MissionElem->GetCombatUnit());
								Stats->SetPlayer(MissionElem->IsPlayer());
								Stats->SetElementIndex(NewShip->GetElementIndex());
							}
						}
					}
				}
			}
		}
	}
}

void
Sim::CopyEvents()
{
	events.destroy();

	if (mission) {
		ListIter<MissionEvent> iter = mission->GetEvents();
		while (++iter) {
			MissionEvent* orig = iter.value();
			MissionEvent* event = new MissionEvent(*orig);
			events.append(event);
		}
	}
}

// +--------------------------------------------------------------------+

const char*
Sim::FindAvailCallsign(int IFF)
{
	const char* call = "Unidentified";

	for (int i = 0; i < 32; i++) {
		call = Callsign::GetCallsign(IFF);

		if (!FindElement(call))
			break;
	}

	return call;
}

SimElement*
Sim::CreateElement(const char* callsign, int IFF, int type)
{
	SimElement* elem = new SimElement(callsign, IFF, type);
	elements.append(elem);
	return elem;
}

void
Sim::DestroyElement(SimElement* elem)
{
	if (elements.contains(elem))
		elements.remove(elem);

	delete elem;
}

SimElement*
Sim::FindElement(const char* name)
{
	ListIter<SimElement> iter = elements;

	while (++iter) {
		SimElement* elem = iter.value();
		Text     ename = elem->GetName();

		if (ename == name)
			return elem;
	}

	return 0;
}

// +--------------------------------------------------------------------+

int
Sim::GetAssignedElements(SimElement* elem, List<SimElement>& assigned)
{
	assigned.clear();

	if (elem) {
		for (int i = 0; i < elements.size(); i++) {
			SimElement* e = elements.at(i);
			if (!e->IsSquadron() && e->GetAssignment() == elem)
				assigned.append(e);
		}
	}

	return assigned.size();
}

// +--------------------------------------------------------------------+

Ship*
Sim::CreateShip(
	const char* name,
	const char* reg_num,
	ShipDesign* design,
	const char* rgn_name,
	const FVector& loc,
	int IFF,
	int cmd_ai,
	const int* loadout, FGuid PersistentHullId)
{
	if (!design)
	{
		UE_LOG(LogTemp, Warning,
			TEXT("[Sim::CreateShip] WARNING: CreateShip(%s): invalid design"),
			ANSI_TO_TCHAR(name));

		return nullptr;
	}

	SimRegion* rgn = FindRegion(rgn_name);

	if (!rgn)
	{
		return nullptr;
	}

    if(HasSimulationAuthority() && PersistentHullId.IsValid())if(auto* Story=Campaign::GetCampaign())
        if(const auto* Hull=Story->GetPersistentFleet().Hulls.Find(PersistentHullId);Hull && Hull->bDestroyed)return nullptr;
    FGuid HullId=PersistentHullId;
    FName Owner(*FString::Printf(TEXT("Faction/%d"),IFF));
    bool bPlayerCustody=false;
    if(auto* Runtime=GetSSWRuntimeSubsystem())if(auto* Instance=Runtime->GetGameInstance())
    {
        auto* State=Instance->GetSubsystem<ULocalGameStateSubsystem>();
        const auto* Players=Instance->GetSubsystem<UStarshatterPlayerSubsystem>();
        const auto* Flight=mission?mission->GetPlayer():nullptr;
        if(!HullId.IsValid() && Players && mission && (mission->IsFreeFlight() || FName(UTF8_TO_TCHAR(design->name))==FName(TEXT("Falcon"))) && Flight &&
            FCStringAnsi::Strcmp(Flight->GetShipName(0),name)==0)
        {
            const auto& Profile=Players->GetPlayerInfo();
            const auto* Owned=Profile.HangarShips.FindByPredicate([&](const auto& Row)
                {return Row.HullId==Profile.AssignedHangarHull && !Row.bLost && !Row.bSold && Row.Design==FName(UTF8_TO_TCHAR(design->name));});
            if(Owned){bPlayerCustody=true;HullId=Owned->HullId;Owner=FEconomyLedger::Pilot();if(Owned->RentalId.IsValid())if(const auto* Rental=Profile.ShipRentals.FindByPredicate([&](const auto& R){return R.Id==Owned->RentalId;}))Owner=Rental->Lessor;}
        }
        if(!HullId.IsValid() && State)HullId=State->ResolveHullIdentity(UTF8_TO_TCHAR(name),FName(UTF8_TO_TCHAR(design->name)));
    }
    if(HullId.IsValid() && FindShipByHullId(HullId))
    {
        if(PersistentHullId.IsValid())return nullptr;
        HullId.Invalidate(); // Ambiguous legacy name; never duplicate a live VIN.
    }
    if(!HullId.IsValid())do{HullId=FHullRegistry::Allocate();}while(HullRegistry.Find(HullId));
    if(!HullRegistry.Register(HullId,FName(UTF8_TO_TCHAR(design->name)),UTF8_TO_TCHAR(name),Owner,IFF))return nullptr;
    if(bPlayerCustody)HullRegistry.Transfer(HullId,Owner,FEconomyLedger::Pilot(),FDateTime::UtcNow().ToUnixTimestamp(),TEXT("Restore saved hull custody"));
	Ship* ship = new Ship(
		name,
		reg_num,
		design,
		IFF,
		cmd_ai,
		loadout,true,HullId);

	// LEGACY:
	// CreateShip receives mission/map-authored location.
	// Convert once here when placing the live sim object.
	if (rgn && rgn->GetTerrain() && !rgn->GetTerrain()->HasHeightfield())
		rgn->GetTerrain()->BuildTerrain();
	ship->MoveTo(OtherHand(loc));

	if (rgn)
	{
		UE_LOG(LogTemp, Log,
			TEXT("[Sim::CreateShip] Inserting Ship(%s) into Region(%s) (%s)"),
			ANSI_TO_TCHAR(ship->GetName()),
			ANSI_TO_TCHAR(rgn->GetName()),
			ANSI_TO_TCHAR(FormatGameTime()));

		rgn->InsertObject(ship);

		if (ship->IsAirborne() && ship->GetAltitudeAGL() > 25)
		{
			// LEGACY:
			// Heading is already sim-space after SetHeading/MoveTo state.
			// Do not OtherHand() it here.
			ship->SetVelocity(ship->GetHeading() * 250);
		}

		//-------------------------------------------------------------
		// UE visual proxy only
		//-------------------------------------------------------------
		USSWRuntimeSubsystem* RuntimeSS = GetSSWRuntimeSubsystem();

		UE_LOG(LogTemp, Log,
			TEXT("[Sim::CreateShip] VISUAL CHECK Ship='%s' RuntimeSS=%p"),
			ANSI_TO_TCHAR(ship->GetName()),
			RuntimeSS);

		if (RuntimeSS && UFractalVerseSubsystem::ProcessRole()!=EFractalVerseRole::Server)
		{
			AShipActor* Visual = RuntimeSS->SpawnVisualForRuntimeShip(ship);

			UE_LOG(LogTemp, Warning,
				TEXT("[Sim::CreateShip] VISUAL RESULT Ship='%s' Visual=%p"),
				ANSI_TO_TCHAR(ship->GetName()),
				Visual);
		}
	}

	return ship;
}

Ship* Sim::FindShipByHullId(FGuid HullId)
{
    if(!HullId.IsValid())return nullptr;
    for(ListIter<SimRegion> Region=regions;++Region;)
        for(ListIter<Ship> Vessel=Region->GetShips();++Vessel;)
            if(Vessel->GetHullId()==HullId)return Vessel.value();
    return nullptr;
}

Ship*
Sim::FindShip(const char* name, const char* rgn_name)
{
	Ship* ship = 0;

	if (rgn_name) {
		SimRegion* rgn = FindRegion(rgn_name);
		if (rgn)
			ship = rgn->FindShip(name);
	}

	if (!ship) {
		ListIter<SimRegion> rgn = regions;
		while (++rgn && !ship)
			ship = rgn->FindShip(name);
	}

	return ship;
}

void
Sim::DestroyShip(Ship* ship)
{
	SimRegion* rgn = ship->GetRegion();
	if (rgn)
		rgn->DestroyShip(ship);
}

Ship*
Sim::FindShipByObjID(uint32 objid)
{
	Ship* ship = 0;

	ListIter<SimRegion> rgn = regions;
	while (++rgn && !ship)
		ship = rgn->FindShipByObjID(objid);

	return ship;
}

SimShot*
Sim::FindShotByObjID(uint32 objid)
{
	SimShot* shot = 0;

	ListIter<SimRegion> rgn = regions;
	while (++rgn && !shot)
		shot = rgn->FindShotByObjID(objid);

	return shot;
}

// +--------------------------------------------------------------------+

Orbital*
Sim::FindOrbitalBody(const char* name)
{
	Orbital* body = 0;

	if (mission) {
		ListIter<StarSystem> iter = mission->GetSystemList();
		while (++iter && !body) {
			StarSystem* sys = iter.value();
			body = sys->FindOrbital(name);
		}
	}

	return body;
}


// +--------------------------------------------------------------------+

SimShot*
Sim::CreateShot(const FVector& pos, const Camera& shot_cam, WeaponDesign* design, const Ship* ship, SimRegion* rgn)
{
    if (!design) return nullptr;
	SimShot* shot = 0;

	if (design->drone)
		shot = new Drone(pos, shot_cam, design, ship);
	else
		shot = new SimShot(pos, shot_cam, design, ship);

	if (rgn)
		rgn->InsertObject(shot);

	else if (active_region)
		active_region->InsertObject(shot);

	return shot;
}

// +--------------------------------------------------------------------+

Explosion*
Sim::CreateExplosion(const FVector& pos, const FVector& vel, EExplosionType type, float exp_scale, float part_scale, SimRegion* rgn, SimObject* source, SimSystem* sys)
{
	// don't bother creating explosions that can't be seen:
	if (!rgn || !active_region || rgn != active_region)
		return 0;

	Explosion* exp = new Explosion(type, pos, vel, exp_scale, part_scale, rgn, source);

	if (rgn)
		rgn->InsertObject(exp);

	else if (active_region)
		active_region->InsertObject(exp);

	exp->QueuePresentationEvent();
	return exp;
}

// +--------------------------------------------------------------------+

Debris*
Sim::CreateDebris(const FVector& pos, const FVector& vel, SimModel* model, double mass, SimRegion* rgn)
{
	Debris* debris = new Debris(model, pos, vel, mass);

	if (rgn)
		rgn->InsertObject(debris);

	else if (active_region)
		active_region->InsertObject(debris);

	return debris;
}

// +--------------------------------------------------------------------+

Asteroid*
Sim::CreateAsteroid(const FVector& pos, int t, double mass, SimRegion* rgn)
{
    TOptional<ESSWAsteroidType> DominantType;
    if (const auto* Env = UStarshatterEnvironmentSubsystem::Get(); Env && rgn && rgn->GetSystem())
    {
        const auto* System = Env->FindGalaxyByName(UTF8_TO_TCHAR(rgn->GetSystem()->GetName()));
        FString Profile = System ? System->AsteroidType : FString();
        if (const auto* Region = Env->FindRegionByName(UTF8_TO_TCHAR(rgn->GetName())); Region && !Region->AsteroidType.IsEmpty())
            Profile = Region->AsteroidType;
        const int64 Value = StaticEnum<ESSWAsteroidType>()->GetValueByNameString(Profile);
        if (Value != INDEX_NONE) DominantType = static_cast<ESSWAsteroidType>(Value);
    }
    Asteroid* asteroid = new Asteroid(t, pos, mass, DominantType);

	if (rgn)
		rgn->InsertObject(asteroid);

	else if (active_region)
		active_region->InsertObject(asteroid);

	return asteroid;
}

// +--------------------------------------------------------------------+

void
Sim::CreateSplashDamage(Ship* ship)
{
	if (ship && ship->GetRegion() && ship->Design()->splash_radius > 1) {
		SimSplash* splash = new
			SimSplash(ship->GetRegion(),
				OtherHand(ship->GetLocation()),
				ship->Design()->integrity / 4,
				ship->Design()->splash_radius);

		splash->owner_name = ship->GetName();
        splash->SourceId=ship->GetIdentity();
		splashlist.append(splash);
	}
}

// +--------------------------------------------------------------------+

void
Sim::CreateSplashDamage(SimShot* shot)
{
	if (shot && shot->GetRegion() && !shot->GetDesign()->IsMiningLaser()) {
		double damage = shot->Damage();
		if (damage < shot->GetDesign()->damage)
			damage = shot->GetDesign()->damage;

		SimSplash* splash = new
			SimSplash(shot->GetRegion(),
				OtherHand(shot->GetLocation()),
				damage,
				shot->GetDesign()->lethal_radius);

		if (shot->Owner())
			splash->owner_name = shot->Owner()->GetName();

		splash->missile = shot->IsMissile();
        splash->SourceId=shot->Owner()?shot->Owner()->GetIdentity():0;
        splash->ProjectileId=shot->GetIdentity();

		splashlist.append(splash);
		CreateExplosion(OtherHand(shot->GetLocation()), FVector::ZeroVector, EExplosionType::SHOT_BLAST, 20.0f, 1.0f, shot->GetRegion());
	}
}

// +--------------------------------------------------------------------+

void
Sim::ShowGrid(int show)
{
	PlayerCharacter* player = PlayerCharacter::GetCurrentPlayer();

	if (player && player->GridMode() == 0) {
		show = 0;
		grid_shown = false;
	}

	ListIter<SimRegion> rgn = regions;
	while (++rgn) {
		rgn->ShowGrid(show);
	}

	grid_shown = show ? true : false;
}

bool
Sim::GridShown() const
{
	return grid_shown;
}

// +--------------------------------------------------------------------+

List<StarSystem>&
Sim::GetSystemList()
{
	if (mission)
		return mission->GetSystemList();

	static List<StarSystem> dummy_system_list;
	return dummy_system_list;
}

// +--------------------------------------------------------------------+

void
Sim::NextView()
{
	if (active_region)
		active_region->NextView();
}

Ship*
Sim::GetPlayerShip()
{
	if (active_region)
		return active_region->GetPlayerShip();

	Starshatter* stars = Starshatter::GetInstance();
	if (stars && stars->InCutscene()) {
		Ship* player = 0;

		ListIter<SimRegion> rgn = regions;
		while (++rgn && !player) {
			player = rgn->GetPlayerShip();
		}

		return player;
	}

	return 0;
}

SimElement*
Sim::GetPlayerElement()
{
	SimElement* elem = 0;

	for (int i = 0; i < elements.size(); i++) {
		SimElement* e = elements[i];

		if (e->GetPlayer() > 0)
			elem = e;
	}

	return elem;
}

bool
Sim::IsSelected(Ship* s)
{
	if (active_region)
		return active_region->IsSelected(s);

	return false;
}

ListIter<Ship>
Sim::GetSelection()
{
	if (active_region)
		return active_region->GetSelection();

	static List<Ship> empty;
	return empty;
}

void
Sim::ClearSelection()
{
	if (active_region)
		active_region->ClearSelection();
}

void
Sim::AddSelection(Ship* s)
{
	if (active_region)
		active_region->AddSelection(s);
}

void
Sim::SetSelection(Ship* newsel)
{
	if (active_region)
		active_region->SetSelection(newsel);
}

// +--------------------------------------------------------------------+

void
Sim::SetTestMode(bool t)
{
	test_mode = t;
	Ship* pship = GetPlayerShip();

	if (pship)
		pship->SetControls(IsTestMode() ? nullptr : ctrl);
}

// +--------------------------------------------------------------------+

SimRegion*
Sim::FindRegion(const char* name)
{
	ListIter<SimRegion> rgn = regions;
	while (++rgn)
		if (rgn->name == name)
			return rgn.value();

	return 0;
}

SimRegion* Sim::FindRegion(const FString& Name)
{
	return FindRegion(TCHAR_TO_ANSI(*Name));
}

SimRegion*
Sim::FindRegion(OrbitalRegion* orgn)
{
	ListIter<SimRegion> rgn = regions;
	while (++rgn)
		if (rgn->orbital_region == orgn)
			return rgn.value();

	return 0;
}

// +--------------------------------------------------------------------+

SimRegion*
Sim::FindNearestSpaceRegion(SimObject* object)
{
	return FindNearestRegion(object, REAL_SPACE);
}

SimRegion*
Sim::FindNearestTerrainRegion(SimObject* object)
{
	return FindNearestRegion(object, AIR_SPACE);
}

SimRegion*
Sim::FindNearestRegion(SimObject* object, int type)
{
	if (!object) return 0;

	SimRegion* result = 0;
	double      distance = 1.0e40;
	FVector     objloc = OtherHand(object->GetLocation());

	if (object->GetRegion())
		objloc += OtherHand(object->GetRegion()->GetLocation());

	ListIter<SimRegion> rgn = regions;
	while (++rgn) {
		if (rgn->GetType() == type) {
			OrbitalRegion* orgn = rgn->GetOrbitalRegion();
			if (orgn) {
				const double test = FMath::Abs(VecLen(OtherHand(orgn->Location()) - objloc));
				if (test < distance) {
					result = rgn.value();
					distance = test;
				}
			}
		}
	}

	return result;
}

SimRegion* Sim::FindNearestSpaceRegion(const Orbital* orb)
{
	if (!orb)
		return nullptr;

	return FindNearestSpaceRegionAt(orb->Location());
}

SimRegion* Sim::FindNearestSpaceRegionAt(const FVector& loc)
{
	SimRegion* result = nullptr;
	double     distance = 1.0e40;

	const FVector objloc = OtherHand(loc);

	ListIter<SimRegion> rgn = regions;
	while (++rgn) {
		OrbitalRegion* orgn = rgn->GetOrbitalRegion();
		if (!orgn)
			continue;

		const double test = FMath::Abs(VecLen(OtherHand(orgn->Location()) - objloc));
		if (test < distance) {
			result = rgn.value();
			distance = test;
		}
	}

	return result;
}

// +--------------------------------------------------------------------+

bool
Sim::ActivateRegion(SimRegion* rgn)
{
	if (rgn && active_region != rgn && regions.contains(rgn)) {
		if (active_region)
			active_region->Deactivate();

		if (!active_region || active_region->GetSystem() != rgn->GetSystem()) {
			if (active_region)
				active_region->GetSystem()->Deactivate();
			rgn->GetSystem()->Activate(*scene);
		}

		active_region = rgn;
		star_system = active_region->GetSystem();

		if (star_system) {
			star_system->SetActiveRegion(active_region->orbital_region);
		}
		else {
			UE_LOG(LogTemp, Warning,
				TEXT("[Sim::ActivateRegion] No star system found for rgn '%s'"),
				ANSI_TO_TCHAR(rgn->GetName()));
		}

		active_region->Activate();
        const auto* Orbital = active_region->GetOrbitalRegion();
        if (Orbital && !Orbital->MiningInstallationDesign().IsEmpty() && HasSimulationAuthority() &&
            !FindShip(active_region->GetName(), active_region->GetName()))
        {
            if (auto* Design = ShipDesignRegistry::FindLegacy(Orbital->MiningInstallationDesign()))
            {
                FVector Position = FVector::ZeroVector;
                if (auto* Ground = active_region->GetTerrain())
                    Position.Y = Ground->Height(0, 0);
                CreateShip(active_region->GetName(), "", Design, active_region->GetName(),
                    Position, star_system->GetAffiliation(), 0);
            }
        }
		return true;
	}

	return false;
}

// +--------------------------------------------------------------------+

void
Sim::RequestHyperJump(Ship* obj, SimRegion* rgn, const FVector& loc,
	int type, Ship* fc1, Ship* fc2, bool bStopOnArrival)
{
    if (!obj || loc.ContainsNaN() || !QuantumTravel::CanTransfer(obj->GetRegion(), rgn, fc1, fc2)) return;
	bool hyperdrive = false;

	if (obj->GetQuantumDrive() && obj->GetQuantumDrive()->GetSubtype() == QuantumDrive::HYPER)
		hyperdrive = true;

	jumplist.append(new SimHyper(obj, rgn, loc, type, hyperdrive, fc1, fc2,bStopOnArrival));
}

// +--------------------------------------------------------------------+

bool Sim::IsTrainingLaunchLeaderPending()
{
    const Ship* Player = GetPlayerShip();
    if (!IsLeaderFirstTraining(mission) || !Player || !Player->GetElement())
        return false;

    const Ship* Leader = Player->GetElement()->GetShip(1);
    return Leader && Leader != Player && !Leader->IsDead() && !Leader->IsDying() &&
        Leader->GetFlightPhase() < EOPSMode::LAUNCH;
}

bool Sim::FindReadyPlayerLaunchSlot(Ship* Player, Hangar*& CarrierHangar, int& Squadron, int& Slot)
{
    if (NeedsTrainingLaunchClearance()) return false;
    if(auto* World=NetworkWorld.Get())if(auto* Instance=World->GetGameInstance())if(const auto* Domain=Instance->GetSubsystem<UGalaxyTrafficSubsystem>();Domain && Domain->IsTransactionPending())return false;

    if (!Player || Player->IsDead() || bPlayerLaunchRequested || OrionTrainingLeaderHoldSeconds > 0.0 ||
        (PendingLaunchPlayer && PendingLaunchPlayer != Player))
        return false;

    Ship* Carrier = Player->GetCarrier();
    if (!Carrier && Player->GetElement())
        Carrier = Player->GetElement()->GetCarrier();
    const auto* Orion = Carrier ? Cast<AOrionShipActor>(Carrier->GetNativePresentation()) : nullptr;
    if ((Orion && Orion->HoldsBoardingLaunch(*Player)) || (!Orion && IsTrainingLaunchLeaderPending()))
        return false;
    CarrierHangar = Carrier ? Carrier->GetHangar() : nullptr;
    if (!CarrierHangar || !CarrierHangar->FindSquadronAndSlot(Player, Squadron, Slot))
        return false;
    const HangarSlot* PlayerSlot = CarrierHangar->GetSlot(Squadron, Slot);
    if (!PlayerSlot || CarrierHangar->GetState(PlayerSlot) != Hangar::ALERT ||
        CarrierHangar->GetShip(PlayerSlot) != Player ||
        Player->GetFlightPhase() != EOPSMode::ALERT ||
        !CarrierHangar->GetFlightDeck(PlayerSlot) ||
        !CarrierHangar->GetFlightDeck(PlayerSlot)->IsLaunchDeck())
        return false;

    // Hangar ALERT describes inventory staging. Only the actual deck READY
    // state confirms that the fighter is spotted and may begin launch timing.
    FlightDeck* ReadyDeck = CarrierHangar->GetFlightDeck(PlayerSlot);
    const int ReadySlot = CarrierHangar->GetFlightDeckSlot(PlayerSlot);
    if (ReadySlot < 0 || ReadySlot >= ReadyDeck->NumSlots() ||
        ReadyDeck->GetShip(ReadySlot) != Player ||
        ReadyDeck->State(ReadySlot) != FlightDeck::READY)
        return false;

    return true;
}

bool Sim::CanRequestPlayerCarrierLaunch()
{
    Hangar* CarrierHangar = nullptr;
    int Squadron = -1, Slot = -1;
    return FindReadyPlayerLaunchSlot(GetPlayerShip(), CarrierHangar, Squadron, Slot);
}

bool Sim::RequestPlayerCarrierLaunch()
{
    if (NeedsTrainingLaunchClearance())
    {
        RadioView::Message("NO MISSION ASSIGNED. CLEARANCE DECLINED.",2);
        return false;
    }

    Ship* Player = GetPlayerShip();
    Hangar* CarrierHangar = nullptr;
    int Squadron = -1, Slot = -1;
    if (!FindReadyPlayerLaunchSlot(Player, CarrierHangar, Squadron, Slot))
        return false;

    Ship* Carrier = Player->GetCarrier();
    if (!Carrier && Player->GetElement()) Carrier = Player->GetElement()->GetCarrier();

    if (IsTrainingLaunchLeaderPending())
    {
        // The manually cleared training flight still follows the instructor.
        OrionTrainingLeaderHoldSeconds = 0.01;
        return true;
    }

    if (auto* Site=Carrier ? Cast<AJanekStationShipActor>(Carrier->GetNativePresentation()) : nullptr)
        if (Site->HandleLaunchButton(*Player)) return true;

    // Only this command starts the player's launch/deck timer.
    if (!CarrierHangar->Launch(Squadron, Slot))
        return false;

    if (mission && mission->IsFreeFlight())
        if(auto* Runtime=GetSSWRuntimeSubsystem())
            if(auto* Game=Cast<USSWGameInstance>(Runtime->GetGameInstance()))
                if(const auto* Character=PlayerCharacter::GetCurrentPlayer(); Character && FreeFlightAssignment::IsStarted(Game->GetTrainingAgent(),AgentAI::PilotKey(*Character)))
                    Game->GetTrainingAgent().Resolve(AgentAI::PilotKey(*Character),FreeFlightAssignment::Id,true);
    DeferredLaunchPlayer = Player;
    if (PendingLaunchPlayer)
        start_time = Game::GetGameTime();
    PendingLaunchPlayer = nullptr;
    bPlayerLaunchRequested = true;
    UE_LOG(LogTemp, Display,
        TEXT("[CarrierLaunch][PLAYER_BUTTON] Ship='%hs' Carrier='%hs' PendingWingmen=%d Queued=1"),
        Player->GetName(), Carrier->GetName(), DeferredPlayerWingmen.Num());
    return true;
}

void Sim::SetNetworkWorld(UWorld* World)
{
    NetworkWorld = World;
}

int32 Sim::CountPendingArenaRespawns(int32 Iff)
{
    UWorld* World = NetworkWorld.Get();
    const auto* Lobby = World ? World->GetAuthGameMode<ASSWSessionLobbyGameMode>() : nullptr;
    return Lobby ? Lobby->CountPendingArenaRespawns(*this, Iff) : 0;
}

bool Sim::HasSimulationAuthority() const
{
    if (UFractalVerseSubsystem::ProcessRole()==EFractalVerseRole::Client) return false;
    const UWorld* World = NetworkWorld.Get();
    return !World || World->GetNetMode() != NM_Client;
}

bool Sim::IsNetworked() const
{
    const UWorld* World = NetworkWorld.Get();
    return World && World->GetNetMode() != NM_Standalone;
}

void Sim::AssignNetworkObjectId(SimObject& Object)
{
    if (Object.GetObjID() == 0 && IsNetworked() && HasSimulationAuthority())
        Object.SetObjID(NextNetworkObjectId++);
}

void Sim::ResolveAgentAssignment(bool bSucceeded)
{
    if (!mission || AssignedAgentPilot.IsNone()) return;
    if (auto* Runtime = GetSSWRuntimeSubsystem())
        if (auto* Instance = Cast<USSWGameInstance>(Runtime->GetGameInstance()))
            if (Instance->GetTrainingAgent().Resolve(AssignedAgentPilot, AssignedAgentMissionId, bSucceeded))
                AssignedAgentPilot = NAME_None;
}

const FName Sim::TrainingContractPilot(TEXT("Pilot"));

FEconomyState& Sim::GetEconomy()
{
    // Dedicated/network matches own independent server state; offline careers save it with the pilot.
    if (!IsNetworked())
        if (auto* World = NetworkWorld.Get())
            if (auto* Instance = World->GetGameInstance())
                if (auto* Players = Instance->GetSubsystem<UStarshatterPlayerSubsystem>())
                    return Players->GetEconomy();
    return LocalEconomy;
}

const FEconomyState& Sim::ReadEconomy() const
{
    if (!IsNetworked())
        if (auto* World = NetworkWorld.Get())
            if (auto* Instance = World->GetGameInstance())
                if (const auto* Players = Instance->GetSubsystem<UStarshatterPlayerSubsystem>())
                    return Players->GetPlayerInfo().Economy;
    return LocalEconomy;
}

const TMap<FName,FContractTransaction>& Sim::GetTrainingContracts()
{
    if(!mission || mission->GetIdentity()!=101 || IsNetworked() || !HasSimulationAuthority())return TrainingContracts;
    const int64 Now=FDateTime::UtcNow().ToUnixTimestamp();
    if(bContractWorkerPending || (!bContractDirty && (NextContractMaintenanceUtc==0 || Now<NextContractMaintenanceUtc)))return TrainingContracts;
    FContractLedger::Restore(ReadEconomy(),TrainingContracts,TrainingContractAccounts);bContractDirty=false;NextContractMaintenanceUtc=0;
    FNativeLedgerCommand C;C.Action=ELedgerCommand::ContractMaintain;C.Receipt=FGuid::NewGuid();C.NowUtc=Now;C.bSeedTraining=TrainingContracts.IsEmpty();
    auto* Craft=GetPlayerShip();C.Hold=Craft?Craft->GetCargoInventoryKey():NAME_None;bool Due=C.bSeedTraining;
    for(const auto& Pair:TrainingContracts)
    {
        const auto& Contract=Pair.Value;
        const int64 Deadline=Contract.State==EContractState::Open?Contract.ExpiresAt.ToUnixTimestamp():Contract.State==EContractState::InProgress?Contract.DeliverBy.ToUnixTimestamp():0;
        if(Deadline>Now && (NextContractMaintenanceUtc==0 || Deadline<NextContractMaintenanceUtc))NextContractMaintenanceUtc=Deadline;
        if(Contract.State==EContractState::InProgress && Contract.Terms.Type==ESSWContractType::Courier && (!Craft || Craft->IsDead() || Craft->IsDying() || !Craft->HasCourierPackage(Pair.Key)))C.LostPackages.Add(Pair.Key);
        Due|=C.LostPackages.Contains(Pair.Key) || (Contract.State==EContractState::Open && Contract.ExpiresAt<=FDateTime::UtcNow()) ||
            (Contract.State==EContractState::InProgress && Contract.DeliverBy<=FDateTime::UtcNow()) ||
            (Contract.State==EContractState::AwaitingClaims && Contract.Issuer!=TrainingContractPilot && !Contract.bSellerClaimed);
    }
    if(!Due)return TrainingContracts;
    auto* World=NetworkWorld.Get();auto* Instance=World?World->GetGameInstance():nullptr;auto* Domain=Instance?Instance->GetSubsystem<UGalaxyTrafficSubsystem>():nullptr;
    auto* Players=Instance?Instance->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;if(!Domain || !Players || !Players->HasLoaded()){bContractDirty=true;return TrainingContracts;}
    const TWeakObjectPtr<UGameInstance> Weak(Instance);const uint64 Epoch=SimulationEpoch;Sim* const Owner=this;FText Why;bContractWorkerPending=true;
    const auto Project=[Owner,Epoch](){if(Sim::GetSim()==Owner && Owner->GetSimulationEpoch()==Epoch)if(auto* Player=Owner->GetPlayerShip())Player->ApplyCargoInventoryToManifest();};
    const bool Queued=Domain->QueueLedgerCommand(MoveTemp(C),INVTEXT("CONTRACT MAINTENANCE"),[Owner,Epoch](FText&)
        {return Sim::GetSim()==Owner && Owner->GetSimulationEpoch()==Epoch && Owner->GetMission() && Owner->GetMission()->GetIdentity()==101 && Owner->HasSimulationAuthority() && !Owner->IsNetworked();},
        [Weak,Project](){if(!Weak.IsValid())return false;auto* P=Weak->GetSubsystem<UStarshatterPlayerSubsystem>();if(!P)return false;Project();return P->SaveActivePlayerProgress();},
        [Owner,Epoch,Project](bool Saved,const FText&,FGuid)
        {
            if(Sim::GetSim()!=Owner || Owner->GetSimulationEpoch()!=Epoch)return;Owner->bContractWorkerPending=false;Owner->bContractDirty=false;Owner->NextContractMaintenanceUtc=FDateTime::UtcNow().ToUnixTimestamp()+(Saved?1:2);
            Project();FContractLedger::Restore(Owner->ReadEconomy(),Owner->TrainingContracts,Owner->TrainingContractAccounts);
        },Why);
    if(!Queued){bContractWorkerPending=false;NextContractMaintenanceUtc=Now+2;}return TrainingContracts;
}

int64 Sim::GetTrainingContractBalance() const
{
    return ReadEconomy().Wallets.FindRef(FEconomyLedger::Pilot());
}

FText Sim::ExecuteTrainingContract(FName Id,ETrainingContractAction Action,int64 Bid)
{
    FText Why;RequestTrainingContract(Id,Action,Bid,{},Why);return Why;
}
bool Sim::RequestTrainingContract(FName Id,ETrainingContractAction Action,int64 Bid,TFunction<void(bool,const FText&,FGuid)>&& Completed,FText& Reason)
{
    if(!mission || mission->GetIdentity()!=101 || IsNetworked() || !HasSimulationAuthority() || bContractWorkerPending)
    {Reason=INVTEXT("Contracts are unavailable or a previous action is processing.");return false;}
    GetTrainingContracts();if(bContractWorkerPending){Reason=INVTEXT("Updating contract offers. Please wait.");return false;}
    if(!TrainingContracts.Contains(Id)){Reason=INVTEXT("Contract unavailable.");return false;}
    FNativeLedgerCommand C;C.Receipt=FGuid::NewGuid();C.NowUtc=FDateTime::UtcNow().ToUnixTimestamp();C.Contract=Id;C.Credits=Bid;
    C.Action=Action==ETrainingContractAction::Accept?ELedgerCommand::ContractAccept:Action==ETrainingContractAction::Bid?ELedgerCommand::ContractBid:Action==ETrainingContractAction::Deliver?ELedgerCommand::ContractDeliver:Action==ETrainingContractAction::Abandon?ELedgerCommand::ContractAbandon:ELedgerCommand::ContractClaim;
    auto* Craft=GetPlayerShip();if(!Craft)return false;C.Hold=Craft->GetCargoInventoryKey();C.Destination=TrainingContracts.FindChecked(Id).Terms.DestinationStationId;
    auto* World=NetworkWorld.Get();auto* Instance=World?World->GetGameInstance():nullptr;const uint64 Epoch=SimulationEpoch;Sim* const Owner=this;bContractWorkerPending=true;
    const bool Queued=FStationServices::RequestLedgerAction(Instance,C,INVTEXT("CONTRACT ACTION"),[Owner,Epoch,Id,Action](FText& Why)
    {
        if(Sim::GetSim()!=Owner || Owner->GetSimulationEpoch()!=Epoch || !Owner->GetMission() || Owner->GetMission()->GetIdentity()!=101)return false;
        const auto* Contract=Owner->ReadEconomy().Contracts.Find(Id);auto* Player=Owner->GetPlayerShip();if(!Contract || !Player)return false;
        const auto Now=FDateTime::UtcNow();
        if((Action==ETrainingContractAction::Accept || Action==ETrainingContractAction::Bid) && Now>=Contract->ExpiresAt){Why=INVTEXT("This offer has expired.");return false;}
        if(Action==ETrainingContractAction::Deliver)
        {
            const auto* Station=Owner->FindShip(TCHAR_TO_UTF8(*Contract->Terms.DestinationStationId.ToString()));
            if(Now>=Contract->DeliverBy || !Player->HasCourierPackage(Id) || !Station || Station->IsDead() || Station->IsDying() || Player->GetRegion()!=Station->GetRegion() ||
                FVector::DistSquared(Player->GetLocation(),Station->GetLocation())>FMath::Square(TrainingDeliveryRange))
            {Why=INVTEXT("Bring the sealed package within 2 km of the destination before the deadline.");return false;}
        }
        return true;
    },[Owner,Epoch,Done=MoveTemp(Completed)](bool Saved,const FText& Why,FGuid Object)
    {if(Sim::GetSim()!=Owner || Owner->GetSimulationEpoch()!=Epoch)return;Owner->bContractWorkerPending=false;FContractLedger::Restore(Owner->ReadEconomy(),Owner->TrainingContracts,Owner->TrainingContractAccounts);if(Done)Done(Saved,Why,Object);},Reason,false);
    if(!Queued)bContractWorkerPending=false;return Queued;
}

TArray<Sim::FActiveHaul> Sim::GetActiveHauls()
{
    TArray<FActiveHaul> Hauls;
    const auto* Environment = UStarshatterEnvironmentSubsystem::Get();
    for (const int32 Index : {1, 2})
    {
        const FMiningRun* Run = JanekMiningRuns.Find(Index);
        if (!Run || Run->Contract.GetItem().IsEmpty())
            continue;

        const bool bFinishedGoods = Index == 2;
        Ship* Freighter = FindShip(bFinishedGoods ? "Janek Mining Freighter 2" : "Janek Mining Freighter 1");
        Ship* Pickup = FindShip(bFinishedGoods ? "Janek Orbital Materials Works" : "Janek Mining Station");
        Ship* Destination = FindShip(bFinishedGoods ? "Janus Transfer Station" : "Janek Orbital Materials Works");
        if (!Freighter || Freighter->IsDead() || Freighter->IsDying() || !Pickup || !Destination)
            continue;

        FActiveHaul& Haul = Hauls.AddDefaulted_GetRef();
        Haul.Id = Run->Contract.GetId();
        FSSWContractTerms& Terms = Haul.Terms;
        Terms.Type = ESSWContractType::Courier;
        Terms.bPrivate = true;
        Terms.AssignedToId = FName(UTF8_TO_TCHAR(Freighter->GetName()));
        Terms.PickupStationId = FName(UTF8_TO_TCHAR(Pickup->GetName()));
        Terms.DestinationStationId = FName(UTF8_TO_TCHAR(Destination->GetName()));
        Terms.PickupDivisionId = bFinishedGoods ? TEXT("Finished Goods Storage") : TEXT("Ore Storage");
        Terms.Title = bFinishedGoods ? TEXT("Concentrate delivery") : TEXT("Refinery ore delivery");
        Terms.Description = bFinishedGoods ? TEXT("Haul refinery output to the system transfer station.")
                                           : TEXT("Haul mined ore from the mining station to the refinery.");
        const double Tonnes = Run->bDelivering ? Run->LoadedTonnes :
            Freighter->GetMinedOreTonnes() + Run->Contract.GetReservedTonnes();
        FSSWContractItem& Cargo = Terms.OfferedItems.AddDefaulted_GetRef();
        Cargo.ItemId = FName(*Run->Contract.GetItem());
        Cargo.Quantity = Tonnes;
        Cargo.Unit = TEXT("t");
        Haul.bDelivering = Run->bDelivering;
        if (Environment && Pickup->GetRegion() && Destination->GetRegion())
        {
            Haul.Jumps = TransportAI::FindJumpRoute(Pickup->GetRegion()->GetSystem(),
                Destination->GetRegion()->GetSystem(), Environment->GetRuntimeStarSystems()).Num() - 1;
        }
    }
    return Hauls;
}

const FSSWProductionStock* Sim::GetProductionStock(const FSSWProductionFacility& Facility)
{
    const auto& Economy=ReadEconomy();
    const FName Input=FEconomyRuntime::Warehouse(Facility.System,Facility.Facility,TEXT("Input")),Output=FEconomyRuntime::Warehouse(Facility.System,Facility.Facility,TEXT("Output"));
    FName Identity(*Facility.Facility);
    if(Facility.bSurface)for(const auto& Row:SSWProductionCatalog::Facilities())if(Row.Value.System==Facility.System && Row.Value.Facility==Facility.Facility){Identity=Row.Key;break;}
    return &ProductionViews.Add(FEconomyRuntime::Warehouse(Facility.System,Facility.Facility,TEXT("View")),ManufacturingAI::Describe(Economy,Identity,Input,Output));
}

void Sim::TickIndustry(double Seconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(SSW_LegacyIndustry);
    TrafficAI::TickLegacyIndustry(*this,Seconds);
}

void Sim::TickLegacyJanusActors(double DeltaSeconds)
{
    if (mission && mission->GetIdentity() == 101 && active_region &&
        FCStringAnsi::Stricmp(mission->GetSystem(), "Janus") == 0)
    {
        Ship* Depot = FindShip("Janek Mining Station", "Janek");
        Ship* Refinery = FindShip("Janek Orbital Materials Works", "Janek");
        Ship* Transfer = FindShip("Janus Transfer Station");
        const FSSWProductionRecipe* Recipe = nullptr;
        double RefineryCapacity = 0;
        if (Refinery && Refinery->Design())
        {
            RefineryCapacity = Refinery->Design()->CargoCapacity.Tonnes;
            if(const auto* Facility=SSWProductionCatalog::Facilities().Find(TEXT("Janek_Orbital_Materials_Works"));Facility && Facility->CapacityTonnes>0)RefineryCapacity=Facility->CapacityTonnes;
            Recipe=SSWProductionCatalog::Recipes().Find(Refinery->Design()->ProductionRecipe);
        }
        auto& Economy = GetEconomy();
        const FName DepotInventory = FEconomyRuntime::Warehouse(TEXT("Janus"), TEXT("Janek Mining Station"), TEXT("Ore"));
        const FName InputInventory = FEconomyRuntime::Warehouse(TEXT("Janus"), TEXT("Janek Orbital Materials Works"), TEXT("Input"));
        const FName OutputInventory = FEconomyRuntime::Warehouse(TEXT("Janus"), TEXT("Janek Orbital Materials Works"), TEXT("Output"));
        const FName TransferInventory = FEconomyRuntime::Warehouse(TEXT("Janus"), TEXT("Janus Transfer Station"), TEXT("Stock"));
        if (Depot && Depot->Design()) FEconomyRuntime::EnsureWarehouse(Economy, DepotInventory, TEXT("Janus"), Depot->Design()->CargoCapacity.Tonnes);
        if (Transfer && Transfer->Design()) FEconomyRuntime::EnsureWarehouse(Economy, TransferInventory, TEXT("Janus"), Transfer->Design()->CargoCapacity.Tonnes, true);
        FEconomyRuntime::EnsureWarehouse(Economy, InputInventory, TEXT("Janus"), RefineryCapacity);
        FEconomyRuntime::EnsureWarehouse(Economy, OutputInventory, TEXT("Janus"), RefineryCapacity, true);
        const double Seconds = FMath::Max(0.0, static_cast<double>(DeltaSeconds));
        if (Recipe && Refinery)
        {
            JanekRefinery = ManufacturingAI::Describe(Economy, TEXT("Janek Orbital Materials Works"), InputInventory, OutputInventory);
        }
        auto* Laser = WeaponDesignRegistry::FindLegacy("Mining Laser");
        if (Recipe && Laser && Depot && Depot->Design() && !Depot->IsDead() && !Depot->IsDying())
        {
            const char* Names[] = {"Janek Ore Shuttle", "Janek Mining Freighter 1", "Janek Mining Freighter 2"};
            for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
            {
                Ship* ShipOnRoute = FindShip(Names[Index]);
                auto& Run = JanekMiningRuns.FindOrAdd(Index);
                const bool bProductRun = Index == 2;
                if (!ShipOnRoute || !ShipOnRoute->Design() || ShipOnRoute->IsDead() || ShipOnRoute->IsDying())
                {
                    Run.Contract.Release(Economy);
                    Run = {};
                    continue;
                }
                Ship& Hauler = *ShipOnRoute;
                SimRegion* HaulerRegion = Hauler.GetRegion();
                if (!HaulerRegion)
                {
                    Run.Contract.Release(Economy);
                    MiningAI::ReleaseClaims(Economy,Hauler.GetCargoInventoryKey());
                    Hauler.StopScriptedMotion();continue;
                }
                Hauler.StopScriptedMotion();
                const bool bShuttle = Index == 0;
                if (bShuttle && !Hauler.IsAirborne())
                {
                    if (Hauler.GetFlightPhase() != EOPSMode::ACTIVE)
                        Hauler.SetFlightPhase(EOPSMode::ACTIVE);
                    Hauler.RaiseGear();
                }
                const auto FaceHeading = [&Hauler, Seconds](const FVector& Heading)
                {
                    if (Heading.IsNearlyZero() || Seconds <= 0) return;
                    Camera Frame = Hauler.GetCam();
                    const FQuat Turn = FQuat::FindBetweenNormals(Frame.vpn().GetSafeNormal(), Heading);
                    const double Angle = Turn.GetAngle();
                    if (Angle < UE_KINDA_SMALL_NUMBER) return;
                    const double Fraction = FMath::Min(1.0, FMath::DegreesToRadians(35.0) * Seconds / Angle);
                    const FQuat StepTurn = FQuat::Slerp(FQuat::Identity, Turn, Fraction);
                    const FVector Position = Hauler.GetLocation();
                    Frame.LookAt(Position + StepTurn.RotateVector(Frame.vpn()), Position, StepTurn.RotateVector(Frame.vup()));
                    Hauler.CloneCam(Frame);
                };
                Run.Time += Seconds;
                const double CargoTonnes = Hauler.GetMinedOreTonnes();
                const auto* Cargo = Hauler.GetCargoManifest().GetPtrOrNull();
                Asteroid* Deposit = nullptr;
                if (bShuttle && !Run.bDelivering)
                {
                    const bool bFull = CargoTonnes >= Hauler.Design()->CargoCapacity.Tonnes - UE_SMALL_NUMBER;
                    if (!bFull)
                    {
                        constexpr double MiningScanRange = 25000.0;
                        if (Run.AsteroidScan.Region != HaulerRegion || Run.Time >= Run.NextScan)
                        {
                            Run.AsteroidScan = MiningAI::ScanAsteroids(*HaulerRegion, Hauler.GetLocation(),
                                MiningScanRange, MiningAI::ScanTier::Assay);
                            Run.NextScan = Run.Time + 1.0;
                        }
                        Deposit = MiningAI::SelectClaimedDeposit(Economy, Hauler.GetCargoInventoryKey(), *HaulerRegion, Hauler.GetLocation(), Run.AsteroidScan, Recipe->Minerals,
                            CargoTonnes > UE_SMALL_NUMBER && Cargo ? Cargo->Item : FString(), Run.DepositId);
                    }
                    if (!Deposit || !Run.DepositId || *Run.DepositId != Deposit->GetContactId())
                    {
                        Run.AsteroidDetour.Reset();
                        Run.MiningOffset.Reset();
                        Run.DepositId.Reset();
                        if (Deposit) Run.DepositId = Deposit->GetContactId();
                    }
                    if (CargoTonnes > UE_SMALL_NUMBER && (bFull || !Deposit))
                    {
                        MiningAI::ReleaseClaims(Economy, Hauler.GetCargoInventoryKey());
                    Run.bDelivering = true;
                        Run.LoadedTonnes = CargoTonnes;
                        UE_LOG(LogTemp, Display, TEXT("[Production] %hs mined %.2f t of %s with its mining laser; heading to %hs (%s)."),
                            Hauler.GetName(), CargoTonnes, *Cargo->Item, Depot->GetName(),
                            bFull ? TEXT("hold full") : TEXT("no matching deposits in scanner range"));
                    }
                }

                Ship* Pickup = bProductRun ? Refinery : Depot;
                Ship* Delivery = bProductRun ? Transfer : Refinery;
                if (!bShuttle && (!Delivery || !Delivery->Design() || Delivery->IsDead() || Delivery->IsDying()))
                {
                    Run.Contract.Release(Economy);
                    continue;
                }
                Ship* Station = bShuttle ? (Run.bDelivering ? Depot : nullptr)
                    : (Run.bDelivering ? Delivery : Pickup);
                FVector Destination;
                double StopDistance = 0;
                if (Station)
                {
                    if (!Station->GetRegion() || !TransportAI::FlyToRegion(Hauler, *Station->GetRegion(), Seconds)) continue;
                    if (!Station->GetTransferBerth(Index == 1 ? 1 : 0, Hauler.GetNavigationHullRadius(), Destination))
                        continue;
                }
                else
                {
                    if (!Deposit) continue;
                    Destination = Deposit->GetLocation();
                    if (Run.MiningOffset)
                        Destination += *Run.MiningOffset;
                    else
                        StopDistance = Deposit->GetRadius() + Hauler.GetNavigationHullRadius() + 600;
                }
                const FVector Position = Hauler.GetLocation();
                const FVector Offset = Destination - Position;
                const double Distance = Offset.Size();
                const double Remaining = FMath::Max(0.0, Distance - StopDistance);
                if (Remaining > 1)
                {
                    Run.TransferAt=0;
                    const FVector Direction = Offset.GetSafeNormal();
                    if (Run.AsteroidDetour && FVector::DistSquared(Position, *Run.AsteroidDetour) < FMath::Square(50.0))
                        Run.AsteroidDetour.Reset();

                    if (!Run.AsteroidDetour)
                    {
                        double Nearest = TNumericLimits<double>::Max();
                        for (ListIter<Asteroid> Rocks = HaulerRegion->GetRoids(); ++Rocks;)
                        {
                            const Asteroid* Rock = Rocks.value();
                            if (!Rock || Rock == Deposit) continue;
                            const FVector ToRock = Rock->GetLocation() - Position;
                            const double Along = FVector::DotProduct(ToRock, Direction);
                            const double Clearance = Rock->GetRadius() + Hauler.GetNavigationHullRadius() + 350;
                            if (Along <= 0 || Along >= Nearest || Along > Remaining + Clearance || Along > Clearance + 2500)
                                continue;
                            const FVector Side = ToRock - Direction * Along;
                            if (Side.SizeSquared() >= FMath::Square(Clearance)) continue;
                            FVector Away = -Side.GetSafeNormal();
                            if (Away.IsNearlyZero()) Away = FVector::CrossProduct(Direction, FVector::UpVector).GetSafeNormal();
                            if (Away.IsNearlyZero()) Away = FVector::RightVector;
                            // First clear the rock sideways. Keep that waypoint until reached.
                            Run.AsteroidDetour = Position + Away * (Clearance + 250);
                            Nearest = Along;
                        }
                    }

                    const FVector Travel = Run.AsteroidDetour ? *Run.AsteroidDetour - Position : Direction * Remaining;
                    const double TravelDistance = Travel.Size();
                    const FVector Heading = Travel.GetSafeNormal();
                    const double Step = FMath::Min(Seconds * FMath::Clamp(TravelDistance, 50.0, 750.0), TravelDistance);
                    const FVector Next = Position + Heading * Step;
                    bool bClear = true;
                    for (ListIter<Asteroid> Rocks = HaulerRegion->GetRoids(); ++Rocks;)
                    {
                        const Asteroid* Rock = Rocks.value();
                        if (!Rock) continue;
                        const double Radius = Rock->GetRadius() + Hauler.GetNavigationHullRadius();
                        const double OldRange = FVector::DistSquared(Position, Rock->GetLocation());
                        const FVector Closest = FMath::ClosestPointOnSegment(Rock->GetLocation(), Position, Next);
                        if (FVector::DistSquared(Closest, Rock->GetLocation()) < FMath::Square(Radius) &&
                            FVector::DistSquared(Next, Rock->GetLocation()) <= OldRange)
                        {
                            bClear = false;
                            break;
                        }
                    }
                    if (bClear && Step > 0)
                    {
                        Hauler.MoveTo(Next);
                        Hauler.SetScriptedContactSpeed(Step / Seconds);
                        FaceHeading(Run.MiningOffset && !Station
                            ? (Deposit->GetLocation() - Next).GetSafeNormal() : Heading);
                    }
                    if (!bClear) Run.AsteroidDetour.Reset();
                    Hauler.SetVelocity(FVector::ZeroVector);
                    continue;
                }
                Hauler.SetVelocity(FVector::ZeroVector);

                if (!Station)
                {
                    if (!Run.MiningOffset)
                    {
                        Run.MiningOffset = Position - Deposit->GetLocation();
                        Run.AsteroidDetour.Reset();
                    }
                    const FVector MiningHeading = (Deposit->GetLocation() - Position).GetSafeNormal();
                    FaceHeading(MiningHeading);
                    // Keep the laser idle until the shuttle is back on station and facing the rock.
                    if (FVector::DotProduct(Hauler.GetCam().vpn(), MiningHeading) < 0.999)
                        continue;
                    if (Run.Time < Run.NextPulse) continue;
                    Run.NextPulse = Run.Time + 1.5;
                    // The holding-position destination is not the laser target.
                    // After MiningOffset is captured it equals Position; aiming at
                    // it would collapse every subsequent mining pulse to zero length.
                    const FVector BeamEnd=MiningAI::BeamEndpoint(Position,Deposit->GetLocation(),Laser->max_range);
                    if (auto* Shot = CreateShot(Position, Hauler.GetCam(), Laser, &Hauler, HaulerRegion))
                        Shot->SetBeamPoints(Position, BeamEnd);
                    continue;
                }

                const auto TransferReady=[&](double Amount,double Rate)
                {
                    if(!FMath::IsFinite(Rate) || Rate<=0 || Amount<=0)return false;
                    if(Run.bWaitingForInventory && Run.InventoryRevision==EconomyRevision)return false;
                    Run.bWaitingForInventory=false;
                    if(Run.TransferAt<=0){Run.TransferAt=Run.Time+Amount/Rate;return false;}
                    if(Run.Time<Run.TransferAt)return false;
                    Run.TransferAt=0;return true;
                };
                const auto WaitForInventory=[&](){Run.bWaitingForInventory=true;Run.InventoryRevision=EconomyRevision;Run.TransferAt=0;};
                if (bShuttle)
                {
                    const double Rate = FMath::Min(Hauler.Design()->CargoCapacity.UnloadTonnesPerSecond,
                        Depot->Design()->CargoCapacity.LoadTonnesPerSecond);
                    if(CargoTonnes>0){if(!TransferReady(CargoTonnes,Rate))continue;TransportAI::Unload(Economy,Hauler,DepotInventory,CargoTonnes);}
                    if (Hauler.GetMinedOreTonnes() > UE_SMALL_NUMBER){WaitForInventory();continue;}
                    UE_LOG(LogTemp, Display, TEXT("[Production] %hs unloaded %.2f t at %hs."),
                        Hauler.GetName(), Run.LoadedTonnes, Depot->GetName());
                    Run = {};
                }
                else if (!Run.bDelivering)
                {
                    if (Run.Contract.GetItem().IsEmpty())
                    {
                        if(Run.bWaitingForInventory && Run.InventoryRevision==EconomyRevision)continue;
                        Run.bWaitingForInventory=false;
                        if (!Pickup->GetRegion() || !Delivery->GetRegion()) continue;
                        const auto* Environment = UStarshatterEnvironmentSubsystem::Get();
                        const auto Route = TransportAI::FindJumpRoute(Pickup->GetRegion()->GetSystem(),
                            Delivery->GetRegion()->GetSystem(),
                            Environment ? Environment->GetRuntimeStarSystems() : TArray<StarSystem*>{});
                        if (Route.IsEmpty()) continue;

                        const double Capacity = Hauler.Design()->CargoCapacity.Tonnes;
                        if (bProductRun)
                        {
                            TArray<FCommodityAmount> Products;Recipe->ResolveOutputs(Products);
                            for(const auto& Product:Products)if(Run.Contract.Reserve(Economy,OutputInventory,Product.Item.ToString(),Capacity))break;
                        }
                        else
                        {
                            if (const auto* Stock = Economy.Inventories.Find(DepotInventory))
                                for (const auto& Stack : Stock->Items)
                                    if (Run.Contract.Reserve(Economy, DepotInventory, Stack.Type.ToString(), FMath::Min(2.0, Capacity))) break;
                        }
                        if (Run.Contract.GetItem().IsEmpty()){WaitForInventory();continue;}
                    }
                    const double Rate = FMath::Min(Hauler.Design()->CargoCapacity.LoadTonnesPerSecond,
                        Pickup->Design()->CargoCapacity.UnloadTonnesPerSecond);
                    const double Reserved=Run.Contract.GetReservedTonnes();if(Reserved>0){if(!TransferReady(Reserved,Rate))continue;TransportAI::Load(Economy,Hauler,Run.Contract,Reserved);}
                    if (Run.Contract.GetReservedTonnes() > UE_SMALL_NUMBER){WaitForInventory();continue;}

                    Run.LoadedTonnes = Hauler.GetMinedOreTonnes();
                    if (Run.LoadedTonnes <= UE_SMALL_NUMBER) { Run = {}; continue; }
                    MiningAI::ReleaseClaims(Economy, Hauler.GetCargoInventoryKey());
                    Run.bDelivering = true;
                    UE_LOG(LogTemp, Display, TEXT("[Production] %hs picked up %.2f t of %s at %hs for %hs."),
                        Hauler.GetName(), Run.LoadedTonnes, *Run.Contract.GetItem(), Pickup->GetName(), Delivery->GetName());
                }
                else
                {
                    const double Rate = FMath::Min(Hauler.Design()->CargoCapacity.UnloadTonnesPerSecond,
                        Delivery->Design()->CargoCapacity.LoadTonnesPerSecond);
                    const FName DestinationInventory = bProductRun ? TransferInventory : InputInventory;
                    if(CargoTonnes>0){if(!TransferReady(CargoTonnes,Rate))continue;TransportAI::Unload(Economy,Hauler,DestinationInventory,CargoTonnes);}
                    if (Hauler.GetMinedOreTonnes() > UE_SMALL_NUMBER){WaitForInventory();continue;}
                    UE_LOG(LogTemp, Display, TEXT("[Production] %hs delivered %.2f t of %s to %hs."),
                        Hauler.GetName(), Run.LoadedTonnes, *Run.Contract.GetItem(), Delivery->GetName());
                    Run = {};
                }
            }
        }
    }
}

void Sim::TickIndustrialActors(double Seconds)
{
    if (!FMath::IsFinite(Seconds) || Seconds <= 0) return;
    const int64 MarketNow=FDateTime::UtcNow().ToUnixTimestamp();
    if(!bContractWorkerPending && !ReadEconomy().Contracts.IsEmpty() && (bContractDirty || (NextContractMaintenanceUtc>0 && MarketNow>=NextContractMaintenanceUtc)))GetTrainingContracts();
    if(!bMarketWorkerPending && (bMarketDirty || (NextMarketExpiryUtc>0 && MarketNow>=NextMarketExpiryUtc)))
    {
        bMarketDirty=false;NextMarketExpiryUtc=0;
        const auto& State=ReadEconomy();for(const auto& Pair:State.MarketOrders)if(Pair.Value.State==EMarketOrderState::Open && (NextMarketExpiryUtc<=0 || Pair.Value.ExpiresUtc<NextMarketExpiryUtc))NextMarketExpiryUtc=Pair.Value.ExpiresUtc;
        if(!State.MarketOrders.IsEmpty())
        {
            auto* World=NetworkWorld.Get();auto* Instance=World?World->GetGameInstance():nullptr;auto* Domain=Instance?Instance->GetSubsystem<UGalaxyTrafficSubsystem>():nullptr;
            auto* Players=Instance?Instance->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
            FNativeLedgerCommand C;C.Action=ELedgerCommand::MarketMaintain;C.NowUtc=MarketNow;C.Receipt=FGuid::NewGuid();
            if(Domain && Players && Players->HasLoaded() && &Players->GetEconomy()==&State && !IsNetworked())
            {
                const uint64 Epoch=SimulationEpoch;Sim* const Owner=this;const TWeakObjectPtr<UGameInstance> Weak(Instance);FText Why;bMarketWorkerPending=true;
                const auto Project=[Owner,Epoch](){if(Sim::GetSim()==Owner && Owner->GetSimulationEpoch()==Epoch)if(auto* P=Owner->GetPlayerShip())P->ApplyCargoInventoryToManifest();};
                if(!Domain->QueueLedgerCommand(MoveTemp(C),INVTEXT("MARKET ORDER MAINTENANCE"),[Owner,Epoch](FText&){return Sim::GetSim()==Owner && Owner->GetSimulationEpoch()==Epoch && Owner->HasSimulationAuthority() && !Owner->IsNetworked();},
                    [Weak,Project](){if(!Weak.IsValid())return false;auto* P=Weak->GetSubsystem<UStarshatterPlayerSubsystem>();if(!P)return false;Project();return P->SaveActivePlayerProgress();},
                    [Owner,Epoch,Project](bool Saved,const FText&,FGuid){if(Sim::GetSim()!=Owner || Owner->GetSimulationEpoch()!=Epoch)return;Owner->bMarketWorkerPending=false;Owner->bMarketDirty=!Saved;Project();},Why))
                {bMarketWorkerPending=false;bMarketDirty=true;}
            }
            else if(!Instance)
            {
                // Native test/headless fallback has no player adapters or UObject access.
                LedgerCommandAI::Execute(GetEconomy(),C);
            }
        }
    }
    // Production views are read on demand after native economy notifications.

}

void
Sim::ExecFrame(double DeltaSeconds)
{
    if (PreparedSceneGate.Blocks(mission)) return;
    if (!HasSimulationAuthority()) return;
    UE_LOG(LogTemp, VeryVerbose,
		TEXT("[Sim::ExecFrame] Seconds=%.4f GameTime=%u Regions=%d"),
		DeltaSeconds,
		Game::GetGameTime(),
		regions.size());

	if (first_frame) {
		first_frame = false;
	}

	if (regions.isEmpty()) {
		active_region = nullptr;
		rgn_queue.clear();
		jumplist.destroy();
		scene->Collect();
		return;
	}

    // Keep the staged fighter idle until the player selects Launch.
    if (PendingLaunchPlayer && !bPlayerLaunchRequested &&
        !PendingLaunchPlayer->IsDead() &&
        PendingLaunchPlayer->GetFlightPhase() == EOPSMode::ALERT)
    {
        PendingLaunchPlayer->SetThrottle(0);
    }

    if (OrionTrainingLeaderHoldSeconds > 0.0)
    {
        Ship* Pilot = GetPlayerShip();
        if (!Pilot || PendingLaunchPlayer != Pilot || Pilot->IsDead())
            OrionTrainingLeaderHoldSeconds = 0.0;
        else
        {
            OrionTrainingLeaderHoldSeconds = FMath::Max(0.0, OrionTrainingLeaderHoldSeconds - DeltaSeconds);
            if (OrionTrainingLeaderHoldSeconds == 0.0)
            {
                if (IsTrainingLaunchLeaderPending())
                {
                    Ship* Leader = Pilot->GetElement()->GetShip(1);
                    Ship* Carrier = Leader->GetCarrier();
                    Hangar* Inventory = Carrier ? Carrier->GetHangar() : nullptr;
                    int Squadron = -1, Slot = -1;
                    if (Inventory && Inventory->FindSquadronAndSlot(Leader, Squadron, Slot))
                        Inventory->Launch(Squadron, Slot);
                    OrionTrainingLeaderHoldSeconds = 0.25;
                }
                else if (!RequestPlayerCarrierLaunch())
                    OrionTrainingLeaderHoldSeconds = 0.25;
            }
        }
    }

    // Keep staged wingmen visible in their assigned slots while waiting.
    // Spawn/binding may complete later in this frame.
    for (Ship* Wingman : DeferredPlayerWingmen)
        SetStagedWingmanVisualHidden(Wingman, false);

	ListIter<SimElement> ElementIter = elements;
	while (++ElementIter)
		if (!ElementIter->IsSquadron())
			ElementIter->ExecFrame(DeltaSeconds);

    // Campaign companion. Keep progress on the flight objectives so debrief
    // reads the same evidence that controlled the repair and return.
    if (mission && mission->GetIdentity()==2206 && mission->GetBriefingCampaignId()==2 &&
        !mission->IsComplete() && DeltaSeconds>0.)
    {
        Ship* Pilot=GetPlayerShip();
        SimElement* Flight=Pilot ? Pilot->GetElement() : nullptr;
        SimElement* Node=FindElement("Meridian Link");
        Ship* Relay=Node ? Node->GetShip(1) : nullptr;
        if (Flight && Flight->NumObjectives()==3 && !Pilot->IsDead() && !Pilot->IsDying())
        {
            Instruction* Reset=Flight->GetObjective(0);
            Instruction* Verify=Flight->GetObjective(1);
            Instruction* Return=Flight->GetObjective(2);
            if (!Relay || Relay->IsDead() || Relay->IsDying() || !Relay->GetSensor() ||
                Relay->GetReactors().size()!=1 || Relay->GetComputers().size()!=1)
            {
                Return->SetStatus(INSTRUCTION_STATUS::FAILED);
                RadioView::Message("Meridian relay lost. Service aborted.");
                mission->SetComplete(true);
            }
            else if (Verify->GetStatus()==INSTRUCTION_STATUS::COMPLETE)
            {
                if (Pilot->GetRegion()==Relay->GetRegion() &&
                    FVector::DistSquared(Pilot->GetLocation(),OtherHand(Return->GetLocation()))<=1000000.)
                {
                    Return->SetStatus(INSTRUCTION_STATUS::COMPLETE);
                    mission->SetComplete(true);
                }
            }
            else
            {
                auto* Radio=Relay->GetComputers()[0];
                const bool Resetting=Reset->GetStatus()!=INSTRUCTION_STATUS::COMPLETE;
                if (Resetting) Radio->SetPowerOff();
                const double Gap=FVector::Distance(Pilot->GetLocation(),Relay->GetLocation())-
                    Pilot->GetRadius()-Relay->GetRadius();
                const bool Near=Pilot->GetRegion()==Relay->GetRegion() && Gap>=0. && Gap<=1000.;
                const bool Linked=Pilot->CanShareTracks() && (Resetting ||
                    (Relay->CanShareTracks() && Relay->GetReactors()[0]->IsPowerOn() &&
                     Relay->GetSensor()->IsPowerOn() && Relay->GetSensor()->GetOperatingAvailability()>0.));
                Instruction* Step=Resetting ? Reset : Verify;
                Step->SetHoldTime(Near && Linked ? Step->GetHoldTime()+DeltaSeconds : 0.);
                if (Step->GetHoldTime()>=(Resetting ? 5. : 3.))
                {
                    Step->SetStatus(INSTRUCTION_STATUS::COMPLETE);
                    if (Resetting)
                    {
                        Relay->SetEMCON(3);
                        Radio->SetPowerOn();
                        RadioView::Message("Relay reset. Hold for signal verification.");
                    }
                    else RadioView::Message("Meridian signal confirmed. Return to the departure fix.");
                }
            }
        }
    }

    // Keep pilot regions at the authoritative simulation rate without changing
    // the global scene, camera, star system or the first pilot's active region.
    const bool bSharedFlight = NetworkWorld.IsValid() &&
        UFractalVerseSubsystem::ProcessRole() == EFractalVerseRole::Server;
    TArray<SimRegion*, TInlineAllocator<8>> PilotRegions;
    ListIter<SimRegion> RegionIter = regions;
    while (++RegionIter)
    {
        SimRegion* Candidate = RegionIter.value();
        if (Candidate == active_region || !Candidate->GetNumShips()) continue;
        if (bSharedFlight)
        {
            bool bOccupied = false;
            for (ListIter<Ship> Craft = Candidate->GetShips(); ++Craft;)
                if (Craft->HasNetworkPilot() && !Craft->IsDead() && !Craft->IsDying())
                {
                    bOccupied = true;
                    break;
                }
            if (bOccupied)
            {
                PilotRegions.Add(Candidate);
                continue;
            }
        }
        // Finish a live seeker engagement at collision cadence after a gate transfer.
        // A spent projectile or abandoned lock does not keep the region awake.
        bool bEngaged=false;
        for (ListIter<SimShot> Shot=Candidate->GetShots(); ++Shot;)
            if (Shot.value() && SSWTrafficThreat::ActiveSeeker(*Shot.value(),Candidate))
            {
                bEngaged=true;
                break;
            }
        if (bEngaged) PilotRegions.Add(Candidate);
        else if (!rgn_queue.contains(Candidate)) rgn_queue.append(Candidate);
    }

	// Execute one current inactive region. Validate ownership before dereferencing
	// queued raw pointers; entries can become obsolete across mission teardown.
	while (rgn_queue.size())
	{
		SimRegion* ExecRegion = rgn_queue.removeIndex(0);
		if (!ExecRegion || !regions.contains(ExecRegion))
			continue;
		if (ExecRegion == active_region || PilotRegions.Contains(ExecRegion) || ExecRegion->GetNumShips() == 0)
			continue;
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_InactiveRegionSimulation);
		ExecRegion->ExecFrame(DeltaSeconds);
		break;
	}

	if (active_region)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_ActiveRegionSimulation);
		active_region->ExecFrame(DeltaSeconds);
    }

    for (SimRegion* Occupied : PilotRegions)
    {
        if (Occupied == active_region || !regions.contains(Occupied)) continue;
        TRACE_CPUPROFILER_EVENT_SCOPE(SSW_OccupiedRegionSimulation);
        // Enable region-local collision and fixed frame stepping for this pass only.
        TGuardValue<bool> LocalPhysics(Occupied->active, true);
        Occupied->ExecFrame(DeltaSeconds);
    }

    EnsureTrainingSurfaceBase();
    if(mission && mission->IsFreeFlight() && bPlayerDocked)
    {
        auto* Player=GetPlayerShip();auto* Base=Player?Player->GetCarrier():nullptr;
        if(Base && Base->GetHangar() && Base->GetHangar()->RestagePlayer(Player))
        {
            bPlayerDocked=false;bPlayerLaunchRequested=false;PendingLaunchPlayer=Player;
            DeferredLaunchPlayer=nullptr;
            HUDView::Message("DOCKED. Services available; select Launch when cleared.");
        }
    }
    TickIndustry(DeltaSeconds);


    // The wingmen must not begin a launch countdown until the player's
    // fighter has physically departed. QUEUED/LOCKED is not enough.
    if (bPlayerLaunchRequested && DeferredLaunchPlayer &&
        (DeferredLaunchPlayer->GetFlightPhase() == EOPSMode::LAUNCH ||
         DeferredLaunchPlayer->GetFlightPhase() == EOPSMode::TAKEOFF ||
         DeferredLaunchPlayer->GetFlightPhase() == EOPSMode::ACTIVE))
    {
        // A failed queue must remain deferred. Never expose an aircraft that
        // has not successfully entered its deck launch sequence.
        TArray<Ship*> StillDeferred;
        for (Ship* Wingman : DeferredPlayerWingmen)
        {
            if (!Wingman || Wingman->IsDead()) continue;
            Ship* HomeCarrier = Wingman->GetCarrier();
            if (!HomeCarrier && Wingman->GetElement())
                HomeCarrier = Wingman->GetElement()->GetCarrier();
            Hangar* HomeHangar = HomeCarrier ? HomeCarrier->GetHangar() : nullptr;
            int Squadron = -1, Slot = -1;
            if (!HomeHangar || !HomeHangar->FindSquadronAndSlot(Wingman, Squadron, Slot))
            {
                StillDeferred.Add(Wingman);
                continue;
            }
            const HangarSlot* HangarSlotPtr = HomeHangar->GetSlot(Squadron, Slot);
            if (!HangarSlotPtr || HomeHangar->GetState(HangarSlotPtr) != Hangar::ALERT)
            {
                StillDeferred.Add(Wingman);
                continue;
            }
            const bool Queued = HomeHangar->Launch(Squadron, Slot);
            UE_LOG(LogTemp, Display,
                TEXT("[CarrierLaunch][WINGMAN_RELEASED] Ship='%hs' Queued=%d"),
                Wingman->GetName(), Queued ? 1 : 0);
            if (Queued)
                SetStagedWingmanVisualHidden(Wingman, false);
            else
                StillDeferred.Add(Wingman);
        }
        DeferredPlayerWingmen = MoveTemp(StillDeferred);
        if (DeferredPlayerWingmen.IsEmpty())
        {
            DeferredLaunchPlayer = nullptr;
            bPlayerLaunchRequested = false;
        }
    }

	ExecEvents(DeltaSeconds);
	ResolveHyperList();
	ResolveSplashList();

	// GC all the dead objects:
	scene->Collect();

	if (!IsTestMode()) {
		ListIter<SimElement> FinishedIter = elements;
		while (++FinishedIter) {
			SimElement* Element = FinishedIter.value();
			if (!Element->IsSquadron() && Element->IsFinished()) {
				finished.append(FinishedIter.removeItem());
			}
		}
	}

	if (!MusicManager::IsNoMusic())
	{
		USSWRuntimeSubsystem* RuntimeSS = GetSSWRuntimeSubsystem();

		if (RuntimeSS && RuntimeSS->GetGameMode() == EGameMode::PLAY)
		{
			Ship* PlayerShip = GetPlayerShip();

			if (PlayerShip)
			{
				const EOPSMode Phase = PlayerShip->GetFlightPhase();

				if (Phase < EOPSMode::ACTIVE)
				{
					MusicManager::SetMode(MusicMode::LAUNCH);
				}
				else if (Phase > EOPSMode::ACTIVE)
				{
					MusicManager::SetMode(MusicMode::RECOVERY);
				}
				else
				{
					if (PlayerShip->IsInCombat())
					{
						MusicManager::SetMode(MusicMode::COMBAT);
					}
					else
					{
						MusicManager::SetMode(MusicMode::FLIGHT);
					}
				}
			}
		}
	}
}


void
Sim::ExecEvents(double seconds)
{
    if (PendingLaunchPlayer) return;

	ListIter<MissionEvent> iter = events;
	while (++iter) {
		MissionEvent* event = iter.value();
		event->ExecFrame(seconds);
	}
}

void
Sim::ResolveHyperList()
{
	// resolve the hyper space transitions:
	if (jumplist.size()) {
		Ship* pship = GetPlayerShip();

        EExplosionType PlayerArrivalFlash = EExplosionType::NONE;
        auto QueueArrivalFlash = [&](Ship* Traveler, SimRegion* Destination, EExplosionType Type)
        {
            // CreateExplosion filters by active region. A player crossing into another
            // region needs the arrival flash after the region switch below.
            if (Traveler == pship && Destination != active_region)
            {
                PlayerArrivalFlash = Type;
                return;
            }

            CreateExplosion(Traveler->GetLocation(), FVector::ZeroVector, Type, 1.f,
                Type == EExplosionType::HYPER_FLASH ? 1.f : 0.f, Destination);
        };

		ListIter<SimHyper> j_iter = jumplist;

		while (++j_iter) {
			SimHyper* jump = j_iter.value();

			if (!jump)
				continue;

			Ship* jumpship = jump->ship;

			if (jumpship) {
				SimRegion* dest = jump->rgn;

				if (!QuantumTravel::CanTransfer(jumpship->GetRegion(), dest, jump->fc_src, jump->fc_dst)) continue;

				if (dest) {
					// bring along fighters on deck:
					ListIter<FlightDeck> deck = jumpship->GetFlightDecks();

					while (++deck) {
						for (int i = 0; i < deck->NumSlots(); i++) {
							Ship* s = deck->GetShip(i);

							if (s) {
								dest->TransferObject(s);
								s->ClearTrack();
							}
						}
					}

					if (jump->type == 0 && !jump->hyperdrive) {
						// bring along nearby ships:
						List<Ship> riders;

						if (jumpship->GetRegion()) {
							ListIter<Ship> neighbor = jumpship->GetRegion()->GetShips();

							while (++neighbor) {
								if (neighbor->IsDropship()) {
									Ship* s = neighbor.value();

									if (s == jumpship)
										continue;

									const FVector Delta = s->GetLocation() - jumpship->GetLocation();

									if (Delta.Size() < 5e3) {
										riders.append(s);
									}
								}
							}
						}

						// transfer riders:
						for (int i = 0; i < riders.size(); i++) {
							Ship* s = riders[i];

							if (!s)
								continue;

							const FVector Delta = s->GetLocation() - jumpship->GetLocation();

							dest->TransferObject(s);

							// LEGACY:
							// jump->loc is map-authored destination.
							// Convert once when moving live sim object.
							s->MoveTo(OtherHand(jump->loc) + Delta);
                            if (HasSimulationAuthority())
                                if (auto* Story = Campaign::GetCampaign())
                                    FCampaignFleet::CaptureHull(*Story, *s);

							s->ClearTrack();

							if (jump->fc_dst) {
								const double r = jump->fc_dst->GetRoll();
								const double p = jump->fc_dst->GetPitch();
								const double w = jump->fc_dst->GetYaw();

								// LEGACY:
								// Heading is already sim-space. Do not OtherHand() this.
								s->SetVelocity(jump->fc_dst->GetHeading() * 500.0);
							}

							ProcessEventTrigger(MissionEvent::TRIGGER_JUMP, 0, s->GetName());
						}
					}

                    const OrbitalRegion* Source = jumpship->GetRegion() ? jumpship->GetRegion()->GetOrbitalRegion() : nullptr;
                    const auto* Surface = Source && Source->GetType() == Orbital::TERRAIN
                        ? static_cast<const TerrainRegion*>(Source) : nullptr;
                    const bool bContinuousAscent = jump->type == Ship::TRANSITION_MAKE_ORBIT &&
                        Surface && Surface->HasSurfaceSite() && dest->GetOrbitalRegion() &&
                        dest->GetOrbitalRegion()->Primary() == Surface->Primary();
                    const OrbitalRegion* Destination = dest->GetOrbitalRegion();
                    const auto* DestinationSurface = Destination && Destination->GetType() == Orbital::TERRAIN
                        ? static_cast<const TerrainRegion*>(Destination) : nullptr;
                    const bool bContinuousDescent = jump->type == Ship::TRANSITION_DROP_ORBIT &&
                        Source && DestinationSurface && DestinationSurface->HasSurfaceSite() &&
                        Source->Primary() == DestinationSurface->Primary();
					// now it is safe to move the main jump ship:
					dest->TransferObject(jumpship);

					// LEGACY:
					// jump->loc is map-authored destination.
					// Convert once here.
					jumpship->MoveTo(OtherHand(jump->loc));
                    if (HasSimulationAuthority())
                        if (auto* Story = Campaign::GetCampaign())
                            FCampaignFleet::CaptureHull(*Story, *jumpship);

                    // Reposition parked aircraft in the destination frame before
                    // activating the player's new sector and copying its camera.
                    for(ListIter<FlightDeck> Deck=jumpship->GetFlightDecks();++Deck;)Deck->ExecFrame(0);

					jumpship->ClearTrack();

					ProcessEventTrigger(MissionEvent::TRIGGER_JUMP, 0, jumpship->GetName());

					// if using farcaster:
					if (jump->fc_src) {
						UE_LOG(LogTemp, Log,
							TEXT("Ship '%s' farcast to '%s'"),
							ANSI_TO_TCHAR(jumpship->GetName()),
							ANSI_TO_TCHAR(dest->GetName()));

						QueueArrivalFlash(jumpship, dest, EExplosionType::QUANTUM_FLASH);

						if (jump->fc_dst) {
							const double r = jump->fc_dst->GetRoll();
							const double p = jump->fc_dst->GetPitch();
							const double w = jump->fc_dst->GetYaw();

							// LEGACY:
							// Heading is already sim-space.
							jumpship->SetVelocity(jump->fc_dst->GetHeading() * 500.0);
						}

						jumpship->SetHelmHeading(jumpship->GetCompassHeading());
						jumpship->SetHelmPitch(0);
					}

					// break orbit:
					else if (jump->type == Ship::TRANSITION_DROP_ORBIT) {
						UE_LOG(LogTemp, Log,
							TEXT("Ship '%s' broke orbit to '%s'"),
							ANSI_TO_TCHAR(jumpship->GetName()),
							ANSI_TO_TCHAR(dest->GetName()));


						// LEGACY:
						// Heading is already sim-space.
                        if (bContinuousDescent)
                        {
                            const FVector Position = jumpship->GetLocation();
                            const FVector Heading = DestinationSurface->OrbitalVectorToSurface(OtherHand(jumpship->GetHeading()));
                            const FVector Up = DestinationSurface->OrbitalVectorToSurface(OtherHand(jumpship->GetCam().vup()));
                            const FVector Velocity = DestinationSurface->OrbitalVectorToSurface(OtherHand(jumpship->GetVelocity()));
                            Camera Pose = jumpship->GetCam();
                            Pose.LookAt(Position + Heading, Position, Up);
                            jumpship->CloneCam(Pose);
                            jumpship->ArcadeStop();
                            jumpship->SetVelocity(Velocity);
                        }
                        else
                        {
                            jumpship->SetVelocity(jumpship->GetHeading() * 1.0e3);
                        }
					}

					// make orbit:
					else if (jump->type == Ship::TRANSITION_MAKE_ORBIT) {
						UE_LOG(LogTemp, Log,
							TEXT("Ship '%s' achieved orbit '%s'"),
							ANSI_TO_TCHAR(jumpship->GetName()),
							ANSI_TO_TCHAR(dest->GetName()));

                        if (bContinuousAscent)
                        {
                            const FVector Position = jumpship->GetLocation();
                            const FVector Heading = OtherHand(Surface->SurfaceVectorToOrbital(jumpship->GetHeading()));
                            const FVector Up = OtherHand(Surface->SurfaceVectorToOrbital(jumpship->GetCam().vup()));
                            const FVector Velocity = OtherHand(Surface->SurfaceVectorToOrbital(jumpship->GetVelocity()));
                            Camera Pose = jumpship->GetCam();
                            Pose.LookAt(Position + Heading, Position, Up);
                            jumpship->CloneCam(Pose);
                            jumpship->ArcadeStop();
                            jumpship->SetVelocity(Velocity);
                        }
                        else
                        {
                            jumpship->LookAt(FVector::ZeroVector);
                            jumpship->SetVelocity(jumpship->GetHeading() * 500.0);
                        }
					}

					// hyper jump:
					else {
						UE_LOG(LogTemp, Log,
							TEXT("Ship '%s' quantum to '%s'"),
							ANSI_TO_TCHAR(jumpship->GetName()),
							ANSI_TO_TCHAR(dest->GetName()));
						if (OfflineCutsceneExport::IsRequested())
							if (const AShipActor* Actor = jumpship->GetNativePresentation())
								OfflineCutsceneExport::MarkCue(Actor->GetWorld(),
									FString::Printf(TEXT("Quantum/%s"), ANSI_TO_TCHAR(jumpship->GetName())));

						if (jump->hyperdrive) {
							QueueArrivalFlash(jumpship, dest, EExplosionType::HYPER_FLASH);
						}
						else {
							QueueArrivalFlash(jumpship, dest, EExplosionType::QUANTUM_FLASH);
						}

						if(!jump->bStopOnArrival) jumpship->LookAt(FVector::ZeroVector);

						// LEGACY:
						// Heading is already sim-space.
						if(jump->bStopOnArrival) jumpship->ArcadeStop();
                        jumpship->SetVelocity(jump->bStopOnArrival ? FVector::ZeroVector : jumpship->GetHeading() * 500.0);

						jumpship->SetHelmHeading(jumpship->GetCompassHeading());
						jumpship->SetHelmPitch(0);
					}
				}

				Sensor* sensor = jumpship->GetSensor();

				if (sensor)
					sensor->ClearAllContacts();
			}
		}

		jumplist.destroy();

		if (pship && pship->GetRegion()) {
			if (active_region != pship->GetRegion()) {
                SimRegion* ArrivalRegion = pship->GetRegion();
				ArrivalRegion->SetPlayerShip(pship);
                ActivateRegion(ArrivalRegion);
                UE_LOG(LogTemp, Display, TEXT("[Travel] Player arrived in '%hs'"), ArrivalRegion->GetName());
			}
            if (PlayerArrivalFlash != EExplosionType::NONE)
                QueueArrivalFlash(pship, pship->GetRegion(), PlayerArrivalFlash);
		}
	}
}

void
Sim::ResolveSplashList()
{
	if (splashlist.size()) {
		ListIter<SimSplash> iter = splashlist;
		while (++iter) {
			SimSplash* splash = iter.value();

			if (!splash->rgn)
				continue;

            if (!SplashDamageRules::Valid(splash->damage,splash->range,splash->loc))
            {
                UE_LOG(LogTemp,Error,TEXT("[NativeSplash][INVALID] Owner='%hs' Damage=%.17g Range=%.17g Location=%s"),
                    static_cast<const char*>(splash->owner_name),splash->damage,splash->range,*splash->loc.ToString());
                continue;
            }
            UE_LOG(LogTemp,Display,TEXT("[NativeSplash] Owner='%hs' Damage=%.17g Range=%.17g Location=%s Ships=%d"),
                static_cast<const char*>(splash->owner_name),splash->damage,splash->range,*splash->loc.ToString(),splash->rgn->GetShips().size());
			// damage ships:
			ListIter<Ship> s_iter = splash->rgn->GetShips();
			while (++s_iter) {
				Ship* ship = s_iter.value();

				const double distance = (ship->GetLocation() - splash->loc).Size();

				if (distance > 1 && distance < splash->range) {
					const double damage = SplashDamageRules::AtDistance(splash->damage,splash->range,distance);
                    const double BeforeIntegrity=ship->GetIntegrity();
					ship->InflictDamage(damage);
                    UE_LOG(LogTemp,Display,TEXT("[NativeSplash][Victim] Owner='%hs' Victim='%hs' Distance=%.17g Damage=%.17g Integrity=%.17g->%.17g Position=%s"),
                        static_cast<const char*>(splash->owner_name),ship->GetName(),distance,damage,BeforeIntegrity,ship->GetIntegrity(),*ship->GetLocation().ToString());

					const bool ship_destroyed = BeforeIntegrity>=1 && !ship->InTransition() && ship->GetIntegrity()<1;
                    if (BeforeIntegrity>ship->GetIntegrity())
                        splash->rgn->RecordCombat(SimRegion::ECombatKind::Impact,splash->SourceId,ship->GetIdentity(),splash->ProjectileId);
                    if (ship_destroyed)
                        splash->rgn->RecordCombat(SimRegion::ECombatKind::Kill,splash->SourceId,ship->GetIdentity(),splash->ProjectileId);

					// then delete the ship:
					if (ship_destroyed) {
						const FString KillerName = UTF8_TO_TCHAR(splash->owner_name);
						const FString ShipName = ship->GetName();
						const FString TimeStr = FormatGameTime();

						UE_LOG(LogTemp, Log,
							TEXT("    %s Killed %s (%s)"),
							*KillerName,
							*ShipName,
							*TimeStr
						);
						// record the kill
						ShipStats* killer = ShipStats::Find(splash->owner_name);
						if (killer) {
							if (splash->missile)
								killer->AddEvent(ESimEvent::MISSILE_KILL, ship->GetName());
							else
								killer->AddEvent(ESimEvent::GUNS_KILL, ship->GetName());
						}

						Ship* owner = FindShip(splash->owner_name, splash->rgn->GetName());
						if (owner && owner->GetIFF() != ship->GetIFF()) {
							if (ship->GetIFF() > 0 || owner->GetIFF() > 1) {
								killer->AddPoints(ship->Value());

								SimElement* elem = owner->GetElement();
								if (elem) {
									if (owner->GetElementIndex() > 1) {
										Ship* s = elem->GetShip(1);

										if (s) {
											ShipStats* cmdr_stats = ShipStats::Find(s->GetName());
											if (cmdr_stats) {
												cmdr_stats->AddCommandPoints(ship->Value() / 2);
											}
										}
									}

									SimElement* cmdr = elem->GetCommander();
									if (cmdr) {
										Ship* s = cmdr->GetShip(1);

										if (s) {
											ShipStats* cmdr_stats = ShipStats::Find(s->GetName());
											if (cmdr_stats) {
												cmdr_stats->AddCommandPoints(ship->Value() / 2);
											}
										}
									}
								}
							}
						}

						ShipStats* killee = ShipStats::Find(ship->GetName());
						if (killee)
							killee->AddEvent(ESimEvent::DESTROYED, splash->owner_name);

						ship->DeathSpiral();
					}
				}
			}

			// damage drones:
			ListIter<Drone> drone_iter = splash->rgn->GetDrones();
			while (++drone_iter) {
				Drone* drone = drone_iter.value();

				const double distance = (drone->GetLocation() - splash->loc).Size();

				if (distance > 1 && distance < splash->range) {
					const double damage = SplashDamageRules::AtDistance(splash->damage,splash->range,distance);
					drone->InflictDamage(damage);

					const int destroyed = (drone->GetIntegrity() < 1.0f);

					// then mark the drone for deletion:
					if (destroyed) {
						//NetUtil::SendWepDestroy(drone);
						sim->CreateExplosion(drone->GetLocation(), drone->GetVelocity(), EExplosionType::LARGE_EXPLOSION, 1.0f, 1.0f, splash->rgn);
						drone->SetLife(0);
					}
				}
			}
		}

		splashlist.destroy();
	}
}

void
Sim::ResolveTimeSkip(double seconds)
{
	if (!FMath::IsFinite(seconds) || seconds <= 0.0)
		return;

	double skipped = 0.0;

	// Check safety before every step, including a final partial step.
	bResolvingTimeSkip = true;
	while (skipped < seconds && active_region && active_region->CanTimeSkip()) {
		const double Step = FMath::Min(10.0, seconds - skipped);
		ListIter<SimElement> Element = elements;
		while (++Element)
			Element->ExecFrame(Step);

		active_region->ResolveTimeSkip(Step);
		skipped += Step;
	}

	bResolvingTimeSkip = false;

	// give player control after time skip:
	Ship* player_ship = GetPlayerShip();

	if (player_ship) {
		player_ship->SetAutoNav(false);
		player_ship->SetThrottle(75);

		HUDView* hud = HUDView::GetInstance();

		if (hud) {
			hud->SetHUDMode(EHUDMode::Tactical);
		}

		if (IsTestMode()) {
			player_ship->SetControls(0);
		}
	}

	Game::SkipGameTime(skipped);

	//-------------------------------------------------------------
	// DO NOT hard snap camera after time skip.
	// Let the current camera continue naturally.
	//-------------------------------------------------------------

	/*
	CameraManager::SetCameraMode(
		CameraManager::MODE_COCKPIT);
	*/

	//-------------------------------------------------------------
	// Optional smooth restore instead:
	//-------------------------------------------------------------
	/*
	if (CameraManager* Cam = CameraManager::GetInstance()) {
		Cam->SetCameraModeSmooth(
			CameraManager::MODE_COCKPIT,
			1.0f);
	}
	*/

	UE_LOG(LogTemp, Log,
		TEXT("[Sim::ResolveTimeSkip] Complete Seconds=%.2f Skipped=%.2f"),
		seconds,
		skipped);
}

// +--------------------------------------------------------------------+

void
Sim::ProcessEventTrigger(int type, int event_id, const char* ship, int param)
{
    if (PendingLaunchPlayer) return;

	Text ship_name = ship;

	ListIter<MissionEvent> iter = events;
	while (++iter) {
		MissionEvent* event = iter.value();

		if (event->IsPending() && event->Trigger() == type) {
			switch (type) {
			case MissionEvent::TRIGGER_DAMAGE:
			case MissionEvent::TRIGGER_DESTROYED:
			case MissionEvent::TRIGGER_JUMP:
			case MissionEvent::TRIGGER_LAUNCH:
			case MissionEvent::TRIGGER_DOCK:
			case MissionEvent::TRIGGER_TARGET:
				if (event->TriggerParam() <= param) {
					if (ship_name.indexOf(event->TriggerShip()) == 0)
						event->Activate();
				}
				break;

			case MissionEvent::TRIGGER_NAVPT:
				if (event->TriggerParam() == param) {
					if (ship_name.indexOf(event->TriggerShip()) == 0)
						event->Activate();
				}
				break;

			case MissionEvent::TRIGGER_EVENT:
			case MissionEvent::TRIGGER_SKIPPED:
				if (event->TriggerParam() == event_id)
					event->Activate();
				break;
			}
		}
	}
}

double
Sim::MissionClock() const
{
    if (PendingLaunchPlayer) return 0.0;

	return (Game::GetGameTime() - start_time) / 1000.0;
}

// +--------------------------------------------------------------------+

void
Sim::SkipCutscene()
{
	Starshatter* stars = Starshatter::GetInstance();
	if (stars && stars->InCutscene()) {
		ListIter<MissionEvent>  iter = events;
		bool                    end = false;
		double                  end_time = 0;

		while (++iter && !end) {
			MissionEvent* event = iter.value();

			if (event->IsPending() || event->IsActive()) {
				if (event->Event() == MissionEvent::END_SCENE ||
					event->Event() == MissionEvent::END_MISSION) {
					end = true;
					end_time = event->Time();
				}

				if (event->Event() == MissionEvent::FIRE_WEAPON) {
					event->Skip();
				}
				else {
					event->Activate();
					event->Execute(true);
				}
			}
		}

		const double skip_time = end_time - MissionClock();
		if (skip_time > 0) {
			Game::SkipGameTime(skip_time);
		}
	}
}

// +--------------------------------------------------------------------+


// +--------------------------------------------------------------------+

ListIter<MissionElement>
Sim::GetMissionElements()
{
	mission_elements.destroy();

	ListIter<SimElement> iter = elements;
	while (++iter) {
		SimElement* elem = iter.value();

		int num_live_ships = 0;

		for (int i = 0; i < elem->GetNumShips(); i++) {
			Ship* s = elem->GetShip(i + 1);

			if (s && !s->IsDying() && !s->IsDead())
				num_live_ships++;
		}

		if (elem->IsSquadron() || num_live_ships > 0) {
			MissionElement* msn_elem = CreateMissionElement(elem);

			if (msn_elem)
				mission_elements.append(msn_elem);
		}
	}

	return mission_elements;
}

MissionElement*
Sim::CreateMissionElement(SimElement* elem)
{
	MissionElement* msn_elem = nullptr;

	if (!elem)
		return msn_elem;

	if (elem->IsSquadron()) {
		if (!elem->GetCarrier() || elem->GetCarrier()->GetIntegrity() < 1)
			return msn_elem;
	}

	if (!elem->IsNetObserver()) {
		msn_elem = new MissionElement;

		msn_elem->SetName(elem->GetName());
		msn_elem->SetIFF(elem->GetIFF());
		msn_elem->SetMissionRole(elem->GetMissionType());

		if (elem->IsSquadron() && elem->GetCarrier()) {
			Ship* carrier = elem->GetCarrier();

			msn_elem->SetCarrier(carrier->GetName());
			msn_elem->SetCount(elem->GetCount());

			// Runtime sim-space -> mission/map-space
			msn_elem->SetLocation(OtherHand(carrier->GetLocation()));

			if (carrier->GetRegion())
				msn_elem->SetRegion(carrier->GetRegion()->GetName());

			int squadron_index = 0;
			Hangar* hangar = FindSquadron(elem->GetName(), squadron_index);

			if (hangar) {
				msn_elem->SetDeadCount(hangar->NumShipsDead(squadron_index));
				msn_elem->SetMaintCount(hangar->NumShipsMaint(squadron_index));

				const ShipDesign* LegacyDesign = hangar->SquadronDesign(squadron_index);
				const FShipDesign* DesignRow = ResolveRowFromLegacyShipDesign(LegacyDesign);

				msn_elem->SetShipDesign(DesignRow);

				if (LegacyDesign) {
					Text design_path = LegacyDesign->path_name;
					design_path.setSensitive(false);

					if (design_path.indexOf("/Mods/Ships") == 0) {
						design_path = design_path.substring(11, 1000);
						msn_elem->SetPath(design_path);
					}
				}
			}
		}
		else {
			msn_elem->SetSquadron(elem->GetSquadron());
			msn_elem->SetCount(elem->GetNumShips());
		}

		if (elem->GetCommander())
			msn_elem->SetCommander(elem->GetCommander()->GetName());

		msn_elem->SetCombatGroup(elem->GetCombatGroup());
		msn_elem->SetCombatUnit(elem->GetCombatUnit());

		Ship* ship = elem->GetShip(1);

		if (ship) {
			if (ship->GetRegion())
				msn_elem->SetRegion(ship->GetRegion()->GetName());

			// Runtime sim-space -> mission/map-space
			msn_elem->SetLocation(OtherHand(ship->GetLocation()));

			const ShipDesign* LegacyDesign = ship->Design();
			const FShipDesign* DesignRow = ResolveRowFromLegacyShipDesign(LegacyDesign);

			msn_elem->SetShipDesign(DesignRow);

			if (LegacyDesign) {
				Text design_path = LegacyDesign->path_name;
				design_path.setSensitive(false);

				if (design_path.indexOf("/Mods/Ships") == 0) {
					design_path = design_path.substring(11, 1000);
					msn_elem->SetPath(design_path);
				}
			}

			msn_elem->SetPlayer(elem->GetPlayer());
			msn_elem->SetCommandAI(elem->GetCommandAILevel());
			msn_elem->SetHoldTime((int)elem->GetHoldTime());
			msn_elem->SetZoneLock(elem->GetZoneLock());
			msn_elem->SetHeading(ship->GetCompassHeading());

			msn_elem->SetPlayable(elem->IsPlayable());
			msn_elem->SetRogue(elem->IsRogue());
			msn_elem->SetIntelLevel(elem->GetIntelLevel());

			msn_elem->SetRespawnCount(ship->GetRespawnCount());
		}

		MissionLoad* loadout = new MissionLoad;

		if (elem->Loadout()) {
			FMemory::Memcpy(
				loadout->GetStations(),
				elem->Loadout(),
				16 * sizeof(int));
		}

		msn_elem->GetLoadouts().append(loadout);

		const int num_obj = elem->NumObjectives();

		for (int i = 0; i < num_obj; i++) {
			Instruction* o = elem->GetObjective(i);

			if (!o)
				continue;

			Instruction* instr = new Instruction(*o);
			msn_elem->AddObjective(instr);
		}

		const int num_inst = elem->NumInstructions();

		for (int i = 0; i < num_inst; i++) {
			Text instr = elem->GetInstruction(i);
			msn_elem->AddInstruction(instr);
		}

		ListIter<Instruction> nav_iter = elem->GetFlightPlan();

		while (++nav_iter) {
			Instruction* nav = nav_iter.value();

			if (!nav)
				continue;

			// Flight-plan navpoints are already stored as mission/map-space data.
			// Do NOT OtherHand() here.
			Instruction* npt = new Instruction(
				nav->GetRegionName(),
				nav->GetLocation(),
				nav->GetAction());

			npt->SetFormation(nav->GetFormation());
			npt->SetSpeed(nav->GetSpeed());
			npt->SetTarget(nav->GetTargetName());
			npt->SetHoldTime(nav->GetHoldTime());
			npt->SetFarcast(nav->GetFarcast());
			npt->SetStatus(nav->GetStatus());

			msn_elem->AddNavPoint(npt);
		}

		for (int i = 0; i < elem->GetNumShips(); i++) {
			ship = elem->GetShip(i + 1);

			if (ship) {
				MissionShip* s = new MissionShip;

				s->SetName(ship->GetName());
				s->SetRegNum(ship->Registry());

				if (ship->GetRegion())
					s->SetRegion(ship->GetRegion()->GetName());

				// Runtime sim-space -> mission/map-space
				s->SetLocation(OtherHand(ship->GetLocation()));
				s->SetVelocity(OtherHand(ship->GetVelocity()));

				s->SetRespawns(ship->GetRespawnCount());
				s->SetHeading(ship->GetCompassHeading());
				s->SetIntegrity(ship->GetIntegrity());

				if (ship->GetDecoy())
					s->SetDecoys(ship->GetDecoy()->Ammo());

				if (ship->GetProbeLauncher())
					s->SetProbes(ship->GetProbeLauncher()->Ammo());

				int ammo[16];
				int fuel[4];

				for (int n = 0; n < 16; n++) {
					Weapon* w = ship->GetWeaponByIndex(n + 1);

					if (w)
						ammo[n] = w->Ammo();
					else
						ammo[n] = -10;
				}

				for (int n = 0; n < 4; n++) {
					if (ship->GetReactors().size() > n && ship->GetReactors()[n])
						fuel[n] = ship->GetReactors()[n]->Charge();
					else
						fuel[n] = -10;
				}

				s->SetAmmo(ammo);
				s->SetFuel(fuel);

				msn_elem->GetShips().append(s);
			}
		}
	}

	return msn_elem;
}

Hangar*
Sim::FindSquadron(const char* name, int& index)
{
	Hangar* hangar = 0;

	ListIter<SimRegion> iter = regions;
	while (++iter && !hangar) {
		SimRegion* rgn = iter.value();

		ListIter<Ship> s_iter = rgn->GetCarriers();
		while (++s_iter && !hangar) {
			Ship* carrier = s_iter.value();
			Hangar* h = carrier->GetHangar();

			for (int i = 0; i < h->NumSquadrons() && !hangar; i++) {
				if (h->SquadronName(i) == name) {
					hangar = h;
					index = i;
				}
			}
		}
	}

	return hangar;
}

const char* FormatGameTime()
{
	static char TextBuffer[64];

	const int32 TimeMs = Game::GetGameTime();

	const int32 Hours = (TimeMs / 3600000);
	const int32 Minutes = ((TimeMs - Hours * 3600000) / 60000);
	const int32 Seconds = ((TimeMs - Hours * 3600000 - Minutes * 60000) / 1000);
	const int32 Milliseconds = (TimeMs - Hours * 3600000 - Minutes * 60000 - Seconds * 1000);

	if (Hours > 0)
		sprintf_s(TextBuffer, "%02d:%02d:%02d.%03d", Hours, Minutes, Seconds, Milliseconds);
	else
		sprintf_s(TextBuffer, "%02d:%02d.%03d", Minutes, Seconds, Milliseconds);

	return TextBuffer;
}

void
Sim::ResolveInstructionTargets()
{
	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ResolveInstructionTargets] BEGIN"));

	ListIter<SimElement> ElementIter =
		elements;

	while (++ElementIter)
	{
		SimElement* Element =
			ElementIter.value();

		if (!Element)
		{
			continue;
		}

		for (int32 ShipIndex = 1;
			ShipIndex <= Element->GetNumShips();
			++ShipIndex)
		{
			Ship* RuntimeShip =
				Element->GetShip(ShipIndex);

			if (!RuntimeShip)
			{
				continue;
			}

			Instruction* Nav =
				RuntimeShip->GetNextNavPoint();

			if (!Nav)
			{
				UE_LOG(LogTemp, Verbose,
					TEXT("[Sim::ResolveInstructionTargets] Ship='%hs' no navpoint"),
					RuntimeShip->GetName());

				continue;
			}

			const char* TargetName =
				Nav->GetTargetName();

			if (!TargetName || !TargetName[0])
			{
				UE_LOG(LogTemp, Verbose,
					TEXT("[Sim::ResolveInstructionTargets] Ship='%hs' nav has no target name"),
					RuntimeShip->GetName());

				continue;
			}

			Ship* TargetShip =
				FindShip(TargetName);

			if (!TargetShip)
			{
				UE_LOG(LogTemp, Error,
					TEXT("[Sim::ResolveInstructionTargets] FAILED Ship='%hs' TargetName='%hs'"),
					RuntimeShip->GetName(),
					TargetName);

				continue;
			}

			Nav->SetTarget(
				TargetShip);

			RuntimeShip->SetTarget(
				TargetShip);

			if (RuntimeShip->GetDirector())
			{
				ShipAI* RuntimeAI =
					RuntimeShip->GetDirector()->AsShipAI();

				if (RuntimeAI)
				{
					RuntimeAI->SetTarget(
						TargetShip);
				}
			}

			UE_LOG(LogTemp, Verbose,
				TEXT("[Sim::ResolveInstructionTargets] Ship='%hs' Target='%hs' Nav=%p"),
				RuntimeShip->GetName(),
				TargetShip->GetName(),
				Nav);
		}
	}

	UE_LOG(LogTemp, Verbose,
		TEXT("[Sim::ResolveInstructionTargets] COMPLETE"));
}

bool Sim::NeedsTrainingLaunchClearance() const
{
    if (!mission || !mission->IsFreeFlight()) return false;
    const auto* Pilot=PlayerCharacter::GetCurrentPlayer();
    auto* Runtime=GetSSWRuntimeSubsystem();
    auto* Game=Runtime?Cast<USSWGameInstance>(Runtime->GetGameInstance()):nullptr;
    const auto* Progress=Game?Game->GetSubsystem<UStarshatterPlayerSubsystem>():nullptr;
    if(Progress)if(const auto* Hull=Progress->GetPlayerInfo().HangarShips.FindByPredicate([&](const auto& H){return H.HullId==Progress->GetPlayerInfo().AssignedHangarHull;}))
        if(!ShipCommerceAI::RentalMayLaunch(Progress->GetPlayerInfo(),*Hull,FDateTime::UtcNow().ToUnixTimestamp()))return true;
    if(!Progress || !FreeFlightAssignment::Unlocked(Pilot?Pilot->GetRank():-1,Progress->GetPlayerInfo()))return true;
    return !Game || !Pilot || !PlayerFlightAccess::CanLaunch(FreeFlightAssignment::IsStarted(Game->GetTrainingAgent(),AgentAI::PilotKey(*Pilot)),Pilot->GetRank());
}
void Sim::PrepareCutscenePlayback(const Mission* PreparedMission)
{
    if (mission && mission==PreparedMission) PreparedSceneGate.Prepare(PreparedMission);
}

void Sim::BeginPreparedCutscenePlayback(const Mission* PreparedMission)
{
    PreparedSceneGate.Begin(PreparedMission);
    if (mission && mission == PreparedMission)
        start_time = Game::GetGameTime();
}

namespace
{
const TerrainRegion* JanekSurface(Sim& Simulation)
{
    auto* Region=Simulation.FindRegion("Janek Station");
    const auto* Orbital=Region?Region->GetOrbitalRegion():nullptr;
    return Orbital && Orbital->GetType()==Orbital::TERRAIN && static_cast<const TerrainRegion*>(Orbital)->HasSurfaceSite()
        ? static_cast<const TerrainRegion*>(Orbital) : nullptr;
}
FVector JanekCorridor(const TerrainRegion& Surface,const SimRegion& Space)
{
    // Above the continuous atmosphere boundary, directly over the graded site.
    return Surface.Location()+Surface.SurfaceVectorToOrbital(FVector(0,TERRAIN_ALTITUDE_LIMIT+10000,0))-Space.GetLocation();
}
}
bool Sim::AtSurfaceTrainingDestination() const
{
    auto* Pilot=const_cast<Sim*>(this)->GetPlayerShip();
    const auto* Base=Pilot?Pilot->GetCarrier():nullptr;
    return Pilot && Base && !Base->IsDead() && (Pilot->GetFlightPhase()==EOPSMode::DOCKED || Pilot->GetFlightPhase()==EOPSMode::ALERT) &&
        FCStringAnsi::Stricmp(Base->GetName(),"Janek Station")==0 && Base->IsAirborne();
}
void Sim::EnsureTrainingSurfaceBase()
{
    if(!mission || !mission->IsFreeFlight() || IsNetworked() || !star_system ||
       FCStringAnsi::Stricmp(star_system->GetName(),"Janus")!=0 || FindShip("Janek Station")) return;
    const auto* Surface=JanekSurface(*this);auto* Design=ShipDesignRegistry::FindLegacy(FName(TEXT("JanekStation")));
    if(!Surface || !Design) return;
    auto* Base=CreateShip("Janek Station","",Design,"Janek Station",OtherHand(TerrainRegion::JanekStationLocalPosition()),1);
    if(!Base) return;
    Base->InitializeRuntimeHangarFromDesign();
    if(auto* H=Base->GetHangar()) if(!H->NumSquadrons())
        for(const auto* Name:{"Falcon","Stormhawk"}) if(auto* Craft=ShipDesignRegistry::FindLegacy(Name))
            H->CreateSquadron(Text(Name),nullptr,Craft,4,1,nullptr,0,4);
    UE_LOG(LogTemp,Display,TEXT("[TrainingTransit] Janek Station available on the live lakeside globe"));
}
bool Sim::HasSurfaceTrainingClearance() const
{
    if(!mission || !mission->IsFreeFlight() || IsNetworked()) return false;
    auto* Runtime=GetSSWRuntimeSubsystem();auto* GI=Runtime?Cast<USSWGameInstance>(Runtime->GetGameInstance()):nullptr;
    const auto* Character=PlayerCharacter::GetCurrentPlayer();
    const auto* Order=GI && Character?GI->GetTrainingAgent().Find(AgentAI::PilotKey(*Character)):nullptr;
    if(!Character || Character->GetEmpire()!=EEMPIRE_NAME::Terellian) return false;
    if(!Order || Order->State!=AgentAI::EState::Accepted || (Order->MissionId!=103 && Order->MissionId!=104)) return false;
    auto& Simulation=*const_cast<Sim*>(this);auto* Pilot=Simulation.GetPlayerShip();
    const auto* Surface=JanekSurface(Simulation);
    if(!Pilot || !Surface) return false;
    if(Pilot->IsAirborne()) return Pilot->GetRegion() && Pilot->GetRegion()->GetOrbitalRegion()==Surface;
    const auto* Carrier=Pilot->GetCarrier();
    return Carrier && Carrier->GetRegion() && Carrier->GetQuantumDrive() &&
        Carrier->GetQuantumDrive()->ActiveState()==QuantumDrive::ACTIVE_READY &&
        FVector::DistSquared(OtherHand(Carrier->GetLocation()),JanekCorridor(*Surface,*Carrier->GetRegion()))<FMath::Square(10000.0);
}
bool Sim::BoardOwnedTrainingFighter(FS_PlayerGameInfo& Profile, FGuid Hull,
    TFunctionRef<bool()> Persist, FText& Reason)
{
    auto* Old = GetPlayerShip();
    auto* Carrier = Old ? Old->GetCarrier() : nullptr;
    auto* Inventory = Carrier ? Carrier->GetHangar() : nullptr;
    auto* Element = Old ? Old->GetElement() : nullptr;
    const auto* Owned = Profile.HangarShips.FindByPredicate([Hull](const auto& Row) { return Row.HullId == Hull; });
    const auto* Row = Owned ? ShipDesignRegistry::Find(Owned->Design) : nullptr;
    auto* Design = Owned ? ShipDesignRegistry::FindLegacy(Owned->Design) : nullptr;
    if (!HasSimulationAuthority() || IsNetworked() || !mission || !mission->IsFreeFlight() ||
        !Old || !Carrier || Carrier->IsDead() || !Inventory || !Element || !Owned ||
        !Hull.IsValid() || Owned->bAssigned || Owned->bLost || Owned->bSold || !Row || !Design || Row->Category != EShipCategory::Fighter)
    { Reason = INVTEXT("An available owned fighter and a live carrier hangar are required."); return false; }
    if (Old->GetFlightPhase() != EOPSMode::ALERT && Old->GetFlightPhase() != EOPSMode::DOCKED)
    { Reason = INVTEXT("Land aboard Orion before boarding your fighter."); return false; }
    if (!OwnedHullLocation::IsAt(*Owned, OwnedHullLocation::Dock(*Old)))
    { Reason = FText::Format(INVTEXT("This fighter is stored at {0}. Travel there to board it."), FText::FromString(Owned->Location)); return false; }
    if (Profile.Rank < PlayerCharacter::HullRankRequired(Row->ShipType, Row->ShipName))
    { Reason = INVTEXT("Your rank does not permit this fighter."); return false; }
    const FName CargoKey(*(TEXT("Ship/") + Hull.ToString(EGuidFormats::Digits)));
    if (Old->Design() == Design && Old->GetCargoInventoryKey() == CargoKey)
        return true; // Repeated mission clicks never spawn another owned fighter.

    int OldSquadron = -1, OldSlot = -1;
    if (!Inventory->FindSquadronAndSlot(Old, OldSquadron, OldSlot))
    { Reason = INVTEXT("Your current fighter is not registered in this carrier hangar."); return false; }
    if (Old->GetFlightPhase() == EOPSMode::DOCKED && !Inventory->RestagePlayer(Old))
    { Reason = INVTEXT("Orion has no clear launch bay. Wait for flight operations and retry."); return false; }
    auto* OldEntry = Inventory->GetSlot(OldSquadron, OldSlot);
    if (Inventory->GetState(OldEntry) != Hangar::ALERT)
    { Reason = INVTEXT("Wait for your current fighter to finish docking before changing aircraft."); return false; }

    FlightDeck* Deck = nullptr;
    for (int Index = 0; Index < Carrier->NumFlightDecks(); ++Index)
    {
        auto* Candidate = Carrier->GetFlightDeck(Index);
        if (Candidate && Candidate->IsLaunchDeck() && Candidate->SpaceLeft(Design->type) > 0)
        { Deck = Candidate; break; }
    }
    int Squadron = -1, Slot = -1;
    bool Transferred = false;
    for (int Group = 0; Group < Inventory->NumSquadrons() && Squadron < 0; ++Group)
        if (Inventory->SquadronDesign(Group) == Design)
            for (int Index = 0; Index < Inventory->SquadronSize(Group); ++Index)
            {
                const auto State = Inventory->GetState(Inventory->GetSlot(Group, Index));
                if (State == Hangar::TRANSFERRED || State == Hangar::STORAGE)
                { Squadron = Group; Slot = Index; Transferred = State == Hangar::TRANSFERRED; break; }
            }
    if (!Deck || Squadron < 0)
    { Reason = INVTEXT("Orion has no clear bay or compatible fighter staging slot. Wait for flight operations and retry."); return false; }

    const auto Before = Profile;
    const auto EconomyBefore = GetEconomy();
    FOwnedHullCondition::CaptureActive(Profile);
    const auto Aircraft = *Profile.HangarShips.FindByPredicate([Hull](const auto& Entry) { return Entry.HullId == Hull; });
    if (Transferred && !Inventory->TransferStoredReserve(Squadron, Slot, true))
    { Profile = Before; Reason = INVTEXT("The purchased fighter could not be released for boarding."); return false; }
    int Loadout[16] = {};
    for (int Index = 0; Index < FMath::Min(16, Aircraft.LoadoutStations.Num()); ++Index)
        Loadout[Index] = Aircraft.LoadoutStations[Index];
    const auto Rollback = [&]()
    {
        Inventory->StandDown(Squadron, Slot);
        if (Transferred) Inventory->TransferStoredReserve(Squadron, Slot);
        Old->GetRegion()->SetPlayerShip(Old);
        Profile = Before;
        GetEconomy() = EconomyBefore;
    };
    const bool Prepared = Inventory->GotoAlert(Squadron, Slot, Deck, Element,
        Aircraft.LoadoutStations.IsEmpty() ? nullptr : Loadout, false, true);
    auto* Ready = Inventory->GetShip(Inventory->GetSlot(Squadron, Slot));
    if (!Prepared || !Ready || Inventory->GetState(Inventory->GetSlot(Squadron, Slot)) != Hangar::ALERT)
    { Rollback(); Reason = INVTEXT("The required fighter could not be prepared. Your current fighter is unchanged."); return false; }
    Ready->GetRegion()->SetPlayerShip(Ready);
    Ready->BindCargoInventory(Hull);
    if (!Aircraft.LoadoutStations.IsEmpty()) Ready->ApplyDockedLoadout(Aircraft.LoadoutStations);
    if (Aircraft.bHasCondition) FOwnedHullCondition::Apply(*Ready, Aircraft);
    else FOwnedHullCondition::ApplyPristine(*Ready);
    Profile.SelectedHangarHull = Profile.AssignedHangarHull = Hull;
    if (!Persist())
    { Rollback(); Reason = INVTEXT("Could not save fighter boarding. Your previous fighter is retained."); return false; }

    const Text Name(Old->GetName());
    if (!Inventory->StandDown(OldSquadron, OldSlot))
    {
        Rollback();
        const bool Restored = Persist();
        Reason = Restored ? INVTEXT("The previous fighter could not stand down. Boarding was cancelled.")
            : INVTEXT("Boarding was cancelled, but the previous selection could not be saved. Retry before exiting.");
        return false;
    }
    Ready->SetName(Name);
    Element->SetPlayer(Ready->GetElementIndex());
    Ready->GetRegion()->SetPlayerShip(Ready);
    PendingLaunchPlayer = Ready;
    DeferredLaunchPlayer = nullptr;
    bPlayerLaunchRequested = false;
    if (auto* Authored = mission->GetPlayer()) Authored->SetShipDesign(Row);
    if (cam_dir && GetScene() && GetStarSystem())
    { cam_dir->SetShip(Ready); cam_dir->SetMode(CameraManager::MODE_CHASE, 0.0); }
    Reason = INVTEXT("FIGHTER BOARDED. Remain aboard until Orion reaches the Janek Airbase corridor, then launch and fly down to Janek Station.");
    UE_LOG(LogTemp, Display, TEXT("[TrainingTransit] Owned fighter boarded: %s"), *Hull.ToString());
    return true;
}

bool Sim::BeginSurfaceTrainingTransit(int32 MissionId,FText& Reason)
{
    if(!mission || !mission->IsFreeFlight() || IsNetworked() || (MissionId!=103 && MissionId!=104))
    {Reason=INVTEXT("This flight does not support training transit.");return false;}
    auto* Runtime=GetSSWRuntimeSubsystem();auto* GI=Runtime?Cast<USSWGameInstance>(Runtime->GetGameInstance()):nullptr;
    const auto* Character=PlayerCharacter::GetCurrentPlayer();
    const auto* Order=GI && Character?GI->GetTrainingAgent().Find(AgentAI::PilotKey(*Character)):nullptr;
    if(!Order || Order->State!=AgentAI::EState::Accepted || Order->MissionId!=MissionId)
    {Reason=INVTEXT("Accept the surface lesson from your training agent first.");return false;}
    auto* Players = GI ? GI->GetSubsystem<UStarshatterPlayerSubsystem>() : nullptr;
    auto* Catalog = GI ? GI->GetSubsystem<UAgentCatalogSubsystem>() : nullptr;
    auto* Assignment = Catalog ? Catalog->GetMission(MissionId) : nullptr;
    const auto* Flight = Assignment ? Assignment->GetPlayer() : nullptr;
    const auto* Required = Flight ? Flight->GetShipDesign() : nullptr;
    const FName RequiredHull = Required ? FName(*Required->ShipName) : NAME_None;
    const auto* Available = Players ? MissionHullAccessRules::FindAvailable(Players->GetPlayerInfo(), RequiredHull) : nullptr;
    if (!Required || !Available)
    { Reason = FText::Format(INVTEXT("This mission requires an available {0} in your hangar. Check the Ship Store."), FText::FromName(RequiredHull)); return false; }
    auto* Current = GetPlayerShip();
    if (Current && Current->GetFlightPhase() <= EOPSMode::ALERT)
    {
        if (!Available->bAssigned)
        {
            const FGuid Hull = Available->HullId;
            if (!BoardOwnedTrainingFighter(Players->GetMutablePlayerInfo(), Hull,
                [Players]() { return Players->SaveActivePlayerProgress(); }, Reason)) return false;
            if (auto* Insurance = GI->GetSubsystem<UShipInsuranceSubsystem>()) Insurance->BeginMission();
        }
        else if (!Current->Design() || FName(UTF8_TO_TCHAR(Current->Design()->name)) != RequiredHull)
        { Reason = INVTEXT("Board the mission's required fighter before requesting transit."); return false; }
    }
    Current = GetPlayerShip();
    if (!Current || !Current->Design() || FName(UTF8_TO_TCHAR(Current->Design()->name)) != RequiredHull)
    { Reason = INVTEXT("Land aboard Orion to board the fighter required by this mission."); return false; }
    if (Current->GetFlightPhase() <= EOPSMode::ALERT)
    {
        auto* Carrier = Current->GetCarrier();
        if (Current->GetFlightPhase() == EOPSMode::DOCKED &&
            (!Carrier || !Carrier->GetHangar() || !Carrier->GetHangar()->RestagePlayer(Current)))
        { Reason = INVTEXT("Orion has no clear launch bay. Wait for flight operations and retry."); return false; }
        bPlayerDocked = false;
        PendingLaunchPlayer = Current;
        bPlayerLaunchRequested = false;
    }
    const Text Callsign = Flight->GetShipName(FMath::Max(0, Flight->GetPlayerIndex() - 1));
    Current->SetName(Callsign);
    if (auto* Element = Current->GetElement(); Element && (!FindElement(Flight->GetName()) || FindElement(Flight->GetName()) == Element))
    {
        Element->SetName(Flight->GetName());
        if (auto* Authored = mission->GetPlayer()) Authored->SetName(Flight->GetName());
    }
    Players->MarkDirty();
    EnsureTrainingSurfaceBase();
    const auto* Surface=JanekSurface(*this);auto* Pilot=GetPlayerShip();
    if(Pilot && Pilot->GetFlightPhase()==EOPSMode::ACTIVE)
    {Reason=INVTEXT("Fly to Janek Station and land before starting the surface lesson. Climb above 35 km to return to orbit.");return true;}
    auto* Carrier=Pilot?Pilot->GetCarrier():nullptr;
    if(!Surface || !Pilot || !Carrier || Carrier->IsDead() || !FindShip("Janek Station"))
    {Reason=INVTEXT("Janek Airbase flight corridor is unavailable.");return false;}
    if(HasSurfaceTrainingClearance())
    {Reason=INVTEXT("FIGHTER READY. TRANSIT CLEARANCE GRANTED. Launch, descend to Janek Station and land. Start the surface lesson after arrival.");return true;}
    if(Pilot->GetFlightPhase()!=EOPSMode::ALERT && Pilot->GetFlightPhase()!=EOPSMode::DOCKED)
    {Reason=INVTEXT("Land aboard Orion before requesting the Janek Airbase transfer.");return false;}
    auto* Drive=Carrier->GetQuantumDrive();auto* Space=Carrier->GetRegion();
    if(!Drive || !Space || Carrier->IsAirborne() || !Space->GetOrbitalRegion() || Space->GetOrbitalRegion()->Primary()!=Surface->Primary())
    {Reason=INVTEXT("Orion must be in Janek orbit to transfer to the airbase corridor.");return false;}
    if(Drive->ActiveState()!=QuantumDrive::ACTIVE_READY)
    {Reason=INVTEXT("ORION TRANSIT IN PROGRESS. Remain aboard until arrival.");return true;}
    Drive->SetPointDestination(Space,JanekCorridor(*Surface,*Space));
    if(!Drive->Engage())
    {Reason=INVTEXT("Orion quantum drive is charging or unavailable. Remain aboard and retry when ready.");return false;}
    Carrier->SetThrottle(0);Carrier->SetVelocity(FVector::ZeroVector);Carrier->ArcadeStop();
    Reason=INVTEXT("The Orion will jump to the Janek Airbase flight corridor. Remain aboard until transit completes, then launch and fly down to Janek Station.");
    UE_LOG(LogTemp,Display,TEXT("[TrainingTransit] Accepted lesson %d: carrier jump requested; surface mission not started"),MissionId);
    return true;
}

FNativeSimulationWorker& Sim::GetSimulationWorker()
{
    check(IsInGameThread());
    if(!SimulationWorker)SimulationWorker=MakeUnique<FNativeSimulationWorker>();
    return *SimulationWorker;
}
