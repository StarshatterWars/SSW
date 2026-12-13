// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::NeoStack::MCP
{
	struct FLaunchPortResolution
	{
		int32 Port = 9315;
		bool bOverridePresent = false;
		bool bOverrideValid = false;
		FString Diagnostic;
	};

	/**
	 * Resolve the MCP listen port without mutating global command-line state.
	 *
	 * A valid -ModelContextProtocolPort=<1..65535> command-line value wins over
	 * the configured editor setting. Invalid overrides are rejected as a unit
	 * and fall back to the clamped setting rather than being silently clamped to
	 * a different requested port.
	 */
	FLaunchPortResolution ResolveLaunchPort(
		const TCHAR* CommandLine,
		int32 ConfiguredPort);
}
