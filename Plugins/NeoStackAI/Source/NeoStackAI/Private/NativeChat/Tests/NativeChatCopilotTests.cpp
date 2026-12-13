// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatCopilotTestFixture.h"
#include "Skills/SkillInstallStore.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"

namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCopilotRoute, "NeoStack.NativeChat.ClientConnections.CopilotRoute",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCopilotRoute::RunTest(const FString&)
{
	using namespace CopilotTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	NeoStackClientReadiness::FKey Key; Key.Environment = EEnvironment::Windows;
	Key.CanonicalProject = TEXT("C:/owned/project"); FContext Context;
	for (auto Surface : {ESurface::Desktop, ESurface::CLI})
	{
		Key.Client = EClient::Copilot; Key.Surface = Surface;
		TestTrue(TEXT("Copilot app/CLI route needs no installation or account evidence"), ConfigureNativeClientProjectRoute(Key, Context));
		TestEqual(TEXT("One legacy shared project receipt"), Context.Route, ERoute::ClaudeCodeProject);
		TestEqual(TEXT("Selected consumer retained"), Context.SharedConsumer, Surface == ESurface::Desktop ? ESharedProjectConsumer::CopilotApp : ESharedProjectConsumer::CopilotCLI);
		TestEqual(TEXT("Exact project retained"), Context.ProjectDirectory, Key.CanonicalProject);
		Key.Client = EClient::Codex;
		TestTrue(TEXT("Codex still admitted"), ConfigureNativeClientProjectRoute(Key, Context));
		TestEqual(TEXT("Codex remains a separate transaction"), Context.Route, ERoute::CodexProject);
	}
	Key.Client = EClient::Claude; Key.Surface = ESurface::CLI;
	TestTrue(TEXT("Claude CLI still shares existing route"), ConfigureNativeClientProjectRoute(Key, Context));
	TestEqual(TEXT("Copilot selection cannot bleed into Claude copy"), Context.SharedConsumer, ESharedProjectConsumer::ClaudeCode);
	Key.Surface = ESurface::Desktop;
	TestFalse(TEXT("Claude Desktop not mislabeled supported"), ConfigureNativeClientProjectRoute(Key, Context));
	Key.Client = EClient::Antigravity;
	TestTrue(TEXT("Antigravity app has its own plugin route"), ConfigureNativeClientProjectRoute(Key, Context));
	TestEqual(TEXT("Antigravity does not reuse the Claude receipt"), Context.Route, ERoute::AntigravityPlugin);
	Key.Client = EClient::Copilot; Key.Environment = EEnvironment::Remote;
	TestFalse(TEXT("Remote environment not configured locally"), ConfigureNativeClientProjectRoute(Key, Context));
	Key.Environment = EEnvironment::Windows; Key.CanonicalProject = TEXT("relative");
	TestFalse(TEXT("Relative project refused"), ConfigureNativeClientProjectRoute(Key, Context));
#endif
	return true;
}

namespace
{
struct FHeldCopilot
{
	FEventRef Entered{EEventMode::ManualReset}, Release{EEventMode::ManualReset};
	std::atomic<int32> Connects{0}; std::atomic<bool> SawCancel{false};
	std::atomic<NeoStackClientConnection::ESharedProjectConsumer> Consumer{NeoStackClientConnection::ESharedProjectConsumer::ClaudeCode};
	NeoStackClientConnection::FResult Work(const NeoStackClientConnection::FContext& Context, NeoStackClientConnectionInstall::EAction Action, TFunctionRef<bool()> Cancel)
	{
		using namespace CopilotTest; using namespace NeoStackClientConnectionInstall;
		if (Action == EAction::Connect)
		{
			++Connects; Consumer.store(Context.SharedConsumer); Entered->Trigger(); Release->Wait(5000); SawCancel.store(Cancel());
		}
		return PreparedResult(Context);
	}
};
struct FOwnedCopilotFiles
{
	FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/CopilotSharedFiles"));
	FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits), Root = Base / Id;
	NeoStackClientConnection::FContext Context;
	FOwnedCopilotFiles()
	{
		using namespace NeoStackClientConnection;
		Context.ProjectDirectory = Root / TEXT("project"); Context.ArtifactRoot = Root / TEXT("cache"); Context.BundledDirectory = Root / TEXT("bundle");
		Context.SharedConsumer = ESharedProjectConsumer::CopilotApp; Context.bIncludeSkills = true;
		IFileManager::Get().MakeDirectory(*Context.ProjectDirectory, true);
		FNeoStackSkillPackage Package; Package.Skill.Name = TEXT("neostack-hello"); Package.Skill.SourceId = TEXT("fixture.core"); Package.Skill.SourceVersion = TEXT("1");
		Package.Skill.SkillMdAbsPath = Root / TEXT("source/neostack-hello/SKILL.md"); Package.RelativeFiles = {TEXT("SKILL.md")};
		Write(Package.Skill.SkillMdAbsPath, TEXT("owned fixture skill")); Context.Skills.Add(Package);
		// Never executed; the installer only admits exact catalog bytes. Binary
		// format and client execution are covered elsewhere.
		const FString Binary = Context.BundledDirectory / TEXT("neostack-bridge.exe"); Write(Binary, FString::ChrN(160, 'x'));
		bool Readable = false, Exists = false; const FString Hash = NeoStackSkillStore::FileDigest(Binary, Readable, Exists);
		Write(Context.BundledDirectory / TEXT("neostack-connect.json"), FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"executable\":\"neostack-bridge.exe\",\"version\":\"0.1.0\",\"sizeBytes\":160,\"sha256\":\"%s\",\"sourceCommit\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"sourceTreeSha256\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}"), *Hash));
	}
	~FOwnedCopilotFiles()
	{
		FString Resolved = FPaths::ConvertRelativePathToFull(Root); FPaths::NormalizeDirectoryName(Resolved);
		FString ExpectedBase = FPaths::ConvertRelativePathToFull(Base); FPaths::NormalizeDirectoryName(ExpectedBase);
		if (Id.Len() == 32 && FPaths::GetPath(Resolved) == ExpectedBase && FPaths::GetCleanFilename(Resolved) == Id)
			IFileManager::Get().DeleteDirectory(*Resolved, false, true);
	}
	static bool Write(const FString& Path, const FString& Value)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		return FFileHelper::SaveStringToFile(Value, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	FString Body(const FString& Relative) const
	{ FString Value; FFileHelper::LoadFileToString(Value, *(Context.ProjectDirectory / Relative)); return Value; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCopilotSharedOwnership, "NeoStack.NativeChat.ClientConnections.CopilotSharedOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCopilotSharedOwnership::RunTest(const FString&)
{
	using namespace CopilotTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	FOwnedCopilotFiles Files; FNativeChatBackgroundJobs Jobs;
	if (!TestTrue(TEXT("Owned worker starts"), Jobs.Start(1, 4))) return false;
	auto Work = [&](EAction Action)
	{
		NeoStackClientConnection::FOperation Operation;
		TestTrue(TEXT("Real shared installer admitted on worker"), Operation.Start(Jobs, Files.Context, Action));
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (Operation.IsPending() && FPlatformTime::Seconds() < Deadline) { Operation.Poll(); FPlatformProcess::Sleep(.001f); }
		TestFalse(TEXT("Real shared installer settled"), Operation.IsPending()); return Operation.GetResult();
	};
	const FString Wrapped = TEXT("{\n  \"mcpServers\": {\"other\": {\"command\":\"keep-me\", \"args\":[]}}\n}\n");
	const FString Bare = TEXT("{\"other\": {\"command\":\"keep-me\", \"args\":[]}}\n");
	Files.Write(Files.Context.ProjectDirectory / TEXT(".mcp.json"), Bare);
	const auto Refused = Work(EAction::Connect);
	TestEqual(TEXT("Copilot bare map refused without hiding servers"), Refused.Installation.State, EState::Conflict);
	TestEqual(TEXT("Bare bytes unchanged"), Files.Body(TEXT(".mcp.json")), Bare);
	TestFalse(TEXT("No connector artifact prepared for bare map"), IFileManager::Get().DirectoryExists(*Files.Context.ArtifactRoot));
	TestFalse(TEXT("No skill enrolled for bare map"), IFileManager::Get().FileExists(*(Files.Context.ProjectDirectory / TEXT(".neostack/skills-manifest.json"))));
	Files.Write(Files.Context.ProjectDirectory / TEXT(".mcp.json"), Wrapped);
	Files.Write(Files.Context.ProjectDirectory / TEXT(".codex/config.toml"), TEXT("# unrelated Codex setup\n"));
	Files.Write(Files.Context.ProjectDirectory / TEXT(".agents/skills/keep/SKILL.md"), TEXT("other target"));
	const auto Connected = Work(EAction::Connect);
	TestTrue(TEXT("Copilot installs real shared registration and skill"), Connected.Installation.bRegistrationCommitted && Connected.bSkillsOwned && Connected.bSkillsReady);
	const FString Shared = Files.Body(TEXT(".mcp.json"));
	TestTrue(TEXT("Wrapped unrelated server bytes preserved"), Shared.Contains(TEXT("\"other\": {\"command\":\"keep-me\", \"args\":[]}")));
	const FString Receipt = Files.Body(TEXT("Saved/NeoStackAI/ClientConnections/claude-code/receipt.json"));
	TestTrue(TEXT("Legacy shared receipt kept"), Receipt.Contains(TEXT("claude-code-project")));
	for (auto Consumer : {ESharedProjectConsumer::ClaudeCode, ESharedProjectConsumer::CopilotCLI})
	{
		Files.Context.SharedConsumer = Consumer;
		const auto Checked = Work(EAction::Inspect);
		TestTrue(TEXT("Other consumer sees the same owned setup"), Checked.Installation.bOwnedEntryUnchanged && Checked.bSkillsReady);
		Work(EAction::Connect);
		TestEqual(TEXT("Switching consumer does not migrate registration"), Files.Body(TEXT(".mcp.json")), Shared);
		TestEqual(TEXT("Switching consumer does not replace receipt"), Files.Body(TEXT("Saved/NeoStackAI/ClientConnections/claude-code/receipt.json")), Receipt);
	}
	TestFalse(TEXT("No duplicate Copilot receipt"), IFileManager::Get().DirectoryExists(*(Files.Context.ProjectDirectory / TEXT("Saved/NeoStackAI/ClientConnections/copilot"))));
	TestFalse(TEXT("No shadow .github registration"), IFileManager::Get().DirectoryExists(*(Files.Context.ProjectDirectory / TEXT(".github"))));
	const auto Removed = Work(EAction::Remove);
	TestTrue(TEXT("Explicit shared removal clears shared enrollment"), Removed.Installation.State == EState::Removed && !Removed.bSkillsOwned);
	TestTrue(TEXT("Unrelated wrapped server remains"), Files.Body(TEXT(".mcp.json")).Contains(TEXT("\"other\": {\"command\":\"keep-me\", \"args\":[]}")));
	TestEqual(TEXT("Codex config untouched"), Files.Body(TEXT(".codex/config.toml")), FString(TEXT("# unrelated Codex setup\n")));
	TestEqual(TEXT("Other skill target untouched"), Files.Body(TEXT(".agents/skills/keep/SKILL.md")), FString(TEXT("other target")));
	Jobs.Shutdown();
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCopilotRoutedOwnership, "NeoStack.NativeChat.ClientConnections.CopilotRoutedOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeCopilotRoutedOwnership::RunTest(const FString&)
{
	using namespace CopilotTest; using namespace NeoStackClientReadiness; using namespace NeoStackClientConnection; using namespace NeoStackClientConnectionInstall;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	if (!TestTrue(TEXT("Slate initialized"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 8)) return false;
	const auto Held = MakeShared<FHeldCopilot, ESPMode::ThreadSafe>();
	const auto Panel = BuildNativeClientConnectionsForTest(Inputs(Jobs,
		[Held](const FContext& C, EAction A, TFunctionRef<bool()> Cancel) { return Held->Work(C, A, Cancel); }));
	TestTrue(TEXT("Real outer Copilot route settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("Selected desktop title is exact"), Text(Panel, TEXT("NativeConnect.Title")).Contains(TEXT("GitHub Copilot app")));
	TestTrue(TEXT("Trust/Git prerequisite stays visible"), Text(Panel, TEXT("NativeConnect.NextStep")).Contains(TEXT("Git repository")) && Text(Panel, TEXT("NativeConnect.NextStep")).Contains(TEXT("Trust it")));
	TestTrue(TEXT("Shared removal impact stays visible"), Text(Panel, TEXT("NativeConnect.Scope")).Contains(TEXT("Claude Code and GitHub Copilot")) && Text(Panel, TEXT("NativeConnect.Scope")).Contains(TEXT("disconnects both")));
	const auto OldChild = ChildPanel(Panel);
	TestTrue(TEXT("Real Connect action admitted"), Press(Panel, TEXT("NativeConnect.Connect")));
	TestTrue(TEXT("Worker entered"), Held->Entered->Wait(5000));
	SelectNativeClientForTest(Panel, EClient::Codex, ESurface::Desktop);
	Held->Release->Trigger(); TestTrue(TEXT("Selection replacement settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("Closing old route cancelled held worker"), Held->SawCancel.load());
	TestEqual(TEXT("Captured worker retained selected consumer"), Held->Consumer.load(), ESharedProjectConsumer::CopilotApp);
	TestTrue(TEXT("New consumer title wins"), Text(Panel, TEXT("NativeConnect.Title")).Contains(TEXT("Codex")));
	if (OldChild) Press(OldChild.ToSharedRef(), TEXT("NativeConnect.Connect"));
	TestEqual(TEXT("Retained old control cannot reconnect"), Held->Connects.load(), 1);
	SelectNativeClientForTest(Panel, EClient::Copilot, ESurface::CLI); TestTrue(TEXT("CLI route settles"), Settle(Panel, Jobs));
	TestTrue(TEXT("CLI title is exact"), Text(Panel, TEXT("NativeConnect.Title")).Contains(TEXT("GitHub Copilot CLI")));
	const auto LastChild = ChildPanel(Panel); ShutdownNativeClientConnectionsForTest(Panel);
	if (LastChild) Press(LastChild.ToSharedRef(), TEXT("NativeConnect.Connect"));
	TestEqual(TEXT("Destroyed owner rejects retained action"), Held->Connects.load(), 1);
	Jobs.Shutdown();
#endif
	return true;
}
}
#endif
