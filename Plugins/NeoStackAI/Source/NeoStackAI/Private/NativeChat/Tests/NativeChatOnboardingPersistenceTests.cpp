// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatOnboardingPersistence.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/Tests/NativeChatOnboardingTestSupport.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SNullWidget.h"

namespace IntentStorage = NeoStackNativeChat::OnboardingIntentStorage;
namespace IntentTests
{
struct FOwnedDirectory
{
	FString Parent = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativeOnboardingIntent"));
	FString Root = Parent / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	IntentStorage::FContext Context = {Root / TEXT("project"), Root / TEXT("user")};
	FOwnedDirectory()
	{
		IFileManager::Get().MakeDirectory(*Context.ProjectDirectory, true);
		IFileManager::Get().MakeDirectory(*Context.UserDirectory, true);
	}
	~FOwnedDirectory()
	{
		FString Resolved = FPaths::ConvertRelativePathToFull(Root); FPaths::NormalizeDirectoryName(Resolved);
		FString Expected = FPaths::ConvertRelativePathToFull(Parent); FPaths::NormalizeDirectoryName(Expected);
		if (Resolved.StartsWith(Expected + TEXT("/"), ESearchCase::CaseSensitive)
			&& FPaths::GetPath(Resolved).Equals(Expected, ESearchCase::CaseSensitive))
			IFileManager::Get().DeleteDirectory(*Resolved, false, true);
	}
	NeoStackClientReadiness::FKey Key() const
	{
		auto K = NeoStackNativeChat::OnboardingTests::Key(); K.CanonicalProject = Context.ProjectDirectory; return K;
	}
};
template <typename T> IntentStorage::FResult IO(T&& Work)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingIntentStorage;
	FNativeChatBackgroundJobs Jobs; FBackgroundJobScope Scope;
	if (!Jobs.Start(1, 1)) return {};
	auto Future = Jobs.Submit<FResult>(Scope, [Fn = Forward<T>(Work)](const FBackgroundJobCancellation&) { return Fn(); });
	Future.Wait(); Jobs.Shutdown(); const auto R = Future.Get(); return R ? R.GetValue() : FResult();
}
IntentStorage::FResult ReadOwned(const IntentStorage::FContext& C) { return IO([C] { return IntentStorage::Read(C); }); }
IntentStorage::FResult WriteOwned(const IntentStorage::FContext& C, const IntentStorage::FResult& Before, const NeoStackNativeChat::FNativeOnboardingResume& Intent)
{ return IO([C, Before, Intent] { return IntentStorage::Write(C, Before.CanonicalProject, Before.Revision, Intent); }); }
bool Pump(const TSharedRef<NeoStackNativeChat::FNativeOnboardingPersistence>& Store)
{
	using namespace NeoStackNativeChat;
	const double End = FPlatformTime::Seconds() + 5.0;
	while (FNativeOnboardingPersistenceTest::Busy(Store) && FPlatformTime::Seconds() < End)
	{ FNativeOnboardingPersistenceTest::Poll(Store); FPlatformProcess::SleepNoStats(0.001f); }
	return !FNativeOnboardingPersistenceTest::Busy(Store);
}
struct FReadGate
{
	FEvent* Started = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Release = FPlatformProcess::GetSynchEventFromPool(true);
	~FReadGate() { FPlatformProcess::ReturnSynchEventToPool(Started); FPlatformProcess::ReturnSynchEventToPool(Release); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingIntentRecord, "NeoStack.NativeChat.Onboarding.PersistenceRecord",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingIntentRecord::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingIntentStorage;
	const FString Project = TEXT("C:/Owned/项目/Example"), Revision = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FNativeOnboardingResume I; I.bHasRoute = I.bPaused = true; I.Step = ENativeOnboardingStep::FirstTask;
	I.Situation = ENativeOnboardingSituation::ExistingAccount;
	FString Encoded, ReadRevision; FNativeOnboardingResume Decoded;
	for (uint8 Route = 0; Route < static_cast<uint8>(ENativeOnboardingRoute::Count); ++Route)
	{
		I.Route = static_cast<ENativeOnboardingRoute>(Route);
		if (!TestTrue(TEXT("Every supported route serializes bounded navigation intent"), Encode(Project, Revision, I, Encoded)
			&& Decode(Encoded, Project, Decoded, ReadRevision))) return false;
		TestTrue(TEXT("Exact route, step, user situation, defer and revision survive"), Decoded.Route == I.Route
			&& Decoded.Step == I.Step && Decoded.Situation == I.Situation && Decoded.bHasRoute && Decoded.bPaused
			&& ReadRevision.Equals(Revision, ESearchCase::CaseSensitive));
	}
	I.Route = ENativeOnboardingRoute::CodexDesktop; Encode(Project, Revision, I, Encoded);
	TArray<FString> Invalid = {
		Encoded.Replace(TEXT("Intent/1"), TEXT("Intent/2"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("route=codex-desktop"), TEXT("route=unknown"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("route=codex-desktop"), TEXT("route=CODEX-DESKTOP"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("step=first-task"), TEXT("step=finished"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("situation=existing-account"), TEXT("situation=authenticated"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("deferred=1"), TEXT("deferred=true"), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("project="), TEXT("Project="), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("revision="), TEXT("route=codex-desktop\nrevision="), ESearchCase::CaseSensitive),
		Encoded.Replace(TEXT("route=codex-desktop"), TEXT("route=none"), ESearchCase::CaseSensitive),
		Encoded.Replace(*Revision, TEXT("00000000000000000000000000000000"), ESearchCase::CaseSensitive),
		Encoded + TEXT("authenticated=true\n"), Encoded.LeftChop(1), FString::ChrN(MaxRecordBytes + 1, TEXT('x'))
	};
	for (const auto& Text : Invalid) TestFalse(TEXT("Malformed, unsupported or evidence-bearing record is refused"), Decode(Text, Project, Decoded, ReadRevision));
	TestFalse(TEXT("Another exact project cannot restore this record"), Decode(Encoded, Project + TEXT("-other"), Decoded, ReadRevision));
	TestFalse(TEXT("Project identity does not use FString case-insensitive equality"), Decode(Encoded, Project.ToLower(), Decoded, ReadRevision));
	const auto J = CreateNativeOnboardingJourney(OnboardingTests::Key());
	J->Choose(ENativeOnboardingRoute::CodexDesktop, J->Target());
	const auto Visit = J->Target(); auto Found = OnboardingTests::Found(Visit, Visit.Route);
	Found.Authentication = NeoStackClientReadiness::EAuthEvidence::SignedIn;
	J->ObserveAvailableInstallation(Found); J->ObserveReadiness(Visit, Found); J->ObserveSetup(Visit, OnboardingTests::Ready(), false);
	J->Continue(Visit); const auto Verified = OnboardingTests::Proof(J->Target());
	FNativeOnboardingProofTestAccess::Publish(J, J->Target(), Verified);
	J->Continue(J->Target()); FNativeOnboardingProofTestAccess::Publish(J, J->Target(), OnboardingTests::Proof(J->Target(), NeoStackGuidedCheck::EOperation::InspectOpenLevel, Verified.Connection));
	TestTrue(TEXT("Fixture first establishes actual observer-owned proof in memory"), J->View().bFirstTaskSucceeded
		&& J->View().bProjectVerified && !J->InstalledChoices().IsEmpty());
	const auto OldTarget = J->Target(); const auto Saved = J->SaveIntent();
	const auto Fresh = CreateNativeOnboardingJourney(OnboardingTests::Key()); Fresh->RestoreIntent(Saved);
	TestTrue(TEXT("Restored later step returns to setup with unknown live evidence"), Fresh->View().Step == ENativeOnboardingStep::Connect
		&& !Fresh->View().bSetupPrepared && !Fresh->View().bProjectVerified && !Fresh->View().bFirstTaskSucceeded
		&& !Fresh->View().bPending && Fresh->View().Authentication == NeoStackClientReadiness::EAuthEvidence::Unknown
		&& Fresh->InstalledChoices().IsEmpty());
	auto Impersonated = OldTarget; Impersonated.Generation = Fresh->Target().Generation;
	TestFalse(TEXT("Same numeric generation from another model cannot publish readiness"), Fresh->ObserveSetup(Impersonated, OnboardingTests::Ready(), false));
	J->RestoreIntent(Saved); TestTrue(TEXT("Restore also clears existing model installation observations"), J->InstalledChoices().IsEmpty());
	FNativeOnboardingResume Choose; Choose.bPaused = true; Fresh->RestoreIntent(Choose);
	TestTrue(TEXT("Deferred chooser restores without inventing a route"), Fresh->View().bPaused && !Fresh->View().bHasRoute && Fresh->View().Step == ENativeOnboardingStep::Choose);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingIntentStore, "NeoStack.NativeChat.Onboarding.PersistenceAtomicStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingIntentStore::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingIntentStorage;
	using namespace IntentTests;
	FOwnedDirectory F;
	const auto Missing = ReadOwned(F.Context);
	if (!TestTrue(TEXT("Initial actual worker read reports absence"), Missing.State == EResult::Missing)) return false;
	TestFalse(TEXT("Read-only opening creates no preference directory"), IFileManager::Get().DirectoryExists(*(F.Context.UserDirectory / TEXT("NeoStack"))));
	FNativeOnboardingResume A; A.bHasRoute = true; A.Route = ENativeOnboardingRoute::ClaudeCodeDesktop; A.Step = ENativeOnboardingStep::Connect;
	const auto First = WriteOwned(F.Context, Missing, A);
	if (!TestTrue(TEXT("First atomic record writes in the owned user directory"), First.State == EResult::Saved)) return false;
	FNativeOnboardingResume B = A; B.Route = ENativeOnboardingRoute::CodexDesktop; B.bPaused = true;
	const auto Second = WriteOwned(F.Context, First, B);
	TestTrue(TEXT("Next revision replaces its exact predecessor"), Second.State == EResult::Saved && Second.Revision != First.Revision);
	TestTrue(TEXT("Competing stale writer cannot overwrite newer intent"), WriteOwned(F.Context, First, A).State == EResult::Conflict);
	const auto Actual = ReadOwned(F.Context);
	TestTrue(TEXT("Conflicting write leaves latest exact record intact"), Actual.State == EResult::Loaded && Actual.Intent
		&& Actual.Intent->Route == B.Route && Actual.Intent->bPaused && Actual.Revision.Equals(Second.Revision, ESearchCase::CaseSensitive));
	auto Alias = F.Context; Alias.ProjectDirectory /= TEXT(".");
	const auto AliasRead = ReadOwned(Alias);
	TestTrue(TEXT("Canonical directory alias reaches the same intent"), AliasRead.State == EResult::Loaded && AliasRead.Revision.Equals(Second.Revision, ESearchCase::CaseSensitive));
	auto Other = F.Context; Other.UserDirectory = F.Root / TEXT("other-user"); IFileManager::Get().MakeDirectory(*Other.UserDirectory, true);
	TestTrue(TEXT("A different OS-user root sees no intent"), ReadOwned(Other).State == EResult::Missing);
	Other = F.Context; Other.ProjectDirectory = F.Root / TEXT("other-project"); IFileManager::Get().MakeDirectory(*Other.ProjectDirectory, true);
	TestTrue(TEXT("Another canonical project sees no intent"), ReadOwned(Other).State == EResult::Missing);
	TestTrue(TEXT("Write rechecks its expected canonical project"), IO([Other, Second, A] { return Write(Other, Second.CanonicalProject, Second.Revision, A); }).State == EResult::Unavailable);
	TArray<FString> Files; const FString Directory = F.Context.UserDirectory / TEXT("NeoStack/Onboarding");
	IFileManager::Get().FindFiles(Files, *(Directory / TEXT("*.intent")), true, false);
	if (!TestEqual(TEXT("One project has one bounded intent record"), Files.Num(), 1)) return false;
	const FString Path = Directory / Files[0], Corrupt = TEXT("NeoStack.OnboardingIntent/99\nkeep this unknown record\n");
	FString BeforeExternalEdit; FFileHelper::LoadFileToString(BeforeExternalEdit, *Path);
	const FString ExternalEdit = BeforeExternalEdit.Replace(TEXT("deferred=1"), TEXT("deferred=0"), ESearchCase::CaseSensitive);
	TestTrue(TEXT("Owned external edit retains the serialized GUID"), ExternalEdit != BeforeExternalEdit
		&& FFileHelper::SaveStringToFile(ExternalEdit, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("Full-record revision detects edits that retain the record GUID"), WriteOwned(F.Context, Second, A).State == EResult::Conflict);
	FString AfterRefusal; FFileHelper::LoadFileToString(AfterRefusal, *Path);
	TestTrue(TEXT("External edit is preserved exactly"), AfterRefusal.Equals(ExternalEdit, ESearchCase::CaseSensitive));
	TestTrue(TEXT("Owned corruption fixture written"), FFileHelper::SaveStringToFile(Corrupt, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM));
	TestTrue(TEXT("Unsupported record is unavailable, not absent"), ReadOwned(F.Context).State == EResult::Unavailable);
	TestTrue(TEXT("Unknown record cannot be overwritten by stale data"), WriteOwned(F.Context, Second, A).State == EResult::Conflict);
	FString Retained; FFileHelper::LoadFileToString(Retained, *Path);
	TestTrue(TEXT("Corrupt/unknown record bytes remain intact"), Retained.Equals(Corrupt, ESearchCase::CaseSensitive));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeOnboardingIntentLifecycle, "NeoStack.NativeChat.Onboarding.PersistenceLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeOnboardingIntentLifecycle::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	using namespace OnboardingIntentStorage;
	using namespace IntentTests;
	FOwnedDirectory F;
	const auto Gate = MakeShared<FReadGate, ESPMode::ThreadSafe>();
	const auto Store = FNativeOnboardingPersistence::Create(F.Key(), F.Context.UserDirectory);
	ON_SCOPE_EXIT { Gate->Release->Trigger(); Store->Shutdown(); };
	FNativeOnboardingPersistenceTest::BeforeRead(Store, [Gate] { Gate->Started->Trigger(); Gate->Release->Wait(); });
	const auto Older = Store->Open(), Newer = Store->Open(), Retired = Store->Open();
	if (!TestTrue(TEXT("Actual initial read runs on the owned worker"), Gate->Started->Wait(5000))) return false;
	Older->Choose(ENativeOnboardingRoute::ClaudeCodeDesktop, Older->Target());
	Newer->Choose(ENativeOnboardingRoute::CodexDesktop, Newer->Target());
	Older->Suspend(); Retired->Suspend(); const auto RetiredGeneration = Retired->Target().Generation;
	Gate->Release->Trigger();
	if (!TestTrue(TEXT("Read and coalesced write settle within fixture deadline"), Pump(Store))) return false;
	const auto Saved = ReadOwned(F.Context);
	TestTrue(TEXT("Latest deliberate choice wins; stale close cannot save a defer over it"), Saved.State == EResult::Loaded && Saved.Intent
		&& Saved.Intent->Route == ENativeOnboardingRoute::CodexDesktop && !Saved.Intent->bPaused);
	Newer->ObserveSetup(Newer->Target(), OnboardingTests::Ready(), false);
	TestTrue(TEXT("Readiness publications do not queue disk writes"), !FNativeOnboardingPersistenceTest::Busy(Store)
		&& ReadOwned(F.Context).Revision.Equals(Saved.Revision, ESearchCase::CaseSensitive));
	TestTrue(TEXT("Delayed restore cannot revive a retired untouched visit"), Retired->Target().Generation == RetiredGeneration && Retired->View().bPaused && !Retired->View().bHasRoute);
	const auto BeforeClose = Newer->Target();
	Newer->Pause(BeforeClose); Store->Shutdown();
	const auto Paused = ReadOwned(F.Context);
	TestTrue(TEXT("Shutdown drains latest explicit defer and joins the worker"), Paused.State == EResult::Loaded && Paused.Intent && Paused.Intent->bPaused
		&& !FNativeOnboardingPersistenceTest::Busy(Store));
	Newer->Resume();
	TestTrue(TEXT("Old model is unbound after service shutdown"), ReadOwned(F.Context).Revision.Equals(Paused.Revision, ESearchCase::CaseSensitive));
	const auto Reopened = FNativeOnboardingPersistence::Create(F.Key(), F.Context.UserDirectory);
	ON_SCOPE_EXIT { Reopened->Shutdown(); };
	const auto Fresh = Reopened->Open();
	FNativeOnboardingActions Actions; Actions.InstallationsForTest = TArray<NeoStackClientReadiness::FSnapshot>{};
	int32 Builds = 0, Stops = 0;
	Actions.ConnectionStepForTest = [&Builds](const FNativeOnboardingTarget&, FNativeClientGuidance) -> TSharedRef<SWidget>
	{ ++Builds; return SNew(STextBlock).Text(FText::FromString(TEXT("Owned exact route"))); };
	Actions.StopConnectionStepForTest = [&Stops](const TSharedRef<SWidget>&) { ++Stops; };
	const auto Page = BuildNativeChatFirstUse(true, 272.f, [](TAttribute<bool>) -> TSharedRef<SWidget> { return SNullWidget::NullWidget; },
		FSimpleDelegate(), Fresh, MoveTemp(Actions));
	ON_SCOPE_EXIT { ShutdownNativeChatFirstUse(Page); };
	if (!TestTrue(TEXT("Reopen asynchronously restores from actual user/project fixture"), Pump(Reopened))) return false;
	Page->SlatePrepass(); const auto Resume = OnboardingTests::Button(Page, TEXT("NativeChat.FirstUse.Resume"));
	if (!TestTrue(TEXT("Untouched welcome becomes an explicit Resume choice, without setup construction"), Resume && Builds == 0)) return false;
	TestTrue(TEXT("Restored identity is paused, fresh and evidence-free"), Fresh->View().bPaused && Fresh->View().Route == ENativeOnboardingRoute::CodexDesktop
		&& !Fresh->View().bProjectVerified && !Fresh->View().bSetupPrepared && !Fresh->IsCurrent(BeforeClose));
	Resume->SimulateClick(); Page->SlatePrepass();
	TestTrue(TEXT("Explicit Resume follows actual FirstUse into the saved exact route"), Builds == 1 && Fresh->View().Step == ENativeOnboardingStep::Connect
		&& OnboardingTests::Find(Page, TEXT("NativeOnboarding.Journey")));
	ShutdownNativeChatFirstUse(Page); Resume->SimulateClick();
	TestTrue(TEXT("Retained resume cannot reopen after owner teardown"), Builds == 1 && Stops == 1);
	return true;
}
#endif
