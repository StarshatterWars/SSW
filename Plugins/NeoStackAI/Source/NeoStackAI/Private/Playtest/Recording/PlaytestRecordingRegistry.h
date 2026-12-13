// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "Misc/EngineVersionComparison.h"
#include "Playtest/Recording/PlaytestRecordingTypes.h"
#include "Playtest/Recording/PlaytestVideoBackend.h"
#include "RHIFwd.h"
#include "Templates/SharedPointer.h"

class FPlaytestRecorder;
class ISlateViewportProvider;
class SWindow;

using FPlaytestRecorderPtr = TSharedPtr<FPlaytestRecorder, ESPMode::ThreadSafe>;
using FPlaytestRecorderRef = TSharedRef<FPlaytestRecorder, ESPMode::ThreadSafe>;

class FPlaytestRecordingRegistry
{
public:
	static FPlaytestRecordingRegistry& Get();

	FPlaytestRecorderPtr Start(const FPlaytestRecordConfig& Config, FString& OutStatus, FString& OutError);
	FPlaytestRecorderPtr Find(const FString& Id) const;
	FPlaytestRecorderPtr Resolve(const FString& IdOrEmpty, FString& OutStatus, FString& OutError) const;
	void List(TArray<FPlaytestRecorderPtr>& Out) const;
	bool Forget(const FString& Id, bool bDeleteFiles, FString& OutStatus, FString& OutError);
	FString RecordingsRoot() const;

	void RegisterVideoBackend(const FString& Name, FPlaytestVideoBackendFactory Factory, int32 Priority);
	void UnregisterVideoBackend(const FString& Name);
	void SetVideoSinkFactory(FPlaytestVideoSinkFactory Factory);
	bool HasVideoBackend() const { return Backends.Num() > 0; }

	void AttachRenderTarget(const FPlaytestRecorderRef& Recorder);
	void DetachRenderTarget(FPlaytestRecorder* Recorder);

private:
	FPlaytestRecordingRegistry() = default;

	struct FBackendEntry
	{
		FString Name;
		FPlaytestVideoBackendFactory Factory;
		int32 Priority = 0;
	};

	FString NewId() const;
	void EnsureHooks();
	void ReleaseHooksIfIdle();
	bool Tick(float DeltaTime);
	void OnPostPIEStarted(bool bIsSimulating);
	void OnEndPIE(bool bIsSimulating);
	void OnCancelPIE();
	void DispatchBackBuffer(SWindow& Window, FRHITexture* BackBuffer);
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	void OnBackBufferReady(SWindow& Window, ISlateViewportProvider& Provider);
#else
	void OnBackBufferReady(SWindow& Window, const FTextureRHIRef& BackBuffer);
#endif
	void TrimStopped();

	TMap<FString, FPlaytestRecorderPtr> Recorders;
	TArray<FString> Order;
	TArray<FBackendEntry> Backends;
	FPlaytestVideoSinkFactory SinkFactory;

	mutable FCriticalSection RenderLock;
	TArray<FPlaytestRecorderRef> RenderTargets;

	bool bHooked = false;
	FDelegateHandle PostPIEHandle;
	FDelegateHandle EndPIEHandle;
	FDelegateHandle CancelPIEHandle;
	FDelegateHandle BackBufferHandle;
	FTSTicker::FDelegateHandle TickHandle;

	static constexpr int32 MaxRetainedStopped = 16;
};
