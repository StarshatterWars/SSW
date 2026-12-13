// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Templates/Function.h"

class FMCPServer;
struct FToolResult;
struct FMCPToolUseContext;
class FJsonObject;
namespace NeoStackGuidedCheck
{
inline constexpr int32 MaxLuaVersionChars = 64;
inline constexpr int32 MaxPackageChars = 1024;
inline constexpr int32 MaxActorSlots = 512;
inline constexpr int32 MaxActorExamples = 16;
inline constexpr int32 MaxActorNameChars = 256;
inline constexpr int32 MaxResultUtf8Bytes = 16384;
enum class EOperation : uint8 { VerifyConnection, InspectOpenLevel };
enum class EClientFamily : uint8 { Unknown, Claude, Codex, Copilot, Antigravity };
enum class EState : uint8 { Waiting, Running, Succeeded, Failed, Expired, Retired };
/** Reported MCP identity only. Never claims Desktop/CLI, OS executable or account identity. */
struct FConnection
{
	FGuid ServerGeneration, EditorInstanceId, ConnectionNonce;
	FString SessionId, CanonicalProject, ClientName, ClientVersion, PluginVersion;
	EClientFamily Family = EClientFamily::Unknown;
	bool Matches(const FConnection& Other) const;
};
struct FChecks
{
	FString LuaVersion;
	bool bHelpAvailable = false, bAssetReadAvailable = false;
};
struct FActorExample { FString Name, ClassName; };
struct FLevel
{
	FString WorldPackage, CurrentLevelPackage;
	int32 ActorSlotsTotal = 0, SlotsScanned = 0, ValidActorsSeen = 0;
	bool bSampleTruncated = false;
	TArray<FActorExample> Actors;
};
/** Fixed tool facts; no arbitrary output is parsed into proof. Context is joined by the MCP server. */
struct FToolEvidence
{
	FGuid ChallengeId;
	EOperation Operation = EOperation::VerifyConnection;
	FChecks Checks;
	FLevel Level;
};
/** Execution evidence, not acknowledgement that a client displayed the result. */
struct FProof
{
	FGuid ChallengeId, RequestId;
	EOperation Operation = EOperation::VerifyConnection;
	FConnection Connection;
	FChecks Checks;
	FString WorldPackage, CurrentLevelPackage;
	int32 SlotsScanned = 0, ValidActorsSeen = 0;
	bool bSampleTruncated = false;
};
struct FStatus
{
	EState State = EState::Waiting;
	FString Message;
	TSharedPtr<const FProof> Proof;
};
struct FIssue
{
	/** Consumer supplies a fresh owner ID and carries its full native target in IsCurrent. */
	FGuid OwnerId, JourneyIdentity;
	uint64 Generation = 0;
	FString CanonicalProject;
	EClientFamily ExpectedFamily = EClientFamily::Unknown;
	EOperation Operation = EOperation::VerifyConnection;
	/** Required for first task, absent for verification; includes exact HTTP SessionId. */
	TOptional<FConnection> RequiredConnection;
	/** Weak current-owner/full-target predicate. May reenter; called only on GT. */
	TFunction<bool()> IsCurrent;
};
class FService;
class FAttempt : public TSharedFromThis<FAttempt>
{
public:
	FGuid GetChallengeId() const { return ChallengeId; }
	FStatus GetStatus() const { check(IsInGameThread()); return Status; }
	/** Silences retained callbacks and retires pending ownership; never cancels unrelated MCP work. */
	void Retire();
private:
	friend class FService;
	FGuid ChallengeId;
	FIssue Issue;
	FStatus Status;
	TFunction<void(const FStatus&)> Changed;
	TWeakPtr<FService> Service;
	FGuid RequestId;
	FConnection Connection;
	double ExpiresAt = 0;
};
/** GT-only, at most eight active attempts, one-shot finite expiry, no file/provider operations. */
class FService : public TSharedFromThis<FService>
{
public:
	FService();
	~FService();
	/** Initial Waiting status is read from the returned attempt; no callback fires during Issue. */
	TSharedPtr<FAttempt> Issue(FIssue Request, TFunction<void(const FStatus&)> Changed, FString& OutError);
	/** Current server generation/editor/session/nonce, not a cached connection-ready Boolean. */
	bool IsConnectionCurrent(const FConnection& Connection) const;
	void Shutdown();
private:
	friend class ::FMCPServer;
	friend class FAttempt;
	friend class FGuidedStateTestAccess;
	struct FImpl;
	TUniquePtr<FImpl> Impl;
	void Start(const FGuid& Generation, const FGuid& Editor, const FString& Project, const FString& PluginVersion,
		TFunction<bool(const FConnection&)> IsSessionCurrent);
	bool Reserve(const FGuid& RequestId, const TSharedPtr<FJsonObject>& Arguments, const FMCPToolUseContext& Context, FString& Error);
	TSharedPtr<const FProof> Complete(const FGuid& RequestId, const FToolResult& Result);
	void Fail(const FGuid& RequestId, const FString& Message);
	void Retire(const FGuid& ChallengeId);
	void FinishAttempt(const TSharedRef<FAttempt>& Attempt, EState State, const FString& Message, TSharedPtr<const FProof> Proof = {});
	void ShutdownInternal(bool bNotify);
	void ScheduleExpiry();
	bool Expire(float);
	void ExpireAt(double Now);
};
const TCHAR* OperationName(EOperation Operation);
bool IsUniqueEnvelope(const FString& RawJson);
bool ParseArguments(const TSharedPtr<FJsonObject>& Args, FGuid& Challenge, EOperation& Operation);
bool ValidateEvidence(const FToolEvidence& Evidence);
EClientFamily ClassifyReportedClient(const FString& ExactName);
/** Strict bounded initialized bridge extension. Does not authenticate an OS executable. */
bool ReadBridgeContext(const TSharedPtr<FJsonObject>& Params, FMCPToolUseContext& Context);
TSharedPtr<FJsonObject> BuildToolResponse(const FToolEvidence& Evidence, const FProof& Proof);
TSharedPtr<FJsonObject> BuildStructuredResult(const FToolEvidence& Evidence, const FProof& Proof);
}
