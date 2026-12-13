// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonValue;

namespace UE::NeoStack::ToolsetsBridge
{
	/**
	 * NeoStack's independent execution policy for UE ToolsetRegistry calls.
	 * Discovery never uses this gate. Execution is denied when the allow list is
	 * empty, must match an allow pattern, and must not match a block pattern.
	 * Patterns are case-insensitive wildcards (for example "MyTools.Read*").
	 */
	NEOSTACKAI_API bool IsExecutionAllowed(
		const FString& FullyQualifiedToolName,
		const TArray<FString>& AllowedPatterns,
		const TArray<FString>& BlockedPatterns,
		FString* OutReason = nullptr);

	/** Parse any JSON value; preserve non-JSON output as a JSON string. */
	NEOSTACKAI_API TSharedPtr<FJsonValue> ParseJsonValueOrString(const FString& Json);

	/**
	 * Process-wide single-flight guard for ToolsetRegistry execution.
	 * It prevents a registry tool from synchronously or asynchronously routing
	 * back through ue_toolsets while the original UE future is unresolved.
	 */
	NEOSTACKAI_API bool TryAcquireExecutionGuard();
	NEOSTACKAI_API void ReleaseExecutionGuard();
	NEOSTACKAI_API bool IsExecutionGuardActive();
}
