// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "AgentRuntime/ClientConnectionOperation.h"
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Skills/SkillInstallStore.h"
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI

namespace NeoStackNativeChat::ClientConnectUpgradeTests
{
struct FFixture
{
	FString Base, Root, Catalog, Source;
	NeoStackClientConnection::FContext Context;
	FFixture(NeoStackClientConnectionInstall::ERoute Route)
	{
		Base = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/ClientConnectUpgrade"));
		Root = Base / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Context.Route = Route; Context.ProjectDirectory = Root / TEXT("owned project"); Context.ArtifactRoot = Root / TEXT("cache"); Context.BundledDirectory = Root / TEXT("bundle");
		Catalog = Context.BundledDirectory / TEXT("neostack-connect.json"); Source = Context.BundledDirectory / TEXT("neostack-bridge.exe");
		IFileManager::Get().MakeDirectory(*Context.ProjectDirectory, true); IFileManager::Get().MakeDirectory(*Context.BundledDirectory, true);
	}
	bool Bundle(uint8 Fill, const FString& Version = TEXT("0.1.0"))
	{
		// Synthetic admitted bytes are deliberately never executed.
		TArray<uint8> Bytes; Bytes.Init(Fill, 128); uint8 Digest[SHA256_DIGEST_LENGTH]; SHA256(Bytes.GetData(), Bytes.Num(), Digest);
		const FString Json = FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"executable\":\"neostack-bridge.exe\",\"sha256\":\"%s\",\"sourceCommit\":\"%s\",\"sourceTreeSha256\":\"%s\",\"version\":\"%s\",\"sizeBytes\":128}"),
			*BytesToHex(Digest, SHA256_DIGEST_LENGTH).ToLower(), *FString::ChrN(40, 'a'), *FString::ChrN(64, 'b'), *Version);
		return FFileHelper::SaveArrayToFile(Bytes, *Source) && FFileHelper::SaveStringToFile(Json, *Catalog, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	bool Write(const FString& Path, const FString& Text)
	{
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	void AddSkill()
	{
		FNeoStackSkillPackage Package; Package.Skill.Name = TEXT("neostack-hello");
		Package.Skill.SourceId = TEXT("fixture.core"); Package.Skill.SourceVersion = TEXT("1");
		Package.Skill.SkillMdAbsPath = Root / TEXT("skill-source/neostack-hello/SKILL.md");
		Package.RelativeFiles = {TEXT("SKILL.md"), TEXT("helper.txt")};
		Write(Package.Skill.SkillMdAbsPath, TEXT("original canonical instructions"));
		Write(FPaths::GetPath(Package.Skill.SkillMdAbsPath) / TEXT("helper.txt"), TEXT("original canonical helper"));
		Context.Skills.Add(Package); Context.bIncludeSkills = true;
	}
	TArray<uint8> Read(const FString& Path) const { TArray<uint8> Bytes; FFileHelper::LoadFileToArray(Bytes, *Path); return Bytes; }
	TArray<FString> CachedFiles() const
	{
		TArray<FString> Files; IFileManager::Get().FindFilesRecursive(Files, *Context.ArtifactRoot, TEXT("*"), true, false); Files.Sort(); return Files;
	}
	~FFixture()
	{
		if (!FPaths::IsUnderDirectory(Root, Base) || FPaths::GetCleanFilename(Root).Len() != 32) return;
		TArray<FString> Files; IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		for (const auto& File : Files) FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*File, false);
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	}
};
NeoStackClientConnection::FResult Run(FAutomationTestBase& Test, FNativeChatBackgroundJobs& Jobs, const FFixture& F, NeoStackClientConnectionInstall::EAction Action)
{
	NeoStackClientConnection::FOperation Operation;
	Test.TestTrue(TEXT("The real connection operation is admitted to the owned worker"), Operation.Start(Jobs, F.Context, Action));
	const double End = FPlatformTime::Seconds() + 5;
	while (Operation.IsPending() && FPlatformTime::Seconds() < End) { Operation.Poll(); FPlatformProcess::Sleep(.001f); }
	Test.TestFalse(TEXT("Bounded source/receipt operation completed"), Operation.IsPending());
	const auto Result = Operation.GetResult(); Operation.Shutdown();
	// Ensure fixture paths outlive every executing worker, including a timeout.
	while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(.001f);
	if (Jobs.GetOutstandingJobs()) Jobs.Shutdown();
	return Result;
}
bool Settle(const TSharedRef<SWidget>& Panel, FNativeChatBackgroundJobs& Jobs)
{
	const double End = FPlatformTime::Seconds() + 5; bool Published = false;
	while ((!Published || Jobs.GetOutstandingJobs()) && FPlatformTime::Seconds() < End)
	{ Published |= PollNativeClientConnectForTest(Panel); FPlatformProcess::Sleep(.001f); }
	const bool Complete = Published && !Jobs.GetOutstandingJobs();
	if (Jobs.GetOutstandingJobs()) Jobs.Shutdown();
	return Complete;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientConnectDesiredBundle, "NeoStack.NativeChat.ClientConnect.DesiredBundle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientConnectDesiredBundle::RunTest(const FString&)
{
	using namespace NeoStackNativeChat; using namespace ClientConnectUpgradeTests; using namespace NeoStackClientConnectionInstall;
	FNativeChatBackgroundJobs Jobs; if (!TestTrue(TEXT("Isolated setup worker starts"), Jobs.Start(1, 2))) return false;
	for (const auto Route : {ERoute::ClaudeCodeProject, ERoute::CodexProject, ERoute::AntigravityProject, ERoute::AntigravityPlugin})
	for (const bool NewVersion : {false, true})
	{
		FFixture F(Route); TestTrue(TEXT("Own the initial bundle"), F.Bundle('A'));
		const FString Other = TEXT("{\"mcpServers\":{\"other\":{\"command\":\"keep\"}}}");
		if (Route == ERoute::ClaudeCodeProject) TestTrue(TEXT("Own an unrelated server entry"), FFileHelper::SaveStringToFile(Other, *(F.Context.ProjectDirectory / TEXT(".mcp.json"))));
		const auto Initial = Run(*this, Jobs, F, EAction::Connect);
		if (!TestTrue(TEXT("Initial production transaction verifies and records current bytes"), Initial.Installation.bOwnershipRecorded
			&& Initial.Installation.bArtifactVerified && Initial.bBundledArtifactAvailable && Initial.bDesiredArtifactCurrent)) continue;
		const auto Config = F.Read(Initial.Installation.RegistrationPath), Receipt = F.Read(Initial.Installation.ReceiptPath);
		const auto Cache = F.CachedFiles(); const auto OldBytes = F.Read(Initial.Installation.InstalledExecutable);
		TestTrue(TEXT("Replace only the fixture's desired bundle"), F.Bundle('B', NewVersion ? TEXT("1.0.0") : TEXT("0.1.0")));
		const auto Stale = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Intact old bytes differ from desired bytes for same/new versions"), Stale.Installation.State == EState::Unchanged
			&& Stale.Installation.bOwnedEntryUnchanged && Stale.Installation.bArtifactVerified && Stale.bBundledArtifactAvailable
			&& !Stale.bDesiredArtifactCurrent && Stale.BundleMessage.ToString().Contains(TEXT("Update")));
		TestTrue(TEXT("Check setup writes no registration, receipt or cached artifact"), Config == F.Read(Initial.Installation.RegistrationPath)
			&& Receipt == F.Read(Initial.Installation.ReceiptPath) && Cache == F.CachedFiles() && OldBytes == F.Read(Initial.Installation.InstalledExecutable));
		const auto Updated = Run(*this, Jobs, F, EAction::Connect);
		TestTrue(TEXT("Explicit Connect updates the exact owned entry without removal"), Updated.Installation.State == EState::Committed
			&& Updated.Installation.bOwnershipRecorded && Updated.bDesiredArtifactCurrent && Updated.Installation.InstalledExecutable != Initial.Installation.InstalledExecutable);
		TestTrue(TEXT("Old immutable bytes remain available to existing users"), OldBytes == F.Read(Initial.Installation.InstalledExecutable));
		if (Route == ERoute::ClaudeCodeProject)
		{
			FString UpdatedConfig; FFileHelper::LoadFileToString(UpdatedConfig, *Updated.Installation.RegistrationPath);
			TestTrue(TEXT("Updating preserves the unrelated server"), UpdatedConfig.Contains(TEXT("\"other\":{\"command\":\"keep\"}"), ESearchCase::CaseSensitive));
		}
		TestTrue(TEXT("Follow-up inspection confirms desired bytes"), Run(*this, Jobs, F, EAction::Inspect).bDesiredArtifactCurrent);
	}
	for (int32 Failure = 0; Failure < 4; ++Failure)
	{
		FFixture F(ERoute::ClaudeCodeProject); F.Bundle('A'); const auto Initial = Run(*this, Jobs, F, EAction::Connect);
		const auto Config = F.Read(Initial.Installation.RegistrationPath), Receipt = F.Read(Initial.Installation.ReceiptPath);
		if (Failure == 0) IFileManager::Get().Delete(*F.Catalog);
		if (Failure == 1) FFileHelper::SaveStringToFile(TEXT("{}"), *F.Catalog);
		if (Failure == 2) IFileManager::Get().Delete(*F.Source);
		if (Failure == 3) { TArray<uint8> Changed; Changed.Init('B', 128); FFileHelper::SaveArrayToFile(Changed, *F.Source); }
		const auto Unavailable = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Missing/invalid catalog or source never claims desired readiness"), Unavailable.Installation.bArtifactVerified
			&& !Unavailable.bBundledArtifactAvailable && !Unavailable.bDesiredArtifactCurrent && !Unavailable.BundleMessage.IsEmpty());
		TestFalse(TEXT("Unavailable desired source cannot be installed"), Run(*this, Jobs, F, EAction::Connect).Installation.bRegistrationCommitted);
		TestTrue(TEXT("Unavailable desired bundle preserves existing registration and ownership"), Config == F.Read(Initial.Installation.RegistrationPath) && Receipt == F.Read(Initial.Installation.ReceiptPath));
		if (Failure == 0)
		{
			F.Bundle('A', TEXT("2.0.0"));
			TestTrue(TEXT("A new version label with identical installed bytes stays current"), Run(*this, Jobs, F, EAction::Inspect).bDesiredArtifactCurrent);
			IFileManager::Get().Delete(*F.Catalog);
		}
		const auto Removed = Run(*this, Jobs, F, EAction::Remove);
		TestTrue(TEXT("Explicit owned removal does not require a healthy desired bundle"), Removed.Installation.State == EState::Removed);
		F.Bundle('A', TEXT("2.0.0")); Run(*this, Jobs, F, EAction::Connect);
		TestTrue(TEXT("A version label alone cannot make identical verified bytes stale"), Run(*this, Jobs, F, EAction::Inspect).bDesiredArtifactCurrent);
	}
	Jobs.Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientConnectDesiredSkill, "NeoStack.NativeChat.ClientConnect.DesiredSkill",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientConnectDesiredSkill::RunTest(const FString&)
{
	using namespace NeoStackNativeChat; using namespace ClientConnectUpgradeTests; using namespace NeoStackClientConnectionInstall;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
	for (const auto Route : {ERoute::ClaudeCodeProject, ERoute::CodexProject})
	for (const bool NewVersion : {false, true})
	{
		FFixture F(Route); F.Bundle('A'); F.AddSkill();
		const auto Initial = Run(*this, Jobs, F, EAction::Connect);
		if (!TestTrue(TEXT("Actual skill transaction establishes current owned source"), Initial.bSkillsReady && Initial.bDesiredArtifactCurrent)) continue;
		const FString Source = F.Context.Skills[0].Skill.SkillMdAbsPath;
		const FString Target = NeoStackSkillStore::TargetKey(Route == ERoute::ClaudeCodeProject ? ENeoStackSkillTarget::ClaudeCode : ENeoStackSkillTarget::SharedAgents);
		const FString Installed = NeoStackSkillStore::TargetPath(F.Context.ProjectDirectory, Target, TEXT("neostack-hello"), TEXT("SKILL.md"));
		const FString InstalledHelper = FPaths::GetPath(Installed) / TEXT("helper.txt");
		const auto Config = F.Read(Initial.Installation.RegistrationPath), Receipt = F.Read(Initial.Installation.ReceiptPath);
		const auto OldSkill = F.Read(Installed), OldHelper = F.Read(InstalledHelper);
		const FString ManifestPath = NeoStackSkillStore::ManifestPath(F.Context.ProjectDirectory);
		const auto Manifest = F.Read(ManifestPath);
		// Keep SKILL.md and the bridge unchanged: included canonical support bytes also matter.
		F.Write(FPaths::GetPath(Source) / TEXT("helper.txt"), TEXT("updated canonical helper"));
		if (NewVersion) F.Context.Skills[0].Skill.SourceVersion = TEXT("2");
		const auto Stale = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Same bridge with older intact canonical skill needs an explicit update"), Stale.bDesiredArtifactCurrent
			&& Stale.bSkillsOwned && !Stale.bSkillsReady && Stale.bSkillsUpdateAvailable && Stale.SkillsMessage.ToString().Contains(TEXT("Update")));
		TestTrue(TEXT("Skill freshness inspection changes no project or receipt bytes"), Config == F.Read(Initial.Installation.RegistrationPath)
			&& Receipt == F.Read(Initial.Installation.ReceiptPath) && Manifest == F.Read(ManifestPath)
			&& OldSkill == F.Read(Installed) && OldHelper == F.Read(InstalledHelper));
		const auto Updated = Run(*this, Jobs, F, EAction::Connect);
		TestTrue(TEXT("Explicit update reuses owned skill synchronization with unchanged bridge"), Updated.bDesiredArtifactCurrent
			&& Updated.bSkillsReady && !Updated.bSkillsUpdateAvailable && Updated.Skills.Updated == 1
			&& Updated.Installation.InstalledExecutable == Initial.Installation.InstalledExecutable);
		F.Write(Installed, TEXT("user-authored instructions")); const auto UserBytes = F.Read(Installed);
		F.Write(Source, TEXT("new canonical instructions"));
		const auto Edited = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Edited skills remain unready and are not described as a clean update"), !Edited.bSkillsReady && !Edited.bSkillsUpdateAvailable
			&& Edited.SkillsMessage.ToString().Contains(TEXT("edited")) && UserBytes == F.Read(Installed));
		const auto Preserved = Run(*this, Jobs, F, EAction::Connect);
		TestTrue(TEXT("Explicit update preserves edited skill and records upstream conflict"), !Preserved.bSkillsReady
			&& Preserved.Skills.Conflicts > 0 && UserBytes == F.Read(Installed));
		const auto Conflicted = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Conflict remains visible on later read-only check"), !Conflicted.bSkillsReady && Conflicted.SkillsMessage.ToString().Contains(TEXT("edited")));
	}
	for (const bool Edited : {false, true})
	{
		FFixture F(ERoute::ClaudeCodeProject); F.Bundle('A'); F.AddSkill(); const auto Initial = Run(*this, Jobs, F, EAction::Connect);
		if (!TestTrue(TEXT("Obsolete-file fixture starts with complete owned setup"), Initial.bSkillsReady)) continue;
		const FString Helper = NeoStackSkillStore::TargetPath(F.Context.ProjectDirectory, TEXT("claude"), TEXT("neostack-hello"), TEXT("helper.txt"));
		if (Edited) F.Write(Helper, TEXT("user-authored helper"));
		const auto Before = F.Read(Helper), Manifest = F.Read(NeoStackSkillStore::ManifestPath(F.Context.ProjectDirectory));
		F.Context.Skills[0].RelativeFiles = {TEXT("SKILL.md")};
		const auto Obsolete = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Entire owned file set participates in desired readiness"), Obsolete.bDesiredArtifactCurrent && !Obsolete.bSkillsReady
			&& Obsolete.bSkillsUpdateAvailable == !Edited && Before == F.Read(Helper)
			&& Manifest == F.Read(NeoStackSkillStore::ManifestPath(F.Context.ProjectDirectory)));
		const auto Updated = Run(*this, Jobs, F, EAction::Connect);
		const auto State = NeoStackSkillStore::Inspect(F.Context.ProjectDirectory);
		const bool StillOwned = State.Files.ContainsByPredicate([](const NeoStackSkillStore::FFile& File)
			{ return File.Target == TEXT("claude") && File.Name == TEXT("neostack-hello") && File.Relative == TEXT("helper.txt"); });
		if (Edited)
			TestTrue(TEXT("Explicit update preserves edited obsolete file and its review ownership"), !Updated.bSkillsReady && StillOwned
				&& Updated.Skills.UserEditsKept > 0 && Before == F.Read(Helper) && Updated.SkillsMessage.ToString().Contains(TEXT("edited")));
		else
			TestTrue(TEXT("Explicit update removes only the unchanged obsolete owned file"), Updated.bSkillsReady && !StillOwned
				&& Updated.Skills.OrphansRemoved == 1 && !IFileManager::Get().FileExists(*Helper));
		TestTrue(TEXT("Obsolete cleanup keeps the installed connector identity"), Updated.Installation.InstalledExecutable == Initial.Installation.InstalledExecutable);
	}
	for (int32 Failure = 0; Failure < 3; ++Failure)
	{
		FFixture F(ERoute::ClaudeCodeProject); F.Bundle('A'); F.AddSkill(); const auto Initial = Run(*this, Jobs, F, EAction::Connect);
		const FString Source = F.Context.Skills[0].Skill.SkillMdAbsPath;
		const auto Config = F.Read(Initial.Installation.RegistrationPath), Manifest = F.Read(NeoStackSkillStore::ManifestPath(F.Context.ProjectDirectory));
		if (Failure == 0) IFileManager::Get().Delete(*(FPaths::GetPath(Source) / TEXT("helper.txt")));
		if (Failure == 1) F.Write(Source, FString::ChrN(512 * 1024 + 1, 'x'));
		if (Failure == 2) F.Context.Skills[0].RelativeFiles.Add(TEXT("../outside.txt"));
		const auto Missing = Run(*this, Jobs, F, EAction::Inspect);
		TestTrue(TEXT("Missing, oversized or invalid desired skill never grants setup readiness"), Missing.bDesiredArtifactCurrent
			&& !Missing.bSkillsReady && !Missing.bSkillsUpdateAvailable && Missing.SkillsMessage.ToString().Contains(TEXT("unavailable or invalid")));
		TestTrue(TEXT("Source admission failure leaves configuration and ownership unchanged"), Config == F.Read(Initial.Installation.RegistrationPath)
			&& Manifest == F.Read(NeoStackSkillStore::ManifestPath(F.Context.ProjectDirectory)));
	}
	Jobs.Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeClientConnectUpdateAction, "NeoStack.NativeChat.ClientConnect.UpdateAction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeClientConnectUpdateAction::RunTest(const FString&)
{
	using namespace NeoStackNativeChat; using namespace ClientConnectUpgradeTests; using namespace OnboardingTests; using namespace NeoStackClientConnectionInstall;
	if (!TestTrue(TEXT("Slate is available for the actual guided widget"), FSlateApplication::IsInitialized())) return false;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
	for (int32 Scenario = 0; Scenario < 3; ++Scenario)
	{
		const bool Available = Scenario != 1;
		const auto Journey = CreateNativeOnboardingJourney(Key()); Journey->Choose(ENativeOnboardingRoute::ClaudeCodeCLI, Journey->Target());
		auto Stale = Ready(); Stale.bBundledArtifactAvailable = Available; Stale.bDesiredArtifactCurrent = false;
		Stale.BundleMessage = FText::FromString(Available ? TEXT("Update this project's connection to use the current NeoStack tools.") : TEXT("Repair the plugin, then check setup again."));
		if (Scenario == 2)
		{
			Stale.bDesiredArtifactCurrent = true; Stale.BundleMessage = FText();
			Stale.bSkillsRequired = true; Stale.bSkillsReady = false; Stale.bSkillsUpdateAvailable = true;
			Stale.SkillsMessage = FText::FromString(TEXT("Update this connection to use the current Unreal skill."));
		}
		FNativeProjectSetupGuidance Guidance; Guidance.bGuided = true;
		Guidance.Changed = [Journey, Target = Journey->Target()](const auto& R, bool Pending) { Journey->ObserveSetup(Target, R, Pending); };
		const auto Updates = MakeShared<std::atomic<int32>, ESPMode::ThreadSafe>(0);
		const auto Panel = BuildNativeClientConnectSettingsForTest({}, Jobs, [Stale, Updates](const auto&, EAction Action, TFunctionRef<bool()>)
		{ if (Action == EAction::Connect) { ++(*Updates); auto R = Ready(); R.bSkillsRequired = Stale.bSkillsRequired; R.bSkillsReady = R.bSkillsOwned = true; return R; } return Stale; }, Guidance);
		TestTrue(TEXT("Owned inspection settles"), Settle(Panel, Jobs)); SetNativeClientConnectAppLocated(Panel, true);
		TestTrue(TEXT("Intact old bridge or skill cannot advance guided setup"), !Journey->View().bSetupPrepared && !Journey->View().bCanContinue && !Journey->Continue(Journey->Target()));
		const auto Update = Button(Panel, TEXT("NativeConnect.Connect"));
		if (!Available)
		{
			// A blocked bundle hands the primary action to update recovery.
			TestFalse(TEXT("A blocked bundle withdraws the direct guided action"), Update.IsValid());
			TestTrue(TEXT("A blocked bundle offers explicit update recovery instead"), Button(Panel, TEXT("NativeConnect.OpenUpdates")).IsValid());
		}
		else
		{
			TestTrue(TEXT("Direct guided action remains visible with accurate availability"), Update && Update->IsEnabled());
			const auto Label = StaticCastSharedPtr<STextBlock>(Find(Panel, TEXT("NativeConnect.ConnectLabel")));
			TestTrue(TEXT("A stale intact bridge or skill has an explicit Update action"), Label && Label->GetText().ToString() == TEXT("Update connection"));
		}
		if (Available && Update)
		{
			Update->SimulateClick(); TestTrue(TEXT("Explicit update settles through the existing worker route"), Settle(Panel, Jobs));
			TestTrue(TEXT("Only the successful current update enables Continue"), Updates->load() == 1 && Journey->View().bSetupPrepared && Journey->View().bCanContinue);
			TestFalse(TEXT("Current setup hides the redundant update button"), Update->GetVisibility().IsVisible());
		}
		ShutdownNativeClientConnectSettings(Panel);
		if (Update) Update->SimulateClick();
		TestEqual(TEXT("A retained closed action cannot update again"), Updates->load(), Available ? 1 : 0);
	}
	Jobs.Shutdown(); return true;
}
#endif
