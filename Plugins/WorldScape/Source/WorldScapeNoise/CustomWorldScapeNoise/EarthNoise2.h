// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "WorldScapeNoiseClass.h"
#include "EarthNoise2.generated.h"

/**
 * 
 */
UCLASS(hideCategories = (Code))
class WORLDSCAPENOISE_API UEarthNoise2 : public UNoiseParameter
{
	GENERATED_BODY()

public:

	UEarthNoise2();

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureOffset = -0.013251f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureLandintensity = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureLandPower = 3;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureWeight = -0.136f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureNoiseScale1 = 0.001f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureNoiseOffset = 0.588f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float PlanetaryHeight = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperatureOffset2 = -0.090962f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Temperature")
	float TemperaturePolarSharpness = 2;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float TemperatureNoiseScale = 0.002f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float TemperatureNoiseAffect = 0.152381f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float TemperatureMask = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float HumidityOffset = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float OverallLandHeight = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float HumidityScale = 0.0015f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float WarpIntensity = 0.01f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float WarpScale = 6;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float Warp2Scale = 4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float WarpScale2 = 3;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float Warp2Scale2 = 0.01f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	float WarpIntensity2 = 900.0f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	bool bIgnorePlanetaryHeightmap = false;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	bool bTextureTempratureChannelAsTypography = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	float continentalwarpIntensity = 1200.0f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	float continentalwarpScale = 4.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	float continentalwarp2Scale = 0.007f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	int ContinentOctave = 4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	float continentLacunarity = 2.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Continents")
	float continentPersistence = 0.4f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float PlanetaryhumidMask = 0.25;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float PlanetaryPostAffect = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Deformation")
	float DeformationAreaContrast = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Deformation")
	float DefomationCutoff = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Deformation")
	float DefomationIntesity = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Hills")
	float hillsAreaContrast = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Hills")
	float hillsCutoff = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Hills")
	float hillsIntesity = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Mountains")
	int PlanetaryMountainMaskPower = 2;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Mountains")
	float PlanetaryMountainInfluence = 0.25;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Mountains")
	float PlanetaryMountainOffset = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Humidity")
	float PlanetarHumidityPower = 1.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|Humidity")
	float PlanetarHumidityIntensity = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|ExtremeHills")
	float PlanetaryHillsInfluence = 0.25;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|ExtremeHills")
	float PlanetaryHillsPower = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional|ExtremeHills")
	float PlanetaryHillsOffset = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float PlanetaryHeightPower = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float MountainyHeightInfluncence = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float HeightCutOff = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|PlanetaryHeightmap-Optional")
	float HeightSharpness = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachMask = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachMaskOffset = 0.6698f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachMaskWeight = 0.989353f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachHeight = 0.001f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachScale = 0.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Beach")
	float BeachHeight2 = -0.0005f;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapHeight = 0.4f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float Aysemtrical = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapTansitionShaprness = 30;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapTansition = 1.0652f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapTansitionNoiseScale = 0.008f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapNoiseTansition = 0.106f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapNoiseTansition2 = 0.17f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapNoiseLacunarity = 2.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float IceCapNoisePersistence = 0.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|IceCap")
	float MountainInflunce = 0.125;


	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverVienScale = 0.029047f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverHeightScale = -0.004382f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverSharpness = 156.947586f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverBumpiness = 4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverBumpinessIntensity = 0.4f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2")
	float RiverBumpinessOffset = 1.070637f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2|RiverWarp")
	float RiverWarpIntensity = 2.091608f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2|RiverWarp")
	float Warp3Scape = 1.406435f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2|RiverWarp")
	float RiverWarpScale = 0.7f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2|RiverBranches")
	float RiverBranchScale = 0.309524f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|River2|RiverBranches")
	float RiverBranchSharpness = 15.854459f;



	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorHeight = 0.015f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorBaseHeight = -0.1f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorScale = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	int OceanFloorOctave = 5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorLacunarity = 2.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorPersistence = 0.4f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorWeight = 2.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	int OceanFloorWeightOctave = 10;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorWeightScale = 0.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanFloorWeightPower = 256.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanLacunarity = 2.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Ocean")
	float OceanPersistence = 0.5;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainHeight = 1.15f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainHeightOffset = 0.4f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	FVector MountainShift;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainHeightPower = 1.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainScale = 0.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainDetailMethodAlpha = 0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	float MountainDetailScale = 0.494f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	float MountainDetailHeight = 1.7f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	float MountainHeighDetailPower = 1.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	int MountainOctave = 8;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	float MountainDetailLacunarity = 2.6f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain|Detail")
	float MountainDetailPersistence = 0.35f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainLacunarity = 2.6f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainPersistence = 0.35f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainWeight = 1.45f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainWeightScale = 0.0025f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainWeightPower = 12;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountWarpScale = 3;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountWarp2Scale = 0.05f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Mountain")
	float MountainWarpIntensity = 50;


	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsHeight = 0.6f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsHeightOffset = 0.3f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsHeightPower = 0.76f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsScale = 1;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	int ExteameHillsOctave = 4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsLacunarity = 2.7f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsPersistence = 0.36f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWeight = 1.6f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWeightScale = 0.0025f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWeightPower = 3.5;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWarpScale = 3.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWarp2Scale = 0.02f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|ExteameHills")
	float ExteameHillsWarpInsesnity = 200.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float HillHeight = -0.02f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float HillScale = 0.2f;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	int HillOctave = 4;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float HillLacunarity = 2.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float HillPersistence = 0.5;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float MicroHillsMask = 200.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Hill")
	float HeightOffset = 0.0;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Coastline")
	float CoastlineShift = 0.125;
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General|Coastline")
	float CoastlineShift2 = 0;
};


class Water_BiomeER : BiomeNoise {
public:
	static double GetNoise(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
	static double GetMask(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
};

class IceCapER : BiomeNoise {
public:
	static double GetNoise(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
	static double GetMask(CustomNoise NoiseClass, DVector position, int octave);
};

class Mountain_BiomeER : BiomeNoise {
public:
	static double GetNoise(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
	static double GetMask(CustomNoise NoiseClass, DVector position);
};

class Hill_BiomeER : BiomeNoise {
public:
	static double GetNoise(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
};

class ExteameHills_BiomeER : BiomeNoise {
public:
	static double GetNoise(CustomNoise NoiseClass, DVector position, int octave, float lacunarity, float persistence);
	static double GetMask(CustomNoise NoiseClass, DVector position);
};

UCLASS()
class WORLDSCAPENOISE_API UEarthNoise2Example : public UWorldScapeNoiseClass {

	GENERATED_BODY()

public:
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "General")
	UEarthNoise2* NoiseParameters;

	FNoiseData GetNoise(CustomNoise NoiseClass, const DVector& position, const DVector& PlanetPosition, double NoiseScale, double NoiseIntensity, double PlanetScale, bool FlatWorld, double lattitude, DVector& NoisePosition, FNoiseData ActualData, bool UsePlanetary) override;
	FNoiseData GetOceanNoise(CustomNoise NoiseClass, const DVector& position, const DVector& PlanetPosition, double NoiseScale, double NoiseIntensity, double PlanetScale, bool FlatWorld, double lattitude, DVector& NoisePosition, FNoiseData ActualData, bool UsePlanetary) override;





	FNoiseData GetHeight(CustomNoise NoiseClass, const DVector& position, const DVector& PlanetPosition, double NoiseScale, double NoiseIntensity, double PlanetScale, bool FlatWorld, double lattitude, DVector& NoisePosition, FNoiseData ActualData, bool UsePlanetary, double& LandMassNoise);
	UEarthNoise2Example();
};
	
