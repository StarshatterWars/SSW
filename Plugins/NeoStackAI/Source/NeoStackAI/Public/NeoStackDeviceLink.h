// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"

// Device presence + web-initiated session pickup (the plugin conforms to the
// shared cloud schema).
//
// Presence is the gateway device WebSocket (owned by FNeoGatewayClient;
// assignments arrive there and the session mirror consumes them). This link
// owns the stable device identity and the REST announce that names the
// device and publishes its agent manifest into "Run on" pickers.
class NEOSTACKAI_API FNeoStackDeviceLink
{
public:
	static FNeoStackDeviceLink& Get();

	// Start the announce ticker (no-op until the auth manager reports
	// SignedIn). Idempotent. Game thread.
	void Initialize();
	void Shutdown();
	// Sign-out hook. Liveness is the device socket (FNeoGatewayClient closes
	// it on sign-out), so there is no goodbye to send anymore.
	void Disconnect();

	// Stable per-project device id (GUID persisted in the user settings
	// directory under a hash of the .uproject path). Two editors on the same
	// machine therefore have separate assignment inboxes.
	const FString& GetDeviceId();
	// Device ids this install used before ids became per-project (the older
	// `device-id-nsai` file). Sent with workspace registration so
	// the gateway can hand this project's chats from the retired id to the
	// current one. Empty once nothing is left to adopt or on fresh installs.
	TArray<FString> GetLegacyDeviceIds();
	// Per-editor-process connection id. Unlike DeviceId this rotates on every
	// launch so stale remote commands cannot replay after a restart.
	const FString& GetConnectionId();

	// Record an agent's last-known config options (the session-state
	// configOptions JSON array) and re-announce when they changed. This is
	// what lets a remote draft targeting this editor advertise THIS
	// machine's models. Persisted so a fresh editor announces last-known
	// options before any session has run.
	void UpdateAgentOptions(const FString& AgentId, const FString& OptionsJson);

private:
	FNeoStackDeviceLink() = default;

	FString DeviceId;
	TArray<FString> LegacyDeviceIds;
	bool bLegacyDeviceIdsLoaded = false;
	FString ConnectionId;
	FTSTicker::FDelegateHandle HeartbeatTicker;
	FDelegateHandle AuthChangedHandle;
	double LastHeartbeatAt = 0.0;
	double LastAnnounceAt = 0.0;
	FString LastPublishedAgentManifest;

	/** productAgentId → configOptions JSON array (session-state shape). */
	TMap<FString, FString> AgentOptionsById;
	bool bAgentOptionsLoaded = false;

	void LoadAgentOptions();
	void SaveAgentOptions() const;
	static FString AgentOptionsFilePath();

	void OnAuthChanged();
	void MaybeHeartbeat(bool bForce);
};
