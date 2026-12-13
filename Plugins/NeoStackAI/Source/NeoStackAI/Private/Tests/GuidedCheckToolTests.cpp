// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "Tools/GuidedCheckTool.h"
#include "Tools/NeoStackToolRegistry.h"
#include "Tests/MCPGuidedCheckTestSupport.h"
#include "Lua/NeoLuaState.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "UObject/Package.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGuidedToolReadOnlyTest, "NeoStack.Tools.GuidedCheck.ReadOnlyAndSurvival", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FGuidedToolReadOnlyTest::RunTest(const FString&)
{
	using namespace NeoStackGuidedCheck;
	auto* Tool = FNeoStackToolRegistry::Get().GetTool(UE::NeoStack::GuidedCheckToolName);
	if (!TestTrue(TEXT("Fixed core tool is registered under its exact ownership"), UE::NeoStack::IsOwnedGuidedCheckTool(Tool))) return false;
	const auto Args = FGuidedStateTestAccess::Arguments(FGuid::NewGuid()); int32 Replies = 0; FToolResult Result;
	Tool->ExecuteWithHandle(FGuid::NewGuid(), Args, [&](const FToolResult& R) { ++Replies; Result = R; });
	TestTrue(TEXT("Real fixed Lua operation returns typed runtime facts once"), Replies == 1 && Result.bSuccess && Result.GuidedEvidence && ValidateEvidence(*Result.GuidedEvidence));
	Args->SetStringField(TEXT("operation"), TEXT("execute_script"));
	Tool->ExecuteWithHandle(FGuid::NewGuid(), Args, [&](const FToolResult& R) { ++Replies; Result = R; });
	TestTrue(TEXT("Invalid operation fails cleanly without fabricated evidence"), Replies == 2 && !Result.bSuccess && !Result.GuidedEvidence && !Result.Output.IsEmpty());
	FLevel Level; FString Error;
	TestFalse(TEXT("No editor world is a graceful unavailable result"), UE::NeoStack::InspectGuidedEditorLevel(nullptr, Level, Error));
	TestFalse(TEXT("Unavailable editor explains recovery"), Error.IsEmpty());
	UWorld* Owned = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FString::Printf(TEXT("GuidedOwned_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits))));
	if (!TestNotNull(TEXT("Owned transient editor fixture world"), Owned)) return false;
	ON_SCOPE_EXIT { Owned->DestroyWorld(false); };
	if (!TestNotNull(TEXT("Owned world has a current level"), Owned->GetCurrentLevel())) return false;
	const bool DirtyBefore = Owned->GetOutermost()->IsDirty(); const int32 OriginalSlots = Owned->GetCurrentLevel()->Actors.Num();
	Owned->GetCurrentLevel()->Actors.SetNum(FMath::Max(OriginalSlots, MaxActorSlots + 7));
	int32 DirtyEvents = 0; const auto DirtyHandle = UPackage::PackageMarkedDirtyEvent.AddLambda([&](UPackage*, bool) { ++DirtyEvents; });
	ON_SCOPE_EXIT { UPackage::PackageMarkedDirtyEvent.Remove(DirtyHandle); };
	TestTrue(TEXT("Actual editor level sampler handles null actor slots and bounds traversal"), UE::NeoStack::InspectGuidedEditorLevel(Owned, Level, Error)
		&& Level.SlotsScanned == MaxActorSlots && Level.bSampleTruncated && Level.Actors.Num() <= MaxActorExamples);
	TestTrue(TEXT("World/level identity comes from the supplied editor world"), Level.WorldPackage.Equals(Owned->GetOutermost()->GetName(), ESearchCase::CaseSensitive)
		&& Level.CurrentLevelPackage.Equals(Owned->GetCurrentLevel()->GetOutermost()->GetName(), ESearchCase::CaseSensitive));
	Owned->WorldType = EWorldType::PIE;
	TestFalse(TEXT("PIE world cannot substitute for an editor world"), UE::NeoStack::InspectGuidedEditorLevel(Owned, Level, Error));
	Owned->WorldType = EWorldType::Editor;
	TestTrue(TEXT("Sampler survives unavailable/PIE failures and can read again"), UE::NeoStack::InspectGuidedEditorLevel(Owned, Level, Error));
	TestTrue(TEXT("Checks never dirty the owned package or emit a dirty event"), DirtyEvents == 0 && Owned->GetOutermost()->IsDirty() == DirtyBefore);
	const auto Runner = MakeShared<FNeoLuaState>(); bool LuaSurvived = false;
	Runner->Execute(TEXT("local saved = help; help = nil; local value, err = guided_check('verify_connection'); help = saved; assert(value == nil and type(err) == 'string'); assert(guided_check('verify_connection')); return true"),
		[&](FScriptResult R) { LuaSurvived = R.bSuccess; });
	TestTrue(TEXT("Actual binding refuses unavailable Lua capability then recovers in same state"), LuaSurvived);
	return true;
}
#endif
