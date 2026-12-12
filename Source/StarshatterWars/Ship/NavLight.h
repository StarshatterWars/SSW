/*  Project Starshatter Wars
    Fractal Dev Studios
    Copyright (C) 2025-2026. All Rights Reserved.

    ORIGINAL AUTHOR AND STUDIO: John DiCamillo / Destroyer Studios LLC

    SUBSYSTEM:    Stars.exe
    FILE:         NavLight.h
    AUTHOR:       Carlos Bott

    OVERVIEW
    ========
    Navigation Lights System class.

    Simulation state and authored beacon definitions for Unreal navigation lights.
*/

#pragma once

#include "Types.h"
#include "SimSystem.h"
#include "GameStructs_System.h"

#include "Delegates/Delegate.h"
#include "Math/Vector.h"
#include "Math/Rotator.h"
#include "Math/Color.h"

class NavLight : public SimSystem
{
public:
    enum Constants
    {
        MAX_LIGHTS = 8
    };

    explicit NavLight(double InPeriod);
    NavLight(const NavLight& Rhs);
    virtual ~NavLight();

    static void Initialize();
    static void Close();

    int  NumBeacons() const { return NumLights; }
    bool IsEnabled() const { return bEnabled; }

    virtual void Enable();
    virtual void Disable();

    FSimpleDelegate OnEnabledChanged;

    virtual void AddBeacon(
        const FString& InName,
        const FVector& InLocation,
        const FRotator& InRotation,
        const FLinearColor& InColor,
        float InIntensity,
        float InRadius,
        EShipNavLightMode InMode,
        float InBlinkInterval,
        float InPhaseOffset
    );

    const char* GetBeaconName(int Index) const;
    FVector GetBeaconLocalLocation(int Index) const;
    FRotator GetBeaconLocalRotation(int Index) const;
    FLinearColor GetBeaconColor(int Index) const;
    float GetBeaconIntensity(int Index) const;
    float GetBeaconRadius(int Index) const;
    EShipNavLightMode GetBeaconMode(int Index) const;
    float GetBeaconBlinkInterval(int Index) const;
    float GetBeaconPhaseOffset(int Index) const;

protected:
    bool IsValidBeaconIndex(int Index) const;

protected:
    double Period;
    bool bEnabled;

    int NumLights;

    Text BeaconName[MAX_LIGHTS];

    FVector LocalLocation[MAX_LIGHTS];
    FRotator LocalRotation[MAX_LIGHTS];

    FLinearColor Color[MAX_LIGHTS];
    float Intensity[MAX_LIGHTS];
    float Radius[MAX_LIGHTS];

    EShipNavLightMode Mode[MAX_LIGHTS];
    float BlinkInterval[MAX_LIGHTS];
    float PhaseOffset[MAX_LIGHTS];

};