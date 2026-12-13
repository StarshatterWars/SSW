// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/RuntimeInstall.h"

#include "Auth/SignedToken.h"
#include "Dom/JsonObject.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <atomic>

// The production side of NeoStackRuntimeInstall::FHost. Everything here runs
// on the install worker and blocks it; completion is delivered on the HTTP
// thread so nothing depends on the game thread ticking. Tests never come
// here: they supply their own FHost.
namespace NeoStackRuntimeInstall
{
namespace
{
	/** A whole install is a dozen megabytes; a link that cannot move that in
	 *  this long is reported as a timeout rather than left hanging. */
	constexpr float TotalTimeoutSeconds = 20.0f * 60.0f;
	constexpr float ActivityTimeoutSeconds = 45.0f;
	constexpr int32 MaxErrorBodyBytes = 4096;

	/**
	 * Receives a response body into a new file or into memory, never past
	 * MaxBytes. Setting the archive's error flag is how the HTTP layer is told
	 * to stop (FHttpRequestCommon::PassReceivedDataToStream). Serialize runs on
	 * the HTTP thread.
	 */
	class FBoundedBodyArchive final : public FArchive
	{
	public:
		FBoundedBodyArchive(const FString& Destination, int64 InMaxBytes, TFunction<bool()> InIsCancelled, TFunction<void(int64)> InOnBytes)
			: MaxBytes(InMaxBytes), IsCancelled(MoveTemp(InIsCancelled)), OnBytes(MoveTemp(InOnBytes))
		{
			SetIsSaving(true);
			if (!Destination.IsEmpty())
			{
				// Create-new: a file that is already there is somebody else's.
				File.Reset(IFileManager::Get().CreateFileWriter(*Destination, FILEWRITE_NoReplaceExisting | FILEWRITE_Silent));
				bToFile = true;
				if (!File) { bWriteFailed = true; SetError(); }
			}
		}

		virtual void Serialize(void* Data, int64 Length) override
		{
			if (IsError() || Length <= 0) return;
			if (IsCancelled && IsCancelled()) { bCancelled = true; SetError(); return; }
			if (Written + Length > MaxBytes) { bTooLarge = true; SetError(); return; }
			if (bToFile)
			{
				File->Serialize(Data, Length);
				if (File->IsError()) { bWriteFailed = true; SetError(); return; }
			}
			else
			{
				Memory.Append(static_cast<const uint8*>(Data), int32(Length));
			}
			Written += Length;
			if (OnBytes) OnBytes(Written);
		}

		/** Flush and close; false when the file could not be completed. */
		bool Finish()
		{
			if (!File) return !bToFile;
			const bool bClosed = File->Close();
			File.Reset();
			if (!bClosed) bWriteFailed = true;
			return bClosed;
		}

		int64 MaxBytes = 0;
		int64 Written = 0;
		bool bToFile = false;
		bool bTooLarge = false;
		bool bWriteFailed = false;
		bool bCancelled = false;
		TArray<uint8> Memory;

	private:
		TUniquePtr<FArchive> File;
		TFunction<bool()> IsCancelled;
		TFunction<void(int64)> OnBytes;
	};

	FString ErrorCodeFrom(const TArray<uint8>& Body)
	{
		FString Code;
		if (Body.Num() > 0 && Body.Num() <= MaxErrorBodyBytes)
		{
			const TSharedPtr<FJsonObject> Parsed = NeoStackSignedToken::ParsePayload(Body);
			if (Parsed.IsValid()) Parsed->TryGetStringField(TEXT("code"), Code);
		}
		return Code;
	}

	FHttpOutcome Fetch(const FString& Url, const FString& Destination, int64 MaxBytes, TFunctionRef<bool()> IsCancelled,
		TFunction<void(int64)> OnBytes)
	{
		FHttpOutcome Outcome;
		// An error body must still fit when the expected file is tiny.
		const int64 Bound = FMath::Max<int64>(MaxBytes, MaxErrorBodyBytes);
		std::atomic<bool> bStop{ false };
		const TSharedRef<FBoundedBodyArchive> Body = MakeShared<FBoundedBodyArchive>(Destination, Bound,
			[&bStop]() { return bStop.load(); }, MoveTemp(OnBytes));
		if (Body->bWriteFailed)
		{
			Outcome.bWriteFailed = true;
			return Outcome;
		}

		FEvent* Done = FPlatformProcess::GetSynchEventFromPool(/*bIsManualReset*/ true);
		struct FCompletion { bool bResponded = false; int32 Status = 0; EHttpFailureReason Reason = EHttpFailureReason::None; };
		const TSharedRef<FCompletion, ESPMode::ThreadSafe> Completion = MakeShared<FCompletion, ESPMode::ThreadSafe>();

		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(Url);
		Request->SetVerb(TEXT("GET"));
		Request->SetHeader(TEXT("Accept"), Destination.IsEmpty() ? TEXT("application/json") : TEXT("application/octet-stream"));
		Request->SetTimeout(TotalTimeoutSeconds);
		Request->SetActivityTimeout(ActivityTimeoutSeconds);
		// Not the game thread: this worker blocks on Done, and the editor may
		// be modal or shutting down while an install runs.
		Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
		Request->SetResponseBodyReceiveStream(Body);
		Request->OnProcessRequestComplete().BindLambda(
			[Completion, Done](FHttpRequestPtr Finished, FHttpResponsePtr Response, bool bConnected)
			{
				Completion->bResponded = bConnected && Response.IsValid() && Response->GetResponseCode() > 0;
				Completion->Status = Response.IsValid() ? Response->GetResponseCode() : 0;
				Completion->Reason = Finished.IsValid() ? Finished->GetFailureReason() : EHttpFailureReason::Other;
				Done->Trigger();
			});
		if (!Request->ProcessRequest())
		{
			FPlatformProcess::ReturnSynchEventToPool(Done);
			Body->Finish();
			return Outcome;
		}
		bool bCancelRequested = false;
		while (!Done->Wait(100))
		{
			if (!bCancelRequested && IsCancelled())
			{
				bCancelRequested = true;
				bStop.store(true);
				Request->CancelRequest();
			}
		}
		FPlatformProcess::ReturnSynchEventToPool(Done);
		const bool bClosed = Body->Finish();

		Outcome.Status = Completion->Status;
		Outcome.bCancelled = bCancelRequested || Body->bCancelled || Completion->Reason == EHttpFailureReason::Cancelled;
		Outcome.bTimedOut = !Outcome.bCancelled && Completion->Reason == EHttpFailureReason::TimedOut;
		Outcome.bTooLarge = Body->bTooLarge || (Outcome.Status == 200 && Body->Written > MaxBytes);
		Outcome.bWriteFailed = Body->bWriteFailed || !bClosed;
		// A body we cut off ourselves still came from a server that answered.
		Outcome.bResponded = Completion->bResponded || (Outcome.Status > 0 && (Outcome.bTooLarge || Outcome.bWriteFailed));

		if (Destination.IsEmpty())
		{
			if (Outcome.Status == 200 && !Outcome.bTooLarge)
			{
				const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Body->Memory.GetData()), Body->Memory.Num());
				Outcome.Body = FString(Text.Length(), Text.Get());
			}
			else
			{
				Outcome.ErrorCode = ErrorCodeFrom(Body->Memory);
			}
		}
		else if (Outcome.Status != 200 || Outcome.bCancelled || Outcome.bTimedOut || !Outcome.bResponded)
		{
			// What landed in the file is an error body or a fragment.
			TArray<uint8> ErrorBody;
			if (Outcome.Status != 200 && IFileManager::Get().FileSize(*Destination) <= MaxErrorBodyBytes)
			{
				FFileHelper::LoadFileToArray(ErrorBody, *Destination, FILEREAD_Silent);
			}
			Outcome.ErrorCode = ErrorCodeFrom(ErrorBody);
			IFileManager::Get().Delete(*Destination, false, true, true);
		}
		return Outcome;
	}

	/** Runs Path with Arguments and returns what it printed, or false when it
	 *  did not start or did not exit within ten seconds. */
	bool RunBriefly(const FString& Path, const TCHAR* Arguments, FString& OutText, int32& OutExitCode)
	{
		void* ReadPipe = nullptr;
		void* WritePipe = nullptr;
		if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe)) return false;
		FProcHandle Process = FPlatformProcess::CreateProc(*Path, Arguments, /*Detached*/ false, /*Hidden*/ true,
			/*ReallyHidden*/ true, nullptr, 0, *FPaths::GetPath(Path), WritePipe, nullptr);
		if (!Process.IsValid())
		{
			FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
			return false;
		}
		FString Output;
		OutText.Reset();
		OutExitCode = -1;
		const double Deadline = FPlatformTime::Seconds() + 10.0;
		while (FPlatformProcess::IsProcRunning(Process) && FPlatformTime::Seconds() < Deadline)
		{
			Output += FPlatformProcess::ReadPipe(ReadPipe);
			FPlatformProcess::Sleep(0.02f);
		}
		int32 ExitCode = -1;
		bool bExited = !FPlatformProcess::IsProcRunning(Process) && FPlatformProcess::GetProcReturnCode(Process, &ExitCode);
		if (!bExited) FPlatformProcess::TerminateProc(Process, /*KillTree*/ true);
		Output += FPlatformProcess::ReadPipe(ReadPipe);
		FPlatformProcess::CloseProc(Process);
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
		OutText = Output;
		OutExitCode = ExitCode;
		return bExited;
	}

	/**
	 * Both executables must actually start. `neostack-bridge --version` exits 0
	 * and names itself. The agent host has no version flag; `--help` makes it
	 * print its usage and leave, which is all this needs to know: that the
	 * operating system will run it.
	 */
	bool ProbeExecutables(const FString& HostPath, const FString& BridgePath)
	{
		FString Text;
		int32 ExitCode = -1;
		if (!RunBriefly(BridgePath, TEXT("--version"), Text, ExitCode) || ExitCode != 0
			|| !Text.TrimStartAndEnd().StartsWith(TEXT("neostack-bridge "), ESearchCase::CaseSensitive))
		{
			return false;
		}
		return RunBriefly(HostPath, TEXT("--help"), Text, ExitCode) && Text.Contains(TEXT("neostack-agent-hostd"), ESearchCase::CaseSensitive);
	}
}

FHost MakeDefaultHost()
{
	FHost Host;
	Host.GetText = [](const FString& Url, int32 MaxBytes, TFunctionRef<bool()> IsCancelled)
	{
		return Fetch(Url, FString(), MaxBytes, IsCancelled, nullptr);
	};
	Host.Download = [](const FString& Url, const FString& Destination, int64 MaxBytes, TFunctionRef<bool()> IsCancelled,
		TFunctionRef<void(int64)> OnBytes)
	{
		// Fetch blocks until the request is finished, so the reference
		// outlives every call made through this copy.
		return Fetch(Url, Destination, MaxBytes, IsCancelled, [&OnBytes](int64 Bytes) { OnBytes(Bytes); });
	};
	Host.ProbeExecutables = [](const FString& HostPath, const FString& BridgePath) { return ProbeExecutables(HostPath, BridgePath); };
	Host.FreeDiskBytes = [](const FString& Directory) -> int64
	{
		uint64 Total = 0, Free = 0;
		return FPlatformMisc::GetDiskTotalAndFreeSpace(Directory, Total, Free) ? int64(FMath::Min<uint64>(Free, uint64(MAX_int64))) : -1;
	};
	return Host;
}
}
