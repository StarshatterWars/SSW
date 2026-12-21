#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "HyperPlanetClimate.h"
#include "WeatherController.generated.h"

// Shapes use metres relative to a registered site. Supply the sampled outline
// of a closed spline for a non-rectangular section.
struct FWeatherArea
{
    FName Name, Biome;
    FVector Centre{}, Extent{};
    double Radius=0.;
    TArray<FVector2D> Outline;
    TOptional<double> TemperatureC;
    int32 Priority=0;
    bool bShelter=false;
    bool Contains(FVector Local) const;
};

struct FWeatherExposure
{
    FName Area, Biome;
    TOptional<double> TemperatureC;
    bool bSheltered=false;
    void Resolve(TConstArrayView<FWeatherArea> Areas, FVector Local, int32& SectionPriority, int32& ControlPriority);
    void Apply(FPlanetClimateSample& Sample) const;
};

UCLASS()
class STARSHATTERWARS_API UWeatherController : public UWorldSubsystem
{
    GENERATED_BODY()
public:
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    TOptional<FVector> ProbeEye;
#endif
    void RegisterSite(USceneComponent* Frame, double UnitsPerMetre, TArray<FWeatherArea> Areas);
    FWeatherExposure At(const FVector& WorldPoint) const;
    static EHyperWeatherState Transition(EHyperBiome Biome, EHyperSeason Season, EHyperWeatherState State, double Roll);
    static EHyperWeatherState LocalState(const FPlanetClimateSample& Climate, const Weather& Forecast,
        double Seconds, uint32 Seed);
    static void ApplyState(EHyperWeatherState State, FPlanetClimateSample& Sample);
private:
    struct FSite
    {
        TWeakObjectPtr<USceneComponent> Anchor;
        double UnitsPerMetre;
        TArray<FWeatherArea> Areas;
        FBox Bounds{ForceInit};
    };
    TArray<FSite> Sites;
};
