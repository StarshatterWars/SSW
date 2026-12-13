// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"

class FJsonObject;

/** Pure helpers for the runtime's terminal sign-in records (see the runtime's
 *  AUTHENTICATION.md, "Terminal sign-in"). */
namespace NeoStackBridgeAuth
{
	/** A session.prompt request to send again after sign-in: the same content,
	 *  with a fresh command id and, when present, fresh presentation ids and time.
	 *  Null in, null out. */
	TSharedPtr<FJsonObject> CloneForResend(const TSharedPtr<FJsonObject>& Params);
	/** A bounded, sanitized view of an `acpAuthenticateProgress` record. Only an
	 *  https:// link without whitespace survives. */
	FRuntimeHostSessionBridge::FAuthProgress ParseProgress(const FJsonObject& Payload);
	/** The user-facing reason from a failed session message: the runtime's shared
	 *  adapter log tail is dropped and the text is bounded. */
	FString FailureReason(const FString& Message);
}
