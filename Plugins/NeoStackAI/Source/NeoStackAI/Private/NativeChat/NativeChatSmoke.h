// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace NeoStackNativeChat
{
enum class ESmokeStep : uint8 { Inactive, Waiting, Send, Observe, Cancelled, TimedOut, Failed };

// State for the explicitly requested local diagnostic. Keeping readiness and
// one-shot rules separate lets tests verify them without contacting a provider.
struct FNativeChatSmokeRun
{
	FString SessionId;
	static const TCHAR* Prompt() { return TEXT("Reply with exactly NEOSTACK_NATIVE_CHAT_OK. Do not use tools or inspect or modify any files."); }
	bool IsActive() const { return !SessionId.IsEmpty(); }
	void Start(const FString& Id, double Now) { Reset(); SessionId = Id; Started = Now; }
	void Reset() { SessionId.Reset(); Started = 0; bAttempted = bAccepted = false; }
	void RecordSend(bool bWasAccepted)
	{
		if (!IsActive()) return;
		bAccepted = bWasAccepted;
		if (!bAccepted) Reset();
	}
	ESmokeStep Poll(const FString& SelectedId, bool bHasSession, const FString& Draft,
		bool bReady, bool bTerminalFailure, double Now)
	{
		if (!IsActive()) return ESmokeStep::Inactive;
		if (SelectedId != SessionId || !bHasSession) { Reset(); return ESmokeStep::Cancelled; }
		if (Now - Started >= 120.0) { Reset(); return ESmokeStep::TimedOut; }
		if (bTerminalFailure) { Reset(); return ESmokeStep::Failed; }
		if (bAttempted)
		{
			if (bAccepted) return ESmokeStep::Observe;
			Reset(); return ESmokeStep::Failed;
		}
		if (Draft != Prompt()) { Reset(); return ESmokeStep::Cancelled; }
		if (!bReady) return ESmokeStep::Waiting;
		bAttempted = true; return ESmokeStep::Send;
	}
private:
	double Started = 0;
	bool bAttempted = false, bAccepted = false;
};
}
#endif
