// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * Minimal PATH-style executable lookup for user CLIs (e.g. the terminal
 * `claude` command). This is a convenience resolver only — agent adapters
 * are installed and launched by the shared runtime sidecar, never by the
 * plugin.
 */
namespace NeoExecutableResolver
{
	/** Resolve a bare executable name (or verify an explicit path). Searches
	 *  PATH plus the well-known install dirs GUI processes often miss.
	 *  Returns false when nothing runnable is found. */
	NEOSTACKAI_API bool Resolve(const FString& ExecutableName, FString& OutResolvedPath);
}
