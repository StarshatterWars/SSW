#include "HyperPlanetClimate.h"
#include "HyperBiomes.h"
#include "WSClimateTable.h"

#include "TerrainRegion.h"
#include "Dom/JsonObject.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    struct FBiome
    {
        const TCHAR* Name;
        FVector Climate;
        FLinearColor Tint;
    };

    // Temperature (scaled by 30 C), humidity, and normalized altitude/slope.
    const FBiome Biomes[] = {
        {TEXT("Barren"),    {-.4, .02, .25}, {.79f, .78f, .77f}},
        {TEXT("GasGiant"),  {-.6, .00, .00}, {1.f, 1.f, 1.f}},
        {TEXT("Desert"),    {1.0, .13, .12}, {1.08f, .92f, .77f}},
        {TEXT("Grassland"), {.53, .43, .15}, {.95f, 1.f, .84f}},
        {TEXT("Forest"),    {.60, .70, .18}, {.83f, .98f, .85f}},
        {TEXT("Wetland"),   {.63, .85, .02}, {.78f, .91f, .84f}},
        {TEXT("Aquatic"),   {.54, .99, -.25}, {.80f, .93f, .99f}},
        {TEXT("Tundra"),    {-.2, .47, .21}, {.86f, .90f, .96f}},
        {TEXT("Alpine"),    {-.17, .51, .85}, {1.02f, 1.04f, 1.07f}}
    };

    struct FClimate
    {
        double Temperature = -42.;
        double Humidity = .02;
        HyperBiomes::FPalette Palette;
        TArray<FName> AllowedBiomes = {TEXT("Barren")};
    };

    FString ClimateKey(FStringView System, FStringView Body)
    {
        FString Name(System);
        Name.RemoveFromEnd(TEXT(" System"));
        return Name + TEXT("/") + FString(Body);
    }

    struct FCatalog
    {
        TMap<FString, FClimate> Bodies;
        TMap<FString, double> SiteLatitudes;

        FCatalog()
        {
            FString Source;
            TSharedPtr<FJsonObject> Data;
            const FString Path = FPaths::ProjectContentDir() / TEXT("GameData/Galaxy/planet_biomes.json");
            if (!FFileHelper::LoadFileToString(Source, *Path) ||
                !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Data) || !Data.IsValid())
                return;
            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (Data->TryGetArrayField(TEXT("bodies"), Rows))
            {
                for (const auto& Value : *Rows)
                {
                    const auto& Row = Value->AsObject();
                    FString System, Body;
                    const TArray<TSharedPtr<FJsonValue>>* Allowed = nullptr;
                    FClimate Climate;
                    if (!Row.IsValid() || !Row->TryGetStringField(TEXT("system"), System) ||
                        !Row->TryGetStringField(TEXT("body"), Body) ||
                        !Row->TryGetNumberField(TEXT("temperatureCelsius"), Climate.Temperature) ||
                        !Row->TryGetNumberField(TEXT("humidity"), Climate.Humidity) ||
                        !Row->TryGetArrayField(TEXT("biomes"), Allowed) || Allowed->IsEmpty())
                        continue;
                    Climate.AllowedBiomes.Reset();
                    for (const auto& Biome : *Allowed)
                    {
                        const FName Name(*Biome->AsString());
                        if (Climate.Palette.Add(Name)) Climate.AllowedBiomes.AddUnique(Name);
                        else UE_LOG(LogTemp,Warning,TEXT("Unknown biome %s on %s/%s"),*Name.ToString(),*System,*Body);
                    }
                    if (Climate.AllowedBiomes.IsEmpty()) continue;
                    Bodies.Add(ClimateKey(System, Body), MoveTemp(Climate));
                }
            }
            if (Data->TryGetArrayField(TEXT("sites"), Rows))
            {
                for (const auto& Value : *Rows)
                {
                    const auto& Row = Value->AsObject();
                    FString System, Body, Site;
                    double Latitude = 0.;
                    if (Row.IsValid() && Row->TryGetStringField(TEXT("system"), System) &&
                        Row->TryGetStringField(TEXT("body"), Body) && Row->TryGetStringField(TEXT("site"), Site) &&
                        Row->TryGetNumberField(TEXT("latitudeDegrees"), Latitude))
                        SiteLatitudes.Add(ClimateKey(System, Body) + TEXT("/") + Site, Latitude);
                }
            }
        }
    };
    const FCatalog& GetClimateCatalog()
    {
        static const FCatalog Catalog;
        return Catalog;
    }
}

TOptional<FVector> HyperPlanetClimate::PredictContact(const FVector& Location, const FVector& Velocity,
    double CellWidth, double Altitude)
{
    if (CellWidth <= 0. || Velocity.ContainsNaN() || Location.ContainsNaN() || !FMath::IsFinite(Altitude))
        return {};
    const FVector Along(Velocity.X, Velocity.Y, 0.);
    const double Speed = Along.Size();
    // Never drop the live collision anchor. Add at most one neighbouring patch.
    if (Speed < 5. || Altitude > 1500. + FMath::Clamp(-Velocity.Z,0.,1000.) * 2.) return {};
    const double Lead = FMath::Min(Speed * 2., CellWidth);
    if (Lead < CellWidth * .6) return {};
    return Location + Along * (Lead / Speed) + FVector(0,0,FMath::Clamp(Velocity.Z * Lead / Speed,-CellWidth,0.));
}

TSharedPtr<const FWSClimateTable, ESPMode::ThreadSafe> HyperPlanetClimate::BuildSurfaceTable(
    FStringView System, FStringView Body)
{
    check(IsInGameThread());
    const FString Key = ClimateKey(System,Body);
    const FClimate* Profile = GetClimateCatalog().Bodies.Find(Key);
    if (!Profile || Profile->AllowedBiomes.Contains(TEXT("GasGiant"))) return {};
    static TMap<FString,TWeakPtr<const FWSClimateTable,ESPMode::ThreadSafe>> Tables;
    if (auto Existing = Tables.FindRef(Key).Pin()) return Existing;
    auto Table = MakeShared<FWSClimateTable,ESPMode::ThreadSafe>();
    auto& Rules=Table->Rules;
    Rules.Seed=FCrc::StrCrc32(*Key);
    const auto& Palette=Profile->Palette;
    using EFamily=HyperBiomes::EFamily;
    Rules.bForest=Palette.Has(EFamily::Forest);
    Rules.bMeadow=Palette.bMeadow;
    Rules.bMarsh=Palette.bMarsh;
    Rules.bUpland=Palette.Has(EFamily::Tundra);
    Rules.bDry=Palette.Has(EFamily::Desert) || Profile->AllowedBiomes.Contains(TEXT("Barren"));
    using EKind=FWSBiomeRules::EKind;
    Rules.Species={
        {TEXT("Janek_Grass1"),EKind::Grass}, {TEXT("Janek_Rock1"),EKind::Stone},
        {TEXT("Janek_Rock3"),EKind::Stone}, {TEXT("SM_wooden_stick"),EKind::Litter},
        {TEXT("SM_Fern_03"),EKind::Fern}, {TEXT("SM_Mushroom_Cluster"),EKind::Fungi},
        {TEXT("SM_ScotsPineTall_01"),EKind::Canopy},
        {TEXT("SM_EuropeanHornbeam_Forest_09"),EKind::Canopy},
        {TEXT("SM_grass_medium_01_grass_medium_01_large_a_LOD0"),EKind::Grass},
        {TEXT("wjwwdbj_tier_2"),EKind::Lichen}, {TEXT("wfstchwaw_tier_2"),EKind::Moss},
        {TEXT("vimrfjsaw_tier_2"),EKind::Moss}};
    Table->bVegetated=Rules.bForest || Rules.bMeadow || Rules.bMarsh;
    constexpr int32 N = FWSClimateTable::N;
    // Fold Hyper's allowed climate profiles into a small per-body transfer table.
    // Static terrain deliberately excludes local time, weather and seasonal changes.
    for (int32 Z=0;Z<N;++Z)
    for (int32 Y=0;Y<N;++Y)
    for (int32 X=0;X<N;++X)
    {
        const double Relief = double(Z)/(N-1);
        const double Temp = Profile->Temperature + (double(X)/(N-1)-.5)*36. - 19.5*Relief;
        const double Wet = FMath::Clamp(Profile->Humidity+(double(Y)/(N-1)-.5)*.85,0.,1.);
        const FVector Input(Temp/30.,Wet,Relief);
        double Total=0.;
        FVector Weighted=FVector::ZeroVector;
        for (const auto& Biome : Biomes)
        {
            if (!Profile->AllowedBiomes.Contains(FName(Biome.Name))) continue;
            const double Weight=FMath::Exp(-3.5*FVector::DistSquared(Input,Biome.Climate));
            Weighted+=Biome.Climate*Weight;
            Total+=Weight;
        }
        const FVector Climate=Total>UE_SMALL_NUMBER ? FMath::Lerp(Input,Weighted/Total,.45) : Input;
        Table->Values[X+N*(Y+N*Z)] = FVector2f(float(FMath::Clamp(.5+Climate.X*.5,0.,1.)),
            float(FMath::Clamp(Climate.Y,0.,1.)));
    }
    Tables.Add(Key,Table);
    return Table;
}

FPlanetClimateSample HyperPlanetClimate::Sample(FStringView System, FStringView Body, FStringView Site,
    const FVector2D& SurfaceMetres, double ElevationMetres, double Slope,
    double LocalHour, double Stardate, Weather::STATE WeatherState)
{
    const FCatalog& Catalog = GetClimateCatalog();
    static const FClimate Barren;
    const FString Key = ClimateKey(System, Body);
    const FClimate* Profile = Catalog.Bodies.Find(Key);
    if (!Profile)
        Profile = &Barren;
    const double Latitude = Catalog.SiteLatitudes.FindRef(Key + TEXT("/") + FString(Site));
    const double NoiseOffset = static_cast<double>(FCrc::StrCrc32(*Key) % 1024) / 8.;
    const FVector2D Map = SurfaceMetres / 6400. + FVector2D(NoiseOffset, NoiseOffset * .7);
    const double ClimateNoise = FMath::PerlinNoise2D(Map);
    const double LandShape = FMath::Max(0., ElevationMetres) / 3000. + FMath::Clamp(Slope, 0., 1.) * .4;
    const double LongTermTemp = Profile->Temperature - FMath::Abs(Latitude) * .12 - ElevationMetres * .0065 + ClimateNoise * 5.;
    const double LongTermHumidity = FMath::Clamp(Profile->Humidity + FMath::PerlinNoise2D(Map * 1.3) * .28, 0., 1.);
    const FVector Input(LongTermTemp / 30., LongTermHumidity, LandShape);

    FPlanetClimateSample Result;
    Result.LocalHour = FMath::Fmod(FMath::Fmod(LocalHour, 24.) + 24., 24.);
    Result.WeatherState = WeatherState;
    const double LatitudeRadians = FMath::DegreesToRadians(Latitude);
    const double HourAngle = (Result.LocalHour - 12.) * UE_TWO_PI / 24.;
    const double Meridian = FMath::Cos(HourAngle);
    // Match the surface presentation axes: east, north, up.
    Result.DirectionToSun = FVector(-FMath::Sin(HourAngle),
        -FMath::Sin(LatitudeRadians) * Meridian, FMath::Cos(LatitudeRadians) * Meridian);
    const double Daylight = FMath::Clamp((Result.DirectionToSun.Z + .04) / .24, 0., 1.);
    Result.Sunlight = Daylight * Daylight * (3. - 2. * Daylight);
    double Best = -1.;
    double Second = -1.;
    const FBiome* FirstBiome = &Biomes[0];
    const FBiome* SecondBiome = FirstBiome;
    for (const FBiome& Biome : Biomes)
    {
        if (!Profile->AllowedBiomes.Contains(FName(Biome.Name)))
            continue;
        const double Score = FMath::Exp(-3.5 * FVector::DistSquared(Input, Biome.Climate));
        if (Score > Best)
        {
            Second = Best;
            SecondBiome = FirstBiome;
            Best = Score;
            FirstBiome = &Biome;
        }
        else if (Score > Second)
        {
            Second = Score;
            SecondBiome = &Biome;
        }
    }
    Result.Biome = FName(FirstBiome->Name);
    Result.NeighborBiome = Second > 0. ? FName(SecondBiome->Name) : Result.Biome;
    Result.NeighborWeight = Second > 0. ? Second / (Best + Second) : 0.;
    Result.GroundTint = FMath::Lerp(FirstBiome->Tint, SecondBiome->Tint, Result.NeighborWeight);

    // Hyper's biome controllers keep climate, seasons, and active weather
    // distinct. The simulation weather remains authoritative for visibility.
    const double Season = FMath::Sin(Stardate / (86400. * 365.25) * UE_TWO_PI);
    const double Day = FMath::Cos((Result.LocalHour - 14.) / 24. * UE_TWO_PI);
    Result.TemperatureCelsius = LongTermTemp + Day * 4. + Season * Latitude * .11;
    Result.Humidity = LongTermHumidity;
    const auto Family=HyperBiomes::Match(Result.Biome);
    if (!Family.HasSurfaceWeather())
        return Result;

    if (WeatherState == Weather::STORM)
    {
        Result.Precipitation = Family.Has(HyperBiomes::EFamily::Desert) ? ESurfacePrecipitation::Sand
            : Result.TemperatureCelsius <= 1. ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::HeavyRain;
        Result.Fog = .67;
        Result.Sunlight *= .48;
    }
    else if (WeatherState == Weather::FOG)
    {
        Result.Fog = .7;
        Result.Sunlight *= .7;
    }
    else if (WeatherState == Weather::OVERCAST)
    {
        Result.Fog = .2;
        Result.Sunlight *= .76;
        if (Result.Humidity > .56)
            Result.Precipitation = Result.TemperatureCelsius <= 1. ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::Rain;
    }
    else if (WeatherState == Weather::MODERATE_CLOUDS)
    {
        Result.Fog = .10;
        Result.Sunlight *= .91;
    }
    return Result;
}

FPlanetClimateSample HyperPlanetClimate::Sample(const TerrainRegion& Region, const FVector2D& SurfaceMetres,
    double ElevationMetres, double Slope)
{
    const Orbital* Parent = Region.Primary();
    const StarSystem* System = Region.System();
    return Sample(System ? UTF8_TO_TCHAR(System->GetName()) : TEXT(""),
        Parent ? UTF8_TO_TCHAR(Parent->GetName()) : TEXT(""), UTF8_TO_TCHAR(Region.GetName()),
        SurfaceMetres, ElevationMetres, Slope, Region.DayPhase(), StarSystem::GetStardate(), Region.GetWeather().State());
}
