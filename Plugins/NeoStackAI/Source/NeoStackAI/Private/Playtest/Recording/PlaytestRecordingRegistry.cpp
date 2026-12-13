// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/PlaytestRecordingRegistry.h"

#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Lua/NeoPlaytestWorld.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Playtest/Recording/PlaytestMp4Sink.h"
#include "Playtest/Recording/PlaytestRecorder.h"
#include "Rendering/SlateRenderer.h"
#include "UnrealEdGlobals.h"
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
#include "Slate/SlateViewportProvider.h"
#endif

FPlaytestRecordingRegistry& FPlaytestRecordingRegistry::Get()
{
	static FPlaytestRecordingRegistry Instance;
	return Instance;
}

FString FPlaytestRecordingRegistry::RecordingsRoot() const
{
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("NeoStackAI/Playtest/Recordings"));
}

FString FPlaytestRecordingRegistry::NewId() const
{
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
	FString Id;
	do
	{
		Id = FString::Printf(TEXT("rec_%s_%s"), *Stamp, *FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(4).ToLower());
	} while (Recorders.Contains(Id));
	return Id;
}

FPlaytestRecorderPtr FPlaytestRecordingRegistry::Start(const FPlaytestRecordConfig& Config, FString& OutStatus, FString& OutError)
{
	const bool bPlaying = GUnrealEd && GUnrealEd->IsPlayingSessionInEditor() && !GUnrealEd->ShouldEndPlayMap();
	if (!bPlaying && !Config.bArm)
	{
		OutStatus = TEXT("no_pie");
		OutError = TEXT("No active Play In Editor session. Call playtest_start() first or pass arm=true.");
		return nullptr;
	}
	if (bPlaying && !UE::NeoStack::Playtest::ResolvePIEWorldContext(Config.PIEInstance))
	{
		OutStatus = TEXT("no_pie");
		OutError = FString::Printf(TEXT("No active PIE world found for pie_instance %d."), Config.PIEInstance.Get(0));
		return nullptr;
	}
	for (const TPair<FString, FPlaytestRecorderPtr>& Pair : Recorders)
	{
		if (Pair.Value->IsLive() && Pair.Value->Config().PIEInstance.Get(0) == Config.PIEInstance.Get(0))
		{
			OutStatus = TEXT("busy");
			OutError = FString::Printf(TEXT("Recording %s is already live for pie_instance %d. Stop it first."),
				*Pair.Key, Config.PIEInstance.Get(0));
			return nullptr;
		}
	}

	TrimStopped();
	const FString Id = NewId();
	FPlaytestRecorderRef Recorder = MakeShared<FPlaytestRecorder, ESPMode::ThreadSafe>(Id, Config, RecordingsRoot() / Id);
	if (Config.bVideo)
	{
		TUniquePtr<IPlaytestVideoBackend> Backend;
		for (const FBackendEntry& Entry : Backends)
		{
			Backend = Entry.Factory();
			if (Backend.IsValid())
			{
				break;
			}
		}
		Recorder->SetVideo(MoveTemp(Backend), SinkFactory ? SinkFactory() : MakeUnique<FPlaytestMp4Sink>());
	}
	else
	{
		Recorder->SetVideo(nullptr, nullptr);
	}
	Recorders.Add(Id, Recorder);
	Order.Add(Id);
	if (bPlaying)
	{
		Recorder->BeginRecording();
	}
	else
	{
		Recorder->BeginArmed();
	}
	EnsureHooks();
	OutStatus = TEXT("ok");
	return Recorder;
}

FPlaytestRecorderPtr FPlaytestRecordingRegistry::Find(const FString& Id) const
{
	const FPlaytestRecorderPtr* Found = Recorders.Find(Id);
	return Found ? *Found : nullptr;
}

FPlaytestRecorderPtr FPlaytestRecordingRegistry::Resolve(const FString& IdOrEmpty, FString& OutStatus, FString& OutError) const
{
	if (!IdOrEmpty.IsEmpty())
	{
		FPlaytestRecorderPtr Found = Find(IdOrEmpty);
		if (!Found.IsValid())
		{
			OutStatus = TEXT("unknown_recording");
			OutError = FString::Printf(TEXT("No recording with id '%s'."), *IdOrEmpty);
		}
		return Found;
	}
	FPlaytestRecorderPtr Live;
	int32 LiveCount = 0;
	for (const TPair<FString, FPlaytestRecorderPtr>& Pair : Recorders)
	{
		if (Pair.Value->IsLive())
		{
			Live = Pair.Value;
			++LiveCount;
		}
	}
	if (LiveCount == 1)
	{
		return Live;
	}
	if (LiveCount == 0 && Recorders.Num() == 1)
	{
		return Recorders.CreateConstIterator()->Value;
	}
	OutStatus = LiveCount == 0 ? TEXT("no_recording") : TEXT("ambiguous_recording");
	OutError = LiveCount == 0
		? TEXT("No recording to target. Call playtest_record_start() first or pass recording_id.")
		: TEXT("Several recordings are live. Pass recording_id.");
	return nullptr;
}

void FPlaytestRecordingRegistry::List(TArray<FPlaytestRecorderPtr>& Out) const
{
	for (const FString& Id : Order)
	{
		if (const FPlaytestRecorderPtr* Found = Recorders.Find(Id))
		{
			Out.Add(*Found);
		}
	}
}

bool FPlaytestRecordingRegistry::Forget(const FString& Id, bool bDeleteFiles, FString& OutStatus, FString& OutError)
{
	FPlaytestRecorderPtr Found = Find(Id);
	if (!Found.IsValid())
	{
		OutStatus = TEXT("unknown_recording");
		OutError = FString::Printf(TEXT("No recording with id '%s'."), *Id);
		return false;
	}
	if (Found->IsLive())
	{
		OutStatus = TEXT("busy");
		OutError = TEXT("Stop the recording before forgetting it.");
		return false;
	}
	if (bDeleteFiles)
	{
		IFileManager::Get().DeleteDirectory(*Found->GetSummary().OutputDir, false, true);
	}
	Recorders.Remove(Id);
	Order.Remove(Id);
	OutStatus = TEXT("ok");
	return true;
}

void FPlaytestRecordingRegistry::TrimStopped()
{
	int32 Stopped = 0;
	for (const TPair<FString, FPlaytestRecorderPtr>& Pair : Recorders)
	{
		Stopped += Pair.Value->IsLive() ? 0 : 1;
	}
	for (int32 I = 0; I < Order.Num() && Stopped > MaxRetainedStopped;)
	{
		const FPlaytestRecorderPtr* Found = Recorders.Find(Order[I]);
		if (Found && !(*Found)->IsLive())
		{
			Recorders.Remove(Order[I]);
			Order.RemoveAt(I);
			--Stopped;
		}
		else
		{
			++I;
		}
	}
}

void FPlaytestRecordingRegistry::RegisterVideoBackend(const FString& Name, FPlaytestVideoBackendFactory Factory, int32 Priority)
{
	UnregisterVideoBackend(Name);
	Backends.Add({Name, MoveTemp(Factory), Priority});
	Backends.Sort([](const FBackendEntry& A, const FBackendEntry& B) { return A.Priority > B.Priority; });
}

void FPlaytestRecordingRegistry::UnregisterVideoBackend(const FString& Name)
{
	Backends.RemoveAll([&Name](const FBackendEntry& Entry) { return Entry.Name == Name; });
}

void FPlaytestRecordingRegistry::SetVideoSinkFactory(FPlaytestVideoSinkFactory Factory)
{
	SinkFactory = MoveTemp(Factory);
}

void NeoPlaytestVideo::RegisterBackend(const FString& Name, FPlaytestVideoBackendFactory Factory, int32 Priority)
{
	FPlaytestRecordingRegistry::Get().RegisterVideoBackend(Name, MoveTemp(Factory), Priority);
}

void NeoPlaytestVideo::UnregisterBackend(const FString& Name)
{
	FPlaytestRecordingRegistry::Get().UnregisterVideoBackend(Name);
}

void FPlaytestRecordingRegistry::AttachRenderTarget(const FPlaytestRecorderRef& Recorder)
{
	FScopeLock Guard(&RenderLock);
	RenderTargets.AddUnique(Recorder);
}

void FPlaytestRecordingRegistry::DetachRenderTarget(FPlaytestRecorder* Recorder)
{
	FScopeLock Guard(&RenderLock);
	RenderTargets.RemoveAll([Recorder](const FPlaytestRecorderRef& Entry) { return &Entry.Get() == Recorder; });
}

void FPlaytestRecordingRegistry::EnsureHooks()
{
	if (bHooked)
	{
		return;
	}
	bHooked = true;
	PostPIEHandle = FEditorDelegates::PostPIEStarted.AddRaw(this, &FPlaytestRecordingRegistry::OnPostPIEStarted);
	EndPIEHandle = FEditorDelegates::EndPIE.AddRaw(this, &FPlaytestRecordingRegistry::OnEndPIE);
	CancelPIEHandle = FEditorDelegates::CancelPIE.AddRaw(this, &FPlaytestRecordingRegistry::OnCancelPIE);
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		BackBufferHandle = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent()
			.AddRaw(this, &FPlaytestRecordingRegistry::OnBackBufferReady);
	}
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateRaw(this, &FPlaytestRecordingRegistry::Tick), 0.0f);
}

void FPlaytestRecordingRegistry::ReleaseHooksIfIdle()
{
	if (!bHooked)
	{
		return;
	}
	for (const TPair<FString, FPlaytestRecorderPtr>& Pair : Recorders)
	{
		if (Pair.Value->IsLive())
		{
			return;
		}
	}
	bHooked = false;
	FEditorDelegates::PostPIEStarted.Remove(PostPIEHandle);
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FEditorDelegates::CancelPIE.Remove(CancelPIEHandle);
	if (BackBufferHandle.IsValid() && FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(BackBufferHandle);
	}
	BackBufferHandle.Reset();
	TickHandle.Reset();
}

bool FPlaytestRecordingRegistry::Tick(float)
{
	TArray<FPlaytestRecorderPtr> Snapshot;
	List(Snapshot);
	for (const FPlaytestRecorderPtr& Recorder : Snapshot)
	{
		Recorder->Tick();
	}
	ReleaseHooksIfIdle();
	return bHooked;
}

void FPlaytestRecordingRegistry::OnPostPIEStarted(bool)
{
	for (const TPair<FString, FPlaytestRecorderPtr>& Pair : Recorders)
	{
		if (Pair.Value->State() == EPlaytestRecordState::Armed)
		{
			Pair.Value->BeginRecording();
		}
	}
}

void FPlaytestRecordingRegistry::OnEndPIE(bool)
{
	TArray<FPlaytestRecorderPtr> Snapshot;
	List(Snapshot);
	for (const FPlaytestRecorderPtr& Recorder : Snapshot)
	{
		if (Recorder->State() == EPlaytestRecordState::Recording)
		{
			Recorder->Stop(TEXT("pie_ended"));
		}
	}
}

void FPlaytestRecordingRegistry::OnCancelPIE()
{
	OnEndPIE(false);
}

void FPlaytestRecordingRegistry::DispatchBackBuffer(SWindow& Window, FRHITexture* BackBuffer)
{
	TArray<FPlaytestRecorderRef> Targets;
	{
		FScopeLock Guard(&RenderLock);
		Targets = RenderTargets;
	}
	if (Targets.Num() == 0)
	{
		return;
	}
	FRHICommandListImmediate& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	for (const FPlaytestRecorderRef& Recorder : Targets)
	{
		Recorder->OnBackBuffer_RenderThread(RHICmdList, &Window, BackBuffer);
	}
}

#if !UE_VERSION_OLDER_THAN(5, 8, 0)
void FPlaytestRecordingRegistry::OnBackBufferReady(SWindow& Window, ISlateViewportProvider& Provider)
{
	DispatchBackBuffer(Window, Provider.GetBackBufferResource());
}
#else
void FPlaytestRecordingRegistry::OnBackBufferReady(SWindow& Window, const FTextureRHIRef& BackBuffer)
{
	DispatchBackBuffer(Window, BackBuffer.GetReference());
}
#endif
