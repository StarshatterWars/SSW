#include "NativeTerrainActor.h"
#include "SharedSceneBudget.h"
#include "GraphicsProfiles.h"
#include "WeatherController.h"
#include "HyperCloudController.h"
#include "AltitudeWeather.h"
#include "Engine/Texture2D.h"
#include "../StarshatterWarsCharacter.h"
#include "StarshatterAudioSubsystem.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Components/AudioComponent.h"
#include "Components/PostProcessComponent.h"
#include "Sound/SoundBase.h"
#include "StarSystem.h"
#include "ProceduralMeshComponent.h"
#include "Terrain.h"
#include "WorldScapeRoot.h"
#include "HyperSurfaceWeather.h"
#include "TerrainRegion.h"
#include "Materials/MaterialInterface.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Materials/Material.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
ANativeTerrainActor::ANativeTerrainActor()
{
    Mesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("TerrainSurface"));SetRootComponent(Mesh);
    Mesh->bUseAsyncCooking=true;Mesh->bUseComplexAsSimpleCollision=true;
    Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);Mesh->SetCollisionResponseToAllChannels(ECR_Block);
    Mesh->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")));
}
void ANativeTerrainActor::SetSurfaceSky(bool bEnabled, bool bOwnAtmosphere, float SunIntensity)
{
    if (bEnabled && bOwnAtmosphere && !SurfaceAtmosphere)
    {
        // Mission geometry uses one Unreal unit per metre. The renderer
        // interprets 100,000 Unreal units as one kilometre.
        constexpr float JanekRenderRadiusKm = 54.0f;
        SurfaceAtmosphere = NewObject<USkyAtmosphereComponent>(this);
        SurfaceAtmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
        SurfaceAtmosphere->SetBottomRadius(JanekRenderRadiusKm);
        SurfaceAtmosphere->SetAtmosphereHeight(0.8f);
        SurfaceAtmosphere->RegisterComponent();

        constexpr TCHAR CloudPath[] = TEXT("/WorldScape/Ressources/Materials/WorldScapeMaterials/Cloud/MI_Cloud_WorldScape.MI_Cloud_WorldScape");
        auto* Material = LoadObject<UMaterialInterface>(nullptr, CloudPath);
        if (Material && Material->GetMaterial() && Material->GetMaterial()->MaterialDomain == MD_Volume)
        {
            SurfaceClouds = NewObject<UVolumetricCloudComponent>(this);
            SurfaceClouds->SetMaterial(Material);
            SurfaceClouds->SetPlanetRadius(JanekRenderRadiusKm);
            SurfaceClouds->SetLayerBottomAltitude(0.04f);
            SurfaceClouds->SetLayerHeight(0.10f);
            SurfaceClouds->RegisterComponent();
        }
        else
        {
            UE_LOG(LogTemp, Error, TEXT("Janek surface WorldScape volumetric cloud material could not be loaded."));
        }

    }
    if (bEnabled && !SurfaceSun)
    {
        SurfaceSun = NewObject<UDirectionalLightComponent>(this);
        SurfaceSun->SetAtmosphereSunLight(true);
        SurfaceSun->SetIntensity(4.0f);
        SurfaceSun->SetForwardShadingPriority(1);
        SurfaceSun->RegisterComponent();
    }
    if (SurfaceAtmosphere)
        SurfaceAtmosphere->SetVisibility(bEnabled && bOwnAtmosphere);
    if (SurfaceClouds)
    {
        SurfaceClouds->SetVisibility(bEnabled && bOwnAtmosphere && (!ClimateRegion ||
            HyperBiomes::Match(Climate.Biome).HasSurfaceWeather()) && (!ClimateRegion || Climate.WeatherState != Weather::CLEAR));
    }
    if (SurfaceSun)
    {
        // Compare to the last applied direction, so small orbital changes accumulate.
        // A 0.01 degree step moves a near-vertical 10 m shadow by about 2 mm.
        if (bEnabled && (!SurfaceSun->IsVisible() ||
            FVector::DotProduct(SurfaceSun->GetForwardVector(),-SurfaceSunDirection) <
                FMath::Cos(FMath::DegreesToRadians(0.01))))
            SurfaceSun->SetWorldRotation((-SurfaceSunDirection).Rotation());
        SurfaceSun->SetIntensity(FMath::Clamp(SunIntensity * SunlightMultiplier, 0.0f, 150000.0f));
        SurfaceSun->SetVisibility(bEnabled);
    }
}

void ANativeTerrainActor::FSkyProfile::Apply(USkyAtmosphereComponent& Sky) const
{
    Sky.SetRayleighScatteringScale(Rayleigh);
    Sky.SetRayleighExponentialDistribution(AirDepth);
    Sky.SetMieScatteringScale(Mie);
    Sky.SetMieAbsorptionScale(Absorption);
    Sky.SetMieExponentialDistribution(AerosolDepth);
}

void ANativeTerrainActor::BindGroundSky(USkyAtmosphereComponent* Sky)
{
    if (GroundSky.Get()==Sky) return;
    if (auto* Previous=GroundSky.Get()) OriginalSky.Apply(*Previous);
    GroundSky=Sky;
    if (!Sky) return;
    OriginalSky={Sky->RayleighScatteringScale,Sky->RayleighExponentialDistribution,
        Sky->MieScatteringScale,Sky->MieAbsorptionScale,Sky->MieExponentialDistribution};
    // Surface missions render one metre as one UE unit. Preserve optical
    // thickness by scaling extinction inversely to the density scale heights.
    const auto* Defaults=GetDefault<USkyAtmosphereComponent>();
    constexpr float Compression=100.f;
    const FSkyProfile Ground{Defaults->RayleighScatteringScale*Compression,
        Defaults->RayleighExponentialDistribution/Compression,Defaults->MieScatteringScale*Compression,
        Defaults->MieAbsorptionScale*Compression,Defaults->MieExponentialDistribution/Compression};
    Ground.Apply(*Sky);
    UE_LOG(LogTemp,Display,TEXT("[HyperSurface] sky=%s radius=%.3f km sunZ=%.3f sunlight=%.3f weather=%d fog=%.3f"),
        *GetNameSafe(Sky->GetOwner()),Sky->BottomRadius,Climate.DirectionToSun.Z,Climate.Sunlight,
        int32(Climate.WeatherState),Climate.Fog);
}

namespace
{
    // Scale the ray integration distance along with the cloud shell. Leaving
    // the engine default at 15 render km gives thin ground layers one sample.
    void SetGroundCloudSampling(const UObject* Owner,bool Active)
    {
        static auto* Distance=IConsoleManager::Get().FindConsoleVariable(
            TEXT("r.VolumetricCloud.DistanceToSampleMaxCount"));
        if (!Distance || IsRunningDedicatedServer()) return;
        const FName Tag(*FString::Printf(TEXT("SSWGroundCloud_%u"),Owner->GetUniqueID()));
        if (!Active) Distance->Unset(ECVF_SetByGameOverride,Tag);
        else if ((Distance->GetFlags() & ECVF_SetByMask)<ECVF_SetByGameOverride)
            Distance->Set(.15f,ECVF_SetByGameOverride,Tag);
    }
}

void ANativeTerrainActor::ReleaseMissionCloud()
{
    if (CloudDriver) CloudDriver->ResetStorm();
    if (WeatherClouds) SetGroundCloudSampling(this,false);
    if (auto* Layer=MissionCloud.Get())
    {
        if (WeatherClouds && Layer->GetMaterial()==WeatherClouds)
            Layer->SetMaterial(PreviousCloudMaterial);
        Layer->SetLayerBottomAltitude(OriginalBase);
        Layer->SetLayerHeight(OriginalDepth);
        Layer->SetViewSampleCountScale(OriginalSamples);
        Layer->SetVisibility(bOriginalVisible);
    }
    MissionCloud.Reset();
    PreviousCloudMaterial=nullptr;
    WeatherClouds=nullptr;
}

void ANativeTerrainActor::EndPlay(const EEndPlayReason::Type Reason)
{
    if (ClimateRegion && GetNetMode()!=NM_DedicatedServer)
    {
        SSWRendering::SetSharedSceneBudget(false);
        SSWGraphicsProfiles::SetSurfaceActive(false);
    }
    ClimateRegion = nullptr;
    StopLocalEffects();
    BindGroundSky(nullptr);
    ReleaseMissionCloud();
    Super::EndPlay(Reason);
}

// A moving observer can repeatedly cross the 50/50 line. Keep the current
// effect family in the narrow overlap. Leave the physical climate unchanged.
static FName StableWeatherBiome(const FPlanetClimateSample& Next, FName Previous, FName Override)
{
    if (!Override.IsNone()) return Override;
    if (!Previous.IsNone() && Previous==Next.NeighborBiome && Next.NeighborWeight>=.45)
        return Previous;
    return Next.Biome;
}

static void ApplyWeatherBiome(FPlanetClimateSample& Sample, FName Previous, FName Override)
{
    const FName Selected=StableWeatherBiome(Sample,Previous,Override);
    if (Selected==Sample.Biome) return;
    Sample.Biome=Selected;
    // Reclassify scripted storms too, even without a live front or PCG sample.
    if (Sample.WeatherState==Weather::STORM)
    {
        const auto Family=HyperBiomes::Match(Selected);
        Sample.Precipitation=!Family.HasSurfaceWeather() ? ESurfacePrecipitation::None :
            Family.Has(HyperBiomes::EFamily::Desert) ? ESurfacePrecipitation::Sand :
            Sample.TemperatureCelsius<=1. ? ESurfacePrecipitation::Snow : ESurfacePrecipitation::HeavyRain;
    }
}

#include "NativeSurfaceIce.inl"

void ANativeTerrainActor::UpdateSurfaceClimate(Terrain* Model, const FVector& Observer,
    const FVector& RegionOrigin, double Seconds, AWorldScapeRoot* Live)
{
    const TerrainRegion* Region = Model ? Model->GetRegion() : nullptr;
    // Both WorldScape and heightfield airfields own a surface climate.
    // Only cross the budget boundary on entry to or exit from surface mode.
    if ((Region != nullptr) != (ClimateRegion != nullptr) && GetNetMode()!=NM_DedicatedServer)
    {
        SSWRendering::SetSharedSceneBudget(Region != nullptr);
        SSWGraphicsProfiles::SetSurfaceActive(Region != nullptr);
    }
    if (!Region)
    {
        ReleaseMissionCloud();
        BindGroundSky(nullptr);
        StopLocalEffects();
        if (IceBand>=0) ClearIce();
        ClimateRegion = nullptr;
        ClimateRefresh = 0.;
        Climate = FPlanetClimateSample();
        SurfaceSunDirection = Climate.DirectionToSun;
        SurfaceElevationMetres = 0.;
        SunlightMultiplier = 1.f;
        FogDensity = 0.f;
        if (WeatherFog)
            WeatherFog->SetVisibility(false);
        PlayerClimate=Climate;
        return;
    }

    auto* Controller=GetWorld()->GetSubsystem<UWeatherController>();
    FVector Player=RegionOrigin+FVector(Observer.Z,Observer.X,Observer.Y);
    FVector Eye=Player;
    bool OnFoot=false;
    if (auto* PC=GetWorld()->GetFirstPlayerController())
    {
        FRotator Rotation;
        PC->GetPlayerViewPoint(Eye,Rotation);
        if (auto* Walker=Cast<AStarshatterWarsCharacter>(PC->GetPawn()))
        {
            OnFoot=true;
            Player=Walker->GetActorLocation();
        }
    }
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
    if (Controller && Controller->ProbeEye.IsSet()) Eye=Controller->ProbeEye.GetValue();
#endif
    const auto PilotArea=Controller ? Controller->At(Player) : FWeatherExposure{};
    const auto ViewArea=Controller ? Controller->At(Eye) : FWeatherExposure{};
    const bool bNewRegion = ClimateRegion != Region;
    ClimateRefresh -= Seconds;
    if (bNewRegion || ClimateRefresh <= 0.0 || Region->GetWeather().State()!=LastForecast || LastSection!=PilotArea.Biome)
    {
        ClimateRefresh = .5;
        ClimateRegion = Region;
        SurfaceElevationMetres = Model->Height(Observer.X, Observer.Z);
        constexpr double GradientStep = 32.;
        const FVector2D Gradient(
            Model->Height(Observer.X + GradientStep, Observer.Z) - SurfaceElevationMetres,
            Model->Height(Observer.X, Observer.Z + GradientStep) - SurfaceElevationMetres);
        const FName Previous=bNewRegion || !LastSection.IsNone() ? NAME_None : Climate.Biome;
        Climate = HyperPlanetClimate::Sample(*Region, FVector2D(Observer.X, Observer.Z),
            SurfaceElevationMetres, Gradient.Size() / GradientStep, Model->BakedCell(Observer.X,Observer.Z));
        LastSection=PilotArea.Biome;
        ApplyWeatherBiome(Climate,Previous,LastSection);
        if (Live && Live->SurfaceClimateTable &&
            Live->PlayerWorldPos.ToFVector().Equals(Live->OverridedPlayerPosition,2000.))
            HyperSurfaceWeather::ApplyLocalClimate(Climate, Live->TemperatureAtPlayerPosition, Live->HumidityAtPlayerPosition);

        LastForecast=Region->GetWeather().State();
        HyperSurfaceWeather::ApplyForecast(Climate, Region->GetWeather());
        const auto Local=UWeatherController::LocalState(Climate,Region->GetWeather(),
            StarSystem::GetStardate(),FCrc::StrCrc32(UTF8_TO_TCHAR(Region->GetName())));
        UWeatherController::ApplyState(Local,Climate);
#if WITH_DEV_AUTOMATION_TESTS && (WITH_EDITOR || UE_BUILD_DEVELOPMENT)
        static const bool RainWalk=FParse::Param(FCommandLine::Get(),TEXT("JanekApronProbe")) &&
            FPlatformMisc::GetEnvironmentVariable(TEXT("SSW_JANEK_RAIN_WALK"))==TEXT("1");
        if (RainWalk && Controller && Controller->ProbeEye.IsSet() && GetNetMode()==NM_Standalone)
        {
            Climate.TemperatureCelsius=17.;
            Climate.Humidity=.95;
            UWeatherController::ApplyState(EHyperWeatherState::ThunderstormHeavyRain,Climate);
        }
#endif
        BindGroundSky(Live ? Live->FindComponentByClass<USkyAtmosphereComponent>() : SurfaceAtmosphere.Get());

        auto* Layer=Live ? Live->FindComponentByClass<UVolumetricCloudComponent>() : SurfaceClouds.Get();
        if (Layer!=MissionCloud.Get())
        {
            ReleaseMissionCloud();
            if (Layer)
            {
                MissionCloud=Layer;
                PreviousCloudMaterial=Layer->GetMaterial();
                auto* Cloud=LoadObject<UMaterialInterface>(nullptr,
                    TEXT("/Game/Hyper/DayNightCycle/SimpleClouds/MI_SimpleVolumetricClouds.MI_SimpleVolumetricClouds"));
                if (Cloud && Cloud->GetMaterial() && Cloud->GetMaterial()->MaterialDomain==MD_Volume)
                {
                    WeatherClouds=UMaterialInstanceDynamic::Create(Cloud,this);
                    Layer->SetMaterial(WeatherClouds);
                    SetGroundCloudSampling(this,true);
                }
                UE_LOG(LogTemp,Display,TEXT("[HyperWeather] cloud=%s"),*GetNameSafe(Layer->GetMaterial()));
                OriginalBase=Layer->LayerBottomAltitude;
                OriginalDepth=Layer->LayerHeight;
                OriginalSamples=Layer->ViewSampleCountScale;
                bOriginalVisible=Layer==SurfaceClouds.Get() || Layer->IsVisible();
            }
        }
        if (Layer)
        {
            auto Sky=HyperSurfaceWeather::SurfaceLayer(Climate,Region->GetWeather(),SurfaceElevationMetres);
            const auto Column=ForecastClouds::ForSite(Climate,Region->GetWeather());
            if (Sky.bVisible && WeatherClouds && Column.Count)
            {
                if (!CloudDriver) CloudDriver=NewObject<UHyperCloudController>(this);
                CloudDriver->Configure(WeatherClouds,Region->GetWeather(),Column);
                Sky.BaseMetres=FMath::Max(1.f,float(SurfaceElevationMetres)+Column.Base);
                Sky.DepthMetres=Column.Top-Column.Base;
            }
            Layer->SetVisibility(bOriginalVisible && Sky.bVisible);
            if (Sky.bVisible)
            {
                if (WeatherClouds)
                {
                    const bool Storm=Climate.WeatherState==Weather::STORM;
                    const float Cover=Storm ? .98f : FMath::Clamp(float(Region->GetWeather().CloudCover()),.25f,.95f);
                    WeatherClouds->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"),Cover);
                    WeatherClouds->SetScalarParameterValue(TEXT("Cloud_GlobalDensity"),Storm ? 1.f : .5f);
                }
                const float KmPerMetre=Layer->PlanetRadius / 5400000.f;
                Layer->SetLayerBottomAltitude(Sky.BaseMetres*KmPerMetre);
                Layer->SetLayerHeight(Sky.DepthMetres*KmPerMetre);
                Layer->SetViewSampleCountScale(OriginalSamples*Sky.SampleScale);
            }
        }
        // Estimate retained moisture on arrival. Evolve in simulation time while resident.
        const double Now=StarSystem::GetStardate();
        if (bNewRegion || Now<SnowTime)
            SnowPack=FMath::SmoothStep(.08,.55,Climate.Humidity)*(Region->GetWeather().IsDust() ? .32 : .96);
        else
            SnowPack=AltitudeWeather::Accumulate(SnowPack,Climate.Humidity,Climate.TemperatureCelsius,
                Climate.Precipitation==ESurfacePrecipitation::Snow,Now-SnowTime);
        SnowTime=Now;
        if (bNewRegion && IceBand>=0) ClearIce();
        UpdateIce(*Model,Live,Player,RegionOrigin,Now);
        if (GroundMaterial)
        {
            GroundMaterial->SetVectorParameterValue(TEXT("BiomeTint"), Climate.GroundTint);
            GroundMaterial->SetScalarParameterValue(TEXT("SnowLine"),AltitudeWeather::SnowLine(Climate.TemperatureCelsius,SurfaceElevationMetres));
            GroundMaterial->SetScalarParameterValue(TEXT("SnowPack"),SnowPack);
        }
    }

    const double Alpha = bNewRegion ? 1.0 : 1.0 - FMath::Exp(-FMath::Clamp(Seconds, 0.0, .5) / 2.0);
    PlayerClimate=Climate;
    const double PilotAGL=FMath::Max(0.,Player.Z-RegionOrigin.Z-SurfaceElevationMetres);
    PlayerClimate.TemperatureCelsius=AltitudeWeather::OutsideAir(Climate.TemperatureCelsius,PilotAGL);
    PilotArea.Apply(PlayerClimate);
    const bool Sheltered=ViewArea.bSheltered || (OnFoot && PilotArea.bSheltered);
    const bool Changed=bInside!=Sheltered || bNewRegion;
    bInside=Sheltered;
    Exposure=bInside ? 0.f : (bNewRegion ? 1.f : FMath::FInterpConstantTo(Exposure,1.f,float(Seconds),1.f));
    SurfaceSunDirection = FMath::Lerp(SurfaceSunDirection, Climate.DirectionToSun, Alpha).GetSafeNormal();
    SunlightMultiplier = FMath::Lerp(SunlightMultiplier, static_cast<float>(Climate.Sunlight), static_cast<float>(Alpha));
    FogDensity = FMath::Lerp(FogDensity, static_cast<float>(Climate.Fog * .032), static_cast<float>(Alpha));
    if (FogDensity > .0001f && !WeatherFog)
    {
        WeatherFog = NewObject<UExponentialHeightFogComponent>(this);
        WeatherFog->SetFogHeightFalloff(.27f);
        WeatherFog->SetFogInscatteringColor(FLinearColor(.37f, .44f, .49f));
        WeatherFog->SetStartDistance(120.f);
        WeatherFog->SetWorldLocation(RegionOrigin);
        WeatherFog->SetFogDensity(FogDensity);
        WeatherFog->RegisterComponent();
    }
    if (WeatherFog)
    {
        // Fog height is a site datum. Moving it with the sampled terrain under
        // the aircraft re-registers the fog and shifts the whole horizon.
        if (!WeatherFog->GetComponentLocation().Equals(RegionOrigin, .1))
            WeatherFog->SetWorldLocation(RegionOrigin);
        WeatherFog->SetVisibility(!bInside && FogDensity > .0001f);
        WeatherFog->SetFogDensity(FogDensity*Exposure);
    }

    // The donor emitters are authored in centimetres. Ground simulation
    // and its weather volume use one Unreal unit per metre.
    const double AboveGround=Eye.Z-RegionOrigin.Z-SurfaceElevationMetres;
    const auto SkyColumn=ForecastClouds::ForSite(Climate,Region->GetWeather());
    const auto Desired=bInside ? ESurfacePrecipitation::None : ForecastClouds::AtAltitude(Climate,SkyColumn,AboveGround);
    PlayerClimate.Precipitation=PilotArea.bSheltered ? ESurfacePrecipitation::None :
        ForecastClouds::AtAltitude(Climate,SkyColumn,PilotAGL);
    if (GetNetMode()!=NM_DedicatedServer)
    {
        if (CloudDriver) CloudDriver->UpdateStorm(Seconds,AboveGround,!bInside && WeatherClouds && Climate.WeatherState==Weather::STORM &&
            !Region->GetWeather().IsDust() && Climate.Precipitation!=ESurfacePrecipitation::Sand &&
            AboveGround<SkyColumn.Top+1500.);
        const FVector Wind=ForecastClouds::WindUE(Region->GetWeather(),AboveGround);
        UpdateLocalEffects(Eye,Wind,Desired);
        const bool Wet=Desired==ESurfacePrecipitation::Rain || Desired==ESurfacePrecipitation::HeavyRain;
        const double FrozenFraction=AltitudeWeather::SnowFraction(AltitudeWeather::OutsideAir(Climate.TemperatureCelsius,AboveGround));
        const bool Mixed=Desired==ESurfacePrecipitation::Snow && FrozenFraction<1. && Climate.Precipitation!=ESurfacePrecipitation::Snow;
        if (Wet || Mixed)
            UpdateRain(Eye,Wind,Seconds,1.-FrozenFraction);
        else if (RainMesh && RainMesh->IsVisible()) RainMesh->SetVisibility(false);
    }
    if (Changed)
        UE_LOG(LogTemp,Display,TEXT("[HyperWeather] shelter=%d fog=%d particles=%d lens=%d audio=%d eye=%s"),
            bInside,WeatherFog && WeatherFog->IsVisible(),
            (RainMesh && RainMesh->IsVisible()) || (Precipitation && Precipitation->IsActive()),
            WeatherLens && WeatherLens->bEnabled,RainSound && RainSound->IsPlaying(),*Eye.ToString());
}

// World-anchored rain in metres. Wrap the field around the eye without
// moving individual drops with the camera. Keep one section and one draw.
void ANativeTerrainActor::UpdateRain(const FVector& Eye,const FVector& Wind,double Seconds,double Liquid)
{
    constexpr int32 Count=640;
    constexpr double Span=18.;
    if (!RainMesh)
    {
        auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Hyper/ResourcePack/Environments/Weather/Materials/M_SSW_SurfaceRain.M_SSW_SurfaceRain"));
        if (!Material) return;
        RainMesh=NewObject<UProceduralMeshComponent>(this);
        RainMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        RainMesh->SetGenerateOverlapEvents(false);
        RainMesh->SetCanEverAffectNavigation(false);
        RainMesh->SetCastShadow(false);
        RainMesh->SetMaterial(0,Material);
        RainMesh->RegisterComponent();
        FRandomStream Stream(31017);
        DropSeeds.Reserve(Count);
        for (int32 I=0; I<Count; ++I)
            DropSeeds.Add(FVector(Stream.FRand(),Stream.FRand(),Stream.FRand())*Span);
        RainVertices.Reserve(Count*4);
        RainColors.Reserve(Count*4);
    }
    RainMesh->SetWorldLocation(Eye);
    const FVector Velocity=Wind.GetClampedToMaxSize(6.) + FVector(0.,0.,-8.);
    RainTravel+=Velocity*Seconds;
    const bool Heavy=ActivePrecipitation==ESurfacePrecipitation::HeavyRain;
    const FVector Tail=Velocity.GetSafeNormal()*(Heavy ? .105 : .072);
    // Retain exactly the same seeded drops across weather transitions.
    const int32 Stride=Heavy ? 1 : 3;
    const int32 Drops=(Count+Stride-1)/Stride;
    const bool Rebuild=RainVertices.Num()!=Drops*4 || !RainMesh->GetNumSections();
    RainVertices.SetNumUninitialized(Drops*4,EAllowShrinking::No);
    RainColors.SetNumUninitialized(Drops*4,EAllowShrinking::No);
    for (int32 I=0; I<Drops; ++I)
    {
        FVector P=DropSeeds[I*Stride]+RainTravel-Eye;
        for (int32 Axis=0; Axis<3; ++Axis)
            P[Axis]-=Span*FMath::FloorToDouble(P[Axis]/Span+.5);
        const double D=P.Size();
        const double Fade=FMath::SmoothStep(1.5,3.,D)*(1.-FMath::SmoothStep(7.,9.,D));
        const FVector Side=FVector::CrossProduct(P,Tail).GetSafeNormal()*(.0012*D);
        const int32 N=4*I;
        RainVertices[N]=P-Side;
        RainVertices[N+1]=P+Side;
        RainVertices[N+2]=P+Tail+Side*.25;
        RainVertices[N+3]=P+Tail-Side*.25;
        const uint8 Opacity=uint8(Fade*Exposure*Liquid*(Heavy ? 83. : 59.));
        RainColors[N]=RainColors[N+1]=FColor(139,162,180,Opacity);
        RainColors[N+2]=RainColors[N+3]=FColor(139,162,180,0);
    }
    if (Rebuild)
    {
        TArray<int32> Indices;
        Indices.Reserve(Drops*6);
        for (int32 N=0; N<Drops*4; N+=4)
            Indices.Append({N,N+1,N+2,N,N+2,N+3});
        RainMesh->CreateMeshSection(0,RainVertices,Indices,{},{},RainColors,{},false);
    }
    else
        RainMesh->UpdateMeshSection(0,RainVertices,{},{},RainColors,{});
    RainMesh->SetVisibility(true);
}

void ANativeTerrainActor::StopLocalEffects()
{
    if (Precipitation && Precipitation->IsActive()) Precipitation->DeactivateImmediate();
    if (RainSound) RainSound->Stop();
    if (WeatherLens) WeatherLens->bEnabled=false;
    if (RainMesh) RainMesh->SetVisibility(false);
    ActivePrecipitation=ESurfacePrecipitation::None;
    bInside=false;
    Exposure=1.f;
}

void ANativeTerrainActor::UpdateLocalEffects(const FVector& Eye,const FVector& Wind,ESurfacePrecipitation Desired)
{
    if (Desired != ActivePrecipitation)
    {
        if (Precipitation && Precipitation->IsActive())
            Precipitation->DeactivateImmediate();
        if (RainSound) RainSound->Stop();
        if (WeatherLens) WeatherLens->bEnabled=false;
        if (RainMesh) RainMesh->SetVisibility(false);
        ActivePrecipitation = Desired;
        const bool Rain=Desired==ESurfacePrecipitation::Rain || Desired==ESurfacePrecipitation::HeavyRain;
        if (Rain)
        {
            if (!RainSound)
            {
                RainSound=NewObject<UAudioComponent>(this);
                RainSound->bAutoActivate=false;
                RainSound->bAllowSpatialization=false;
                RainSound->RegisterComponent();
            }
            auto* Sound=LoadObject<USoundBase>(nullptr,Desired==ESurfacePrecipitation::Rain ?
                TEXT("/Game/Hyper/ResourcePack/Sounds/Weather/Light_Rain.Light_Rain") :
                TEXT("/Game/Hyper/ResourcePack/Sounds/Weather/Heavy_Rain.Heavy_Rain"));
            if (Sound)
            {
                RainSound->SetSound(Sound);
                if (auto* Audio=UStarshatterAudioSubsystem::Get(RainSound))
                    Audio->RouteAudioComponent(RainSound,EStarshatterAudioChannel::Effects);
                RainSound->FadeIn(.65f,.28f);
            }
        }
        if (Rain || Desired==ESurfacePrecipitation::Snow)
        {
            auto* Lens=LoadObject<UMaterialInterface>(nullptr,Rain ?
                TEXT("/Game/Hyper/ResourcePack/Environments/Weather/Materials/MI_RainDrop.MI_RainDrop") :
                TEXT("/Game/Hyper/ResourcePack/Environments/Weather/Materials/MI_FreezeScreen.MI_FreezeScreen"));
            if (Lens && Lens->GetMaterial() && Lens->GetMaterial()->MaterialDomain==MD_PostProcess)
            {
                if (!WeatherLens)
                {
                    WeatherLens=NewObject<UPostProcessComponent>(this);
                    WeatherLens->bUnbound=true;
                    WeatherLens->RegisterComponent();
                }
                WeatherLens->Settings.WeightedBlendables.Array.Reset();
                WeatherLens->Settings.AddBlendable(Lens,1.f);
                WeatherLens->bEnabled=true;
            }
        }
        if (Desired==ESurfacePrecipitation::Snow || Desired==ESurfacePrecipitation::Sand)
        {
            const TCHAR* Name = Desired==ESurfacePrecipitation::Snow ? TEXT("NS_SnowImproved") : TEXT("NS_Sandstorm");
            const FString Path = FString::Printf(TEXT("/Game/Hyper/ResourcePack/Effects/Weather/System/%s.%s"), Name, Name);
            if (auto* System = LoadObject<UNiagaraSystem>(nullptr, *Path))
            {
                if (!Precipitation)
                {
                    Precipitation = NewObject<UNiagaraComponent>(this);
                    Precipitation->SetAutoActivate(false);
                    Precipitation->SetWorldScale3D(FVector(.01));
                    Precipitation->RegisterComponent();
                }
                Precipitation->SetAsset(System);
                Precipitation->SetWorldLocation(Eye);
                Precipitation->Activate(true);
            }
        }
    }
    if (WeatherLens) WeatherLens->BlendWeight=.18f*Exposure;
    if (Precipitation && Precipitation->IsActive())
    {
        // Terrain axes are north/up/east. Place the emitter slightly upwind.
        Precipitation->SetWorldLocationAndRotation(Eye - .35*Wind.GetClampedToMaxSize(12.),Wind.Rotation());
    }
}

#include "NativeGroundCover.inl"

void ANativeTerrainActor::UpdateTerrain(Terrain* Model,const FVector& Observer,const FVector& RegionOrigin)
{
    // WorldScape supplies its own mesh and atmosphere, but still needs surface sunlight.
    const bool bSurfaceLit = SurfaceSun && SurfaceSun->IsVisible();
    if(!Model || !Model->HasHeightfield())
    {
        Mesh->SetVisibility(false);
        SetActorHiddenInGame(!bSurfaceLit);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        StreamGroundCover(nullptr,Observer,FVector::ZeroVector);
        LastModel=nullptr;
        return;
    }
    Mesh->SetVisibility(true);
    SetActorHiddenInGame(false);Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    const double Step=FMath::Max(1.,Model->NativeSampleSpacing());
    const FIntPoint Cell(FMath::FloorToInt(Observer.X/(Step*32)),FMath::FloorToInt(Observer.Z/(Step*32)));
    const FVector Center(Cell.X*Step*32,0,Cell.Y*Step*32);
    SetActorLocation(RegionOrigin+FVector(Center.Z,Center.X,0));
    if (SurfaceAtmosphere && SurfaceAtmosphere->IsVisible())
    {
        // Anchor the atmosphere at the graded Janek Station site. Terrain
        // mesh cells follow the observer, so they cannot own this transform.
        const FVector Site = RegionOrigin + FVector(0.0, -25000.0, 0.0);
        if (!SurfaceAtmosphere->GetComponentLocation().Equals(Site))
            SurfaceAtmosphere->SetWorldLocation(Site);
    }
    StreamGroundCover(Model,Observer,Center);
    if(Model==LastModel&&Cell==LastCell)return;
    if (Model != LastModel)
    {
        const TerrainRegion* Region = Model->GetRegion();
        const TCHAR* MaterialPath = Region && FCStringAnsi::Stricmp(Region->GetName(), "Janek Station") == 0
            ? TEXT("/Game/Maps/Ground/M_JanekGround.M_JanekGround")
            : TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial");
        FString Selected=Region && !Region->SurfaceMaterial().IsEmpty() ? Region->SurfaceMaterial() : MaterialPath;
        if (Selected==TEXT("/Game/Maps/Ground/M_JanekGround.M_JanekGround"))
            Selected=TEXT("/Game/Maps/Ground/M_AirfieldGround.M_AirfieldGround");
        if (UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,*Selected))
        {
            GroundMaterial = UMaterialInstanceDynamic::Create(Material, this);
            GroundMaterial->SetVectorParameterValue(TEXT("BiomeTint"), Climate.GroundTint);
            GroundMaterial->SetScalarParameterValue(TEXT("SnowLine"),AltitudeWeather::SnowLine(Climate.TemperatureCelsius,SurfaceElevationMetres));
            GroundMaterial->SetScalarParameterValue(TEXT("SnowPack"),SnowPack);
            Mesh->SetMaterial(0, GroundMaterial);
        }
    }
    LastModel=Model;LastCell=Cell;
    constexpr int N=257;TArray<FVector> V,Normals;TArray<int32> Tri;TArray<FVector2D> UV;TArray<FProcMeshTangent> Tangents;
    V.Reserve(N*N);UV.Reserve(N*N);Tri.Reserve((N-1)*(N-1)*6);
    for(int Z=0;Z<N;++Z)for(int X=0;X<N;++X)
    {
        const double SX=Center.X+(X-(N-1)/2)*Step,SZ=Center.Z+(Z-(N-1)/2)*Step;
        V.Add(FVector(SZ-Center.Z,SX-Center.X,Model->Height(SX,SZ)));UV.Add(FVector2D(SZ/Step,SX/Step)*.01);
    }
    for(int Z=0;Z<N-1;++Z)for(int X=0;X<N-1;++X)
    {int A=Z*N+X;Tri.Append({A,A+1,A+N,A+1,A+N+1,A+N});}
    // The generic tangent utility performs costly overlap searches on large grids.
    // Grid neighbours provide normals and tangents in linear time.
    Normals.SetNum(V.Num());Tangents.SetNum(V.Num());
    for(int Z=0;Z<N;++Z)for(int X=0;X<N;++X)
    {
        const FVector DX=V[Z*N+FMath::Min(X+1,N-1)]-V[Z*N+FMath::Max(X-1,0)];
        const FVector DZ=V[FMath::Min(Z+1,N-1)*N+X]-V[FMath::Max(Z-1,0)*N+X];
        Normals[Z*N+X]=FVector::CrossProduct(DZ,DX).GetSafeNormal();Tangents[Z*N+X]=FProcMeshTangent(DZ.GetSafeNormal(),false);
    }
    TArray<FColor> Snow;
    Snow.Reserve(V.Num());
    for (int32 K=0;K<V.Num();++K)
    {
        const FVector Point=V[K]+FVector(Center.Z,Center.X,0.);
        const auto* CellData=Model->BakedCell(Point.Y,Point.X);
        const double Moisture=CellData ? HyperBiomes::Definitions()[CellData->Primary].Climate.Y : .55;
        const double Noise=FMath::PerlinNoise2D(FVector2D(Point.X,Point.Y)/3700.);
        const double Retain=AltitudeWeather::Retention(Normals[K].Z,Moisture)*FMath::Clamp(.86+.32*Noise,.4,1.);
        Snow.Emplace(uint8(Retain*255.),uint8(AltitudeWeather::Encode(Point.Z+Noise*420.)*255.),0,255);
    }
    Mesh->CreateMeshSection(0,V,Tri,Normals,UV,Snow,Tangents,true);
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSSWWeatherBoundaryTest,"Starshatter.Operations.WeatherBoundary",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FSSWWeatherBoundaryTest::RunTest(const FString&)
{
    FPlanetClimateSample C;
    C.Biome=TEXT("Forest"); C.NeighborBiome=TEXT("Desert"); C.NeighborWeight=.49;
    TestEqual(TEXT("Avoid flicker"),StableWeatherBiome(C,C.NeighborBiome,NAME_None),C.NeighborBiome);
    TestEqual(TEXT("New site"),StableWeatherBiome(C,NAME_None,NAME_None),C.Biome);
    TestEqual(TEXT("Explicit area wins"),StableWeatherBiome(C,C.NeighborBiome,TEXT("Marsh")),FName(TEXT("Marsh")));
    auto Storm=C;
    Storm.WeatherState=Weather::STORM;
    ApplyWeatherBiome(Storm,C.NeighborBiome,NAME_None);
    TestTrue(TEXT("Desert storm persists at boundary"),Storm.Precipitation==ESurfacePrecipitation::Sand);
    C.NeighborWeight=.44;
    TestEqual(TEXT("Crossed"),StableWeatherBiome(C,C.NeighborBiome,NAME_None),C.Biome);
    return true;
}
#endif
