/*  Project Starshatter Wars
	Fractal Dev Studios
	Copyright (c) 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         Terrain.h
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO
	==========================
	John DiCamillo / Destroyer Studios LLC

	OVERVIEW
	========
	Test pseudo-random terrain heightfield, based on Solid
*/

#pragma once

#include "Types.h"
#include "AirfieldBake.h"
#include "Graphic.h"
#include "Geometry.h"
#include "Bitmap.h"
#include "Text.h"

// +--------------------------------------------------------------------+

class SimProjector;
class SimScene;
class TerrainApron;
class TerrainClouds;
class TerrainLayer;
class TerrainPatch;
class TerrainRegion;
class Water;

// +--------------------------------------------------------------------+

struct Vec3B
{
	Vec3B() {}
	Vec3B(BYTE a, BYTE b, BYTE c) : x(a), y(b), z(c) {}

	BYTE x, y, z;
};

// +--------------------------------------------------------------------+

class Terrain
{
public:
	Terrain(TerrainRegion* region);
	virtual ~Terrain();

	virtual void      Activate(SimScene& scene);
	virtual void      Deactivate(SimScene& scene);

	virtual void      SelectDetail(SimProjector* proj);
	virtual void      BuildTerrain();
	virtual void      BuildNormals();

	virtual void      ExecFrame(double seconds);

	double            Height(double x, double y) const;
    const FAirfieldBake::FCell* BakedCell(double X,double Z) const;
    void RegisterRunway(const FVector& Base);
    double NativeSampleSpacing() const {return scale;}
    bool HasHeightfield() const { return patches != nullptr; }
    void SetLiveSurface(class AWorldScapeRoot* Globe, const FVector& RegionOrigin);

	const Vec3B* Normals()      const { return terrain_normals; }
	TerrainRegion* GetRegion() { return region; }
	double            FogFade()      const { return fog_fade; }

	// Legacy Starshatter render assets preserved:
	Bitmap* Texture() { return terrain_texture; }
	Bitmap* ApronTexture() { return apron_texture; }
	Bitmap* WaterTexture() { return water_texture; }
	Bitmap** EnvironmentTexture() { return env_texture; }
	Bitmap* TileTexture(int n) { return tiles[n]; }
	Bitmap* CloudTexture(int n) { return cloud_texture[n]; }
	Bitmap* ShadeTexture(int n) { return shade_texture[n]; }
	Bitmap* DetailTexture(int n) { return noise_texture[n]; }
	Water* GetWater(int level) { return water[level]; }
	List<TerrainLayer>& GetLayers() { return layers; }

	bool              IsFirstPatch(TerrainPatch* p) const;

	static int        DetailLevel() { return detail_level; }
	static void       SetDetailLevel(int detail);

protected:
    TWeakObjectPtr<class AWorldScapeRoot> LiveSurface;
    TArray<FAirfieldBake> Airfields;
    TArray<FVector> RunwayDatums;
    FVector LiveSurfaceOrigin = FVector::ZeroVector;
	TArray<float> LakesideHeights;
	TArray<float> JanekSurroundingHeights;
	TerrainRegion* region;
	TerrainPatch** patches;
	TerrainPatch** water_patches;
	Water** water;
	TerrainApron** aprons;
	TerrainClouds** clouds;
	int               nclouds;

	Bitmap            terrain_patch;
	Bitmap            terrain_apron;
	Bitmap* terrain_texture;
	Bitmap* apron_texture;
	Bitmap* water_texture;
	Bitmap* env_texture[6];
	Bitmap* tiles[256];
	Bitmap* cloud_texture[2];
	Bitmap* shade_texture[2];
	Bitmap* noise_texture[2];

	Vec3B* terrain_normals;
	List<TerrainLayer> layers;

	double            scale;
	double            mtnscale;
	int               subdivisions;
	int               patch_size;
	DWORD             detail_frame;
	double            fog_fade;

	static int        detail_level;
};
