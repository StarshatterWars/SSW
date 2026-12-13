// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Skills/SkillInstallStore.h"
#include "AgentRuntime/ClientConnectionOperation.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace SkillInstallStoreTestsPrivate
{
bool Never() { return false; }
struct FFixture
{
	FString Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("OwnedSkillFixtures"));
	FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FString Root = Base / Id;
	FString Project = Root / TEXT("project");
	FString Source = Root / TEXT("source/fixture-skill");
	FNeoStackSkillPackage Package;
	bool bKeepFixture = false;
	FFixture()
	{
		IFileManager::Get().MakeDirectory(*Project, true);
		Package.Skill.Name = TEXT("fixture-skill"); Package.Skill.SourceId = TEXT("fixture.core"); Package.Skill.SourceVersion = TEXT("1");
		Package.Skill.SkillMdAbsPath = Source / TEXT("SKILL.md"); Package.RelativeFiles = {TEXT("SKILL.md"), TEXT("agents/openai.yaml")};
		Write(Package.Skill.SkillMdAbsPath, TEXT("upstream one")); Write(Source / TEXT("agents/openai.yaml"), TEXT("display_name: one"));
	}
	~FFixture()
	{
		if (bKeepFixture) return;
		FString Resolved = FPaths::ConvertRelativePathToFull(Root); FPaths::NormalizeDirectoryName(Resolved);
		FString Expected = FPaths::ConvertRelativePathToFull(Base / Id); FPaths::NormalizeDirectoryName(Expected);
		if (Id.Len() == 32 && Resolved == Expected && FPaths::GetPath(Resolved) == Base) IFileManager::Get().DeleteDirectory(*Resolved, false, true);
	}
	static bool Write(const FString& Path, const FString& Body)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		return FFileHelper::SaveStringToFile(Body, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	FString Path(const FString& Relative = TEXT("SKILL.md"), ENeoStackSkillTarget Target = ENeoStackSkillTarget::ClaudeCode) const
	{ return NeoStackSkillStore::TargetPath(Project, NeoStackSkillStore::TargetKey(Target), Package.Skill.Name, Relative); }
	FString Body(const FString& Path) const { FString Text; NeoStackSkillStore::ReadBody(Path, Text); return Text; }
	FNeoStackSkillSyncReport Install(ENeoStackSkillTarget Target = ENeoStackSkillTarget::ClaudeCode)
	{ return NeoStackSkillStore::Sync(Project, Target, {Package}, Never); }
};
} // namespace SkillInstallStoreTestsPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillSelectedOwnership, "NeoStack.NativeChat.Skills.SelectedOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillSelectedOwnership::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
	FFixture F;
	auto Initial = SyncEnrolled(F.Project, {F.Package.Skill}, Never);
	TestTrue(TEXT("Fresh startup is read-only"), Initial.Errors.IsEmpty() && !IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".neostack"))));
	const auto Installed = F.Install();
	if (!Installed.Errors.IsEmpty()) { F.bKeepFixture = true; AddError(FString::Join(Installed.Errors, TEXT(" | ")) + TEXT("; fixture: ") + F.Root); }
	TestEqual(TEXT("Entrypoint and reviewed support file installed"), Installed.Installed, 2);
	TestTrue(TEXT("No install errors"), Installed.Errors.IsEmpty());
	TestEqual(TEXT("Support file bytes preserved"), F.Body(F.Path(TEXT("agents/openai.yaml"))), FString(TEXT("display_name: one")));
	TestFalse(TEXT("Unselected shared target absent"), IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".agents"))));
	TestEqual(TEXT("Repeated install is two no-ops"), F.Install().NoOp, 2);
	const auto Resumed = SyncEnrolled(F.Project, {F.Package.Skill}, Never);
	TestTrue(TEXT("Enrollment resumes successfully"), Resumed.Errors.IsEmpty());
	TestFalse(TEXT("Restart does not enroll other app"), IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".agents"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillKeepUserOwnership, "NeoStack.NativeChat.Skills.KeepUserAcrossUpdates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillKeepUserOwnership::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
	FFixture F; TestTrue(TEXT("Both selected installs succeed"), F.Install().Errors.IsEmpty() && F.Install(ENeoStackSkillTarget::SharedAgents).Errors.IsEmpty());
	F.Write(F.Path(), TEXT("my own changes")); F.Write(F.Source / TEXT("SKILL.md"), TEXT("upstream two"));
	F.Write(FPaths::GetPath(F.Path()) / TEXT("SKILL.new.md"), TEXT("unowned neighboring file"));
	TestEqual(TEXT("Edited entrypoint becomes one conflict"), F.Install().Conflicts, 1);
	const auto Kept = Resolve(F.Project, ENeoStackSkillTarget::ClaudeCode, F.Package.Skill.Name, TEXT("keep-user"), Never);
	TestEqual(TEXT("Explicit keep recorded"), Kept.UserEditsKept, 1);
	F.Write(F.Source / TEXT("SKILL.md"), TEXT("upstream three"));
	TestEqual(TEXT("Later upstream still conflicts"), F.Install().Conflicts, 1);
	TestEqual(TEXT("Kept user bytes never become overwrite baseline"), F.Body(F.Path()), FString(TEXT("my own changes")));
	TestEqual(TEXT("Other target untouched"), F.Body(F.Path(TEXT("SKILL.md"), ENeoStackSkillTarget::SharedAgents)), FString(TEXT("upstream one")));
	TestTrue(TEXT("Other selected target updates independently"), F.Install(ENeoStackSkillTarget::SharedAgents).Errors.IsEmpty());
	const auto Taken = Resolve(F.Project, ENeoStackSkillTarget::ClaudeCode, F.Package.Skill.Name, TEXT("take-new"), Never);
	TestEqual(TEXT("Explicit take-new applies reviewed entrypoint"), Taken.Updated, 1);
	TestEqual(TEXT("Upstream bytes read back"), F.Body(F.Path()), FString(TEXT("upstream three")));
	TestEqual(TEXT("Unowned neighbor survives"), F.Body(FPaths::GetPath(F.Path()) / TEXT("SKILL.new.md")), FString(TEXT("unowned neighboring file")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillRecoveryOwnership, "NeoStack.NativeChat.Skills.CancellationAndRecovery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillRecoveryOwnership::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
	for (const auto Stage : {ECheckpoint::JournalPrepared, ECheckpoint::BeforeFileReplace, ECheckpoint::AfterFileReplace, ECheckpoint::AfterManifestReplace})
	{
		FFixture F; bool Interrupted = false;
		const auto Partial = SyncForTest(F.Project, ENeoStackSkillTarget::ClaudeCode, {F.Package}, Never, [&](ECheckpoint Current) { if (!Interrupted && Current == Stage) { Interrupted = true; return false; } return true; });
		TestTrue(TEXT("Interrupted operation retains recovery outcome"), Partial.bRecoveryRequired);
		const auto Retry = F.Install();
		TestTrue(TEXT("Recovery retry completes"), Retry.Errors.IsEmpty() && !Retry.bRecoveryRequired);
		TestEqual(TEXT("Recovered entrypoint"), F.Body(F.Path()), FString(TEXT("upstream one")));
		TestTrue(TEXT("Both file receipts retained"), Inspect(F.Project).Files.Num() == 2);

		FFixture Startup;
		SyncForTest(Startup.Project, ENeoStackSkillTarget::ClaudeCode, {Startup.Package}, Never, [&](ECheckpoint Current) { return Current != Stage; });
		const auto Resumed = SyncEnrolled(Startup.Project, {Startup.Package.Skill}, Never);
		TestTrue(TEXT("Startup recovers interrupted first operation"), Resumed.Errors.IsEmpty() && !Resumed.bRecoveryRequired);
		const bool Committed = Stage == ECheckpoint::AfterFileReplace || Stage == ECheckpoint::AfterManifestReplace;
		TestEqual(TEXT("Startup enrollment follows actual file commit"), Inspect(Startup.Project).Files.Num(), Committed ? 2 : 0);
		TestEqual(TEXT("Uncommitted startup preparation does not install"), IFileManager::Get().FileExists(*Startup.Path()), Committed);
		TestFalse(TEXT("Startup finishes or discards its journal"), IFileManager::Get().FileExists(*(Startup.Project / TEXT(".neostack/skills-journal.json"))));
	}
	FFixture F; bool Cancelled = false;
	const auto Before = SyncForTest(F.Project, ENeoStackSkillTarget::ClaudeCode, {F.Package}, [&] { return Cancelled; }, [&](ECheckpoint Stage) { if (Stage == ECheckpoint::BeforeFileReplace) Cancelled = true; return true; });
	TestTrue(TEXT("Precommit cancellation reported"), Before.bCancelled);
	TestFalse(TEXT("Precommit cancellation leaves no entrypoint"), IFileManager::Get().FileExists(*F.Path()));
	TestTrue(TEXT("Retry after cancellation succeeds"), F.Install().Errors.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillRemovalOwnership, "NeoStack.NativeChat.Skills.RemovalAndMalformedState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillRemovalOwnership::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
	for (const auto Stage : {ECheckpoint::AfterFileReplace, ECheckpoint::AfterManifestReplace})
	{
		FFixture Partial;
		SyncForTest(Partial.Project, ENeoStackSkillTarget::ClaudeCode, {Partial.Package}, Never,
			[](ECheckpoint Current) { return Current != ECheckpoint::AfterFileReplace; });
		const auto RemovedPartial = RemoveForTest(Partial.Project, ENeoStackSkillTarget::ClaudeCode, {Partial.Package.Skill.Name},
			[&](ECheckpoint Current) { return Current != Stage; });
		TestTrue(TEXT("Removal of partial install retains recoverable journal"), RemovedPartial.bRecoveryRequired);
		const auto Recovered = SyncEnrolled(Partial.Project, {Partial.Package.Skill}, Never);
		TestTrue(TEXT("Interrupted partial removal recovers"), Recovered.Errors.IsEmpty() && !Recovered.bRecoveryRequired);
		const auto State = Inspect(Partial.Project);
		TestTrue(TEXT("Partial package fully unenrolled with valid metadata"), State.bValid && State.Packages.IsEmpty() && State.Files.IsEmpty());
		TestFalse(TEXT("Removed partial entrypoint does not return"), IFileManager::Get().FileExists(*Partial.Path()));
		TestFalse(TEXT("Unwritten support file remains absent"), IFileManager::Get().FileExists(*Partial.Path(TEXT("agents/openai.yaml"))));
	}
	FFixture F; TestTrue(TEXT("Initial selection succeeds"), F.Install().Errors.IsEmpty());
	F.Write(F.Path(TEXT("agents/openai.yaml")), TEXT("my custom support"));
	const auto Removed = Remove(F.Project, ENeoStackSkillTarget::ClaudeCode, {F.Package.Skill.Name}, Never);
	TestTrue(TEXT("Removal succeeded"), Removed.Errors.IsEmpty() && !Removed.bRecoveryRequired);
	TestEqual(TEXT("Only unchanged entrypoint removed"), Removed.OrphansRemoved, 1);
	TestEqual(TEXT("Edited support preserved"), F.Body(F.Path(TEXT("agents/openai.yaml"))), FString(TEXT("my custom support")));
	TestTrue(TEXT("Enrollment removed"), Inspect(F.Project).Packages.IsEmpty());
	SyncEnrolled(F.Project, {F.Package.Skill}, Never);
	TestFalse(TEXT("Startup does not resurrect removed skill"), IFileManager::Get().FileExists(*F.Path()));
	F.Write(ManifestPath(F.Project), TEXT("{\"version\":2,\"version\":1}"));
	const auto Invalid = F.Install();
	TestFalse(TEXT("Malformed manifest refused"), Invalid.Errors.IsEmpty());
	TestEqual(TEXT("Malformed ownership preserved"), F.Body(ManifestPath(F.Project)), FString(TEXT("{\"version\":2,\"version\":1}")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillAdmissionOwnership, "NeoStack.NativeChat.Skills.AdmissionAndLegacy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillAdmissionOwnership::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
	{
		FFixture Limit;
		Limit.Package.RelativeFiles = {TEXT("SKILL.md")};
		for (int32 I = 0; I < 31; ++I)
		{
			const FString Name = FString::Printf(TEXT("support-%d.md"), I);
			Limit.Package.RelativeFiles.Add(Name); Limit.Write(Limit.Source / Name, TEXT("reviewed support"));
		}
		TestTrue(TEXT("Maximum allowed package installs"), Limit.Install().Errors.IsEmpty());
		const FString Before = Limit.Body(ManifestPath(Limit.Project));
		Limit.Package.RelativeFiles = {TEXT("SKILL.md"), TEXT("additional.md")}; Limit.Write(Limit.Source / TEXT("additional.md"), TEXT("new support"));
		TestFalse(TEXT("Over-limit merged enrollment refused"), Limit.Install().Errors.IsEmpty());
		TestEqual(TEXT("Refused expansion preserves original manifest"), Limit.Body(ManifestPath(Limit.Project)), Before);
		TestTrue(TEXT("Original maximum package still readable"), Inspect(Limit.Project).bValid);
		TestFalse(TEXT("Refused extra file remains absent"), IFileManager::Get().FileExists(*Limit.Path(TEXT("additional.md"))));
	}
	{
		FFixture Casing;
		TestTrue(TEXT("Original path casing installs"), Casing.Install().Errors.IsEmpty());
		const FString Before = Casing.Body(ManifestPath(Casing.Project));
		auto Alias = Casing.Package; Alias.RelativeFiles = {TEXT("SKILL.md"), TEXT("agents/OpenAI.yaml")};
		Casing.Write(Casing.Package.Skill.SkillMdAbsPath, TEXT("upstream change held back"));
		Casing.Write(Casing.Source / TEXT("agents/OpenAI.yaml"), TEXT("case alias update"));
		const auto Refused = Sync(Casing.Project, ENeoStackSkillTarget::ClaudeCode, {Alias}, Never);
		TestFalse(TEXT("Case-only enrollment change refused"), Refused.Errors.IsEmpty());
		TestTrue(TEXT("Case alias refusal preserves exact receipt"), Casing.Body(ManifestPath(Casing.Project)).Equals(Before, ESearchCase::CaseSensitive));
		TestEqual(TEXT("Case alias refuses all package writes"), Casing.Body(Casing.Path()), FString(TEXT("upstream one")));
		TestEqual(TEXT("Original support bytes preserved"), Casing.Body(Casing.Path(TEXT("agents/openai.yaml"))), FString(TEXT("display_name: one")));
		const auto State = Inspect(Casing.Project);
		TestTrue(TEXT("Case alias creates no duplicate receipt"), State.bValid && State.Files.Num() == 2);
	}
	FFixture F; auto Bad = F.Package; Bad.RelativeFiles.Add(TEXT("../outside.md"));
	TestFalse(TEXT("Support traversal refused"), Sync(F.Project, ENeoStackSkillTarget::ClaudeCode, {Bad}, Never).Errors.IsEmpty());
	TestFalse(TEXT("Bad package creates no target"), IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".claude"))));
	auto BadEntrypoint = F.Package; BadEntrypoint.RelativeFiles = {TEXT("skill.md")};
	TestFalse(TEXT("Entrypoint allowlist requires exact SKILL.md casing"), Sync(F.Project, ENeoStackSkillTarget::ClaudeCode, {BadEntrypoint}, Never).Errors.IsEmpty());
	BadEntrypoint = F.Package; BadEntrypoint.Skill.SkillMdAbsPath = F.Source / TEXT("skill.md");
	TestFalse(TEXT("Source entrypoint requires exact SKILL.md casing"), Sync(F.Project, ENeoStackSkillTarget::ClaudeCode, {BadEntrypoint}, Never).Errors.IsEmpty());
	auto BadMetadata = F.Package; BadMetadata.Skill.SourceId = TEXT("invalid\nsource");
	TestFalse(TEXT("Metadata that cannot round-trip its receipt is refused"), Sync(F.Project, ENeoStackSkillTarget::ClaudeCode, {BadMetadata}, Never).Errors.IsEmpty());
	F.Write(F.Path(), TEXT("existing legacy bytes"));
	F.Write(ManifestPath(F.Project), TEXT("{\"version\":1,\"skills\":{\"fixture-skill\":{\"sourceId\":\"fixture.core\",\"sourceVersion\":\"0\",\"shippedDigest\":\"legacy\",\"writtenDigest\":\"legacy\",\"conflictPending\":false}}}"));
	const auto Legacy = SyncEnrolled(F.Project, {F.Package.Skill}, Never);
	TestTrue(TEXT("Legacy metadata migration succeeded"), Legacy.Errors.IsEmpty());
	TestEqual(TEXT("Legacy bytes preserved as unowned"), F.Body(F.Path()), FString(TEXT("existing legacy bytes")));
	TestFalse(TEXT("Legacy migration does not add missing other target"), IFileManager::Get().DirectoryExists(*(F.Project / TEXT(".agents"))));
	TestEqual(TEXT("Legacy disagreement exposed"), Legacy.Conflicts, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillConnectionFlow, "NeoStack.NativeChat.Skills.ConnectionFlow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FSkillConnectionFlow::RunTest(const FString&)
{
	using namespace SkillInstallStoreTestsPrivate;
	using namespace NeoStackSkillStore;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	for (const auto Route : {NeoStackClientConnectionInstall::ERoute::ClaudeCodeProject, NeoStackClientConnectionInstall::ERoute::CodexProject})
	{
	const ENeoStackSkillTarget Target = Route == NeoStackClientConnectionInstall::ERoute::CodexProject ? ENeoStackSkillTarget::SharedAgents : ENeoStackSkillTarget::ClaudeCode;
	FFixture F; NeoStackClientConnection::FContext Context;
	Context.Route = Route; Context.ProjectDirectory = F.Project; Context.ArtifactRoot = F.Root / TEXT("cache"); Context.BundledDirectory = F.Root / TEXT("bundle");
	Context.Skills = {F.Package}; Context.bIncludeSkills = true;
	// This test admits exact dummy bytes through a fixture catalog; it never
	// executes them.
	FString Dummy; for (int32 I = 0; I < 160; ++I) Dummy += TEXT("x");
	const FString Binary = Context.BundledDirectory / TEXT("neostack-bridge.exe"); F.Write(Binary, Dummy);
	bool Readable = false, Exists = false; const FString Sha = FileDigest(Binary, Readable, Exists);
	const FString Catalog = FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"executable\":\"neostack-bridge.exe\",\"version\":\"0.1.0\",\"sizeBytes\":160,\"sha256\":\"%s\",\"sourceCommit\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"sourceTreeSha256\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\"}"), *Sha);
	F.Write(Context.BundledDirectory / TEXT("neostack-connect.json"), Catalog);
	const auto Connected = NeoStackClientConnection::Run(Context, NeoStackClientConnectionInstall::EAction::Connect, Never);
	TestTrue(TEXT("Connect commits registration and both selected skill files"), Connected.Installation.bRegistrationCommitted && Connected.bSkillsReady && Connected.bSkillsOwned);
	TestTrue(TEXT("Selected route writes only its skill directory"), IFileManager::Get().FileExists(*F.Path(TEXT("SKILL.md"), Target)) && !IFileManager::Get().DirectoryExists(*(F.Project / (Target == ENeoStackSkillTarget::SharedAgents ? TEXT(".claude") : TEXT(".agents")))));
	const auto Checked = NeoStackClientConnection::Run(Context, NeoStackClientConnectionInstall::EAction::Inspect, Never);
	TestTrue(TEXT("Check observes real skill ownership"), Checked.bSkillsReady && Checked.bSkillsOwned);
	F.Write(F.Path(TEXT("SKILL.md"), Target), TEXT("kept personalized instruction"));
	const auto Removed = NeoStackClientConnection::Run(Context, NeoStackClientConnectionInstall::EAction::Remove, Never);
	const bool bShared = Target == ENeoStackSkillTarget::SharedAgents;
	TestTrue(TEXT("Disconnect removes its registration"), Removed.Installation.State == NeoStackClientConnectionInstall::EState::Removed);
	TestEqual(TEXT("Shared skill enrollment survives disconnect; dedicated Claude enrollment is removed"), Removed.bSkillsOwned, bShared);
	TestEqual(TEXT("Remove preserves personalized skill"), F.Body(F.Path(TEXT("SKILL.md"), Target)), FString(TEXT("kept personalized instruction")));
	TestEqual(TEXT("Disconnect retains shared support files and removes dedicated owned support"), IFileManager::Get().FileExists(*F.Path(TEXT("agents/openai.yaml"), Target)), bShared);
	// An initial committed skill can exist before its first manifest. Dedicated
	// connection removal recovers it; shared disconnect must preserve it until
	// the skill store receives an explicit removal request, even with MCP absent.
	IFileManager::Get().Delete(*F.Path(TEXT("SKILL.md"), Target), true, false, true);
	IFileManager::Get().Delete(*ManifestPath(F.Project), true, false, true);
	const auto Partial = SyncForTest(F.Project, Target, {F.Package}, Never,
		[](ECheckpoint Stage) { return Stage != ECheckpoint::AfterFileReplace; });
	TestTrue(TEXT("Initial skill commit interrupted before receipt"), Partial.bRecoveryRequired);
	TestFalse(TEXT("No manifest exists before connection removal"), Inspect(F.Project).bExists);
	const FString PendingJournal = F.Project / TEXT(".neostack/skills-journal.json");
	const FString JournalBefore = F.Body(PendingJournal);
	const auto PartialRemoved = NeoStackClientConnection::Run(Context, NeoStackClientConnectionInstall::EAction::Remove, Never);
	if (bShared)
	{
		TestTrue(TEXT("Shared disconnect preserves a pending skill file"), IFileManager::Get().FileExists(*F.Path(TEXT("SKILL.md"), Target)));
		TestEqual(TEXT("Shared disconnect preserves the exact recovery journal"), F.Body(PendingJournal), JournalBefore);
		const auto ExplicitRemoval = NeoStackSkillStore::Remove(F.Project, Target, {F.Package.Skill.Name}, Never, &Context.Skills);
		TestTrue(TEXT("Explicit skill removal recovers pending shared ownership"), ExplicitRemoval.Errors.IsEmpty() && !ExplicitRemoval.bRecoveryRequired);
	}
	TestTrue(TEXT("Connection removal recovers pending skill ownership"), PartialRemoved.Skills.Errors.IsEmpty() && !PartialRemoved.Skills.bRecoveryRequired);
	TestFalse(TEXT("Pending owned skill removed"), IFileManager::Get().FileExists(*F.Path(TEXT("SKILL.md"), Target)));
	TestFalse(TEXT("Pending ownership journal retired"), IFileManager::Get().FileExists(*(F.Project / TEXT(".neostack/skills-journal.json"))));
	auto Foreign = F.Package; Foreign.Skill.SourceId = TEXT("other.owner");
	TestTrue(TEXT("Other source can enroll after removal"), Sync(F.Project, Target, {Foreign}, Never).Errors.IsEmpty());
	const auto ForeignRemoved = NeoStackClientConnection::Run(Context, NeoStackClientConnectionInstall::EAction::Remove, Never);
	TestTrue(TEXT("Connection removal preserves different source ownership"), ForeignRemoved.Skills.Errors.IsEmpty() && Inspect(F.Project).Packages.Num() == 1 && IFileManager::Get().FileExists(*F.Path(TEXT("SKILL.md"), Target)));
	}
#endif
	return true;
}
#endif
