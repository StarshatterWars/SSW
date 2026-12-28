#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HyperPlanetClimate.h"
#include "SurfaceIce.h"
#include "NativeTerrainActor.generated.h"
class UProceduralMeshComponent;
class Terrain;
class USkyAtmosphereComponent;
class UVolumetricCloudComponent;
class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UNiagaraComponent;
class UMaterialInstanceDynamic;
UCLASS()
class STARSHATTERWARS_API ANativeTerrainActor : public AActor
{
    GENERATED_BODY()
public:
    ANativeTerrainActor();
    void SetSurfaceSky(bool bEnabled, bool bOwnAtmosphere = true, float SunIntensity = 4.0f);
    void UpdateTerrain(Terrain* Model,const FVector& Observer,const FVector& RegionOrigin);
    void UpdateSurfaceClimate(Terrain* Model, const FVector& Observer, const FVector& RegionOrigin, double Seconds, class AWorldScapeRoot* Live = nullptr);
    const FPlanetClimateSample* GetSurfaceClimate(const TerrainRegion* Region) const
    {
        return Region && ClimateRegion == Region ? &PlayerClimate : nullptr;
    }
    UPROPERTY(VisibleAnywhere,BlueprintReadOnly,Category="Terrain") TObjectPtr<UProceduralMeshComponent> Mesh;
private:
    UPROPERTY(Transient) TObjectPtr<USkyAtmosphereComponent> SurfaceAtmosphere;
    UPROPERTY(Transient) TObjectPtr<UVolumetricCloudComponent> SurfaceClouds;
    UPROPERTY(Transient) TObjectPtr<UDirectionalLightComponent> SurfaceSun;
    UPROPERTY(Transient) TObjectPtr<UExponentialHeightFogComponent> WeatherFog;
    UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> Precipitation;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> GroundMaterial;
    const TerrainRegion* ClimateRegion = nullptr;
    FPlanetClimateSample Climate, PlayerClimate;
    Weather::STATE LastForecast=Weather::CLEAR;
    FName LastSection;
    bool bInside=false;
    float Exposure=1.f;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> PreviousCloudMaterial;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> WeatherClouds;
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> RainSound;
    UPROPERTY(Transient) TObjectPtr<class UPostProcessComponent> WeatherLens;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> RainMesh;
    TArray<FVector> DropSeeds, RainVertices;
    TArray<FColor> RainColors;
    FVector RainTravel = FVector::ZeroVector;
    void UpdateRain(const FVector& Eye, const FVector& Wind, double Seconds, double Liquid);
    void StopLocalEffects();
    void UpdateLocalEffects(const FVector& Eye, const FVector& Wind, ESurfacePrecipitation Desired);
    ESurfacePrecipitation ActivePrecipitation = ESurfacePrecipitation::None;
    TWeakObjectPtr<UVolumetricCloudComponent> MissionCloud;
    TWeakObjectPtr<USkyAtmosphereComponent> GroundSky;
    struct FSkyProfile
    {
        float Rayleigh, AirDepth, Mie, Absorption, AerosolDepth;
        void Apply(USkyAtmosphereComponent& Sky) const;
    };
    FSkyProfile OriginalSky{};
    void BindGroundSky(USkyAtmosphereComponent* Sky);
    UPROPERTY(Transient) TObjectPtr<class UHyperCloudController> CloudDriver;
    float OriginalBase = 0, OriginalDepth = 0, OriginalSamples = 1;
    bool bOriginalVisible = false;
    void ReleaseMissionCloud();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    double ClimateRefresh = 0.;
    double SurfaceElevationMetres = 0.;
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> IceMesh;
    UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> IceMaterial;
    TMap<FString,SurfaceIce::FState> IceHistory;
    FIntPoint IceCell=FIntPoint(MAX_int32,MAX_int32);
    int32 IceBand=-1;
    void ClearIce();
    void UpdateIce(Terrain& Model,AWorldScapeRoot* Globe,const FVector& Player,const FVector& Origin,double Now);
    double SnowPack=0.,SnowTime=0.;
    FVector SurfaceSunDirection = FVector(1., 0., 1.).GetSafeNormal();
    float SunlightMultiplier = 1.f;
    float FogDensity = 0.f;
    UPROPERTY(Transient) TArray<TObjectPtr<class UInstancedStaticMeshComponent>> CoverLayers;
    FIntPoint CoverCell=FIntPoint(MAX_int32,MAX_int32);
    FVector CoverCenter=FVector::ZeroVector;
    void StreamGroundCover(Terrain* Model,const FVector& Observer,const FVector& Center);
    Terrain* LastModel=nullptr;
    FIntPoint LastCell=FIntPoint(MAX_int32,MAX_int32);
};
