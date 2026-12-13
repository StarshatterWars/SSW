// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include <atomic>

namespace NeoStackClaudeDesktop
{
enum class EAction : uint8 { Connect, Open, ShowFile };
enum class EState : uint8 { Ready, Prepared, OpenRequested, FileShown, Cancelled, Failed };
struct FContext
{
	FString BundledDirectory, ResourceDirectory, ArtifactRoot;
	// Exact current discovery result, never a CLI or a command line.
	FString ClaudeExecutable;
};
struct FResult
{
	EState State = EState::Ready;
	FString Message, PackagePath, ReceiptPath, PackageSha256, Version;
	bool bPackageVerified = false;
	// Source validation failed; recovery is independent of localized diagnostic text.
	bool bBundleInvalid = false;
	// No field claims host installation, approval, auth, or editor connectivity.
};
using FWorker = TFunction<FResult(const FContext&, EAction, TFunctionRef<bool()>)>;
// Worker only. Canonical bundled inputs -> immutable cache + preparation receipt.
// Never reads/writes a client config, launches a CLI, or installs project skills.
FResult Run(const FContext&, EAction, TFunctionRef<bool()> IsCancelled);

class FOperation
{
public:
	~FOperation() { Shutdown(); }
	bool Start(NeoStackNativeChat::FNativeChatBackgroundJobs&, const FContext&, EAction, FWorker = {});
	bool Poll();
	void Cancel();
	void Shutdown();
	bool IsPending() const { return bPending; }
	bool IsCancelling() const { return bCancelling; }
	const FResult& GetResult() const { return Result; }
private:
	NeoStackNativeChat::FBackgroundJobScope Scope;
	TFuture<TOptional<FResult>> Future;
	TSharedPtr<std::atomic<bool>, ESPMode::ThreadSafe> Cancelled;
	FResult Result;
	double Deadline = 0;
	bool bPending = false, bCancelling = false, bStopped = false;
};
#if WITH_DEV_AUTOMATION_TESTS
// Actual bounded parser/ZIP writer/readback, no files, OS associations or apps.
bool BuildForTest(const TArray<uint8>& Catalog, const TArray<uint8>& Binary,
	const TArray<uint8>& ManifestTemplate, const TArray<uint8>& License,
	TArray<uint8>& Zip, FString& Error);
using FOpenForTest = TFunction<bool(const FString& Package, const FString& ExactApp)>;
FResult RunForTest(const FContext&, EAction, TFunctionRef<bool()>, FOpenForTest);
#endif
}
