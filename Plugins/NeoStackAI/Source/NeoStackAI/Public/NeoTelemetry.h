// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"

class FJsonObject;

/**
 * PostHog-backed product telemetry for NeoStackAI.
 *
 * Capture() -> in-memory queue -> batched POST to the cloud relay
 * (/telemetry/v1/capture on the gateway), which forwards to PostHog.
 * The PostHog write key never ships in the binary;
 * unsetting it on the deployment kills the pipeline without a re-release.
 *
 * Identity: an anonymous random install GUID (no machine fingerprint) is the
 * distinct id until sign-in, then a $identify event links it to the NeoStack
 * user's opaque account id so plugin + web activity can merge without sending
 * email or name.
 *
 * Delivery: events are stamped with super properties and an ISO-8601 UTC
 * timestamp at capture time, so nothing is lost to timing — unsent events are
 * checkpointed atomically to disk, including the in-flight batch, and delivered
 * with stable insert ids and original timestamps.
 *
 * Opt-out: UACPSettings::bEnableAnalytics gates every capture and clears
 * queued/persisted events immediately. The launch relay is metadata-only;
 * content-bearing AI fields are never emitted.
 */
class NEOSTACKAI_API FNeoTelemetry
{
public:
	static FNeoTelemetry& Get();

	// Module startup (after the auth manager initializes — we bind its
	// OnStateChanged for $identify) / module shutdown.
	void Initialize();
	void Shutdown();

	/** Queue an event. Thread-safe. Properties may be null. */
	void Capture(const FString& EventName, TSharedPtr<FJsonObject> Properties = nullptr);

	// Shared event shapes used by multiple call sites.
	void CaptureToolExecution(const FString& ToolName, bool bSuccess, double DurationMs, const FString& ErrorMessage = FString());
	void CaptureAgentSelected(const FString& AgentName, const FString& ChatSessionId = FString());
	void CaptureLuaError(const FString& BindingName, const FString& ErrorMessage);

	/** AI-content telemetry is disabled. Always returns false. */
	bool IsAIContentEnabled() const;

	/** Apply analytics/content setting changes immediately. Turning product
	 *  analytics off clears queued and persisted telemetry in the same turn. */
	void RefreshPrivacySettings();

	/** Pure URL policy used by startup and automation tests: HTTPS everywhere;
	 *  plain HTTP is accepted only for loopback development endpoints. */
	static bool IsSafeEndpointUrl(const FString& Url);

	/** Replace /Game/, /Engine/, /Script/ asset paths and OS paths in error
	 *  text with "<path>" so project structure never leaves the machine. */
	static FString ScrubPaths(const FString& Text);

	/** Stable anonymous install id (shared with the crash reporter). */
	FString GetInstallId();

	/** Per-editor-run session id (stamped on every event). */
	const FString& GetSessionId() const { return SessionId; }

	/** The module registers a probe answering "is the chat panel the
	 *  foreground tab right now" so foreground time can be accumulated
	 *  without the telemetry core knowing about Slate. Pass nullptr to clear. */
	void SetChatPanelForegroundProbe(TFunction<bool()> Probe);

	/** Record that a restart-required change happened (e.g. an integration
	 *  toggle). The next editor launch correlates it into an
	 *  editor_restarted_after_change event ("did they actually restart, and
	 *  how long did it take"). */
	static void NoteRestartRequiredChange(const FString& What);

	/** Withdraw a change recorded by NoteRestartRequiredChange (the user reverted
	 *  it before restarting). Deletes the marker once no changes remain, so the
	 *  next launch does not report a restart that resolved nothing. */
	static void ClearRestartRequiredChange(const FString& What);

private:
	FNeoTelemetry() = default;

	bool IsEnabled() const;
	TSharedRef<FJsonObject> BuildSuperProperties() const;
	void EnqueueStamped(const FString& EventName, TSharedPtr<FJsonObject> Properties, const FString& DistinctId, const FString& TimestampIso);
	bool OnFlushTick(float DeltaTime);
	bool OnFocusTick(float DeltaTime);
	void Flush();
	void HandleAuthStateChanged();
	void LoadPendingFromDisk();
	void SavePendingToDisk();
	void CaptureRestartCorrelation();
	void StartCaptureSession();
	void StopCaptureSession(bool bDiscard);
	void PersistIfDirty();
	FString ResolveEndpointUrl() const;

	struct FQueuedEvent
	{
		FString EventName;
		TSharedPtr<FJsonObject> Properties; // super props already merged
		FString DistinctId;
		FString OrganizationId;
		FString TimestampIso;
		FString InsertId;
	};
	static int32 EstimateQueuedEventBytes(const FQueuedEvent& Event);

	FCriticalSection QueueLock;
	FCriticalSection PersistenceLock;
	TArray<FQueuedEvent> Queue;
	TArray<FQueuedEvent> InFlightBatch;
	bool bFlushInFlight = false;
	bool bAuthWarmInFlight = false;
	int32 ConsecutiveFlushFailures = 0;
	int32 FlushTicksToSkip = 0; // backoff after failed flushes
	bool bPersistenceDirty = false;
	int32 CurrentMaxRequestBytes = 512 * 1024;

	FString CachedInstallId;
	bool bInstallIdCreatedThisRun = false;
	FString CurrentDistinctId; // install id, or NeoStack user id after $identify
	FString IdentifiedUserId;
	FString SessionId;
	FString EndpointUrl;
	double SessionStartSeconds = 0.0;
	uint8 LastAuthStatus = 0; // ENeoStackAuthStatus as uint8 (SignedOut)

	// Foreground accumulation, sampled at FocusSampleSeconds resolution.
	TFunction<bool()> ChatPanelForegroundProbe;
	double ChatForegroundSeconds = 0.0;
	double EditorActiveSeconds = 0.0;
	double HeartbeatElapsedSeconds = 0.0;
	double HeartbeatEditorActiveSeconds = 0.0;
	double HeartbeatChatForegroundSeconds = 0.0;

	FTSTicker::FDelegateHandle FlushTickerHandle;
	FTSTicker::FDelegateHandle FocusTickerHandle;
	FDelegateHandle AuthChangedHandle;
	bool bInitialized = false;
	/** True while this editor run is accepting telemetry. Settings UObjects
	 *  are not read during module shutdown. */
	bool bHadActiveSession = false;

	static constexpr float FlushIntervalSeconds = 30.0f;
	static constexpr float FocusSampleSeconds = 5.0f;
	static constexpr float EngagementHeartbeatSeconds = 60.0f;
	/** Relay accepts 500 events per request. */
	static constexpr int32 MaxEventsPerRequest = 500;
	static constexpr int32 MaxQueuedEvents = 2000;
	static constexpr int32 DefaultMaxRequestBytes = 512 * 1024;
	static constexpr int32 MinRequestBytes = 32 * 1024;
	/** Cap backoff at 20 skipped ticks (~10 min at 30s per tick). */
	static constexpr int32 MaxBackoffTicks = 20;
};
