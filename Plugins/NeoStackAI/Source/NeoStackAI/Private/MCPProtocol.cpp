// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MCPProtocol.h"

namespace UE::NeoStack::MCP
{
	namespace
	{
		TSharedPtr<FJsonObject> GetParams(const TSharedPtr<FJsonObject>& Request)
		{
			return Request.IsValid() && Request->HasTypedField<EJson::Object>(TEXT("params"))
				? Request->GetObjectField(TEXT("params"))
				: nullptr;
		}

		TSharedPtr<FJsonObject> GetMeta(const TSharedPtr<FJsonObject>& Request)
		{
			const TSharedPtr<FJsonObject> Params = GetParams(Request);
			return Params.IsValid() && Params->HasTypedField<EJson::Object>(TEXT("_meta"))
				? Params->GetObjectField(TEXT("_meta"))
				: nullptr;
		}

		FModernValidationResult Invalid(int32 Code, const FString& Message)
		{
			FModernValidationResult Result;
			Result.bIsModern = true;
			Result.bIsValid = false;
			Result.ErrorCode = Code;
			Result.ErrorMessage = Message;
			return Result;
		}
	}

	bool IsLegacyProtocolVersion(const FString& Version)
	{
		return Version == TEXT("2025-03-26")
			|| Version == TEXT("2025-06-18")
			|| Version == TEXT("2025-11-25")
			|| Version == TEXT("2024-11-05")
			|| Version == TEXT("2024-10-07");
	}

	bool HasModernProtocolClaim(const TSharedPtr<FJsonObject>& Request)
	{
		const TSharedPtr<FJsonObject> Meta = GetMeta(Request);
		return Meta.IsValid() && Meta->HasField(ProtocolVersionMetaKey);
	}

	bool HasTasksCapability(const TSharedPtr<FJsonObject>& Request)
	{
		const TSharedPtr<FJsonObject> Meta = GetMeta(Request);
		if (!Meta.IsValid() || !Meta->HasTypedField<EJson::Object>(ClientCapabilitiesMetaKey))
		{
			return false;
		}

		const TSharedPtr<FJsonObject> ClientCapabilities = Meta->GetObjectField(ClientCapabilitiesMetaKey);
		if (!ClientCapabilities->HasTypedField<EJson::Object>(TEXT("extensions")))
		{
			return false;
		}

		const TSharedPtr<FJsonObject> Extensions = ClientCapabilities->GetObjectField(TEXT("extensions"));
		return Extensions->HasTypedField<EJson::Object>(TasksExtensionId);
	}

	FModernValidationResult ValidateModernRequest(
		const TSharedPtr<FJsonObject>& Request,
		const FString& ProtocolHeader,
		const FString& MethodHeader,
		const FString& NameHeader)
	{
		const bool bHasBodyClaim = HasModernProtocolClaim(Request);
		const bool bHeaderClaimsModern = ProtocolHeader == ModernProtocolVersion;

		FModernValidationResult Result;
		Result.bIsModern = bHasBodyClaim || bHeaderClaimsModern;
		if (!Result.bIsModern)
		{
			return Result;
		}

		FString JsonRpc;
		FString Method;
		if (!Request.IsValid()
			|| !Request->TryGetStringField(TEXT("jsonrpc"), JsonRpc)
			|| JsonRpc != TEXT("2.0")
			|| !Request->TryGetStringField(TEXT("method"), Method))
		{
			return Invalid(-32600, TEXT("Invalid Request"));
		}

		const TSharedPtr<FJsonObject> Meta = GetMeta(Request);
		FString BodyVersion;
		if (!Meta.IsValid() || !Meta->TryGetStringField(ProtocolVersionMetaKey, BodyVersion))
		{
			return Invalid(-32602, TEXT("Modern requests must include the protocol version in params._meta"));
		}

		if (BodyVersion != ModernProtocolVersion)
		{
			FModernValidationResult InvalidVersion = Invalid(
				-32022,
				FString::Printf(TEXT("Unsupported protocol version: %s"), *BodyVersion));
			InvalidVersion.ErrorData = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> Supported;
			Supported.Add(MakeShared<FJsonValueString>(ModernProtocolVersion));
			InvalidVersion.ErrorData->SetArrayField(TEXT("supported"), Supported);
			InvalidVersion.ErrorData->SetStringField(TEXT("requested"), BodyVersion);
			return InvalidVersion;
		}

		if (!ProtocolHeader.IsEmpty() && ProtocolHeader != BodyVersion)
		{
			return Invalid(-32020, TEXT("MCP-Protocol-Version header does not match the request metadata"));
		}

		if (!Meta->HasTypedField<EJson::Object>(ClientCapabilitiesMetaKey))
		{
			return Invalid(-32602, TEXT("Modern requests must include client capabilities in params._meta"));
		}

		if (MethodHeader.IsEmpty() || MethodHeader != Method)
		{
			return Invalid(-32020, TEXT("Mcp-Method header is missing or does not match the JSON-RPC method"));
		}

		FString ExpectedName;
		const TSharedPtr<FJsonObject> Params = GetParams(Request);
		if (Method == TEXT("tools/call") && Params.IsValid())
		{
			Params->TryGetStringField(TEXT("name"), ExpectedName);
		}
		else if (Method == TEXT("prompts/get") && Params.IsValid())
		{
			Params->TryGetStringField(TEXT("name"), ExpectedName);
		}
		else if (Method == TEXT("resources/read") && Params.IsValid())
		{
			Params->TryGetStringField(TEXT("uri"), ExpectedName);
		}

		if (!ExpectedName.IsEmpty() && (NameHeader.IsEmpty() || NameHeader != ExpectedName))
		{
			return Invalid(-32020, TEXT("Mcp-Name header is missing or does not match the request parameters"));
		}

		return Result;
	}

	TSharedPtr<FJsonObject> MakeServerInfo(const FString& Name, const FString& Version)
	{
		TSharedPtr<FJsonObject> ServerInfo = MakeShared<FJsonObject>();
		ServerInfo->SetStringField(TEXT("name"), Name);
		ServerInfo->SetStringField(TEXT("version"), Version);
		return ServerInfo;
	}

	void AddModernResultFields(
		const TSharedPtr<FJsonObject>& Result,
		const FString& ServerName,
		const FString& ServerVersion,
		bool bCacheable,
		int32 TtlMs)
	{
		if (!Result.IsValid())
		{
			return;
		}

		if (!Result->HasField(TEXT("resultType")))
		{
			Result->SetStringField(TEXT("resultType"), TEXT("complete"));
		}

		TSharedPtr<FJsonObject> Meta = Result->HasTypedField<EJson::Object>(TEXT("_meta"))
			? Result->GetObjectField(TEXT("_meta"))
			: MakeShared<FJsonObject>();
		Meta->SetObjectField(ServerInfoMetaKey, MakeServerInfo(ServerName, ServerVersion));
		Result->SetObjectField(TEXT("_meta"), Meta);

		if (bCacheable)
		{
			Result->SetNumberField(TEXT("ttlMs"), TtlMs);
			Result->SetStringField(TEXT("cacheScope"), TEXT("private"));
		}
	}
}
