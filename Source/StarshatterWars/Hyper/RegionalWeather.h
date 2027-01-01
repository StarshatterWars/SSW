#pragma once
#include "CoreMinimal.h"
#include "RegionalWeather.generated.h"

class OrbitalRegion;
class TerrainRegion;

// Sent only to regional subscribers. Locations use the same moving atmospheric
// field, rather than sharing one pilot's wind, altitude or indoor exposure.
USTRUCT()
struct FRegionalWeather
{
    GENERATED_BODY()
    UPROPERTY() FString Key;
    UPROPERTY() FString Region;
    UPROPERTY() double Stamp=-1.;
    UPROPERTY() double Seconds=0.;
    UPROPERTY() double Hour=-1.;
    UPROPERTY() double Declination=0.;
    UPROPERTY() double TemperatureDelta=0.;
    UPROPERTY() FVector Sun=FVector::ZeroVector;
    UPROPERTY() uint32 Seed=0;
    UPROPERTY() double Radius=0.;
    UPROPERTY() double SpinRate=0.;
    UPROPERTY() double Humidity=0.;
    UPROPERTY() double Celsius=0.;
    UPROPERTY() double Pressure=0.;
    UPROPERTY() double Gravity=0.;
    UPROPERTY() double GasConstant=0.;
    UPROPERTY() bool Dust=false;

    void Refresh(OrbitalRegion* Area,FString System,const FString& Name,double Now);
    static const FRegionalWeather* Find(const FString& BodyKey,const UWorld* World);
    static const FRegionalWeather* ForSite(const TerrainRegion& Site);
    static double Time(const TerrainRegion& Site);
    void Trace(const TCHAR* Side) const;
};
