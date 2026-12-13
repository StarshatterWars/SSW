// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MediaGenerationClient.h"
#include "Auth/AuthRequestOwner.h"

#include "GenericPlatform/GenericPlatformHttp.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "NeoGatewayClient.h"
#include "NeoStackAIModule.h"
#include "NeoStackAuth.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace MediaGenerationClientPrivate
{
	FString SerializeJson(const TSharedRef<FJsonObject>& Object)
	{
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Object, Writer);
		return Out;
	}

	FString ReadGatewayError(const FString& Body, int32 Status)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Body);
		if (FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid())
		{
			const TSharedPtr<FJsonObject>* ErrorObject = nullptr;
			if (Root->TryGetObjectField(TEXT("error"), ErrorObject) && ErrorObject && ErrorObject->IsValid())
			{
				FString Message;
				if ((*ErrorObject)->TryGetStringField(TEXT("message"), Message) && !Message.IsEmpty())
				{
					return Message;
				}
			}
			FString Message;
			if (Root->TryGetStringField(TEXT("message"), Message) && !Message.IsEmpty())
			{
				return Message;
			}
		}
		return Body.IsEmpty()
			? FString::Printf(TEXT("NeoStack Cloud returned HTTP %d."), Status)
			: Body;
	}
}

FMediaGenerationClient& FMediaGenerationClient::Get()
{
	static FMediaGenerationClient Instance;
	return Instance;
}

void FMediaGenerationClient::FetchModels(FResponse Done)
{
	Request(TEXT("GET"), TEXT("/api/v1/media/models"), nullptr, MoveTemp(Done));
}

void FMediaGenerationClient::ListJobs(FResponse Done)
{
	Request(TEXT("GET"), TEXT("/api/v1/generation/jobs"), nullptr, MoveTemp(Done));
}

void FMediaGenerationClient::SubmitJob(
	const FString& ModelId,
	const TSharedRef<FJsonObject>& Input,
	FResponse Done)
{
	TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("model"), ModelId);
	Body->SetObjectField(TEXT("input"), Input);
	Request(TEXT("POST"), TEXT("/api/v1/generation/jobs"), Body, MoveTemp(Done));
}

void FMediaGenerationClient::SubmitPreparedJob(TArray<uint8>&& Utf8Json, FResponse Done)
{
	check(IsInGameThread()); if (bStopped) return;
	if (Utf8Json.IsEmpty() || Utf8Json.Num() > 20 * 1024 * 1024)
	{ Done(false, FString(), TEXT("The encoded generation must fit NeoStack Cloud's 20 MiB request limit.")); return; }
	Request(TEXT("POST"), TEXT("/api/v1/generation/jobs"), nullptr, MoveTemp(Done),
		MakeShared<TArray<uint8>, ESPMode::ThreadSafe>(MoveTemp(Utf8Json)));
}

void FMediaGenerationClient::GetJob(const FString& JobId, FResponse Done)
{
	Request(
		TEXT("GET"),
		TEXT("/api/v1/generation/jobs/") + FGenericPlatformHttp::UrlEncode(JobId),
		nullptr,
		MoveTemp(Done));
}

void FMediaGenerationClient::CancelJob(const FString& JobId, FResponse Done)
{
	Request(
		TEXT("DELETE"),
		TEXT("/api/v1/generation/jobs/") + FGenericPlatformHttp::UrlEncode(JobId),
		nullptr,
		MoveTemp(Done));
}

void FMediaGenerationClient::Request(
	const FString& Verb,
	const FString& Path,
	const TSharedPtr<FJsonObject>& Body,
	FResponse Done,
	TSharedPtr<TArray<uint8>, ESPMode::ThreadSafe> PreparedBody)
{
	using namespace MediaGenerationClientPrivate;
	check(IsInGameThread());
	if (bStopped) return;
	if (Pending.Num() >= NeoStackAuthAsync::FRequestOwner::MaxOutstanding)
	{
		Done(false, FString(), TEXT("Too many Studio requests are pending. Wait for the current requests to finish."));
		return;
	}
	if (FNeoStackAIModule::GetAuthManager().GetState().Status != ENeoStackAuthStatus::SignedIn)
	{
		Done(false, FString(), TEXT("Sign in with NeoStack to use media generation."));
		return;
	}
	if (PreparedBody && PreparedBody->Num() > 20 * 1024 * 1024 - PendingUploadBytes)
	{ Done(false, FString(), TEXT("Another Studio upload is still pending. Wait for it to finish before submitting more local files.")); return; }
	const auto& InitialAuth = FNeoStackAIModule::GetAuthManager().GetState();
	const FString UserId = InitialAuth.User.Id;
	const FString OrgId = FNeoStackAIModule::GetAuthManager().GetActiveOrgId();
	const uint64 Id = ++NextRequest;
	Pending.Add(Id, MoveTemp(Done));
	if (PreparedBody) { PendingUploadSizes.Add(Id, PreparedBody->Num()); PendingUploadBytes += PreparedBody->Num(); }

	FNeoStackAIModule::GetAuthManager().GetBearer(
		[this, Id, Verb, Path, Body, PreparedBody, UserId, OrgId](bool bBearerOk, const FString& TokenOrError)
		{
			check(IsInGameThread());
			if (bStopped || !Pending.Contains(Id)) return;
			if (!bBearerOk)
			{
				Resolve(Id, false, FString(), TokenOrError);
				return;
			}
			const auto& CurrentAuth = FNeoStackAIModule::GetAuthManager().GetState();
			if (CurrentAuth.Status != ENeoStackAuthStatus::SignedIn || CurrentAuth.User.Id != UserId
				|| FNeoStackAIModule::GetAuthManager().GetActiveOrgId() != OrgId)
			{
				Resolve(Id, false, FString(), TEXT("Your NeoStack account or organization changed. Refresh Studio before trying again."));
				return;
			}

			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request =
				FHttpModule::Get().CreateRequest();
			Request->SetURL(FNeoGatewayClient::GatewayUrl() + Path);
			Request->SetVerb(Verb);
			Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
			Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + TokenOrError);

			if (!OrgId.IsEmpty())
			{
				Request->SetHeader(TEXT("x-neostack-org"), OrgId);
			}
			if (PreparedBody)
			{
				Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
				Request->SetContent(MoveTemp(*PreparedBody));
			}
			else if (Body.IsValid())
			{
				Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
				Request->SetContentAsString(SerializeJson(Body.ToSharedRef()));
			}

			if (!HttpRequests) HttpRequests = MakeShared<NeoStackAuthAsync::FRequestOwner>();
			// This existing owner bounds requests to 16/60 seconds, explicitly selects
			// GT completion, and unbinds plugin delegates before engine cancellation.
			HttpRequests->Send(Request,
				[this, Id](
					FHttpRequestPtr,
					FHttpResponsePtr Response,
					bool bConnectedSuccessfully)
				{
					if (bStopped || !Pending.Contains(Id)) return;
					if (!bConnectedSuccessfully || !Response.IsValid())
					{
						Resolve(Id, false, FString(), TEXT("Could not reach NeoStack Cloud. Refresh jobs before retrying a submission."));
						return;
					}
					const int32 Status = Response->GetResponseCode();
					const FString Json = Response->GetContentAsString();
					if (Status < 200 || Status >= 300)
					{
						Resolve(Id, false, Json, ReadGatewayError(Json, Status));
						return;
					}
					Resolve(Id, true, Json, FString());
				});
		});
}

void FMediaGenerationClient::Resolve(uint64 Id, bool bOk, const FString& Json, const FString& Error)
{
	check(IsInGameThread());
	if (bStopped) return;
	int32 UploadBytes = 0;
	if (PendingUploadSizes.RemoveAndCopyValue(Id, UploadBytes)) PendingUploadBytes -= UploadBytes;
	FResponse Done;
	if (Pending.RemoveAndCopyValue(Id, Done) && Done) Done(bOk, Json, Error);
}

void FMediaGenerationClient::Shutdown()
{
	check(IsInGameThread());
	if (bStopped) return;
	bStopped = true;
	// Auth's later Shutdown releases its bearer waiters. They retain only IDs/
	// request data here; no consumer callbacks survive this service's shutdown.
	Pending.Reset(); PendingUploadSizes.Reset(); PendingUploadBytes = 0;
	if (HttpRequests) { HttpRequests->Shutdown(); HttpRequests.Reset(); }
}
