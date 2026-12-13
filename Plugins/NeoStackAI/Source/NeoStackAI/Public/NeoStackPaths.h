// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/** Centralized paths for NeoStack's per-user data. */
class NEOSTACKAI_API FNeoStackPaths
{
public:
	/** Canonical per-user data root: ~/.neostack, with a platform settings fallback. */
	static FString GetUserDataRoot();

	/** Returns a path beneath GetUserDataRoot(). */
	static FString GetUserDataPath(const FString& RelativePath);
};
