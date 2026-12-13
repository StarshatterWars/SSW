// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatClaudeDesktopTestFixture.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include <atomic>
#define UI UI_ST
THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#undef UI
namespace NeoStackNativeChat
{
namespace
{
TArray<uint8> DesktopBytes(const FString& S)
{ FTCHARToUTF8 E(*S); TArray<uint8> B; B.Append(reinterpret_cast<const uint8*>(E.Get()), E.Length()); return B; }
struct FDesktopPackageInput
{
	TArray<uint8> Binary, Catalog, Template, License;
	FString Resource;
	bool Init()
	{
		const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI")); if (!Plugin) return false;
		Resource = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources/Connect"));
		if (!FFileHelper::LoadFileToArray(Template, *(Resource / TEXT("mcpb-manifest.template.json")))
			|| !FFileHelper::LoadFileToArray(License, *(Resource / TEXT("BINARY-LICENSE.txt")))) return false;
		Binary.SetNumZeroed(256); Binary[0] = 'M'; Binary[1] = 'Z'; Binary[60] = 64;
		Binary[64] = 'P'; Binary[65] = 'E'; Binary[68] = 0x64; Binary[69] = 0x86;
		Binary[84] = 112; Binary[86] = 0x22; Binary[88] = 0x0b; Binary[89] = 2; Binary[156] = 3;
		uint8 Digest[32]; SHA256(Binary.GetData(), Binary.Num(), Digest);
		Catalog = DesktopBytes(FString::Printf(TEXT("{\"schemaVersion\":1,\"id\":\"neostack-connect\",\"platform\":\"win32-x64\",\"version\":\"0.1.0\",\"sourceCommit\":\"%s\",\"sourceDirty\":false,\"sourceTreeSha256\":\"%s\",\"executable\":\"neostack-bridge.exe\",\"sizeBytes\":256,\"sha256\":\"%s\"}"),
			*FString::ChrN(40, 'a'), *FString::ChrN(64, 'b'), *BytesToHex(Digest, 32).ToLower()));
		return true;
	}
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopPackageAdmission, "NeoStack.NativeChat.DesktopChat.PackageAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopPackageAdmission::RunTest(const FString&)
{
	FDesktopPackageInput F; if (!TestTrue(TEXT("Canonical shared package resources exist"), F.Init())) return false;
	TArray<uint8> Zip; FString Error;
	TestTrue(TEXT("Real ZIP writer/readback accepts canonical Windows executable"), NeoStackClaudeDesktop::BuildForTest(F.Catalog, F.Binary, F.Template, F.License, Zip, Error));
	TestTrue(TEXT("Produced actual ZIP data"), Zip.Num() > F.Binary.Num() && Zip[0] == 'P' && Zip[1] == 'K');
	FString CatalogText; FFileHelper::BufferToString(CatalogText, F.Catalog.GetData(), F.Catalog.Num());
	const auto FirstZip = Zip;
	TestTrue(TEXT("Catalog whitespace does not change canonical package"), NeoStackClaudeDesktop::BuildForTest(DesktopBytes(CatalogText.Replace(TEXT(","), TEXT(",\n"))), F.Binary, F.Template, F.License, Zip, Error));
	TestTrue(TEXT("Canonical contents yield identical native archive"), FirstZip == Zip);
	for (const FString& Invalid : {
		CatalogText.Replace(TEXT("\"sourceDirty\":false"), TEXT("\"sourceDirty\":true")),
		CatalogText.Replace(TEXT("\"sizeBytes\":256"), TEXT("\"sizeBytes\":\"256\"")),
		CatalogText.Replace(TEXT("\"platform\":\"win32-x64\""), TEXT("\"platform\":\"darwin-arm64\"")),
		CatalogText.Replace(TEXT("\"schemaVersion\":1"), TEXT("\"schemaVersion\":1,\"schemaVersion\":1"))})
		TestFalse(TEXT("Dirty, coerced, wrong-platform and duplicate catalog refused"), NeoStackClaudeDesktop::BuildForTest(DesktopBytes(Invalid), F.Binary, F.Template, F.License, Zip, Error));
	F.Template.Add(' ');
	TestFalse(TEXT("Changed launch metadata is refused"), NeoStackClaudeDesktop::BuildForTest(F.Catalog, F.Binary, F.Template, F.License, Zip, Error));
	F.Template.Pop(); F.Binary[87] |= 0x20;
	TestFalse(TEXT("A PE DLL is not an executable package"), NeoStackClaudeDesktop::BuildForTest(F.Catalog, F.Binary, F.Template, F.License, Zip, Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopPackageCache, "NeoStack.NativeChat.DesktopChat.CacheAndHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopPackageCache::RunTest(const FString&)
{
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	using namespace NeoStackClaudeDesktop;
	FDesktopPackageInput F; if (!TestTrue(TEXT("Package fixture initializes"), F.Init())) return false;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/DesktopChatCache") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FContext C; C.BundledDirectory = Root / TEXT("bundle"); C.ResourceDirectory = F.Resource; C.ArtifactRoot = Root / TEXT("cache"); C.ClaudeExecutable = Root / TEXT("Claude.exe");
	IFileManager::Get().MakeDirectory(*C.BundledDirectory, true);
	FFileHelper::SaveArrayToFile(F.Binary, *(C.BundledDirectory / TEXT("neostack-bridge.exe")));
	FFileHelper::SaveArrayToFile(F.Catalog, *(C.BundledDirectory / TEXT("neostack-connect.json")));
	const FString Sentinel = Root / TEXT("claude_desktop_config.json"); FFileHelper::SaveStringToFile(TEXT("preserved existing config"), *Sentinel);
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
	std::atomic<int32> Opens{0};
	auto Perform = [&](EAction A, bool Cancelled, bool OpensSuccessfully)
	{
		FBackgroundJobScope Scope;
		auto Future = Jobs.Submit<FResult>(Scope, [C, A, Cancelled, OpensSuccessfully, &Opens](const FBackgroundJobCancellation& Token)
		{
			return RunForTest(C, A, [&] { return Cancelled || Token.IsCancelled(); },
				[&](const FString& Package, const FString& App) { if (!IsInGameThread() && App.Equals(C.ClaudeExecutable, ESearchCase::CaseSensitive) && Package.EndsWith(TEXT(".mcpb"))) ++Opens; return OpensSuccessfully; });
		});
		if (!TestTrue(TEXT("Bounded package worker completion"), Future.WaitFor(FTimespan::FromSeconds(10)))) return FResult();
		auto Value = Future.Get(); return Value ? MoveTemp(*Value) : FResult();
	};
	const auto Cancelled = Perform(EAction::Connect, true, true);
	TestEqual(TEXT("Pre-cancel is explicit"), Cancelled.State, EState::Cancelled); TestEqual(TEXT("Cancelled work never opens host"), Opens.load(), 0);
	const auto First = Perform(EAction::Connect, false, true);
	TestEqual(TEXT("Initial Connect requests host open"), First.State, EState::OpenRequested);
	TestTrue(TEXT("Verified package and receipt retained"), First.bPackageVerified && IFileManager::Get().FileExists(*First.ReceiptPath));
	const auto Retry = Perform(EAction::Open, false, false);
	TestEqual(TEXT("Missing handler stays prepared"), Retry.State, EState::Prepared);
	TestEqual(TEXT("Retry uses identical content-addressed package"), First.PackagePath, Retry.PackagePath);
	TArray<uint8> Receipt; FFileHelper::LoadFileToArray(Receipt, *First.ReceiptPath);
	FString ReceiptText; FFileHelper::BufferToString(ReceiptText, Receipt.GetData(), Receipt.Num());
	TestTrue(TEXT("Receipt does not claim installation"), ReceiptText.Contains(TEXT("\"installed\":false")));
	FFileHelper::SaveStringToFile(TEXT("external modification"), *First.PackagePath);
	const int32 Before = Opens.load(); const auto Conflict = Perform(EAction::Open, false, true);
	TestEqual(TEXT("Changed cached bytes refuse handoff"), Conflict.State, EState::Failed); TestEqual(TEXT("No changed file opened"), Opens.load(), Before);
	FString Existing; FFileHelper::LoadFileToString(Existing, *Sentinel); TestEqual(TEXT("Other configuration preserved"), Existing, FString(TEXT("preserved existing config")));
	Jobs.Shutdown(); IFileManager::Get().DeleteDirectory(*Root, false, true);
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopBundledPackage, "NeoStack.NativeChat.DesktopChat.BundledPackageReadback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopBundledPackage::RunTest(const FString&)
{
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
	const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("NeoStackAI"));
	if (!TestTrue(TEXT("Installed plugin available"), Plugin.IsValid())) return false;
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/DesktopChatBundledPackage") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
	NeoStackClaudeDesktop::FContext C; C.BundledDirectory = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Binaries/Win64"));
	C.ResourceDirectory = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir() / TEXT("Resources/Connect")); C.ArtifactRoot = Root;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 1)) return false;
	FBackgroundJobScope Scope;
	auto Future = Jobs.Submit<NeoStackClaudeDesktop::FResult>(Scope, [C](const FBackgroundJobCancellation& Token)
	{
		// Production bounded read/build/cache path; only the host opener is disabled.
		return NeoStackClaudeDesktop::RunForTest(C, NeoStackClaudeDesktop::EAction::Connect, [&] { return Token.IsCancelled(); }, {});
	});
	const bool Ready = Future.WaitFor(FTimespan::FromSeconds(10)); TestTrue(TEXT("Actual package worker finishes"), Ready);
	if (Ready)
	{
		const auto Result = Future.Get();
		if (TestTrue(TEXT("Actual package result retained"), Result.IsSet()))
		{
			TestTrue(TEXT("Native producer verified bundled package and receipt"), Result->bPackageVerified && Result->State == NeoStackClaudeDesktop::EState::Prepared);
			AddInfo(TEXT("Native package readback artifact (no host invocation): ") + Result->PackagePath);
		}
	}
	Jobs.Shutdown();
#endif
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopPackageOwnership, "NeoStack.NativeChat.DesktopChat.OperationOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopPackageOwnership::RunTest(const FString&)
{
	using namespace NeoStackClaudeDesktop;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 2)) return false;
	struct FGate { FEventRef Started{EEventMode::ManualReset}, Release{EEventMode::ManualReset}; std::atomic<bool> Cancelled{false}; };
	for (bool Close : {false, true})
	{
		const auto Gate = MakeShared<FGate>(); FOperation Operation; FContext C;
		TestTrue(TEXT("Owned job admitted"), Operation.Start(Jobs, C, EAction::Connect, [Gate](const FContext&, EAction, TFunctionRef<bool()> Cancel)
		{
			Gate->Started->Trigger(); Gate->Release->Wait(5000); Gate->Cancelled.store(Cancel());
			// A handoff already admitted by the OS is not retroactively cancelled.
			return DesktopChatTest::Prepared(true);
		}));
		TestTrue(TEXT("Worker entered"), Gate->Started->Wait(5000));
		if (Close) Operation.Shutdown(); else Operation.Cancel(); Gate->Release->Trigger();
		const double End = FPlatformTime::Seconds() + 5;
		while (Jobs.GetOutstandingJobs() && FPlatformTime::Seconds() < End) FPlatformProcess::Sleep(.001f);
		TestTrue(TEXT("Worker observes cancellation"), Gate->Cancelled.load());
		if (Close) { TestFalse(TEXT("Closed owner rejects result"), Operation.Poll()); TestFalse(TEXT("Closed owner rejects restart"), Operation.Start(Jobs, C, EAction::Connect)); }
		else { TestTrue(TEXT("Admitted handoff result published"), Operation.Poll()); TestEqual(TEXT("No false cancellation claim"), Operation.GetResult().State, EState::OpenRequested); }
	}
	Jobs.Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopPackageRoute, "NeoStack.NativeChat.DesktopChat.RoutedControls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopPackageRoute::RunTest(const FString&)
{
	using namespace NeoStackClaudeDesktop; using namespace DesktopChatTest;
	FNativeChatBackgroundJobs Jobs; if (!Jobs.Start(1, 4)) return false;
	std::atomic<int32> Calls{0}; std::atomic<bool> ExactApp{false};
	const auto Outer = BuildNativeClientConnectionsForTest(Inputs(Jobs, [&](const FContext& C, EAction A, TFunctionRef<bool()>)
	{ ++Calls; ExactApp.store(C.ClaudeExecutable.Equals(TEXT("C:/Owned Desktop Chat fixture/Claude.exe"), ESearchCase::CaseSensitive) && A == EAction::Connect); return Prepared(true); }));
	const auto DuringCheck = Control(Outer, TEXT("NativeConnect.DesktopChat.Connect"));
	if (TestTrue(TEXT("Connect shown while app discovery runs"), DuringCheck.IsValid())) TestFalse(TEXT("Initial handoff waits for current app check"), DuringCheck->IsEnabled());
	TestTrue(TEXT("Discovery settles"), Settle(Outer, Jobs));
	TestEqual(TEXT("Constructing route does not prepare or open anything"), Calls.load(), 0);
	const auto Button = Control(Outer, TEXT("NativeConnect.DesktopChat.Connect"));
	if (TestTrue(TEXT("Actual outer route exposes Connect"), Button.IsValid()))
	{
		TestTrue(TEXT("Actual button delegate invoked"), Press(Button.ToSharedRef())); TestTrue(TEXT("Package operation settles"), Settle(Outer, Jobs));
		TestFalse(TEXT("Prepared package replaces redundant Connect"), Button->GetVisibility().IsVisible());
		TestEqual(TEXT("One user click, one Connect operation"), Calls.load(), 1); TestTrue(TEXT("Exact discovered app captured"), ExactApp.load());
		TestTrue(TEXT("Result explicitly leaves installation unverified"), Text(Outer, TEXT("NativeConnect.DesktopChat.Status")).Contains(TEXT("have not been verified")));
		SelectNativeClientForTest(Outer, NeoStackClientReadiness::EClient::Claude, NeoStackClientReadiness::ESurface::CLI);
		Press(Button.ToSharedRef()); TestEqual(TEXT("Retained Chat control cannot start after switching to Code"), Calls.load(), 1);
		TestFalse(TEXT("Code route never retains Chat installer"), Control(Outer, TEXT("NativeConnect.DesktopChat.Panel")).IsValid());
	}
	ShutdownNativeClientConnectionsForTest(Outer);
	int32 UpdateRoutes = 0; FNativeClientGuidance Guidance; Guidance.bGuided = true;
	Guidance.OpenUpdates = FSimpleDelegate::CreateLambda([&UpdateRoutes] { ++UpdateRoutes; });
	auto Broken = BuildNativeClientConnectionsForTest(Inputs(Jobs, [](const FContext&, EAction, TFunctionRef<bool()>)
	{
		FResult R; R.State = EState::Failed; R.bBundleInvalid = true; R.Message = TEXT("The bundled connector catalog or executable is invalid. Repair or update NeoStack."); return R;
	}), Guidance);
	TestTrue(TEXT("Broken route discovery settles"), Settle(Broken, Jobs));
	const auto BrokenConnect = Control(Broken, TEXT("NativeConnect.DesktopChat.Connect"));
	TestTrue(TEXT("Initial Connect starts the owned package check"), BrokenConnect && Press(BrokenConnect.ToSharedRef()));
	TestTrue(TEXT("Broken package check settles"), Settle(Broken, Jobs));
	const auto Update = Control(Broken, TEXT("NativeConnect.DesktopChat.OpenUpdates"));
	TestTrue(TEXT("Blocking package failure replaces Connect with recovery"), Update && Update->GetVisibility().IsVisible()
		&& BrokenConnect && !BrokenConnect->GetVisibility().IsVisible());
	TestTrue(TEXT("Blocking package failure has a clear summary and next action"),
		Text(Broken, TEXT("NativeConnect.DesktopChat.Status")).Contains(TEXT("couldn't be prepared"))
		&& Text(Broken, TEXT("NativeConnect.DesktopChat.NextStep")).Contains(TEXT("Open updates")));
	const auto PrematureSteps = Control(Broken, TEXT("NativeConnect.DesktopChat.ProjectSteps"));
	TestTrue(TEXT("Project instructions stay hidden until package verification"), PrematureSteps && !PrematureSteps->GetVisibility().IsVisible());
	if (Update) TestTrue(TEXT("Update recovery is actionable"), Press(Update.ToSharedRef()));
	TestEqual(TEXT("Update recovery routes once"), UpdateRoutes, 1);
	ShutdownNativeClientConnectionsForTest(Broken); Jobs.Shutdown(); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeDesktopProductionConstruction, "NeoStack.NativeChat.DesktopChat.ProductionConstruction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeDesktopProductionConstruction::RunTest(const FString&)
{
	// The production builder intentionally omits Jobs. Empty captured paths
	// exercise its actual default worker and fail before file/association access.
	const auto Panel = BuildNativeClaudeDesktopSettings({}, {});
	const auto Button = DesktopChatTest::Control(Panel, TEXT("NativeConnect.DesktopChat.Connect"));
	if (TestTrue(TEXT("Default-worker production button exists"), Button.IsValid())) DesktopChatTest::Press(Button.ToSharedRef());
	const double End = FPlatformTime::Seconds() + 5;
	while (NativeClaudeDesktopPendingForTest(Panel) && FPlatformTime::Seconds() < End)
	{ PollNativeClaudeDesktopForTest(Panel); FPlatformProcess::Sleep(.001f); }
	TestFalse(TEXT("Default worker completes invalid input"), NativeClaudeDesktopPendingForTest(Panel));
	TestTrue(TEXT("Invalid production capture gives actionable failure"), DesktopChatTest::Text(Panel, TEXT("NativeConnect.DesktopChat.Status")).Contains(TEXT("local Windows folders")));
	ShutdownNativeClaudeDesktopSettings(Panel); return true;
}
}
#endif
