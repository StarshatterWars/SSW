#include "WeatherController.h"
#include "HyperBiomes.h"
#include "Components/SceneComponent.h"

bool FWeatherArea::Contains(FVector Local) const
{
    const FVector D=Local-Centre;
    if (Radius>0.) return D.SizeSquared()<=Radius*Radius;
    if (FMath::Abs(D.Z)>Extent.Z) return false;
    if (!Outline.Num()) return FMath::Abs(D.X)<=Extent.X && FMath::Abs(D.Y)<=Extent.Y;
    bool Inside=false;
    for (int32 I=0,J=Outline.Num()-1; I<Outline.Num(); J=I++)
    {
        const FVector2D A=Outline[I], B=Outline[J];
        if ((A.Y>D.Y)!=(B.Y>D.Y) && D.X<(B.X-A.X)*(D.Y-A.Y)/(B.Y-A.Y)+A.X) Inside=!Inside;
    }
    return Inside;
}

void FWeatherExposure::Resolve(TConstArrayView<FWeatherArea> Areas,FVector Local,int32& Section,int32& Control)
{
    for (const auto& AreaDef:Areas)
    {
        if (!AreaDef.Contains(Local)) continue;
        if (!AreaDef.Biome.IsNone() && AreaDef.Priority>Section)
        {
            Biome=AreaDef.Biome;
            Section=AreaDef.Priority;
        }
        // A nested temperature zone must never re-enable precipitation.
        bSheltered|=AreaDef.bShelter;
        if ((AreaDef.TemperatureC.IsSet() || AreaDef.bShelter) && AreaDef.Priority>Control)
        {
            Area=AreaDef.Name;
            TemperatureC=AreaDef.TemperatureC;
            Control=AreaDef.Priority;
        }
    }
}

void FWeatherExposure::Apply(FPlanetClimateSample& Sample) const
{
    if (!Biome.IsNone()) Sample.Biome=Biome;
    if (TemperatureC.IsSet()) Sample.TemperatureCelsius=TemperatureC.GetValue();
    if (bSheltered)
    {
        Sample.Fog=0.;
        Sample.Precipitation=ESurfacePrecipitation::None;
        Sample.WeatherState=Weather::CLEAR;
    }
}

void UWeatherController::RegisterSite(USceneComponent* Frame,double UnitsPerMetre,TArray<FWeatherArea> Areas)
{
    if (!IsValid(Frame) || Frame->GetWorld()!=GetWorld() || !(UnitsPerMetre>0.)) return;
    Sites.RemoveAll([Frame](const FSite& Site){return !Site.Anchor.IsValid() || Site.Anchor.Get()==Frame;});
    if (Areas.IsEmpty()) return;
    auto& Site=Sites.AddDefaulted_GetRef();
    Site.Anchor=Frame;
    Site.UnitsPerMetre=UnitsPerMetre;
    Site.Areas=MoveTemp(Areas);
    for (const auto& Zone:Site.Areas)
    {
        FVector Size=Zone.Radius>0. ? FVector(Zone.Radius) : Zone.Extent;
        for (const auto& Vertex:Zone.Outline)
        {
            Size.X=FMath::Max(Size.X,FMath::Abs(Vertex.X));
            Size.Y=FMath::Max(Size.Y,FMath::Abs(Vertex.Y));
        }
        Site.Bounds+=Zone.Centre-Size;
        Site.Bounds+=Zone.Centre+Size;
    }
}

FWeatherExposure UWeatherController::At(const FVector& WorldPoint) const
{
    FWeatherExposure Result;
    int32 Section=MIN_int32,Control=MIN_int32;
    for (const auto& Site:Sites)
    {
        const auto* Frame=Site.Anchor.Get();
        if (!Frame || !Frame->IsRegistered() || (Frame->GetOwner() && Frame->GetOwner()->IsHidden())) continue;
        const FVector Local=Frame->GetComponentTransform().InverseTransformPosition(WorldPoint)/Site.UnitsPerMetre;
        if (Site.Bounds.IsInsideOrOn(Local)) Result.Resolve(Site.Areas,Local,Section,Control);
    }
    return Result;
}

EHyperWeatherState UWeatherController::Transition(EHyperBiome Biome,EHyperSeason Season,EHyperWeatherState State,double Roll)
{
    const auto Rows=UHyperClimateLibrary::GetWeatherTransitions(Biome,State,Season);
    for (const auto& Row:Rows)
    {
        Roll-=FMath::Clamp(Row.Probability,0.,1.);
        if (Roll<0.) return Row.ToState;
    }
    return State;
}

EHyperWeatherState UWeatherController::LocalState(const FPlanetClimateSample& C,const Weather& Forecast,
    double Seconds,uint32 Seed)
{
    using S=EHyperWeatherState;
    const auto Family=HyperBiomes::Match(C.Biome);
    if (!Family.HasSurfaceWeather()) return S::Clear;
    if (C.Precipitation==ESurfacePrecipitation::Sand) return S::SandStorm;
    if (C.Precipitation==ESurfacePrecipitation::Snow) return C.WeatherState==Weather::STORM ? S::Blizzard : S::Snowy;
    if (C.WeatherState==Weather::STORM) return S::ThunderstormHeavyRain;
    if (C.WeatherState==Weather::FOG) return S::Foggy;
    if (C.Precipitation==ESurfacePrecipitation::Rain) return S::Rainy;
    if (C.WeatherState==Weather::OVERCAST) return S::Overcast;
    if (C.WeatherState==Weather::CLEAR) return S::Clear;
    const S Base=C.WeatherState==Weather::HIGH_CLOUDS ? S::PartlyCloudy : S::Cloudy;
    // Only vary fair-weather cloud cover. The shared front and scripted
    // weather stay authoritative. A stable time bucket avoids per-frame rolls.
    if (Forecast.FrontStrength()<0.) return Base;
    const int64 Slot=FMath::FloorToInt64(Seconds/900.);
    FRandomStream Random(HashCombine(Seed,GetTypeHash(Slot)));
    return Transition(Family.Id,C.Season,Base,Random.FRand());
}

void UWeatherController::ApplyState(EHyperWeatherState State,FPlanetClimateSample& C)
{
    using S=EHyperWeatherState;
    using P=ESurfacePrecipitation;
    C.Precipitation=P::None;
    switch (State)
    {
    case S::Clear: case S::Windy: C.WeatherState=Weather::CLEAR; break;
    case S::PartlyCloudy: C.WeatherState=Weather::HIGH_CLOUDS; break;
    case S::Cloudy: C.WeatherState=Weather::MODERATE_CLOUDS; break;
    case S::Foggy: C.WeatherState=Weather::FOG; C.Fog=FMath::Max(.65,C.Fog); break;
    case S::Overcast: C.WeatherState=Weather::OVERCAST; break;
    case S::LightRain: case S::Rainy:
        C.WeatherState=Weather::OVERCAST;
        C.Precipitation=C.TemperatureCelsius<=1. ? P::Snow : P::Rain;
        break;
    case S::Snowy: C.WeatherState=Weather::OVERCAST; C.Precipitation=P::Snow; break;
    case S::Blizzard: C.WeatherState=Weather::STORM; C.Precipitation=P::Snow; break;
    case S::SandStorm: C.WeatherState=Weather::STORM; C.Precipitation=P::Sand; break;
    case S::Thunderstorm: C.WeatherState=Weather::STORM; break;
    case S::HailStorm: case S::ThunderstormHeavyRain:
        C.WeatherState=Weather::STORM;
        C.Precipitation=C.TemperatureCelsius<=1. ? P::Snow : P::HeavyRain;
        break;
    }
}
