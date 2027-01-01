/*Project Starshatter Wars
	Fractal Dev Studios
	Copyright (C) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    GAME
	FILE:         GameStructs.h
	AUTHOR:       Carlos Bott
	ORIGINAL:     John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Game Structs and Enums
*/

#pragma once

#include "CoreMinimal.h"
#include "UObject/NoExportTypes.h"
#include "Blueprint/UserWidget.h"
#include "Text.h"
#include "InputCoreTypes.h"
#include "Engine/DataTable.h"
#include "AsteroidResource.h"
#include "GameStructs_insurance.h"
#include "GameStructs_economy.h"
#include "GameStructs_skills.h"
#include "GameStructs_guilds.h"
#include "GameStructs_traffic.h"
#include "SSWElementDoctrine.h"
#include "GameStructs.generated.h"

UENUM(BlueprintType)
enum class EAtmosphereType : uint8
{
    Unknown = 0,
    Airless = 1,
    VeryThin = 2,
    Thin = 3,
    Standard = 4,
    Dense = 5,
    VeryDense = 6,
    ExtremelyDense = 7,
    GasGiant = 8
};

UENUM(BlueprintType)
enum class ECargoType : uint8
{
    General,
    Bulk,
    FinishedGoods UMETA(DisplayName = "Finished goods"),
    Passengers
};

USTRUCT(BlueprintType)
struct FS_CargoCatalogRow : public FTableRowBase
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    FString DisplayName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    FName Image = TEXT("Cargo");

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    ESSWAsteroidRarity Rarity = ESSWAsteroidRarity::Common;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    int32 PreviewQuantity = 0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    bool bIllicit = false;
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Cargo") bool bCivilianConsumable=false;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    FString Description;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    ECargoType Type = ECargoType::General;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    FString Unit;

    // Tonnes and SSW credits per manifest unit.
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    double Size = 0.0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Cargo")
    double Value = -1.0;
};

USTRUCT(BlueprintType)
struct FS_Cargo
{
    GENERATED_BODY()

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cargo")
    bool bIllicit = false;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    FString Name;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    FString DisplayName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    FName Image = TEXT("Cargo");

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    ESSWAsteroidRarity Rarity = ESSWAsteroidRarity::Common;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    FString Unit;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    ECargoType Type = ECargoType::General;

    // Tonnes per unit. Zero means the unit mass is unspecified.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    double Size = 0.0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    double Quantity = 0.0;

    // Credits per unit. Negative means the cargo has no quoted price.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Cargo")
    double Value = -1.0;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Cargo")
    double TotalValue = -1.0;

    void UpdateTotalValue() { TotalValue = Value >= 0.0 ? Quantity * Value : -1.0; }
};


const double STARSHIP_TACTICAL_DROP_TIME = 15;
static const double GRAV = 6.673e-11;
static const int    NAMELEN = 64;

const int MAX_DETAIL = 4;
const int PATCH_SIZE = 17;
const int HALF_PATCH_SIZE = 8;
const int MAX_VERTS = PATCH_SIZE * PATCH_SIZE;
const int NUM_INDICES_TRI = 3;

/************************************************************************/
/* ENUMS                                                                */
/************************************************************************/

UENUM(BlueprintType)
enum class EBodyUISizeClass : uint8 {
	Moon,
	Planet,
	GasGiant,
	Star, 
	Jumpgate, 
	None
};

UENUM(BlueprintType)
enum class EMissionSource : uint8
{
	Unknown = 0,
	Dynamic,
	Scripted,
	Template,
	Cutscene
};

UENUM(BlueprintType)
enum class EGameCameraMode : uint8 {
	None			UMETA(DisplayName = "None"),
	LiveSimulation	UMETA(DisplayName = "Live Simulation"), 
	Static			UMETA(DisplayName = "Static"), 
	BodyOrbit		UMETA(DisplayName = "Body Orbit"), 
	ActorFollow		UMETA(DisplayName = "Actor Follow"), 
	GroupFollow		UMETA(DisplayName = "Group Follow")
};

UENUM(BlueprintType)
enum class EGraphicsRHI : uint8 {
	RHI_DX11 UMETA(DisplayName = "DirectX 11"),
	RHI_DX12 UMETA(DisplayName = "DirectX 12"),
	RHI_VULKAN UMETA(DisplayName = "Vulkan")
};

UENUM(BlueprintType)
enum class EMISSIONSTATUS : uint8 {
	Available UMETA(DisplayName = "Available"),
	Complete UMETA(DisplayName = "Complete"),
	Ready UMETA(DisplayName = "Ready"),
	Active UMETA(DisplayName = "Active"),
	Pending UMETA(DisplayName = "Pending"),
};

UENUM(BlueprintType, meta=(ScriptName="SSWGameMode"))
enum class EGameMode : uint8
{
	BOOT    UMETA(DisplayName = "Booting up"),
	INIT    UMETA(DisplayName = "Game Initialization"),

	MENU    UMETA(DisplayName = "Main Menu"),
	CLOD    UMETA(DisplayName = "Loading Campaign"),
	CMPN    UMETA(DisplayName = "Operational Campaign"),
	PREP    UMETA(DisplayName = "Loading Mission Info"),
	PLAN    UMETA(DisplayName = "Loading Briefing"),
	LOAD    UMETA(DisplayName = "Loading Mission"),
	PLAY    UMETA(DisplayName = "Active Simulation"),
	EXIT    UMETA(DisplayName = "Shutting Down"),
};

UENUM(BlueprintType)
enum class EOPSMode : uint8
{
	NONE		UMETA(DisplayName = "None"),
	DOCKED		UMETA(DisplayName = "Docked"),
	ALERT		UMETA(DisplayName = "Alert"),
	LOCKED		UMETA(DisplayName = "Locked"),
	LAUNCH		UMETA(DisplayName = "Launch"),
	TAKEOFF		UMETA(DisplayName = "Takeoff"),
	ACTIVE		UMETA(DisplayName = "Active"),
	APPROACH	UMETA(DisplayName = "Approach"),
	RECOVERY	UMETA(DisplayName = "Recovery"),
	DOCKING		UMETA(DisplayName = "Docking")
};

UENUM()
enum class EMenuZOrder : int32
{
	Z_MENU_BASE = 100,
	Z_MENU_SCREEN = 150,
	Z_PANEL = 175,
	Z_MENU_OVERLAY = 200,
	Z_MODAL = 500,
	Z_CONFIRM = 600,
	Z_DEBUG = 900
};

UENUM(BlueprintType)
enum EGAMESTATUS : uint8 
{
	OK UMETA(DisplayName = "OK"),
	RUN UMETA(DisplayName = "Run"),
	EXIT UMETA(DisplayName = "Exit"),
	PANIC UMETA(DisplayName = "Panic"),
	INIT_FAILED UMETA(DisplayName = "Init Failed"),
	TOO_MANY UMETA(DisplayName = "Too Many Instances")
};

UENUM(BlueprintType)
enum DEBUGLEVEL : uint8 
{
	OFF UMETA(DisplayName = "OFF"),
	LEAKS UMETA(DisplayName = "Leaks"),
	PERIODIC UMETA(DisplayName = "Periodic"),
	MAXIMAL UMETA(DisplayName = "Maximal")
};

UENUM()
enum class EMissionPrimaryDomain : uint8
{
	Fighter,
	Starship
};

UENUM(BlueprintType)
enum ECAM_MODE : uint8 
{
	MODE_NONE UMETA(DisplayName = "Camera - None"),
	MODE_COCKPIT UMETA(DisplayName = "Camera - Cockpit"),
	MODE_CHASE UMETA(DisplayName = "Camera - Chase"),
	MODE_TARGET UMETA(DisplayName = "Camera - Target"),
	MODE_THREAT UMETA(DisplayName = "Camera - Threat"),
	MODE_ORBIT UMETA(DisplayName = "Camera - Orbit"),
	MODE_VIRTUAL UMETA(DisplayName = "Camera - Virtual"),
	MODE_TRANSLATE UMETA(DisplayName = "Camera - Translate"),
	MODE_ZOOM UMETA(DisplayName = "Camera - Zoom"),
	MODE_DOCKING UMETA(DisplayName = "Camera - Docking"),
	MODE_DROP UMETA(DisplayName = "Camera - Drop"),

	MODE_LAST UMETA(DisplayName = "Camera - Last")
};

UENUM()
enum class ECampaignType : uint32 {
	UNKNOWN						UMETA(DisplayName = "Unknowm"),
	TRAINING_CAMPAIGN			UMETA(DisplayName = "Training Campaign"),
	DYNAMIC_CAMPAIGN			UMETA(DisplayName = "Dynamic Campaign"),
	MOD_CAMPAIGN				UMETA(DisplayName = "Mod campaign"),
	SINGLE_MISSION				UMETA(DisplayName = "Single Mission"),
	MULTIPLAYER_MISSION			UMETA(DisplayName = "Multplayer Mission"),
	CUSTOM_MISSION				UMETA(DisplayName = "Custom Mission"),
};

UENUM()
enum class ECampaignStatus {
	INIT				UMETA(DisplayName = "Campaign - Init"),
	ACTIVE				UMETA(DisplayName = "Campaign - Init"),
	SUCCESS				UMETA(DisplayName = "Campaign - Success"),
	FAILED				UMETA(DisplayName = "Campaign - Failed")
};

enum COMPARISON_OPERATOR {
	LT, LE, GT, GE, EQ,    // absolute score comparison
	RLT, RLE, RGT, RGE, REQ    // delta score comparison
};

UENUM()
enum class ECombatActionReqComp : uint8
{
	LT, LE, GT, GE, EQ,    // absolute score comparison
	RLT, RLE, RGT, RGE, REQ    // delta score comparison
};

UENUM(BlueprintType)
enum EDAMAGE_STATUS : uint8 
{
	DS_DESTROYED UMETA(DisplayName = "Damage - Destroyed"),
	DS_CRITICAL UMETA(DisplayName = "Damage - Critical"),
	DS_DEGRADED UMETA(DisplayName = "Damage - Degraded"),
	DS_NOMINAL UMETA(DisplayName = "Damage - Nominal"),
	DS_REPLACE UMETA(DisplayName = "Damage - Replace"),
	DS_REPAIR UMETA(DisplayName = "Damage - Repair"),
};

UENUM(BlueprintType)
enum EDAMAGE_TYPE : uint8 
{
	DAMAGE_NONE, 
	DAMAGE_EFFICIENCY = 0x01,
	DAMAGE_SAFETY = 0x02,
	DAMAGE_STABILITY = 0x04
};

UENUM()
enum ECOMMAND_MODE : uint8 {
	MODE_ORDERS UMETA(DisplayName = "Command - Orders"),
	MODE_THEATER UMETA(DisplayName = "Command - Theater"),
	MODE_FORCES UMETA(DisplayName = "Command - Forces"),
	MODE_INTEL UMETA(DisplayName = "Command - Intel"),
	MODE_MISSIONS UMETA(DisplayName = "Command - Missions"),
	NUM_MODES 
};


UENUM(BlueprintType)
enum class EPlanetType : uint8
{
	Unknown   UMETA(DisplayName = "Unknown"),
	Terran    UMETA(DisplayName = "Terran"),
	Ice       UMETA(DisplayName = "Ice"),
	Volcanic  UMETA(DisplayName = "Volcanic"),
	Barren    UMETA(DisplayName = "Barren"),
	GasGiant  UMETA(DisplayName = "Gas Giant")
};

UENUM()
enum ECombatActionType : uint8
{
	NO_ACTION				UMETA(DisplayName = "No Action"),
	STRATEGIC_DIRECTIVE		UMETA(DisplayName = "Strategic Directive"),
	ZONE_ASSIGNMENT			UMETA(DisplayName = "Zone Assignment"),
	SYSTEM_ASSIGNMENT		UMETA(DisplayName = "System Assignment"),
	MISSION_TEMPLATE		UMETA(DisplayName = "Mission Template"),
	COMBAT_EVENT			UMETA(DisplayName = "Combat Event0"),
	INTEL_EVENT				UMETA(DisplayName = "Intel Event"),
	CAMPAIGN_SITUATION		UMETA(DisplayName = "Campaign Situation"),
	CAMPAIGN_ORDERS			UMETA(DisplayName = "Campaign Orders"),
};

UENUM()
enum ECombatActionStatus : uint8
{
	UNKNOWN					UMETA(DisplayName = "Unknown"),
	PENDING					UMETA(DisplayName = "Pending"),
	ACTIVE					UMETA(DisplayName = "Active"),
	SKIPPED					UMETA(DisplayName = "Skipped"),
	FAILED					UMETA(DisplayName = "Failed"),
	COMPLETE				UMETA(DisplayName = "Complete"),
	INCOMPLETE				UMETA(DisplayName = "Incomplete"),
};

UENUM(BlueprintType)
enum class EMissionDisplayType : uint8
{
	PlayerMission,
	StoryOnly,
	CutsceneOnly,
	Hidden
};

UENUM(BlueprintType)
enum class ESimObject : uint8
{
	NONE			UMETA(DisplayName = "None"),

	SHIP = 100		UMETA(DisplayName = "Ship"),
	SHOT			UMETA(DisplayName = "Shot"),
	DRONE			UMETA(DisplayName = "Drone"),
	EXPLOSION		UMETA(DisplayName = "Explosion"),
	DEBRIS		    UMETA(DisplayName = "Debris"),
	ASTEROID		UMETA(DisplayName = "Asteroid"),
	SIM_TERRAIN    UMETA(DisplayName = "Terrain"),
	SIM_PLANET     UMETA(DisplayName = "Planet"),
	SIM_STAR       UMETA(DisplayName = "Star"),
	SIM_STATION    UMETA(DisplayName = "Station"),
	SIM_SATELLITE  UMETA(DisplayName = "Satellite"),
	SIM_NAVPOINT   UMETA(DisplayName = "NavPoint"),
	SIM_PROBE      UMETA(DisplayName = "Probe"),
	SIM_SENSOR     UMETA(DisplayName = "Sensor"),
	SIM_STRUCTURE  UMETA(DisplayName = "Structure"),
	SIM_EFFECT     UMETA(DisplayName = "Effect"),
	SIM_WRECK      UMETA(DisplayName = "Wreck")
};

UENUM()
enum class EIntel : uint8 {
	UNKNOWN		UMETA(DisplayName = "Unknown"), // This status should notxexist in game
	RESERVE		UMETA(DisplayName = "Reserve"), // out-system reserve: this group is notxeven here
	SECRET		UMETA(DisplayName = "Secret"),   // enemy is completely unaware of this group
	KNOWN		UMETA(DisplayName = "Known"),    // enemy knows this group is in the system
	LOCATED		UMETA(DisplayName = "Located"),  // enemy has located at least the lead ship
	TRACKED		UMETA(DisplayName = "Tracked"),  // enemy is tracking all elements
	ACTIVE		UMETA(DisplayName = "Active"),   // enemy is Intel Tracking is Active
};

UENUM(BlueprintType)
enum class EObjectiveArrivalType : uint8
{
	Dock       UMETA(DisplayName = "Dock"),
	Farcaster  UMETA(DisplayName = "Farcaster"),
	Patrol     UMETA(DisplayName = "Patrol"),
	Formation  UMETA(DisplayName = "Formation"),
	Generic    UMETA(DisplayName = "Generic")
};

/*
========================================================================
OBJECTIVE ARRIVAL SETTINGS
========================================================================
*/
UENUM()
enum class ECombatEventType : uint8
{
	NONE			UMETA(DisplayName = "None"),
	ATTACK			UMETA(DisplayName = "Attack"),
	DEFEND			UMETA(DisplayName = "Defend"),
	MOVE_TO			UMETA(DisplayName = "Move to"),
	CAPTURE			UMETA(DisplayName = "Capture"),
	STRATEGY		UMETA(DisplayName = "Strategy"),
	CAMPAIGN_START	UMETA(DisplayName = "Campaign Start"),
	STORY			UMETA(DisplayName = "Story"),
	CAMPAIGN_END	UMETA(DisplayName = "Campaign End"),
	CAMPAIGN_FAIL	UMETA(DisplayName = "Campaign Fail"),
};

UENUM()
enum class ECombatEventSource : uint8
{
	NONE			UMETA(DisplayName = "NONE"),
	FORCOM			UMETA(DisplayName = "FORCOM"),
	TACNET			UMETA(DisplayName = "TACNET"),
	INTEL			UMETA(DisplayName = "Intel"),
	MAIL			UMETA(DisplayName = "Mail"),
	NEWS			UMETA(DisplayName = "News"),
};

UENUM()
enum class MISSIONEVENT_TYPE : uint8
{
	MESSAGE			UMETA(DisplayName = "Message"),
	OBJECTIVE		UMETA(DisplayName = "Objective"),
	INSTRUCTION		UMETA(DisplayName = "Instruction"),
	IFF				UMETA(DisplayName = "IFF"),
	DAMAGE			UMETA(DisplayName = "Damage"), 
	JUMP			UMETA(DisplayName = "Jump"),
	HOLD			UMETA(DisplayName = "Hold"),
	SKIP			UMETA(DisplayName = "Skip"),
	END_MISSION		UMETA(DisplayName = "End Mission"),
	BEGIN_SCENE		UMETA(DisplayName = "Begin Scene"),
	CAMERA			UMETA(DisplayName = "Camera"),
	VOLUME			UMETA(DisplayName = "Volume"),
	DISPLAY			UMETA(DisplayName = "Display"),
	FIRE_WEAPON		UMETA(DisplayName = "Fire Weapon"),
	END_SCENE		UMETA(DisplayName = "End Scene"),
	SPAWN			UMETA(DisplayName = "Spawn"),
	NUM_EVENTS
};

UENUM()
enum class MISSIONEVENT_STATUS : uint8
{
	PENDING			UMETA(DisplayName = "Pending"), 
	ACTIVE			UMETA(DisplayName = "Active"),
	COMPLETE		UMETA(DisplayName = "Complete"),
	SKIPPED			UMETA(DisplayName = "Skipped"),
};

UENUM()
enum class MISSIONEVENT_TRIGGER : uint8
{
	TRIGGER_TIME		UMETA(DisplayName = "Trigger Time"),
	TRIGGER_DAMAGE		UMETA(DisplayName = "Trigger Damage"),
	TRIGGER_DESTROYED	UMETA(DisplayName = "Trigger Destroyed"),
	TRIGGER_JUMP		UMETA(DisplayName = "Trigger Jump"),
	TRIGGER_LAUNCH		UMETA(DisplayName = "Trigger Launch"),
	TRIGGER_DOCK		UMETA(DisplayName = "Trigger Dock"),
	TRIGGER_NAVPT		UMETA(DisplayName = "Trigger Navpoint"),
	TRIGGER_EVENT		UMETA(DisplayName = "Trigger Event"),
	TRIGGER_SKIPPED		UMETA(DisplayName = "Trigger Skipped"),
	TRIGGER_TARGET		UMETA(DisplayName = "Trigger Target"),
	TRIGGER_SHIPS_LEFT	UMETA(DisplayName = "Trigger Ships Left"),
	TRIGGER_DETECT		UMETA(DisplayName = "Trigger Detect"),
	TRIGGER_RANGE		UMETA(DisplayName = "Trigger Range"),
	TRIGGER_EVENT_ALL	UMETA(DisplayName = "Trigger Event All"),
	TRIGGER_EVENT_ANY	UMETA(DisplayName = "Trigger Event Any"),
	TRIGGER_CONFIRMED_FIX UMETA(DisplayName = "Trigger Confirmed Fix"),
	TRIGGER_FACING_DOWN UMETA(DisplayName = "Trigger Facing Down"),
	TRIGGER_SYSTEM_DISABLED UMETA(DisplayName = "Trigger System Disabled"),
	NUM_TRIGGERS
};

UENUM()
enum class ECOMBATGROUP_TYPE : uint8 
{
	NONE, 
	FORCE				UMETA(DisplayName = "Force"), // Commander In Chief
	WING				UMETA(DisplayName = "Tactical Fighter Wing"), // Air Force
	INTERCEPT_SQUADRON  UMETA(DisplayName = "Intercept Squadron"), // a2a fighter
	FIGHTER_SQUADRON	UMETA(DisplayName = "Fighter Squadron"),   // multi-role fighter
	ATTACK_SQUADRON		UMETA(DisplayName = "Attack Squadron"),    // strike / attack
	LCA_SQUADRON		UMETA(DisplayName = "LCA Squadron"),       // landing craft
	FLEET				UMETA(DisplayName = "Fleet"),		       // Navy
	DESTROYER_SQUADRON	UMETA(DisplayName = "DESRON"),			   // destroyer
	BATTLE_GROUP		UMETA(DisplayName = "BG"),                 // heavy cruiser(s)
	CARRIER_GROUP		UMETA(DisplayName = "CVBG"),       	       // fleet carrier
	BATTALION			UMETA(DisplayName = "Battalion"),		   // Army
	MINEFIELD			UMETA(DisplayName = "Minefield"),
	BATTERY				UMETA(DisplayName = "Battery"), 
	MISSILE				UMETA(DisplayName = "Missile"),
	STATION				UMETA(DisplayName = "Station"),            // orbital station
	STARBASE			UMETA(DisplayName = "Starbase"),           // planet-side base
	C3I					UMETA(DisplayName = "C3I"),                // Command, Control, Communications, Intelligence
	COMM_RELAY			UMETA(DisplayName = "Comm Relay"),
	EARLY_WARNING		UMETA(DisplayName = "Early Warning"), 
	FWD_CONTROL_CTR		UMETA(DisplayName = "Forward Control Center"), 
	ECM					UMETA(DisplayName = "ECM"),
	SUPPORT				UMETA(DisplayName = "Support"), 
	COURIER				UMETA(DisplayName = "Courier"), 
	MEDICAL				UMETA(DisplayName = "Medical"), 
	SUPPLY				UMETA(DisplayName = "Supply"), 
	REPAIR				UMETA(DisplayName = "Repair"), 
	CIVILIAN			UMETA(DisplayName = "Civilian"),     // root for civilian groups
	WAR_PRODUCTION		UMETA(DisplayName = "War Production"), 
	FACTORY				UMETA(DisplayName = "Factory"), 
	REFINERY			UMETA(DisplayName = "Refinery"),
	RESOURCE			UMETA(DisplayName = "Resource"), 
	INFRASTRUCTURE		UMETA(DisplayName = "Infrastructure"), 
	TRANSPORT			UMETA(DisplayName = "Transport"), 
	NETWORK				UMETA(DisplayName = "Network"), 
	HABITAT				UMETA(DisplayName = "Habitat"), 
	STORAGE				UMETA(DisplayName = "Storage"), 
	NON_COM				UMETA(DisplayName = "Non-Com"),       // other civilian traffic
	FREIGHT				UMETA(DisplayName = "Freight"), 
	PASSENGER			UMETA(DisplayName = "Passenger"), 
	PRIVATE				UMETA(DisplayName = "Private"),
	UNKNOWN				UMETA(DisplayName = "Unknown"),
};

UENUM(BlueprintType)
enum class EFreighterLoadStatus : uint8
{
    Unknown,
    Empty,
    Loaded, // Manifest is present, but its units cannot be compared with capacity.
    PartiallyLoaded,
    Full
};

UENUM(BlueprintType)
enum class ECOMBATUNIT_TYPE : uint8 
{
	NONE				UMETA(DisplayName = "None"),
	FIGHTER				UMETA(DisplayName = "Fighter"),
	ATTACK				UMETA(DisplayName = "Attack"),
	INTERCEPT			UMETA(DisplayName = "Interceptor"),
	LCA					UMETA(DisplayName = "Landing Craft"),
	CRUISER				UMETA(DisplayName = "Cruiser"),
	DESTROYER			UMETA(DisplayName = "Destroyer"),
	FRIGATE				UMETA(DisplayName = "Frigate"),
	CARRIER				UMETA(DisplayName = "Carrier"),
	MINE				UMETA(DisplayName = "Mine"),
	BATTERY				UMETA(DisplayName = "Battery"),
	STATION				UMETA(DisplayName = "Station"),
	STARBASE			UMETA(DisplayName = "Starbase"),
	TRANSPORT			UMETA(DisplayName = "Transport"),
};

UENUM(BlueprintType)
enum class EGroupType : uint8 {
    Force,
    Fleet,
    CarrierGroup,
    BattleGroup,
    DestroyerSquadron,
    Wing,
    InterceptSquadron,
    FighterSquadron,
    AttackSquadron,
    LcaSquadron,
    Unknown
};

UENUM(BlueprintType)
enum EHUDModes : uint8
{
	HUD_MODE_OFF UMETA(DisplayName = "HUDMode Off"),
	HUD_MODE_TAC UMETA(DisplayName = "HUDMode Tactical"),
	HUD_MODE_NAV UMETA(DisplayName = "HUDMode Navigation"), 
	HUD_MODE_ILS UMETA(DisplayName = "HUDMode ILS")
};

UENUM(BlueprintType)
enum class ESPECTRAL_CLASS : uint8 
{
	O UMETA(DisplayName = "O Class Star"),
	B UMETA(DisplayName = "B Class Star"),
	A UMETA(DisplayName = "A Class Star"),
	F UMETA(DisplayName = "F Class Star"),
	G UMETA(DisplayName = "G Class Star"),
	K UMETA(DisplayName = "K Class Star"),
	M UMETA(DisplayName = "M Class Star"),
	R UMETA(DisplayName = "R Class Star"),
	N UMETA(DisplayName = "N Class Star"),
	S UMETA(DisplayName = "S Class Star"),
	BLACK_HOLE UMETA(DisplayName = "Black Hole"),
	WHITE_DWARF UMETA(DisplayName = "White Dwarf"),
	RED_GIANT UMETA(DisplayName = "Red Giant"),
	UNKNOWN UMETA(DisplayName = "Unknown"),
};

UENUM(BlueprintType)
enum class ESTAR_SIZE : uint8
{
	Ia UMETA(DisplayName = "Ia"),
	Ib UMETA(DisplayName = "Ib"),
	II UMETA(DisplayName = "II"),
	III UMETA(DisplayName = "III"),
	IV UMETA(DisplayName = "IV"),
	V UMETA(DisplayName = "V"),
	VI UMETA(DisplayName = "VI"),
	VII UMETA(DisplayName = "VII"),
};

UENUM(BlueprintType)
enum class EEMPIRE_NAME : uint8
{
	Terellian	UMETA(DisplayName = "Terellian Alliance"),
	Marakan		UMETA(DisplayName = "Marakan Hegemony"),
	Independent UMETA(DisplayName = "Independent Systems"),
	Dantari		UMETA(DisplayName = "Dantari Separatists"),
	Zolon		UMETA(DisplayName = "Zolon Empire"),
	Other		UMETA(DisplayName = "Other"),
	Pirate		UMETA(DisplayName = "Brotherhood of Iron"),
	Neutral     UMETA(DisplayName = "Neutral"),
	Unknown     UMETA(DisplayName = "Unknown"),
	Silessian   UMETA(DisplayName = "Silessian Confederacy"),
	Solus		UMETA(DisplayName = "Independent System of Solus"),
	Haiche		UMETA(DisplayName = "Haiche Protectorate"),
	NONE		UMETA(DisplayName = "Show All"),
};

UENUM(BlueprintType)
enum EWEATHER_STATE : uint8 
{
	CLEAR UMETA(DisplayName = "Clear"), 
	HIGH_CLOUDS UMETA(DisplayName = "High Clouds"), 
	MODERATE_CLOUDS UMETA(DisplayName = "Moderate Clouds"), 
	OVERCAST UMETA(DisplayName = "Overcast"), 
	FOG UMETA(DisplayName = "Fog"), 
	STORM UMETA(DisplayName = "Storm"), 
	NUM_STATES
};

UENUM(BlueprintType)
enum EOrbitalType : uint8 
{ 
	NOTHING			UMETA(DisplayName = "None"),
	STAR			UMETA(DisplayName = "Star"),
	PLANET			UMETA(DisplayName = "Planet"),
	MOON			UMETA(DisplayName = "Moon"),
	JUMPGATE		UMETA(DisplayName = "JumpGate"),
	REGION			UMETA(DisplayName = "Region"),
	STATION			UMETA(DisplayName = "Station"),
	TERRAIN			UMETA(DisplayName = "Terrain")
};

UENUM()
enum class CLASSIFICATION : uint32
{
	EMPTY					UMETA(DisplayName = "None"),

	DRONE = 0x0001			UMETA(DisplayName = "Drone"),
	FIGHTER = 0x0002		UMETA(DisplayName = "Fighter"),
	ATTACK = 0x0004			UMETA(DisplayName = "Attack"),
	LCA = 0x0008			UMETA(DisplayName = "Landing Craft"),

	COURIER = 0x0010		UMETA(DisplayName = "Courier"),
	CARGO = 0x0020			UMETA(DisplayName = "Cargo"),

	CORVETTE = 0x0040      UMETA(DisplayName = "Corvette"),
	FREIGHTER = 0x0080      UMETA(DisplayName = "Freighter"),
	FRIGATE = 0x0100      UMETA(DisplayName = "Frigate"),
	DESTROYER = 0x0200      UMETA(DisplayName = "Destroyer"),
	CRUISER = 0x0400      UMETA(DisplayName = "Cruiser"),
	BATTLESHIP = 0x0800      UMETA(DisplayName = "Battleship"),
	CARRIER = 0x1000      UMETA(DisplayName = "Carrier"),
	DREADNAUGHT = 0x2000      UMETA(DisplayName = "Dreadnaught"),

	STATION = 0x4000      UMETA(DisplayName = "Station"),
	FARCASTER = 0x8000      UMETA(DisplayName = "Farcaster"),

	MINE = 0x00010000  UMETA(DisplayName = "Mine"),
	COMSAT = 0x00020000  UMETA(DisplayName = "Comsat"),
	DEFSAT = 0x00040000  UMETA(DisplayName = "Defense Satellite"),
	SWACS = 0x00080000  UMETA(DisplayName = "SWACS"),

	BUILDING = 0x00100000  UMETA(DisplayName = "Building"),
	FACTORY = 0x00200000  UMETA(DisplayName = "Factory"),
	SAM = 0x00400000  UMETA(DisplayName = "SAM Site"),
	EWR = 0x00800000  UMETA(DisplayName = "Early Warning Radar"),
	C3I = 0x01000000  UMETA(DisplayName = "C3I"),
	STARBASE = 0x02000000  UMETA(DisplayName = "Starbase"),

	DROPSHIPS = 0x0000000f  UMETA(Hidden),
	STARSHIPS = 0x0000fff0  UMETA(Hidden),
	SPACE_UNITS = 0x000f0000  UMETA(Hidden),
	GROUND_UNITS = 0xfff00000  UMETA(Hidden)
};

UENUM(BlueprintType)
enum EControlType : uint8
{ 
	WINDEF_LABEL,
	WINDEF_BUTTON,
	WINDEF_COMBO,
	WINDEF_EDIT,
	WINDEF_IMAGE,
	WINDEF_SLIDER,
	WINDEF_LIST,
	WINDEF_RICH,
};

UENUM(BlueprintType)
enum class ESimEvent : uint8
{
	LAUNCH			UMETA(DisplayName = "Launch"),
	DOCK			UMETA(DisplayName = "Dock"),
	LAND			UMETA(DisplayName = "Land"),
	EJECT			UMETA(DisplayName = "Eject"),
	CRASH			UMETA(DisplayName = "Crash"),
	COLLIDE		UMETA(DisplayName = "Collide"),
	DESTROYED		UMETA(DisplayName = "Destroyed"),

	MAKE_ORBIT		UMETA(DisplayName = "Make Orbit"),
	BREAK_ORBIT	UMETA(DisplayName = "Break Orbit"),
	QUANTUM_JUMP	UMETA(DisplayName = "Quantum Jump"),

	LAUNCH_SHIP	UMETA(DisplayName = "Launch Ship"),
	RECOVER_SHIP	UMETA(DisplayName = "Recover Ship"),

	FIRE_GUNS		UMETA(DisplayName = "Fire Guns"),
	FIRE_MISSILE	UMETA(DisplayName = "Fire Missile"),
	DROP_DECOY		UMETA(DisplayName = "Drop Decoy"),

	GUNS_KILL		UMETA(DisplayName = "Guns Kill"),
	MISSILE_KILL	UMETA(DisplayName = "Missile Kill"),

	LAUNCH_PROBE	UMETA(DisplayName = "Launch Probe"),
	SCAN_TARGET	UMETA(DisplayName = "Scan Target"),
    POINT_DEFENCE UMETA(DisplayName = "Point defence")
};

UENUM(BlueprintType)
enum class EInstructionAction : uint8
{
	None            UMETA(DisplayName = "None"),

	Target          UMETA(DisplayName = "Target"),
	Approach        UMETA(DisplayName = "Approach"),
	StopAt          UMETA(DisplayName = "Stop At"),

	Dock            UMETA(DisplayName = "Dock"),
	Farcast         UMETA(DisplayName = "Farcast"),
	Hold            UMETA(DisplayName = "Hold"),

	Escort          UMETA(DisplayName = "Escort"),
	Patrol          UMETA(DisplayName = "Patrol"),
	Defend          UMETA(DisplayName = "Defend")
};

UENUM(BlueprintType)
enum class EMissionType : uint8
{
	PATROL			UMETA(DisplayName = "Patrol"),
	SWEEP			UMETA(DisplayName = "Sweep"),
	INTERCEPT		UMETA(DisplayName = "Sweep"),
	AIR_PATROL		UMETA(DisplayName = "Air Patrol"), 
	AIR_SWEEP		UMETA(DisplayName = "Air Sweep"),
	AIR_INTERCEPT	UMETA(DisplayName = "Air Intercept"),
	STRIKE			UMETA(DisplayName = "Ground Attack"),      // ground attack
	ASSAULT			UMETA(DisplayName = "Assault"),		       // starship attack
	DEFEND			UMETA(DisplayName = "Defend"),
	ESCORT			UMETA(DisplayName = "Escort"),
	ESCORT_FREIGHT	UMETA(DisplayName = "Escort Freight"),
	ESCORT_SHUTTLE	UMETA(DisplayName = "Escort Shuttle"),
	ESCORT_STRIKE	UMETA(DisplayName = "Escort Strike"),
	INTEL			UMETA(DisplayName = "Intel"),
	SCOUT			UMETA(DisplayName = "Scout"), 
	RECON			UMETA(DisplayName = "Recon"),
	BLOCKADE		UMETA(DisplayName = "Blockade"),
	FLEET			UMETA(DisplayName = "Fleet"),
	BOMBARDMENT		UMETA(DisplayName = "Bombardment"),
	FLIGHT_OPS		UMETA(DisplayName = "Flight Ops"),
	TRANSPORT		UMETA(DisplayName = "Transport"),
	CARGO			UMETA(DisplayName = "Cargo"),
	TRAINING		UMETA(DisplayName = "Training"), 
	OTHER			UMETA(DisplayName = "Other"),
	UNKNOWN			UMETA(DisplayName = "Unknown"),
};

UENUM(BlueprintType)
enum class EMISSIONFIGHTER : uint8
{
	FIGHTER			UMETA(DisplayName = "Fighter"),
	INTERCEPT		UMETA(DisplayName = "Intercept"),
	ATTACK			UMETA(DisplayName = "Attack"),
	LANDING		    UMETA(DisplayName = "Landing"),
};

UENUM()
enum class SYSTEM_CATEGORY : uint8 {
	MISC_SYSTEM		UMETA(DisplayName = "Miscellaneous"), 
	DRIVE			UMETA(DisplayName = "Drive"), 
	WEAPON			UMETA(DisplayName = "Weapon"),
	SHIELD			UMETA(DisplayName = "Shield"),
	SENSOR			UMETA(DisplayName = "Sensor"),
	COMPUTER		UMETA(DisplayName = "Computer"),
	POWER_SOURCE	UMETA(DisplayName = "Power Source"),
	FLIGHT_DECK		UMETA(DisplayName = "Flight Deck"),
	FARCASTER		UMETA(DisplayName = "Farcaster"),
};

UENUM()
enum class SYSTEM_STATUS : uint8 {
	DESTROYED		UMETA(DisplayName = "Destroyed"),
	CRITICAL		UMETA(DisplayName = "Critical"),
	DEGRADED		UMETA(DisplayName = "Degraded"),
	NOMINAL			UMETA(DisplayName = "Nominal"),
	REPAIR			UMETA(DisplayName = "Repair"),
	REPLACE			UMETA(DisplayName = "Replace"),
	MAINT			UMETA(DisplayName = "Maintanence"),
	UNKNOWN			UMETA(DisplayName = "Unknown"),
};

UENUM()
enum class SYSTEM_POWER_FLAGS : uint8 {
	POWER_OFF		UMETA(DisplayName = "Power off"),
	POWER_WATTS		UMETA(DisplayName = "Power watts"),
	POWER_CRITICAL	UMETA(DisplayName = "Power critical"),
};

UENUM()
enum class EFadeState : uint8
{
	StateStart,
	State2,
	StateIn,
	StateHold,
	StateOut,
	StateDone
};

UENUM(BlueprintType)
enum class EMFDMode : uint8
{
	OFF			UMETA(DisplayName = "MFD Mode Off"),
	GAME		UMETA(DisplayName = "HUD Mode Game"),
	SHIP		UMETA(DisplayName = "HUD Mode Ship"),
	FOV			UMETA(DisplayName = "HUD Mode FOV"),
	HSD			UMETA(DisplayName = "HUD Mode HSD"),
	RADAR3D		UMETA(DisplayName = "HUD Mode Radar"),
};

UENUM()
enum class EHUDMode : uint8
{
	Off			UMETA(DisplayName = "HUD Mode Off"),
	Tactical	UMETA(DisplayName = "HUD Mode Tactical"),
	Navigation	UMETA(DisplayName = "HUD Mode Navigation"),
	ILS			UMETA(DisplayName = "HUD Mode ILS"),
};

UENUM()
enum class LIGHTTYPE : uint32 
{
	NONE,
	POINT,
	SPOT,
	DIRECTIONAL,
	LIGHT_FORCE_DWORD = 0x7fffffff
};

UENUM(BlueprintType)
enum class EInstruction : uint8
{
	//-------------------------------------------------------------
	// None
	//-------------------------------------------------------------

	None            UMETA(DisplayName = "None"),

	//-------------------------------------------------------------
	// Navigation / movement
	//-------------------------------------------------------------

	Vector          UMETA(DisplayName = "Vector"),
	Approach        UMETA(DisplayName = "Approach"),
	StopAt          UMETA(DisplayName = "Stop At"),
	Hold            UMETA(DisplayName = "Hold"),

	Launch          UMETA(DisplayName = "Launch"),
	Dock            UMETA(DisplayName = "Dock"),
	RTB             UMETA(DisplayName = "Return To Base"),

	Farcast         UMETA(DisplayName = "Farcast"),
	Quantum         UMETA(DisplayName = "Quantum"),

	//-------------------------------------------------------------
	// Formation / tactical movement
	//-------------------------------------------------------------

	Defend          UMETA(DisplayName = "Defend"),
	Escort          UMETA(DisplayName = "Escort"),
	Patrol          UMETA(DisplayName = "Patrol"),

	//-------------------------------------------------------------
	// Combat
	//-------------------------------------------------------------

	Target          UMETA(DisplayName = "Target"),
	Sweep           UMETA(DisplayName = "Sweep"),
	Intercept       UMETA(DisplayName = "Intercept"),
	Strike          UMETA(DisplayName = "Strike"),
	Assault         UMETA(DisplayName = "Assault"),
	Recon           UMETA(DisplayName = "Recon"),

	//-------------------------------------------------------------
	// Logistics
	//-------------------------------------------------------------

	Recall          UMETA(DisplayName = "Recall"),
	Deploy          UMETA(DisplayName = "Deploy"),

	//-------------------------------------------------------------
	// Count
	//-------------------------------------------------------------

	NumActions      UMETA(DisplayName = "Num Actions")
};

UENUM()
enum class INSTRUCTION_STATUS : uint8
{
	NONE			UMETA(DisplayName = "None"),
	PENDING			UMETA(DisplayName = "Pending"),
	ACTIVE			UMETA(DisplayName = "Active"),
	SKIPPED			UMETA(DisplayName = "Skipped"),
	ABORTED			UMETA(DisplayName = "Aborted"),
	FAILED			UMETA(DisplayName = "Failed"),
	COMPLETE		UMETA(DisplayName = "Complete"),

	NUM_STATUS
};

UENUM()
enum class INSTRUCTION_FORMATION : uint8
{
	NONE			UMETA(DisplayName = "None"),
	DIAMOND			UMETA(DisplayName = "Diamond"),
	SPREAD			UMETA(DisplayName = "Spread"),
	BOX				UMETA(DisplayName = "Box"),
	TRAIL			UMETA(DisplayName = "Trail"),

	NUM_FORMATIONS
};

UENUM()
enum class INSTRUCTION_PRIORITY : uint8
{
	NONE,
	PRIMARY,
	SECONDARY,
	BONUS
};

UENUM()
enum class WeaponsOrders : uint8 
{
	MANUAL				UMETA(DisplayName = "Manual"),
	AUTO				UMETA(DisplayName = "Automatic"), 
	POINT_DEFENSE		UMETA(DisplayName = "Point Defense"),
};

UENUM()
enum class WeaponsControl : uint8 
{
	SINGLE_FIRE			UMETA(DisplayName = "Single Fire"),
	RIPPLE_FIRE			UMETA(DisplayName = "Ripple Fire"),
	SALVO_FIRE			UMETA(DisplayName = "Salvo Fire"),
};

UENUM()
enum class WeaponsSweep : uint8 
{
	SWEEP_NONE			UMETA(DisplayName = "Sweep None"),
	SWEEP_TIGHT			UMETA(DisplayName = "Sweep Tight"),
	SWEEP_WIDE			UMETA(DisplayName = "Sweep Wide"),
};

UENUM(BlueprintType)
enum class RadioMessageAction : uint8
{
	NONE            UMETA(DisplayName = "None"),

	//-------------------------------------------------------------
	// Mission / navigation
	//-------------------------------------------------------------

	DOCK_WITH       UMETA(DisplayName = "Dock With"),
	RTB             UMETA(DisplayName = "Return To Base"),
	QUANTUM_TO      UMETA(DisplayName = "Quantum To"),
	FARCAST_TO      UMETA(DisplayName = "Farcast To"),

	//-------------------------------------------------------------
	// Protocol
	//-------------------------------------------------------------

	ACK             UMETA(DisplayName = "Acknowledge"),
	NACK            UMETA(DisplayName = "Negative Acknowledge"),

	//-------------------------------------------------------------
	// Target management
	//-------------------------------------------------------------

	ATTACK          UMETA(DisplayName = "Attack"),
	ESCORT          UMETA(DisplayName = "Escort"),
	BRACKET         UMETA(DisplayName = "Bracket"),
	IDENTIFY        UMETA(DisplayName = "Identify"),

	//-------------------------------------------------------------
	// Combat management
	//-------------------------------------------------------------

	COVER_ME        UMETA(DisplayName = "Cover Me"),
	WEP_FREE        UMETA(DisplayName = "Weapons Free"),
	WEP_HOLD        UMETA(DisplayName = "Weapons Hold"),
	FORM_UP         UMETA(DisplayName = "Form Up"),
	SAY_POSITION    UMETA(DisplayName = "Say Position"),

	//-------------------------------------------------------------
	// Sensor management
	//-------------------------------------------------------------

	LAUNCH_PROBE    UMETA(DisplayName = "Launch Probe"),
	GO_EMCON1       UMETA(DisplayName = "EMCON 1"),
	GO_EMCON2       UMETA(DisplayName = "EMCON 2"),
	GO_EMCON3       UMETA(DisplayName = "EMCON 3"),

	//-------------------------------------------------------------
	// Formation management
	//-------------------------------------------------------------

	GO_DIAMOND      UMETA(DisplayName = "Go Diamond"),
	GO_SPREAD       UMETA(DisplayName = "Go Spread"),
	GO_BOX          UMETA(DisplayName = "Go Box"),
	GO_TRAIL        UMETA(DisplayName = "Go Trail"),

	//-------------------------------------------------------------
	// Mission management
	//-------------------------------------------------------------

	MOVE_PATROL     UMETA(DisplayName = "Move Patrol"),
	SKIP_NAVPOINT   UMETA(DisplayName = "Skip Navpoint"),
	RESUME_MISSION  UMETA(DisplayName = "Resume Mission"),

	//-------------------------------------------------------------
	// Combat announcements
	//-------------------------------------------------------------

	CALL_ENGAGING   UMETA(DisplayName = "Call Engaging"),

	FOX_1           UMETA(DisplayName = "Fox 1"),
	FOX_2           UMETA(DisplayName = "Fox 2"),
	FOX_3           UMETA(DisplayName = "Fox 3"),

	SPLASH_1        UMETA(DisplayName = "Splash 1"),
	SPLASH_2        UMETA(DisplayName = "Splash 2"),
	SPLASH_3        UMETA(DisplayName = "Splash 3"),
	SPLASH_4        UMETA(DisplayName = "Splash 4"),
	SPLASH_5        UMETA(DisplayName = "Target Destroyed"),
	SPLASH_6        UMETA(DisplayName = "Enemy Destroyed"),
	SPLASH_7        UMETA(DisplayName = "Confirmed Kill"),

	DISTRESS        UMETA(DisplayName = "Distress"),

	BREAK_ORBIT     UMETA(DisplayName = "Break Orbit"),
	MAKE_ORBIT      UMETA(DisplayName = "Make Orbit"),

	QUANTUM_JUMP    UMETA(DisplayName = "Quantum Jump"),

	//-------------------------------------------------------------
	// Friendly fire
	//-------------------------------------------------------------

	WARN_ACCIDENT   UMETA(DisplayName = "Warn Accident"),
	WARN_TARGETED   UMETA(DisplayName = "Warn Targeted"),
	DECLARE_ROGUE   UMETA(DisplayName = "Declare Rogue"),

	//-------------------------------------------------------------
	// Support
	//-------------------------------------------------------------

	PICTURE         UMETA(DisplayName = "Picture"),
	REQUEST_PICTURE UMETA(DisplayName = "Request Picture"),
	REQUEST_SUPPORT UMETA(DisplayName = "Request Support"),

	//-------------------------------------------------------------
	// Traffic control
	//-------------------------------------------------------------

	CALL_INBOUND    UMETA(DisplayName = "Call Inbound"),
	CALL_APPROACH   UMETA(DisplayName = "Call Approach"),
	CALL_CLEARANCE  UMETA(DisplayName = "Call Clearance"),
	CALL_FINALS     UMETA(DisplayName = "Call Finals"),
	CALL_WAVE_OFF   UMETA(DisplayName = "Call Wave Off"),

	//-------------------------------------------------------------
	// Count
	//-------------------------------------------------------------

	REQUEST_LANDING_CLEARANCE UMETA(DisplayName = "Request Landing Clearance"),

	NUM_ACTIONS     UMETA(DisplayName = "Num Actions")
};

UENUM()
enum class TacticalViewMenu : uint32 {
	FORWARD = 1000,
	CHASE,
	PADLOCK,
	ORBIT,
	NAV,
	WEP,
	ENG,
	FLT,
	INS,
	CMD, 
	QUANTUM = 2000,
	FARCAST = 2001
};

UENUM()
enum class MusicMode : uint8
{
	NONE,

	// menu modes:
	MENU,
	INTRO,
	BRIEFING,
	DEBRIEFING,
	PROMOTION,
	VICTORY,
	DEFEAT,
	CREDITS,

	// in game modes:
	FLIGHT,
	COMBAT,
	LAUNCH,
	RECOVERY,

	// special modes:
	SHUTDOWN
};

UENUM()
enum class MuisicTransition : uint8
{
	CUT,
	FADE_OUT,
	FADE_IN,
	FADE_BOTH,
	CROSS_FADE
};

/*static enum ETXT : int32
{
	MAX_CONTACT = 50,

	TXT_CAUTION_TXT = 0,
	TXT_LAST_CAUTION = 23,
	TXT_CAM_ANGLE,
	TXT_CAM_MODE,
	TXT_PAUSED,
	TXT_GEAR_DOWN,

	TXT_HUD_MODE,
	TXT_PRIMARY_WEP,
	TXT_SECONDARY_WEP,
	TXT_DECOY,
	TXT_SHIELD,
	TXT_AUTO,
	TXT_SHOOT,
	TXT_NAV_INDEX,
	TXT_NAV_ACTION,
	TXT_NAV_FORMATION,
	TXT_NAV_SPEED,
	TXT_NAV_ETR,
	TXT_NAV_HOLD,

	TXT_SPEED,
	TXT_RANGE,
	TXT_CLOSING_SPEED,
	TXT_THREAT_WARN,
	TXT_COMPASS,
	TXT_HEADING,
	TXT_PITCH,
	TXT_ALTITUDE,
	TXT_GFORCE,
	TXT_MISSILE_T1,
	TXT_MISSILE_T2,
	TXT_ICON_SHIP_TYPE,
	TXT_ICON_TARGET_TYPE,
	TXT_TARGET_NAME,
	TXT_TARGET_DESIGN,
	TXT_TARGET_SHIELD,
	TXT_TARGET_HULL,
	TXT_TARGET_SUB,
	TXT_TARGET_ETA,

	TXT_MSG_1,
	TXT_MSG_2,
	TXT_MSG_3,
	TXT_MSG_4,
	TXT_MSG_5,
	TXT_MSG_6,

	TXT_NAV_PT,
	TXT_SELF,
	TXT_SELF_NAME,
	TXT_CONTACT_NAME,
	TXT_CONTACT_INFO = TXT_CONTACT_NAME + MAX_CONTACT,
	TXT_LAST = TXT_CONTACT_INFO + MAX_CONTACT,

	TXT_LAST_ACTIVE = TXT_NAV_HOLD,
	TXT_INSTR_PAGE = TXT_CAUTION_TXT + 6,
} */

/**
 * STRUCTS
 */

 /*
 ========================================================================
 OBJECTIVE ARRIVAL SETTINGS
 ========================================================================
 */

USTRUCT(BlueprintType)
struct FObjectiveArrivalSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EObjectiveArrivalType ArrivalType =
		EObjectiveArrivalType::Generic;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ArrivalRadius = 2500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float BrakeRadius = 12000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float StationKeepingRadius = 1000.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float CompletionRadius = 1500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MaxArrivalSpeed = 50.0f;
};

/*
========================================================================
OBJECTIVE ARRIVAL STATE
========================================================================
*/

USTRUCT(BlueprintType)
struct FObjectiveArrivalState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	float Distance = 0.0f;

	UPROPERTY(BlueprintReadOnly)
	float Speed = 0.0f;

	UPROPERTY(BlueprintReadOnly)
	bool bInsideBrakeRadius = false;

	UPROPERTY(BlueprintReadOnly)
	bool bInsideArrivalRadius = false;

	UPROPERTY(BlueprintReadOnly)
	bool bInsideStationKeepingRadius = false;

	UPROPERTY(BlueprintReadOnly)
	bool bComplete = false;

	UPROPERTY(BlueprintReadOnly)
	float DesiredThrottleScale = 1.0f;
};
USTRUCT(BlueprintType)
struct FS_CampaignUIBundle
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Campaign UI")
	FString CampaignFolder;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Campaign UI")
	TObjectPtr<UTexture2D> LoadTop = nullptr;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Campaign UI")
	TObjectPtr<UTexture2D> LoadBottom = nullptr;

	UPROPERTY(Transient, BlueprintReadOnly, Category = "Campaign UI")
	TObjectPtr<UTexture2D> CampaignComplete = nullptr;
};

USTRUCT()
struct FJumpLink
{
    GENERATED_BODY()

    FVector2D Start;
    FVector2D End;
};

USTRUCT(BlueprintType)
struct FUnitData {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Name;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Type;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Design;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString RegNum;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 Count = 0;
};

USTRUCT(BlueprintType)
struct FGroupData : public FTableRowBase {
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 Id;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Name;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    EGroupType Type;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int32 ParentId;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    EGroupType ParentType;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Region;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FVector Location;
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TArray<FUnitData> Units;
	FGroupData()
	{
		Id = 0;
		Name = "";
		Type = EGroupType::Unknown;
		ParentId = 0;
		ParentType = EGroupType::Unknown;
		Region = "";
		Location = FVector::ZeroVector; 
	}
};

USTRUCT(BlueprintType)
struct FS_CompletedMission
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite, SaveGame) int32 CampaignId = 0;
    UPROPERTY(BlueprintReadWrite, SaveGame) int32 MissionId = 0;
};

UENUM()
enum class EOrionPilotStatus : uint8
{
    Active,
    Missing,
    Ejected,
    Recovered,
    KIA
};

USTRUCT()
struct FOrionPilotRecord
{
    GENERATED_BODY()

    UPROPERTY(SaveGame) EOrionPilotStatus Status = EOrionPilotStatus::Active;
    UPROPERTY(SaveGame) int32 Kills = 0;
    UPROPERTY(SaveGame) int32 Sorties = 0;
    UPROPERTY(SaveGame) FString System;
    UPROPERTY(SaveGame) FString Region;
    UPROPERTY(SaveGame) FVector LastKnownLocation = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FOrionPilotFaceHair
{
    GENERATED_BODY()

    // Negative values inherit the authored MetaHuman preset.
    UPROPERTY(SaveGame) float IrisHue = -1.f;
    UPROPERTY(SaveGame) float SkinDetail = -1.f;
    UPROPERTY(SaveGame) float HairMelanin = -1.f;
    UPROPERTY(SaveGame) float HairRedness = -1.f;
    UPROPERTY(SaveGame) bool bShaved = false;
};

// Pilot-local equipment presets. References do not grant items or bypass the cabin safe.
USTRUCT()
struct FOrionEquipmentPreset
{
    GENERATED_BODY()
    UPROPERTY(SaveGame) bool bSidearm = false;
    UPROPERTY(SaveGame) bool bWorkLight = false;
    UPROPERTY(SaveGame) bool bDutyMarker = false;
};

USTRUCT(BlueprintType)
struct FS_PlayerGameInfo : public FTableRowBase
{
    GENERATED_BODY()

    UPROPERTY(SaveGame) TMap<FName, FOrionPilotRecord> OrionPilotRecords;
    UPROPERTY(SaveGame) bool bOrionDutyJumpsuit = false;
    UPROPERTY(SaveGame) FString PilotFirstName;
    UPROPERTY(SaveGame) FString PilotLastName;
    UPROPERTY(SaveGame) FName PilotSex;
    UPROPERTY(SaveGame) FName PilotBodyPreset;
    UPROPERTY(SaveGame) FOrionPilotFaceHair PilotFaceHair;
    UPROPERTY(SaveGame) float PilotBodyHeight = 1.f;
    UPROPERTY(SaveGame) float PilotBodyBuild = 1.f;
    UPROPERTY(SaveGame) float PilotStamina = 100.f;
    UPROPERTY(SaveGame) float PilotHealthFraction = 1.f;
    UPROPERTY(SaveGame) float PilotStimLoad = 0.f;
    UPROPERTY(SaveGame) float PilotFood = 100.f;
    UPROPERTY(SaveGame) float PilotHydration = 100.f;
    UPROPERTY(SaveGame) float PilotColdExposure = 0.f;
    UPROPERTY(SaveGame) FName OrionSavedWalkShip;
    UPROPERTY(SaveGame) FVector OrionSavedWalkPosition = FVector::ZeroVector;
    UPROPERTY(SaveGame) FRotator OrionSavedWalkFacing = FRotator::ZeroRotator;
    UPROPERTY(SaveGame) TArray<FOrionEquipmentPreset> OrionEquipmentPresets;
    UPROPERTY(SaveGame) FOrionEquipmentPreset OrionEquippedModules;
    UPROPERTY(SaveGame) bool bOrionCarryItemIssued = false;
    UPROPERTY(SaveGame) TArray<int32> OrionGroposTopScores;
    UPROPERTY(SaveGame) bool bOrionCarryItemHolstered = true;
    UPROPERTY(SaveGame) bool bOrionCarryWeaponSelected = false;
    UPROPERTY(SaveGame) FName OrionDutyDepartment = TEXT("Flight");
    UPROPERTY(BlueprintReadOnly, SaveGame) TSet<FName> OwnedPersonalArms;
    UPROPERTY(SaveGame) bool bOrionSidearmInCabinSafe = false;

    bool CanOwnOrionSidearm() const
    {
        return OrionDutyDepartment == TEXT("Security") || OrionDutyDepartment == TEXT("Command") ||
            OrionDutyDepartment == TEXT("Flight");
    }
    UPROPERTY(SaveGame) bool bCallsignFromPlatform = false;
    UPROPERTY(SaveGame) FDateTime PilotDateOfBirth;
    UPROPERTY(BlueprintReadWrite, SaveGame) FString PilotGraduatingInstitution;
    UPROPERTY(BlueprintReadWrite, SaveGame) FString PilotNextOfKin;
    UPROPERTY(BlueprintReadWrite, SaveGame) TArray<FPlayerHangarShip> HangarShips;
    UPROPERTY(SaveGame) TArray<FShipRentalContract> ShipRentals;
    UPROPERTY(BlueprintReadWrite, SaveGame) FGuid AssignedHangarHull;
    UPROPERTY(BlueprintReadWrite, SaveGame) FGuid SelectedHangarHull;
    UPROPERTY(BlueprintReadWrite, SaveGame) TSet<FName> OwnedShipSkins;
    UPROPERTY(BlueprintReadWrite, SaveGame) TSet<FName> OwnedClothing;
    UPROPERTY(BlueprintReadWrite, SaveGame) FName EquippedArmorVariant;
    UPROPERTY(BlueprintReadWrite, SaveGame) TArray<FStoredShipEquipment> StoredShipEquipment;
    UPROPERTY(BlueprintReadWrite, SaveGame) FName HomeSystem = TEXT("Janus");
    UPROPERTY(BlueprintReadWrite, SaveGame) FName HomeRegion = TEXT("Janek");
    UPROPERTY(SaveGame) FGuildState Guilds;
    UPROPERTY(SaveGame) FGalaxyTrafficState Traffic;
    UPROPERTY(SaveGame) FRepairEscortAssignment RepairEscort;
    UPROPERTY(SaveGame) FRepairHaulAssignment RepairHaul;
    UPROPERTY(BlueprintReadWrite, SaveGame) int64 InsuranceCredits = 0; // Legacy save migration only.
    UPROPERTY(SaveGame) FEconomyState Economy;
    UPROPERTY(SaveGame) FString AgentJournalJson;
    UPROPERTY(SaveGame) FString DynamicAssignmentsJson;
    UPROPERTY(SaveGame) int32 EnforcementStanding = 0;
    UPROPERTY(SaveGame) TArray<FName> ViewedFactionBriefings;
    UPROPERTY(SaveGame) int64 LocalStateRevision=0;
    UPROPERTY(SaveGame) TMap<FName, FSkillProgress> Skills;
    UPROPERTY(SaveGame) TArray<FSkillTrainingEntry> SkillQueue;
    UPROPERTY(BlueprintReadWrite, SaveGame) bool bTrainingGraduate = false;
    UPROPERTY(SaveGame) bool bStartedAsEnsign = false;
    /** Successful assignments, scoped by campaign; additive for existing saves. */
    UPROPERTY(BlueprintReadWrite, SaveGame) TArray<FS_CompletedMission> CompletedMissions;
    FString GetRankedDisplayName() const;
    bool HasCompletedMission(int32 CampaignId, int32 MissionId) const
    {
        return CompletedMissions.ContainsByPredicate([=](const FS_CompletedMission& M){ return M.CampaignId==CampaignId && M.MissionId==MissionId; });
    }
    bool MarkMissionCompleted(int32 CampaignId, int32 MissionId)
    {
        if(CampaignId<0 || MissionId<=0 || HasCompletedMission(CampaignId,MissionId)) return false;
        FS_CompletedMission M; M.CampaignId=CampaignId; M.MissionId=MissionId; CompletedMissions.Add(M); return true;
    }

	// ------------------------------------------------------------
	// Identity / profile
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 Id = 0;

	UPROPERTY(BlueprintReadWrite)
	FString Name;

	// Legacy "squadron"/callsign-ish (you were using this already)
	UPROPERTY(BlueprintReadWrite)
	FString Callsign;

	UPROPERTY(BlueprintReadWrite)
	FString Squadron;

	UPROPERTY(BlueprintReadWrite)
	FString Signature;

	UPROPERTY(BlueprintReadWrite)
	int32 Avatar = -1;

	// ------------------------------------------------------------
	// Campaign / progression routing (runtime pointers)
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 Campaign = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName CampaignRowName = NAME_None;

	// Accepted fleet-transfer orders survive a restart, but are cleared on arrival.
	UPROPERTY(BlueprintReadWrite)
	int32 PendingFleetDeploymentCampaign = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 Mission = -1;

	// ------------------------------------------------------------
	// Rank / faction
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 Rank = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 Empire = 0;

	// ------------------------------------------------------------
	// Visual / HUD / controls prefs
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 ShipColor = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 HudMode = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 GunMode = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 HudColor = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 FlightModel = 2;

	UPROPERTY(BlueprintReadWrite)
	int32 LandingMode = 0;

	UPROPERTY(BlueprintReadWrite)
	bool FlyingStart = false;

	UPROPERTY(BlueprintReadWrite)
	bool GridMode = false;

	UPROPERTY(BlueprintReadWrite)
	bool TrainingMode = false;

	UPROPERTY(BlueprintReadWrite)
	bool GunSightMode = false;

	UPROPERTY(BlueprintReadWrite)
	int32 AILevel = 0;

	// Legacy ff_level mapping
	UPROPERTY(BlueprintReadWrite)
	int32 ForceFeedbackLevel = 0;

	// ------------------------------------------------------------
	// Time
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int64 CreateTime = 0;

	UPROPERTY(BlueprintReadWrite)
	int64 GameTime = 0;

	UPROPERTY(BlueprintReadWrite)
	int64 CampaignTime = 0;

	UPROPERTY(BlueprintReadWrite)
	int64 FlightTime = 0;

	// ------------------------------------------------------------
	// Career / logbook stats
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 PlayerKills = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerWins = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerLosses = 0;

	// Added: legacy had Deaths separate from Losses
	UPROPERTY(BlueprintReadWrite)
	int32 PlayerDeaths = 0;

	// Added: legacy had Missions lifetime counter
	UPROPERTY(BlueprintReadWrite)
	int32 PlayerMissions = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerPoints = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerLevel = 0;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerExperience = 0;

	UPROPERTY(BlueprintReadWrite)
	FString PlayerStatus;

	UPROPERTY(BlueprintReadWrite)
	FString PlayerShip;

	UPROPERTY(BlueprintReadWrite)
	FString PlayerRegion;

	UPROPERTY(BlueprintReadWrite)
	FString PlayerSystem;

	UPROPERTY(SaveGame)
	bool bOpeningTransitPending = false;

	// ------------------------------------------------------------
	// OOB / unit selection (keep names for compatibility)
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 PlayerSquadron = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerWing = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerDesronGroup = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerBattleGroup = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerCarrier = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerFleet = -1;

	UPROPERTY(BlueprintReadWrite)
	int32 PlayerForce = 1;

	// ------------------------------------------------------------
	// Campaign completion (REVISED)
	// - Replaces TArray<bool> CampaignComplete (was fixed size 5)
	// - Mask supports up to 64 campaigns
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int64 CampaignCompleteMask = 0;

	// Optional: keep an array mirror for Blueprint UI lists.
	// This is a normal bool array (not TArray<bool>) to avoid proxy refs.
	// If you do not need it, remove it.
	UPROPERTY(BlueprintReadWrite)
	TArray<uint8> CampaignComplete; // 0/1 flags

	// ------------------------------------------------------------
	// Training (REVISED)
	// Legacy trained used both mask and "highest" integer.
	// We store both explicitly.
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 HighestTrainingMission = 0;

	UPROPERTY(BlueprintReadWrite)
	int64 TrainingMask = 0;

	// Keep your old field for drop-in compatibility.
	// Recommended: treat this as "HighestTrainingMission" going forward.
	UPROPERTY(BlueprintReadWrite)
	int32 Trained = 0;

	// ------------------------------------------------------------
	// Awards / medals (ADDED)
	// Legacy medals was a bitmask. Keep it here.
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	int32 MedalsMask = 0;

	// ------------------------------------------------------------
	// Chat / MFD
	// ------------------------------------------------------------
	UPROPERTY(BlueprintReadWrite)
	TArray<FString> ChatMacros; // 10

	UPROPERTY(BlueprintReadWrite)
	TArray<int32> MfdModes;     // 3

	TArray<bool> CampaignIntroPlayed;

	// ------------------------------------------------------------
	// Construction defaults
	// ------------------------------------------------------------
	FS_PlayerGameInfo()
	{
		// Match your prior defaults closely:
		Name = TEXT("");
		Callsign = TEXT("");
		Signature = TEXT("");

		PlayerStatus = TEXT("");
		PlayerShip = TEXT("");
		PlayerSystem = TEXT("");
		PlayerRegion = TEXT("");

		// Chat macros
		ChatMacros.SetNum(10);
		for (int32 i = 0; i < ChatMacros.Num(); ++i)
		{
			ChatMacros[i] = TEXT("");
		}

		// MFD modes
		MfdModes.SetNum(3);
		for (int32 i = 0; i < MfdModes.Num(); ++i)
		{
			MfdModes[i] = -1;
		}

		CampaignIntroPlayed.SetNum(5);
		for (int32 i = 0; i < CampaignIntroPlayed.Num(); ++i)
		{
			CampaignIntroPlayed[i] = false;
		}

		// CampaignComplete mirror array (optional)
		CampaignComplete.SetNum(0); // leave empty until you decide a UI size
	}

	// ------------------------------------------------------------
	// Helpers (safe for BP + C++)
	// ------------------------------------------------------------
	FORCEINLINE bool IsCampaignComplete(int32 CampaignId) const
	{
		if (CampaignId < 0 || CampaignId >= 64) return false;
		const int64 Bit = (int64)1 << CampaignId;
		return (CampaignCompleteMask & Bit) != 0;
	}

	FORCEINLINE void SetCampaignComplete(int32 CampaignId, bool bComplete)
	{
		if (CampaignId < 0 || CampaignId >= 64) return;

		const int64 Bit = (int64)1 << CampaignId;
		if (bComplete) CampaignCompleteMask |= Bit;
		else           CampaignCompleteMask &= ~Bit;

		// Optional mirror update if array is sized to include this index
		if (CampaignComplete.Num() > CampaignId)
		{
			CampaignComplete[CampaignId] = bComplete ? 1 : 0;
		}
	}

	FORCEINLINE bool HasTrainedMission(int32 MissionId1Based) const
	{
		// Treat 1..64 as mask bits
		if (MissionId1Based <= 0 || MissionId1Based > 64) return false;

		const int64 Bit = (int64)1 << (MissionId1Based - 1);
		return (TrainingMask & Bit) != 0;
	}

	FORCEINLINE void MarkTrainedMission(int32 MissionId1Based)
	{
		if (MissionId1Based <= 0 || MissionId1Based > 64) return;

		const int64 Bit = (int64)1 << (MissionId1Based - 1);
		TrainingMask |= Bit;

		if (MissionId1Based > HighestTrainingMission)
		{
			HighestTrainingMission = MissionId1Based;
			Trained = HighestTrainingMission; // keep legacy-compatible
		}
	}

	FORCEINLINE void SyncTrainingLegacyField()
	{
		// If some loader wrote Trained directly, reflect it.
		// Assume it means "highest mission completed" going forward.
		HighestTrainingMission = FMath::Max(HighestTrainingMission, Trained);
		if (HighestTrainingMission > 0 && HighestTrainingMission <= 64)
		{
			const int64 Bit = (int64)1 << (HighestTrainingMission - 1);
			TrainingMask |= Bit;
		}
	}

	FORCEINLINE void SyncCampaignCompleteArrayFromMask(int32 DesiredSize)
	{
		if (DesiredSize < 0) DesiredSize = 0;
		CampaignComplete.SetNum(DesiredSize);

		for (int32 i = 0; i < DesiredSize; ++i)
		{
			CampaignComplete[i] = IsCampaignComplete(i) ? 1 : 0;
		}
	}

	FORCEINLINE void SyncCampaignMaskFromArray()
	{
		int64 NewMask = 0;
		for (int32 i = 0; i < CampaignComplete.Num() && i < 64; ++i)
		{
			if (CampaignComplete[i] != 0)
			{
				NewMask |= ((int64)1 << i);
			}
		}
		CampaignCompleteMask = NewMask;
	}
};

USTRUCT(BlueprintType)
struct FJumpLiks : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString Name;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) int Cost;
	
	FJumpLiks()
	{
		Name = "";
		Cost = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_TerrainRegion : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString Name;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString PatchTexture;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString DetailTexture0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString DetailTexture1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString ApronName;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString ApronTexture;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString WaterTexture;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvPosX;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvNegX;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvPosY;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvNegY;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvPosZ;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString EnvNegZ;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString HazeName;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString SkyName;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString CloudsHigh;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString CloudsLow;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString ShadesHigh;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) FString ShadesLow;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) double Size = 1.0e6;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double Grid = 25000.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double Inclination = 0.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double Scale = 1.0e4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double MountainScale = 1.0e3;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) double FogDensity = 0.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double FogScale = 0.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double HazeFade = 0.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) double CloudsAltHigh = 0.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere) double CloudsAltLow = 0.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere) double WeatherPeriod = 0.0;

	// Chances are numeric weights (double), indexed by EWEATHER_STATE:
	UPROPERTY(BlueprintReadWrite, EditAnywhere) TArray<double> WeatherChances;

	FS_TerrainRegion()
	{
		WeatherChances.SetNumZeroed((int32)EWEATHER_STATE::NUM_STATES);
	}
};

USTRUCT(BlueprintType)
struct FRegion : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FString> Link;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Size;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Orbit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Grid;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Inclination;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Asteroids;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString AsteroidType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Parent;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TEnumAsByte<EOrbitalType> Type;

	FRegion() {
		Name = "";
		Size = 1.0e6;
		Orbit = 0.0;
		Grid = 25000;
		Inclination = 0;
		Asteroids = 0;
		Parent = "";
		Type = EOrbitalType::NOTHING;
	}
};

UENUM(BlueprintType)
enum class ELocationType : uint8
{
    Landmark,
    City,
    Airbase,
    Installation,
    TargetArea
};

USTRUCT(BlueprintType)
struct FNamedBodyLocation
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Name;

    /** Legacy Cartesian offset in meters from the owning body. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FVector Position = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    ELocationType Type = ELocationType::Landmark;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int64 Population = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Production;
};

USTRUCT(BlueprintType)
struct FMoon : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Parent;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Icon;
	UPROPERTY(BlueprintReadOnly, EditDefaultsOnly)
	FString  Texture;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Radius;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Mass;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Orbit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double OrbitAngle = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Inclination;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Eccentricity = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Rot;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Tscale;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Tilt;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool   Retro;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FColor  Atmos;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EBodyUISizeClass  BodyType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EPlanetType  PlanetType = EPlanetType::Terran;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FRegion> Region; 

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FNamedBodyLocation> Locations;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int64 Population = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Production;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString WorldScapeProfile;

	FMoon() {
		Name = "";
		Parent = "";
		Icon = "";
		Texture = "";
		Radius = 0.0;
		Mass = 0.0;
		Orbit = 0.0;
		OrbitAngle = 0.0;
		Inclination = 0.0;
		Rot = 0.0;
		Tscale = 1.0;
		Tilt = 0.0;
		Retro = false;
		Atmos = FColor::Black;
		BodyType = EBodyUISizeClass::Moon;
	}
};

USTRUCT(BlueprintType)
struct FPlanet : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Name;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Icon;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Texture;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Gloss;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Lights;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Ring;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Radius;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Mass;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Orbit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double OrbitAngle = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Inclination;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Rot;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Minrad;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Maxrad;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Tscale;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Tilt;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Perihelion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Aphelion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Eccentricity;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool   Retro;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FColor  Atmos;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EBodyUISizeClass  BodyType = EBodyUISizeClass::Planet;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EPlanetType  PlanetType = EPlanetType::Terran;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FRegion> Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FMoon> Moon;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FNamedBodyLocation> Locations;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    int64 Population = 0;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString Production;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString WorldScapeProfile;

	FPlanet() {
		Name = "";
		Icon = "";
		Ring = "";
		Radius = 0.0;
		Mass = 0.0;
		Orbit = 0.0;
		OrbitAngle = 0.0;
		Inclination = 0.0;
		Rot = 0.0;
		Minrad = 0.0;
		Maxrad = 0.0;
		Tscale = 1.0;
		Tilt = 0.0;
		Perihelion = 0.0f;
		Aphelion = 0.0f;
		Eccentricity = 0.0f;
		Retro = false;
		Atmos = FColor::Black;
	}
};

USTRUCT(BlueprintType)
struct FStarSystem : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString  Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString  SystemName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString  Map;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString  Image;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	ESPECTRAL_CLASS  Class;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Light = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Radius = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Rot = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Mass = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Orbit = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double OrbitAngle = 0.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Tscale = 1.0;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool   Retro = false;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FColor  Color;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FColor  Back;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EBodyUISizeClass  BodyType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FRegion> Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FPlanet> Planet;

	FStarSystem() {
		Name = "";
		SystemName = "";
		Map = "";
		Image = "";
		Light = 0.0;
		Radius = 0.0;
		Rot = 0.0;
		Mass = 0.0;
		Orbit = 0.0;
		OrbitAngle = 0.0;
		Tscale = 1.0;
		Retro = false;
		Color = FColor(0, 0, 0, 0);
		Back = FColor(0, 0, 0, 0);
		Class = ESPECTRAL_CLASS::G;
		BodyType = EBodyUISizeClass::Star;
	}
};

USTRUCT(BlueprintType)
struct FS_Galaxy : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Name;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Level;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	ESPECTRAL_CLASS  Class;
	UPROPERTY(BlueprintReadWrite, EditAnywhere)
	FVector  Location;
	UPROPERTY(BlueprintReadWrite, EditAnywhere)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditAnywhere)
	FString Star;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	TArray<FString> Link;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	TArray <FStarSystem> Stellar;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    FString AsteroidType;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    TArray<FString> ProductionSites;

	FS_Galaxy() {
		Name = "";
		Level = "";
		Class = ESPECTRAL_CLASS::G;
		Location = FVector::ZeroVector;
		Iff = 0;
		Empire = EEMPIRE_NAME::Terellian;
		Star = "";
	}
};

USTRUCT(BlueprintType)
struct FS_StarSky : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString SkyPolyStars;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString SkyNebula;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString SkyHaze;

	FS_StarSky() {
		SkyPolyStars = "";
		SkyNebula = "";
		SkyHaze = "";
	}
};

USTRUCT(BlueprintType)
struct FS_CampaignZone : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  System;
	UPROPERTY(BlueprintReadOnly, EditAnywhere)
	FString  Region;

	FS_CampaignZone() {
		System = "";
		Region = "";
	}
};

USTRUCT(BlueprintType)
struct FS_CampaignReq : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Action;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TEnumAsByte<ECombatActionStatus> Status;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool NotAction;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Combatant1;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Combatant2;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int GroupType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int GroupId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Comp;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel = EIntel::KNOWN;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Score;

	FS_CampaignReq() {
		Action = 0;
		Status = ECombatActionStatus::UNKNOWN;
		NotAction = false;

		Combatant1 = "";
		Combatant2 = "";
		GroupType = 0;
		GroupId = 0;
		Comp = 0;
		Score = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_CampaignAction : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Campaign;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Subtype;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Team;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int OppType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int StartBefore;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int StartAfter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MinRank;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MaxRank;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Delay;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int AssetId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int TargetId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int TargetIff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Probability;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString System;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Title;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Source;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Message;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Image;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Audio;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Date;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Scene;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString AssetType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TargetType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString AssetKill;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TargetKill;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignReq> Requirement;

	FS_CampaignAction() {
		Campaign = 0;
		Id = 0;
		Type = "";
		Subtype = 0;
		Team = 0;
		OppType = 0;
		Iff = 0;
		Count = 0;
		StartBefore = 0;;
		StartAfter = 0;
		
		MinRank = 0;
		MaxRank = 0;

		Delay = 0;
		Probability = 0;

		AssetId = 0;
		TargetId = 0;
		TargetIff = 0;

		Region = "";
		System = "";

		Title = "";
		Source = "";
		Message = "";
		Image = "";
		Scene = "";
		Audio = "";
		Date = "";

		AssetType = "";
		TargetType = "";

		AssetKill = "";
		TargetKill = "";

		Location = FVector::ZeroVector;
	}
};

USTRUCT(BlueprintType)
struct FS_CombatantGroup {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;

	FS_CombatantGroup() {
		Type = ECOMBATGROUP_TYPE::NONE;
		Id = 0;
	}
};


USTRUCT(BlueprintType)
struct FS_Combatant : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Size;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CombatantGroup> Group;
	
	FS_Combatant() {
		Name = EEMPIRE_NAME::Unknown;
		Size = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_CutsceneList : public FTableRowBase {

	GENERATED_BODY()

	TArray<FS_CampaignMission> Cutscene;

	FS_CutsceneList() {
	}
};


USTRUCT(BlueprintType)
struct FS_CampaignMissionList : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Description;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Sitrep;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString System;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Objective;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Start;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Script;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TypeName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionImage;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionAudio;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMISSIONSTATUS Status;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Available;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionSource Source = EMissionSource::Scripted;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EMissionDisplayType DisplayType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Complete;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int32 MinRank = 0;

	FS_CampaignMissionList() {
		
		Id = 0;
		Name = "";
		Description = "";
		TypeName = "";
		Sitrep = "";
		Objective = "";
		MissionImage = "";
		MissionAudio = "";
	
		System = "Unknown";
		Region = "Unknown";

		Start = "";
		Script = "";
		Type = 0;

		Available = true;
		Complete = false;

		Status = EMISSIONSTATUS::Available;
		DisplayType = EMissionDisplayType::PlayerMission;
	}
};

USTRUCT(BlueprintType)
struct FS_CampaignTemplateList : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Script;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionType MissionType = EMissionType::PATROL;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE GroupType = ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionSource Source = EMissionSource::Template;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EMissionDisplayType DisplayType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MinRank;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MaxRank;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ActionId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ActionStatus;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ExecOnce;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int StartBefore;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int StartAfter;

	FS_CampaignTemplateList() {

		Id = 0;
		Name = "";
		Script = "";
		Region = "";

		MinRank = 0;
		MaxRank = 0;
		ActionId = 0;
		ActionStatus = 0;
		ExecOnce = 0;
		StartBefore  = 0;
		StartAfter = 0;

		DisplayType = EMissionDisplayType::CutsceneOnly;
	}
};

USTRUCT(BlueprintType)
struct FS_RLoc : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Reference;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Dex;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float DexVar;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Azimuth;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AzimuthVar;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Elevation;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float ElevationVar;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector BaseLocation;

	FS_RLoc() {
		Reference = "";
		Dex = 0;
		DexVar = 0;
		Azimuth = 0;
		AzimuthVar = 0;
		Elevation = 0;
		ElevationVar = 0;

		BaseLocation = FVector::ZeroVector;
	}
};
USTRUCT(BlueprintType)
struct FS_MissionInstruction : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Formation;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Speed;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Priority;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int EMCON;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString OrderName;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString StatusName;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString OrderRegionName;

	/*
	 * Unified objective system
	 */

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ObjectiveName;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ObjectiveDesc;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ObjectiveInfo;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ObjectiveType;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EInstruction Action = EInstruction::None;

	/*
	 * Resolved runtime world-space objective
	 */

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector ObjectiveLocation;

	/*
	 * Arrival / braking radius
	 */

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float ArrivalRadius;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_RLoc> RLoc;

	FS_MissionInstruction()
	{
		Formation = 0;
		Speed = 0;
		Priority = 1;
		EMCON = 0;

		ArrivalRadius = 5000.0f;

		ObjectiveLocation =
			FVector::ZeroVector;

		OrderName = "";
		StatusName = "";
		OrderRegionName = "";

		ObjectiveName = "";
		ObjectiveDesc = "";
	}
};

USTRUCT(BlueprintType)
struct FS_MissionShip : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ShipName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString SkinName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString RegNum;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Velocity;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Respawns;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Heading;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Integrity;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<int> Ammo;;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<int> Fuel;;

	FS_MissionShip() {
		ShipName = "";
		SkinName = "";
		RegNum = "";
		Region = "";

		Location = FVector(-1.0e9f, -1.0e9f, -1.0e9f);
		Velocity = FVector(-1.0e9f, -1.0e9f, -1.0e9f);

		Respawns = -1;
		Heading = -1e9;
		Integrity = -1;

		Ammo.SetNum(16);
		Fuel.SetNum(4);

		for (int AmmoIndex = 0; AmmoIndex < Ammo.Num(); AmmoIndex++) {
			Ammo[AmmoIndex] = -10;
		}

		for (int FuelIndex = 0; FuelIndex < Fuel.Num(); FuelIndex++) {
			Fuel[FuelIndex] = -10;
		}
	}
};

USTRUCT(BlueprintType)
struct FS_MissionCallsign : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Callsign;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	
	FS_MissionCallsign() {
		Callsign = "";
		Iff = 0;
	}
};


USTRUCT(BlueprintType)
struct FS_MissionLoadout : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Ship;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString LoadoutName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<int> Stations;
	FS_MissionLoadout() {
		Ship = -1;
		LoadoutName = "";
		Stations.SetNum(16);
		for (int i = 0; i < Stations.Num(); i++)
			Stations[i] = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_MissionAlias : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString AliasName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Code;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ElementName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Mission;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Player;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool UseLocation;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_RLoc> RLoc;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionInstruction> Navpoint;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionInstruction> Objective;

	FS_MissionAlias() {
		AliasName = "";
		Design = "";
		Code = "";
		ElementName = "";
		Mission = "";
		
		Iff = -1;
		Player = 0;

		UseLocation = false;
		Location = FVector::ZeroVector;
	}
};

USTRUCT(BlueprintType)
struct FS_MissionElement : public FTableRowBase {

	GENERATED_BODY()
    UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
    FSSWElementDoctrine Doctrine;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Carrier;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Commander;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Squadron;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Text;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Path;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString SkinName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionType RoleName = EMissionType::PATROL;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString RegionName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Instr;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel = EIntel::KNOWN;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::ZeroVector;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Deck;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int IFFCode;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MaintCount;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int DeadCount;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Player;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int CommandAI;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Respawns;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int HoldTime;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ZoneLock;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Heading;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Alert;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Playable;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Rogue;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Invulnerable;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_RLoc> RLoc;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionLoadout> Loadout;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionInstruction> Instruction;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionInstruction> Navpoint;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionShip> Ship;

	FS_MissionElement() {
		Name = "";
		Carrier = "";
		Commander = "";
		Squadron = "";
		Path = "";
		Design = "";
		SkinName = "";
		RegionName = "";
		Instr = "";

		Deck = 1;
		IFFCode = 0;
		Count = 1;
		MaintCount = 0;
		DeadCount = 0;
		Player = 0;
		CommandAI = 0;
		Respawns = 0;
		HoldTime = 0;
		ZoneLock = 0;
		Heading = 0;

		Alert = false;
		Playable = false;
		Rogue = false;
		Invulnerable = false;
	}
};

USTRUCT(BlueprintType)
struct FS_MissionOptional : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Min;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Max;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Total;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionElement> Element; 
	
	FS_MissionOptional() {
		Min = 0;
		Max = 1000;
		Total = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_MissionEvent : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	MISSIONEVENT_TYPE EventType = MISSIONEVENT_TYPE::MESSAGE;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	MISSIONEVENT_TRIGGER EventTrigger = MISSIONEVENT_TRIGGER::TRIGGER_EVENT;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventShip;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventSource;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventTarget;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventImage;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventMessage;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventCaption;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector EventFade = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString EventSound;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TriggerShip;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TriggerTarget;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int EventId;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int EventChance;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int EventDelay;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float EventScale = 1.0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FRotator EventRotator = FRotator::ZeroRotator;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector EventOffset = FVector::ZeroVector;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double EventTime;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector EventPoint;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector4 EventRect;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<int> EventParam;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<int> TriggerParam;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int EventNParams;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int TriggerNParams;

	FS_MissionEvent()
	{
		EventShip = "";
		EventSource = "";
		EventTarget = "";
		EventImage = "";
		EventMessage = "";
		EventCaption = "";
		EventSound = "";
		TriggerShip = "";
		TriggerTarget = "";

		EventId = 1;
		EventChance = 0;
		EventDelay = 0;
		EventTime = 0.0;

		EventPoint = FVector::ZeroVector;
		EventRect = FVector4::Zero();

		EventNParams = 0;
		TriggerNParams = 0;

		EventParam.SetNum(10);
		TriggerParam.SetNum(10);

		for (int EventIndex = 0; EventIndex < EventParam.Num(); EventIndex++)
		{
			EventParam[EventIndex] = 0;
		}

		for (int TriggerIndex = 0; TriggerIndex < TriggerParam.Num(); TriggerIndex++)
		{
			TriggerParam[TriggerIndex] = 0;
		}
	}
};

USTRUCT(BlueprintType)
struct FS_CampaignMission : public FTableRowBase {

	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 StoryCampaignId = 0;
	// Neutral preserves shared scenarios; authored faction stories remain exclusive.
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EEMPIRE_NAME RequiredEmpire = EEMPIRE_NAME::Neutral;
	// Narrative association only; agents own acceptance and arc progression.
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 NarrativeCampaignId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 CounterpartMissionId = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString StoryUnlockScene;
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 StoryPoints = 0;

	UPROPERTY()
	FName RowName;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionName;

    static constexpr int32 MultiplayerConnectionLimit = 8;

    /** Zero uses the number of playable ships, capped by the connection limit. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0", ClampMax="8"))
    int32 MaxPlayers = 0;

    int32 GetMultiplayerCapacity() const
    {
        int32 PlayableShips = 0;
        for (const auto& Entry : Element)
            if (Entry.Playable)
                PlayableShips += FMath::Max(Entry.Count - Entry.MaintCount - Entry.DeadCount, 0);
        const int32 Slots = PlayableShips > 0 ? PlayableShips : MultiplayerConnectionLimit;
        const int32 Limit = MaxPlayers > 0 ? MaxPlayers : MultiplayerConnectionLimit;
        return FMath::Clamp(FMath::Min(Slots, Limit), 1, MultiplayerConnectionLimit);
    }
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionRegion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionSystem;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Scene;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Subtitles;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Desc;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TargetName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString WardName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Objective;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Sitrep;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString BriefingVoiceOver;

	/** Approved Unreal SoundWave object paths, keyed by briefing MetaHuman preset. */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TMap<FString, FString> BriefingVoiceOverAssets;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString StartTime;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString StartAfter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Group = ECOMBATGROUP_TYPE::NONE;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionType MissionType = EMissionType::PATROL;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionSource Source = EMissionSource::Scripted;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EMissionDisplayType DisplayType = EMissionDisplayType::CutsceneOnly;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Team;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Stardate;
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Degrees;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Once;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionElement> Element;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionEvent> Event;
	
	FS_CampaignMission() {

		Id = 0;
		MissionName = "";
		MissionRegion = "";
		MissionSystem = "";
		Scene = "";

		Subtitles = "";
		
		Desc = "";
		TargetName = "";
		WardName = "";
		Objective = "";
		Sitrep = "";
		StartTime = ""; // time
		StartAfter = ""; // time
		Team = 0;
		
		Stardate = 0;

		Degrees = false;
		Once = false;
	}
};

USTRUCT(BlueprintType)
struct FS_TemplateMission : public FTableRowBase {

	GENERATED_BODY()

	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int MissionId; 
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TargetName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString WardName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionSystem;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MissionRegion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TemplateObjective;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TemplateSitrep;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TemplateStart;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString TemplateAfter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE TemplateGroup = ECOMBATGROUP_TYPE::NONE;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionType TemplateType = EMissionType::PATROL;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EMissionDisplayType DisplayType = EMissionDisplayType::PlayerMission;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EMissionSource TemplateSource = EMissionSource::Scripted;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int TemplateTeam;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool TemplateDegrees = false;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool TemplateOnce = false;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionElement> Element;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionEvent> Event;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionCallsign> Callsign;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionOptional> Optional;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_MissionAlias> Alias;

	FS_TemplateMission() {
		TargetName = "";
		WardName = "";
		MissionName = "";
		MissionSystem = "";
		MissionRegion = "";
		TemplateObjective = "";
		TemplateSitrep = "";
		TemplateStart = "";
		TemplateAfter = "";
		TemplateTeam = 0;
		MissionId = 0;

	    TemplateDegrees = false;
		TemplateOnce = false;
	}
};

USTRUCT(BlueprintType)
struct FS_Campaign : public FTableRowBase {
	GENERATED_BODY()
	
	// ADD THIS:
	UPROPERTY()
	FName RowName;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Description;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Situation;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Start;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FString> Orders;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bScripted;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bSequential;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bAvailable;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bCompleted;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString System;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString MainImage;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ActionSize;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int CombatantSize;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Index;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_Combatant> Combatant;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignAction> Action;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignZone> Zone;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignMissionList> MissionList;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignTemplateList> TemplateList;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignMission> Missions;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CampaignMission> StoryMissions;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_TemplateMission> TemplateMissions;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_TemplateMission> ScriptedMissions;

	// UI images as soft refs
	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	TSoftObjectPtr<UTexture2D> CampaignImage;
	
	FS_Campaign() {
		Name = "";
		Description = "";
		Situation = "";

		System = "";
		Region = "";
		MainImage = "";

		bScripted = false;
		bSequential = false;

		bAvailable = false;
		bCompleted = false;

		ActionSize = 0;
		CombatantSize = 0;
		Index = 0;
	}
};

// Structure to represent a flat entry in the ListView
USTRUCT(BlueprintType)
struct FS_OOBFlatEntry
{
    GENERATED_BODY()

       UPROPERTY(BlueprintReadWrite)
    int32 Id;

    UPROPERTY(BlueprintReadWrite)
    int32 ParentId;

    UPROPERTY(BlueprintReadWrite)
    FString DisplayName;

    UPROPERTY(BlueprintReadWrite)
    int32 IndentLevel;

    UPROPERTY(BlueprintReadWrite)
    ECOMBATGROUP_TYPE GroupType;

	FS_OOBFlatEntry() {
		IndentLevel  = 0;
		ParentId = -1;
		Id = -1;
		DisplayName = "";
		GroupType = ECOMBATGROUP_TYPE::NONE;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString DisplayName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Regnum;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBUnit() {
		Name = "";
		DisplayName = "";
		Region = "";
		Regnum = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::NONE;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBBatteryUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBBatteryUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::BATTERY;
		ParentType = ECOMBATGROUP_TYPE::BATTERY;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBStationUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBStationUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::STATION;
		ParentType = ECOMBATGROUP_TYPE::STATION;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBInfrastructureUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBInfrastructureUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::NONE;
		ParentType = ECOMBATGROUP_TYPE::INFRASTRUCTURE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBTransportUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBTransportUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::NONE;
		ParentType = ECOMBATGROUP_TYPE::TRANSPORT;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBStarbaseUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBStarbaseUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::STARBASE;
		ParentType = ECOMBATGROUP_TYPE::STARBASE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBMinefieldUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBMinefieldUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::MINE;
		ParentType = ECOMBATGROUP_TYPE::MINEFIELD;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBFighterUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Design;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Count;

	FS_OOBFighterUnit() {
		Name = "";
		Region = "";
		ParentId = 0;
		Count = -1;
		Type = ECOMBATUNIT_TYPE::NONE;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};


USTRUCT(BlueprintType)
struct FS_OOBLanding : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBFighterUnit> Unit;
	
	FS_OOBLanding() {	
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::LCA_SQUADRON;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};


USTRUCT(BlueprintType)
struct FS_OOBFighter : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBFighterUnit> Unit;
	
	FS_OOBFighter() {	
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::FIGHTER_SQUADRON;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBAttack : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBFighterUnit> Unit;
	
	FS_OOBAttack() {		
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::ATTACK_SQUADRON;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBIntercept : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBFighterUnit> Unit;
	
	FS_OOBIntercept() {		
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::INTERCEPT_SQUADRON;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBStarbase : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBIntercept> Intercept;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBAttack> Attack;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBFighter> Fighter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBLanding> Landing;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBStarbaseUnit> Unit;
	
	FS_OOBStarbase() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::STARBASE;
		ParentType = ECOMBATGROUP_TYPE::BATTALION;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBStation : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBIntercept> Intercept;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBAttack> Attack;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBFighter> Fighter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBLanding> Landing;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBStationUnit> Unit;
	
	FS_OOBStation() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::STATION;
		ParentType = ECOMBATGROUP_TYPE::BATTALION;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBBattery : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBMinefieldUnit> Unit;
	
	FS_OOBBattery() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::BATTERY;
		ParentType = ECOMBATGROUP_TYPE::BATTALION;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBInfrastructure : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBInfrastructureUnit> Unit;

	FS_OOBInfrastructure() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::TRANSPORT;
		ParentType = ECOMBATGROUP_TYPE::CIVILIAN;
		Empire = EEMPIRE_NAME::Unknown;
	}
};
USTRUCT(BlueprintType)
struct FS_OOBTransport : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBStation> Station;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBStarbase> Starbase;

	FS_OOBTransport() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::TRANSPORT;
		ParentType = ECOMBATGROUP_TYPE::CIVILIAN;
		Empire = EEMPIRE_NAME::Unknown;
	}
};
USTRUCT(BlueprintType)
struct FS_OOBCivilian : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;

	FS_OOBCivilian() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::CIVILIAN;
		ParentType = ECOMBATGROUP_TYPE::FORCE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBBattalion : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBBattery> Battery;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBStation> Station;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBStarbase> Starbase;

	FS_OOBBattalion() {	
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::BATTALION;
		ParentType = ECOMBATGROUP_TYPE::FORCE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBMinefield : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBMinefieldUnit> Unit;
	
	FS_OOBMinefield() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::MINEFIELD;
		ParentType = ECOMBATGROUP_TYPE::FORCE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBWing : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBIntercept> Intercept;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBAttack> Attack;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBFighter> Fighter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBLanding> Landing;
	
	FS_OOBWing() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::WING;
		ParentType = ECOMBATGROUP_TYPE::CARRIER_GROUP;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBBattle : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBUnit> Unit;
	
	FS_OOBBattle() {	
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::BATTLE_GROUP;
		ParentType = ECOMBATGROUP_TYPE::FLEET;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBDestroyer : public FTableRowBase {
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBUnit> Unit;
	
	FS_OOBDestroyer() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::DESTROYER_SQUADRON;
		ParentType = ECOMBATGROUP_TYPE::FLEET;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBCarrier : public FTableRowBase {
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBWing> Wing;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBIntercept> Intercept;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBAttack> Attack;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBFighter> Fighter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBLanding> Landing;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray <FS_OOBUnit> Unit;

	FS_OOBCarrier() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::CARRIER_GROUP;
		ParentType = ECOMBATGROUP_TYPE::FLEET;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBFleet : public FTableRowBase {
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBCarrier> Carrier;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBDestroyer> Destroyer;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBBattle> Battle;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBMinefield> Minefield;
	
	FS_OOBFleet() {
		Id = 0;
		Iff = -1;
		ParentId = 0;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::FLEET;
		ParentType = ECOMBATGROUP_TYPE::FORCE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_OOBForce : public FTableRowBase {
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location = FVector::Zero();
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBFleet> Fleet;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBBattalion> Battalion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBCivilian> Civilian;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBTransport> Transport;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_OOBInfrastructure> Infrastructure;
	
	FS_OOBForce() {
		
		Id = 0; 
		Iff = -1;
		Name = "";
		Region = "";
		Intel = EIntel::KNOWN;
		Type = ECOMBATGROUP_TYPE::FORCE;
		Empire = EEMPIRE_NAME::Unknown;
	}
};

USTRUCT(BlueprintType)
struct FS_CombatGroupUnit : public FTableRowBase {
	GENERATED_BODY()
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitRegnum;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitRegion;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitClass;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitDesign;	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString UnitSkin;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector UnitLoc;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int UnitCount;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int UnitDamage;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int UnitDead;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int UnitHeading;

	FS_CombatGroupUnit() {
		UnitName = "";
		UnitRegnum = "";
		UnitRegion = "";
		UnitClass = "";
		UnitDesign = "";
		UnitSkin = "";

		UnitLoc = FVector::ZeroVector;
		UnitCount = 0;
		UnitDamage = 0;
		UnitDead = 0;
		UnitHeading = 0;
	}
};

USTRUCT(BlueprintType)
struct FS_DisplayElement : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bShowUnit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATUNIT_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Location;
	
	FS_DisplayElement() {
		bShowUnit = false;
		Name = "";
		Empire = EEMPIRE_NAME::Unknown;
		Type = ECOMBATUNIT_TYPE::NONE;
		Location = ""; 
	}
};
USTRUCT(BlueprintType)
struct FS_DisplayUnit : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool bShowUnit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME Empire;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Location;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	UUserWidget* Widget;
	
	FS_DisplayUnit() {
		bShowUnit = false;
		Name = "";
		Empire = EEMPIRE_NAME::Unknown;
		Type = ECOMBATGROUP_TYPE::NONE;
		Location = ""; 
		Widget = nullptr;
	}
};

USTRUCT(BlueprintType)
struct FS_CombatGroup : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Id;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Name;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString DisplayName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EIntel Intel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Iff;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EEMPIRE_NAME EmpireId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString System;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Region;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Location;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	ECOMBATGROUP_TYPE ParentType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ParentId;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int UnitIndex;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FS_CombatGroupUnit> Unit;

	FS_CombatGroup() {
		Id =  0;

		Name = "";
		DisplayName = "";
		Iff = -1;
		System = "";
		Region = "";

		Type = ECOMBATGROUP_TYPE::NONE;
		EmpireId = EEMPIRE_NAME::Unknown;
		ParentType = ECOMBATGROUP_TYPE::NONE;
		Intel = EIntel::KNOWN;
		Location = FVector::ZeroVector;
		ParentId = 0;
		//EmpireId = 0;
		UnitIndex = 0;
	}

	// Determines if this group is a unit (no subgroups)
	bool IsUnit() const {
		return Unit.Num() > 0;
	}

	// Equality check for tree matching
	bool MatchesParent(int InParentId) const {
		return ParentId == InParentId;
	}
};

USTRUCT(BlueprintType)
struct FRankInfo : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	int32 RankId = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString Name;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString Abrv;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString Desc;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString AwardText;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString GrantSoundId;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString LargeImageId;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	FString SmallImageId;

	// Sound should be a soft object pointer
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rank")
	TSoftObjectPtr<USoundBase> GrantSound;

	// UI images as soft refs
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rank")
	TSoftObjectPtr<UTexture2D> LargeImage;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Rank")
	TSoftObjectPtr<UTexture2D> SmallImage;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	int32 GrantedShipClasses = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Rank")
	int32 TotalPoints = 0;
};

USTRUCT(BlueprintType)
struct FMedalInfo : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	int32 MedalId = 0; // Authored bit flag, never an ordinal index.

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 MinRank = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 MaxRank = MAX_int32;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 RequiredAwards = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 MinShipClass = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 MaxShipClass = MAX_int32;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 TotalPoints = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 MissionPoints = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 TotalMissions = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 Kills = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 Lost = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 Collision = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	int32 Lottery = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal|Eligibility")
	bool bEligibilityConfigured = false;



	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString Name;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString Desc;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString AwardText;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString LargeImageId;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString SmallImageId;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	FString GrantSoundId;

	// Sound should be a soft object pointer
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Medal")
	TSoftObjectPtr<USoundBase> GranSound;

	// UI images as soft refs
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Medal")
	TSoftObjectPtr<UTexture2D> LargeImage;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Medal")
	TSoftObjectPtr<UTexture2D> SmallImage;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	int32 CampaignId = 0;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	bool bCampaignCompleteRequired = false;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	bool bDynamicCampaignOnly = false;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category = "Medal")
	bool bCeremony = true;
};

USTRUCT(BlueprintType)
struct FSystemState
{
	GENERATED_BODY()

	UPROPERTY() FName SystemName;      // key
	UPROPERTY() int32 OwnerIff = 0;    // or EFactionId
	UPROPERTY() float Influence = 1.f; // optional
	UPROPERTY() bool bContested = false;
};

USTRUCT()
struct FCampaignMissionReq
{
	GENERATED_BODY()

	UPROPERTY() int32 MissionType = 0;              // map to your mission enum/int
	UPROPERTY() uint64 StartUniverseSeconds = 0;    // absolute universe time
	UPROPERTY() int32 OwningIff = -1;

	// �Primary group� in SS terms:
	UPROPERTY() int32 PrimaryGroupId = -1;
	UPROPERTY() ECOMBATGROUP_TYPE PrimaryGroupType = ECOMBATGROUP_TYPE::UNKNOWN;

	// Optional objective group:
	UPROPERTY() int32 ObjectiveGroupId = -1;
	UPROPERTY() ECOMBATGROUP_TYPE ObjectiveGroupType = ECOMBATGROUP_TYPE::UNKNOWN;

	// Optional: for scripted/template missions
	UPROPERTY() FName ScriptRowName = NAME_None;
	UPROPERTY() FString ScriptText;

	UPROPERTY() FString ObjectiveText;

	UPROPERTY() EMissionPrimaryDomain Domain = EMissionPrimaryDomain::Fighter;
};

////////////////////////////////////////////////////////////////////////////////////////////////
// AUDIO SETTINGS
////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT(BlueprintType)
struct FStarshatterAudioConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Audio", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MasterVolume = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Audio", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float MusicVolume = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Audio", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float EffectsVolume = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Audio", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float VoiceVolume = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Audio", meta = (ClampMin = "0", ClampMax = "3"))
	int32 SoundQuality = 1;
};

////////////////////////////////////////////////////////////////////////////////////////////////
// VIDEO SETTINGS
////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT(BlueprintType)
struct FStarshatterVideoConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	int32 Width = 1920;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	int32 Height = 1080;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bFullscreen = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	int32 MaxTextureSize = 2048;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video", meta = (ClampMin = "32", ClampMax = "224"))
	int32 GammaLevel = 128;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bShadows = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bSpecularMaps = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bBumpMaps = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bLensFlare = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bCorona = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bNebula = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	int32 DustLevel = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	int32 TerrainDetailIndex = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Video")
	bool bTerrainTextures = true;
};

////////////////////////////////////////////////////////////////////////////////////////////////
// CONTROL SETTINGS (NON-KEY BINDINGS)
////////////////////////////////////////////////////////////////////////////////////////////////

UENUM(BlueprintType)
enum class EStarshatterControlModel : uint8
{
	Arcade     UMETA(DisplayName = "Arcade"),
	FlightSim  UMETA(DisplayName = "Flight Simulator"),
	Hybrid     UMETA(DisplayName = "Hybrid")
};

USTRUCT(BlueprintType)
struct FStarshatterControlsConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls")
	EStarshatterControlModel ControlModel = EStarshatterControlModel::FlightSim;

	// Joystick
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Joystick")
	int32 JoystickIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Joystick")
	int32 ThrottleAxis = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Joystick")
	int32 RudderAxis = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Joystick", meta = (ClampMin = "0", ClampMax = "10"))
	int32 JoystickSensitivity = 5;

	// Mouse
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Mouse", meta = (ClampMin = "0", ClampMax = "50"))
	int32 MouseSensitivity = 25;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Controls|Mouse")
	bool bMouseInvert = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////
// INPUT ACTIONS (ENHANCED INPUT)
////////////////////////////////////////////////////////////////////////////////////////////////

UENUM(BlueprintType)
enum class EStarshatterInputAction : uint8
{
	// ------------------------------------------------------------
	// CORE / META
	// ------------------------------------------------------------
	None					UMETA(DisplayName = "None"),                 // None

	ExitGame                UMETA(DisplayName = "Exit Game"),            // legacy KEY_EXIT
	Pause                   UMETA(DisplayName = "Pause"),                // legacy KEY_PAUSE

	// ------------------------------------------------------------
	// TIME
	// ------------------------------------------------------------
	TimeCompress            UMETA(DisplayName = "Time Compress"),        // legacy KEY_TIME_COMPRESS
	TimeExpand              UMETA(DisplayName = "Time Expand"),          // legacy KEY_TIME_EXPAND
	TimeSkip                UMETA(DisplayName = "Time Skip"),            // legacy KEY_TIME_SKIP

	// ------------------------------------------------------------
	// FLIGHT / MOTION
	// ------------------------------------------------------------
	PitchUp                 UMETA(DisplayName = "Pitch Up"),             // legacy KEY_PITCH_UP
	PitchDown               UMETA(DisplayName = "Pitch Down"),           // legacy KEY_PITCH_DOWN
	YawLeft                 UMETA(DisplayName = "Yaw Left"),             // legacy KEY_YAW_LEFT
	YawRight                UMETA(DisplayName = "Yaw Right"),            // legacy KEY_YAW_RIGHT
	RollLeft                UMETA(DisplayName = "Roll Left"),            // legacy KEY_ROLL_LEFT
	RollRight               UMETA(DisplayName = "Roll Right"),           // legacy KEY_ROLL_RIGHT

	// Translational thrusters / strafe (legacy PLUS/MINUS axes)
	PlusX                   UMETA(DisplayName = "Translate +X"),         // legacy KEY_PLUS_X
	MinusX                  UMETA(DisplayName = "Translate -X"),         // legacy KEY_MINUS_X
	PlusY                   UMETA(DisplayName = "Translate +Y"),         // legacy KEY_PLUS_Y
	MinusY                  UMETA(DisplayName = "Translate -Y"),         // legacy KEY_MINUS_Y
	PlusZ                   UMETA(DisplayName = "Translate +Z"),         // legacy KEY_PLUS_Z
	MinusZ                  UMETA(DisplayName = "Translate -Z"),         // legacy KEY_MINUS_Z

	// Primary �actions� (legacy KEY_ACTION_0/1)
	Action0                 UMETA(DisplayName = "Action 0"),
	Action1                 UMETA(DisplayName = "Action 1"),

	// Throttle
	ThrottleUp              UMETA(DisplayName = "Throttle Up"),          // legacy KEY_THROTTLE_UP
	ThrottleDown            UMETA(DisplayName = "Throttle Down"),        // legacy KEY_THROTTLE_DOWN
	ThrottleZero            UMETA(DisplayName = "Throttle Zero"),        // legacy KEY_THROTTLE_ZERO
	ThrottleFull            UMETA(DisplayName = "Throttle Full"),        // legacy KEY_THROTTLE_FULL
	Augmenter               UMETA(DisplayName = "Augmenter"),            // legacy KEY_AUGMENTER
	FlcsModeAuto            UMETA(DisplayName = "FLCS Mode Auto"),       // legacy KEY_FLCS_MODE_AUTO
	CommandMode             UMETA(DisplayName = "Command Mode"),         // legacy KEY_COMMAND_MODE

	// ------------------------------------------------------------
	// WEAPONS / COMBAT
	// ------------------------------------------------------------
	CyclePrimary            UMETA(DisplayName = "Cycle Primary Weapon"),   // legacy KEY_CYCLE_PRIMARY
	CycleSecondary          UMETA(DisplayName = "Cycle Secondary Weapon"), // legacy KEY_CYCLE_SECONDARY

	// If you actually support these in gameplay, keep them:
	FirePrimary             UMETA(DisplayName = "Fire Primary"),
	FireSecondary           UMETA(DisplayName = "Fire Secondary"),

	Decoy                   UMETA(DisplayName = "Decoy / Countermeasure"),// legacy KEY_DECOY

	// ------------------------------------------------------------
	// TARGETING
	// ------------------------------------------------------------
	LockTarget              UMETA(DisplayName = "Lock Target"),           // legacy KEY_LOCK_TARGET
	LockThreat              UMETA(DisplayName = "Lock Threat"),           // legacy KEY_LOCK_THREAT
	LockClosestShip         UMETA(DisplayName = "Lock Closest Ship"),     // legacy KEY_LOCK_CLOSEST_SHIP
	LockClosestThreat       UMETA(DisplayName = "Lock Closest Threat"),   // legacy KEY_LOCK_CLOSEST_THREAT
	LockHostileShip         UMETA(DisplayName = "Lock Hostile Ship"),     // legacy KEY_LOCK_HOSTILE_SHIP
	LockHostileThreat       UMETA(DisplayName = "Lock Hostile Threat"),   // legacy KEY_LOCK_HOSTILE_THREAT

	TargetNext              UMETA(DisplayName = "Target Next"),
	TargetPrevious          UMETA(DisplayName = "Target Previous"),

	CycleSubtarget          UMETA(DisplayName = "Cycle Subtarget"),       // legacy KEY_CYCLE_SUBTARGET
	PrevSubtarget           UMETA(DisplayName = "Previous Subtarget"),    // legacy KEY_PREV_SUBTARGET

	TargetPadlock           UMETA(DisplayName = "Target Padlock"),        // legacy KEY_TARGET_PADLOCK

	// ------------------------------------------------------------
	// NAV / SHIP SYSTEMS
	// ------------------------------------------------------------
	GearToggle              UMETA(DisplayName = "Gear Toggle"),           // legacy KEY_GEAR_TOGGLE
	NavlightToggle          UMETA(DisplayName = "Nav Light Toggle"),      // legacy KEY_NAVLIGHT_TOGGLE
	AutoNav                 UMETA(DisplayName = "Auto Nav"),              // legacy KEY_AUTO_NAV
	DropOrbit               UMETA(DisplayName = "Drop Orbit"),            // legacy KEY_DROP_ORBIT

	ShieldsUp               UMETA(DisplayName = "Shields Up"),            // legacy KEY_SHIELDS_UP
	ShieldsDown             UMETA(DisplayName = "Shields Down"),          // legacy KEY_SHIELDS_DOWN
	ShieldsFull             UMETA(DisplayName = "Shields Full"),          // legacy KEY_SHIELDS_FULL
	ShieldsZero             UMETA(DisplayName = "Shields Zero"),          // legacy KEY_SHIELDS_ZERO

	// ------------------------------------------------------------
	// SENSORS / EMCON
	// ------------------------------------------------------------
	SensorMode              UMETA(DisplayName = "Sensor Mode"),           // legacy KEY_SENSOR_MODE
	SensorGroundMode        UMETA(DisplayName = "Sensor Ground Mode"),    // legacy KEY_SENSOR_GROUND_MODE
	LaunchProbe             UMETA(DisplayName = "Launch Probe"),          // legacy KEY_LAUNCH_PROBE
	SensorRangeMinus        UMETA(DisplayName = "Sensor Range -"),        // legacy KEY_SENSOR_RANGE_MINUS
	SensorRangePlus         UMETA(DisplayName = "Sensor Range +"),        // legacy KEY_SENSOR_RANGE_PLUS
	EmconMinus              UMETA(DisplayName = "EMCON -"),               // legacy KEY_EMCON_MINUS
	EmconPlus               UMETA(DisplayName = "EMCON +"),               // legacy KEY_EMCON_PLUS

	// ------------------------------------------------------------
	// CAMERA
	// ------------------------------------------------------------
	CameraNextView          UMETA(DisplayName = "Next Camera View"),

	CamBridge               UMETA(DisplayName = "Bridge Camera"),         // legacy KEY_CAM_BRIDGE
	CamVirt                 UMETA(DisplayName = "Virtual Camera"),        // legacy KEY_CAM_VIRT
	CamChase                UMETA(DisplayName = "Chase Camera"),          // legacy KEY_CAM_CHASE
	CamDrop                 UMETA(DisplayName = "Drop Camera"),           // legacy KEY_CAM_DROP
	CamExtern               UMETA(DisplayName = "External Camera"),       // legacy KEY_CAM_EXTERN

	CameraChase             UMETA(DisplayName = "Chase Camera (Alt)"),
	CameraExternal          UMETA(DisplayName = "External Camera (Alt)"),
	CameraZoomIn            UMETA(DisplayName = "Zoom In"),
	CameraZoomOut           UMETA(DisplayName = "Zoom Out"),
	ZoomWide                UMETA(DisplayName = "Zoom Wide"),             // legacy KEY_ZOOM_WIDE

	// Optional: external camera manipulation (legacy had these)
	CamCycleObject          UMETA(DisplayName = "Cycle Camera Object"),   // legacy KEY_CAM_CYCLE_OBJECT
	CamExtPlusAz            UMETA(DisplayName = "External Cam +Az"),      // legacy KEY_CAM_EXT_PLUS_AZ
	CamExtMinusAz           UMETA(DisplayName = "External Cam -Az"),      // legacy KEY_CAM_EXT_MINUS_AZ
	CamExtPlusEl            UMETA(DisplayName = "External Cam +El"),      // legacy KEY_CAM_EXT_PLUS_EL
	CamExtMinusEl           UMETA(DisplayName = "External Cam -El"),      // legacy KEY_CAM_EXT_MINUS_EL
	CamExtPlusRange         UMETA(DisplayName = "External Cam +Range"),   // legacy KEY_CAM_EXT_PLUS_RANGE
	CamExtMinusRange        UMETA(DisplayName = "External Cam -Range"),   // legacy KEY_CAM_EXT_MINUS_RANGE
	CamViewSelection        UMETA(DisplayName = "Camera View Selection"), // legacy KEY_CAM_VIEW_SELECTION
	CamVirtPlusAz           UMETA(DisplayName = "Virtual Cam +Az"),       // legacy KEY_CAM_VIRT_PLUS_AZ
	CamVirtMinusAz          UMETA(DisplayName = "Virtual Cam -Az"),       // legacy KEY_CAM_VIRT_MINUS_AZ
	CamVirtPlusEl           UMETA(DisplayName = "Virtual Cam +El"),       // legacy KEY_CAM_VIRT_PLUS_EL
	CamVirtMinusEl          UMETA(DisplayName = "Virtual Cam -El"),       // legacy KEY_CAM_VIRT_MINUS_EL

	// ------------------------------------------------------------
	// HUD / UI / DIALOGS
	// ------------------------------------------------------------
	HudMode                 UMETA(DisplayName = "HUD Mode"),              // legacy KEY_HUD_MODE
	HudColor                UMETA(DisplayName = "HUD Color"),             // legacy KEY_HUD_COLOR
	HudWarn                 UMETA(DisplayName = "HUD Warnings"),          // legacy KEY_HUD_WARN
	HudInst                 UMETA(DisplayName = "HUD Instrumentation"),   // legacy KEY_HUD_INST

	NavDialog               UMETA(DisplayName = "Navigation Dialog"),     // legacy KEY_NAV_DLG
	WeaponDialog            UMETA(DisplayName = "Weapon Dialog"),         // legacy KEY_WEP_DLG
	FlightDialog            UMETA(DisplayName = "Flight Dialog"),         // legacy KEY_FLT_DLG
	EngineDialog            UMETA(DisplayName = "Engine Dialog"),         // legacy KEY_ENG_DLG
	RadioMenu               UMETA(DisplayName = "Radio Menu"),            // legacy KEY_RADIO_MENU
	QuantumMenu             UMETA(DisplayName = "Quantum Menu"),          // legacy KEY_QUANTUM_MENU

	// MFD
	MFD1                    UMETA(DisplayName = "MFD 1"),                 // legacy KEY_MFD1
	MFD2                    UMETA(DisplayName = "MFD 2"),                 // legacy KEY_MFD2

	// ------------------------------------------------------------
	// MISC / SAFETY / SPECIAL
	// ------------------------------------------------------------
	SelfDestruct            UMETA(DisplayName = "Self Destruct"),          // legacy KEY_SELF_DESTRUCT
	SwapRollYaw             UMETA(DisplayName = "Swap Roll / Yaw"),        // legacy KEY_SWAP_ROLL_YAW

	// ------------------------------------------------------------
	// COMMS
	// ------------------------------------------------------------
	CommAttackTgt           UMETA(DisplayName = "Comm: Attack Target"),    // legacy KEY_COMM_ATTACK_TGT
	CommEscortTgt           UMETA(DisplayName = "Comm: Escort Target"),    // legacy KEY_COMM_ESCORT_TGT
	CommWepFree             UMETA(DisplayName = "Comm: Weapons Free"),     // legacy KEY_COMM_WEP_FREE
	CommWepHold             UMETA(DisplayName = "Comm: Weapons Hold"),     // legacy KEY_COMM_WEP_HOLD
	CommCoverMe             UMETA(DisplayName = "Comm: Cover Me"),         // legacy KEY_COMM_COVER_ME
	CommSkipNav             UMETA(DisplayName = "Comm: Skip Nav"),         // legacy KEY_COMM_SKIP_NAV
	CommReturnToBase        UMETA(DisplayName = "Comm: Return To Base"),   // legacy KEY_COMM_RETURN_TO_BASE
	CommCallInbound         UMETA(DisplayName = "Comm: Call Inbound"),     // legacy KEY_COMM_CALL_INBOUND
	CommRequestPicture      UMETA(DisplayName = "Comm: Request Picture"),  // legacy KEY_COMM_REQUEST_PICTURE
	CommRequestSupport      UMETA(DisplayName = "Comm: Request Support"),  // legacy KEY_COMM_REQUEST_SUPPORT

	// ------------------------------------------------------------
	// CHAT
	// ------------------------------------------------------------
	ChatBroadcast           UMETA(DisplayName = "Chat: Broadcast"),        // legacy KEY_CHAT_BROADCAST
	ChatTeam                UMETA(DisplayName = "Chat: Team"),             // legacy KEY_CHAT_TEAM
	ChatWing                UMETA(DisplayName = "Chat: Wing"),             // legacy KEY_CHAT_WING
	ChatUnit                UMETA(DisplayName = "Chat: Unit"),             // legacy KEY_CHAT_UNIT

	// ------------------------------------------------------------
	// DEBUG
	// ------------------------------------------------------------
	IncStardate             UMETA(DisplayName = "Increase Stardate"),      // legacy KEY_INC_STARDATE
	DecStardate             UMETA(DisplayName = "Decrease Stardate")       // legacy KEY_DEC_STARDATE
};


USTRUCT(BlueprintType)
struct FStarshatterKeyboardConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Keyboard")
	bool bKeyboardEnabled = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Keyboard", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float KeyRepeatDelaySeconds = 0.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Keyboard", meta = (ClampMin = "0.01", ClampMax = "0.50"))
	float KeyRepeatRateSeconds = 0.05f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Keyboard")
	TMap<EStarshatterInputAction, FKey> RemappedKeys;

	// Stable per-binding overrides; separate positive/negative axis mappings remain independent.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Keyboard")
	TMap<FString, FKey> EnhancedBindings;
};

////////////////////////////////////////////////////////////////////////////////////////////////
// INPUT BINDINGS (ENHANCED INPUT�FRIENDLY)
////////////////////////////////////////////////////////////////////////////////////////////////

USTRUCT(BlueprintType)
struct FStarshatterInputBinding
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	EStarshatterInputAction Action = EStarshatterInputAction::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	FKey Key;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	bool bShift = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	bool bCtrl = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	bool bAlt = false;
};

USTRUCT(BlueprintType)
struct FStarshatterKeyMap
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Starshatter|Input")
	TArray<FStarshatterInputBinding> Bindings;
};

static int pkg_id = 1000;
