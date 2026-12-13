// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Chat/Providers/OpenAICompatProviderBase.h"

/**
 * NeoStack Cloud — managed inference through the NeoStack gateway.
 *
 * Wire format: standard OpenAI chat completions, served by the cloud
 * /api/v1 surface, which forwards to upstream providers via OpenRouter.
 * Managed inference billed to the NeoStack subscription.
 *
 * Auth: the signed-in user's NeoStack bearer — there is no pasted API key.
 * Streams and model discovery warm the token via the auth manager
 * (GetBearer) before reading the synchronous cache, so requests always carry
 * a fresh bearer.
 */
class FNeoStackCloudProvider : public FOpenAICompatProviderBase
{
public:
	// IChatProvider
	virtual FString GetId() const override          { return TEXT("neostack"); }
	virtual FString GetDisplayName() const override { return TEXT("NeoStack Cloud"); }
	virtual FString GetDescription() const override { return TEXT("Managed AI billed to your NeoStack subscription"); }

	virtual FChatProviderCapabilities GetCapabilities() const override;
	virtual bool SupportsImagesForModel(const FString& ModelId) const override;
	virtual TArray<FChatModelInfo> GetStaticModels() const override;

	/** Auth is the NeoStack sign-in, not a pasted key. */
	virtual bool RequiresApiKey() const override { return false; }
	virtual bool ValidateConfig(FString& OutError) const override;

	virtual bool SupportsModelDiscovery() const override { return true; }
	virtual void DiscoverModelsAsync(
		TFunction<void(TArray<FChatModelInfo>, FString)> Callback) override;

	/** Warms the NeoStack bearer, then delegates to the OpenAI-compat base. */
	virtual TSharedRef<IChatStreamHandle> StreamCompletion(
		const FChatRequest& Request,
		TSharedRef<IChatEventSink> Sink) override;

protected:
	// FOpenAICompatProviderBase
	virtual FString GetDefaultBaseUrl() const override;
	virtual FString GetDefaultModel() const override { return TEXT("auto"); }

	/** The bearer read by the base's header configuration — the auth manager's
	 *  cached access token (warmed by StreamCompletion/DiscoverModelsAsync). */
	virtual FString GetSettingsApiKey() const override;
	virtual void ConfigureHeaders(
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest,
		const FString& ApiKey) const override;

	virtual TArray<FChatModelInfo> ParseDiscoveryResponse(const FString& ResponseBody) const override;

	/** Vercel-normalized reasoning: top-level reasoning_effort string. */
	virtual void FormatReasoningParams(
		TSharedRef<FJsonObject> RequestBody,
		EReasoningEffort Effort) const override;

	/** True for models whose server catalog entry advertised reasoning
	 *  levels (family-prefix fallback before discovery lands). */
	virtual bool ModelSupportsReasoning(const FString& ModelId) const override;

private:
	/** Model ids whose /api/v1/models capabilities advertise reasoning/image
	 *  input. Filled during discovery parsing (game thread). */
	mutable TSet<FString> ReasoningModelIds;
	mutable TSet<FString> ImageModelIds;
};
