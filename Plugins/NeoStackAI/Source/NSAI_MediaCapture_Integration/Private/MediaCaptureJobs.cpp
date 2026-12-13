#ifndef WITH_NSAI_MEDIACAPTURE_INTEGRATION
#define WITH_NSAI_MEDIACAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_MEDIACAPTURE_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.

#include "MediaCaptureJobs.h"

#include "Misc/EngineVersionComparison.h"
#include "Misc/CoreDelegates.h"
#include "HAL/PlatformTime.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Engine/TextureRenderTarget2D.h"
#include "PixelFormat.h"

#include "MediaOutput.h"
#include "MediaCapture.h"
#include "FileMediaOutput.h"
#include "MediaTexture.h"

#define NSAI_MEDIACAPTURE_HAS_MEDIA_TEXTURE (!UE_VERSION_OLDER_THAN(5, 8, 0))

namespace NSAIMediaCaptureJobs
{
	namespace
	{
		constexpr int32 MaxRetainedFinishedJobs = 32;
		constexpr int32 MaxOutputs = 64;

		struct FOutputRecord
		{
			int32 Id = 0;
			TStrongObjectPtr<UMediaOutput> Output;
		};

		struct FJobRecord
		{
			int32 Id = 0;
			int32 OutputId = 0;
			TStrongObjectPtr<UMediaCapture> Capture;
			TWeakObjectPtr<UMediaCapture> WeakCapture;
			FDelegateHandle StateHandle;
			FString OutputName;
			FString OutputClass;
			FString OutputDirectory;
			FString Source;
			FString LastState;
			FString Error;
			double StartTime = 0.0;
			double EndTime = 0.0;
			int32 StateChanges = 0;
			bool bFinished = false;
			bool bHasFinishedProcessing = false;
			/** Preserved after the strong reference is dropped. */
			FIntPoint DesiredSize = FIntPoint::ZeroValue;
			FString PixelFormat;
			/** Autostop safety net (see FJobSnapshot::bAutostopFallback). */
			bool bAutostop = false;
			int32 FramesToCapture = 0;
			int32 EndFrameTicks = 0;
			bool bAutostopFallback = false;
		};

		FDelegateHandle GEndFrameHandle;
		void EnsureEndFrameWatcher_NoLock();

		FCriticalSection GLock;
		TMap<int32, FOutputRecord> GOutputs;
		TMap<int32, FJobRecord> GJobs;
		int32 GNextOutputId = 1;
		int32 GNextJobId = 1;

		FString StateToString(EMediaCaptureState State)
		{
			switch (State)
			{
			case EMediaCaptureState::Error: return TEXT("Error");
			case EMediaCaptureState::Capturing: return TEXT("Capturing");
			case EMediaCaptureState::Preparing: return TEXT("Preparing");
			case EMediaCaptureState::StopRequested: return TEXT("StopRequested");
			case EMediaCaptureState::Stopped: return TEXT("Stopped");
			default: return TEXT("Unknown");
			}
		}

		bool IsTerminal(EMediaCaptureState State)
		{
			return State == EMediaCaptureState::Stopped || State == EMediaCaptureState::Error;
		}

		/** Refresh cached fields from the live capture (game thread). */
		void RefreshRecord_NoLock(FJobRecord& Record)
		{
			UMediaCapture* Capture = Record.WeakCapture.Get();
			if (!Capture)
			{
				return;
			}
			const EMediaCaptureState State = Capture->GetState();
			Record.LastState = StateToString(State);
			// UMediaCapture::PostCaptureCleanup resets the capture's DesiredSize once the capture
			// has stopped; keep the last live value so finished snapshots still report the size used.
			if (!IsTerminal(State))
			{
				Record.DesiredSize = Capture->GetDesiredSize();
			}
			Record.PixelFormat = GetPixelFormatString(Capture->GetDesiredPixelFormat());
			Record.bHasFinishedProcessing = Capture->HasFinishedProcessing();
			if (IsTerminal(State))
			{
				if (!Record.bFinished)
				{
					Record.bFinished = true;
					Record.EndTime = FPlatformTime::Seconds();
				}
				if (State == EMediaCaptureState::Error && Record.Error.IsEmpty())
				{
					Record.Error = TEXT("capture reported EMediaCaptureState::Error (see the Output Log for the MediaIO reason)");
				}
			}
		}

		/** Drop strong references of finished captures that have flushed, and bound the retained history. */
		void ReleaseFinished_NoLock()
		{
			for (TPair<int32, FJobRecord>& Pair : GJobs)
			{
				FJobRecord& Record = Pair.Value;
				RefreshRecord_NoLock(Record);
				if (Record.bFinished && Record.bHasFinishedProcessing && Record.Capture.IsValid())
				{
					if (UMediaCapture* Capture = Record.Capture.Get())
					{
						if (Record.StateHandle.IsValid())
						{
							Capture->OnStateChangedNative.Remove(Record.StateHandle);
							Record.StateHandle.Reset();
						}
					}
					Record.Capture.Reset();
				}
			}
			int32 Finished = 0;
			for (const TPair<int32, FJobRecord>& Pair : GJobs)
			{
				if (Pair.Value.bFinished && !Pair.Value.Capture.IsValid()) ++Finished;
			}
			if (Finished > MaxRetainedFinishedJobs)
			{
				TArray<int32> Ids;
				GJobs.GetKeys(Ids);
				Ids.Sort();
				for (int32 Id : Ids)
				{
					if (Finished <= MaxRetainedFinishedJobs) break;
					const FJobRecord* Record = GJobs.Find(Id);
					if (Record && Record->bFinished && !Record->Capture.IsValid())
					{
						GJobs.Remove(Id);
						--Finished;
					}
				}
			}
		}

		FJobSnapshot MakeSnapshot_NoLock(const FJobRecord& Record)
		{
			FJobSnapshot Snapshot;
			Snapshot.Id = Record.Id;
			Snapshot.State = Record.LastState;
			Snapshot.bFinished = Record.bFinished;
			Snapshot.bHasFinishedProcessing = Record.bHasFinishedProcessing;
			Snapshot.bCaptureAlive = Record.Capture.IsValid();
			Snapshot.DesiredSize = Record.DesiredSize;
			Snapshot.PixelFormat = Record.PixelFormat;
			Snapshot.bAutostopFallback = Record.bAutostopFallback;
			Snapshot.OutputName = Record.OutputName;
			Snapshot.OutputClass = Record.OutputClass;
			Snapshot.OutputId = Record.OutputId;
			Snapshot.OutputDirectory = Record.OutputDirectory;
			Snapshot.Source = Record.Source;
			const double End = Record.bFinished && Record.EndTime > 0.0 ? Record.EndTime : FPlatformTime::Seconds();
			Snapshot.ElapsedSeconds = End - Record.StartTime;
			Snapshot.StateChanges = Record.StateChanges;
			Snapshot.Error = Record.Error;
			return Snapshot;
		}
	}

	bool IsSupported()
	{
		return true;
	}

	int32 RegisterOutput(UMediaOutput* Output)
	{
		if (!Output)
		{
			return 0;
		}
		FScopeLock Lock(&GLock);
		if (GOutputs.Num() >= MaxOutputs)
		{
			return 0;
		}
		const int32 Id = GNextOutputId++;
		FOutputRecord& Record = GOutputs.Add(Id);
		Record.Id = Id;
		Record.Output.Reset(Output);
		return Id;
	}

	UMediaOutput* FindOutput(int32 OutputId)
	{
		FScopeLock Lock(&GLock);
		const FOutputRecord* Record = GOutputs.Find(OutputId);
		return Record ? Record->Output.Get() : nullptr;
	}

	bool ReleaseOutput(int32 OutputId, FString& OutError)
	{
		FScopeLock Lock(&GLock);
		FOutputRecord* Record = GOutputs.Find(OutputId);
		if (!Record)
		{
			OutError = FString::Printf(TEXT("unknown output id %d"), OutputId);
			return false;
		}
		for (TPair<int32, FJobRecord>& Pair : GJobs)
		{
			RefreshRecord_NoLock(Pair.Value);
			if (Pair.Value.OutputId == OutputId && !Pair.Value.bFinished)
			{
				OutError = FString::Printf(TEXT("output %d is in use by running capture job %d; stop it first"), OutputId, Pair.Key);
				return false;
			}
		}
		GOutputs.Remove(OutputId);
		return true;
	}

	TArray<int32> ListOutputIds()
	{
		FScopeLock Lock(&GLock);
		TArray<int32> Ids;
		GOutputs.GetKeys(Ids);
		Ids.Sort();
		return Ids;
	}

	namespace
	{
		/**
		 * UMediaCapture::ProcessCapture_GameThread only autostops on an exact
		 * CaptureRequestCount == NumberOfFramesToCapture match (MediaCapture.cpp:1313); a frame
		 * skipped by the engine (expensive-task skip, overrun) leaves the capture running forever.
		 * This watcher counts end-of-frame ticks per autostop job and stops the capture itself
		 * once twice the requested frame count plus a small grace has elapsed.
		 */
		void EnsureEndFrameWatcher_NoLock()
		{
			if (GEndFrameHandle.IsValid())
			{
				return;
			}
			GEndFrameHandle = FCoreDelegates::OnEndFrame.AddLambda([]()
			{
				TArray<TStrongObjectPtr<UMediaCapture>> ToStop;
				{
					FScopeLock Lock(&GLock);
					for (TPair<int32, FJobRecord>& Pair : GJobs)
					{
						FJobRecord& Record = Pair.Value;
						UMediaCapture* Capture = Record.Capture.Get();
						if (!Record.bAutostop || Record.bFinished || !Capture)
						{
							continue;
						}
						if (Capture->GetState() != EMediaCaptureState::Capturing)
						{
							continue;
						}
						++Record.EndFrameTicks;
						// Frames actually captured lag the request count by the pipeline depth; give the
						// engine's own autostop several times the requested count before stepping in.
						const int32 Budget = Record.FramesToCapture * 4 + 60;
						if (Record.EndFrameTicks > Budget)
						{
							Record.bAutostopFallback = true;
							ToStop.Add(Record.Capture);
						}
					}
				}
				for (TStrongObjectPtr<UMediaCapture>& Capture : ToStop)
				{
					if (Capture.IsValid())
					{
						Capture->StopCapture(true);
					}
				}
			});
		}
	}

	int32 Start(int32 OutputId, const FStartSource& Source, const FMediaCaptureOptions& Options, FString& OutError)
	{
		check(IsInGameThread());
		UMediaOutput* Output = FindOutput(OutputId);
		if (!Output)
		{
			OutError = FString::Printf(TEXT("unknown output id %d (create one with media_capture_create_output)"), OutputId);
			return 0;
		}
		FString Reason;
		if (!Output->Validate(Reason))
		{
			OutError = FString::Printf(TEXT("output failed validation: %s"), *Reason);
			return 0;
		}
		switch (Source.Kind)
		{
		case ESourceKind::RenderTarget:
			if (!Source.RenderTarget)
			{
				OutError = TEXT("render target is null");
				return 0;
			}
			if (Source.RenderTarget->SizeX <= 0 || Source.RenderTarget->SizeY <= 0 || !Source.RenderTarget->GetResource())
			{
				OutError = FString::Printf(TEXT("render target '%s' is not initialised (no size or resource)"), *Source.RenderTarget->GetPathName());
				return 0;
			}
			break;
		case ESourceKind::MediaTexture:
#if NSAI_MEDIACAPTURE_HAS_MEDIA_TEXTURE
			if (!Source.MediaTexture)
			{
				OutError = TEXT("media texture is null");
				return 0;
			}
#else
			OutError = TEXT("unsupported: UMediaCapture::CaptureMediaTexture needs UE 5.8+");
			return 0;
#endif
			break;
		case ESourceKind::ActiveViewport:
			break;
		}

		UMediaCapture* Capture = Output->CreateMediaCapture();
		if (!Capture)
		{
			OutError = FString::Printf(TEXT("%s::CreateMediaCapture returned nullptr"), *Output->GetClass()->GetName());
			return 0;
		}

		int32 JobId = 0;
		{
			FScopeLock Lock(&GLock);
			ReleaseFinished_NoLock();
			JobId = GNextJobId++;
			FJobRecord& Record = GJobs.Add(JobId);
			Record.Id = JobId;
			Record.OutputId = OutputId;
			Record.Capture.Reset(Capture);
			Record.WeakCapture = Capture;
			Record.OutputName = Output->GetName();
			Record.OutputClass = Output->GetClass()->GetName();
			if (const UFileMediaOutput* FileOutput = Cast<UFileMediaOutput>(Output))
			{
				Record.OutputDirectory = FileOutput->FilePath.Path;
			}
			Record.Source = Source.Description;
			Record.StartTime = FPlatformTime::Seconds();
			Record.LastState = TEXT("Preparing");
			Record.bAutostop = Options.bAutostopOnCapture && Options.NumberOfFramesToCapture > 0;
			Record.FramesToCapture = Options.NumberOfFramesToCapture;
			if (Record.bAutostop)
			{
				EnsureEndFrameWatcher_NoLock();
			}
			Record.StateHandle = Capture->OnStateChangedNative.AddLambda([JobId]()
			{
				FScopeLock InnerLock(&GLock);
				if (FJobRecord* Inner = GJobs.Find(JobId))
				{
					Inner->StateChanges++;
					RefreshRecord_NoLock(*Inner);
				}
			});
		}

		bool bStarted = false;
		switch (Source.Kind)
		{
		case ESourceKind::RenderTarget:
			bStarted = Capture->CaptureTextureRenderTarget2D(Source.RenderTarget, Options);
			break;
		case ESourceKind::ActiveViewport:
			bStarted = Capture->CaptureActiveSceneViewport(Options);
			break;
		case ESourceKind::MediaTexture:
#if NSAI_MEDIACAPTURE_HAS_MEDIA_TEXTURE
			bStarted = Capture->CaptureMediaTexture(Source.MediaTexture, Options, Source.Rotation, Source.Scale);
#endif
			break;
		}

		if (!bStarted)
		{
			Capture->StopCapture(false);
			FScopeLock Lock(&GLock);
			if (FJobRecord* Record = GJobs.Find(JobId))
			{
				Record->Capture->OnStateChangedNative.Remove(Record->StateHandle);
				Record->StateHandle.Reset();
				Record->Capture.Reset();
			}
			GJobs.Remove(JobId);
			OutError = Source.Kind == ESourceKind::ActiveViewport
				? TEXT("CaptureActiveSceneViewport returned false (needs a scene viewport: Standalone or New Editor Window PIE; the level editor viewport does not qualify)")
				: TEXT("capture start returned false (see the Output Log: size/pixel-format mismatch or output rejected the source)");
			return 0;
		}

		{
			FScopeLock Lock(&GLock);
			if (FJobRecord* Record = GJobs.Find(JobId))
			{
				RefreshRecord_NoLock(*Record);
			}
		}
		return JobId;
	}

	bool GetSnapshot(int32 JobId, FJobSnapshot& OutSnapshot)
	{
		FScopeLock Lock(&GLock);
		FJobRecord* Record = GJobs.Find(JobId);
		if (!Record)
		{
			return false;
		}
		if (IsInGameThread())
		{
			ReleaseFinished_NoLock();
			Record = GJobs.Find(JobId);
			if (!Record)
			{
				return false;
			}
		}
		OutSnapshot = MakeSnapshot_NoLock(*Record);
		return true;
	}

	bool Stop(int32 JobId, bool bAllowPendingFrame, FString& OutError)
	{
		check(IsInGameThread());
		UMediaCapture* Capture = nullptr;
		{
			FScopeLock Lock(&GLock);
			FJobRecord* Record = GJobs.Find(JobId);
			if (!Record)
			{
				OutError = FString::Printf(TEXT("unknown capture job id %d"), JobId);
				return false;
			}
			RefreshRecord_NoLock(*Record);
			if (Record->bFinished)
			{
				OutError = FString::Printf(TEXT("capture job %d already finished (%s)"), JobId, *Record->LastState);
				return false;
			}
			Capture = Record->WeakCapture.Get();
		}
		if (!Capture)
		{
			OutError = FString::Printf(TEXT("capture job %d has no live capture object"), JobId);
			return false;
		}
		Capture->StopCapture(bAllowPendingFrame);
		FScopeLock Lock(&GLock);
		if (FJobRecord* Record = GJobs.Find(JobId))
		{
			RefreshRecord_NoLock(*Record);
		}
		return true;
	}

	bool UpdateRenderTarget(int32 JobId, UTextureRenderTarget2D* RenderTarget, FString& OutError)
	{
		check(IsInGameThread());
		if (!RenderTarget)
		{
			OutError = TEXT("render target is null");
			return false;
		}
		UMediaCapture* Capture = FindCapture(JobId);
		if (!Capture)
		{
			OutError = FString::Printf(TEXT("unknown or finished capture job id %d"), JobId);
			return false;
		}
		if (!Capture->UpdateTextureRenderTarget2D(RenderTarget))
		{
			OutError = TEXT("UpdateTextureRenderTarget2D returned false (size/format must match the running capture)");
			return false;
		}
		return true;
	}

	UMediaCapture* FindCapture(int32 JobId)
	{
		FScopeLock Lock(&GLock);
		const FJobRecord* Record = GJobs.Find(JobId);
		return Record ? Record->WeakCapture.Get() : nullptr;
	}

	TArray<FJobSnapshot> List()
	{
		FScopeLock Lock(&GLock);
		if (IsInGameThread())
		{
			ReleaseFinished_NoLock();
		}
		TArray<int32> Ids;
		GJobs.GetKeys(Ids);
		Ids.Sort();
		TArray<FJobSnapshot> Result;
		for (int32 Id : Ids)
		{
			Result.Add(MakeSnapshot_NoLock(GJobs[Id]));
		}
		return Result;
	}

	void Shutdown()
	{
		TArray<TStrongObjectPtr<UMediaCapture>> ToStop;
		{
			FScopeLock Lock(&GLock);
			for (TPair<int32, FJobRecord>& Pair : GJobs)
			{
				if (UMediaCapture* Capture = Pair.Value.Capture.Get())
				{
					if (Pair.Value.StateHandle.IsValid())
					{
						Capture->OnStateChangedNative.Remove(Pair.Value.StateHandle);
						Pair.Value.StateHandle.Reset();
					}
					ToStop.Add(Pair.Value.Capture);
				}
			}
			GJobs.Empty();
			GOutputs.Empty();
			if (GEndFrameHandle.IsValid())
			{
				FCoreDelegates::OnEndFrame.Remove(GEndFrameHandle);
				GEndFrameHandle.Reset();
			}
		}
		for (TStrongObjectPtr<UMediaCapture>& Capture : ToStop)
		{
			if (Capture.IsValid() && !IsTerminal(Capture->GetState()))
			{
				Capture->StopCapture(false);
			}
		}
		ToStop.Empty();
	}
}

#endif
