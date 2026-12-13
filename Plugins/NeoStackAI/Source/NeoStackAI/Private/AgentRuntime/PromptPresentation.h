// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "ACPTypes.h"

class FJsonObject;
namespace NeoStackPromptPresentation
{
constexpr int32 MaxEncodedBytes = 256 * 1024;
constexpr int32 MaxDisplayCharacters = 65536;
constexpr int32 MaxContexts = 32;
constexpr int32 MaxAttachments = 12;

// Captures only bounded labels/references before attachment consumption. Provider
// text/content remains owned by Prompt; no file, UObject or credential access.
FACPUserPromptPresentationPtr Capture(const FACPAgentPrompt& Prompt, const FString& DisplayText,
	const TArray<FACPMessageContext>& Contexts, bool bStandaloneTextPrompt, FString& Error);
bool Serialize(const FACPUserPromptPresentation& Presentation, FString& OutJson, FString& Error);
bool Parse(const TSharedPtr<FJsonObject>& Object, const FString& ExpectedCommandId,
	FACPUserPromptPresentationPtr& Out, FString& Error);
bool ParseJson(const FString& Json, const FString& ExpectedCommandId,
	FACPUserPromptPresentationPtr& Out, FString& Error);
/** Storage has no outer command envelope; validate the captured command ID internally. */
bool ParseStored(const TSharedPtr<FJsonObject>& Object, FACPUserPromptPresentationPtr& Out, FString& Error);
bool MatchesMessage(const FACPUserPromptPresentation& Presentation, const FACPChatMessage& Message);
bool ContextsEqual(const TArray<FACPMessageContext>& Left, const TArray<FACPMessageContext>& Right);
}
