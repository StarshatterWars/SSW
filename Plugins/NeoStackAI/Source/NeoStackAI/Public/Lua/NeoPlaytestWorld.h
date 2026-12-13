// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FWorldContext;
class UWorld;

namespace UE::NeoStack::Playtest
{
	/** Resolve one active PIE world context, optionally by its stable PIE instance. */
	NEOSTACKAI_API FWorldContext* ResolvePIEWorldContext(
		const TOptional<int32>& PIEInstance = TOptional<int32>());

	/** Resolve one active PIE world, optionally by its stable PIE instance. */
	NEOSTACKAI_API UWorld* ResolvePIEWorld(
		const TOptional<int32>& PIEInstance = TOptional<int32>());
}
