// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"

class FConfigCacheIni;

namespace HyperPSOPrecaching
{
	// Kept independent of the editor and disk writes so upgrades can be tested
	// against an isolated config cache without modifying a developer's project.
	bool ApplyRecommendedConfigDefaults(FConfigCacheIni& Config, const FString& EngineFile,
		const FString& GameFile, bool bOverwriteExisting);
	void SyncRecommendedConfig(FConfigCacheIni& Config, const FString& DefaultEngineFile,
		const FString& DefaultGameFile, const FString& EngineFile, const FString& GameFile, bool bOverwriteExisting = false);
}
