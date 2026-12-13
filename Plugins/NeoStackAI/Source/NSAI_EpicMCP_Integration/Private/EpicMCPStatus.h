// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Coexistence report between NeoStack's MCP server and Epic's ModelContextProtocol server.

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace NSAIEpicMCPStatus
{
	/** Full status object; every key in DocumentedKeys() is always present. */
	TSharedRef<FJsonObject> Build();

	/**
	 * Build with explicit ports (tests). EpicPort is the port Epic resolved (running port when the
	 * server runs, otherwise the configured/command-line port); NeoStackPort is FMCPServer's port.
	 */
	TSharedRef<FJsonObject> BuildWithPorts(int32 EpicPort, int32 NeoStackPort);

	/** Keys the docs promise; the native test asserts each one exists. */
	const TArray<FString>& DocumentedKeys();

	/** Epic's resolved port: running server port, else UE::ModelContextProtocol::GetServerPortNumber(). */
	int32 ResolveEpicPort();
	/** NeoStack's port: running FMCPServer port, else the configured ACP setting. */
	int32 ResolveNeoStackPort();
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
