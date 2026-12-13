// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace NeoStackNativeAgentAuth
{
// Owned UI identity. SessionId may be empty for agent setup; never substituted
// with another chat. ProviderId is the exact runtime ID, not a display name.
struct FContext
{
	FString ProjectDirectory;
	FString ProviderId;
	FString SessionId;
	FString ConfigurationRevision;
	bool operator==(const FContext& Other) const;
};

enum class EState : uint8 { Idle, Unavailable, Unsupported, Loading, Ready, Saving, Rejected, Unconfirmed };
enum class EEvidenceSource : uint8 { Unknown, CurrentConnection, SavedChat };
enum class EAccountState : uint8 { Unknown, Reported, Stale };
enum class EMethodKind : uint8 { Agent, Terminal, EnvironmentVariable, Unsupported };

struct FMethod
{
	FString Id;
	FString Name;
	FString Description;
	EMethodKind Kind = EMethodKind::Unsupported;
	bool bExecutable = false;
};

struct FSnapshot
{
	FContext Context;
	EState State = EState::Idle;
	FText Message;
	FString SelectionRevision;
	TOptional<FString> SelectedMethodId;
	TArray<FMethod> Methods;
	FString HostInstanceId;
	EEvidenceSource EvidenceSource = EEvidenceSource::Unknown;
	EAccountState AccountState = EAccountState::Unknown;
	FString AccountKind;
	FString AccountLabel;
	FString AccountDetail;
	FString AccountEmail;
	FString AccountOrganization;
	FString AccountPlan;
	FString ConnectionGeneration;
	FString ReportRevision;
	FString SavedRecordSequence;
	double ObservedAtSeconds = 0.0;
	bool bConnectionReady = false;
	bool bLastReportRejected = false;
	bool bHistoryTruncated = false;
	bool bMethodsAvailable = false;
	bool bSelectionAvailable = false;
	bool bCanSave = false;
	bool bSaveMayHaveCompleted = false;
	bool IsPending() const { return State == EState::Loading || State == EState::Saving; }
};

// Transport admits work without waiting for I/O; every callback runs on the
// game thread (an immediate refusal is allowed). Identity changes on replacement
// AND reconnection. Neither query nor request may start/connect an agent/host.
struct FConnection
{
	FString Identity;
	bool bReady = false;
	bool bSupportsAuthSelection = false;
	FString ProjectDirectory;
};
struct FTransport
{
	using FCallback = TFunction<void(bool, TSharedPtr<FJsonObject>)>;
	TFunction<FConnection()> GetConnection;
	TFunction<bool(const FConnection&, const FString&, const TSharedPtr<FJsonObject>&, FCallback)> SendRequest;
};

// Game-thread-only, explicitly requested reads/saves. A weak completion never
// retains a widget. Cancel discards observation; a sent save can still finish.
// Poll checks deadlines/connection ownership only, never sends or retries.
class FOperation : public TSharedFromThis<FOperation>
{
public:
	static TSharedRef<FOperation> Create(const FContext& Context);
	static TSharedRef<FOperation> CreateForTransport(const FContext& Context, FTransport Transport);
	const FSnapshot& GetSnapshot() const { return Snapshot; }
	FSimpleMulticastDelegate OnChanged;
	void SetContext(const FContext& Context);
	bool Refresh();
	bool Save(const TOptional<FString>& MethodId);
	void Cancel();
	void Poll(double NowSeconds);

private:
	FTransport Transport;
	FSnapshot Snapshot;
	uint64 Generation = 0;
	FString ConnectionIdentity;
	double DeadlineSeconds = 0.0;
	bool Begin(bool bSave, const TOptional<FString>& MethodId);
	void Complete(uint64 Ticket, const FString& ExpectedConnection, bool bSave,
		const TOptional<FString>& MethodId, const FString& ExpectedRevision,
		const FString& ExpectedHost, bool bOk, TSharedPtr<FJsonObject> Payload);
	void Invalidate(EState State, const FText& Message, bool bMayHaveSaved);
};
}
