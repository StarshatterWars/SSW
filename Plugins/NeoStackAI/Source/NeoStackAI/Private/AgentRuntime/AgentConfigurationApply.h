// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"

// One bridge-owned operation/cache. Transport owns the finite callback; its
// weak capture cannot retain a settings widget or a destroyed bridge.
class FAgentConfigurationApply : public TSharedFromThis<FAgentConfigurationApply>
{
public:
	using FState = FRuntimeHostSessionBridge::FAgentConfigurationApplyState;
	using EState = FRuntimeHostSessionBridge::EAgentConfigurationApplyState;
	const FState& GetState() const { return State; }
	FSimpleMulticastDelegate OnChanged;
	void NoteSaved(const FString& Revision);
	void Invalidate(const FString& Message);
	bool Submit(const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe>& Client, const FString& Revision,
		const TArray<TSharedPtr<FJsonValue>>& Rows, const TArray<FString>& ExpectedIds,
		TFunction<bool()> PublishConfigs, FString& Error);
	void Reject(const FString& Message, bool bRestart = false);
private:
	FState State;
	uint64 Generation = 0;
	TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> ActiveClient;
	TFunction<bool()> Publish;
	void Complete(uint64 ExpectedGeneration, const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe>& ExpectedClient,
		const FString& Revision, const TArray<FString>& ExpectedIds, bool bOk, TSharedPtr<FJsonObject> Payload);
};
