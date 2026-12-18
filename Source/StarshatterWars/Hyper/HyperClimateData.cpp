#include "HyperClimateData.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

TConstArrayView<FHyperWeatherTransition> FHyperWeatherTransition::Catalog()
{
    check(IsInGameThread());
    static const TArray<FHyperWeatherTransition> Rows = []()
    {
        TArray<FHyperWeatherTransition> Data;
        FString Text;
        const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Galaxy/hyper_weather.json");
        FText Reason;
        if (!FFileHelper::LoadFileToString(Text,*Path) ||
            !FJsonObjectConverter::JsonArrayStringToUStruct(Text,&Data,0,0,true,&Reason))
        {
            UE_LOG(LogTemp,Error,TEXT("Cannot read %s %s"),*Path,*Reason.ToString());
            Data.Reset();
        }
        return Data;
    }();
    return Rows;
}

EHyperSeason UHyperClimateLibrary::SeasonAt(double SolarLongitudeRadians, double LatitudeDegrees)
{
    if (!FMath::IsFinite(SolarLongitudeRadians) || !FMath::IsFinite(LatitudeDegrees))
        return EHyperSeason::Default;
    constexpr EHyperSeason Seasons[] = {
        EHyperSeason::Spring, EHyperSeason::Summer, EHyperSeason::Autumn, EHyperSeason::Winter
    };
    const double Phase = FMath::Fmod(SolarLongitudeRadians / UE_TWO_PI, 1.);
    const int32 Quarter = FMath::FloorToInt(Phase * 4. + .5);
    return Seasons[(Quarter + (LatitudeDegrees < 0. ? 2 : 0) + 4) % 4];
}

TArray<FHyperWeatherTransition> UHyperClimateLibrary::GetWeatherTransitions(
    EHyperBiome Biome, EHyperWeatherState FromState, EHyperSeason Season, bool bUseSpringFallback)
{
    TArray<FHyperWeatherTransition> Result;
    for (const auto& Row : FHyperWeatherTransition::Catalog())
        if (Row.Biome == Biome && Row.FromState == FromState && Row.SeasonParam.Contains(Season))
            Result.Add(Row);
    if (Result.IsEmpty() && bUseSpringFallback && Season != EHyperSeason::Spring &&
        Season != EHyperSeason::Default)
        return GetWeatherTransitions(Biome, FromState, EHyperSeason::Spring, false);
    return Result;
}
