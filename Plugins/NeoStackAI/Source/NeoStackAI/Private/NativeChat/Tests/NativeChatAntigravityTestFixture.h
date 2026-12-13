// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatClientConnectSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace NeoStackNativeChat::AntigravityTest
{
inline TSharedPtr<SWidget> Control(const TSharedRef<SWidget>& Root, FName Name, int32 Depth = 0)
{
	if (Depth > 32) return {};
	if (Root->GetTag() == Name) return Root;
	for (int32 I = 0; I < Root->GetChildren()->Num(); ++I)
		if (auto Found = Control(Root->GetChildren()->GetChildAt(I), Name, Depth + 1)) return Found;
	return {};
}
inline FString Text(const TSharedRef<SWidget>& Root, FName Name)
{
	const auto Widget = Control(Root, Name);
	return Widget ? StaticCastSharedPtr<STextBlock>(Widget)->GetText().ToString() : FString();
}
inline bool Press(const TSharedRef<SWidget>& Root, FName Name)
{
	const auto Widget = Control(Root, Name);
	if (!Widget || !Widget->IsEnabled()) return false;
	StaticCastSharedPtr<SButton>(Widget)->SimulateClick(); return true;
}
inline NeoStackClientConnection::FResult PreparedResult(const NeoStackClientConnection::FContext& Context)
{
	NeoStackClientConnection::FResult Result;
	Result.bCatalogAvailable = true; Result.bBundledArtifactAvailable = Result.bDesiredArtifactCurrent = true; Result.bSkillsRequired = Context.bIncludeSkills;
	Result.bSkillsReady = Result.bSkillsOwned = true;
	Result.Installation.State = NeoStackClientConnectionInstall::EState::Unchanged;
	Result.Installation.bEntryPresent = Result.Installation.bOwnedEntryUnchanged = Result.Installation.bArtifactVerified = true; Result.Installation.bOwnershipRecorded = true;
	Result.Installation.Message = FText::FromString(TEXT("Owned synthetic project setup is present."));
	return Result;
}
inline FNativeClientConnectionsFixture Inputs(FNativeChatBackgroundJobs& Jobs, NeoStackClientConnection::FWorker Worker = {})
{
	using namespace NeoStackClientReadiness;
	FNativeClientConnectionsFixture Fixture;
	Fixture.Input.Key.Client = EClient::Antigravity; Fixture.Input.Key.Surface = ESurface::CLI;
	Fixture.Input.Key.Environment = EEnvironment::Windows;
	Fixture.Input.Key.CanonicalProject = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/AntigravityNoIO"));
	Fixture.Input.Candidates.Add({EClient::Antigravity, ESurface::CLI, ECandidateSource::ExplicitPath, Fixture.Input.Key.CanonicalProject / TEXT("fixture-app.exe")});
	Fixture.Jobs = &Jobs; Fixture.FileExists = [](const FString&) { return true; };
	Fixture.ProjectSetup.Emplace(); Fixture.ProjectSetup->bIncludeSkills = true;
	Fixture.SetupWorker = Worker ? MoveTemp(Worker) : NeoStackClientConnection::FWorker([](const auto& Context, auto, auto) { return PreparedResult(Context); });
	return Fixture;
}
inline TSharedPtr<SWidget> ChildPanel(const TSharedRef<SWidget>& Root)
{ return Control(Root, TEXT("NativeConnect.Panel")); }
inline bool Settle(const TSharedRef<SWidget>& Panel, FNativeChatBackgroundJobs& Jobs)
{
	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (FPlatformTime::Seconds() < Deadline)
	{
		PollNativeClientCheckForTest(Panel);
		if (auto Child = ChildPanel(Panel)) PollNativeClientConnectForTest(Child.ToSharedRef());
		if (!NativeClientCheckPendingForTest(Panel) && Jobs.GetOutstandingJobs() == 0)
		{
			if (auto Child = ChildPanel(Panel)) PollNativeClientConnectForTest(Child.ToSharedRef());
			return true;
		}
		FPlatformProcess::Sleep(.001f);
	}
	return false;
}
}
#endif
