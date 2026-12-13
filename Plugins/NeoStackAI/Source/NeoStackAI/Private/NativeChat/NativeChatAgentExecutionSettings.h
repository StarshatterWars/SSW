// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
class SWidget;
class UUserPreferencesSubsystem;
namespace NeoStackNativeChat
{
// Nonsecret window-scoped data survives page teardown, reloads and failed writes.
struct FNativeAgentInstructionDraft
{
	FString Text, Saved;
	bool IsDirty() const { return Text != Saved; }
	void Observe(const FString& Value) { if (!IsDirty()) Text = Value; Saved = Value; }
	bool Save(UUserPreferencesSubsystem* Preferences, FString& Error, const FString& Path = FString());
};
TSharedRef<SWidget> BuildNativeAgentExecutionSettings(FSimpleDelegate OnBack,
	UUserPreferencesSubsystem* Preferences = nullptr, const FString& OverridePath = FString(),
	TSharedPtr<FNativeAgentInstructionDraft> InstructionDraft = nullptr);
}
