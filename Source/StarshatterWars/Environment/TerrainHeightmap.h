#pragma once

#include "CoreMinimal.h"

class Bitmap;

namespace TerrainHeightmap
{
    bool Load(const FString& GalaxyRelativePath, Bitmap& Destination);
}
