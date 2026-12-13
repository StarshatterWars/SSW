// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "MCPGuidedCheck.h"

/** The transport that admitted the call; this does not identify a particular app. */
enum class EMCPToolUseTransport : uint8 { Unattributed, LegacySSE, StreamableHTTP, StatelessHTTP };

/** Bounded request-time facts. ClientInfo is reported by the MCP peer, never OS-attested.
 *  Legacy/stateless calls remain explicitly unattributed until a supported identity protocol exists. */
struct FMCPToolUseContext
{
	EMCPToolUseTransport Transport = EMCPToolUseTransport::Unattributed;
	FString SessionId;
	FString ClientName;
	FString ClientVersion;
	bool bClientInfoReported = false;
	FGuid BridgeConnectionNonce;
	FString ReportedClientName, ReportedClientVersion;
	NeoStackGuidedCheck::EClientFamily ReportedFamily = NeoStackGuidedCheck::EClientFamily::Unknown;
	bool bBridgeContextReported = false;
	bool bGuidedCheckNegotiated = false;
};

/** Successful execution in this editor, not delivery/display by an external client.
 *  Value-only: no credentials, request arguments, JSON-RPC ID, tool output, images or UObject owners.
 *  Missing editor facts or unattributed context must never be treated as project/app verification.
 *  Sequences are game-thread admission/completion order within ServerGeneration; not tool start time.
 *  Consumers that retain an observation must copy it and own their own bounded retention policy. */
struct FMCPToolUseObservation
{
	FGuid RequestId;
	FGuid ServerGeneration;
	FGuid EditorInstanceId;
	FString CanonicalProject;
	FString ToolName;
	FMCPToolUseContext Context;
	uint64 AdmissionSequence = 0;
	uint64 CompletionSequence = 0;
	bool bNegotiatedTask = false;
	TSharedPtr<const NeoStackGuidedCheck::FProof> GuidedProof;
};
