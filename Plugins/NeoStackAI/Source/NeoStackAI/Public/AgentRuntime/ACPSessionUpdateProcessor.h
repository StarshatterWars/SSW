// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ACPTypes.h"
#include "Dom/JsonObject.h"

/** Caller-identity inputs the parse needs (no FACPClient instance). */
struct FACPSessionUpdateParseContext
{
	/** For per-agent settings reads (saved reasoning level). */
	FString AgentName;
	/** Used when the ACP session id maps to no bound Unreal session. */
	FString FallbackUnrealSessionId;
	/** ACP session id -> owning Unreal session id ("" when unknown). */
	TFunction<FString(const FString&)> ResolveUnrealSession;
};

/** Caller-owned caches the parse mutates (config/model/mode/commands). */
struct FACPSessionUpdateParseState
{
	FACPSessionModelState& ModelState;
	FACPSessionModeState& ModeState;
	TArray<TSharedPtr<FJsonValue>>& ConfigOptions;
	TArray<FACPSlashCommand>& AvailableCommands;
	FACPUsageData& Usage;
	TMap<FString, bool>& BooleanOptions;
	bool& bUsesConfigOptions;
	FString& ReasoningOptionId;
	TArray<FString>& ReasoningEfforts;
	FString& ReasoningEffort;
};

/** Where parsed results go. Unset members are skipped. */
struct FACPSessionUpdateSink
{
	TFunction<void(const FACPSessionUpdate&)> OnUpdate;
	TFunction<void(const TArray<FACPSlashCommand>&)> OnCommandsAvailable;
	TFunction<void(const FString&)> OnModeChanged;
	TFunction<void(const FACPSessionModelState&)> OnModelsAvailable;
	TFunction<void(const FACPSessionModeState&)> OnModesAvailable;
	TFunction<void(const TArray<TSharedPtr<FJsonValue>>&)> OnConfigOptionsAvailable;
	TFunction<void(const FString& /*OwningSession*/, const FString& /*Title*/)> OnSessionInfoUpdated;
	/** Write-back: re-apply a saved reasoning effort through the adapter option that
	 *  published it. The id travels with the request because a deferred caller
	 *  would otherwise read whichever descriptor the parser cached last. */
	TFunction<void(const FString& /*OptionId*/, const FString& /*Value*/)> RequestReasoningEffort;
};

/**
 * The instance-free ACP `session/update` parser. `update` records on the
 * runtime-host wire carry the same `{sessionId, update}` params object this
 * consumes.
 */
class NEOSTACKAI_API FACPSessionUpdateProcessor
{
public:
	static void Process(TSharedPtr<FJsonObject> Params,
		const FACPSessionUpdateParseContext& Context,
		FACPSessionUpdateParseState& State,
		const FACPSessionUpdateSink& Sink);
};
