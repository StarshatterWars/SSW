// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AgentRuntime/ClientConnectionInstall.h"
#include "AgentRuntime/ClientConnectionOperation.h"
#include "Skills/SkillInstallStore.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Windows/WindowsHWrapper.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace ClientConnectionInstallTestsPrivate
{
namespace Install = NeoStackClientConnectionInstall;
bool NeverCancel() { return false; }
TArray<uint8> Bytes(const FString& Text)
{
	FTCHARToUTF8 Converted(*Text, Text.Len()); TArray<uint8> Out;
	Out.Append(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length()); return Out;
}
FString Hash(const TArray<uint8>& Data)
{
	uint8 Out[SHA256_DIGEST_LENGTH]; SHA256(Data.GetData(), Data.Num(), Out); return BytesToHex(Out, SHA256_DIGEST_LENGTH).ToLower();
}
struct FFixture
{
	FString Base, Root, Project, Artifacts, Source, Config, Receipt, Journal;
	Install::FInput Input;
	FFixture(Install::ERoute Route = Install::ERoute::ClaudeCodeProject)
	{
		Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ClientConnectionInstallFixtures"));
		Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits); Project = Root / TEXT("project with space Café");
		Artifacts = Root / TEXT("owned artifacts"); Source = Root / TEXT("admitted-bridge.exe");
		Config = Project / (Route == Install::ERoute::CodexProject ? TEXT(".codex/config.toml")
			: Route == Install::ERoute::AntigravityProject ? TEXT(".agents/mcp_config.json") : TEXT(".mcp.json"));
		Receipt = Project / (Route == Install::ERoute::CodexProject ? TEXT("Saved/NeoStackAI/ClientConnections/codex/receipt.json")
			: Route == Install::ERoute::AntigravityProject ? TEXT("Saved/NeoStackAI/ClientConnections/antigravity/receipt.json") : TEXT("Saved/NeoStackAI/ClientConnections/claude-code/receipt.json"));
		Journal = FPaths::GetPath(Receipt) / TEXT("journal.json");
		IFileManager::Get().MakeDirectory(*Project, true);
		Input.Action = Install::EAction::Connect; Input.Route = Route; Input.ProjectDirectory = Project; Input.ArtifactRoot = Artifacts;
		Input.SourceArtifactPath = Source; Input.Platform = TEXT("win32-x64"); Input.Version = TEXT("fixture-1");
		Input.SourceCommit = FString::ChrN(40, TEXT('a')); SetSource(TEXT("fixture bridge A - never executed\n"));
	}
	void SetSource(const FString& Text)
	{
		const auto Data = Bytes(Text); FFileHelper::SaveArrayToFile(Data, *Source);
		Input.ArtifactSha256 = Hash(Data); Input.ArtifactSizeBytes = Data.Num();
	}
	bool Write(const FString& Text) { IFileManager::Get().MakeDirectory(*FPaths::GetPath(Config), true); return FFileHelper::SaveArrayToFile(Bytes(Text), *Config); }
	TArray<uint8> Read() const { TArray<uint8> Out; FFileHelper::LoadFileToArray(Out, *Config); return Out; }
	FString Text() const
	{
		const auto Data = Read(); if (Data.IsEmpty()) return {};
		FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Data.GetData()), Data.Num()); return FString(Converted.Length(), Converted.Get());
	}
	Install::FInput WithoutArtifact(Install::EAction Action) const
	{ Install::FInput Out; Out.Action = Action; Out.Route = Input.Route; Out.ProjectDirectory = Project; Out.ArtifactRoot = Artifacts; return Out; }
	~FFixture()
	{
		// Fixture-owned absolute GUID root only; never enumerate or alter personal settings.
		if (!FPaths::IsUnderDirectory(Root, Base) || FPaths::GetCleanFilename(Root).Len() != 32) return;
		TArray<FString> Files; IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		for (const auto& File : Files) FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	}
};
} // namespace ClientConnectionInstallTestsPrivate


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityProjectLifecycle, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityProjectLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityProjectLifecycle::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	FFixture F(ERoute::AntigravityProject);
	TestTrue(TEXT("Fresh inspection writes no .agents directory"), Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel).State == EState::Unchanged
		&& !IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".agents"))));
	const FString Other = TEXT("\"other\": {\"command\":\"keep\", \"args\":[\"value\"], \"env\":{\"Key\":\"A\",\"key\":\"B\"}}");
	const FString Original = TEXT("{\r\n  \"metadata\": 9.000e+12, \"mcpServers\": {") + Other + TEXT("}\r\n}\r\n");
	TestTrue(TEXT("Seed strict JSON workspace"), F.Write(Original));
	const auto Installed = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("Distinct workspace registration commits"), Installed.State == EState::Committed && Installed.bOwnedEntryUnchanged
		&& Installed.bNeedsHostApproval && Installed.ReceiptPath == F.Receipt && Installed.RegistrationPath == F.Config);
	TestTrue(TEXT("Exact project with spaces and Unicode retained"), F.Text().Contains(F.Project, ESearchCase::CaseSensitive));
	TestTrue(TEXT("Unrelated entry preserved byte-for-byte"), F.Text().Contains(Other, ESearchCase::CaseSensitive));
	TestFalse(TEXT("Only documented stdio fields emitted"), F.Text().Contains(TEXT("\"type\"")));
	FString Receipt; FFileHelper::LoadFileToString(Receipt, *F.Receipt);
	TestTrue(TEXT("Independent route receipt"), Receipt.Contains(TEXT("antigravity-project")));
	const auto Initial = F.Read(); TestEqual(TEXT("Repeated connect is no-op"), Execute(F.Input, NeverCancel).State, EState::Unchanged);
	TestTrue(TEXT("No-op preserves whole config"), F.Read() == Initial);
	F.SetSource(TEXT("updated fixture bridge B - never executed\n"));
	TestEqual(TEXT("Owned update"), Execute(F.Input, NeverCancel).State, EState::Committed);
	TestTrue(TEXT("Old immutable connector retained"), IFileManager::Get().FileExists(*Installed.InstalledExecutable));
	TestEqual(TEXT("Remove only owned entry"), Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State, EState::Removed);
	TestEqual(TEXT("Original unrelated bytes restored by entry removal"), F.Text(), Original);
	for (const TCHAR* Relative : {TEXT(".mcp.json"), TEXT(".codex/config.toml"), TEXT(".agents/plugins"), TEXT("Saved/NeoStackAI/ClientConnections/claude-code"), TEXT("Saved/NeoStackAI/ClientConnections/codex")})
		TestFalse(TEXT("No other client registration or plugin created"), IFileManager::Get().FileExists(*(F.Project / Relative)) || IFileManager::Get().DirectoryExists(*(F.Project / Relative)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityProjectConflicts, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityProjectConflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityProjectConflicts::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	const TArray<FString> Refused{TEXT("{ // JSONC\n\"mcpServers\":{}}"), TEXT("{/* block */\"mcpServers\":{}}"),
		TEXT("{\"mcpServers\":{},}"), TEXT("{\"mcpServers\":{},\"mcpServers\":{}}"), TEXT("{\"mcpServers\":[]}"),
		TEXT("{\"mcpServers\":{\"neostack\":{\"command\":\"unowned\"}}}")};
	for (const auto& Original : Refused)
	{
		FFixture F(ERoute::AntigravityProject); F.Write(Original); const auto Before = F.Read();
		const auto Result = Execute(F.Input, NeverCancel);
		TestTrue(TEXT("JSONC/ambiguous/unowned config refused without cache or receipt"), Result.State == EState::Conflict && F.Read() == Before
			&& !IFileManager::Get().FileExists(*F.Receipt) && !IFileManager::Get().DirectoryExists(*F.Artifacts));
		if (Original.Contains(TEXT("JSONC")) || Original.Contains(TEXT("block")) || Original.EndsWith(TEXT(",}")))
			TestTrue(TEXT("Supported client syntax is not called malformed JSONC"), Result.Message.ToString().Contains(TEXT("Antigravity supports JSONC")));
	}
	FFixture F(ERoute::AntigravityProject); Execute(F.Input, NeverCancel);
	F.Write(F.Text().Replace(TEXT("--project-dir"), TEXT("--user-edited"))); const auto Edited = F.Read();
	TestTrue(TEXT("Edited owned entry preserved for update and removal"), Execute(F.Input, NeverCancel).State == EState::Conflict
		&& Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Conflict && F.Read() == Edited);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravityProjectRecovery, "NeoStack.NativeChat.ClientConnectionInstall.AntigravityProjectRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravityProjectRecovery::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	for (const auto Action : {EAction::Connect, EAction::Remove})
	for (const auto Stage : {ECheckpoint::JournalPrepared, ECheckpoint::BeforeConfigReplace, ECheckpoint::AfterConfigReplace, ECheckpoint::BeforeReceiptReplace, ECheckpoint::AfterReceiptReplace})
	{
		FFixture F(ERoute::AntigravityProject); F.Write(TEXT("{\"mcpServers\":{\"other\":{\"command\":\"keep\"}}}\n"));
		if (Action == EAction::Remove) Execute(F.Input, NeverCancel);
		const auto Before = F.Read(); auto Input = Action == EAction::Connect ? F.Input : F.WithoutArtifact(Action);
		const auto Interrupted = ExecuteForTest(Input, NeverCancel, [&](ECheckpoint Point) { return Point != Stage; });
		TestEqual(TEXT("Interrupted operation retains journal"), Interrupted.State, EState::RecoveryRequired);
		const auto Saved = F.Read();
		TestTrue(TEXT("Inspect never reconciles"), Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel).State == EState::RecoveryRequired && F.Read() == Saved);
		const auto Recovered = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		const bool Committed = Stage == ECheckpoint::AfterConfigReplace || Stage == ECheckpoint::BeforeReceiptReplace || Stage == ECheckpoint::AfterReceiptReplace;
		TestTrue(TEXT("Recovery follows actual entry commit for connect/remove"), Recovered.State == EState::Unchanged && Recovered.bRecovered
			&& Recovered.bOwnedEntryUnchanged == (Committed ? Action == EAction::Connect : Action == EAction::Remove)
			&& !IFileManager::Get().FileExists(*F.Journal) && (Committed || F.Read() == Before));
	}
	for (bool AfterCommit : {false, true})
	{
		FFixture F(ERoute::AntigravityProject); F.Write(TEXT("{}\n")); const auto Before = F.Read(); bool Cancel = false;
		const auto Result = ExecuteForTest(F.Input, [&] { return Cancel; }, [&](ECheckpoint Point)
		{ if (Point == (AfterCommit ? ECheckpoint::AfterConfigReplace : ECheckpoint::BeforeConfigReplace)) Cancel = true; return true; });
		TestTrue(TEXT("Cancellation honors commit boundary"), AfterCommit ? Result.State == EState::Committed && Result.bOwnershipRecorded
			: Result.State == EState::Cancelled && F.Read() == Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAntigravitySharedSkillOwnership, "NeoStack.NativeChat.ClientConnectionInstall.AntigravitySharedSkillOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAntigravitySharedSkillOwnership::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
#if PLATFORM_CPU_X86_FAMILY
	FFixture F(ERoute::AntigravityProject);
	NeoStackClientConnection::FContext Context; Context.Route = ERoute::AntigravityProject;
	Context.ProjectDirectory = F.Project; Context.ArtifactRoot = F.Artifacts; Context.BundledDirectory = F.Root / TEXT("bundle"); Context.bIncludeSkills = true;
	auto Write = [](const FString& Path, const FString& Value)
	{ IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true); return FFileHelper::SaveArrayToFile(Bytes(Value), *Path); };
	const FString Binary = Context.BundledDirectory / TEXT("neostack-bridge.exe"); const auto Data = Bytes(FString::ChrN(160, 'x')); Write(Binary, FString::ChrN(160, 'x'));
	Write(Context.BundledDirectory / TEXT("neostack-connect.json"), FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"executable\":\"neostack-bridge.exe\",\"version\":\"0.1.0\",\"sizeBytes\":160,\"sha256\":\"%s\",\"sourceCommit\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"sourceTreeSha256\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}"), *Hash(Data)));
	FNeoStackSkillPackage Package; Package.Skill.Name = TEXT("neostack-hello"); Package.Skill.SourceId = TEXT("fixture.core"); Package.Skill.SourceVersion = TEXT("1");
	Package.Skill.SkillMdAbsPath = F.Root / TEXT("source/neostack-hello/SKILL.md"); Package.RelativeFiles = {TEXT("SKILL.md")};
	Write(Package.Skill.SkillMdAbsPath, TEXT("bounded fixture skill")); Context.Skills.Add(Package);
	NeoStackNativeChat::FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 4)) return false;
	auto Work = [&](EAction Action)
	{
		NeoStackClientConnection::FOperation Operation; TestTrue(TEXT("Production operation starts on owned worker"), Operation.Start(Jobs, Context, Action));
		const double Deadline = FPlatformTime::Seconds() + 5;
		while (Operation.IsPending() && FPlatformTime::Seconds() < Deadline) { Operation.Poll(); FPlatformProcess::Sleep(.001f); }
		TestFalse(TEXT("Production operation settled"), Operation.IsPending()); return Operation.GetResult();
	};
	TestTrue(TEXT("Antigravity enrolls shared skill"), Work(EAction::Connect).bSkillsReady);
	Context.Route = ERoute::CodexProject; TestTrue(TEXT("Codex uses existing shared skill"), Work(EAction::Connect).bSkillsReady);
	const FString SkillPath = F.Project / TEXT(".agents/skills/neostack-hello/SKILL.md"); TArray<uint8> Skill; FFileHelper::LoadFileToArray(Skill, *SkillPath);
	const FString CodexConfig = F.Project / TEXT(".codex/config.toml"); TArray<uint8> CodexBefore; FFileHelper::LoadFileToArray(CodexBefore, *CodexConfig);
	Context.Route = ERoute::AntigravityProject; const auto Removed = Work(EAction::Remove);
	TArray<uint8> CodexAfter, AfterSkill; FFileHelper::LoadFileToArray(CodexAfter, *CodexConfig); FFileHelper::LoadFileToArray(AfterSkill, *SkillPath);
	TestTrue(TEXT("Antigravity removal preserves Codex and shared skill"), Removed.Installation.State == EState::Removed && Removed.bSkillsOwned && CodexBefore == CodexAfter && Skill == AfterSkill);
	Context.Route = ERoute::CodexProject; const auto CodexRemoved = Work(EAction::Remove);
	TestTrue(TEXT("Codex removal also retains shared ownership"), CodexRemoved.Installation.State == EState::Removed && CodexRemoved.bSkillsOwned
		&& CodexRemoved.SkillsMessage.ToString().Contains(TEXT("kept for other apps")) && NeoStackSkillStore::Inspect(F.Project).bValid);
	Jobs.Shutdown();
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexProjectLifecycleTest, "NeoStack.NativeChat.ClientConnectionInstall.CodexProjectLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCodexProjectLifecycleTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	FFixture F(ERoute::CodexProject);
	TestTrue(TEXT("Fresh Codex inspect writes no config directory"), Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel).State == EState::Unchanged
		&& !IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".codex"))));
	const FString Original = TEXT("# preserve formatting and numbers\r\nmodel = 'fixture-model'\r\nCase = 1\r\ncase = 2\r\nlimit = 9_007_199_254_740_993\r\nratio = -0.000e+99\r\n")
		TEXT("description = '''\n[mcp_servers.neostack]\ncommand = 'text only'\n'''\n")
		TEXT("[profiles.work]\nenabled = true\nvalues = [1, # comment\n 2, { label = 'keep' },]\n")
		TEXT("[a.b.c]\nx = 1\n[a]\nb.d = 2\n")
		TEXT("[number_limits]\nmax = 9223372036854775807\nmin = -9223372036854775808\nhex = 0x7fffffffffffffff\nexplicit = [inf, +inf, -inf, nan]\n")
		TEXT("[mcp_servers.other]\ncommand = \"other\"\nargs = [\"unchanged\"]\n[mcp_servers.other.env]\nKEY = 'value'\n");
	TestTrue(TEXT("Seed project TOML"), F.Write(Original));
	const auto Installed = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("Codex registration commits with project pin and separate receipt"), Installed.State == EState::Committed
		&& Installed.bOwnedEntryUnchanged && Installed.bArtifactVerified && Installed.bNeedsHostApproval
		&& Installed.RegistrationPath.EndsWith(TEXT(".codex/config.toml")) && Installed.ReceiptPath == F.Receipt
		&& F.Text().Contains(F.Project, ESearchCase::CaseSensitive));
	TestTrue(TEXT("All original bytes survive append"), F.Text().StartsWith(Original, ESearchCase::CaseSensitive));
	TestFalse(TEXT("Codex does not write Claude configuration"), IFileManager::Get().FileExists(*(F.Project / TEXT(".mcp.json"))));
	const FString Later = TEXT("\n# independent settings\n[features]\nexample = true\n");
	F.Write(F.Text() + Later); const auto Independent = F.Read();
	TestTrue(TEXT("Unrelated appended tables do not invalidate ownership"), Execute(F.Input, NeverCancel).State == EState::Unchanged && F.Read() == Independent);
	F.SetSource(TEXT("fixture Codex bridge B - never executed\n"));
	const auto Updated = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("Owned Codex update retains unrelated bytes and old artifact"), Updated.State == EState::Committed
		&& F.Text().StartsWith(Original, ESearchCase::CaseSensitive) && F.Text().EndsWith(Later, ESearchCase::CaseSensitive)
		&& IFileManager::Get().FileExists(*Installed.InstalledExecutable));
	TestTrue(TEXT("Owned Codex removal requires no CLI or source artifact"), Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Removed);
	TestEqual(TEXT("Only owned table removed"), F.Text(), Original + Later);
	TestTrue(TEXT("Codex remove is idempotent"), Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Unchanged);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexProjectConflictsTest, "NeoStack.NativeChat.ClientConnectionInstall.CodexProjectConflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCodexProjectConflictsTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	const TArray<FString> Refused{
		TEXT("mcp_servers = {neostack = {command = 'user'}}\n"),
		TEXT("mcp_servers.neostack.command = 'user'\n"),
		TEXT("[mcp_servers]\nneostack = {command = 'user'}\n"),
		TEXT("['mcp_servers'.\"neostack\"]\ncommand = 'user'\n"),
		TEXT("[mcp_servers.neostack.env]\nKEY = 'user'\n"),
		TEXT("model = 'a'\nmodel = 'b'\n"), TEXT("[features]\na = true\n[features]\nb = true\n"),
		TEXT("a = 01\n"), TEXT("a = 1__2\n"), TEXT("a = [1 2]\n"), TEXT("a = \"bad\\q\"\n"),
		TEXT("a = 9223372036854775808\n"), TEXT("a = -9223372036854775809\n"), TEXT("a = 0x8000000000000000\n"),
		TEXT("a = 0o1000000000000000000000\n"), TEXT("a = 0b1000000000000000000000000000000000000000000000000000000000000000\n"),
		TEXT("a = 1e999\n"), TEXT("a = -1.2e999\n"), TEXT("a = +1.2e999\n"),
		TEXT("a = \"unterminated\n"), TEXT("a = {same = 1, same = 2}\n"), TEXT("a = true junk\n"),
		TEXT("[a.b.c]\nx = 1\n[a]\nb = 2\n"), TEXT("[a.b]\nx = 1\n[a]\nb.y = 2\n"),
		TEXT("[[skills.config]]\npath = 'preserved unsupported array table'\n"),
		TEXT("a = 2026-09-08\n"), TEXT("[\"mcp_\\u0073ervers\".neostack]\ncommand = 'user'\n")};
	for (const FString& Original : Refused)
	{
		FFixture F(ERoute::CodexProject); F.Write(Original); const auto Before = F.Read();
		TestTrue(TEXT("Ambiguous, unowned or unsupported TOML is preserved without receipt"), Execute(F.Input, NeverCancel).State == EState::Conflict
			&& F.Read() == Before && !IFileManager::Get().FileExists(*F.Receipt));
	}
	{
		FFixture F(ERoute::CodexProject); TestTrue(TEXT("Fresh absent Codex config can be created"), Execute(F.Input, NeverCancel).State == EState::Committed);
		F.Write(F.Text() + TEXT("enabled = false\n")); const auto Edited = F.Read();
		TestTrue(TEXT("Owned table edits block update and remove"), Execute(F.Input, NeverCancel).State == EState::Conflict
			&& Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Conflict && F.Read() == Edited);
	}
	{
		FFixture F(ERoute::CodexProject); F.Write(TEXT("model = 'initial'\n"));
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Stage)
		{ if (Stage == ECheckpoint::BeforeConfigReplace) F.Write(TEXT("model = 'external edit'\n")); return true; });
		TestTrue(TEXT("Concurrent external config edit wins before commit"), Result.State == EState::Conflict && F.Text() == TEXT("model = 'external edit'\n"));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCodexProjectRecoveryTest, "NeoStack.NativeChat.ClientConnectionInstall.CodexProjectRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCodexProjectRecoveryTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	for (const ECheckpoint Stage : {ECheckpoint::JournalPrepared, ECheckpoint::BeforeConfigReplace, ECheckpoint::AfterConfigReplace, ECheckpoint::BeforeReceiptReplace, ECheckpoint::AfterReceiptReplace})
	{
		FFixture F(ERoute::CodexProject); F.Write(TEXT("# keep\nmodel = 'fixture'\n")); const auto Before = F.Read();
		const auto Interrupted = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point) { return Point != Stage; });
		TestTrue(TEXT("Interrupted Codex transaction retains recovery journal"), Interrupted.State == EState::RecoveryRequired && IFileManager::Get().FileExists(*F.Journal));
		const auto Saved = F.Read();
		TestTrue(TEXT("Inspect does not reconcile journal"), Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel).State == EState::RecoveryRequired && F.Read() == Saved);
		const auto Recovered = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		const bool Committed = Stage == ECheckpoint::AfterConfigReplace || Stage == ECheckpoint::BeforeReceiptReplace || Stage == ECheckpoint::AfterReceiptReplace;
		TestTrue(TEXT("Codex recovery follows actual commit boundary"), Recovered.State == EState::Unchanged && Recovered.bRecovered
			&& Recovered.bOwnedEntryUnchanged == Committed && !IFileManager::Get().FileExists(*F.Journal) && (Committed || F.Read() == Before));
		TestTrue(TEXT("Recovered setup remains usable"), Execute(F.Input, NeverCancel).bOwnedEntryUnchanged);
	}
	for (bool AfterCommit : {false, true})
	{
		FFixture F(ERoute::CodexProject); F.Write(TEXT("model = 'fixture'\n")); const auto Before = F.Read(); bool Cancel = false;
		const auto Result = ExecuteForTest(F.Input, [&] { return Cancel; }, [&](ECheckpoint Point)
		{ if (Point == (AfterCommit ? ECheckpoint::AfterConfigReplace : ECheckpoint::BeforeConfigReplace)) Cancel = true; return true; });
		TestTrue(TEXT("Codex cancellation respects commit boundary"), AfterCommit ? Result.State == EState::Committed && Result.bOwnershipRecorded
			: Result.State == EState::Cancelled && F.Read() == Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientConnectionInstallLifecycleTest, "NeoStack.NativeChat.ClientConnectionInstall.OwnedLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientConnectionInstallLifecycleTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	FFixture F;
	const auto Inspect = Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel);
	TestTrue(TEXT("Inspect creates no ownership directories or artifact cache"), Inspect.State == EState::Unchanged
		&& !IFileManager::Get().DirectoryExists(*FPaths::GetPath(F.Receipt)) && !IFileManager::Get().DirectoryExists(*F.Artifacts));
	const FString Original = TEXT("{\n\"unrelated\":9007199254740993,\"mcpServers\":{\"existing\":{\"command\":\"keep\",\"number\":-0.000e+999}},\"Case\":1,\"case\":2\n}\n");
	TestTrue(TEXT("Seed isolated user config"), F.Write(Original));
	const auto Installed = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("First connect commits exact owned entry and verified immutable artifact"), Installed.State == EState::Committed
		&& Installed.bRegistrationCommitted && Installed.bOwnershipRecorded && Installed.bOwnedEntryUnchanged && Installed.bArtifactVerified);
	TestTrue(TEXT("Unknown JSON and exact large/exponent numbers survive"), F.Text().Contains(TEXT("\"unrelated\":9007199254740993"), ESearchCase::CaseSensitive)
		&& F.Text().Contains(TEXT("\"number\":-0.000e+999"), ESearchCase::CaseSensitive)
		&& F.Text().Contains(TEXT("\"Case\":1,\"case\":2"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("Project with spaces and Unicode is explicitly pinned"), F.Text().Contains(TEXT("--project-dir"))
		&& Installed.InstalledExecutable.StartsWith(F.Artifacts) && IFileManager::Get().FileExists(*Installed.InstalledExecutable));
	TestTrue(TEXT("No acceptance claim from registration alone"), Installed.bNeedsHostApproval);
	const FString Edited = F.Text().Replace(TEXT("\"existing\":"), TEXT("\"later\":{\"command\":\"keep-later\"},\"existing\":"), ESearchCase::CaseSensitive);
	F.Write(Edited); const auto Independent = F.Read();
	TestTrue(TEXT("Repeat install is no-op after unrelated independent edits"), Execute(F.Input, NeverCancel).State == EState::Unchanged && F.Read() == Independent);
	F.SetSource(TEXT("fixture bridge B - never executed\n")); F.Input.Version = TEXT("fixture-2");
	const auto Updated = Execute(F.Input, NeverCancel);
	TestTrue(TEXT("Update selects another immutable digest and retains old executable"), Updated.State == EState::Committed
		&& Updated.InstalledExecutable != Installed.InstalledExecutable && IFileManager::Get().FileExists(*Installed.InstalledExecutable));
	const auto Removed = Execute(F.WithoutArtifact(EAction::Remove), NeverCancel);
	TestTrue(TEXT("Removal requires no bundled artifact and records completion"), Removed.State == EState::Removed
		&& Removed.bRegistrationCommitted && Removed.bOwnershipRecorded && !Removed.bEntryPresent);
	TestTrue(TEXT("Only owned entry removed; unrelated later edits and exact numbers remain"), !F.Text().Contains(TEXT("\"neostack\":"), ESearchCase::CaseSensitive)
		&& F.Text().Contains(TEXT("\"later\":{\"command\":\"keep-later\"}"), ESearchCase::CaseSensitive)
		&& F.Text().Contains(TEXT("9007199254740993")) && F.Text().Contains(TEXT("-0.000e+999")));
	TestTrue(TEXT("Removal never deletes either potentially referenced binary"), IFileManager::Get().FileExists(*Installed.InstalledExecutable)
		&& IFileManager::Get().FileExists(*Updated.InstalledExecutable));
	const auto AfterRemoval = F.Read();
	TestTrue(TEXT("Repeated removal is exact no-op"), Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Unchanged && F.Read() == AfterRemoval);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientConnectionInstallJsonTest, "NeoStack.NativeChat.ClientConnectionInstall.StrictJsonPreservation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientConnectionInstallJsonTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	const TArray<FString> Invalid{
		TEXT(""), TEXT("[]"), TEXT("{\"a\":1,\"a\":2}"), TEXT("{\"a\":{\"same\":1,\"\\u0073ame\":2}}"),
		TEXT("{\"a\":[1,]}"), TEXT("{\"a\":}"), TEXT("{\"a\":TRUE}"), TEXT("{\"a\":NaN}"),
		TEXT("{\"a\":01}"), TEXT("{\"a\":1e}"), TEXT("{\"a\":\"bad\ncontrol\"}"), TEXT("{\"a\":\"\\ud800\"}"),
		TEXT("{\"mcpServers\":false}"), TEXT("{}{}")};
	for (const FString& Bad : Invalid)
	{
		FFixture F; F.Write(Bad); const auto Before = F.Read(); const auto Result = Execute(F.Input, NeverCancel);
		TestTrue(TEXT("Malformed or duplicate input refuses without rewriting bytes/creating a receipt"), Result.State == EState::Conflict
			&& F.Read() == Before && !IFileManager::Get().FileExists(*F.Receipt));
	}
	{
		FFixture F; auto Raw = Bytes(TEXT("{\"a\":\"")); Raw.Add(0xc0); Raw.Add(0x80); Raw.Append(Bytes(TEXT("\"}")));
		FFileHelper::SaveArrayToFile(Raw, *F.Config);
		TestTrue(TEXT("Overlong UTF8 cannot be converted into a replacement and accepted"), Execute(F.Input, NeverCancel).State == EState::Conflict && F.Read() == Raw);
	}
	{
		FFixture F; F.Write(TEXT("{\"mcpServers\":{\"other\":{}},\"str\":\"}\\\"[,\",\"escaped\":{\"a\":1,\"A\":2}}"));
		const auto Result = Execute(F.Input, NeverCancel);
		TestTrue(TEXT("Escaped punctuation and case-distinct keys remain valid"), Result.State == EState::Committed
			&& F.Text().Contains(TEXT("\"escaped\":{\"a\":1,\"A\":2}"), ESearchCase::CaseSensitive));
	}
	{
		FFixture F; F.Write(TEXT("{\"mcpServers\":{\"neostack\":{\"disabled\":true,\"command\":\"user\"}}}")); const auto Before = F.Read();
		TestTrue(TEXT("Unowned same-name disabled entry is never taken over"), Execute(F.Input, NeverCancel).State == EState::Conflict && F.Read() == Before);
	}
	{
		FFixture F; const auto Installed = Execute(F.Input, NeverCancel); TestTrue(TEXT("Fixture registration committed"), Installed.State == EState::Committed);
		IFileManager::Get().Delete(*F.Receipt); const auto Before = F.Read();
		TestTrue(TEXT("Even byte-identical desired content without receipt is unowned"), Execute(F.Input, NeverCancel).State == EState::Conflict && F.Read() == Before);
	}
	{
		FFixture F; Execute(F.Input, NeverCancel); F.Write(F.Text().Replace(TEXT("\"type\":\"stdio\""), TEXT("\"type\":\"stdio\",\"disabled\":true")));
		const auto Before = F.Read();
		TestTrue(TEXT("An edited owned entry cannot be updated or removed"), Execute(F.Input, NeverCancel).State == EState::Conflict
			&& Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State == EState::Conflict && F.Read() == Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientConnectionInstallOwnershipTest, "NeoStack.NativeChat.ClientConnectionInstall.CancellationAndConflicts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientConnectionInstallOwnershipTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	{
		FFixture F; const auto Result = Execute(F.Input, [] { return true; });
		TestTrue(TEXT("Pre-cancelled input never creates registration or receipt"), Result.State == EState::Cancelled
			&& !IFileManager::Get().FileExists(*F.Config) && !IFileManager::Get().FileExists(*F.Receipt));
	}
	for (bool AfterCommit : {false, true})
	{
		FFixture F; F.Write(TEXT("{\"keep\":true}")); const auto Before = F.Read(); bool Cancel = false;
		const auto Result = ExecuteForTest(F.Input, [&] { return Cancel; }, [&](ECheckpoint Point)
		{ if (Point == (AfterCommit ? ECheckpoint::AfterConfigReplace : ECheckpoint::BeforeConfigReplace)) Cancel = true; return true; });
		TestTrue(TEXT("Cancellation reports the actual commit boundary"), AfterCommit
			? Result.State == EState::Committed && Result.bRegistrationCommitted && Result.bOwnershipRecorded
			: Result.State == EState::Cancelled && !Result.bRegistrationCommitted && F.Read() == Before);
		TestFalse(TEXT("Normal cancellation/finalization leaves no journal"), IFileManager::Get().FileExists(*F.Journal));
	}
	{
		FFixture F; F.Write(TEXT("{\"before\":true}")); const FString Independent = TEXT("{\"independent\":9007199254740993}");
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::BeforeConfigReplace) F.Write(Independent); return true; });
		TestTrue(TEXT("Final baseline comparison preserves an independent editor change"), Result.State == EState::Conflict && F.Read() == Bytes(Independent));
	}
	{
		FFixture F; EState Nested = EState::Failed;
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::JournalPrepared) Nested = Execute(F.WithoutArtifact(EAction::Remove), NeverCancel).State; return true; });
		TestTrue(TEXT("Cooperating overlapping transactions refuse immediately instead of racing"), Nested == EState::Conflict && Result.State == EState::Committed);
	}
	{
		FFixture F; F.Write(TEXT("{\"readOnly\":true}")); const auto Before = F.Read();
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*F.Config, true);
		const auto Result = Execute(F.Input, NeverCancel);
		TestTrue(TEXT("Read-only target is preserved with no registration claim"), Result.State == EState::Conflict && !Result.bRegistrationCommitted && F.Read() == Before);
	}
	{
		FFixture F; F.Write(TEXT("{\"lockedForRename\":true}")); const auto Before = F.Read(); HANDLE Held = INVALID_HANDLE_VALUE;
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{
			if (Point == ECheckpoint::BeforeConfigReplace)
				Held = ::CreateFileW(*F.Config, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
			return true;
		});
		TestTrue(TEXT("Fixture holds a real read-compatible but rename-denying handle"), Held != INVALID_HANDLE_VALUE);
		if (Held != INVALID_HANDLE_VALUE) ::CloseHandle(Held);
		TestTrue(TEXT("Actual replacement failure preserves original file without commit claim"), Result.State == EState::Failed
			&& !Result.bRegistrationCommitted && F.Read() == Before && !IFileManager::Get().FileExists(*F.Journal));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FClientConnectionInstallRecoveryTest, "NeoStack.NativeChat.ClientConnectionInstall.CrashRecovery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FClientConnectionInstallRecoveryTest::RunTest(const FString&)
{
	using namespace ClientConnectionInstallTestsPrivate;
	using namespace NeoStackClientConnectionInstall;
	for (ECheckpoint Stop : {ECheckpoint::JournalPrepared, ECheckpoint::AfterConfigReplace, ECheckpoint::BeforeReceiptReplace, ECheckpoint::AfterReceiptReplace})
	{
		FFixture F; F.Write(TEXT("{\"keep\":9007199254740993}")); const auto Before = F.Read();
		const auto Interrupted = ExecuteForTest(F.Input, NeverCancel, [Stop](ECheckpoint Point) { return Point != Stop; });
		TestTrue(TEXT("Interruption retains an explicit recovery journal"), Interrupted.State == EState::RecoveryRequired && IFileManager::Get().FileExists(*F.Journal));
		const auto Pending = Execute(F.WithoutArtifact(EAction::Inspect), NeverCancel);
		TestTrue(TEXT("Inspect observes pending recovery without finalizing it"), Pending.State == EState::RecoveryRequired && IFileManager::Get().FileExists(*F.Journal));
		if (Stop != ECheckpoint::JournalPrepared) F.Write(F.Text().Replace(TEXT("\"keep\":"), TEXT("\"later\":{\"untouched\":true},\"keep\":")));
		const auto Current = F.Read();
		const auto Recovered = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		TestTrue(TEXT("Recovery changes only ownership, preserving latest configuration bytes"), Recovered.State == EState::Unchanged && Recovered.bRecovered && F.Read() == Current);
		TestTrue(TEXT("Recovery distinguishes pre-commit and committed journal"), Stop == ECheckpoint::JournalPrepared
			? !Recovered.bOwnedEntryUnchanged && F.Read() == Before : Recovered.bOwnedEntryUnchanged && Recovered.bOwnershipRecorded && Recovered.bArtifactVerified);
		TestFalse(TEXT("Recovered journal removed"), IFileManager::Get().FileExists(*F.Journal));
		TestTrue(TEXT("Repeat reconciliation is harmless"), Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel).State == EState::Unchanged);
	}
	{
		FFixture F;
		const auto Interrupted = ExecuteForTest(F.Input, NeverCancel, [](ECheckpoint Point) { return Point != ECheckpoint::AfterConfigReplace; });
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Interrupted.InstalledExecutable, false); IFileManager::Get().Delete(*Interrupted.InstalledExecutable);
		const auto Result = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		TestTrue(TEXT("Receipt recovery cannot certify a deleted artifact"), Result.State == EState::Unchanged && Result.bOwnershipRecorded
			&& Result.bOwnedEntryUnchanged && !Result.bArtifactVerified);
	}
	{
		FFixture F; Execute(F.Input, NeverCancel);
		const auto Removed = ExecuteForTest(F.WithoutArtifact(EAction::Remove), NeverCancel, [](ECheckpoint Point) { return Point != ECheckpoint::AfterConfigReplace; });
		TestTrue(TEXT("Interrupted removal reports that registration was committed"), Removed.State == EState::RecoveryRequired && Removed.bRegistrationCommitted);
		const auto Result = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		TestTrue(TEXT("Removal receipt rolls forward without package data"), Result.State == EState::Unchanged && !Result.bEntryPresent && Result.bOwnershipRecorded);
	}
	{
		FFixture F; ExecuteForTest(F.Input, NeverCancel, [](ECheckpoint Point) { return Point != ECheckpoint::AfterConfigReplace; });
		F.Write(TEXT("{\"mcpServers\":{\"neostack\":{\"command\":\"independent\"}}}")); const auto Before = F.Read();
		TestTrue(TEXT("Changed own entry after crash refuses to acquire ownership"), Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel).State == EState::RecoveryRequired
			&& F.Read() == Before && !IFileManager::Get().FileExists(*F.Receipt));
	}
	{
		FFixture F;
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::BeforeReceiptReplace) IFileManager::Get().MakeDirectory(*F.Receipt); return true; });
		TestTrue(TEXT("Actual receipt rename failure retains committed registration and recoverable journal"), Result.State == EState::RecoveryRequired
			&& Result.bRegistrationCommitted && !Result.bOwnershipRecorded && IFileManager::Get().FileExists(*F.Journal));
		IFileManager::Get().DeleteDirectory(*F.Receipt, false, false);
		const auto Recovered = Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel);
		TestTrue(TEXT("Receipt finalizes once isolated blocking directory is removed"), Recovered.State == EState::Unchanged
			&& Recovered.bRecovered && Recovered.bOwnershipRecorded && Recovered.bOwnedEntryUnchanged);
	}
	{
		FFixture F; TestTrue(TEXT("Seed owned registration before update"), Execute(F.Input, NeverCancel).State == EState::Committed);
		F.SetSource(TEXT("fixture replacement after external receipt deletion\n")); F.Input.Version = TEXT("fixture-2");
		const auto Result = ExecuteForTest(F.Input, NeverCancel, [&](ECheckpoint Point)
		{ if (Point == ECheckpoint::AfterConfigReplace) IFileManager::Get().Delete(*F.Receipt); return true; });
		TestTrue(TEXT("Fresh missing receipt cannot reuse earlier hash and resurrect ownership"), Result.State == EState::RecoveryRequired
			&& Result.bRegistrationCommitted && !Result.bOwnershipRecorded && !IFileManager::Get().FileExists(*F.Receipt));
		TestTrue(TEXT("Recovery also preserves the externally removed receipt"), Execute(F.WithoutArtifact(EAction::Reconcile), NeverCancel).State == EState::RecoveryRequired
			&& !IFileManager::Get().FileExists(*F.Receipt));
	}
	return true;
}
#endif
