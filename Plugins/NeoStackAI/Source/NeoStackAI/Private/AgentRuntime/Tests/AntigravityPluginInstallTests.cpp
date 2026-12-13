// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AgentRuntime/ClientConnectionInstall.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace AntigravityPluginInstallTestsPrivate
{
namespace Install = NeoStackClientConnectionInstall;
bool NeverCancel() { return false; }
TArray<uint8> Bytes(const FString& Text)
{ FTCHARToUTF8 Encoded(*Text, Text.Len()); TArray<uint8> Out; Out.Append(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length()); return Out; }
FString Digest(const TArray<uint8>& Data)
{ uint8 Hash[SHA256_DIGEST_LENGTH]; SHA256(Data.GetData(), Data.Num(), Hash); return BytesToHex(Hash, SHA256_DIGEST_LENGTH).ToLower(); }
struct FPluginFixture
{
	FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/AntigravityPluginInstall"));
	FString Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FString Project = Root / TEXT("project with space"), Plugin = Project / TEXT(".agents/plugins/neostack");
	FString Config = Plugin / TEXT("mcp_config.json"), Marker = Plugin / TEXT("plugin.json");
	FString Receipt = Project / TEXT("Saved/NeoStackAI/ClientConnections/antigravity-app/receipt.json"), Journal = FPaths::GetPath(Receipt) / TEXT("journal.json");
	Install::FInput Input;
	FPluginFixture()
	{
		IFileManager::Get().MakeDirectory(*Project, true);
		Input.Action = Install::EAction::Connect; Input.Route = Install::ERoute::AntigravityPlugin;
		Input.ProjectDirectory = Project; Input.ArtifactRoot = Root / TEXT("cache"); Input.SourceArtifactPath = Root / TEXT("source.exe");
		Input.Platform = TEXT("win32-x64"); Input.Version = TEXT("fixture-1"); Input.SourceCommit = FString::ChrN(40, 'a'); Source(TEXT("first"));
	}
	~FPluginFixture()
	{
		if (!FPaths::IsUnderDirectory(Root, Base) || FPaths::GetPath(Root) != Base || FPaths::GetCleanFilename(Root).Len() != 32) return;
		TArray<FString> Files; IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		for (const auto& File : Files) FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	}
	static bool Write(const FString& Path, const FString& Text)
	{ IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true); return FFileHelper::SaveArrayToFile(Bytes(Text), *Path); }
	static FString Read(const FString& Path)
	{ FString Out; FFileHelper::LoadFileToString(Out, *Path); return Out; }
	void Source(const FString& Text)
	{ const FString Body = Text + FString::ChrN(160, 'x'); Write(Input.SourceArtifactPath, Body); Input.ArtifactSha256 = Digest(Bytes(Body)); Input.ArtifactSizeBytes = Bytes(Body).Num(); }
	Install::FInput Action(Install::EAction Value) const { auto Out = Input; Out.Action = Value; return Out; }
	Install::FInput CLI(Install::EAction Value = Install::EAction::Connect) const { auto Out = Action(Value); Out.Route = Install::ERoute::AntigravityProject; return Out; }
};
} // namespace AntigravityPluginInstallTestsPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityPluginLifecycle, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityPluginLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityPluginLifecycle::RunTest(const FString&)
{
	using namespace AntigravityPluginInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	FPluginFixture F;
	TestTrue(TEXT("Inspection never creates plugin files"), Execute(F.Action(EAction::Inspect), NeverCancel).State == EState::Unchanged && !IFileManager::Get().DirectoryExists(*F.Plugin));
	const FString Existing = TEXT("{\"mcpServers\":{\"other\":{\"command\":\"keep\"}}}\n");
	F.Write(F.Project / TEXT(".agents/mcp_config.json"), Existing);
	const auto First = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("Exact app route commits both owned files"), First.State == EState::Committed && First.bOwnedEntryUnchanged && First.bArtifactVerified
		&& First.ReceiptPath == F.Receipt && First.RegistrationPath == F.Config && First.bNeedsHostApproval);
	TestEqual(TEXT("Documented root plugin marker"), F.Read(F.Marker), FString(TEXT("{\"name\":\"neostack\"}\n")));
	TestTrue(TEXT("Exact project argument stored"), F.Read(F.Config).Contains(F.Project, ESearchCase::CaseSensitive));
	TestFalse(TEXT("No unsupported Claude type field"), F.Read(F.Config).Contains(TEXT("\"type\"")));
	TestEqual(TEXT("Shared workspace entries untouched"), F.Read(F.Project / TEXT(".agents/mcp_config.json")), Existing);
	const FString Marker = F.Read(F.Marker); const FString Receipt = F.Read(F.Receipt);
	TestEqual(TEXT("Repeat connect preserves receipt"), Execute(F.Input, NeverCancel).State, EState::Unchanged);
	TestEqual(TEXT("No-op receipt exact"), F.Read(F.Receipt), Receipt);
	F.Source(TEXT("second")); TestEqual(TEXT("Owned update"), Execute(F.Input, NeverCancel).State, EState::Committed);
	TestEqual(TEXT("Update preserves marker bytes"), F.Read(F.Marker), Marker);
	TestTrue(TEXT("Old immutable connector retained"), IFileManager::Get().FileExists(*First.InstalledExecutable));
	TestEqual(TEXT("Explicit Remove deactivates owned plugin"), Execute(F.Action(EAction::Remove), NeverCancel).State, EState::Removed);
	TestFalse(TEXT("Owned marker removed"), IFileManager::Get().FileExists(*F.Marker));
	TestFalse(TEXT("Owned MCP entry removed"), F.Read(F.Config).Contains(TEXT("\"neostack\"")));
	TestEqual(TEXT("Unrelated shared entries survive removal"), F.Read(F.Project / TEXT(".agents/mcp_config.json")), Existing);
	TestEqual(TEXT("Reinstall after owned removal"), Execute(F.Input, NeverCancel).State, EState::Committed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityPluginRecovery, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityPluginRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityPluginRecovery::RunTest(const FString&)
{
	using namespace AntigravityPluginInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	for (const auto Action : {EAction::Connect, EAction::Remove})
	for (const auto Stage : {ECheckpoint::JournalPrepared, ECheckpoint::BeforeConfigReplace, ECheckpoint::AfterConfigReplace,
		ECheckpoint::BeforePluginReplace, ECheckpoint::AfterPluginReplace, ECheckpoint::BeforeReceiptReplace, ECheckpoint::AfterReceiptReplace})
	{
		FPluginFixture F; if (Action == EAction::Remove) Execute(F.Input, NeverCancel);
		const auto Interrupted = ExecuteForTest(F.Action(Action), NeverCancel, [&](ECheckpoint Point) { return Point != Stage; });
		TestEqual(TEXT("Interrupted app operation retains recovery"), Interrupted.State, EState::RecoveryRequired);
		const FString Config = F.Read(F.Config), Marker = F.Read(F.Marker);
		TestEqual(TEXT("Inspection never completes plugin activation"), Execute(F.Action(EAction::Inspect), NeverCancel).State, EState::RecoveryRequired);
		TestTrue(TEXT("Inspection preserves both file snapshots"), F.Read(F.Config) == Config && F.Read(F.Marker) == Marker);
		const auto Recovered = Execute(F.Action(EAction::Reconcile), NeverCancel);
		const bool Committed = Stage != ECheckpoint::JournalPrepared && Stage != ECheckpoint::BeforeConfigReplace;
		const bool Active = Committed ? Action == EAction::Connect : Action == EAction::Remove;
		TestTrue(TEXT("Recovery completes both files after the config commit"), Recovered.State == EState::Unchanged && Recovered.bRecovered
			&& Recovered.bOwnedEntryUnchanged == Active && IFileManager::Get().FileExists(*F.Marker) == Active
			&& !IFileManager::Get().FileExists(*F.Journal));
	}
	for (const auto Stage : {ECheckpoint::BeforeConfigReplace, ECheckpoint::AfterConfigReplace, ECheckpoint::BeforePluginReplace})
	{
		FPluginFixture F; bool Cancel = false;
		const auto Result = ExecuteForTest(F.Input, [&] { return Cancel; }, [&](ECheckpoint Point) { if (Point == Stage) Cancel = true; return true; });
		TestTrue(TEXT("Cancellation cannot strand committed config without marker ownership"), Stage == ECheckpoint::BeforeConfigReplace
			? Result.State == EState::Cancelled && !IFileManager::Get().FileExists(*F.Marker)
			: Result.State == EState::Committed && Result.bOwnershipRecorded && IFileManager::Get().FileExists(*F.Marker));
	}
	{
		FPluginFixture F; ExecuteForTest(F.Input, NeverCancel, [](ECheckpoint Point) { return Point != ECheckpoint::BeforePluginReplace; });
		F.Write(F.Marker, TEXT("{\"name\":\"user\"}"));
		TestEqual(TEXT("Changed marker prevents recovery takeover"), Execute(F.Action(EAction::Reconcile), NeverCancel).State, EState::RecoveryRequired);
		TestEqual(TEXT("Manual marker preserved"), F.Read(F.Marker), FString(TEXT("{\"name\":\"user\"}")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityPluginConflicts, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityPluginConflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityPluginConflicts::RunTest(const FString&)
{
	using namespace AntigravityPluginInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	for (const FString& Relative : {FString(TEXT("plugin.json")), FString(TEXT("hooks.json")), FString(TEXT("skills/foreign/SKILL.md"))})
	{
		FPluginFixture F; F.Write(F.Plugin / Relative, TEXT("unowned"));
		const auto R = Execute(F.Input, NeverCancel);
		TestTrue(TEXT("Existing plugin components never activated or claimed"), R.State == EState::Conflict && !IFileManager::Get().DirectoryExists(*F.Input.ArtifactRoot)
			&& !IFileManager::Get().FileExists(*F.Receipt) && F.Read(F.Plugin / Relative) == TEXT("unowned"));
	}
	{
		FPluginFixture F; Execute(F.Input, NeverCancel); F.Write(F.Plugin / TEXT("hooks.json"), TEXT("preserve"));
		const FString Config = F.Read(F.Config), Marker = F.Read(F.Marker);
		TestEqual(TEXT("Removal refuses foreign plugin components"), Execute(F.Action(EAction::Remove), NeverCancel).State, EState::Conflict);
		TestTrue(TEXT("Foreign activation/owned files unchanged"), F.Read(F.Config) == Config && F.Read(F.Marker) == Marker);
	}
	{
		FPluginFixture F;
		ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point) { if (Point == ECheckpoint::BeforePluginReplace) F.Write(F.Plugin / TEXT("hooks.json"), TEXT("foreign")); return true; });
		TestFalse(TEXT("Late foreign component never activated"), IFileManager::Get().FileExists(*F.Marker));
		TestEqual(TEXT("Late foreign component blocks recovery activation"), Execute(F.Action(EAction::Reconcile), NeverCancel).State, EState::RecoveryRequired);
	}
	{
		FPluginFixture F;
		const auto Changed = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::AfterPluginReplace) F.Write(F.Marker, TEXT("{\"name\":\"edited\"}")); return true; });
		TestTrue(TEXT("Post-activation edit is not reported owned"), Changed.State == EState::RecoveryRequired && !Changed.bOwnedEntryUnchanged && !Changed.bOwnershipRecorded);
	}
	{
		FPluginFixture F; F.Write(F.Config, TEXT("{\"mcpServers\":{\"other\":{\"command\":\"unowned\"}}}"));
		const FString Before = F.Read(F.Config);
		TestTrue(TEXT("Foreign dedicated-plugin server is never activated"), Execute(F.Input, NeverCancel).State == EState::Conflict
			&& F.Read(F.Config) == Before && !IFileManager::Get().FileExists(*F.Marker));
	}
	{
		FPluginFixture F;
		const auto Changed = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::BeforePluginReplace) F.Write(F.Project / TEXT(".agents/mcp_config.json"), TEXT("{\"mcpServers\":{\"neostack\":{\"command\":\"external\"}}}")); return true; });
		TestTrue(TEXT("Late competing route blocks plugin activation"), Changed.State == EState::RecoveryRequired && !IFileManager::Get().FileExists(*F.Marker));
	}
	{
		FPluginFixture F; EState Competing = EState::Failed;
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::JournalPrepared) Competing = Execute(F.CLI(), NeverCancel).State; return true; });
		TestTrue(TEXT("Shared nonwaiting gate rejects concurrent CLI before either activation"), Result.State == EState::Committed && Competing == EState::Conflict);
	}
	{
		FPluginFixture F;
		const auto Changed = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::BeforePluginReplace) F.Write(F.Config, TEXT("{\"mcpServers\":{\"neostack\":{\"command\":\"external\"}}}")); return true; });
		TestTrue(TEXT("Changed MCP command is never activated by publishing a marker"), Changed.State == EState::RecoveryRequired
			&& !IFileManager::Get().FileExists(*F.Marker) && F.Read(F.Config).Contains(TEXT("external")));
		TestTrue(TEXT("Recovery also preserves unowned command without activation"), Execute(F.Action(EAction::Reconcile), NeverCancel).State == EState::RecoveryRequired
			&& !IFileManager::Get().FileExists(*F.Marker));
	}
	for (bool AppFirst : {false, true})
	{
		FPluginFixture F; const auto First = AppFirst ? F.Input : F.CLI(); const auto Other = AppFirst ? F.CLI() : F.Input;
		TestEqual(TEXT("First route connects"), Execute(First, NeverCancel).State, EState::Committed);
		TestEqual(TEXT("Competing workspace route refused"), Execute(Other, NeverCancel).State, EState::Conflict);
		auto Remove = First; Remove.Action = EAction::Remove; TestEqual(TEXT("Explicit remove releases route"), Execute(Remove, NeverCancel).State, EState::Removed);
		TestEqual(TEXT("Other route can then connect"), Execute(Other, NeverCancel).State, EState::Committed);
	}
	{
		FPluginFixture F; ExecuteForTest(F.Input, NeverCancel, [](ECheckpoint Point) { return Point != ECheckpoint::AfterConfigReplace; });
		TestEqual(TEXT("Pending app activation also blocks CLI"), Execute(F.CLI(), NeverCancel).State, EState::Conflict);
	}
	return true;
}
#endif
