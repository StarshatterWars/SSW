// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "AgentRuntime/RuntimeHostClient.h"

/**
 * Discovery of the detached agent runtime daemon (neostack-agent-hostd
 * --listen): its manifest under the shared state root, the identity of the
 * binary the plugin ships, and the detached spawn that starts one.
 */
namespace NeoStackDaemon
{
/** `<state-root>/daemon.json`, published only by the daemon holding `daemon.lock`. */
struct FManifest
{
	int32 SchemaVersion = 0;
	uint32 Pid = 0;
	int32 Port = 0;
	/** Loopback HTTP port of the local chat page, 0 until the daemon serves one. */
	int32 PagePort = 0;
	FString Token;
	/** `sha256:<hex>` of the daemon's executable. */
	FString HostdVersion;
	int32 ProtocolVersion = 0;
	uint64 StartedAtMs = 0;
	FString LogPath;

	bool IsUsable() const { return SchemaVersion >= 1 && Pid != 0 && Port > 0 && Port <= 65535 && !Token.IsEmpty(); }
	FRuntimeHostClient::FDaemonEndpoint Endpoint() const;
	/** "http://127.0.0.1:<pagePort>/" or "" when no page is published. */
	FString PageUrl() const;
	/** The same daemon instance as `Other` (pid reuse is ruled out by the start time). */
	bool SameInstance(const FManifest& Other) const { return Pid == Other.Pid && StartedAtMs == Other.StartedAtMs; }
};

FString ManifestPath(const FString& StateRoot);
/** False when the manifest is missing or unreadable; a torn file is logged and treated as absent. */
bool ReadManifest(const FString& StateRoot, FManifest& Out);
/** A manifest names a live daemon when its pid still runs. */
bool IsManifestLive(const FManifest& Manifest);

/**
 * Starts a daemon detached from this editor's lifetime and job, stdio to
 * nowhere (the daemon logs to a file). The handle is closed immediately;
 * only the pid is kept, for the start-up liveness check.
 */
bool SpawnDetached(const FString& Executable, const FString& Arguments, const FString& WorkingDirectory,
	uint32& OutPid, FString* OutError);

/** The identity (`sha256:<hex>`) recorded in `neostack-hostd.json` next to
 *  the bundled binary by the release pipeline; "" for a local build without one. */
FString ReadBundledIdentity(const FString& ExecutablePath);
}
