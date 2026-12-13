// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace UE::NeoStack::MCP
{
	inline constexpr TCHAR ModernProtocolVersion[] = TEXT("2026-07-28");
	inline constexpr TCHAR DefaultLegacyProtocolVersion[] = TEXT("2025-11-25");
	inline constexpr TCHAR ProtocolVersionMetaKey[] = TEXT("io.modelcontextprotocol/protocolVersion");
	inline constexpr TCHAR ClientCapabilitiesMetaKey[] = TEXT("io.modelcontextprotocol/clientCapabilities");
	inline constexpr TCHAR ServerInfoMetaKey[] = TEXT("io.modelcontextprotocol/serverInfo");
	inline constexpr TCHAR TasksExtensionId[] = TEXT("io.modelcontextprotocol/tasks");

	struct FModernValidationResult
	{
		bool bIsModern = false;
		bool bIsValid = true;
		int32 ErrorCode = 0;
		FString ErrorMessage;
		TSharedPtr<FJsonObject> ErrorData;
	};

	bool IsLegacyProtocolVersion(const FString& Version);
	bool HasModernProtocolClaim(const TSharedPtr<FJsonObject>& Request);
	bool HasTasksCapability(const TSharedPtr<FJsonObject>& Request);
	FModernValidationResult ValidateModernRequest(
		const TSharedPtr<FJsonObject>& Request,
		const FString& ProtocolHeader,
		const FString& MethodHeader,
		const FString& NameHeader);

	TSharedPtr<FJsonObject> MakeServerInfo(const FString& Name, const FString& Version);
	void AddModernResultFields(
		const TSharedPtr<FJsonObject>& Result,
		const FString& ServerName,
		const FString& ServerVersion,
		bool bCacheable = false,
		int32 TtlMs = 0);
}
