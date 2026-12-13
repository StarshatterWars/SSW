// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoTelemetry.h"
#include "BuildVariant.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "NeoStackDeviceLink.h"
#include "NeoGatewayClient.h"
#include "ACPSettings.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Interfaces/IPluginManager.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Misc/Guid.h"
#include "Misc/EngineVersion.h"
#include "Misc/ScopeLock.h"
#include "Framework/Application/SlateApplication.h"

namespace NeoTelemetryPrivate
{
	FString TelemetryDir()
	{
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), TEXT("NeoStackAI"));
	}

	// Same file name earlier releases used so existing installs keep their
	// distinct id across upgrades instead of appearing as brand-new installs.
	FString InstallIdFilePath()
	{
		return FPaths::Combine(TelemetryDir(), TEXT("analytics_id.txt"));
	}

	FString PendingEventsFilePath()
	{
		return FPaths::Combine(TelemetryDir(), TEXT("telemetry-pending.ndjson"));
	}

	FString RestartMarkerFilePath()
	{
		return FPaths::Combine(TelemetryDir(), TEXT("restart-marker.json"));
	}

	FString PendingEventsTempFilePath()
	{
		return PendingEventsFilePath() + TEXT(".tmp");
	}

	FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	TSharedPtr<FJsonObject> ParseJson(const FString& Text)
	{
		TSharedPtr<FJsonObject> Object;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
		if (FJsonSerializer::Deserialize(Reader, Object))
		{
			return Object;
		}
		return nullptr;
	}
}

FNeoTelemetry& FNeoTelemetry::Get()
{
	static FNeoTelemetry Instance;
	return Instance;
}

bool FNeoTelemetry::IsEnabled() const
{
	const UACPSettings* Settings = UACPSettings::Get();
	return Settings ? Settings->bEnableAnalytics : true;
}

bool FNeoTelemetry::IsAIContentEnabled() const
{
	// AI-content telemetry is disabled regardless of the retained config value.
	return false;
}

bool FNeoTelemetry::IsSafeEndpointUrl(const FString& Url)
{
	FString Normalized = Url.TrimStartAndEnd();
	if (Normalized.StartsWith(TEXT("https://"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	if (!Normalized.StartsWith(TEXT("http://"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	const FString AuthorityAndPath = Normalized.RightChop(7);
	const int32 SlashIndex = AuthorityAndPath.Find(TEXT("/"));
	const FString Authority = SlashIndex == INDEX_NONE
		? AuthorityAndPath
		: AuthorityAndPath.Left(SlashIndex);
	if (Authority.Equals(TEXT("[::1]"), ESearchCase::IgnoreCase) ||
		Authority.StartsWith(TEXT("[::1]:"), ESearchCase::IgnoreCase))
	{
		return true;
	}
	const FString Host = Authority.Contains(TEXT(":"))
		? Authority.Left(Authority.Find(TEXT(":")))
		: Authority;
	return Host.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) ||
		Host == TEXT("127.0.0.1") || Host == TEXT("[::1]");
}

FString FNeoTelemetry::ResolveEndpointUrl() const
{
	FString Url = FPlatformMisc::GetEnvironmentVariable(TEXT("NEOSTACK_TELEMETRY_URL"));
	Url.TrimStartAndEndInline();
	if (Url.IsEmpty())
	{
		if (const UACPSettings* Settings = UACPSettings::Get())
		{
			Url = Settings->TelemetryEndpointUrl.TrimStartAndEnd();
		}
	}
	if (Url.IsEmpty())
	{
		Url = FNeoGatewayClient::GatewayUrl();
		Url.RemoveFromEnd(TEXT("/"));
		Url += TEXT("/telemetry/v1/capture");
	}
	return IsSafeEndpointUrl(Url) ? Url : FString();
}

FString FNeoTelemetry::GetInstallId()
{
	using namespace NeoTelemetryPrivate;
	if (!CachedInstallId.IsEmpty())
	{
		return CachedInstallId;
	}
	FString Loaded;
	if (FFileHelper::LoadFileToString(Loaded, *InstallIdFilePath()))
	{
		Loaded.TrimStartAndEndInline();
	}
	if (Loaded.IsEmpty())
	{
		Loaded = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
		if (FFileHelper::SaveStringToFile(Loaded, *InstallIdFilePath()))
		{
			bInstallIdCreatedThisRun = true;
		}
		else
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: failed to persist install id (events stay per-run anonymous)"));
		}
	}
	CachedInstallId = Loaded;
	return CachedInstallId;
}

FString FNeoTelemetry::ScrubPaths(const FString& Text)
{
	FString Result = Text;

	auto ScrubPrefix = [&Result](const TCHAR* Prefix)
	{
		const int32 PrefixLen = FCString::Strlen(Prefix);
		int32 Idx = 0;
		while ((Idx = Result.Find(Prefix, ESearchCase::IgnoreCase, ESearchDir::FromStart, Idx)) != INDEX_NONE)
		{
			int32 End = Idx + PrefixLen;
			while (End < Result.Len())
			{
				const TCHAR C = Result[End];
				if (C == TEXT(' ') || C == TEXT('"') || C == TEXT('\'') || C == TEXT(')') ||
					C == TEXT(',') || C == TEXT('\n') || C == TEXT('\r') || C == TEXT('\t'))
				{
					break;
				}
				End++;
			}
			Result = Result.Left(Idx) + TEXT("<path>") + Result.Mid(End);
			Idx += 6; // skip past "<path>"
		}
	};

	ScrubPrefix(TEXT("/Game/"));
	ScrubPrefix(TEXT("/Engine/"));
	ScrubPrefix(TEXT("/Script/"));
	ScrubPrefix(TEXT("/Users/"));
	ScrubPrefix(TEXT("/home/"));

	// Windows drive paths: X:\ or X:/
	for (int32 Idx = 0; Idx + 2 < Result.Len();)
	{
		const bool bDrive = FChar::IsAlpha(Result[Idx]) && Result[Idx + 1] == TEXT(':') &&
			(Result[Idx + 2] == TEXT('\\') || Result[Idx + 2] == TEXT('/'));
		const bool bTokenStart = Idx == 0 || !FChar::IsAlnum(Result[Idx - 1]);
		if (bDrive && bTokenStart)
		{
			int32 End = Idx + 3;
			while (End < Result.Len())
			{
				const TCHAR C = Result[End];
				if (C == TEXT(' ') || C == TEXT('"') || C == TEXT('\'') || C == TEXT(')') ||
					C == TEXT(',') || C == TEXT('\n') || C == TEXT('\r') || C == TEXT('\t'))
				{
					break;
				}
				End++;
			}
			Result = Result.Left(Idx) + TEXT("<path>") + Result.Mid(End);
			Idx += 6;
		}
		else
		{
			Idx++;
		}
	}
	return Result;
}

TSharedRef<FJsonObject> FNeoTelemetry::BuildSuperProperties() const
{
	TSharedRef<FJsonObject> Props = MakeShared<FJsonObject>();
	// $lib/$lib_version populate PostHog's Library column like an official SDK.
	Props->SetStringField(TEXT("$lib"), TEXT("neostack-unreal"));
	if (const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI")))
	{
		Props->SetStringField(TEXT("plugin_version"), Plugin->GetDescriptor().VersionName);
		Props->SetStringField(TEXT("$lib_version"), Plugin->GetDescriptor().VersionName);
	}
	Props->SetStringField(TEXT("engine_version"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
	Props->SetStringField(TEXT("os"), FPlatformProperties::IniPlatformName());
#if NEOSTACK_BUILD_VARIANT_BINARY
	Props->SetStringField(TEXT("build_variant"), TEXT("binary"));
#else
	Props->SetStringField(TEXT("build_variant"), TEXT("source"));
#endif
	Props->SetStringField(TEXT("session_id"), SessionId);
	Props->SetNumberField(TEXT("telemetry_schema_version"), 1);
	Props->SetStringField(TEXT("install_id"), CachedInstallId);
	Props->SetStringField(TEXT("device_id"), FNeoStackDeviceLink::Get().GetDeviceId());
	Props->SetStringField(TEXT("workspace_id"), FNeoGatewayClient::LocalWorkspaceId());
	const FString ActiveOrgId = FNeoStackAIModule::GetAuthManager().GetActiveOrgId();
	if (!ActiveOrgId.IsEmpty() && CurrentDistinctId != CachedInstallId)
	{
		Props->SetStringField(TEXT("organization_id"), ActiveOrgId);
		TSharedRef<FJsonObject> Groups = MakeShared<FJsonObject>();
		Groups->SetStringField(TEXT("organization"), ActiveOrgId);
		Props->SetObjectField(TEXT("$groups"), Groups);
	}
	return Props;
}

void FNeoTelemetry::Initialize()
{
	using namespace NeoTelemetryPrivate;
	if (bInitialized)
	{
		return;
	}
	bInitialized = true;

	IFileManager::Get().MakeDirectory(*TelemetryDir(), /*Tree*/ true);
	SessionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
	SessionStartSeconds = FPlatformTime::Seconds();
	CurrentDistinctId = GetInstallId();
	EndpointUrl = ResolveEndpointUrl();
	if (EndpointUrl.IsEmpty())
	{
		UE_LOG(LogNeoStackAI, Error, TEXT("[NSAI] Telemetry: unsafe relay URL; delivery disabled until configured with HTTPS (or loopback HTTP)"));
	}

	FNeoStackAuthManager& Auth = FNeoStackAIModule::GetAuthManager();
	LastAuthStatus = static_cast<uint8>(Auth.GetState().Status);
	AuthChangedHandle = Auth.OnStateChanged.AddRaw(this, &FNeoTelemetry::HandleAuthStateChanged);

	FlushTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FNeoTelemetry::OnFlushTick), FlushIntervalSeconds);
	FocusTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FNeoTelemetry::OnFocusTick), FocusSampleSeconds);

	RefreshPrivacySettings();
}

void FNeoTelemetry::StartCaptureSession()
{
	if (bHadActiveSession)
	{
		return;
	}
	bHadActiveSession = true;
	SessionId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
	SessionStartSeconds = FPlatformTime::Seconds();
	CurrentDistinctId = GetInstallId();
	IdentifiedUserId.Reset();
	ChatForegroundSeconds = 0.0;
	EditorActiveSeconds = 0.0;
	HeartbeatElapsedSeconds = 0.0;
	HeartbeatEditorActiveSeconds = 0.0;
	HeartbeatChatForegroundSeconds = 0.0;
	LoadPendingFromDisk();
	CaptureRestartCorrelation();
	if (bInstallIdCreatedThisRun)
	{
		Capture(TEXT("plugin_first_opened"));
		// Checkpoint immediately: this milestone must survive a crash during the
		// first editor session, not wait for the normal five-second persistence tick.
		SavePendingToDisk();
		bInstallIdCreatedThisRun = false;
	}
	Capture(TEXT("editor_session_started"));
	HandleAuthStateChanged();
}

void FNeoTelemetry::StopCaptureSession(bool bDiscard)
{
	using namespace NeoTelemetryPrivate;
	bHadActiveSession = false;
	if (bDiscard)
	{
		FScopeLock Lock(&QueueLock);
		Queue.Reset();
		InFlightBatch.Reset();
		bPersistenceDirty = false;
		IFileManager::Get().Delete(*PendingEventsFilePath(), false, true, true);
		IFileManager::Get().Delete(*PendingEventsTempFilePath(), false, true, true);
	}
}

void FNeoTelemetry::RefreshPrivacySettings()
{
	if (!bInitialized)
	{
		return;
	}
	if (IsEnabled())
	{
		StartCaptureSession();
	}
	else
	{
		StopCaptureSession(/*bDiscard*/ true);
	}
}

void FNeoTelemetry::Shutdown()
{
	if (!bInitialized)
	{
		return;
	}

	if (FlushTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FlushTickerHandle);
		FlushTickerHandle.Reset();
	}
	if (FocusTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(FocusTickerHandle);
		FocusTickerHandle.Reset();
	}
	if (AuthChangedHandle.IsValid())
	{
		FNeoStackAIModule::GetAuthManager().OnStateChanged.Remove(AuthChangedHandle);
		AuthChangedHandle.Reset();
	}
	ChatPanelForegroundProbe = nullptr;

	// No settings reads here (UObject config may be torn down) and no blocking
	// HTTP on editor exit: the session-end event is stamped now, persisted to
	// disk, and delivered on the next launch with this timestamp.
	if (bHadActiveSession)
	{
		TSharedRef<FJsonObject> Props = BuildSuperProperties();
		Props->SetNumberField(TEXT("session_duration_s"), FPlatformTime::Seconds() - SessionStartSeconds);
		Props->SetNumberField(TEXT("editor_active_s"), EditorActiveSeconds);
		Props->SetNumberField(TEXT("chat_panel_foreground_s"), ChatForegroundSeconds);
		EnqueueStamped(TEXT("editor_session_ended"), Props, CurrentDistinctId, FDateTime::UtcNow().ToIso8601());
		SavePendingToDisk();
	}

	bInitialized = false;
	bHadActiveSession = false;
}

void FNeoTelemetry::Capture(const FString& EventName, TSharedPtr<FJsonObject> Properties)
{
	if (!bInitialized || !bHadActiveSession || !IsEnabled())
	{
		return;
	}
	TSharedRef<FJsonObject> Merged = BuildSuperProperties();
	if (Properties.IsValid())
	{
		for (const auto& Pair : Properties->Values)
		{
			Merged->SetField(Pair.Key, Pair.Value);
		}
	}
	EnqueueStamped(EventName, Merged, CurrentDistinctId, FDateTime::UtcNow().ToIso8601());
}

void FNeoTelemetry::CaptureToolExecution(const FString& ToolName, bool bSuccess, double DurationMs, const FString& ErrorMessage)
{
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("tool"), ToolName);
	Props->SetBoolField(TEXT("success"), bSuccess);
	Props->SetNumberField(TEXT("duration_ms"), DurationMs);
	if (!bSuccess && !ErrorMessage.IsEmpty() && IsAIContentEnabled())
	{
		Props->SetStringField(TEXT("error"), ScrubPaths(ErrorMessage));
	}
	Capture(TEXT("tool_executed"), Props);
}

void FNeoTelemetry::CaptureAgentSelected(const FString& AgentName, const FString& ChatSessionId)
{
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("agent"), AgentName);
	if (!ChatSessionId.IsEmpty())
	{
		Props->SetStringField(TEXT("chat_session_id"), ChatSessionId);
	}
	Capture(TEXT("agent_selected"), Props);
}

void FNeoTelemetry::CaptureLuaError(const FString& BindingName, const FString& ErrorMessage)
{
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetStringField(TEXT("binding"), BindingName);
	Props->SetBoolField(TEXT("error_present"), !ErrorMessage.IsEmpty());
	if (IsAIContentEnabled())
	{
		Props->SetStringField(TEXT("error"), ScrubPaths(ErrorMessage));
	}
	Capture(TEXT("lua_error"), Props);
}

void FNeoTelemetry::SetChatPanelForegroundProbe(TFunction<bool()> Probe)
{
	ChatPanelForegroundProbe = MoveTemp(Probe);
}

void FNeoTelemetry::EnqueueStamped(const FString& EventName, TSharedPtr<FJsonObject> Properties, const FString& DistinctId, const FString& TimestampIso)
{
	FScopeLock Lock(&QueueLock);
	if (Queue.Num() >= MaxQueuedEvents)
	{
		// Sustained delivery failure: drop the oldest rather than grow forever.
		Queue.RemoveAt(0);
	}
	FQueuedEvent Event;
	Event.EventName = EventName;
	Event.Properties = Properties;
	Event.DistinctId = DistinctId;
	if (Event.Properties.IsValid())
	{
		Event.Properties->TryGetStringField(TEXT("organization_id"), Event.OrganizationId);
	}
	Event.TimestampIso = TimestampIso;
	Event.InsertId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
	if (Event.Properties.IsValid())
	{
		Event.Properties->SetStringField(TEXT("$insert_id"), Event.InsertId);
	}
	Queue.Add(MoveTemp(Event));
	bPersistenceDirty = true;
}

void FNeoTelemetry::HandleAuthStateChanged()
{
	const FNeoStackAuthState& State = FNeoStackAIModule::GetAuthManager().GetState();
	const uint8 NewStatus = static_cast<uint8>(State.Status);
	auto DiscardPendingIdentifiedEvents = [this](const FString& AllowedUserId)
	{
		const FString InstallId = GetInstallId();
		int32 Removed = 0;
		{
			FScopeLock Lock(&QueueLock);
			Removed += Queue.RemoveAll(
				[&InstallId, &AllowedUserId](const FQueuedEvent& Event)
				{
					return Event.DistinctId != InstallId && Event.DistinctId != AllowedUserId;
				});
			Removed += InFlightBatch.RemoveAll(
				[&InstallId, &AllowedUserId](const FQueuedEvent& Event)
				{
					return Event.DistinctId != InstallId && Event.DistinctId != AllowedUserId;
				});
			if (Removed > 0)
			{
				bPersistenceDirty = true;
			}
		}
		return Removed > 0;
	};

	if (State.Status == ENeoStackAuthStatus::SignedIn && !State.User.Id.IsEmpty() && State.User.Id != IdentifiedUserId)
	{
		const bool bDiscardedOtherAccounts = DiscardPendingIdentifiedEvents(State.User.Id);
		// Link the anonymous install to the NeoStack user. PostHog merges the
		// two persons; from here on events are keyed by the user id.
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetStringField(TEXT("$anon_distinct_id"), GetInstallId());
		TSharedPtr<FJsonObject> SetProps = MakeShared<FJsonObject>();
		const FString ActiveOrgId = FNeoStackAIModule::GetAuthManager().GetActiveOrgId();
		if (!ActiveOrgId.IsEmpty())
		{
			SetProps->SetStringField(TEXT("organization_id"), ActiveOrgId);
		}
		Props->SetObjectField(TEXT("$set"), SetProps);

		IdentifiedUserId = State.User.Id;
		CurrentDistinctId = State.User.Id;
		Capture(TEXT("$identify"), Props);
		Capture(TEXT("signed_in"));
		if (bDiscardedOtherAccounts)
		{
			SavePendingToDisk();
		}
	}
	else if (State.Status == ENeoStackAuthStatus::SignedOut &&
		LastAuthStatus == static_cast<uint8>(ENeoStackAuthStatus::SignedIn))
	{
		IdentifiedUserId.Reset();
		CurrentDistinctId = GetInstallId();
		DiscardPendingIdentifiedEvents(FString());
		// This event is deliberately anonymous: the credential that authorized
		// the previous user identity has already been cleared.
		Capture(TEXT("signed_out"));
		SavePendingToDisk();
	}
	else if (State.Status == ENeoStackAuthStatus::SignedOut &&
		LastAuthStatus == static_cast<uint8>(ENeoStackAuthStatus::SigningIn))
	{
		// SigningIn -> SignedOut without reaching SignedIn: failed or abandoned.
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetBoolField(TEXT("error_present"), !State.LastError.IsEmpty());
		if (!State.LastError.IsEmpty() && IsAIContentEnabled())
		{
			Props->SetStringField(TEXT("error"), ScrubPaths(State.LastError));
		}
		Capture(TEXT("sign_in_failed"), Props);
	}
	if (State.Status == ENeoStackAuthStatus::SignedOut && DiscardPendingIdentifiedEvents(FString()))
	{
		// Handles restored legacy/persisted user-id events when this launch has
		// no authenticated account. They cannot be delivered without a bearer.
		SavePendingToDisk();
	}

	LastAuthStatus = NewStatus;
}

bool FNeoTelemetry::OnFocusTick(float DeltaTime)
{
	RefreshPrivacySettings();
	if (!bHadActiveSession)
	{
		return true;
	}

	HeartbeatElapsedSeconds += FocusSampleSeconds;
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive())
	{
		EditorActiveSeconds += FocusSampleSeconds;
		HeartbeatEditorActiveSeconds += FocusSampleSeconds;
		if (ChatPanelForegroundProbe && ChatPanelForegroundProbe())
		{
			ChatForegroundSeconds += FocusSampleSeconds;
			HeartbeatChatForegroundSeconds += FocusSampleSeconds;
		}
	}
	if (HeartbeatElapsedSeconds >= EngagementHeartbeatSeconds)
	{
		TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
		Props->SetNumberField(TEXT("session_duration_s"), FPlatformTime::Seconds() - SessionStartSeconds);
		Props->SetNumberField(TEXT("interval_s"), HeartbeatElapsedSeconds);
		Props->SetNumberField(TEXT("editor_active_s"), HeartbeatEditorActiveSeconds);
		Props->SetNumberField(TEXT("chat_panel_foreground_s"), HeartbeatChatForegroundSeconds);
		Capture(TEXT("editor_session_heartbeat"), Props);
		HeartbeatElapsedSeconds = 0.0;
		HeartbeatEditorActiveSeconds = 0.0;
		HeartbeatChatForegroundSeconds = 0.0;
	}
	PersistIfDirty();
	return true; // keep ticking
}

bool FNeoTelemetry::OnFlushTick(float DeltaTime)
{
	PersistIfDirty();
	if (FlushTicksToSkip > 0)
	{
		FlushTicksToSkip--;
		return true;
	}
	Flush();
	return true;
}

int32 FNeoTelemetry::EstimateQueuedEventBytes(const FQueuedEvent& Event)
{
	using namespace NeoTelemetryPrivate;
	TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
	Item->SetStringField(TEXT("event"), Event.EventName);
	Item->SetStringField(TEXT("timestamp"), Event.TimestampIso);
	Item->SetStringField(TEXT("insertId"), Event.InsertId);
	Item->SetObjectField(TEXT("properties"), Event.Properties.IsValid() ? Event.Properties.ToSharedRef() : MakeShared<FJsonObject>());
	const FString Json = SerializeJson(Item);
	return FTCHARToUTF8(*Json).Length() + 2;
}

void FNeoTelemetry::Flush()
{
	using namespace NeoTelemetryPrivate;
	if (bFlushInFlight || !bHadActiveSession || EndpointUrl.IsEmpty())
	{
		return;
	}

	// Identified batches are accepted by the first-party gateway only with a
	// live Clerk bearer. Anonymous batches remain install-id only and need no
	// credential. Never forward a bearer to a custom relay override.
	FString FrontDistinctId;
	{
		FScopeLock Lock(&QueueLock);
		if (Queue.Num() > 0)
		{
			FrontDistinctId = Queue[0].DistinctId;
		}
	}
	const bool bIdentifiedBatch = !FrontDistinctId.IsEmpty() && FrontDistinctId != GetInstallId();
	FString GatewayBase = FNeoGatewayClient::GatewayUrl();
	GatewayBase.RemoveFromEnd(TEXT("/"));
	const bool bFirstPartyRelay = EndpointUrl.StartsWith(GatewayBase + TEXT("/"), ESearchCase::IgnoreCase);
	FString RelayBearer;
	if (bIdentifiedBatch)
	{
		if (!bFirstPartyRelay)
		{
			UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: refusing to send identified events to a non-gateway relay override"));
			return;
		}
		RelayBearer = FNeoStackAIModule::GetAuthManager().GetCachedBearer();
		if (RelayBearer.IsEmpty())
		{
			if (!bAuthWarmInFlight &&
				FNeoStackAIModule::GetAuthManager().GetState().Status == ENeoStackAuthStatus::SignedIn)
			{
				bAuthWarmInFlight = true;
				FNeoStackAIModule::GetAuthManager().GetBearer([this](bool, const FString&)
				{
					bAuthWarmInFlight = false;
					Flush();
				});
			}
			return;
		}
	}

	// Take the longest same-distinct-id and captured-organization run that fits
	// both budgets. Never stamp old org-A events with the current org-B header.
	TArray<FQueuedEvent> Batch;
	FString BatchDistinctId;
	FString BatchOrganizationId;
	{
		FScopeLock Lock(&QueueLock);
		if (Queue.Num() == 0)
		{
			return;
		}
		BatchDistinctId = Queue[0].DistinctId;
		BatchOrganizationId = Queue[0].OrganizationId;
		int32 Count = 0;
		int32 Bytes = 128;
		while (Count < Queue.Num() &&
			Count < MaxEventsPerRequest &&
			Queue[Count].DistinctId == BatchDistinctId &&
			Queue[Count].OrganizationId == BatchOrganizationId)
		{
			const int32 EventBytes = EstimateQueuedEventBytes(Queue[Count]);
			if (Count > 0 && Bytes + EventBytes > CurrentMaxRequestBytes)
			{
				break;
			}
			Bytes += EventBytes;
			Count++;
		}
		Batch.Append(Queue.GetData(), Count);
		Queue.RemoveAt(0, Count);
		InFlightBatch = Batch;
		bPersistenceDirty = true;
	}
	SavePendingToDisk();

	TArray<TSharedPtr<FJsonValue>> BatchJson;
	BatchJson.Reserve(Batch.Num());
	for (const FQueuedEvent& Event : Batch)
	{
		TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("event"), Event.EventName);
		Item->SetStringField(TEXT("timestamp"), Event.TimestampIso);
		Item->SetStringField(TEXT("insertId"), Event.InsertId);
		Item->SetObjectField(TEXT("properties"), Event.Properties.IsValid() ? Event.Properties.ToSharedRef() : MakeShared<FJsonObject>());
		BatchJson.Add(MakeShared<FJsonValueObject>(Item));
	}
	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("distinctId"), BatchDistinctId);
	Body->SetArrayField(TEXT("batch"), BatchJson);

	bFlushInFlight = true;

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(EndpointUrl);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	if (!RelayBearer.IsEmpty())
	{
		Request->SetHeader(TEXT("Authorization"), FString::Printf(TEXT("Bearer %s"), *RelayBearer));
		if (!BatchOrganizationId.IsEmpty())
		{
			Request->SetHeader(TEXT("x-neostack-org"), BatchOrganizationId);
		}
	}
	Request->SetContentAsString(SerializeJson(Body));
	Request->SetTimeout(30.0f);
	Request->OnProcessRequestComplete().BindLambda(
		[this, Events = Batch](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected) mutable
		{
			bFlushInFlight = false;
			const int32 Code = (bConnected && Response.IsValid()) ? Response->GetResponseCode() : 0;
			if (Code >= 200 && Code < 300)
			{
				ConsecutiveFlushFailures = 0;
				CurrentMaxRequestBytes = DefaultMaxRequestBytes;
				{
					FScopeLock Lock(&QueueLock);
					InFlightBatch.Reset();
					bPersistenceDirty = true;
				}
				SavePendingToDisk();
				return;
			}
			if (Code == 400 || (Code == 413 && Events.Num() == 1))
			{
				// Malformed by the relay's contract — retrying can't succeed.
				UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: relay rejected batch (%d), dropping %d events"), Code, Events.Num());
				{
					FScopeLock Lock(&QueueLock);
					InFlightBatch.Reset();
					bPersistenceDirty = true;
				}
				SavePendingToDisk();
				return;
			}
			// Unreachable / 5xx / oversized multi-event request: keep events and
			// retry. A 413 halves the byte budget so the next pass splits.
			{
				FScopeLock Lock(&QueueLock);
				if (bHadActiveSession)
				{
					const FString ValidDistinctId = CurrentDistinctId;
					const FString InstallId = GetInstallId();
					Events.RemoveAll([&ValidDistinctId, &InstallId](const FQueuedEvent& Event)
					{
						return Event.DistinctId != InstallId && Event.DistinctId != ValidDistinctId;
					});
					Events.Append(MoveTemp(Queue));
					Queue = MoveTemp(Events);
				}
				InFlightBatch.Reset();
				bPersistenceDirty = true;
			}
			if (!bHadActiveSession)
			{
				SavePendingToDisk();
				return;
			}
			if (Code == 413)
			{
				CurrentMaxRequestBytes = FMath::Max(MinRequestBytes, CurrentMaxRequestBytes / 2);
			}
			ConsecutiveFlushFailures++;
			FlushTicksToSkip = FMath::Min(1 << FMath::Min(ConsecutiveFlushFailures, 8), MaxBackoffTicks);
			SavePendingToDisk();
			UE_LOG(LogNeoStackAI, Verbose, TEXT("[NSAI] Telemetry: flush failed (%d), retrying in ~%d s"), Code, FlushTicksToSkip * static_cast<int32>(FlushIntervalSeconds));
		});
	if (!Request->ProcessRequest())
	{
		bFlushInFlight = false;
		{
			FScopeLock Lock(&QueueLock);
			Batch.Append(MoveTemp(Queue));
			Queue = MoveTemp(Batch);
			InFlightBatch.Reset();
			bPersistenceDirty = true;
		}
		ConsecutiveFlushFailures++;
		FlushTicksToSkip = FMath::Min(1 << FMath::Min(ConsecutiveFlushFailures, 8), MaxBackoffTicks);
		SavePendingToDisk();
	}
}

void FNeoTelemetry::LoadPendingFromDisk()
{
	using namespace NeoTelemetryPrivate;
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *PendingEventsFilePath()))
	{
		return;
	}

	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines);
	int32 Loaded = 0;
	for (const FString& Line : Lines)
	{
		if (Loaded >= MaxQueuedEvents)
		{
			break;
		}
		const TSharedPtr<FJsonObject> Parsed = ParseJson(Line);
		if (!Parsed.IsValid())
		{
			continue;
		}
		FString EventName, DistinctId, Timestamp, InsertId;
		if (!Parsed->TryGetStringField(TEXT("event"), EventName) ||
			!Parsed->TryGetStringField(TEXT("distinctId"), DistinctId) ||
			!Parsed->TryGetStringField(TEXT("timestamp"), Timestamp))
		{
			continue;
		}
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		Parsed->TryGetObjectField(TEXT("properties"), Properties);
		Parsed->TryGetStringField(TEXT("insertId"), InsertId);
		if (InsertId.IsEmpty())
		{
			InsertId = FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower();
		}
		FQueuedEvent Event;
		Event.EventName = EventName;
		Event.Properties = Properties ? *Properties : MakeShared<FJsonObject>();
		Event.DistinctId = DistinctId;
		Event.Properties->TryGetStringField(TEXT("organization_id"), Event.OrganizationId);
		Event.TimestampIso = Timestamp;
		Event.InsertId = InsertId;
		Event.Properties->SetStringField(TEXT("$insert_id"), InsertId);
		Queue.Add(MoveTemp(Event));
		Loaded++;
	}
	bPersistenceDirty = false;
	if (Loaded > 0)
	{
		UE_LOG(LogNeoStackAI, Verbose, TEXT("[NSAI] Telemetry: restored %d pending events from last session"), Loaded);
	}
}

void FNeoTelemetry::SavePendingToDisk()
{
	using namespace NeoTelemetryPrivate;
	TArray<FQueuedEvent> Pending;
	{
		FScopeLock Lock(&QueueLock);
		Pending = InFlightBatch;
		Pending.Append(Queue);
		bPersistenceDirty = false;
	}
	FScopeLock PersistenceGuard(&PersistenceLock);
	if (Pending.Num() == 0)
	{
		IFileManager::Get().Delete(*PendingEventsFilePath(), false, true, true);
		IFileManager::Get().Delete(*PendingEventsTempFilePath(), false, true, true);
		return;
	}
	TArray<FString> Lines;
	Lines.Reserve(Pending.Num());
	for (const FQueuedEvent& Event : Pending)
	{
		TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
		Item->SetStringField(TEXT("event"), Event.EventName);
		Item->SetStringField(TEXT("distinctId"), Event.DistinctId);
		Item->SetStringField(TEXT("timestamp"), Event.TimestampIso);
		Item->SetStringField(TEXT("insertId"), Event.InsertId);
		Item->SetObjectField(TEXT("properties"), Event.Properties.IsValid() ? Event.Properties.ToSharedRef() : MakeShared<FJsonObject>());
		Lines.Add(SerializeJson(Item));
	}
	if (!FFileHelper::SaveStringArrayToFile(Lines, *PendingEventsTempFilePath()))
	{
		FScopeLock Lock(&QueueLock);
		bPersistenceDirty = true;
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: failed to persist %d pending events at shutdown"), Lines.Num());
		return;
	}
	if (!IFileManager::Get().Move(*PendingEventsFilePath(), *PendingEventsTempFilePath(),
		/*Replace*/ true, /*EvenIfReadOnly*/ true, /*Attributes*/ false, /*DoNotRetryOrError*/ true))
	{
		FScopeLock Lock(&QueueLock);
		bPersistenceDirty = true;
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: failed to atomically publish %d pending events"), Lines.Num());
	}
}

void FNeoTelemetry::PersistIfDirty()
{
	bool bDirty = false;
	{
		FScopeLock Lock(&QueueLock);
		bDirty = bPersistenceDirty;
	}
	if (bDirty)
	{
		SavePendingToDisk();
	}
}

void FNeoTelemetry::NoteRestartRequiredChange(const FString& What)
{
	using namespace NeoTelemetryPrivate;
	TSharedPtr<FJsonObject> Marker;
	FString Existing;
	if (FFileHelper::LoadFileToString(Existing, *RestartMarkerFilePath()))
	{
		Marker = ParseJson(Existing);
	}
	const double NowUnix = static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp());
	double MarkedAt = 0.0;
	if (!Marker.IsValid() || !Marker->TryGetNumberField(TEXT("at"), MarkedAt) || NowUnix - MarkedAt > 24.0 * 3600.0)
	{
		Marker = MakeShared<FJsonObject>();
		Marker->SetNumberField(TEXT("at"), NowUnix);
		Marker->SetArrayField(TEXT("changes"), TArray<TSharedPtr<FJsonValue>>());
	}
	TArray<TSharedPtr<FJsonValue>> Changes = Marker->GetArrayField(TEXT("changes"));
	const bool bAlreadyListed = Changes.ContainsByPredicate(
		[&What](const TSharedPtr<FJsonValue>& Value) { return Value->AsString() == What; });
	if (!bAlreadyListed)
	{
		Changes.Add(MakeShared<FJsonValueString>(What));
	}
	Marker->SetArrayField(TEXT("changes"), Changes);
	if (!FFileHelper::SaveStringToFile(SerializeJson(Marker.ToSharedRef()), *RestartMarkerFilePath()))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: failed to write restart marker"));
	}
}

void FNeoTelemetry::ClearRestartRequiredChange(const FString& What)
{
	using namespace NeoTelemetryPrivate;
	FString Existing;
	if (!FFileHelper::LoadFileToString(Existing, *RestartMarkerFilePath()))
	{
		return;
	}
	const TSharedPtr<FJsonObject> Marker = ParseJson(Existing);
	const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
	if (!Marker.IsValid() || !Marker->TryGetArrayField(TEXT("changes"), Changes))
	{
		IFileManager::Get().Delete(*RestartMarkerFilePath(), false, true, true);
		return;
	}
	TArray<TSharedPtr<FJsonValue>> Remaining;
	for (const TSharedPtr<FJsonValue>& Value : *Changes)
	{
		if (Value.IsValid() && Value->AsString() != What)
		{
			Remaining.Add(Value);
		}
	}
	if (Remaining.Num() == Changes->Num())
	{
		return;
	}
	if (Remaining.IsEmpty())
	{
		IFileManager::Get().Delete(*RestartMarkerFilePath(), false, true, true);
		return;
	}
	Marker->SetArrayField(TEXT("changes"), Remaining);
	if (!FFileHelper::SaveStringToFile(SerializeJson(Marker.ToSharedRef()), *RestartMarkerFilePath()))
	{
		UE_LOG(LogNeoStackAI, Warning, TEXT("[NSAI] Telemetry: failed to rewrite restart marker"));
	}
}

void FNeoTelemetry::CaptureRestartCorrelation()
{
	using namespace NeoTelemetryPrivate;
	FString Contents;
	if (!FFileHelper::LoadFileToString(Contents, *RestartMarkerFilePath()))
	{
		return;
	}
	IFileManager::Get().Delete(*RestartMarkerFilePath(), false, true, true);

	const TSharedPtr<FJsonObject> Marker = ParseJson(Contents);
	double MarkedAt = 0.0;
	if (!Marker.IsValid() || !Marker->TryGetNumberField(TEXT("at"), MarkedAt))
	{
		return;
	}
	const double MinutesToRestart = (static_cast<double>(FDateTime::UtcNow().ToUnixTimestamp()) - MarkedAt) / 60.0;
	if (MinutesToRestart < 0.0 || MinutesToRestart > 7.0 * 24.0 * 60.0)
	{
		return; // stale marker (never restarted within a week) — not a signal worth keeping
	}
	TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
	Props->SetNumberField(TEXT("minutes_to_restart"), MinutesToRestart);
	const TArray<TSharedPtr<FJsonValue>>* Changes = nullptr;
	if (Marker->TryGetArrayField(TEXT("changes"), Changes))
	{
		Props->SetArrayField(TEXT("changes"), *Changes);
	}
	Capture(TEXT("editor_restarted_after_change"), Props);
}
