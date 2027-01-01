/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026.
    All Rights Reserved.
	FF
    FILE:         GameStructs_System.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Unreal-native enums + structs for "ship systems" (components).
    Intended as the shared data model for:
      - DEF ingestion (components.def, ship systems defs)
      - DataTables (static component definitions)
      - Runtime instances (damage, power, cooldowns, ammo, etc.)
*/

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataTable.h"
#include "FreightManifestTypes.h"
#include "GameStructs_System.generated.h"

class UMaterialInterface;

#ifndef SSW_MAX_STORES
#define SSW_MAX_STORES 16
#endif


UENUM(BlueprintType)
enum class EShipEmpire : uint8
{
	NONE		UMETA(DisplayName = "Unknown"),
	Terellian	UMETA(DisplayName = "Terellian Alliance"),
	Marakan		UMETA(DisplayName = "Marakan Hegemony"),
	Independent UMETA(DisplayName = "Independent Systems"),
	Dantari		UMETA(DisplayName = "Dantari Separatists"),
	Zolon		UMETA(DisplayName = "Zolon Empire"),
	Civilian	UMETA(DisplayName = "Civilian"),
	Pirate		UMETA(DisplayName = "Pirate"),
	Neutral     UMETA(DisplayName = "Neutral"),
	All         UMETA(DisplayName = "All"),
};


UENUM(BlueprintType)
enum class EPowerSource : uint8
{
	NONE        UMETA(DisplayName = "None"),

	BATTERY     UMETA(DisplayName = "Battery"),
	AUXILIARY   UMETA(DisplayName = "Auxiliary"),
	FUSION      UMETA(DisplayName = "Fusion"),

	MAX         UMETA(Hidden)
};

UENUM(BlueprintType)
enum class EDriveType : uint8
{
	PLASMA      UMETA(DisplayName = "Plasma"),
	FUSION      UMETA(DisplayName = "Fusion"),
	GREEN       UMETA(DisplayName = "Green/Alien"),
	RED         UMETA(DisplayName = "Red"),
	BLUE        UMETA(DisplayName = "Blue"),
	YELLOW      UMETA(DisplayName = "Yellow"),
	STEALTH     UMETA(DisplayName = "Stealth"),
	UNKNOWN     UMETA(DisplayName = "Unknown"),
};

UENUM(BlueprintType)
enum class EExplosionType : uint8
{
	NONE              UMETA(DisplayName = "None"),

	SHIELD_FLASH      UMETA(DisplayName = "Shield Flash"),
	HULL_FLASH        UMETA(DisplayName = "Hull Flash"),
	BEAM_FLASH        UMETA(DisplayName = "Beam Flash"),
	SHOT_BLAST        UMETA(DisplayName = "Shot Blast"),
	HULL_BURST        UMETA(DisplayName = "Hull Burst"),
	HULL_FIRE         UMETA(DisplayName = "Hull Fire"),
	PLASMA_LEAK       UMETA(DisplayName = "Plasma Leak"),
	SMOKE_TRAIL       UMETA(DisplayName = "Smoke Trail"),
	SMALL_FIRE        UMETA(DisplayName = "Small Fire"),
	SMALL_EXPLOSION   UMETA(DisplayName = "Small Explosion"),
	LARGE_EXPLOSION   UMETA(DisplayName = "Large Explosion"),
	LARGE_BURST       UMETA(DisplayName = "Large Burst"),
	NUKE_EXPLOSION    UMETA(DisplayName = "Nuke Explosion"),
	QUANTUM_FLASH     UMETA(DisplayName = "Quantum Flash"),
	HYPER_FLASH       UMETA(DisplayName = "Hyper Flash"),
	LARGE_EXP         UMETA(DisplayName = "Large Explosion"),
	MAX = 32          UMETA(Hidden),
};

UENUM(BlueprintType)
enum class EShieldType : uint8
{
	UNKNOWN		 UMETA(DisplayName = "Unknown"),
	DEFLECTOR    UMETA(DisplayName = "Deflector"),
	GRAV_SHIELD  UMETA(DisplayName = "Grav Shield"),
	HYPER_SHIELD UMETA(DisplayName = "Hyper Shield")
};

UENUM(BlueprintType)
enum class ESensorMode : uint8
{
	PAS UMETA(DisplayName = "Passive"),
	STD UMETA(DisplayName = "Standard"),
	ACM UMETA(DisplayName = "ACM"),
	GM  UMETA(DisplayName = "Ground Map"),

	PST UMETA(DisplayName = "Passive Track"),
	CST UMETA(DisplayName = "Combat Scan")
};

UENUM(BlueprintType)
enum class EQuantumDriveType : uint8
{
	QUANTUM UMETA(DisplayName = "Quantum"),
	HYPER   UMETA(DisplayName = "Hyper"),
};

UENUM(BlueprintType)
enum class EThrusterPortDir : uint8
{
	LEFT     UMETA(DisplayName = "Left"),
	RIGHT    UMETA(DisplayName = "Right"),
	FORE     UMETA(DisplayName = "Fore"),
	AFT      UMETA(DisplayName = "Aft"),
	TOP      UMETA(DisplayName = "Top"),
	BOTTOM   UMETA(DisplayName = "Bottom"),

	YAW_L    UMETA(DisplayName = "Yaw Left"),
	YAW_R    UMETA(DisplayName = "Yaw Right"),

	PITCH_D  UMETA(DisplayName = "Pitch Down"),
	PITCH_U  UMETA(DisplayName = "Pitch Up"),

	ROLL_L   UMETA(DisplayName = "Roll Left"),
	ROLL_R   UMETA(DisplayName = "Roll Right")
};

UENUM(BlueprintType)
enum class ENavLightType : uint8
{
	WHITE      UMETA(DisplayName = "White"),
	RED        UMETA(DisplayName = "Red"),
	GREEN      UMETA(DisplayName = "Green"),
	BLUE       UMETA(DisplayName = "Blue"),
	YELLOW     UMETA(DisplayName = "Yellow"),
	CYAN       UMETA(DisplayName = "Cyan"),
	MAGENTA    UMETA(DisplayName = "Magenta"),
	AMBER      UMETA(DisplayName = "Amber")
};

UENUM(BlueprintType)
enum class EShipNavLightMode : uint8
{
	Steady     UMETA(DisplayName = "Steady"),
	Sequence   UMETA(DisplayName = "Sequence"),
	Blink      UMETA(DisplayName = "Blink"),
	Pulse      UMETA(DisplayName = "Pulse"),
	Strobe     UMETA(DisplayName = "Strobe")
};

UENUM(BlueprintType)
enum class EWeaponType : uint8
{
	Primary UMETA(DisplayName = "PRIMARY"),
	Missile UMETA(DisplayName = "MISSILE"),
	Drone   UMETA(DisplayName = "DRONE"),
	Beam    UMETA(DisplayName = "BEAM"),
	Unknown UMETA(DisplayName = "UNKNOWN")
};

UENUM(BlueprintType)
enum class EComputerType : uint8
{
	UNKNOWN = 0		UMETA(DisplayName = "Unknown"),
	AVIONICS = 1	UMETA(DisplayName = "Avionics"),
	FLIGHT = 2		UMETA(DisplayName = "Flight Control"),
	TACTICAL = 3	UMETA(DisplayName = "Tactical"),
	COMMUNICATIONS = 4 UMETA(DisplayName = "Communications")
};

UENUM(BlueprintType)
enum class EShipCategory : uint8
{
	Unknown     UMETA(DisplayName = "Unknown"),
	Station     UMETA(DisplayName = "Station"),
	Building    UMETA(DisplayName = "Building"),
	CapitalShip UMETA(DisplayName = "Capital Ship"),
	Fighter     UMETA(DisplayName = "Fighter"),
	Shuttle     UMETA(DisplayName = "Shuttle"),
	Transport   UMETA(DisplayName = "Transport"),
	Platform    UMETA(DisplayName = "Platform"),
	Hulk        UMETA(DisplayName = "Destroyed"),
};

UENUM(BlueprintType)
enum class EFLCSMode : uint8
{
	MANUAL     UMETA(DisplayName = "Manual"),
	AUTO       UMETA(DisplayName = "Auto"),
	HELM       UMETA(DisplayName = "Helm")
};



UENUM(BlueprintType)
enum class ESteerAIType : uint8
{
	NONE      UMETA(DisplayName = "None"),
	SHIP      UMETA(DisplayName = "Ship"),
	SEEKER    UMETA(DisplayName = "Seeker"),
	FIGHTER   UMETA(DisplayName = "Fighter"),
	STARSHIP  UMETA(DisplayName = "Starship"),
	GROUND    UMETA(DisplayName = "Ground"),
	DROPSHIP  UMETA(DisplayName = "Drop Ship"),
	NAV       UMETA(DisplayName = "Nav"),
};

USTRUCT(BlueprintType)
struct FWeaponDesign : public FTableRowBase
{
	GENERATED_BODY()

	// -------------------------
	// Identity / classification
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Type = 0;                 // legacy: design->type (auto-increment)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EWeaponType Kind = EWeaponType::Unknown; // primary/missile/drone/beam

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;                   // legacy: design->name (unique key you will likely use as row name)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Group;                  // legacy: design->group

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Description;            // legacy: design->description (already localized in legacy)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bSecret = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bDrone = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bPrimary = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bBeam = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bFlak = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Guided = 0;               // legacy int

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bSelfAiming = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bSyncro = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Value = 0;

	// legacy: "decoy" string resolved to ShipDesign::ClassForName -> int
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 DecoyType = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bProbe = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 TargetType = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bVisibleStores = false;

	// -------------------------
	// Stores / barrels
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 NStores = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 NBarrels = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> MuzzlePoints;   // legacy muzzle_pts[MAX_STORES]

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> Attachments;    // legacy attachments[MAX_STORES]

	// -------------------------
	// Timing / ammo / energy
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RechargeRate = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RefireDelay = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SalvoDelay = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Charge = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MinCharge = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Ammo = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 RippleCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Capacity = 100.0f;

	// -------------------------
	// Carry / damage
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float CarryMass = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float CarryResist = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Damage = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    float MiningTonnesPerSecond = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 DamageType = 0;           // legacy DMG_NORMAL/EMP/POWER

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Penetration = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float LethalRadius = 500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Integrity = 100.0f;

	// -------------------------
	// Ballistics / flight
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Speed = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Life = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Mass = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Drag = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Thrust = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RollRate = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float PitchRate = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float YawRate = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RollDrag = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float PitchDrag = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float YawDrag = 0.0f;

	// Computed/constraints (legacy also computed max_range/max_track if 0)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MinRange = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MaxRange = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float MaxTrack = 0.0f;

	// -------------------------
	// Visuals / sizes / scaling
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 GraphicType = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Width = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Length = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Scale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ExplosionScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Light = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FColor LightColor = FColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float FlashScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float FlareScale = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TrailLength = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TrailWidth = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TrailDim = 0.0f;

	// Legacy asset ids (strings). You can later resolve in a runtime loader.
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Beauty;        // design->beauty (texture)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Bitmap;        // design->bitmap or first animation frame (texture)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Turret;        // turret model path

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString TurretBase;    // turret base model path

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Model;         // shot model path

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Projectile;    // Fired projectile BP; independent of carried model.

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Trail;         // trail texture

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Flash;         // flash texture

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Flare;         // flare texture

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Sound;         // sound id/path

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SoundMinDistance = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SoundMaxDistance = 100000.0f;

	// Animation frames (legacy up to 16; UE only used first)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FString> AnimFrames;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 AnimLength = 0;

	// -------------------------
	// Aiming / turret
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float FiringCone = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimAzMax = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimAzMin = -1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimAzRest = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimElMax = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimElMin = -1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AimElRest = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SlewRate = 0.0f;      // legacy default 60*DEGREES

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 TurretAxis = 0;

	// -------------------------
	// Spread
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SpreadAz = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float SpreadEl = 0.0f;

	// -------------------------
	// Detonation / children
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float DetRange = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 DetCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float DetSpread = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DetChild; // legacy design->det_child

	// -------------------------
	// Eject vector
	// -------------------------
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Eject = FVector(0.0f, -100.0f, 0.0f);

	// -------------------------
	// Provenance
	// -------------------------
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;

	// -------------------------
	// Helpers (optional)
	// -------------------------
	void NormalizeFixedArrays()
	{
		// Legacy behavior: fixed MAX_STORES arrays.
		// Keep counters sane:
		NBarrels = FMath::Clamp(NBarrels, 0, SSW_MAX_STORES);
		NStores = FMath::Clamp(NStores, 0, SSW_MAX_STORES);

		// Force fixed size:
		MuzzlePoints.SetNumZeroed(SSW_MAX_STORES);
		Attachments.SetNumZeroed(SSW_MAX_STORES);
	}
};

USTRUCT(BlueprintType)
struct FSystemSubcomponent
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FString Name;
};

USTRUCT(BlueprintType)
struct FSystemSubcomponentRequirement
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="1"))
    int32 Quantity = 0;
};

USTRUCT(BlueprintType)
struct FComponentDesign
{
	GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) double PerformanceMultiplier = 1.0;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) double PowerDemandMultiplier = 1.0;

    /** Authored price in credits for level I. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0"))
    int64 BaseCost = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float RepairTime = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ReplaceTime = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    bool bFieldRepairable = true;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    bool bFieldUpgradable = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Spares = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Affects = 0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    TArray<FSystemSubcomponentRequirement> Subcomponents;
};

USTRUCT(BlueprintType)
struct FSystemComponentGrade
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadOnly) double PerformanceMultiplier = 1.0;
    UPROPERTY(EditAnywhere, BlueprintReadOnly) double PowerDemandMultiplier = 1.0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    int32 Level = 0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    double RepairScale = 0.0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly)
    double ReplacementScale = 0.0;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, meta=(ClampMin="0.01"))
    double PriceMultiplier = 1.0;
};

USTRUCT(BlueprintType)
struct FSystemDesign : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FComponentDesign> Components;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
    TArray<FSystemComponentGrade> ComponentGrades;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FNavLightBeacon
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name = TEXT("Nav Light");

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FRotator LocalRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	ENavLightType Type = ENavLightType::WHITE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FLinearColor Color = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Intensity = 1200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Radius = 200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EShipNavLightMode Mode = EShipNavLightMode::Blink;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float BlinkInterval = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float PhaseOffset = 0.0f;
};

USTRUCT(BlueprintType)
struct FShipNavLight
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Legacy defaults:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Scale = 1.0f;      // dscale (navlight visual scale, not ship scale)

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Period = 10.0f;

	// Beacons (up to NavLight::MAX_LIGHTS in legacy)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FNavLightBeacon> Beacons;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FThrusterPort
{
	GENERATED_BODY()

	// Legacy directional type
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EThrusterPortDir Direction = EThrusterPortDir::AFT;

	// Human readable identifier:
	// "port_left"
	// "retro_left"
	// "nose_upper"
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName PointName = NAME_None;

	// Optional skeletal mesh socket
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName SocketName = NAME_None;

	// Local ship-space location
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	// Local orientation
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FRotator Rotation = FRotator::ZeroRotator;

	// Legacy fire flags
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Fire = 0;

	// Legacy port scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float PortScale = 1.0f;

	// Niagara scaling
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float FlareScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TrailScale = 1.0f;

	// Niagara/audio multipliers
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float IntensityMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AudioMultiplier = 1.0f;

	// Niagara color
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FLinearColor ThrusterColor = FLinearColor::White;

	// Visual toggles
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bShowFlare = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bShowTrail = true;

	// Runtime-only burn state
	float Burn = 0.0f;
};

USTRUCT(BlueprintType)
struct FShipThruster
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EDriveType Type = EDriveType::UNKNOWN;

	// Legacy defaults: thrust=100, tscale=1
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Thrust = 100.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ThrusterScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FThrusterPort> Ports;

	// Legacy: SetSourceIndex(reactors.size()-1)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	// Blueprint/DataTable friendly:
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipFarcaster
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Legacy defaults: capacity=300e3, consumption=15e3
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Capacity = 300000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Consumption = 15000.0;

	// Legacy: loc scaled by ship scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	// Legacy: size scaled by ship scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	// Legacy: SetStartPoint/SetEndPoint (scaled)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector StartPoint = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector EndPoint = FVector::ZeroVector;

	// Legacy: up to Farcaster::NUM_APPROACH_PTS
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> ApproachPoints;

	// Legacy: caster->SetSourceIndex(reactors.size()-1)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double CycleTime = 10.0;

	// Blueprint/DataTable friendly:
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipQuantum
{
	GENERATED_BODY()

	// Legacy: design_name
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Legacy: abrv
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	// Legacy: type/subtype
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EQuantumDriveType Type = EQuantumDriveType::QUANTUM;

	// Legacy defaults: capacity=250e3, consumption=1e3
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Capacity = 250000.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	double Consumption = 1000.0;

	// Legacy: loc scaled by ship scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	// Legacy: size scaled by ship scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	// Legacy: countdown/jump_time default 5
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Countdown = 5.0f;

	// Legacy: SetSourceIndex(reactors.size()-1)
	// Store it so runtime wiring can resolve it later:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	// Blueprint/DataTable friendly:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Emcon1 = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Emcon2 = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Emcon3 = -1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipPower : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString  DesignName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString PName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString PAbrv;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EPowerSource Type;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   SType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   EType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   Emcon1;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   Emcon2;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   Emcon3;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int   ExplosionType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Output;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Fuel;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Size;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Hull;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Loc;

	FShipPower() {
		DesignName = "";
		PName = "";
		PAbrv = "";
		Type = EPowerSource::NONE;
		SType = 0;
		EType = 0;
		Emcon1 = -1;
		Emcon2 = -1;
		Emcon3 = -1;
		ExplosionType = 0;


		Output = 1000.0f;
		Fuel = 0.0f;
		Size = 0.0f;
		Hull = 0.5f;
		Loc = FVector::ZeroVector;
	}
};

USTRUCT(BlueprintType)
struct FDrivePort
{
	GENERATED_BODY()

	// ------------------------------------------------------------
	// Identification
	// ------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString PointName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString SocketName;

	// ------------------------------------------------------------
	// Local transform
	// ------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FRotator Rotation = FRotator::ZeroRotator;

	// ------------------------------------------------------------
	// Visual scaling
	// ------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float FlareScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float TrailScale = 1.0f;

	// ------------------------------------------------------------
	// Visibility controls
	// ------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bShowFlare = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bShowTrail = true;

	// ------------------------------------------------------------
	// Unreal Niagara / FX controls
	// ------------------------------------------------------------

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FLinearColor EngineColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float IntensityMultiplier = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AudioMultiplier = 1.0f;

	// ------------------------------------------------------------
	// Runtime state
	// ------------------------------------------------------------

	UPROPERTY(Transient)
	float CurrentIntensity = 0.0f;
};

USTRUCT(BlueprintType)
struct FShipDrive
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Abbrev;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString DesignName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EDriveType Type = EDriveType::UNKNOWN;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) float Thrust = 1.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float Augmenter = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float DriveScale = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FVector Location = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float Size = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float HullFactor = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 ExplosionType = 0;

	// Blueprint/DataTable friendly:
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowTrail = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FDrivePort> Ports;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString SourceFile;
};

USTRUCT(BlueprintType)
struct FFlightDeckSlot
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	// Legacy: DWORD filter (bitmask)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 FilterMask = 0xF;
};

USTRUCT(BlueprintType)
struct FShipFlightDeck
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Deck role flags (legacy mutually exclusive usage: launch else recovery)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bLaunchDeck = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bRecoveryDeck = false;

	// Legacy: azimuth (may be in degrees depending on legacy 'degrees' flag)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AzimuthRadians = 0.0f;

	// Legacy: deck->Mount(loc,size,hull)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	// Legacy: start/end/cam/box (scaled)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector StartPoint = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector EndPoint = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector CamLocation = FVector::ZeroVector;

	// Legacy: SetBoundingBox(box) where box is a Vec3
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector BoundingBox = FVector::ZeroVector;

	// Legacy: explosion type + optional light + cycle time
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 ExplosionType = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Light = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float CycleTime = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int MaxShips = 0;

	// Legacy: approach points, runway points, slots
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> ApproachPoints;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> RunwayPoints;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FFlightDeckSlot> Slots;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FLandingGearItem
{
	GENERATED_BODY()

	// Legacy: mod_name (Model::Load(mod_name, scale))
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ModelName;

	// Legacy: v1 * scale, v2 * scale
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Start = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector End = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FShipLandingGear
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Legacy: up to LandingGear::MAX_GEAR
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FLandingGearItem> GearItems;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FWeaponDesignMeta
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString WeaponType;

	// Legacy: meta->turret_model != 0
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bIsTurret = false;

	// Legacy: meta->scale (used when turret)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float WeaponScale = 1.0f;

	// Legacy flags:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bIsDecoy = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bIsProbe = false;
};

// -----------------------------------------------------------------------------
// Aim Limits (GameStructs_System.h)
// -----------------------------------------------------------------------------
USTRUCT(BlueprintType)
struct FWeaponAimLimits
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasAzMax = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float AzMax = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasAzMin = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float AzMin = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasElMax = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float ElMax = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasElMin = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float ElMin = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasAzRest = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float AzRest = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasElRest = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float ElRest = 0.0f;
};

// -----------------------------------------------------------------------------
// Weapon Record (GameStructs_System.h)
// -----------------------------------------------------------------------------
USTRUCT(BlueprintType)
struct FShipWeapon
{
	GENERATED_BODY()

	// Total rounds for a sealed internal mount. Zero inherits the weapon default.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, meta=(ClampMin="0")) int32 BankRounds = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString WeaponType;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Abbrev;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString DesignName;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString GroupName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FVector Location = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float   Size = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float   HullFactor = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) float AzimuthRadians = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float ElevationRadians = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) FWeaponAimLimits Aim;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 ExplosionType = 0;

	// Stored raw (unscaled) by ParseWeapon, then scaled in ResolveWeaponsForCurrentShip:
	UPROPERTY(EditAnywhere, BlueprintReadWrite) TArray<FVector> Muzzles;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SourceIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bMuzzlesWereAuthoredInShipSpace = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bMuzzlesResolved = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bMuzzlesAreInShipSpace = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipHardPoint
{
	GENERATED_BODY()

	// Allowed weapon types for this hardpoint (legacy: wtypes[8])
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FString> AllowedWeaponTypes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev;

	// Legacy: hp->SetDesign(design) (string ref)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Mount + muzzle (both scaled by ship scale in legacy)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Muzzle = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	// Orientation
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float AzimuthRadians = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float ElevationRadians = 0.0f;

	// EMCON
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipLoadout
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	// Legacy: GetDefArray(load->load, 16, ...)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<int32> Stations;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipSensor
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<float> Ranges; // max 8

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipNavSystem
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipComputer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name = TEXT("Computer");

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Abbrev = TEXT("Comp");

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EComputerType Type = EComputerType::AVIONICS;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Size = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float HullFactor = 0.5f;

	// Legacy: comp->SetSourceIndex(reactors.size()-1)
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SourceIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipShield
{
	GENERATED_BODY()

	// Legacy identity
	UPROPERTY(EditAnywhere, BlueprintReadWrite) EShieldType ShieldType = EShieldType::DEFLECTOR;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Name;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString Abbrev;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString DesignName;

	// Visual/sfx refs (parsing only, no loading)
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString ModelName;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BoltHitSound;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BeamHitSound;

	// Shield params (legacy doubles; float is fine for UE config-level data)
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double Factor = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double Capacity = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double Consumption = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double Cutoff = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double Curve = 0.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) double DeflectionCost = 1.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShieldCapacitor = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShieldBubble = false;

	// Mount
	UPROPERTY(EditAnywhere, BlueprintReadWrite) FVector Location = FVector::ZeroVector;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float   Size = 0.0f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) float   HullFactor = 0.5f;

	// Explosion + EMCON
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 ExplosionType = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon1 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon2 = -1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 Emcon3 = -1;

	// Source (reactor)
	UPROPERTY(EditAnywhere, BlueprintReadWrite) int32 SourceIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly) FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipSquadron
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	// Legacy: s->design = Get(design)
	// Store the design key/string; resolve later.
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString DesignName;

	// Legacy defaults:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Count = 4;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Avail = 4;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FDebris
{
	GENERATED_BODY()

	// Legacy: deb->model (loaded). Parsing only stores model name/key.
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString ModelName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Mass = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Speed = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Drag = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 Count = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Life = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EExplosionType FireType = EExplosionType::NONE;
	// Legacy cap: 5
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FVector> FireLocations;
};

USTRUCT(BlueprintType)
struct FExplosion
{
	GENERATED_BODY()

	// Legacy: exp->time
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Time = 0.0f;

	// Legacy: exp->type
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EExplosionType Type = EExplosionType::NONE;

	// Legacy: exp->loc
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector Location = FVector::ZeroVector;

	// Legacy: exp->final
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	bool bFinal = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipDeathSpiral
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Time = 0.0f; // death_spiral_time

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FExplosion> Explosions;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FDebris> Debris;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipMapSprite
{
	GENERATED_BODY()

	// Legacy: sprite_name
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString SpriteName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FSkinMtlCell
{
	GENERATED_BODY()

	// These cover the typical legacy Skin::AddCell(...) patterns.
	// Keep them flexible until you paste ParseSkinMtl.

	// Optional: cell id / index / material slot:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 CellIndex = INDEX_NONE;

	// Optional: material name or slot name:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString MaterialName;

    UPROPERTY(EditAnywhere, BlueprintReadWrite)
    TSoftObjectPtr<UMaterialInterface> UnrealMaterial;

	// Optional: texture/bitmap key (legacy loads bitmaps; we store keys only):
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString TextureName;

	// Optional: additional map (normal/spec/etc) if present in your .def:
	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString AuxTextureName;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString SpecularTextureName;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString BumpTextureName;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FString EmissiveTextureName;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FLinearColor AmbientColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FLinearColor DiffuseColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FLinearColor SpecularColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) FLinearColor EmissiveColor = FLinearColor::White;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float SpecularPower = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BumpScale = 1;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasAmbientColor = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasDiffuseColor = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasSpecularColor = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasEmissiveColor = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasSpecularPower = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bHasBumpScale = false;
};

USTRUCT(BlueprintType)
struct FShipSkin
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FString Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	TArray<FSkinMtlCell> Cells;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly)
	FString SourceFile;
};

USTRUCT(BlueprintType)
struct FShipDesign : public FTableRowBase {
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString ShipName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString DisplayName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Abrv;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString Description;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString	Model;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString	ShipClass;
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EShipEmpire	ShipEmpire = EShipEmpire::Terellian;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	EShipCategory Category = EShipCategory::Unknown;
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString	CockpitName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString	BeautyName;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FString HudIconName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	TArray<FSSWCargoOption> CargoManifest;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	FSSWCargoCapacity CargoCapacity;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Economy")
	int64 BaseCost = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly)
	FName ProductionRecipe;

	UPROPERTY(BlueprintReadWrite, EditAnywhere)
	TSoftObjectPtr<UStaticMesh> Mesh;
	
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int PCS;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ACS;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int Detet;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int RepairTeams;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	int ShipType;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Hidden = false;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Scale;
	// Simulation metres; independent of model scale and presentation actors.
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float CollisionRadius = 0.0f;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float ExplosionScale;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	double Mass;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Vlimit;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Agility;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AirFactor;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float RollRate;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float PitchRate;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float YawRate;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float TurnBank;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float CockpitScale;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AutoRoll;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float CL;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float CD;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Stall;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Drag;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float ArcadeDrag;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float RollDrag;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float PitchDrag;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float YawDrag;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float PrepTime;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AvoidTime;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AvoidFighter;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AvoidStrike;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float AvoidTarget;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float CommitRange;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float SplashRadius;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Scuttle;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float RepairSpeed;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	float Integrity = 500.0f;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Secret;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool RepairAuto;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool RepairScreen;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool WepScreen;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	bool Degrees;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<float> EFactor;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Trans;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FVector> Offset;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector Spin;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector BeautyCam;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector	ChaseVec;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	FVector	BridgeVec;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipPower> Power;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipDrive> Drive;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipQuantum> Quantum;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipFarcaster> Farcaster;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipThruster> Thruster;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipNavLight> Navlight;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipFlightDeck> FlightDeck;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipLandingGear> LandingGear;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipWeapon> Weapon;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipHardPoint> Hardpoint;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipLoadout> Loadout;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipSensor> Sensor;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipNavSystem> NavSys;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipComputer> Computer;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipShield> Shield;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipSquadron> Squadron;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipDeathSpiral> DeathSpiral;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipMapSprite> Map;
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly)
	TArray<FShipSkin> Skin;
	
	FShipDesign() {
		ShipName = "";
		DisplayName = "";
		Description = "";
		Abrv = "";

		Model = "";
		ShipClass = "";
		CockpitName = "";
		BeautyName = "";
		HudIconName = "";

		PCS = 3.0f;
		ACS = 1.0f;
		Detet = 250.0e3f;
		RepairTeams = 2;
		ShipType = 0;


		Scale = 1.0f;
		ExplosionScale = 0.0f;
		Mass = 0;

		Vlimit = 8e3f;
		Agility = 2e2f;
		AirFactor = 0.1f;
		RollRate = 0.0f;
		PitchRate = 0.0f;
		YawRate = 0.0f;


		TurnBank = (float)(PI / 8);

		CockpitScale = 1.0f;
		AutoRoll = 0;

		CL = 0.0f;
		CD = 0.0f;
		Stall = 0.0f;
		Drag = 2.5e-5f;

		ArcadeDrag = 1.0f;
		RollDrag = 5.0f;
		PitchDrag = 5.0f;
		YawDrag = 5.0f;

		PrepTime = 30.0f;
		AvoidTime = 0.0f;
		AvoidFighter = 0.0f;
		AvoidStrike = 0.0f;
		AvoidTarget = 0.0f;
		CommitRange = 0.0f;

		SplashRadius = -1.0f;
		Scuttle = 5e3f;
		RepairSpeed = 1.0f;

		EFactor.SetNum(3);
		EFactor.SetNum(3);
		Offset.SetNum(4);

		EFactor[0] = 0.1f;
		EFactor[1] = 0.3f;
		EFactor[2] = 1.0f;

		Secret = false;
		RepairAuto = true;
		RepairScreen = true;
		WepScreen = true;
		Degrees = false;

		Trans = FVector::ZeroVector;

		Spin = FVector::ZeroVector;
		BeautyCam = FVector::ZeroVector;
		ChaseVec = FVector(0, -100, 20);
		BridgeVec = FVector::ZeroVector;
		for (int i = 0; i < 4; i++) {
			Offset[i] = FVector::ZeroVector;
		}
	}
};

