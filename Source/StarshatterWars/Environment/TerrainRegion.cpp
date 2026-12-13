/*
	Project Starshatter Wars
	Fractal Dev Studios
	Copyright © 2025-2026. All Rights Reserved.

	SUBSYSTEM:    Stars.exe
	FILE:         TerrainRegion.cpp
	AUTHOR:       Carlos Bott

	ORIGINAL AUTHOR AND STUDIO:
	John DiCamillo, Destroyer Studios LLC

	OVERVIEW
	========
	Various Heavenly Bodies
*/

#include "TerrainRegion.h"
#include "Sky.h"
#include "TerrainHaze.h"
#include "TerrainLayer.h"
#include "Sim.h"
#include "Grid.h"

#include "Game.h"
#include "Sound.h"
#include "Solid.h"
#include "Sprite.h"
#include "SimLight.h"
#include "Bitmap.h"
#include "SimScene.h"
#include "ParseUtil.h"

// UE:
#include "Math/Vector.h"

// +====================================================================+

TerrainRegion::TerrainRegion(StarSystem* s, const char* n, double r, Orbital* p)
	: OrbitalRegion(s, n, 0.0, r, 0.0, p),
	scale(10e3),
	mtnscale(1e3),
	fog_density(0),
	fog_scale(0),
	day_phase(0),
	eclipsed(false)
{
	type = TERRAIN;

	if (primary) {
		orbit = primary->Radius();
		period = primary->Rotation();
	}

	clouds_alt_high = 12.0e3;
	clouds_alt_low = 8.0e3;

	Update();
}

// +--------------------------------------------------------------------+

TerrainRegion::~TerrainRegion()
{
	layers.destroy();
}

// +--------------------------------------------------------------------+

void TerrainRegion::SetSurfaceSiteOffset(const FVector& Offset)
{
    if (Offset.ContainsNaN() || Offset.IsNearlyZero()) return;
    SurfaceSiteOffset = Offset;
    Update();
}

FVector TerrainRegion::SurfaceVectorToOrbital(const FVector& Vector) const
{
    const FVector Site = SurfaceSiteOffset.GetValue();
    const FVector Up = FVector(Site.Y, -Site.X, Site.Z).GetSafeNormal();
    const FVector East = FVector::VectorPlaneProject(FVector::ForwardVector, Up).GetSafeNormal();
    const FVector North = FVector::CrossProduct(Up, East);
    // Same tangent basis used to sample the lakeside terrain. Surface X points
    // north, surface Y points up, and surface Z points east.
    const FVector World = North * Vector.X + Up * Vector.Y + East * Vector.Z;
    return FVector(-World.Y, World.X, World.Z);
}

FVector TerrainRegion::OrbitalVectorToSurface(const FVector& Vector) const
{
    const FVector North = SurfaceVectorToOrbital(FVector::ForwardVector);
    const FVector Up = SurfaceVectorToOrbital(FVector::RightVector);
    const FVector East = SurfaceVectorToOrbital(FVector::UpVector);
    return FVector(FVector::DotProduct(Vector, North), FVector::DotProduct(Vector, Up), FVector::DotProduct(Vector, East));
}

FVector TerrainRegion::PredictLocation(double DeltaSeconds) const
{
    if (!primary)
        return Orbital::PredictLocation(DeltaSeconds);
    const FVector ParentPosition = primary->PredictLocation(DeltaSeconds);
    if (SurfaceSiteOffset.IsSet())
        return ParentPosition + SurfaceSiteOffset.GetValue();
    const double Rotation = primary->Rotation();
    const double Angle = Rotation > 0.0 ? -2 * PI * (StarSystem::GetStardate() + DeltaSeconds) / Rotation : 0.0;
    return ParentPosition + FVector(orbit * FMath::Cos(Angle), orbit * FMath::Sin(Angle), 0.0);
}

void
TerrainRegion::Update()
{
	if (!system || !primary)
		return;

	// -----------------------------
	// Orbital update (UE math)
	// -----------------------------
	phase = primary->RotationPhase();

    loc = primary->Location() + SurfaceSiteOffset.Get(FVector(
        orbit * FMath::Cos(phase), orbit * FMath::Sin(phase), 0.0));

	if (rep)
		rep->MoveTo(loc);

	// -----------------------------
	// Calc day phase
	// -----------------------------
	OrbitalBody* star = nullptr;
	if (system->GetBodies().size() > 0)
		star = system->GetBodies()[0];

	if (!star)
		return;

	// A fixed presentation anchor keeps a ground base and its approach in place.
    // The local clock still follows the body's meridian as it rotates.
    FVector tvpn = SurfaceSiteOffset.IsSet()
        ? FQuat(FVector::UpVector, FMath::UnwindRadians(phase)).RotateVector(SurfaceSiteOffset.GetValue())
        : Location() - primary->Location();
	FVector tvst = star->Location() - primary->Location();

	// SafeNormalize avoids NaNs if length is ~0
	tvpn = tvpn.GetSafeNormal();
	tvst = tvst.GetSafeNormal();

	// dot product (clamped for acos domain safety)
	const double dot = FMath::Clamp(static_cast<double>(FVector::DotProduct(tvpn, tvst)), -1.0, 1.0);

	day_phase = FMath::Acos(dot) + PI;

	const FVector meridian = FVector::CrossProduct(tvpn, tvst);

	if (meridian.Z < 0.0) {
		day_phase = 2.0 * PI - day_phase;
	}

	day_phase *= 24.0 / (2.0 * PI);

	if (system->ActiveRegion() != this)
		return;

	weather.Update();

    // Sky and fog are rendered by the Unreal atmosphere. These colors serve the simulation.
    ambient = system->GetSystemAmbient();
    sun_color = star->GetColor();
    const float Daylight = static_cast<float>(FMath::Clamp((dot + 0.15) / 0.65, 0.0, 1.0));
    const bool bCloudDeck = weather.Ceiling() > 0.0;
    const FLinearColor Background = FLinearColor(ambient);
    sky_color = Background.ToFColor(true);
    overcast = Background.Desaturate(1.f).ToFColor(true);
    fog_color = (bCloudDeck ? FLinearColor(overcast) : Background).ToFColor(true);
    cloud_color = FMath::Lerp(Background, FLinearColor::White, Daylight).ToFColor(true);
    shade_color = Background.ToFColor(true);
    system->SetSunlight(sun_color, Daylight * (bCloudDeck ? 0.125 : 1.0));
    system->SetBacklight(sky_color, 1.0);
}

// +--------------------------------------------------------------------+

void
TerrainRegion::AddLayer(double Height, const char* Tile, const char* Detail)
{
	TerrainLayer* Layer = new TerrainLayer;
	if (!Layer)
		return;

	Layer->min_height = Height;
	Layer->tile_name = Tile;

	const bool bHasDetail = (Detail != nullptr) && (*Detail != '\0');
	if (bHasDetail) {
		Layer->detail_name = Detail;
	}

	layers.append(Layer);
}

const Text&
TerrainRegion::EnvironmentTexture(int face) const
{
	switch (face) {
	case 0:  return env_texture_positive_x;

	case 1:
		if (env_texture_negative_x.length() > 0)
			return env_texture_negative_x;
		return env_texture_positive_x;

	case 2:  return env_texture_positive_y;

	case 3:
		if (env_texture_negative_y.length() > 0)
			return env_texture_negative_y;
		return env_texture_positive_y;

	case 4:
		if (env_texture_positive_z.length() > 0)
			return env_texture_positive_z;
		return env_texture_positive_x;

	case 5:
		if (env_texture_negative_z.length() > 0)
			return env_texture_negative_z;
		if (env_texture_positive_z.length() > 0)
			return env_texture_positive_z;
		return env_texture_positive_x;
	}

	return env_texture_positive_x;
}

