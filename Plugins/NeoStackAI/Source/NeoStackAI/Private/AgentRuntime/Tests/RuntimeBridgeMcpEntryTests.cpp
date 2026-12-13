// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/SidecarPaths.h"
#include "ACPSettings.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// In detached mode the adapter is handed the bundled NeoStack bridge as a
// stdio MCP server instead of the editor's HTTP endpoint, so editor tools come
// back after an editor restart. The entry must be exactly what ACP's untagged
// stdio shape and the bridge's own discovery expect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRuntimeBridgeMcpEntryTest, "NeoStack.Runtime.DetachedModeEmitsBridgeStdioEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRuntimeBridgeMcpEntryTest::RunTest(const FString&)
{
	UACPSettings* Settings = UACPSettings::Get();
	if (!TestNotNull(TEXT("Settings are available"), Settings)) return false;
	const bool bSaved = Settings->bDetachedRuntime;
	ON_SCOPE_EXIT { Settings->bDetachedRuntime = bSaved; };

	Settings->bDetachedRuntime = false;
	if (const TSharedPtr<FJsonObject> Legacy = FRuntimeHostSessionBridge::BuildEditorMcpServerEntry())
	{
		TestEqual(TEXT("Legacy mode keeps the editor's HTTP entry"), Legacy->GetStringField(TEXT("type")), FString(TEXT("http")));
		TestTrue(TEXT("Legacy entry names the editor URL"), Legacy->GetStringField(TEXT("url")).StartsWith(TEXT("http://127.0.0.1:")));
	}

	Settings->bDetachedRuntime = true;
	if (NeoStackSidecarPaths::FindBundledFile(TEXT("neostack-bridge.exe")).IsEmpty()
		&& NeoStackSidecarPaths::FindBundledFile(TEXT("neostack-bridge")).IsEmpty())
	{
		AddInfo(TEXT("No bundled neostack-bridge next to this plugin build; the stdio entry cannot be checked here."));
		return true;
	}
	const TSharedPtr<FJsonObject> Entry = FRuntimeHostSessionBridge::BuildEditorMcpServerEntry();
	if (!TestTrue(TEXT("Detached mode produces an entry"), Entry.IsValid())) return false;
	TestFalse(TEXT("A stdio entry carries no transport type"), Entry->HasField(TEXT("type")));
	TestEqual(TEXT("The entry keeps the editor server name"), Entry->GetStringField(TEXT("name")), FString(TEXT("unreal-editor")));

	FString Command;
	TestTrue(TEXT("The entry names a command"), Entry->TryGetStringField(TEXT("command"), Command));
	TestFalse(TEXT("The command is absolute"), FPaths::IsRelative(Command));
	TestTrue(TEXT("The command exists on disk"), IFileManager::Get().FileExists(*Command));
	TestTrue(TEXT("The command is the bridge"), FPaths::GetCleanFilename(Command).StartsWith(TEXT("neostack-bridge")));

	const TArray<TSharedPtr<FJsonValue>>* Args = nullptr;
	if (TestTrue(TEXT("The entry carries args"), Entry->TryGetArrayField(TEXT("args"), Args)) && TestEqual(TEXT("Two args"), Args->Num(), 2))
	{
		FString ExpectedProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
		FPaths::NormalizeDirectoryName(ExpectedProject);
		TestEqual(TEXT("First arg pins the project"), (*Args)[0]->AsString(), FString(TEXT("--project-dir")));
		TestEqual(TEXT("Second arg is the absolute project dir without a trailing slash"), (*Args)[1]->AsString(), ExpectedProject);
		TestFalse(TEXT("No trailing slash"), (*Args)[1]->AsString().EndsWith(TEXT("/")));
	}

	const TArray<TSharedPtr<FJsonValue>>* Env = nullptr;
	if (TestTrue(TEXT("The entry carries env"), Entry->TryGetArrayField(TEXT("env"), Env)))
	{
		TMap<FString, FString> Variables;
		for (const TSharedPtr<FJsonValue>& Value : *Env)
		{
			const TSharedPtr<FJsonObject>* Variable = nullptr;
			if (Value->TryGetObject(Variable))
			{
				Variables.Add((*Variable)->GetStringField(TEXT("name")), (*Variable)->GetStringField(TEXT("value")));
			}
		}
		const FString* Manifest = Variables.Find(TEXT("NEOSTACK_DAEMON_JSON"));
		TestTrue(TEXT("The daemon manifest path is passed"), Manifest && Manifest->EndsWith(TEXT("daemon.json")));
		TestTrue(TEXT("The manifest path is absolute"), Manifest && !FPaths::IsRelative(*Manifest));
		const FString* Cap = Variables.Find(TEXT("NEOSTACK_WAIT_CAP_SECS"));
		TestTrue(TEXT("The wait cap is passed"), Cap && *Cap == TEXT("540"));
	}
	return true;
}
#endif
