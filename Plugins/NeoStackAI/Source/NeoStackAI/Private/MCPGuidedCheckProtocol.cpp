// Copyright 2026 Betide Studio. All Rights Reserved.
#include "MCPGuidedCheck.h"
#include "MCPToolUseObservation.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Containers/StringView.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/JsonReader.h"
#include <initializer_list>
#include "Serialization/JsonSerializer.h"

namespace NeoStackGuidedCheck
{
namespace
{
bool Text(const FString& Value, int32 Max)
{
	if (Value.IsEmpty() || Value.Len() > Max) return false;
	for (TCHAR C : Value) if (FChar::IsControl(C)) return false;
	return true;
}
bool HasExactKey(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
{
	if (Object) for (const auto& Pair : Object->Values) if (MakeStringView(Pair.Key).Equals(Key, ESearchCase::CaseSensitive)) return true;
	return false;
}
bool String(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, FString& Out, int32 Max)
{
	const auto V = HasExactKey(Object, Key) ? Object->TryGetField(Key) : nullptr;
	if (!V || V->Type != EJson::String || V->GetMemoryFootprint() > SIZE_T(Max * sizeof(TCHAR) + 1024)) return false;
	const FString& S = V->AsString(); if (!Text(S, Max)) return false; Out = S; return true;
}
TSharedPtr<FJsonObject> Object(const TSharedPtr<FJsonObject>& Parent, const TCHAR* Key)
{
	const TSharedPtr<FJsonObject>* Value = nullptr;
	return HasExactKey(Parent, Key) && Parent->TryGetObjectField(Key, Value) && Value ? *Value : nullptr;
}
bool VersionOne(const TSharedPtr<FJsonObject>& Object)
{
	const auto V = HasExactKey(Object, TEXT("schemaVersion")) ? Object->TryGetField(TEXT("schemaVersion")) : nullptr;
	return V && V->Type == EJson::Number && V->AsNumber() == 1.0;
}
bool ExactKeys(const TSharedPtr<FJsonObject>& Object, std::initializer_list<const TCHAR*> Keys)
{
	if (!Object || Object->Values.Num() != static_cast<int32>(Keys.size())) return false;
	for (const auto& Pair : Object->Values)
	{
		bool Found = false;
		for (const TCHAR* Key : Keys) Found |= MakeStringView(Pair.Key).Equals(Key, ESearchCase::CaseSensitive);
		if (!Found) return false;
	}
	return true;
}
}
const TCHAR* OperationName(EOperation Operation)
{ return Operation == EOperation::VerifyConnection ? TEXT("verify_connection") : TEXT("inspect_open_level"); }
bool FConnection::Matches(const FConnection& Other) const
{
	return ServerGeneration == Other.ServerGeneration && EditorInstanceId == Other.EditorInstanceId && ConnectionNonce == Other.ConnectionNonce
		&& Family == Other.Family && SessionId.Equals(Other.SessionId, ESearchCase::CaseSensitive)
		&& CanonicalProject.Equals(Other.CanonicalProject, ESearchCase::CaseSensitive)
		&& PluginVersion.Equals(Other.PluginVersion, ESearchCase::CaseSensitive)
		&& ClientName.Equals(Other.ClientName, ESearchCase::CaseSensitive) && ClientVersion.Equals(Other.ClientVersion, ESearchCase::CaseSensitive);
}
EClientFamily ClassifyReportedClient(const FString& ExactName)
{
	// These exact names are what real MCP clients send on initialize.
	if (ExactName.Equals(TEXT("claude-code"), ESearchCase::CaseSensitive)) return EClientFamily::Claude;
	return ExactName.Equals(TEXT("codex-mcp-client"), ESearchCase::CaseSensitive) ? EClientFamily::Codex : EClientFamily::Unknown;
}
bool IsUniqueEnvelope(const FString& Raw)
{
	// Special opt-in envelopes only. Keep ordinary MCP requests on their existing path.
	if (Raw.IsEmpty() || Raw.Len() > 16384) return false;
	struct FFrame { bool bObject = false; TSet<FString> Keys; };
	TArray<FFrame> Stack; int32 Tokens = 0; bool bRoot = false;
	const auto Reader = TJsonReaderFactory<>::Create(Raw); EJsonNotation Notation;
	while (Reader->ReadNext(Notation))
	{
		if (++Tokens > 1024 || Notation == EJsonNotation::Error) return false;
		const bool End = Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd;
		if (!End && !Stack.IsEmpty() && Stack.Last().bObject)
		{
			// FJsonObject is case-insensitive: reject both duplicate and colliding spellings.
			const FString& Key = Reader->GetIdentifier();
			if (Stack.Last().Keys.Contains(Key)) return false;
			Stack.Last().Keys.Add(Key);
		}
		if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
		{
			if (Stack.IsEmpty()) { if (bRoot || Notation != EJsonNotation::ObjectStart) return false; bRoot = true; }
			if (Stack.Num() >= 16) return false;
			FFrame Frame; Frame.bObject = Notation == EJsonNotation::ObjectStart; Stack.Add(MoveTemp(Frame));
		}
		else if (End) { if (Stack.IsEmpty()) return false; Stack.Pop(EAllowShrinking::No); }
		else if (Stack.IsEmpty()) return false;
	}
	return bRoot && Stack.IsEmpty() && Reader->GetErrorMessage().IsEmpty();
}
bool ParseArguments(const TSharedPtr<FJsonObject>& Args, FGuid& Challenge, EOperation& Operation)
{
	FString Id, Name;
	if (!ExactKeys(Args, {TEXT("schemaVersion"), TEXT("challengeId"), TEXT("operation")}) || !VersionOne(Args)
		|| !String(Args, TEXT("challengeId"), Id, 36) || !FGuid::ParseExact(Id, EGuidFormats::DigitsWithHyphens, Challenge) || !Challenge.IsValid()
		|| !String(Args, TEXT("operation"), Name, 32)) return false;
	if (Name.Equals(TEXT("verify_connection"), ESearchCase::CaseSensitive)) Operation = EOperation::VerifyConnection;
	else if (Name.Equals(TEXT("inspect_open_level"), ESearchCase::CaseSensitive)) Operation = EOperation::InspectOpenLevel;
	else return false;
	return true;
}
bool ReadBridgeContext(const TSharedPtr<FJsonObject>& Params, FMCPToolUseContext& Context)
{
	constexpr const TCHAR* Key = TEXT("com.neostack/client-context");
	if (!Context.bClientInfoReported || !Context.ClientName.Equals(TEXT("neostack-connect"), ESearchCase::CaseSensitive)) return false;
	const auto Capability = Object(Object(Object(Params, TEXT("capabilities")), TEXT("experimental")), Key);
	const auto Meta = Object(Object(Params, TEXT("_meta")), Key);
	if (!VersionOne(Capability) || !ExactKeys(Capability, {TEXT("schemaVersion")}) || !VersionOne(Meta)
		|| !ExactKeys(Meta, {TEXT("schemaVersion"), TEXT("connectionNonce"), TEXT("source"), TEXT("reportedClient")})) return false;
	const auto Client = Object(Meta, TEXT("reportedClient")); FString Nonce, Source, Name, Version; FGuid Parsed;
	if (!ExactKeys(Client, {TEXT("name"), TEXT("version")}) || !String(Meta, TEXT("connectionNonce"), Nonce, 36)
		|| !FGuid::ParseExact(Nonce, EGuidFormats::DigitsWithHyphens, Parsed) || !Parsed.IsValid()
		|| !Nonce.Equals(Parsed.ToString(EGuidFormats::DigitsWithHyphens).ToLower(), ESearchCase::CaseSensitive)
		|| Nonce[14] != TEXT('4') || !FString(TEXT("89ab")).Contains(FString::Chr(Nonce[19]), ESearchCase::CaseSensitive)
		|| !String(Meta, TEXT("source"), Source, 32) || !Source.Equals(TEXT("reported-mcp-initialize"), ESearchCase::CaseSensitive)
		|| !String(Client, TEXT("name"), Name, 128) || !String(Client, TEXT("version"), Version, 128)) return false;
	Context.BridgeConnectionNonce = Parsed; Context.ReportedClientName = MoveTemp(Name); Context.ReportedClientVersion = MoveTemp(Version);
	Context.ReportedFamily = ClassifyReportedClient(Context.ReportedClientName); Context.bBridgeContextReported = true;
	const auto Guided = Object(Object(Object(Params, TEXT("capabilities")), TEXT("experimental")), TEXT("com.neostack/guided-check"));
	Context.bGuidedCheckNegotiated = VersionOne(Guided) && ExactKeys(Guided, {TEXT("schemaVersion")});
	return true;
}
bool ValidateEvidence(const FToolEvidence& E)
{
	if (!E.ChallengeId.IsValid()) return false;
	if (E.Operation == EOperation::VerifyConnection)
		return Text(E.Checks.LuaVersion, MaxLuaVersionChars) && E.Checks.bHelpAvailable && E.Checks.bAssetReadAvailable;
	if (E.Operation != EOperation::InspectOpenLevel) return false;
	const auto& L = E.Level;
	if (!Text(L.WorldPackage, MaxPackageChars) || !Text(L.CurrentLevelPackage, MaxPackageChars) || L.ActorSlotsTotal < 0 || L.SlotsScanned < 0
		|| L.SlotsScanned != FMath::Min(L.ActorSlotsTotal, MaxActorSlots) || L.ValidActorsSeen < 0 || L.ValidActorsSeen > L.SlotsScanned
		|| L.Actors.Num() > MaxActorExamples || L.Actors.Num() > L.ValidActorsSeen
		|| L.bSampleTruncated != (L.SlotsScanned < L.ActorSlotsTotal || L.Actors.Num() < L.ValidActorsSeen)) return false;
	for (const auto& Actor : L.Actors) if (!Text(Actor.Name, MaxActorNameChars) || !Text(Actor.ClassName, MaxActorNameChars)) return false;
	return true;
}
TSharedPtr<FJsonObject> BuildStructuredResult(const FToolEvidence& E, const FProof& P)
{
	if (!ValidateEvidence(E) || E.ChallengeId != P.ChallengeId || E.Operation != P.Operation) return nullptr;
	const auto Result = MakeShared<FJsonObject>(); Result->SetNumberField(TEXT("schemaVersion"), 1);
	Result->SetStringField(TEXT("operation"), OperationName(E.Operation)); Result->SetStringField(TEXT("challengeId"), P.ChallengeId.ToString(EGuidFormats::DigitsWithHyphens));
	Result->SetStringField(TEXT("requestId"), P.RequestId.ToString(EGuidFormats::DigitsWithHyphens));
	Result->SetStringField(TEXT("serverGeneration"), P.Connection.ServerGeneration.ToString(EGuidFormats::DigitsWithHyphens));
	Result->SetStringField(TEXT("editorInstanceId"), P.Connection.EditorInstanceId.ToString(EGuidFormats::DigitsWithHyphens));
	Result->SetStringField(TEXT("connectionNonce"), P.Connection.ConnectionNonce.ToString(EGuidFormats::DigitsWithHyphens).ToLower());
	Result->SetStringField(TEXT("projectPath"), P.Connection.CanonicalProject); Result->SetStringField(TEXT("pluginVersion"), P.Connection.PluginVersion); Result->SetStringField(TEXT("outcome"), TEXT("succeeded"));
	const auto Data = MakeShared<FJsonObject>();
	if (E.Operation == EOperation::VerifyConnection)
	{
		Data->SetStringField(TEXT("lua_version"), E.Checks.LuaVersion); Data->SetBoolField(TEXT("help_available"), E.Checks.bHelpAvailable);
		Data->SetBoolField(TEXT("asset_read_available"), E.Checks.bAssetReadAvailable); Result->SetObjectField(TEXT("checks"), Data);
	}
	else
	{
		Data->SetStringField(TEXT("worldType"), TEXT("Editor")); Data->SetStringField(TEXT("worldPackage"), E.Level.WorldPackage);
		Data->SetStringField(TEXT("currentLevelPackage"), E.Level.CurrentLevelPackage);
		Data->SetStringField(TEXT("scope"), TEXT("current_editor_level_loaded_actor_sample"));
		Data->SetNumberField(TEXT("actorSlotsTotal"), E.Level.ActorSlotsTotal); Data->SetNumberField(TEXT("slotsScanned"), E.Level.SlotsScanned);
		Data->SetNumberField(TEXT("validActorsSeen"), E.Level.ValidActorsSeen); Data->SetBoolField(TEXT("sampleTruncated"), E.Level.bSampleTruncated);
		TArray<TSharedPtr<FJsonValue>> Actors;
		for (const auto& A : E.Level.Actors) { const auto Row = MakeShared<FJsonObject>(); Row->SetStringField(TEXT("name"), A.Name); Row->SetStringField(TEXT("className"), A.ClassName); Actors.Add(MakeShared<FJsonValueObject>(Row)); }
		Data->SetArrayField(TEXT("actors"), Actors); Result->SetObjectField(TEXT("level"), Data);
	}
	FString Encoded; FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Encoded));
	if (FTCHARToUTF8(*Encoded).Length() > MaxResultUtf8Bytes) return nullptr;
	return Result;
}
TSharedPtr<FJsonObject> BuildToolResponse(const FToolEvidence& E, const FProof& P)
{
	const auto Structured = BuildStructuredResult(E, P); if (!Structured) return nullptr;
	// Older clients consume only content[]. Both views contain the same typed
	// result; no arbitrary stdout/script text is used as completion evidence.
	FString Text; FJsonSerializer::Serialize(Structured.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
	const auto Result = MakeShared<FJsonObject>(), Content = MakeShared<FJsonObject>();
	Content->SetStringField(TEXT("type"), TEXT("text")); Content->SetStringField(TEXT("text"), Text);
	Result->SetArrayField(TEXT("content"), {MakeShared<FJsonValueObject>(Content)});
	Result->SetObjectField(TEXT("structuredContent"), Structured);
	FString Encoded; FJsonSerializer::Serialize(Result, TJsonWriterFactory<>::Create(&Encoded));
	if (FTCHARToUTF8(*Encoded).Length() > MaxResultUtf8Bytes) return nullptr;
	return Result;
}

}
