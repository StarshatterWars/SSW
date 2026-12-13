#pragma once

#include "CoreMinimal.h"

class Bitmap;

namespace TerrainResources
{
    FString ResolvePath(const FString& GalaxyRelativePath);
}

namespace TerrainHeightmap
{
    bool Load(const FString& GalaxyRelativePath, Bitmap& Destination);
}
