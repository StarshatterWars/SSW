/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026.
    All Rights Reserved.

    FILE:         ShipDesignRegistry.cpp
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    ShipDesignRegistry implementation.

    - Stores Unreal FShipDesign rows
    - Converts them into legacy ShipDesign objects
    - Owns lifetime of legacy objects
    - Provides lookup for both systems
*/

#include "ShipDesignRegistry.h"
#include "FlightFacilityCatalog.h"
#include "ShipVisualCatalog.h"
#include "Skin.h"
#include "Polygon.h"
#include "Power.h"
#include "Drive.h"
#include "Thruster.h"
#include "NavLight.h"
#include "NavSystem.h"
#include "Farcaster.h"
#include "QuantumDrive.h"
#include "Sensor.h"
#include "Shield.h"
#include "SystemDesign.h"
#include "Computer.h"
#include "FlightComputer.h"
#include "HardPoint.h"
#include "ShipLoad.h"
#include "Weapon.h"
#include "WeaponGroup.h"
#include "LandingGear.h"
#include "FlightDeck.h"
#include "Hangar.h"
#include "ShipSquadron.h"

#include "WeaponDesignRegistry.h"

TMap<FName, FShipDesign> ShipDesignRegistry::DesignsByName;
TMap<FName, ShipDesign*> ShipDesignRegistry::LegacyDesignsByName;

//-------------------------------------------------------------
// Lifecycle
//-------------------------------------------------------------

void ShipDesignRegistry::Clear()
{
    for (TPair<FName, ShipDesign*>& Pair : LegacyDesignsByName)
    {
        delete Pair.Value;
    }

    LegacyDesignsByName.Empty();
    DesignsByName.Empty();
}

//-------------------------------------------------------------
// Registration
//-------------------------------------------------------------

void ShipDesignRegistry::RegisterDesign(const FName& RowName, const FShipDesign& Row)
{
    if (RowName.IsNone())
    {
        return;
    }

    FShipDesign& Registered=DesignsByName.Add(RowName, Row);
    for (auto& Mount:Registered.Weapon)
    {
        // Some imported mounts mix degree-valued orientations with radians
        // on the same hull. Normalize each axis independently, once.
        auto* Gun=WeaponDesignRegistry::FindLegacy(Mount.WeaponType);
        if (!Gun || !Gun->turret.length()) continue;
        auto Normalize=[](float Value)
        {
            return FMath::Abs(Value)>2.f*UE_PI ? FMath::DegreesToRadians(Value) : Value;
        };
        Mount.AzimuthRadians=Normalize(Mount.AzimuthRadians);
        Mount.ElevationRadians=Normalize(Mount.ElevationRadians);
        auto& Limits=Mount.Aim;
        // Limits share units within each authored axis, including one-degree stops.
        auto NormalizeAxis=[](bool HasMin,float& Low,bool HasMax,float& High,bool HasRest,float& Rest)
        {
            if ((HasMin && FMath::Abs(Low)>2.f*UE_PI) || (HasMax && FMath::Abs(High)>2.f*UE_PI))
            {
                if (HasMin) Low=FMath::DegreesToRadians(Low);
                if (HasMax) High=FMath::DegreesToRadians(High);
            }
            if (HasRest && FMath::Abs(Rest)>2.f*UE_PI) Rest=FMath::DegreesToRadians(Rest);
            if (HasMin && HasMax && Low>High) Swap(Low,High);
        };
        NormalizeAxis(Limits.bHasAzMin,Limits.AzMin,Limits.bHasAzMax,Limits.AzMax,Limits.bHasAzRest,Limits.AzRest);
        NormalizeAxis(Limits.bHasElMin,Limits.ElMin,Limits.bHasElMax,Limits.ElMax,Limits.bHasElRest,Limits.ElRest);
    }

    // Rebuild legacy version
    if (ShipDesign* Existing = LegacyDesignsByName.FindRef(RowName))
    {
        delete Existing;
        LegacyDesignsByName.Remove(RowName);
    }

    ShipDesign* Legacy = ConvertToLegacyDesign(RowName, Registered);

    if (Legacy)
    {
        LegacyDesignsByName.Add(RowName, Legacy);
    }
}

void ShipDesignRegistry::RegisterDesign(const FString& Name, const FShipDesign& Row)
{
    if (!Name.IsEmpty())
    {
        RegisterDesign(FName(*Name), Row);
    }
}

//-------------------------------------------------------------
// Lookup (Unreal)
//-------------------------------------------------------------

const FShipDesign* ShipDesignRegistry::Find(const FName& Name)
{
    return Name.IsNone() ? nullptr : DesignsByName.Find(Name);
}

const FShipDesign* ShipDesignRegistry::Find(const FString& Name)
{
    return Name.IsEmpty() ? nullptr : DesignsByName.Find(FName(*Name));
}

const FShipDesign* ShipDesignRegistry::Find(const char* Name)
{
    if (!Name || !Name[0])
    {
        return nullptr;
    }

    return DesignsByName.Find(FName(ANSI_TO_TCHAR(Name)));
}

//-------------------------------------------------------------
// Lookup (Legacy)
//-------------------------------------------------------------

ShipDesign* ShipDesignRegistry::FindLegacy(const FName& Name)
{
    return Name.IsNone() ? nullptr : LegacyDesignsByName.FindRef(Name);
}

ShipDesign* ShipDesignRegistry::FindLegacy(const FString& Name)
{
    return Name.IsEmpty() ? nullptr : LegacyDesignsByName.FindRef(FName(*Name));
}

ShipDesign* ShipDesignRegistry::FindLegacy(const char* Name)
{
    if (!Name || !Name[0])
    {
        return nullptr;
    }

    return LegacyDesignsByName.FindRef(FName(ANSI_TO_TCHAR(Name)));
}

//-------------------------------------------------------------
// Utility
//-------------------------------------------------------------

bool ShipDesignRegistry::Has(const FName& Name)
{
    return !Name.IsNone() && DesignsByName.Contains(Name);
}

bool ShipDesignRegistry::Has(const FString& Name)
{
    return !Name.IsEmpty() && DesignsByName.Contains(FName(*Name));
}

bool ShipDesignRegistry::Has(const char* Name)
{
    return Name && Name[0] && DesignsByName.Contains(FName(ANSI_TO_TCHAR(Name)));
}

int32 ShipDesignRegistry::Num()
{
    return DesignsByName.Num();
}

const TMap<FName, FShipDesign>& ShipDesignRegistry::GetAll()
{
    return DesignsByName;
}

//-------------------------------------------------------------
// Conversion Helpers
//-------------------------------------------------------------

void ShipDesignRegistry::CopyStringToAnsi(char* Dest, int32 DestSize, const FString& Source)
{
    if (!Dest || DestSize <= 0)
    {
        return;
    }

    Dest[0] = '\0';

    FTCHARToUTF8 Converted(*Source);
    FCStringAnsi::Strncpy(Dest, Converted.Get(), DestSize);
    Dest[DestSize - 1] = '\0';
}

void
ShipDesignRegistry::ResetShipComponents(ShipDesign* Ship) {
    Ship->reactors.clear();
    Ship->drives.clear();
    Ship->thrusters.clear();
    Ship->quantum_drives.clear();
    Ship->farcasters.clear();
    Ship->navsystems.clear();
    Ship->sensors.clear();
    Ship->shields.clear();
    Ship->computers.clear();        
    Ship->hardpoints.clear();
    Ship->weapons.clear();
    Ship->navlights.clear();
    Ship->landing_gear.clear();
    Ship->flight_decks.clear();

    Ship->quantum_drive = nullptr;
    Ship->farcaster = nullptr;
    Ship->navsys = nullptr;
    Ship->thruster = nullptr;
    Ship->sensor = nullptr;
    Ship->shield = nullptr;
	Ship->navlight = nullptr;
	Ship->gear = nullptr;
}

ShipDesign*
ShipDesignRegistry::ConvertToLegacyDesign(const FName& RowName, const FShipDesign& Row)
{
    ShipDesign* Legacy = new ShipDesign();

    if (!Legacy)
    {
        return nullptr;
    }

    ResetShipComponents(Legacy);

    const FString NameStr = RowName.ToString();

    CopyStringToAnsi(Legacy->name, sizeof(Legacy->name), NameStr);
    CopyStringToAnsi(Legacy->display_name, sizeof(Legacy->display_name), Row.DisplayName);
    CopyStringToAnsi(Legacy->abrv, sizeof(Legacy->abrv), Row.Abrv);
    CopyStringToAnsi(Legacy->filename, sizeof(Legacy->filename), NameStr);
    CopyStringToAnsi(Legacy->path_name, sizeof(Legacy->path_name), TEXT(""));

    Legacy->valid = true;
    Legacy->secret = Row.Secret;
    Legacy->CargoManifest = Row.CargoManifest;
    Legacy->CargoCapacity = Row.CargoCapacity;
    Legacy->ProductionRecipe = Row.ProductionRecipe;

    //-------------------------------------------------------------
    // Classification
    //-------------------------------------------------------------
    Legacy->type = static_cast<uint32>(Row.ShipType);

    UE_LOG(LogTemp, Log,
        TEXT("[ShipDesignRegistry] Classification Row='%s' ShipType=0x%08X LegacyType=0x%08X"),
        *RowName.ToString(),
        static_cast<uint32>(Row.ShipType),
        Legacy->type);

    //-------------------------------------------------------------
    // Core flight + physics
    //-------------------------------------------------------------
    Legacy->scale = Row.Scale;
    Legacy->explosion_scale = Row.ExplosionScale;
    Legacy->vlimit = Row.Vlimit;
    Legacy->agility = Row.Agility;
    Legacy->air_factor = Row.AirFactor;

    Legacy->mass = Row.Mass;
    Legacy->integrity = Row.Integrity;
    Legacy->radius = FMath::IsFinite(Row.CollisionRadius) && Row.CollisionRadius > 0 ? Row.CollisionRadius : Row.Scale;

    //-------------------------------------------------------------
    // Movement + handling
    //-------------------------------------------------------------
    Legacy->roll_rate = Row.RollRate;
    Legacy->pitch_rate = Row.PitchRate;
    Legacy->yaw_rate = Row.YawRate;

    Legacy->roll_drag = Row.RollDrag;
    Legacy->pitch_drag = Row.PitchDrag;
    Legacy->yaw_drag = Row.YawDrag;

    Legacy->turn_bank = Row.TurnBank;

    Legacy->drag = Row.Drag;
    Legacy->arcade_drag = Row.ArcadeDrag;
    Legacy->CL = Row.CL;
    Legacy->CD = Row.CD;
    Legacy->stall = Row.Stall;

    //-------------------------------------------------------------
    // Sensors
    //-------------------------------------------------------------
    Legacy->pcs = Row.PCS;
    Legacy->acs = Row.ACS;
    Legacy->detet = Row.Detet;

    //-------------------------------------------------------------
    // AI
    //-------------------------------------------------------------
    Legacy->prep_time = FMath::Max(0.f, Row.PrepTime);
    Legacy->avoid_time = Row.AvoidTime;
    Legacy->avoid_fighter = Row.AvoidFighter;
    Legacy->avoid_strike = Row.AvoidStrike;
    Legacy->avoid_target = Row.AvoidTarget;
    Legacy->commit_range = Row.CommitRange;

    //-------------------------------------------------------------
    // Camera offsets
    //-------------------------------------------------------------
    Legacy->chase_vec = Row.ChaseVec;
    Legacy->bridge_vec = Row.BridgeVec;
    Legacy->beauty_cam = Row.BeautyCam;

    //-------------------------------------------------------------
    // Translation (important for strafing)
    //-------------------------------------------------------------
    Legacy->trans_x = Row.Trans.X;
    Legacy->trans_y = Row.Trans.Y;
    Legacy->trans_z = Row.Trans.Z;

    const auto ApplyComponentDesign = [](SimSystem& System, const FString& Name)
    {
        if (Name.IsEmpty()) return;
        const SystemDesign* Design = SystemDesign::Find(TCHAR_TO_UTF8(*Name));
        if (!Design)
        {
            // Legacy ship DEFs use short labels for the shared component templates.
            if (Name == TEXT("Grav") || Name == TEXT("Hyper") ||
                Name == TEXT("Deflector") || Name == TEXT("Deflector Shield"))
                Design = SystemDesign::Find("Grav Shield");
            else if (Name == TEXT("Avionics") || Name == TEXT("Flight") ||
                     Name == TEXT("Tactical") || Name == TEXT("Communications"))
                Design = SystemDesign::Find("Computer");
            else if (Name == TEXT("Fusion Drive"))
                Design = SystemDesign::Find("Plasma Drive");
        }
        if (Design)
            System.SetDesign(Design);
    };

    for (const FShipPower& Src : Row.Power)
    {
        if (Src.Type == EPowerSource::NONE)
        {
            continue;
        }

        PowerSource* Reactor = new PowerSource(
            Src.Type,
            Src.Output
        );
        Reactor->SetFuelRange(Src.Fuel);

        Reactor->SetName(TCHAR_TO_ANSI(*Src.PName));
        Reactor->SetAbbreviation(TCHAR_TO_ANSI(*Src.PAbrv));

        ApplyComponentDesign(*Reactor, Src.DesignName);
        Legacy->reactors.append(Reactor);
    }

    //-------------------------------------------------------------
    // Drives
    //-------------------------------------------------------------

    for (const FShipDrive& Src : Row.Drive)
    {
        if (Src.Type == EDriveType::UNKNOWN)
        {
            continue;
        }

        Drive* NewDrive = new Drive(
            Src.Type,
            Src.Thrust,
            Src.Augmenter,
            Src.bShowTrail);

        if (!NewDrive)
        {
            continue;
        }

        if (!Src.DesignName.IsEmpty())
        {
            NewDrive->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        }

        if (!Src.Abbrev.IsEmpty())
        {
            NewDrive->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        for (const FDrivePort& Port : Src.Ports)
        {
            NewDrive->AddPort(Port);
        }

        ApplyComponentDesign(*NewDrive, Src.DesignName);
        Legacy->drives.append(NewDrive);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Drive built Row='%s' Drive=%p Type=%d Thrust=%.2f Aug=%.2f Ports=%d"),
            *RowName.ToString(),
            NewDrive,
            (int32)Src.Type,
            Src.Thrust,
            Src.Augmenter,
            Src.Ports.Num());
    }

    Legacy->main_drive =
        Legacy->drives.size() > 0 ? 0 : -1;
    
    //-------------------------------------------------------------
    // Thrusters
    //-------------------------------------------------------------
    for (const FShipThruster& Src : Row.Thruster)
    {
        if (Src.Type == EDriveType::UNKNOWN)
        {
            continue;
        }

        Thruster* NewThruster = new Thruster(
            static_cast<int>(Src.Type),
            Src.Thrust,
            Src.ThrusterScale
        );

        if (!Src.DesignName.IsEmpty())
        {
            NewThruster->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        }

        NewThruster->SetSourceIndex(Src.SourceIndex);
        NewThruster->SetHullFactor(Src.HullFactor);
        NewThruster->SetThrusterScale(Src.ThrusterScale);
        NewThruster->SetThrust(Src.Thrust);

        for (FThrusterPort Port : Src.Ports)
        {
            // Existing Stormhawk DataTable rows can still contain the swapped lateral masks.
            if (RowName == FName(TEXT("Stormhawk")))
            {
                constexpr int32 LeftMask = 1 << static_cast<int32>(EThrusterPortDir::LEFT);
                constexpr int32 RightMask = 1 << static_cast<int32>(EThrusterPortDir::RIGHT);
                if (Port.Direction == EThrusterPortDir::LEFT && Port.Fire == RightMask)
                    Port.Fire = LeftMask;
                if (Port.Direction == EThrusterPortDir::RIGHT && Port.Fire == LeftMask)
                    Port.Fire = RightMask;
            }
            NewThruster->AddPort(
                Port.Direction,
                Port.Location,
                static_cast<DWORD>(Port.Fire),
                Port.PortScale
            );

            const int32 PortIndex = NewThruster->GetNumThrusters() - 1;
            NewThruster->SetPortData(PortIndex, Port);
        }

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Thruster built Row='%s' Thruster=%p Ports=%d"),
            *RowName.ToString(),
            NewThruster,
            NewThruster->GetNumThrusters());

        for (int32 PortIndex = 0; PortIndex < NewThruster->GetNumThrusters(); ++PortIndex)
        {
            const FThrusterPort* Port = NewThruster->GetPort(PortIndex);

            if (!Port)
            {
                continue;
            }

            UE_LOG(LogTemp, Log,
                TEXT("[ShipDesignRegistry]   Port[%d] Name='%s' Dir=%d Loc=%s Rot=%s Fire=0x%04X PortScale=%.2f FlareScale=%.2f TrailScale=%.2f"),
                PortIndex,
                *Port->PointName.ToString(),
                static_cast<int32>(Port->Direction),
                *Port->Location.ToString(),
                *Port->Rotation.ToString(),
                Port->Fire,
                Port->PortScale,
                Port->FlareScale,
                Port->TrailScale);
        }

        ApplyComponentDesign(*NewThruster, Src.DesignName);
        Legacy->thrusters.append(NewThruster);
    }

    Legacy->thruster = Legacy->thrusters.size() > 0 ? Legacy->thrusters[0] : nullptr;
    
    //-------------------------------------------------------------
    // Nav system
    //-------------------------------------------------------------
    
    for (const FShipNavSystem& Src : Row.NavSys)
    {
        // A bare nav block is a complete legacy navigation system. Its
        // optional design name must not decide whether it exists at runtime.
        NavSystem* NewNavSys = new NavSystem();
        const FString NavName=Src.DesignName.IsEmpty()?TEXT("Navigation"):Src.DesignName;
        NewNavSys->SetName(TCHAR_TO_ANSI(*NavName));
        NewNavSys->Mount(Src.Location,Src.Size,Src.HullFactor);
        NewNavSys->SetSourceIndex(Src.SourceIndex);
        NewNavSys->SetHullFactor(Src.HullFactor);

        Legacy->navsys = NewNavSys;

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] NavSys built Row='%s' NavSys=%p Name='%s' SourceIndex=%d HullFactor=%.2f"),
            *RowName.ToString(),
            Legacy->navsys,
            *Src.DesignName,
            Src.SourceIndex,
            Src.HullFactor);

        ApplyComponentDesign(*NewNavSys, Src.DesignName);
        Legacy->navsystems.append(NewNavSys);
    }

    Legacy->navsys = Legacy->navsystems.size() > 0 ? Legacy->navsystems[0] : nullptr;
    
    //-------------------------------------------------------------
    // Sensors
    //-------------------------------------------------------------

    for (const FShipSensor& Src : Row.Sensor)
    {
        // Legacy sensor blocks do not require a design name.

        Sensor* NewSensor = new Sensor();

        NewSensor->SetName(Src.DesignName.IsEmpty() ? "Sensor" : TCHAR_TO_ANSI(*Src.DesignName));
        NewSensor->SetSourceIndex(Src.SourceIndex);
        NewSensor->SetHullFactor(Src.HullFactor);
        // Legacy path: AddRange in DataTable order (same as original .def ParseSensor)
        for (float R : Src.Ranges)
        {
            NewSensor->AddRange(static_cast<double>(R));
        }

        ApplyComponentDesign(*NewSensor, Src.DesignName);
        Legacy->sensors.append(NewSensor);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Sensor built Row='%s' Sensor=%p Name='%s' Ranges=%d SourceIndex=%d"),
            *RowName.ToString(),
            NewSensor,
            *Src.DesignName,
            Src.Ranges.Num(),
            Src.SourceIndex);
    }

    Legacy->sensor =
        Legacy->sensors.size() > 0 ? Legacy->sensors[0] : nullptr;

    //-------------------------------------------------------------
    // Shields
    //-------------------------------------------------------------

    for (const FShipShield& Src : Row.Shield)
    {
        if (Src.ShieldType == EShieldType::UNKNOWN)
        {
            continue;
        }

        Legacy->shield_visual_model = Src.ModelName.TrimStartAndEnd();
        Shield* NewShield = new Shield(Src.ShieldType);

        if (!Src.Name.IsEmpty())
        {
            NewShield->SetName(TCHAR_TO_ANSI(*Src.Name));
        }
        else if (!Src.DesignName.IsEmpty())
        {
            NewShield->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        }

        if (!Src.Abbrev.IsEmpty())
        {
            NewShield->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        ApplyComponentDesign(*NewShield, Src.DesignName);
        NewShield->SetSourceIndex(Src.SourceIndex);
        NewShield->SetHullFactor(Src.HullFactor);

        NewShield->Mount(Src.Location,Src.Size,Src.HullFactor);
        NewShield->SetExplosionType(static_cast<EExplosionType>(Src.ExplosionType));
        // Legacy selects mode first, then applies only positive optional overrides.
        NewShield->SetShieldCapacitor(Src.bShieldCapacitor);
        NewShield->SetShieldBubble(Src.bShieldBubble);
        if (Src.Capacity>0) NewShield->SetCapacity(Src.Capacity);
        if (Src.Consumption>0) NewShield->SetConsumption(Src.Consumption);
        if (Src.Factor>0) NewShield->SetShieldFactor(Src.Factor);
        if (Src.Cutoff>0) NewShield->SetShieldCutoff(Src.Cutoff);
        if (Src.Curve>0) NewShield->SetShieldCurve(Src.Curve);
        if (Src.DeflectionCost>0) NewShield->SetDeflectionCost(Src.DeflectionCost);
        if (Src.Emcon1>=0 && Src.Emcon1<=100) NewShield->SetEMCONPower(1,Src.Emcon1);
        if (Src.Emcon2>=0 && Src.Emcon2<=100) NewShield->SetEMCONPower(2,Src.Emcon2);
        if (Src.Emcon3>=0 && Src.Emcon3<=100) NewShield->SetEMCONPower(3,Src.Emcon3);

        Legacy->shields.append(NewShield);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Shield built Row='%s' Shield=%p Type=%d Name='%s' Cap=%.0f Cons=%.0f Factor=%.4f SourceIndex=%d"),
            *RowName.ToString(),
            NewShield,
            (int32)Src.ShieldType,
            *Src.Name,
            Src.Capacity,
            Src.Consumption,
            Src.Factor,
            Src.SourceIndex);
    }

    Legacy->shield =
        Legacy->shields.size() > 0 ? Legacy->shields[0] : nullptr;
    
    //-------------------------------------------------------------
    // Computers
    //------------------------------------------------------------- 

    for (const FShipComputer& Src : Row.Computer)
    {
        if (Src.Type == EComputerType::UNKNOWN)
        {
            continue;
        }

        const FString CompName =
            !Src.Name.IsEmpty() ? Src.Name :
            !Src.DesignName.IsEmpty() ? Src.DesignName :
            TEXT("Computer");

        //---------------------------------------------------------
        // Create legacy Computer (stores type)
        //---------------------------------------------------------
        Computer* NewComputer = new Computer(
            Src.Type,
            TCHAR_TO_ANSI(*CompName)
        );

        //---------------------------------------------------------
        // Name 
        //---------------------------------------------------------
        if (!Src.Name.IsEmpty())
        {
            NewComputer->SetName(TCHAR_TO_ANSI(*Src.Name));
        }
        else if (!Src.DesignName.IsEmpty())
        {
            NewComputer->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        }

        //---------------------------------------------------------
        // Abbreviation
        //---------------------------------------------------------
        if (!Src.Abbrev.IsEmpty())
        {
            NewComputer->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        //---------------------------------------------------------
        // Core properties
        //---------------------------------------------------------
        NewComputer->SetSourceIndex(Src.SourceIndex);
        if (Src.Type==EComputerType::TACTICAL || Src.Type==EComputerType::COMMUNICATIONS)
            NewComputer->Mount(Src.Location, Src.Size, Src.HullFactor);
        else
            NewComputer->SetHullFactor(Src.HullFactor);

        //---------------------------------------------------------
        // Register into legacy design
        //---------------------------------------------------------
        if (Src.DesignName.IsEmpty() && Src.Type == EComputerType::COMMUNICATIONS)
            ApplyComponentDesign(*NewComputer, TEXT("Communications"));
        else
            ApplyComponentDesign(*NewComputer, Src.DesignName);
        Legacy->computers.append(NewComputer);

        //---------------------------------------------------------
        // Debug (use ACTUAL runtime values)
        //---------------------------------------------------------
        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Computer built Row='%s' Computer=%p Type=%d Name='%hs' Abbrev='%hs' SourceIndex=%d"),
            *RowName.ToString(),
            NewComputer,
            (int32)NewComputer->GetComputerType(),
            NewComputer->GetName(),
            NewComputer->Abbreviation(),
            Src.SourceIndex);
        }

    //-------------------------------------------------------------
    // Quantum drives
    //-------------------------------------------------------------

    for (const FShipQuantum& Src : Row.Quantum)
    {
        if (Src.DesignName.IsEmpty())
        {
            continue;
        }

        const QuantumDrive::SUBTYPE Subtype =
            (Src.Type == EQuantumDriveType::HYPER)
            ? QuantumDrive::HYPER
            : QuantumDrive::QUANTUM;

        QuantumDrive* NewQuantum = new QuantumDrive(
            Subtype,
            Src.Capacity,
            Src.Consumption
        );

        NewQuantum->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        NewQuantum->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        NewQuantum->SetSourceIndex(Src.SourceIndex);
        NewQuantum->SetHullFactor(Src.HullFactor);
        NewQuantum->SetCountdown(Src.Countdown);

        ApplyComponentDesign(*NewQuantum, Src.DesignName);
        Legacy->quantum_drives.append(NewQuantum);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Quantum built Row='%s' Quantum=%p Name='%s' Type=%d Cap=%.0f Cons=%.0f Countdown=%.2f SourceIndex=%d"),
            *RowName.ToString(),
            NewQuantum,
            *Src.DesignName,
            (int32)Src.Type,
            Src.Capacity,
            Src.Consumption,
            Src.Countdown,
            Src.SourceIndex);
    }

    Legacy->quantum_drive =
        Legacy->quantum_drives.size() > 0 ? Legacy->quantum_drives[0] : nullptr;

    //-------------------------------------------------------------
    // Farcasters
    //-------------------------------------------------------------

    for (const FShipFarcaster& Src : Row.Farcaster)
    {
        Farcaster* NewFarcaster = new Farcaster(
            Src.Capacity,
            Src.Consumption
        );

        if (!Src.DesignName.IsEmpty())
            NewFarcaster->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        NewFarcaster->SetSourceIndex(Src.SourceIndex);
        NewFarcaster->SetHullFactor(Src.HullFactor);

        NewFarcaster->SetStartPoint(Src.StartPoint);
        NewFarcaster->SetEndPoint(Src.EndPoint);

        NewFarcaster->SetCycleTime(Src.CycleTime);

        for (int32 i = 0; i < Src.ApproachPoints.Num() && i < Farcaster::NUM_APPROACH_PTS; ++i)
        {
            NewFarcaster->SetApproachPoint(i, Src.ApproachPoints[i]);
        }

        ApplyComponentDesign(*NewFarcaster, Src.DesignName);
        Legacy->farcasters.append(NewFarcaster);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Farcaster built Row='%s' Farcaster=%p Name='%s' Cap=%.0f Cons=%.0f SourceIndex=%d ApproachPts=%d"),
            *RowName.ToString(),
            NewFarcaster,
            *Src.DesignName,
            Src.Capacity,
            Src.Consumption,
            Src.SourceIndex,
            Src.ApproachPoints.Num());
    }

    Legacy->farcaster =
        Legacy->farcasters.size() > 0 ? Legacy->farcasters[0] : nullptr;
  
    //-------------------------------------------------------------
    // Nav lights
    //-------------------------------------------------------------
    for (const FShipNavLight& Src : Row.Navlight)
    {
        // Preserve every DEF beacon while respecting the legacy controller capacity.
        // All chunks retain the same period, scale and individual phase offsets.
        const FString& SystemName = !Src.Name.IsEmpty() ? Src.Name : Src.DesignName;
        for (int32 First = 0; First < Src.Beacons.Num(); First += NavLight::MAX_LIGHTS)
        {
            NavLight* NewNavLight = new NavLight(Src.Period);
            NewNavLight->SetName(SystemName.IsEmpty() ? "NavLight" : TCHAR_TO_ANSI(*SystemName));
            if (!Src.Abbrev.IsEmpty()) NewNavLight->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
            const int32 End = FMath::Min(Src.Beacons.Num(), First + int32(NavLight::MAX_LIGHTS));
            for (int32 Index = First; Index < End; ++Index)
            {
                const FNavLightBeacon& Beacon = Src.Beacons[Index];
                NewNavLight->AddBeacon(Beacon.Name, Beacon.Location, Beacon.LocalRotation,
                    Beacon.Color, Beacon.Intensity, Beacon.Radius, Beacon.Mode, Beacon.BlinkInterval, Beacon.PhaseOffset);
            }
            ApplyComponentDesign(*NewNavLight, Src.DesignName);
            Legacy->navlights.append(NewNavLight);
            UE_LOG(LogTemp, Log, TEXT("[ShipDesignRegistry] NavLight Row='%s' First=%d Beacons=%d"),
                *RowName.ToString(), First, End-First);
        }
    }

    //-------------------------------------------------------------
    // Weapons
    //-------------------------------------------------------------
    for (const FShipWeapon& Src : Row.Weapon)
    {
        if (Src.WeaponType.IsEmpty())
        {
            continue;
        }

        WeaponDesign* WpnDesign =
            WeaponDesignRegistry::FindLegacy(Src.WeaponType);

        if (!WpnDesign)
        {
            UE_LOG(LogTemp, Error,
                TEXT("[ShipDesignRegistry] WeaponDesign NOT FOUND Row='%s' Name='%s' Type='%s'"),
                *RowName.ToString(),
                *Src.Name,
                *Src.WeaponType);
            continue;
        }

        FVector Muzzles[Weapon::MAX_BARRELS];

        int32 MuzzleCount = FMath::Clamp(
            Src.Muzzles.Num(),
            0,
            Weapon::MAX_BARRELS
        );

        if (MuzzleCount > 0)
        {
            for (int32 i = 0; i < MuzzleCount; ++i)
            {
                Muzzles[i] = Src.Muzzles[i];
            }
        }
        else
        {
            // Turret barrels are local to the mount, not ship-space muzzles.
            MuzzleCount = WpnDesign->turret.length() > 0 && WpnDesign->nbarrels > 0 ? 0 : 1;
            Muzzles[0] = WpnDesign->turret.length() > 0 ? FVector::ZeroVector : Src.Location;

            if (MuzzleCount == 0)
            {
                UE_LOG(LogTemp, Log, TEXT("[ShipDesignRegistry] Weapon '%s' uses authored turret barrels"), *Src.Name);
            }
            else
            {
                UE_LOG(LogTemp, Warning, TEXT("[ShipDesignRegistry] Weapon '%s' has no muzzles; using Location fallback"), *Src.Name);
            }
        }

        Weapon* NewWeapon = new Weapon(
            WpnDesign,
            MuzzleCount,
            Muzzles,
            Src.AzimuthRadians,
            Src.ElevationRadians
        );

        if (Src.BankRounds > 0 && WpnDesign->ammo > 0 && !WpnDesign->visible_stores)
            NewWeapon->SetAmmo(Src.BankRounds);
        ApplyComponentDesign(*NewWeapon, Src.DesignName);

        if (!Src.GroupName.IsEmpty())
        {
            NewWeapon->SetGroup(TCHAR_TO_ANSI(*Src.GroupName));
        }

        if (Src.Aim.bHasAzMax)
        {
            NewWeapon->SetAzimuthMax(Src.Aim.AzMax);
        }

        if (Src.Aim.bHasAzMin)
        {
            NewWeapon->SetAzimuthMin(Src.Aim.AzMin);
        }

        if (Src.Aim.bHasElMax)
        {
            NewWeapon->SetElevationMax(Src.Aim.ElMax);
        }

        if (Src.Aim.bHasElMin)
        {
            NewWeapon->SetElevationMin(Src.Aim.ElMin);
        }

        if (Src.Aim.bHasAzRest)
        {
            NewWeapon->SetRestAzimuth(Src.Aim.AzRest);
        }

        if (Src.Aim.bHasElRest)
        {
            NewWeapon->SetRestElevation(Src.Aim.ElRest);
        }

        // Parser has already applied ship scale to Location and Size.
        NewWeapon->Mount(Src.Location, Src.Size, Src.HullFactor);
        NewWeapon->SetName(TCHAR_TO_ANSI(*Src.Name));
        NewWeapon->SetSourceIndex(Src.SourceIndex);
        if (!Src.Abbrev.IsEmpty()) NewWeapon->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        // Countermeasure/probe launchers are separate legacy systems, not selectable guns.
        if (WpnDesign->decoy_type && !Legacy->decoy) Legacy->decoy = NewWeapon;
        else if (WpnDesign->probe && !Legacy->probe) Legacy->probe = NewWeapon;
        else Legacy->weapons.append(NewWeapon);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Weapon built Row='%s' Weapon=%p Name='%s' Type='%s' Group='%s' Muzzles=%d SourceIndex=%d"),
            *RowName.ToString(),
            NewWeapon,
            *Src.Name,
            *Src.WeaponType,
            *Src.GroupName,
            MuzzleCount,
            Src.SourceIndex);
    }

    //-------------------------------------------------------------
    // Hardpoints
    //-------------------------------------------------------------
    for (const FShipHardPoint& Src : Row.Hardpoint)
    {
        if (Src.Name.IsEmpty() &&
            Src.DesignName.IsEmpty() &&
            Src.AllowedWeaponTypes.Num() <= 0)
        {
            continue;
        }

        HardPoint* NewHardpoint = new HardPoint(
            Src.Muzzle,
            Src.AzimuthRadians,
            Src.ElevationRadians
        );

        if (!Src.Name.IsEmpty())
        {
            NewHardpoint->SetName(TCHAR_TO_ANSI(*Src.Name));
        }

        if (!Src.Abbrev.IsEmpty())
        {
            NewHardpoint->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        if (!Src.DesignName.IsEmpty())
        {
            NewHardpoint->SetDesign(TCHAR_TO_ANSI(*Src.DesignName));
        }

        NewHardpoint->Mount(
            Src.Location,
            Src.Size,
            Src.HullFactor
        );

        for (const FString& WeaponTypeName : Src.AllowedWeaponTypes)
        {
            if (WeaponTypeName.IsEmpty())
            {
                continue;
            }

            WeaponDesign* AllowedDesign =
                WeaponDesignRegistry::FindLegacy(WeaponTypeName);

            if (!AllowedDesign)
            {
                UE_LOG(LogTemp, Error,
                    TEXT("[ShipDesignRegistry] Hardpoint WeaponDesign NOT FOUND Row='%s' Hardpoint='%s' WeaponType='%s'"),
                    *RowName.ToString(),
                    *Src.Name,
                    *WeaponTypeName);
                continue;
            }

            NewHardpoint->AddDesign(AllowedDesign);

            UE_LOG(LogTemp, Log,
                TEXT("[ShipDesignRegistry]   Hardpoint allowed weapon Row='%s' Hardpoint='%s' WeaponType='%s' Design=%p"),
                *RowName.ToString(),
                *Src.Name,
                *WeaponTypeName,
                AllowedDesign);
        }

        Legacy->hardpoints.append(NewHardpoint);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Hardpoint built Row='%s' Hardpoint=%p Name='%s' Design='%s' AllowedTypes=%d"),
            *RowName.ToString(),
            NewHardpoint,
            *Src.Name,
            *Src.DesignName,
            Src.AllowedWeaponTypes.Num());
    }

    // Preserve the DEF's named presets and per-hardpoint type indices. Mission
    // loadout resolution searches this legacy list before constructing a ship.
    for (const FShipLoadout& Src : Row.Loadout)
    {
        auto* Load = new ShipLoad();
        Load->SetName(TCHAR_TO_ANSI(*Src.Name));
        for (int32 I=0; I<FMath::Min(16,Src.Stations.Num()); ++I)
            Load->SetStation(I,Src.Stations[I]);
        Legacy->loadouts.append(Load);
    }

    //-------------------------------------------------------------
    // Landing gear
    //-------------------------------------------------------------

    for (const FShipLandingGear& Src : Row.LandingGear)
    {
        if (Src.GearItems.Num() <= 0)
        {
            continue;
        }

        LandingGear* NewGear = new LandingGear();

        if (!Src.Name.IsEmpty())
        {
            NewGear->SetName(TCHAR_TO_ANSI(*Src.Name));
        }
        else if (!Src.DesignName.IsEmpty())
        {
            NewGear->SetName(TCHAR_TO_ANSI(*Src.DesignName));
        }
        else
        {
            NewGear->SetName("Landing Gear");
        }

        if (!Src.Abbrev.IsEmpty())
        {
            NewGear->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        for (const FLandingGearItem& Item : Src.GearItems)
        {
            NewGear->AddGear(
                nullptr,
                Item.Start,
                Item.End);

            UE_LOG(LogTemp, Log,
                TEXT("[ShipDesignRegistry]   LandingGear Item Row='%s' Model='%s' Start=%s End=%s"),
                *RowName.ToString(),
                *Item.ModelName,
                *Item.Start.ToString(),
                *Item.End.ToString());
        }

        ApplyComponentDesign(*NewGear, Src.DesignName);
        Legacy->landing_gear.append(NewGear);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] LandingGear built Row='%s' Gear=%p Name='%hs' Items=%d"),
            *RowName.ToString(),
            NewGear,
            NewGear->GetName(),
            Src.GearItems.Num());
    }

    //-------------------------------------------------------------
    // Flight decks
    //-------------------------------------------------------------

    int32 AuthoredDeckIndex=0;
    FShipFlightDeck ShuttleBay;
    const bool bUseShuttleBay = Row.FlightDeck.IsEmpty() &&
        FlightFacilityCatalog::ResolveShuttleBay(RowName,ShuttleBay);
    TConstArrayView<FShipFlightDeck> FlightFacilities(Row.FlightDeck);
    if (bUseShuttleBay)
        FlightFacilities = MakeArrayView(&ShuttleBay,1);
    for (const FShipFlightDeck& Authored : FlightFacilities)
    {
        FShipFlightDeck Src=Authored;
        if(!FlightFacilityCatalog::ResolveDeck(RowName,AuthoredDeckIndex++,Src))continue;
        FlightDeck* NewDeck = new FlightDeck();

        if (!NewDeck)
        {
            continue;
        }

        if (!Src.Name.IsEmpty())
        {
            NewDeck->SetName(TCHAR_TO_ANSI(*Src.Name));
        }

        if (!Src.Abbrev.IsEmpty())
        {
            NewDeck->SetAbbreviation(TCHAR_TO_ANSI(*Src.Abbrev));
        }

        if (Src.bLaunchDeck)
        {
            NewDeck->SetLaunchDeck();
        }

        if (Src.bRecoveryDeck)
        {
            NewDeck->SetRecoveryDeck();
        }
        if (bUseShuttleBay)
            NewDeck->SetSharedShuttleBay();

        NewDeck->Mount(
            Src.Location,
            Src.Size,
            Src.HullFactor);

        NewDeck->SetCamLoc(Src.CamLocation);
        NewDeck->SetAzimuth(Src.AzimuthRadians);
        NewDeck->SetBoundingBox(Src.BoundingBox);
        for (int32 RunwayIndex=0; RunwayIndex<Src.RunwayPoints.Num() && RunwayIndex<2; ++RunwayIndex)
            NewDeck->SetRunwayPoint(RunwayIndex, Src.RunwayPoints[RunwayIndex]);
        NewDeck->SetStartPoint(Src.StartPoint);
        NewDeck->SetEndPoint(Src.EndPoint);

        NewDeck->SetCycleTime(Src.CycleTime);
        // Respect the DataTable capacity independently of authored deck spots.
        NewDeck->SetMaxShips(Src.MaxShips);

        for (int32 i = 0;
            i < Src.ApproachPoints.Num() &&
            i < FlightDeck::NUM_APPROACH_PTS;
            ++i)
        {
            NewDeck->SetApproachPoint(
                i,
                Src.ApproachPoints[i]);
        }

        // Phase 10: capture the actual masks coming from the DataTable.
        // These are legacy ship-class bit masks, not ordinal class indexes.
        // Thunderbolt is type 0x4; no implicit wildcard or filter rewrite.
        int32 CompatibleThunderboltSpots = 0;
        int32 SpotIndex = 0;
        for (const FFlightDeckSlot& Spot : Src.Slots)
        {
            const uint32 FilterMask = static_cast<uint32>(Spot.FilterMask);
            const bool bThunderboltCompatible = (FilterMask & 0x00000004u) != 0u;
            CompatibleThunderboltSpots += bThunderboltCompatible ? 1 : 0;

            UE_LOG(LogTemp, Display,
                TEXT("[CarrierDeckImport][Slot] Row='%s' Deck='%s' Index=%d Filter=0x%08X ThunderboltCompatible=%d Location=%s"),
                *RowName.ToString(), *Src.Name, SpotIndex,
                FilterMask, bThunderboltCompatible ? 1 : 0,
                *Spot.Location.ToString());

            NewDeck->AddSlot(Spot.Location, Spot.FilterMask);
            ++SpotIndex;
        }

        UE_LOG(LogTemp, Display,
            TEXT("[CarrierDeckImport][Summary] Row='%s' Deck='%s' Launch=%d Recovery=%d DataMaxShips=%d RuntimeMaxShips=%d DataSpots=%d RuntimeSpots=%d ThunderboltSpots=%d ThunderboltSpaceLeft=%d"),
            *RowName.ToString(), *Src.Name,
            NewDeck->IsLaunchDeck() ? 1 : 0,
            NewDeck->IsRecoveryDeck() ? 1 : 0,
            static_cast<int32>(Src.MaxShips), NewDeck->GetMaxShips(),
            Src.Slots.Num(), NewDeck->NumSlots(),
            CompatibleThunderboltSpots, NewDeck->SpaceLeft(0x00000004));

        ApplyComponentDesign(*NewDeck, Src.DesignName);
        Legacy->flight_decks.append(NewDeck);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] FlightDeck built Row='%s' Deck=%p Name='%s' Launch=%d Recovery=%d Spots=%d Approaches=%d"),
            *RowName.ToString(),
            NewDeck,
            *Src.Name,
            Src.bLaunchDeck ? 1 : 0,
            Src.bRecoveryDeck ? 1 : 0,
            Src.Slots.Num(),
            Src.ApproachPoints.Num());
    }

    //-------------------------------------------------------------
// Squadrons / Hangar inventory
//-------------------------------------------------------------

    for (const FShipSquadron& Src : Row.Squadron)
    {
        if (Src.DesignName.IsEmpty() || Src.Count <= 0)
        {
            continue;
        }

        ShipDesign* SquadronDesign =
            ShipDesignRegistry::FindLegacy(FName(*Src.DesignName));

        if (!SquadronDesign)
        {
            UE_LOG(LogTemp, Error,
                TEXT("[ShipDesignRegistry] Squadron design NOT FOUND Row='%s' Squadron='%s' Design='%s'"),
                *RowName.ToString(),
                *Src.Name,
                *Src.DesignName);
            continue;
        }

        ShipSquadron* NewSquadron =
            new ShipSquadron();

        if (!NewSquadron)
        {
            continue;
        }

        NewSquadron->SetName(
            TCHAR_TO_ANSI(*Src.Name));

        NewSquadron->SetName(TCHAR_TO_ANSI(*Src.Name));
        NewSquadron->SetDesign(SquadronDesign);
        NewSquadron->SetCount(Src.Count);
        NewSquadron->SetAvail(Src.Avail);

        Legacy->squadrons.append(NewSquadron);

        UE_LOG(LogTemp, Log,
            TEXT("[ShipDesignRegistry] Squadron built Row='%s' Squadron=%p Name='%s' Design='%s' Count=%d Avail=%d"),
            *RowName.ToString(),
            NewSquadron,
            ANSI_TO_TCHAR(NewSquadron->GetName()),
            *Src.DesignName,
            Src.Count,
            Src.Avail);
    }

    //-------------------------------------------------------------
    // Death spiral / explosions
    //-------------------------------------------------------------

    for (const FShipDeathSpiral& Src : Row.DeathSpiral)
    {
        Legacy->death_spiral_time = Src.Time;

        for (int32 Index = 0; Index < FMath::Min(Src.Debris.Num(), int32(ShipDesign::MAX_DEBRIS)); ++Index)
        {
            const FDebris& Entry = Src.Debris[Index];
            ShipDebris& Fragment = Legacy->debris[Index];
            const FString Model = FPaths::GetBaseFilename(Entry.ModelName.TrimStartAndEnd());
            Fragment.VisualModel = NAME_None;
            if (!Model.IsEmpty())
            {
                FString ShipKey = ShipVisualCatalog::DefinitionName(Row.ShipName, Row.Model);
                const bool bMarakanHulk = ShipKey.RemoveFromStart(TEXT("Hulk-"));
                FString Folder;
                if (ShipKey == TEXT("Saber") && Model.Equals(TEXT("DebrisX"), ESearchCase::IgnoreCase))
                {
                    Folder = TEXT("/Game/Models/Saber/Debris");
                }
                else if ((Row.ShipEmpire == EShipEmpire::Pirate || Row.ShipEmpire == EShipEmpire::Zolon) &&
                    (Model.Equals(TEXT("Debris5"), ESearchCase::IgnoreCase) ||
                     Model.Equals(TEXT("Debris6"), ESearchCase::IgnoreCase) ||
                     Model.Equals(TEXT("Debris7"), ESearchCase::IgnoreCase) ||
                     Model.Equals(TEXT("DebrisX"), ESearchCase::IgnoreCase)))
                {
                    Folder = Row.ShipEmpire == EShipEmpire::Zolon
                        ? TEXT("/Game/Models/Debris/Zolon") : TEXT("/Game/Models/Debris/Pirate");
                }
                else if (Model.Equals(TEXT("Debris0A"), ESearchCase::IgnoreCase) ||
                    Model.Equals(TEXT("Debris0B"), ESearchCase::IgnoreCase) ||
                    Model.Equals(TEXT("Debris0C"), ESearchCase::IgnoreCase) ||
                    Model.Equals(TEXT("DebrisX"), ESearchCase::IgnoreCase))
                {
                    if (Row.ShipEmpire == EShipEmpire::Marakan || bMarakanHulk)
                        Folder = TEXT("/Game/Models/Debris/Marakan");
                    else if (Row.ShipEmpire == EShipEmpire::Terellian)
                        Folder = TEXT("/Game/Models/Debris/Terellian");
                }
                else if (!ShipKey.IsEmpty())
                {
                    Folder = TEXT("/Game/Models/") + ShipKey + TEXT("/Debris");
                }

                if (!Folder.IsEmpty())
                    Fragment.VisualModel = FName(*(Folder / Model / (TEXT("BP_") + Model)));
            }
            Fragment.SetCount(Entry.Count);
            Fragment.SetLife(FMath::TruncToInt(Entry.Life));
            Fragment.SetMass(Entry.Mass);
            Fragment.SetSpeed(Entry.Speed);
            Fragment.SetDrag(Entry.Drag);
            Fragment.SetLocation(Entry.Location);
            Fragment.SetFireType(static_cast<int>(Entry.FireType));
            for (int32 Fire = 0; Fire < FMath::Min(Entry.FireLocations.Num(), int32(ShipDebris::MAX_FIRE_LOCATIONS)); ++Fire)
                Fragment.SetFireLocation(Fire, Entry.FireLocations[Fire]);
        }

        const int32 MaxExplosions = FMath::Min(
            (int32)Src.Explosions.Num(),
            (int32)ShipExplosion::GetMaxExplosions());

        for (int32 i = 0; i < MaxExplosions; ++i)
        {
            const FExplosion& SrcExplosion = Src.Explosions[i];

            Legacy->explosion[i].SetType(SrcExplosion.Type);
            Legacy->explosion[i].SetTime(SrcExplosion.Time);
            Legacy->explosion[i].SetLocation(SrcExplosion.Location);
            Legacy->explosion[i].SetFinal(SrcExplosion.bFinal);

            UE_LOG(LogTemp, Log,
                TEXT("[ShipDesignRegistry] Explosion built Row='%s' Index=%d Type=%d Time=%.2f Loc=%s Final=%d"),
                *RowName.ToString(),
                i,
                SrcExplosion.Type,
                SrcExplosion.Time,
                *SrcExplosion.Location.ToString(),
                SrcExplosion.bFinal ? 1 : 0);
        }
    }
    UE_LOG(LogTemp, Log,
        TEXT("[ShipDesignRegistry] ConvertToLegacyDesign COMPLETE Row='%s' Reactors=%d Drives=%d Thrusters=%d NavSys=%d Sensors=%d Shields=%d Computers=%d Quantum=%d Farcasters=%d FlightDecks=%d LandingGear=%d Squadrons=%d Weapons=%d Hardpoints=%d"),
        *RowName.ToString(),
        Legacy->reactors.size(),
        Legacy->drives.size(),
        Legacy->thrusters.size(),
        Legacy->navsystems.size(),
        Legacy->sensors.size(),
        Legacy->shields.size(),
        Legacy->computers.size(),
        Legacy->quantum_drives.size(),
        Legacy->farcasters.size(),
        Legacy->flight_decks.size(),
        Legacy->landing_gear.size(),
        Legacy->squadrons.size(),
        Legacy->weapons.size(),
        Legacy->hardpoints.size());

    TArray<FShipSkin> EffectiveSkins=Row.Skin;
    for (const FShipSkin& SourceSkin : EffectiveSkins)
    {
        auto* Converted=new Skin(TCHAR_TO_ANSI(*SourceSkin.Name));
        Converted->SetNativeDefinition(SourceSkin);
        for (const FSkinMtlCell& Cell : SourceSkin.Cells)
        {
            auto* Mtl=new Material;
            CopyStringToAnsi(Mtl->name,UE_ARRAY_COUNT(Mtl->name),Cell.MaterialName);
            Mtl->Ka=Cell.AmbientColor.ToFColorSRGB(); Mtl->Kd=Cell.DiffuseColor.ToFColorSRGB();
            Mtl->Ks=Cell.SpecularColor.ToFColorSRGB(); Mtl->Ke=Cell.EmissiveColor.ToFColorSRGB();
            Mtl->power=Cell.SpecularPower; Mtl->bump=Cell.BumpScale;
            Converted->AddOwnedMaterial(Mtl);
        }
        Legacy->skins.append(Converted);
    }
    return Legacy;
}


    


