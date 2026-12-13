// Copyright 2026 Betide Studio. All Rights Reserved.
#include "AgentRuntime/AgentConfigurationApply.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

void FAgentConfigurationApply::NoteSaved(const FString& Revision)
{
	if (State.SavedRevision == Revision) return;
	State.SavedRevision = Revision;
	if (!State.IsPending()) { State.State = EState::Saved; State.Message = TEXT("Saved for next start. The running runtime has not confirmed this configuration."); }
	OnChanged.Broadcast();
}

void FAgentConfigurationApply::Reject(const FString& Message, bool bRestart)
{
	if (State.IsPending()) return;
	State.State = bRestart ? EState::RestartRequired : EState::Rejected; State.Message = Message;
	OnChanged.Broadcast();
}

void FAgentConfigurationApply::Invalidate(const FString& Message)
{
	++Generation; ActiveClient.Reset(); Publish = {};
	State.AppliedRevision.Reset(); State.AcceptedProviderIds.Reset();
	State.State = EState::Unconfirmed; State.Message = Message;
	OnChanged.Broadcast();
}

bool FAgentConfigurationApply::Submit(const TSharedPtr<FRuntimeHostClient, ESPMode::ThreadSafe>& Client, const FString& Revision,
	const TArray<TSharedPtr<FJsonValue>>& Rows, const TArray<FString>& ExpectedIds, TFunction<bool()> PublishConfigs, FString& Error)
{
	check(IsInGameThread());
	Error.Reset();
	if (State.IsPending()) { Error = TEXT("A configuration apply is already awaiting the runtime. Your saved settings are retained."); return false; }
	if (!Client || !Client->IsReady() || !Client->SupportsProviderReloadReceipt())
	{
		Error = TEXT("This runtime cannot confirm live configuration changes. Saved settings remain available after an editor restart.");
		Reject(Error, true); return false;
	}
	if (Revision.IsEmpty() || Revision.Len() > 128 || ExpectedIds.Num() > 62 || Rows.Num() != ExpectedIds.Num())
	{ Error = TEXT("The saved configuration snapshot is incomplete."); Reject(Error); return false; }
	const uint64 Ticket = ++Generation;
	ActiveClient = Client; Publish = MoveTemp(PublishConfigs);
	State.SubmittedRevision = Revision; State.State = EState::Sending;
	State.Message = TEXT("Waiting for the runtime to confirm the saved configuration...");
	// Publish pending before SendRequest: failed admission invokes its callback inline.
	OnChanged.Broadcast();
	if (Generation != Ticket || !State.IsPending()) { Error = TEXT("The apply was cancelled before sending."); return false; }
	auto Params = MakeShared<FJsonObject>(); Params->SetArrayField(TEXT("providers"), Rows); Params->SetStringField(TEXT("configRevision"), Revision);
	const TWeakPtr<FAgentConfigurationApply> Weak = AsShared();
	const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe> ExpectedClient = Client;
	const bool bSent = Client->SendRequest(TEXT("runtime.reload_providers"), Params,
		[Weak, ExpectedClient, Ticket, Revision, ExpectedIds](bool bOk, TSharedPtr<FJsonObject> Payload)
		{
			if (auto Self = Weak.Pin()) Self->Complete(Ticket, ExpectedClient, Revision, ExpectedIds, bOk, MoveTemp(Payload));
		});
	if (!bSent) Error = State.Message;
	return bSent;
}

void FAgentConfigurationApply::Complete(uint64 Ticket, const TWeakPtr<FRuntimeHostClient, ESPMode::ThreadSafe>& ExpectedClient,
	const FString& Revision, const TArray<FString>& ExpectedIds, bool bOk, TSharedPtr<FJsonObject> Payload)
{
	if (Generation != Ticket || !State.IsPending() || ActiveClient.Pin() != ExpectedClient.Pin()) return;
	FString Code;
	if (Payload) Payload->TryGetStringField(TEXT("code"), Code);
	FString ReceivedRevision;
	const TArray<TSharedPtr<FJsonValue>>* Accepted = nullptr;
	double Configured = 0;
	bool bValid = bOk && Payload && Payload->TryGetStringField(TEXT("configRevision"), ReceivedRevision)
		&& ReceivedRevision.Equals(Revision, ESearchCase::CaseSensitive)
		&& Payload->TryGetArrayField(TEXT("acceptedProviderIds"), Accepted) && Accepted && Accepted->Num() == ExpectedIds.Num()
		&& Payload->TryGetField(TEXT("configured")) && Payload->TryGetField(TEXT("configured"))->Type == EJson::Number
		&& Payload->TryGetNumberField(TEXT("configured"), Configured) && FMath::IsFinite(Configured)
		&& Configured >= ExpectedIds.Num() && Configured <= 64 && FMath::FloorToDouble(Configured) == Configured;
	TSet<FString> Received;
	if (bValid) for (const auto& Value : *Accepted)
	{
		FString Id;
		if (!Value || Value->Type != EJson::String || !Value->TryGetString(Id) || Received.Contains(Id)
			|| !ExpectedIds.ContainsByPredicate([&](const FString& Expected) { return Expected.Equals(Id, ESearchCase::CaseSensitive); }))
		{ bValid = false; break; }
		Received.Add(Id);
	}
	TFunction<bool()> Publisher = MoveTemp(Publish);
	if (bValid)
	{
		const bool bPublished = Publisher && Publisher();
		// Manager subscribers may invalidate this operation while publishing.
		if (Generation != Ticket || !State.IsPending()) return;
		if (bPublished)
		{
			State.AppliedRevision = Revision; State.AcceptedProviderIds = ExpectedIds; State.State = EState::Applied;
			State.Message = State.SavedRevision == Revision
				? TEXT("Applied to new chats. Existing chats keep their current connection. Open a new chat to check the agent.")
				: TEXT("The previous saved version was applied. Newer saved changes still need Apply or an editor restart.");
		}
		else
		{
			State.State = EState::Unconfirmed;
			State.Message = TEXT("The runtime accepted the snapshot, but local agent configuration changed while waiting. Apply again to synchronize it.");
		}
	}
	else
	{
		const bool bRejected = !bOk && (Code == TEXT("PROVIDER_RELOAD_FAILED") || Code == TEXT("PROVIDER_RELOAD_UNSUPPORTED")
			|| Code == TEXT("FRAME_REJECTED") || Code == TEXT("NOT_CONNECTED"));
		State.State = bRejected ? EState::Rejected : EState::Unconfirmed;
		State.Message = bRejected
			? TEXT("Saved settings were not applied. The runtime rejected the request; correct the configuration and retry, or restart the editor.")
			: TEXT("Saved settings are retained, but runtime application was not confirmed. Retry Apply or restart the editor before relying on the new configuration.");
	}
	if (State.State == EState::Unconfirmed) { State.AppliedRevision.Reset(); State.AcceptedProviderIds.Reset(); }
	ActiveClient.Reset();
	OnChanged.Broadcast();
}
