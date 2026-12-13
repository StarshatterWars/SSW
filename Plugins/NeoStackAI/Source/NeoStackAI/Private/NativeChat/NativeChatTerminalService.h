// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatTerminalModel.h"

namespace NeoStackNativeChat::Terminal
{
enum class EStatus : uint8 { Starting, Running, Exited, Failed };
#if WITH_DEV_AUTOMATION_TESTS
struct FDiagnosticsForTest
{
	bool bEnabled=false;
	uint64 OutputBytes=0, UserWriteAttempts=0, UserWriteSuccesses=0, UserWrittenCharacters=0, ReplyWriteSuccesses=0;
	FString LastUserInputHex;
	TArray<uint8> OutputTail;
};
#endif
struct FView
{
	FSnapshot Screen;
	EStatus Status = EStatus::Starting;
	int32 ExitCode = 0;
	FText Message;
	FString ShellLabel;
#if WITH_DEV_AUTOMATION_TESTS
	FString BridgeIdForTest;
	FDiagnosticsForTest DiagnosticsForTest;
#endif
};
using FViewRef = TSharedRef<const FView, ESPMode::ThreadSafe>;
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnView, const FString&, FViewRef);

// All public operations and subscriptions are game-thread only. PTY lifecycle,
// writes, parsing and snapshots run on one joined worker. Idle uses an FEvent;
// completed snapshots schedule at most one removable one-shot game-thread wake.
class FService
{
public:
	FService();
	~FService();
	bool Start();
	void Shutdown();
	FString Open(const FString& WorkingDirectory, const FString& Command = FString(), bool bExecute = false);
	bool Input(const FString& Id, const FString& Text);
	void Resize(const FString& Id, int32 Columns, int32 Rows);
	void Scroll(const FString& Id, int32 Offset);
	void Close(const FString& Id);
	TSharedPtr<const FView, ESPMode::ThreadSafe> View(const FString& Id) const;
#if WITH_DEV_AUTOMATION_TESTS
	// Test-only opt-in for one owned session. No trace is captured
	// for ordinary terminals. Retains at most 16 KiB of raw output per session.
	bool EnableDiagnosticsForTest(const FString& Id);
#endif
	FOnView OnView;
private:
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
FService& Service();
}
