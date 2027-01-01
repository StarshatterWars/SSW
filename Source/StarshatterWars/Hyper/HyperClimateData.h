#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "GameStructs.h"
#include "HyperClimateData.generated.h"

UENUM(BlueprintType)
enum class ESurveyLuminosity : uint8
{
    Unknown, Hypergiant, Ia, Iab, Ib, II, III, IV, V, VI, VII
};

USTRUCT(BlueprintType)
struct FStellarSurvey
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="Climate")
    FString Designation;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    ESurveyLuminosity LuminosityClass=ESurveyLuminosity::Unknown;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double TemperatureK=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double LuminositySolar=0.;
};

UENUM(BlueprintType)
enum class EPlanetSurveyClass : uint8
{
    Unknown, D, H, J, K, L, M, N, P
};

USTRUCT(BlueprintType)
struct FPlanetSurvey
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EPlanetSurveyClass Classification=EPlanetSurveyClass::Unknown;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double MeanCelsius=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double MeanHumidity=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double RelativeFlux=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EAtmosphereType AtmosphereType=EAtmosphereType::Unknown;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    bool bRequiresSealedHabitat=false;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double DatumHpa=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double GravityMps2=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double RadiusMetres=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double SpecificGasConstant=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double SolarHourSeconds=0.;
    double Response=.18, EquilibriumK=255.;
};
// Persist names, never Blueprint ordinals. The upper three bits are SSW extensions.
UENUM(BlueprintType, meta=(Bitflags, UseEnumValuesAsMaskValuesInEditor="true"))
enum class EHyperBiome : uint8
{
    None=0, Aquatic=1, Grassland=2, Forest=4, Desert=8, Tundra=16,
    Wetland=32, Alpine=64, Barren=128
};
ENUM_CLASS_FLAGS(EHyperBiome)

USTRUCT(BlueprintType)
struct FHyperBiomeDefinition
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="Climate")
    FName Name;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EHyperBiome Id=EHyperBiome::None;
    UPROPERTY()
    EHyperBiome Traits=EHyperBiome::None;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    FVector Climate=FVector::ZeroVector;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    FLinearColor Tint=FLinearColor::White;
};

UENUM(BlueprintType)
enum class EHyperSeason : uint8 { Spring, Summer, Autumn UMETA(DisplayName="Fall"), Winter, Default };

UENUM(BlueprintType)
enum class EHyperWeatherState : uint8
{
    Clear, Cloudy, PartlyCloudy, Overcast, Rainy, LightRain, Thunderstorm,
    Windy, Foggy, Snowy, Blizzard, SandStorm, HailStorm, ThunderstormHeavyRain
};

USTRUCT(BlueprintType)
struct FHyperWeatherTransition
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EHyperBiome Biome=EHyperBiome::None;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    FName Name;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EHyperWeatherState FromState=EHyperWeatherState::Clear;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    EHyperWeatherState ToState=EHyperWeatherState::Clear;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    double Probability=0.;
    UPROPERTY(BlueprintReadOnly, Category="Climate")
    TArray<EHyperSeason> SeasonParam;

    // Game thread only. Original row probabilities are independent authoring data.
    static TConstArrayView<FHyperWeatherTransition> Catalog();
};

UCLASS()
class UHyperClimateLibrary : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintPure, Category="Climate")
    static FStellarSurvey GetStellarSurvey(const FString& SystemName);

    UFUNCTION(BlueprintPure, Category="Climate")
    static FPlanetSurvey GetPlanetSurvey(const FString& SystemName,const FString& BodyName);

    // Longitude advances from the northward equinox in radians.
    UFUNCTION(BlueprintPure, Category="Climate")
    static EHyperSeason SeasonAt(double SolarLongitudeRadians, double LatitudeDegrees);

    UFUNCTION(BlueprintCallable, Category="Climate")
    static TArray<FHyperWeatherTransition> GetWeatherTransitions(EHyperBiome Biome,
        EHyperWeatherState FromState, EHyperSeason Season, bool bUseSpringFallback=true);
};
