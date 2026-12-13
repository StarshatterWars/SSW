// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NeoMultiStreamController.h"

#include "Dom/JsonObject.h"

FNeoMultiStreamController& FNeoMultiStreamController::Get()
{
	static FNeoMultiStreamController Instance;
	return Instance;
}

bool FNeoMultiStreamController::IsMultiStreamSupported()
{
	return NSAI_PS2_MULTISTREAM != 0;
}

#if !NSAI_PS2_MULTISTREAM

bool FNeoMultiStreamController::StartMulti(FNeoMultiStreamConfig Config, FString& OutError)
{
	OutError = TEXT("Multi-stream playtests need Unreal Engine 5.8 or newer.");
	return false;
}

void FNeoMultiStreamController::StopMulti() {}

TSharedRef<FJsonObject> FNeoMultiStreamController::Status() const
{
	TSharedRef<FJsonObject> Status = MakeShared<FJsonObject>();
	Status->SetBoolField(TEXT("active"), false);
	Status->SetBoolField(TEXT("supported"), false);
	return Status;
}

#else

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "UnrealEdGlobals.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Dom/JsonValue.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#include "IPixelStreaming2Module.h"
#include "IPixelStreaming2Streamer.h"
#include "IPixelStreaming2InputHandler.h"

#include "NeoClientVideoProducer.h"

namespace
{
	constexpr int32 MaxBindAttempts = 60; // × 0.25s ticks ≈ 15s for windows to appear
	constexpr float BindTickInterval = 0.25f;
	/// The queued PIE request must actually begin within this window, or the
	/// session is torn down. Covers engine abort paths that broadcast
	/// neither EndPIE nor CancelPIE (e.g. a PreCreatePIEInstances failure).
	constexpr float StartTimeoutSeconds = 30.0f;

	IConsoleVariable* FindCVar(const TCHAR* Name)
	{
		return IConsoleManager::Get().FindConsoleVariable(Name);
	}

	EPlayNetMode ParseNetMode(const FString& NetMode)
	{
		const FString Lower = NetMode.ToLower();
		if (Lower == TEXT("standalone"))
		{
			return PIE_Standalone;
		}
		if (Lower == TEXT("client"))
		{
			return PIE_Client;
		}
		return PIE_ListenServer;
	}

	/**
	 * Queue a one-process multiplayer PIE session, every client in its own
	 * floating window. Mirrors the hardened playtest_start Lua path
	 * (transient ULevelEditorPlaySettings + readback verification) but runs
	 * inline — StartMulti cannot re-enter the serialized tool registry.
	 */
	bool QueueMultiplayerPIE(int32 Clients, EPlayNetMode NetMode, FString& OutError)
	{
		FRequestPlaySessionParams Params;
		Params.SessionDestination = EPlaySessionDestinationType::InProcess;
		Params.WorldType = EPlaySessionWorldType::PlayInEditor;

		TStrongObjectPtr<ULevelEditorPlaySettings> Settings(
			NewObject<ULevelEditorPlaySettings>(GetTransientPackage()));
		if (!Settings.IsValid())
		{
			OutError = TEXT("Failed to allocate transient play settings.");
			return false;
		}
		Settings->bLaunchSeparateServer = false;
		Settings->SetPlayNetMode(NetMode);
		Settings->SetRunUnderOneProcess(true);
		Settings->SetPlayNumberOfClients(Clients);

		EPlayNetMode StoredNetMode = PIE_Standalone;
		bool bStoredOneProcess = false;
		int32 StoredClients = 0;
		if (!Settings->GetPlayNetMode(StoredNetMode)
			|| !Settings->GetRunUnderOneProcess(bStoredOneProcess)
			|| !Settings->GetPlayNumberOfClients(StoredClients)
			|| StoredNetMode != NetMode
			|| !bStoredOneProcess
			|| StoredClients != Clients)
		{
			OutError = TEXT("Transient multiplayer play settings failed readback.");
			return false;
		}
		Params.EditorPlaySettings = Settings.Get();

		if (Clients > 1 && GEditor && !GEditor->bAllowMultiplePIEWorlds)
		{
			OutError = TEXT("This editor does not allow multiple in-process PIE worlds.");
			return false;
		}

		// No DestinationSlateViewport: every client gets its own SWindow
		// (per-window capture needs per-window back buffers). Spawn-at-camera
		// still applies when the map has no PlayerStart.
		if (FLevelEditorModule* LevelEditor =
				FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			TSharedPtr<IAssetViewport> Viewport = LevelEditor->GetFirstActiveViewport();
			if (Viewport.IsValid() && GUnrealEd->CheckForPlayerStart() == nullptr)
			{
				Params.StartLocation = Viewport->GetAssetViewportClient().GetViewLocation();
				Params.StartRotation = Viewport->GetAssetViewportClient().GetViewRotation();
			}
		}

		GUnrealEd->RequestPlaySession(Params);
		return true;
	}
}

bool FNeoMultiStreamController::StartMulti(FNeoMultiStreamConfig Config, FString& OutError)
{
	check(IsInGameThread());
	if (bSessionActive)
	{
		OutError = TEXT("A multi-stream playtest is already active.");
		return false;
	}
	if (!GEditor || !GUnrealEd)
	{
		OutError = TEXT("Editor is not available.");
		return false;
	}
	if (GEditor->IsPlaySessionInProgress())
	{
		OutError = TEXT("A play session is already running — stop it first.");
		return false;
	}
	const int32 Players = Config.Sessions.Num();
	if (Players < 1 || Players > 8)
	{
		OutError = FString::Printf(TEXT("Sessions must be 1-8, got %d."), Players);
		return false;
	}
	for (const FNeoStreamSession& Session : Config.Sessions)
	{
		if (Session.StreamId.IsEmpty() || Session.Url.IsEmpty())
		{
			OutError = TEXT("Every session needs a stream_id and url.");
			return false;
		}
	}

	Pending = MoveTemp(Config);
	bSessionActive = true;
	bPIEStarted = false;
	BindAttempts = 0;
	const uint64 Epoch = ++SessionEpoch;
	ApplyStreamingCVars();
	PostPIEHandle = FEditorDelegates::PostPIEStarted.AddRaw(
		this, &FNeoMultiStreamController::OnPostPIEStarted);
	EndPIEHandle = FEditorDelegates::EndPIE.AddRaw(this, &FNeoMultiStreamController::OnEndPIE);
	// CancelRequestPlaySession and PIE authorizer denials broadcast
	// CancelPIE without EndPIE — without this, an aborted start would leave
	// the session armed forever.
	CancelPIEHandle =
		FEditorDelegates::CancelPIE.AddRaw(this, &FNeoMultiStreamController::OnCancelPIE);
	StartTimeoutHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this, Epoch](float) {
			if (SessionEpoch == Epoch && bSessionActive && !bPIEStarted)
			{
				UE_LOG(LogTemp, Warning,
					TEXT("NeoMultiStream: PIE never started within %.0fs — tearing down."),
					StartTimeoutSeconds);
				Teardown();
			}
			return false;
		}),
		StartTimeoutSeconds);

	if (!QueueMultiplayerPIE(Players, ParseNetMode(Pending.NetMode), OutError))
	{
		Teardown();
		return false;
	}
	return true;
}

void FNeoMultiStreamController::StopMulti()
{
	check(IsInGameThread());
	if (!bSessionActive || !GUnrealEd)
	{
		return;
	}
	if (GUnrealEd->IsPlaySessionRequestQueued())
	{
		// A queued request never becomes PlayWorld, so RequestEndPlayMap
		// would silently no-op and the session would start anyway.
		GUnrealEd->CancelRequestPlaySession(); // Broadcasts CancelPIE → Teardown.
	}
	else
	{
		GUnrealEd->RequestEndPlayMap(); // Teardown rides OnEndPIE.
	}
}

TSharedRef<FJsonObject> FNeoMultiStreamController::Status() const
{
	TSharedRef<FJsonObject> Status = MakeShared<FJsonObject>();
	Status->SetBoolField(TEXT("active"), bSessionActive);
	Status->SetBoolField(TEXT("supported"), true);
	TArray<TSharedPtr<FJsonValue>> Sessions;
	for (const FActiveStream& Stream : Active)
	{
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("stream_id"), Stream.StreamId);
		Entry->SetNumberField(TEXT("pie_instance"), Stream.PIEInstance);
		Entry->SetBoolField(
			TEXT("streaming"), Stream.Streamer.IsValid() && Stream.Streamer->IsStreaming());
		Sessions.Add(MakeShared<FJsonValueObject>(Entry));
	}
	Status->SetArrayField(TEXT("sessions"), Sessions);
	return Status;
}

void FNeoMultiStreamController::OnPostPIEStarted(bool /*bIsSimulating*/)
{
	bPIEStarted = true;
	// Playable viewports/windows can lag this delegate; retry on a short
	// tick until every session slot has a bound streamer (a partial bind —
	// e.g. one CreateStreamer failing — keeps retrying its missing slots).
	BindAttempts = 0;
	const uint64 Epoch = SessionEpoch;
	BindTickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([this, Epoch](float) {
			if (SessionEpoch != Epoch || !bSessionActive
				|| Active.Num() >= Pending.Sessions.Num())
			{
				return false;
			}
			TryBindStreamers();
			return SessionEpoch == Epoch
				&& bSessionActive
				&& Active.Num() < Pending.Sessions.Num()
				&& ++BindAttempts < MaxBindAttempts;
		}),
		BindTickInterval);
}

void FNeoMultiStreamController::TryBindStreamers()
{
	// Every PIE context that owns a local window is a playable slot. With
	// run_under_one_process + listen_server that includes the HOST
	// (NM_ListenServer) — only a windowless dedicated-server context is
	// excluded (its GameViewport is null). The stock engine's NM_Client
	// filter would drop the host and leave a minted stream unbound.
	TArray<const FWorldContext*> Playable;
	for (const FWorldContext& Context : GEditor->GetWorldContexts())
	{
		if (Context.WorldType != EWorldType::PIE || !Context.World() || !Context.GameViewport)
		{
			continue;
		}
		if (!Context.GameViewport->GetWindow().IsValid()
			|| !Context.GameViewport->GetGameViewportWidget().IsValid())
		{
			return; // A window is still materializing; retry next tick.
		}
		Playable.Add(&Context);
	}
	if (Playable.Num() < Pending.Sessions.Num())
	{
		return; // Not every playable instance exists yet; retry next tick.
	}
	// Deterministic slot order: session i ↔ i-th PIE instance.
	Playable.Sort([](const FWorldContext& A, const FWorldContext& B) {
		return A.PIEInstance < B.PIEInstance;
	});

	IPixelStreaming2Module& Module = IPixelStreaming2Module::Get();
	for (int32 Index = 0; Index < Pending.Sessions.Num(); ++Index)
	{
		const FNeoStreamSession& Session = Pending.Sessions[Index];
		const bool bAlreadyBound = Active.ContainsByPredicate(
			[&Session](const FActiveStream& Stream) {
				return Stream.StreamId == Session.StreamId;
			});
		if (bAlreadyBound)
		{
			continue;
		}
		UGameViewportClient* Viewport = Playable[Index]->GameViewport;
		TSharedPtr<SWindow> Window = Viewport->GetWindow();
		TSharedPtr<SViewport> Widget = Viewport->GetGameViewportWidget();

		// Single-arg CreateStreamer compiles 5.5-5.8 and returns the existing
		// streamer when the id is taken (idempotent across retries). URL is
		// set AFTER create: 5.8 applies CVarConnectionURL during create. The
		// returned TSharedPtr is the ONLY strong reference (the module map
		// is weak) — FActiveStream keeps it alive.
		TSharedPtr<IPixelStreaming2Streamer> Streamer = Module.CreateStreamer(Session.StreamId);
		if (!Streamer.IsValid())
		{
			continue;
		}
		Streamer->SetConnectionURL(Session.Url);
		Streamer->SetVideoProducer(FNeoClientVideoProducer::Create(Widget, Window));
		if (TSharedPtr<IPixelStreaming2InputHandler> Input = Streamer->GetInputHandler().Pin())
		{
			// RouteToWidget: safe for N concurrent handlers — the global
			// platform-application swap only happens on RouteToWindow paths.
			Input->SetInputType(EPixelStreaming2InputType::RouteToWidget);
			Input->SetTargetViewport(Widget);
			Input->SetTargetWindow(Window);
		}
		Streamer->StartStreaming();
		Active.Add({ Session.StreamId, Playable[Index]->PIEInstance, Streamer });
	}
	UE_LOG(LogTemp, Log, TEXT("NeoMultiStream: %d/%d streamer(s) bound."),
		Active.Num(), Pending.Sessions.Num());
}

void FNeoMultiStreamController::OnEndPIE(bool /*bIsSimulating*/)
{
	Teardown();
}

void FNeoMultiStreamController::OnCancelPIE()
{
	Teardown();
}

void FNeoMultiStreamController::ApplyStreamingCVars()
{
	// Kill the stock one-streamer PIE auto-stream and keep our URLs untouched
	// (no embedded signalling server). Values restored on teardown.
	if (IConsoleVariable* AutoStream = FindCVar(TEXT("PixelStreaming2.Editor.AutoStreamPIE")))
	{
		SavedAutoStreamPIE = AutoStream->GetInt();
		AutoStream->Set(0, ECVF_SetByCode);
	}
	if (IConsoleVariable* Remote = FindCVar(TEXT("PixelStreaming2.Editor.UseRemoteSignallingServer")))
	{
		SavedUseRemoteSignalling = Remote->GetInt();
		Remote->Set(1, ECVF_SetByCode);
	}
}

void FNeoMultiStreamController::RestoreStreamingCVars()
{
	if (SavedAutoStreamPIE.IsSet())
	{
		if (IConsoleVariable* AutoStream = FindCVar(TEXT("PixelStreaming2.Editor.AutoStreamPIE")))
		{
			AutoStream->Set(SavedAutoStreamPIE.GetValue(), ECVF_SetByCode);
		}
		SavedAutoStreamPIE.Reset();
	}
	if (SavedUseRemoteSignalling.IsSet())
	{
		if (IConsoleVariable* Remote = FindCVar(TEXT("PixelStreaming2.Editor.UseRemoteSignallingServer")))
		{
			Remote->Set(SavedUseRemoteSignalling.GetValue(), ECVF_SetByCode);
		}
		SavedUseRemoteSignalling.Reset();
	}
}

void FNeoMultiStreamController::Teardown()
{
	if (!bSessionActive && Active.IsEmpty())
	{
		return; // Already torn down (e.g. CancelPIE after an explicit stop).
	}
	// Invalidate stale tickers and callbacks for this session.
	++SessionEpoch;
	if (BindTickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(BindTickerHandle);
		BindTickerHandle.Reset();
	}
	if (StartTimeoutHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(StartTimeoutHandle);
		StartTimeoutHandle.Reset();
	}
	IPixelStreaming2Module* Module =
		FModuleManager::GetModulePtr<IPixelStreaming2Module>("PixelStreaming2");
	for (FActiveStream& Stream : Active)
	{
		if (Stream.Streamer.IsValid())
		{
			Stream.Streamer->StopStreaming();
		}
		if (Module)
		{
			Module->DeleteStreamer(Stream.StreamId);
		}
		Stream.Streamer.Reset();
	}
	Active.Empty();
	Pending = FNeoMultiStreamConfig();
	bSessionActive = false;
	bPIEStarted = false;
	BindAttempts = 0;
	RestoreStreamingCVars();
	if (PostPIEHandle.IsValid())
	{
		FEditorDelegates::PostPIEStarted.Remove(PostPIEHandle);
		PostPIEHandle.Reset();
	}
	if (EndPIEHandle.IsValid())
	{
		FEditorDelegates::EndPIE.Remove(EndPIEHandle);
		EndPIEHandle.Reset();
	}
	if (CancelPIEHandle.IsValid())
	{
		FEditorDelegates::CancelPIE.Remove(CancelPIEHandle);
		CancelPIEHandle.Reset();
	}
}

#endif // NSAI_PS2_MULTISTREAM
