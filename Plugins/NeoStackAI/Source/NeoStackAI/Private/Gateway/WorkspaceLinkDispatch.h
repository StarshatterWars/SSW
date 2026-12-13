// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

namespace NeoStackWorkspaceLink
{
struct FAccountIdentity
{
	FString UserId, OrganizationId;
	bool bSignedIn = false;
	bool Matches(const FAccountIdentity& Other) const;
};
using FCompletion = TFunction<void(bool, const FString&)>;
using FAcquireBearer = TFunction<void(FCompletion)>;

// Small structured errors retain shared WebUI recovery codes. The caller must
// cap response bytes before converting to this string; no raw body is surfaced.
bool ReadFailurePayload(const FString& Json, FString& Error, FString& Code);

// The guarded native path checks account identity before and after asynchronous
// bearer retrieval. An omitted guard retains the legacy caller's behavior.
void AwaitBearer(FAcquireBearer Acquire, TFunction<FAccountIdentity()> ReadIdentity,
	TFunction<bool()> IsEligible, TFunction<void(const FString&)> Dispatch, FCompletion Failed);
}
