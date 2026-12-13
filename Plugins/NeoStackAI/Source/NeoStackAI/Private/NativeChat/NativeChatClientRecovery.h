// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "AgentRuntime/ClientReadiness.h"

namespace NeoStackNativeChat
{
struct FNativeClientRecoveryView
{
	FText ActionLabel, NextStep, Handoff;
	FString OfficialUrl;
	bool bShowOfficialAction = false;
};
// Only published app pages, never installer commands or app launch URIs.
// This projection does no discovery, account probing or configuration work.
FNativeClientRecoveryView FormatNativeClientRecovery(const NeoStackClientReadiness::FKey& Selection,
	const NeoStackClientReadiness::FSnapshot& Snapshot, bool bProjectSetupAvailable);
}
