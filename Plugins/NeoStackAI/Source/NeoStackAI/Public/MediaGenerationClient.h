// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
namespace NeoStackAuthAsync { class FRequestOwner; }

/**
 * Authenticated client for durable NeoStack Cloud media jobs.
 *
 * The Gateway is the only generation backend. Provider credentials, polling,
 * cost accounting, and retries never enter the editor process.
 */
class NEOSTACKAI_API FMediaGenerationClient
{
public:
	using FResponse = TFunction<void(bool bOk, const FString& Json, const FString& Error)>;

	static FMediaGenerationClient& Get();

	void FetchModels(FResponse Done);
	void ListJobs(FResponse Done);
	void SubmitJob(const FString& ModelId, const TSharedRef<FJsonObject>& Input, FResponse Done);
	/** Worker-prepared UTF-8 JSON; aggregate pending upload bytes are capped at 20 MiB. */
	void SubmitPreparedJob(TArray<uint8>&& Utf8Json, FResponse Done);
	void GetJob(const FString& JobId, FResponse Done);
	void CancelJob(const FString& JobId, FResponse Done);
	/** Module teardown only, on GT, before auth shutdown. Never cancel cloud jobs. */
	void Shutdown();

private:
	void Request(
		const FString& Verb,
		const FString& Path,
		const TSharedPtr<FJsonObject>& Body,
		FResponse Done,
		TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> PreparedBody = {});
	void Resolve(uint64 Id, bool bOk, const FString& Json, const FString& Error);
	TSharedPtr<NeoStackAuthAsync::FRequestOwner> HttpRequests;
	TMap<uint64, FResponse> Pending;
	TMap<uint64, int32> PendingUploadSizes;
	int32 PendingUploadBytes = 0;
	uint64 NextRequest = 0;
	bool bStopped = false;
};
