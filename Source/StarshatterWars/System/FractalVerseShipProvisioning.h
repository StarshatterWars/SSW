#pragma once
#include "FractalVerseState.h"
class SimRegion;
class FFractalVerseShipProvisioning
{
public:
    static bool Plan(const FFractalVersePilot& Pilot,int32 SpawnSlot,FFractalVersePlayerShip& Out,FString& Reason);
    static bool CaptureLocation(FFractalVersePlayerShip& Record, const SimRegion* Region);
    static bool Validate(const FFractalVersePlayerShip& Ship);
};
