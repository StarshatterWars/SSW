// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Tools/GuidedCheckTool.h"
#include "Tools/NeoStackToolRegistry.h"
#include "MCPGuidedCheck.h"
#include "Lua/NeoLuaState.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

namespace UE::NeoStack
{
namespace
{
TWeakPtr<FNeoStackToolBase>& OwnedGuidedTool() { static TWeakPtr<FNeoStackToolBase> Tool; return Tool; }
class FGuidedCheckTool final : public FNeoStackToolBase
{
public:
	FString GetName() const override { return GuidedCheckToolName; }
	FString GetDescription() const override
	{ return TEXT("Run the read-only check copied from NeoStack setup. Use its fresh challengeId and operation exactly. verify_connection checks Lua bindings; inspect_open_level returns a bounded sample of the current editor level, never the PIE world. Does not edit, load, or save assets."); }
	bool IsReadOnly() const override { return true; }
	bool IsSynchronous() const override { return false; }
	TSharedPtr<FJsonObject> GetInputSchema() const override
	{
		const auto S = MakeShared<FJsonObject>(), P = MakeShared<FJsonObject>(), V = MakeShared<FJsonObject>(), C = MakeShared<FJsonObject>(), O = MakeShared<FJsonObject>();
		S->SetStringField(TEXT("type"), TEXT("object")); S->SetBoolField(TEXT("additionalProperties"), false);
		V->SetStringField(TEXT("type"), TEXT("integer")); V->SetNumberField(TEXT("const"), 1);
		C->SetStringField(TEXT("type"), TEXT("string")); C->SetStringField(TEXT("format"), TEXT("uuid")); C->SetNumberField(TEXT("maxLength"), 36);
		O->SetStringField(TEXT("type"), TEXT("string")); O->SetArrayField(TEXT("enum"), {MakeShared<FJsonValueString>(TEXT("verify_connection")), MakeShared<FJsonValueString>(TEXT("inspect_open_level"))});
		P->SetObjectField(TEXT("schemaVersion"), V); P->SetObjectField(TEXT("challengeId"), C); P->SetObjectField(TEXT("operation"), O); S->SetObjectField(TEXT("properties"), P);
		S->SetArrayField(TEXT("required"), {MakeShared<FJsonValueString>(TEXT("schemaVersion")), MakeShared<FJsonValueString>(TEXT("challengeId")), MakeShared<FJsonValueString>(TEXT("operation"))}); return S;
	}
	void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback) override
	{ ExecuteWithHandle(FGuid::NewGuid(), Args, Callback); }
	void ExecuteWithHandle(const FGuid& Id, const TSharedPtr<FJsonObject>& Args, const FResultCallback& Callback) override
	{
		check(IsInGameThread()); FGuid Challenge; NeoStackGuidedCheck::EOperation Operation;
		if (!NeoStackGuidedCheck::ParseArguments(Args, Challenge, Operation)) { Callback(FToolResult::Fail(TEXT("Copy a fresh check from NeoStack; the request is incomplete."))); return; }
		const auto Evidence = MakeShared<NeoStackGuidedCheck::FToolEvidence>(); Evidence->ChallengeId = Challenge; Evidence->Operation = Operation;
		if (Operation == NeoStackGuidedCheck::EOperation::InspectOpenLevel)
		{
			FString Error;
			if (!InspectCurrentGuidedEditorLevel(Evidence->Level, Error))
			{ Callback(FToolResult::Fail(Error)); return; }
			FToolResult Result = FToolResult::Ok(TEXT("Read-only editor level inspection completed. The structured result contains a loaded current-level sample, not a complete world inventory."));
			Result.GuidedEvidence = Evidence; Callback(Result); return;
		}
		if (!Id.IsValid() || Runners.Contains(Id)) { Callback(FToolResult::Fail(TEXT("The check could not start. Copy a new check to retry."))); return; }
		const auto Runner = MakeShared<FNeoLuaState>(); Runners.Add(Id, Runner);
		const auto Weak = AsWeak();
		Runner->Execute(TEXT("local result, err = guided_check(\"verify_connection\"); if not result then error(err) end; return result"),
			[Weak, Id, Evidence, Callback](FScriptResult R)
			{
				const auto Owner = Weak.Pin(); if (!Owner) return;
				auto* Self = static_cast<FGuidedCheckTool*>(Owner.Get()); Self->Runners.Remove(Id);
				TSharedPtr<FJsonObject> Returned;
				bool Valid = R.bSuccess && R.bHasReturnValue && R.ReturnValue.Len() <= 1024
					&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(R.ReturnValue), Returned) && Returned && Returned->Values.Num() == 3;
				if (Valid)
				{
					const auto Lua = Returned->TryGetField(TEXT("lua_version")), Help = Returned->TryGetField(TEXT("help_available")), Asset = Returned->TryGetField(TEXT("asset_read_available"));
					Valid = Lua && Lua->Type == EJson::String && Help && Help->Type == EJson::Boolean && Asset && Asset->Type == EJson::Boolean;
					if (Valid) { Evidence->Checks.LuaVersion = Lua->AsString(); Evidence->Checks.bHelpAvailable = Help->AsBool(); Evidence->Checks.bAssetReadAvailable = Asset->AsBool(); }
				}
				if (!Valid || !NeoStackGuidedCheck::ValidateEvidence(*Evidence)) { Callback(FToolResult::Fail(TEXT("The editor's Lua checks did not pass. Copy a new check to retry."))); return; }
				FToolResult Result = FToolResult::Ok(TEXT("The editor's Lua runtime and read-only binding checks passed.")); Result.GuidedEvidence = Evidence; Callback(Result);
			});
	}
	void CancelHandle(const FGuid& Id) override
	{
		if (const auto* Found = Runners.Find(Id)) { const auto Runner = *Found; Runner->Cancel(); }
	}
	void Cancel() override
	{
		TArray<TSharedPtr<FNeoLuaState>> Pending; Runners.GenerateValueArray(Pending);
		for (const auto& Runner : Pending) Runner->Cancel();
	}
private:
	TMap<FGuid, TSharedPtr<FNeoLuaState>> Runners;
};
}
void RegisterGuidedCheckTool(FNeoStackToolRegistry& Registry)
{
	const auto Tool = MakeShared<FGuidedCheckTool>(); OwnedGuidedTool() = Tool; Registry.Register(Tool);
}
bool IsOwnedGuidedCheckTool(const FNeoStackToolBase* Tool)
{ const auto Owned = OwnedGuidedTool().Pin(); return Owned && Owned.Get() == Tool; }
bool InspectCurrentGuidedEditorLevel(NeoStackGuidedCheck::FLevel& Result, FString& Error)
{
	check(IsInGameThread());
	// GetEditorWorldContext asserts if no editor context exists. Reading the
	// installed context list safely refuses teardown/PIE-only states instead.
	if (GEditor) for (const auto& Context : GEditor->GetWorldContexts())
		if (Context.WorldType == EWorldType::Editor) return InspectGuidedEditorLevel(Context.World(), Result, Error);
	return InspectGuidedEditorLevel(nullptr, Result, Error);
}
bool InspectGuidedEditorLevel(UWorld* World, NeoStackGuidedCheck::FLevel& Result, FString& Error)
{
	check(IsInGameThread()); Result = {}; Error.Reset();
	if (!IsValid(World) || World->WorldType != EWorldType::Editor)
	{ Error = TEXT("Open an editor level before running this task. A play session is not an editor level."); return false; }
	ULevel* Level = World->GetCurrentLevel();
	if (!IsValid(Level) || Level->GetWorld() != World || !IsValid(World->GetOutermost()) || !IsValid(Level->GetOutermost()))
	{ Error = TEXT("The editor level is changing or closing. Wait for it to open, then copy a new check."); return false; }
	Result.WorldPackage = World->GetOutermost()->GetName(); Result.CurrentLevelPackage = Level->GetOutermost()->GetName();
	if (Result.WorldPackage.IsEmpty() || Result.WorldPackage.Len() > NeoStackGuidedCheck::MaxPackageChars || Result.CurrentLevelPackage.IsEmpty() || Result.CurrentLevelPackage.Len() > NeoStackGuidedCheck::MaxPackageChars)
	{ Error = TEXT("The editor level could not provide a bounded identity. Open a level and try again."); return false; }
	Result.ActorSlotsTotal = Level->Actors.Num(); Result.SlotsScanned = FMath::Min(Result.ActorSlotsTotal, NeoStackGuidedCheck::MaxActorSlots);
	for (int32 Index = 0; Index < Result.SlotsScanned; ++Index)
	{
		const AActor* Actor = Level->Actors[Index];
		if (!IsValid(Actor) || Actor->GetLevel() != Level) continue;
		++Result.ValidActorsSeen;
		if (Result.Actors.Num() == NeoStackGuidedCheck::MaxActorExamples) continue;
		const FString Name = Actor->GetName(), ClassName = Actor->GetClass()->GetName();
		if (Name.IsEmpty() || Name.Len() > NeoStackGuidedCheck::MaxActorNameChars || ClassName.IsEmpty() || ClassName.Len() > NeoStackGuidedCheck::MaxActorNameChars) continue;
		Result.Actors.Add({Name, ClassName});
	}
	Result.bSampleTruncated = Result.SlotsScanned < Result.ActorSlotsTotal || Result.Actors.Num() < Result.ValidActorsSeen;
	return true;
}
}
