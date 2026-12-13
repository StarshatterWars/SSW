// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoStackDeviceLink.h"

#include "ACPAgentManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "NeoStackSessionMirror.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	// The device socket carries liveness; this ticker only re-announces when
	// the agent manifest changes.
	constexpr double HeartbeatSeconds = 15.0;
	constexpr float TickSeconds = 15.0f;

	FString ProjectIdentityHash()
	{
		FString ProjectPath = FPaths::GetProjectFilePath();
		if (!ProjectPath.IsEmpty())
		{
			ProjectPath = FPaths::ConvertRelativePathToFull(ProjectPath);
			FPaths::NormalizeFilename(ProjectPath);
		}
		else
		{
			ProjectPath = FApp::GetProjectName();
		}
#if PLATFORM_WINDOWS
		// The Windows filesystem is case-insensitive; spelling changes must not
		// mint a second cloud device for the same editor project.
		ProjectPath.ToLowerInline();
#endif
		return FMD5::HashAnsiString(*ProjectPath);
	}

	TArray<FString> BuildAgentIds(FString& OutJoined)
	{
		TArray<FString> Ids;
		TSet<FString> SeenIds;
		FACPAgentManager& Manager = FACPAgentManager::Get();
		for (const FString& Name : Manager.GetAvailableAgentNames())
		{
			if (Manager.IsChatGatewayAgent(Name))
			{
				continue;
			}
			const FString Id = FNeoStackSessionMirror::ProductAgentIdFor(Name);
			if (Id.IsEmpty() || SeenIds.Contains(Id))
			{
				continue;
			}
			SeenIds.Add(Id);
			Ids.Add(Id);
		}
		OutJoined = FString::Join(Ids, TEXT(","));
		return Ids;
	}
}

FNeoStackDeviceLink& FNeoStackDeviceLink::Get()
{
	static FNeoStackDeviceLink Instance;
	return Instance;
}

const FString& FNeoStackDeviceLink::GetDeviceId()
{
	if (!DeviceId.IsEmpty())
	{
		return DeviceId;
	}
	// One user can keep several editors open. A per-install id makes them all
	// race for one DeviceDO assignment; keying the persisted GUID by a hash of
	// the .uproject path gives every open project its own inbox without leaking
	// the local path into filenames or the gateway.
	const FString Path = FPaths::Combine(
		FPlatformProcess::UserSettingsDir(),
		TEXT("NeoStack"),
		FString::Printf(TEXT("device-id-nsai-%s"), *ProjectIdentityHash()));
	FString Stored;
	if (FFileHelper::LoadFileToString(Stored, *Path))
	{
		Stored.TrimStartAndEndInline();
	}
	if (Stored.IsEmpty())
	{
		Stored = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
		FFileHelper::SaveStringToFile(Stored, *Path);
	}
	DeviceId = Stored;
	return DeviceId;
}

TArray<FString> FNeoStackDeviceLink::GetLegacyDeviceIds()
{
	if (bLegacyDeviceIdsLoaded)
	{
		return LegacyDeviceIds;
	}
	bLegacyDeviceIdsLoaded = true;
	// The older layout kept ONE id per install. It is left in place (an
	// older plugin build on another project of this machine may still use
	// it); the gateway's adoption is idempotent and scoped to this workspace.
	const FString LegacyPath = FPaths::Combine(
		FPlatformProcess::UserSettingsDir(), TEXT("NeoStack"), TEXT("device-id-nsai"));
	FString Stored;
	if (FFileHelper::LoadFileToString(Stored, *LegacyPath))
	{
		Stored.TrimStartAndEndInline();
		if (!Stored.IsEmpty() && Stored != GetDeviceId())
		{
			LegacyDeviceIds.Add(Stored);
		}
	}
	return LegacyDeviceIds;
}

const FString& FNeoStackDeviceLink::GetConnectionId()
{
	if (ConnectionId.IsEmpty())
	{
		ConnectionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphensLower);
	}
	return ConnectionId;
}

void FNeoStackDeviceLink::Initialize()
{
	check(IsInGameThread());
	if (HeartbeatTicker.IsValid())
	{
		return;
	}
	HeartbeatTicker = FTSTicker::GetCoreTicker().AddTicker(TEXT("NeoStackDeviceHeartbeat"), TickSeconds,
		[this](float)
		{
			MaybeHeartbeat(/*bForce*/ false);
			return true;
		});
	AuthChangedHandle = FNeoStackAIModule::GetAuthManager().OnStateChanged.AddLambda([this]()
	{
		OnAuthChanged();
	});
	OnAuthChanged();
}

void FNeoStackDeviceLink::Shutdown()
{
	Disconnect();
	if (HeartbeatTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(HeartbeatTicker);
		HeartbeatTicker.Reset();
	}
	if (AuthChangedHandle.IsValid())
	{
		FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(AuthChangedHandle);
		AuthChangedHandle.Reset();
	}
}

void FNeoStackDeviceLink::OnAuthChanged()
{
	if (FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn)
	{
		MaybeHeartbeat(/*bForce*/ true);
	}
}

void FNeoStackDeviceLink::MaybeHeartbeat(bool bForce)
{
	FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
	if (Auth.GetState().Status != ENeoStackAuthStatus::SignedIn)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (!bForce && LastHeartbeatAt != 0.0 && Now - LastHeartbeatAt < HeartbeatSeconds)
	{
		return;
	}
	LastHeartbeatAt = Now;

	// Auto-pong keeps the socket alive without waking the Durable Object, so it
	// cannot refresh the durable lastSeenAt lease. Re-announce changed identity
	// immediately and unchanged identity every 30s (never more often).
	LoadAgentOptions();
	FString Joined;
	const TArray<FString> AgentIds = BuildAgentIds(Joined);
	for (const auto& Pair : AgentOptionsById)
	{
		// Cheap fingerprint: id + payload length + a rolling hash beats
		// serializing the whole map into the comparison string.
		Joined += FString::Printf(TEXT("|%s:%u"), *Pair.Key, GetTypeHash(Pair.Value));
	}
	const bool bManifestChanged = Joined != LastPublishedAgentManifest;
	if (!bForce && !bManifestChanged && LastAnnounceAt != 0.0 && Now - LastAnnounceAt < 30.0)
	{
		return;
	}
	LastPublishedAgentManifest = Joined;
	LastAnnounceAt = Now;
	FNeoGatewayClient::Get().AnnounceDevice(
		FString::Printf(TEXT("%s · %s (Unreal Editor)"),
			FPlatformProcess::ComputerName(), FApp::GetProjectName()),
		AgentIds, AgentOptionsById);
	// Same cadence as the announce (sign-in, org switch, manifest change):
	// the workspace row must live in the active org for project linking, and
	// an org switch moves it.
	FNeoGatewayClient::Get().RegisterWorkspace();
}

void FNeoStackDeviceLink::Disconnect()
{
	check(IsInGameThread());
	// Liveness is the device socket — FNeoGatewayClient closes it on
	// sign-out/shutdown, and crashes are covered by the server's lease
	// reaper. Nothing to send.
}

FString FNeoStackDeviceLink::AgentOptionsFilePath()
{
	return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStack"),
		TEXT("agent-options-nsai.json"));
}

void FNeoStackDeviceLink::LoadAgentOptions()
{
	if (bAgentOptionsLoaded)
	{
		return;
	}
	bAgentOptionsLoaded = true;
	FString Stored;
	if (!FFileHelper::LoadFileToString(Stored, *AgentOptionsFilePath()))
	{
		return;
	}
	TSharedPtr<FJsonObject> Parsed;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Stored);
	if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
	{
		return;
	}
	for (const auto& Pair : Parsed->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Options = nullptr;
		if (Parsed->TryGetArrayField(Pair.Key, Options))
		{
			FString OptionsJson;
			const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
				TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&OptionsJson);
			FJsonSerializer::Serialize(*Options, Writer);
			// UE 5.8 keys FJsonObject::Values by UE::FSharedString, not FString
			// — go through TCHAR* so this builds on 5.5–5.8 alike.
			AgentOptionsById.Add(FString(*Pair.Key), OptionsJson);
		}
	}
}

void FNeoStackDeviceLink::SaveAgentOptions() const
{
	// {agentId: [options…]} — parse each cached array back so the file is
	// one well-formed object rather than string-embedded JSON.
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	for (const auto& Pair : AgentOptionsById)
	{
		TArray<TSharedPtr<FJsonValue>> Options;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Pair.Value);
		if (FJsonSerializer::Deserialize(Reader, Options))
		{
			Root->SetArrayField(Pair.Key, Options);
		}
	}
	FString Serialized;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Serialized);
	FJsonSerializer::Serialize(Root, Writer);
	FFileHelper::SaveStringToFile(Serialized, *AgentOptionsFilePath());
}

void FNeoStackDeviceLink::UpdateAgentOptions(const FString& AgentId, const FString& OptionsJson)
{
	if (AgentId.IsEmpty() || OptionsJson.IsEmpty())
	{
		return;
	}
	LoadAgentOptions();
	if (const FString* Existing = AgentOptionsById.Find(AgentId))
	{
		if (*Existing == OptionsJson)
		{
			return;
		}
	}
	AgentOptionsById.Add(AgentId, OptionsJson);
	SaveAgentOptions();
	// The manifest fingerprint covers options, so the next beat re-announces;
	// force it now so the catalog is fresh while the session is still alive.
	MaybeHeartbeat(/*bForce*/ true);
}
