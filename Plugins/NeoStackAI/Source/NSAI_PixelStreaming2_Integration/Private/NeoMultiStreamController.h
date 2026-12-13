// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/SharedPointer.h"

class IPixelStreaming2Streamer;

/** One requested player stream: signalling URL → PIE playable window. */
struct FNeoStreamSession
{
	FString StreamId;
	FString Url;
};

struct FNeoMultiStreamConfig
{
	TArray<FNeoStreamSession> Sessions;
	FString NetMode = TEXT("listen_server");
};

/**
 * Multiplayer PIE with one Pixel Streaming streamer per playable window
 * (listen-server host included).
 *
 * StartMulti is fully synchronous on the game thread: it validates, forces
 * the streaming CVars, queues the PIE session directly (no re-entrant tool
 * registry call — the registry serializes tools, so an inner call would
 * deadlock or dangle), and answers. Streamers bind once viewports exist.
 * Teardown runs on EndPIE, CancelPIE, or a bounded PIE-start timeout, so no
 * abort path can wedge the controller.
 */
class FNeoMultiStreamController
{
public:
	static FNeoMultiStreamController& Get();

	/** Synchronous: true = the PIE session is queued and the session armed.
	 *  Liveness is observed through the streams themselves. */
	bool StartMulti(FNeoMultiStreamConfig Config, FString& OutError);

	/** Cancel a queued play request or end the running session; teardown
	 *  rides CancelPIE/EndPIE either way. */
	void StopMulti();

	/** { active, supported, sessions: [{ stream_id, pie_instance, streaming }] } */
	TSharedRef<class FJsonObject> Status() const;

	static bool IsMultiStreamSupported();

private:
	FNeoMultiStreamController() = default;

#if NSAI_PS2_MULTISTREAM
	void OnPostPIEStarted(bool bIsSimulating);
	void OnEndPIE(bool bIsSimulating);
	void OnCancelPIE();
	void TryBindStreamers();
	void ApplyStreamingCVars();
	void RestoreStreamingCVars();
	void Teardown();

	struct FActiveStream
	{
		FString StreamId;
		int32 PIEInstance = INDEX_NONE;
		/// Strong: the module registry and every engine-internal reference
		/// hold streamers weakly — the creator owns the lifetime.
		TSharedPtr<IPixelStreaming2Streamer> Streamer;
	};

	FNeoMultiStreamConfig Pending;
	TArray<FActiveStream> Active;
	bool bSessionActive = false;
	bool bPIEStarted = false;
	int32 BindAttempts = 0;
	/// Invalidates stale tickers/callbacks after a teardown.
	uint64 SessionEpoch = 0;
	FDelegateHandle PostPIEHandle;
	FDelegateHandle EndPIEHandle;
	FDelegateHandle CancelPIEHandle;
	FTSTicker::FDelegateHandle BindTickerHandle;
	FTSTicker::FDelegateHandle StartTimeoutHandle;
	TOptional<int32> SavedAutoStreamPIE;
	TOptional<int32> SavedUseRemoteSignalling;
#endif
};
