#include "HyperPlanetClimate.h"
#include "RegionalWeather.h"
#include "SolarHeating.h"
#include "HyperBiomes.h"
#include "WSClimateTable.h"

#include "TerrainRegion.h"
#include "OrbitalBody.h"
#include "Dom/JsonObject.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

namespace
{
    using FBiome=HyperBiomes::FDefinition;

    struct FClimate
    {
        FPlanetSurvey Survey;
        double EquilibriumK=0.;
        double Response=0.;
        double Temperature = -42.;
        double Humidity = .02;
        HyperBiomes::FPalette Palette;
        TArray<const FBiome*,TInlineAllocator<8>> Profiles;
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
        TMap<FString, FStellarSurvey> Stars;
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
            if (Data->TryGetArrayField(TEXT("stars"), Rows))
            {
                for (const auto& Value : *Rows)
                {
                    const auto& Row=Value->AsObject();
                    FStellarSurvey Survey;
                    FString System, Code;
                    if (!Row || !Row->TryGetStringField(TEXT("system"),System) ||
                        !Row->TryGetStringField(TEXT("designation"),Survey.Designation) ||
                        !Row->TryGetStringField(TEXT("luminosityClass"),Code) ||
                        !Row->TryGetNumberField(TEXT("temperatureK"),Survey.TemperatureK) ||
                        !Row->TryGetNumberField(TEXT("luminositySolar"),Survey.LuminositySolar)) continue;
                    if (Code==TEXT("0") || Code==TEXT("Ia+")) Code=TEXT("Hypergiant");
                    const int64 Id=StaticEnum<ESurveyLuminosity>()->GetValueByNameString(Code);
                    if (Id==INDEX_NONE) continue;
                    Survey.LuminosityClass=static_cast<ESurveyLuminosity>(Id);
                    Stars.Add(System,MoveTemp(Survey));
                }
            }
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
                    FString Code;
                    if (Row->TryGetStringField(TEXT("planetClass"), Code))
                    {
                        const int64 Id=StaticEnum<EPlanetSurveyClass>()->GetValueByNameString(Code);
                        if (Id!=INDEX_NONE) Climate.Survey.Classification=static_cast<EPlanetSurveyClass>(Id);
                    }
                    const TSharedPtr<FJsonObject>* Atmosphere=nullptr;
                    if(Row->TryGetObjectField(TEXT("atmosphere"),Atmosphere) && Atmosphere && Atmosphere->IsValid())
                    {
                        auto& Survey=Climate.Survey;
                        (*Atmosphere)->TryGetBoolField(TEXT("requiresSealedHabitat"),Survey.bRequiresSealedHabitat);
                        FString Type;
                        if((*Atmosphere)->TryGetStringField(TEXT("type"),Type))
                        {
                            const int64 Id=StaticEnum<EAtmosphereType>()->GetValueByNameString(Type);
                            if(Id!=INDEX_NONE) Survey.AtmosphereType=static_cast<EAtmosphereType>(Id);
                        }
                        (*Atmosphere)->TryGetNumberField(TEXT("datumHpa"),Survey.DatumHpa);
                        (*Atmosphere)->TryGetNumberField(TEXT("gravityMps2"),Survey.GravityMps2);
                        (*Atmosphere)->TryGetNumberField(TEXT("radiusMetres"),Survey.RadiusMetres);
                        (*Atmosphere)->TryGetNumberField(TEXT("specificGasConstant"),Survey.SpecificGasConstant);
                        (*Atmosphere)->TryGetNumberField(TEXT("meanSolarHourSeconds"),Survey.SolarHourSeconds);
                    }
                    Climate.Survey.MeanCelsius=Climate.Temperature;
                    Climate.Survey.MeanHumidity=Climate.Humidity;
                    Row->TryGetNumberField(TEXT("relativeFlux"),Climate.Survey.RelativeFlux);
                    Row->TryGetNumberField(TEXT("equilibriumK"),Climate.EquilibriumK);
                    Row->TryGetNumberField(TEXT("thermalResponse"),Climate.Response);
                    Climate.Survey.Response=Climate.Response;
                    Climate.Survey.EquilibriumK=Climate.EquilibriumK;
                    for (const auto& Biome : *Allowed)
                    {
                        const FName Name(*Biome->AsString());
                        if (!Climate.Palette.Add(Name)) UE_LOG(LogTemp,Warning,TEXT("Unknown biome %s on %s/%s"),*Name.ToString(),*System,*Body);
                    }
                    for (const auto& Definition:HyperBiomes::Definitions())
                        if (Climate.Palette.Allows(Definition.Id)) Climate.Profiles.Add(&Definition);
                    if (Climate.Profiles.IsEmpty()) continue;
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

FStellarSurvey UHyperClimateLibrary::GetStellarSurvey(const FString& SystemName)
{
    FString Key=SystemName;
    Key.RemoveFromEnd(TEXT(" System"));
    return GetClimateCatalog().Stars.FindRef(Key);
}

FPlanetSurvey UHyperClimateLibrary::GetPlanetSurvey(const FString& SystemName,const FString& BodyName)
{
    const FClimate* Climate=GetClimateCatalog().Bodies.Find(ClimateKey(SystemName,BodyName));
    return Climate ? Climate->Survey : FPlanetSurvey{};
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
    if (!Profile || Profile->Palette.bGasGiant) return {};
    static TMap<FString,TWeakPtr<const FWSClimateTable,ESPMode::ThreadSafe>> Tables;
    if (auto Existing = Tables.FindRef(Key).Pin()) return Existing;
    auto Table = MakeShared<FWSClimateTable,ESPMode::ThreadSafe>();
    auto& Rules=Table->Rules;
    Rules.Seed=FCrc::StrCrc32(*Key);
    const auto& Palette=Profile->Palette;
    using EFamily=HyperBiomes::EFamily;
    Rules.bForest=Palette.Has(EFamily::Forest);
    Rules.bMeadow=Palette.Allows(EFamily::Grassland);
    Rules.bMarsh=Palette.Allows(EFamily::Wetland);
    Rules.bUpland=Palette.Has(EFamily::Tundra);
    Rules.bDry=Palette.Has(EFamily::Desert) || Palette.Allows(EFamily::Barren);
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
        for (const auto* Definition:Profile->Profiles)
        {
            const auto& Biome=*Definition;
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

HyperPlanetClimate::FSolarYear HyperPlanetClimate::SolarYear(const OrbitalBody* Body, double Stardate)
{
    if (!Body || !FMath::IsFinite(Stardate) || !FMath::IsFinite(Body->Tilt())) return {};
    const Orbital* Planet = Body->GetType()==Orbital::MOON ? Body->Primary() : Body;
    if (!Planet || Planet->GetType()!=Orbital::PLANET || !Planet->Primary() ||
        Planet->Primary()->GetType()!=Orbital::STAR) return {};
    const double Year = Planet->Period();
    if (!FMath::IsFinite(Year) || Year<=0.) return {};

    // Follow the simulation's two-body period and bounded eccentricity. Measure
    // longitude along the direction of travel, independent of orbital plane.
    const double Mean = UE_TWO_PI * (FMath::Fmod(Stardate,Year) / Year);
    const FVector Position = Planet->SampleOrbit(Mean);
    if (Position.ContainsNaN() || Position.IsNearlyZero()) return {};
    const double Inclination = Planet->InclinationRadians();
    const double Along = Position.Y*FMath::Cos(Inclination) + Position.Z*FMath::Sin(Inclination);
    // No equinox epoch is authored. Use periapsis as the reference crossing.
    const double TiltSin = FMath::Sin(Body->Tilt());
    const double Longitude = FMath::Atan2(Along,Position.X) + (TiltSin<0. ? UE_PI : 0.);
    const double Declination = FMath::Asin(FMath::Clamp(FMath::Abs(TiltSin)*FMath::Sin(Longitude),-1.,1.));
    // Instantaneous flux divided by orbit-mean flux. Reuse the Kepler solution.
    const double E=Planet->Eccentricity();
    const double Ratio=FMath::Square(Planet->Orbit())*FMath::Sqrt(1.-E*E)/Position.SizeSquared();
    return {Longitude,Declination,Year,Ratio};
}

FPlanetClimateSample HyperPlanetClimate::Sample(FStringView System, FStringView Body, FStringView Site,
    const FVector2D& SurfaceMetres, double ElevationMetres, double Slope,
    double LocalHour, double Stardate, Weather::STATE WeatherState, const OrbitalBody* SurfaceBody, const FAirfieldBake::FCell* Bake)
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
    const FSolarYear Year = SolarYear(SurfaceBody,Stardate);
    if (Year.Seconds>0.)
        Result.Season = UHyperClimateLibrary::SeasonAt(Year.Longitude,Latitude);
    Result.SolarDeclination = Year.Declination;
    const double LatitudeRadians = FMath::DegreesToRadians(Latitude);
    Result.SiteLatitudeRadians = LatitudeRadians;
    const double HourAngle = (Result.LocalHour - 12.) * UE_TWO_PI / 24.;
    const double Meridian = FMath::Cos(HourAngle);
    // Match the surface presentation axes: east, north, up.
    const double CosDec = FMath::Cos(Year.Declination);
    const double SinDec = FMath::Sin(Year.Declination);
    const double CosLat = FMath::Cos(LatitudeRadians);
    const double SinLat = FMath::Sin(LatitudeRadians);
    Result.DirectionToSun = FVector(-CosDec * FMath::Sin(HourAngle),
        CosLat * SinDec - SinLat * CosDec * Meridian,
        SinLat * SinDec + CosLat * CosDec * Meridian);
    const double Daylight = FMath::Clamp((Result.DirectionToSun.Z + .04) / .24, 0., 1.);
    Result.Sunlight = Daylight * Daylight * (3. - 2. * Daylight);
    if (Bake)
    {
        const auto& A=HyperBiomes::Definitions()[Bake->Primary];
        const auto& B=HyperBiomes::Definitions()[Bake->Secondary];
        Result.Biome=A.Name;
        Result.NeighborBiome=B.Name;
        Result.NeighborWeight=Bake->Blend/255.;
        Result.GroundTint=FMath::Lerp(A.Tint,B.Tint,Result.NeighborWeight);
    }
    else
    {
        double Best = -1.;
        double Second = -1.;
        const FBiome* FirstBiome = &HyperBiomes::Definitions()[0];
        const FBiome* SecondBiome = FirstBiome;
        for (const FBiome* Definition:Profile->Profiles)
        {
            const auto& Biome=*Definition;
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
    }

    // Hyper's biome controllers keep climate, seasons, and active weather
    // distinct. The simulation weather remains authoritative for visibility.
    const double Season = SolarHeating::Seasonal(LatitudeRadians,Year.Declination,Profile->Response,Profile->EquilibriumK);
    const double Day = FMath::Cos((Result.LocalHour - 14.) / 24. * UE_TWO_PI);
    // Damped radiative response affects local weather, never static biome placement.
    const double OrbitalDelta=Profile->Response * Profile->EquilibriumK *
        (FMath::Sqrt(FMath::Sqrt(Year.FluxRatio))-1.);
    Result.TemperatureCelsius = LongTermTemp + Day * 4.*CosLat*CosDec + Season + OrbitalDelta;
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
    double ElevationMetres, double Slope, const FAirfieldBake::FCell* Bake)
{
    const Orbital* Parent = Region.Primary();
    const StarSystem* System = Region.System();
    // HydratePlanet and HydrateMoon create OrbitalBody instances for terrain.
    const auto* Body = Parent && (Parent->GetType()==Orbital::PLANET || Parent->GetType()==Orbital::MOON)
        ? static_cast<const OrbitalBody*>(Parent) : nullptr;
    const auto* Shared=FRegionalWeather::ForSite(Region);
    return Sample(System ? UTF8_TO_TCHAR(System->GetName()) : TEXT(""),
        Parent ? UTF8_TO_TCHAR(Parent->GetName()) : TEXT(""), UTF8_TO_TCHAR(Region.GetName()),
        SurfaceMetres, ElevationMetres, Slope,
        Shared && Shared->Hour>=0. ? Shared->Hour : Region.DayPhase(),
        Shared ? Shared->Seconds : StarSystem::GetStardate(), Region.GetWeather().State(),Body,Bake);
}
