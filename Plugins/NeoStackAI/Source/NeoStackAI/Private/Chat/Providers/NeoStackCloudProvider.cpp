// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Chat/Providers/NeoStackCloudProvider.h"

#include "ACPSettings.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"

#include "Async/Async.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	/**
	 * Stream handle returned before the bearer warm-up completes. Wraps the
	 * real handle once the base stream starts; Cancel() before that point
	 * simply prevents the start.
	 */
	class FNeoStackDeferredStreamHandle : public IChatStreamHandle
	{
	public:
		virtual void Cancel() override
		{
			bCancelled = true;
			if (Inner.IsValid())
			{
				Inner->Cancel();
			}
		}

		virtual bool IsActive() const override
		{
			if (bCancelled || bFailed)
			{
				return false;
			}
			return Inner.IsValid() ? Inner->IsActive() : true; // pending start
		}

		bool bCancelled = false;
		bool bFailed = false;
		TSharedPtr<IChatStreamHandle> Inner;
	};
}

FString FNeoStackCloudProvider::GetDefaultBaseUrl() const
{
	return FNeoGatewayClient::GatewayUrl() + TEXT("/api/v1");
}

FString FNeoStackCloudProvider::GetSettingsApiKey() const
{
	// The "key" is the signed-in user's NeoStack bearer. Callers that lead to
	// this (StreamCompletion, DiscoverModelsAsync) warm it via GetBearer
	// first, so the cache is fresh whenever the user is signed in.
	return FNeoStackAIModule::GetAuthManager().GetCachedBearer();
}

bool FNeoStackCloudProvider::ValidateConfig(FString& OutError) const
{
	if (FNeoStackAIModule::GetAuthManager().GetState().Status != ENeoStackAuthStatus::SignedIn)
	{
		OutError = TEXT("Sign in with NeoStack (Settings > Chat & Agents > Chat Providers) to use NeoStack Cloud.");
		return false;
	}
	return true;
}

FChatProviderCapabilities FNeoStackCloudProvider::GetCapabilities() const
{
	FChatProviderCapabilities Caps = FOpenAICompatProviderBase::GetCapabilities();
	// Per-model gating happens via ModelSupportsReasoning / the discovery
	// payload's reasoning_levels; the provider-level flag just enables the
	// effort-selector plumbing.
	Caps.bSupportsReasoning = true;
	// The provider accepts images, but individual models may not. The session
	// asks SupportsImagesForModel before uploading an attachment.
	Caps.bSupportsImages = true;
	return Caps;
}

bool FNeoStackCloudProvider::SupportsImagesForModel(const FString& ModelId) const
{
	return ModelId == TEXT("auto") || ImageModelIds.Contains(ModelId) ||
		ModelId == TEXT("mimo-v2.5") ||
		ModelId == TEXT("minimax-m3") ||
		ModelId == TEXT("kimi-k3") ||
		ModelId == TEXT("grok-4.5");
}

void FNeoStackCloudProvider::ConfigureHeaders(
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> HttpRequest,
	const FString& ApiKey) const
{
	FOpenAICompatProviderBase::ConfigureHeaders(HttpRequest, ApiKey);
	const FString OrgId = FNeoStackAIModule::GetAuthManager().GetActiveOrgId();
	if (!OrgId.IsEmpty())
	{
		HttpRequest->SetHeader(TEXT("x-neostack-org"), OrgId);
	}
}

void FNeoStackCloudProvider::FormatReasoningParams(
	TSharedRef<FJsonObject> RequestBody,
	EReasoningEffort Effort) const
{
	// The gateway accepts the OpenAI-style field.
	RequestBody->SetStringField(TEXT("reasoning_effort"), ChatTypes::ReasoningEffortToString(Effort));
}

bool FNeoStackCloudProvider::ModelSupportsReasoning(const FString& ModelId) const
{
	if (ReasoningModelIds.Contains(ModelId))
	{
		return true;
	}
	return ModelId == TEXT("auto") ||
		ModelId == TEXT("deepseek-v4-pro") ||
		ModelId == TEXT("mimo-v2.5") ||
		ModelId == TEXT("minimax-m3") ||
		ModelId == TEXT("kimi-k3") ||
		ModelId == TEXT("grok-4.5");
}

TArray<FChatModelInfo> FNeoStackCloudProvider::GetStaticModels() const
{
	// Static fallback mirroring the server catalog — live
	// discovery replaces this the moment /api/v1/models responds, and the
	// server list (org policy applied) always wins.
	TArray<FChatModelInfo> Models;

	auto Add = [&](const TCHAR* Id, const TCHAR* Name, const TCHAR* Desc, bool bImages)
	{
		FChatModelInfo M;
		M.ModelId = Id;
		M.DisplayName = Name;
		M.Description = Desc;
		M.ProviderId = GetId();
		M.ProviderDisplayName = GetDisplayName();
		M.bSupportsReasoning = true;
		M.bSupportsImages = bImages;
		M.bSupportsTools = true;
		Models.Add(MoveTemp(M));
	};

	Add(TEXT("auto"), TEXT("Auto"), TEXT("Selects the best enabled model for the request."), true);
	Add(TEXT("deepseek-v4-pro"), TEXT("DeepSeek V4 Pro"), TEXT("Default low-cost model for coding and agentic text tasks."), false);
	Add(TEXT("mimo-v2.5"), TEXT("MiMo V2.5"), TEXT("Low-cost multimodal model for agentic work, images, and video."), true);
	Add(TEXT("minimax-m3"), TEXT("MiniMax M3"), TEXT("Balanced long-context model for coding and agentic tasks."), true);
	Add(TEXT("kimi-k3"), TEXT("Kimi K3"), TEXT("Premium multimodal model for long-horizon coding and reasoning."), true);
	Add(TEXT("grok-4.5"), TEXT("Grok 4.5"), TEXT("Premium fast model for coding, visual work, and structured agents."), true);

	return Models;
}

TArray<FChatModelInfo> FNeoStackCloudProvider::ParseDiscoveryResponse(const FString& ResponseBody) const
{
	TArray<FChatModelInfo> Models;

	TSharedPtr<FJsonObject> JsonRoot;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ResponseBody);
	if (!FJsonSerializer::Deserialize(Reader, JsonRoot) || !JsonRoot.IsValid())
	{
		return Models;
	}

	const TArray<TSharedPtr<FJsonValue>>* DataArray;
	if (!JsonRoot->TryGetArrayField(TEXT("data"), DataArray))
	{
		return Models;
	}

	for (const TSharedPtr<FJsonValue>& ModelVal : *DataArray)
	{
		const TSharedPtr<FJsonObject> ModelObj = ModelVal->AsObject();
		if (!ModelObj.IsValid()) continue;

		FChatModelInfo Info;
		ModelObj->TryGetStringField(TEXT("id"), Info.ModelId);
		if (Info.ModelId.IsEmpty()) continue;

		if (!ModelObj->TryGetStringField(TEXT("name"), Info.DisplayName) || Info.DisplayName.IsEmpty())
		{
			Info.DisplayName = Info.ModelId;
		}
		ModelObj->TryGetStringField(TEXT("description"), Info.Description);

		Info.ProviderId = GetId();
		Info.ProviderDisplayName = GetDisplayName();

		bool bSupportsReasoning = false;
		bool bSupportsImages = false;
		bool bSupportsTools = true;
		const TSharedPtr<FJsonObject>* Capabilities = nullptr;
		if (ModelObj->TryGetObjectField(TEXT("capabilities"), Capabilities) &&
			Capabilities && Capabilities->IsValid())
		{
			(*Capabilities)->TryGetBoolField(TEXT("reasoning"), bSupportsReasoning);
			(*Capabilities)->TryGetBoolField(TEXT("tools"), bSupportsTools);
			const TArray<TSharedPtr<FJsonValue>>* Inputs = nullptr;
			if ((*Capabilities)->TryGetArrayField(TEXT("input"), Inputs) && Inputs)
			{
				bSupportsImages = Inputs->ContainsByPredicate([](const TSharedPtr<FJsonValue>& Value)
				{
					return Value.IsValid() && Value->Type == EJson::String &&
						Value->AsString() == TEXT("image");
				});
			}
		}
		Info.bSupportsReasoning = bSupportsReasoning;
		Info.bSupportsImages = bSupportsImages;
		Info.bSupportsTools = bSupportsTools;
		if (bSupportsReasoning)
		{
			ReasoningModelIds.Add(Info.ModelId);
		}
		else
		{
			ReasoningModelIds.Remove(Info.ModelId);
		}
		if (bSupportsImages)
		{
			ImageModelIds.Add(Info.ModelId);
		}
		else
		{
			ImageModelIds.Remove(Info.ModelId);
		}

		Models.Add(MoveTemp(Info));
	}

	Models.Sort([](const FChatModelInfo& A, const FChatModelInfo& B)
	{
		return A.DisplayName < B.DisplayName;
	});

	return Models;
}

void FNeoStackCloudProvider::DiscoverModelsAsync(TFunction<void(TArray<FChatModelInfo>, FString)> Callback)
{
	// Warm the bearer, then fetch. Runs the fetch regardless of warm outcome —
	// the empty-bearer branch produces the "sign in" message for the UI.
	auto Fetch = [this, Callback]()
	{
		const FString Bearer = FNeoStackAIModule::GetAuthManager().GetCachedBearer();
		if (Bearer.IsEmpty())
		{
			Callback({}, TEXT("Sign in with NeoStack to discover models."));
			return;
		}

		FString BaseUrl = GetSettingsBaseUrlOverride();
		if (BaseUrl.IsEmpty())
		{
			BaseUrl = GetDefaultBaseUrl();
		}
		const FString Url = BaseUrl + GetModelsPath();

		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
		Req->SetURL(Url);
		Req->SetVerb(TEXT("GET"));
		Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		ConfigureHeaders(Req, Bearer);

		Req->OnProcessRequestComplete().BindLambda(
			[this, Callback](FHttpRequestPtr /*Request*/, FHttpResponsePtr Response, bool bOk)
			{
				if (!bOk || !Response.IsValid() || Response->GetResponseCode() != 200)
				{
					const int32 Code = Response.IsValid() ? Response->GetResponseCode() : -1;
					const FString Err = FString::Printf(
						TEXT("NeoStack Cloud /models fetch failed (HTTP %d)"), Code);
					UE_LOG(LogNeoStackAI, Warning, TEXT("%s"), *Err);
					Callback({}, Err);
					return;
				}

				TArray<FChatModelInfo> Models = ParseDiscoveryResponse(Response->GetContentAsString());
				UE_LOG(LogNeoStackAI, Log,
					TEXT("NeoStack Cloud: discovered %d models"), Models.Num());
				Callback(MoveTemp(Models), FString());
			});

		if (!Req->ProcessRequest())
		{
			Callback({}, TEXT("Failed to initiate NeoStack Cloud /models request"));
		}
	};

	if (IsInGameThread())
	{
		FNeoStackAIModule::GetAuthManager().GetBearer([Fetch](bool, const FString&) { Fetch(); });
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, [Fetch]()
		{
			FNeoStackAIModule::GetAuthManager().GetBearer([Fetch](bool, const FString&) { Fetch(); });
		});
	}
}

TSharedRef<IChatStreamHandle> FNeoStackCloudProvider::StreamCompletion(
	const FChatRequest& Request,
	TSharedRef<IChatEventSink> Sink)
{
	// GetBearer refreshes a stale token (game thread), then the base stream
	// starts and reads the fresh cache via GetSettingsApiKey. The deferred
	// handle keeps Cancel() honest during the warm-up hop.
	TSharedRef<FNeoStackDeferredStreamHandle> Handle = MakeShared<FNeoStackDeferredStreamHandle>();

	auto Start = [this, Request, Sink, Handle]()
	{
		if (Handle->bCancelled)
		{
			return;
		}
		if (FNeoStackAIModule::GetAuthManager().GetCachedBearer().IsEmpty())
		{
			Handle->bFailed = true;
			FChatEvent Err;
			Err.Kind = EChatEventKind::Error;
			Err.ErrorMessage = TEXT("Sign in with NeoStack to use NeoStack Cloud.");
			Err.ErrorCode = 401;
			Sink->OnEvent(Err);
			return;
		}
		Handle->Inner = FOpenAICompatProviderBase::StreamCompletion(Request, Sink);
	};

	if (IsInGameThread())
	{
		FNeoStackAIModule::GetAuthManager().GetBearer([Start](bool, const FString&) { Start(); });
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, [Start]()
		{
			FNeoStackAIModule::GetAuthManager().GetBearer([Start](bool, const FString&) { Start(); });
		});
	}
	return Handle;
}
