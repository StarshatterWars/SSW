#include "RegionalWeather.h"
#include "FractalVerseGameMode.h"
#include "StarshatterEnvironmentSubsystem.h"
#include "HyperPlanetClimate.h"
#include "TerrainRegion.h"
#include "OrbitalBody.h"
#include "BodyRotation.h"
#include "PlanetFront.h"
#include "Engine/World.h"

void FRegionalWeather::Refresh(OrbitalRegion* Area,FString System,const FString& Name,double Now)
{
    System.RemoveFromEnd(TEXT(" System"));
    const auto* Parent=Area ? Area->Primary() : nullptr;
    if (!Parent || (Parent->GetType()!=Orbital::PLANET && Parent->GetType()!=Orbital::MOON))
    {
        *this={};
        return;
    }
    const FString BodyName(UTF8_TO_TCHAR(Parent->GetName()));
    const FString Identity=System+TEXT("/")+BodyName;
    // Regional workers and pilots may subscribe on different frames. Align
    // both the observation and its orbit solution to the same service epoch.
    const double Boundary=FMath::FloorToDouble(Now/5.)*5.;
    if (Stamp==Boundary && Region==Name && Key==Identity) return;
    *this={};
    const auto* Body=static_cast<const OrbitalBody*>(Parent);
    const auto* Planet=Body->GetType()==Orbital::MOON ? Body->Primary() : Body;
    if (!Planet || !Planet->Primary() || Body->Radius()<=0.) return;
    const auto Survey=UHyperClimateLibrary::GetPlanetSurvey(System,BodyName);
    if (Survey.DatumHpa<=0. || Survey.AtmosphereType==EAtmosphereType::Airless ||
        Survey.AtmosphereType==EAtmosphereType::Unknown) return;
    Key=Identity;
    Region=Name;
    Stamp=Boundary;
    // Same epoch as the orbit simulation. The stamp is elapsed universe time,
    // never regional uptime, client wall time or the campaign progression clock.
    Seconds=StarSystem::GetStardate()-StarSystem::GetSimulationTime()+Stamp;
    const auto Year=HyperPlanetClimate::SolarYear(Body,Seconds);
    Declination=Year.Declination;
    TemperatureDelta=Survey.Response*Survey.EquilibriumK*(FMath::Sqrt(FMath::Sqrt(Year.FluxRatio))-1.);
    const double Offset=Seconds-StarSystem::GetStardate();
    const FVector Equator=BodyRotation::EquatorialSun(Planet->Primary()->PredictLocation(Offset)-Planet->PredictLocation(Offset),
        Planet->InclinationRadians(),Planet->Retrograde() ? -Body->Tilt() : Body->Tilt());
    const double Longitude=FMath::Atan2(Equator.Y,Equator.X)-BodyRotation::Phase(*Body,Seconds);
    Sun=FVector(FMath::Cos(Longitude)*FMath::Cos(Declination),FMath::Sin(Longitude)*FMath::Cos(Declination),FMath::Sin(Declination));
    if (Area->GetType()==Orbital::TERRAIN)
    {
        // Inactive regions need not have ticked their presentation. The sun
        // is already in the rotating body frame, so do not spin the site again.
        const auto* TerrainSite=static_cast<const TerrainRegion*>(Area);
        const FVector Site=TerrainSite->HasSurfaceSite()
            ? TerrainSite->SurfaceVectorToOrbital(FVector::UpVector) : FVector::ForwardVector;
        Hour=BodyRotation::SolarHour(Site,Sun);
    }
    Seed=FCrc::StrCrc32(*Key);
    Radius=Body->Radius();
    SpinRate=Body->Rotation()>0. ? (Body->Retrograde() ? -1. : 1.)*UE_DOUBLE_TWO_PI/Body->Rotation() : 0.;
    Humidity=Survey.MeanHumidity;
    Celsius=Survey.MeanCelsius;
    Pressure=Survey.DatumHpa;
    Gravity=Survey.GravityMps2;
    GasConstant=Survey.SpecificGasConstant;
    Dust=Survey.Classification==EPlanetSurveyClass::H;
}

const FRegionalWeather* FRegionalWeather::Find(const FString& BodyKey,const UWorld* World)
{
    if (!World || World->GetNetMode()!=NM_Client) return nullptr;
    const auto* Controller=Cast<AFractalVerseController>(World->GetFirstPlayerController());
    if (!Controller) return nullptr;
    const auto& Data=Controller->RegionalWeather();
    return Data.Stamp>=0. && Data.Key==BodyKey && Data.Region==Controller->FlightRegion() ? &Data : nullptr;
}

const FRegionalWeather* FRegionalWeather::ForSite(const TerrainRegion& Site)
{
    if (!IsInGameThread() || !Site.Primary() || !Site.System()) return nullptr;
    const auto* Env=UStarshatterEnvironmentSubsystem::Get();
    const auto* World=Env ? Env->GetWorld() : nullptr;
    if (!World || World->GetNetMode()!=NM_Client) return nullptr;
    FString System(UTF8_TO_TCHAR(Site.System()->GetName()));
    System.RemoveFromEnd(TEXT(" System"));
    const auto* Data=Find(System+TEXT("/")+UTF8_TO_TCHAR(Site.Primary()->GetName()),World);
    return Data && Data->Region==UTF8_TO_TCHAR(Site.GetName()) ? Data : nullptr;
}

double FRegionalWeather::Time(const TerrainRegion& Site)
{
    const auto* Data=ForSite(Site);
    return Data ? Data->Seconds : StarSystem::GetStardate();
}

void FRegionalWeather::Trace(const TCHAR* Side) const
{
#if UE_BUILD_DEVELOPMENT
    if (Stamp<0. || !FParse::Param(FCommandLine::Get(),TEXT("NullRHI"))) return;
    const Weather::FForcing Field{Seed,Radius,Seconds,SpinRate,Humidity,Celsius+TemperatureDelta,
        Declination,Sun,Dust,Pressure,Gravity,GasConstant,Celsius};
    const auto Sample=Weather::ForecastAt(Field,FVector::ForwardVector);
    UE_LOG(LogTemp,Display,TEXT("[RegionalWeather] %s %s %s tick=%.3f time=%.3f seed=%u solar=%.6f pressure=%.5f cloud=%.6f wind=%.5f,%.5f,%.5f"),
        Side,*Key,*Region,Stamp,Seconds,Seed,BodyRotation::SolarHour(FVector::ForwardVector,Sun),Pressure+Sample.PressureDelta,Sample.Cloud,
        Sample.WindMps.X,Sample.WindMps.Y,Sample.WindMps.Z);
#endif
}
