// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatClientConnectionsSettings.h"
#include "NativeChat/NativeChatClaudeDesktopSettings.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Widgets/Text/STextBlock.h"
namespace NeoStackNativeChat::DesktopChatTest
{
inline TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Name, int32& Budget)
{
	if (--Budget < 0) return nullptr;
	if (Root->GetTag() == Name) return Root;
	auto* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto W = Find(Children->GetChildAt(I), Name, Budget)) return W;
	return nullptr;
}
inline TSharedPtr<SWidget> Control(const TSharedRef<SWidget>& Root, FName Name) { int32 Budget = 2048; return Find(Root, Name, Budget); }
inline FString Text(const TSharedRef<SWidget>& Root, FName Name)
{ auto W = Control(Root, Name); return W ? StaticCastSharedPtr<STextBlock>(W)->GetText().ToString() : FString(); }
inline bool Press(const TSharedRef<SWidget>& W)
{
	const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
	const auto Down = W->OnKeyDown(W->GetCachedGeometry(), Key); const auto Up = W->OnKeyUp(W->GetCachedGeometry(), Key);
	return Down.IsEventHandled() && Up.IsEventHandled();
}
inline bool Settle(const TSharedRef<SWidget>& Outer, FNativeChatBackgroundJobs& Jobs)
{
	const double End = FPlatformTime::Seconds() + 5;
	while (FPlatformTime::Seconds() < End)
	{
		PollNativeClientCheckForTest(Outer);
		auto Child = Control(Outer, TEXT("NativeConnect.DesktopChat.Panel"));
		if (Child) PollNativeClaudeDesktopForTest(Child.ToSharedRef());
		if (!NativeClientCheckPendingForTest(Outer) && (!Child || !NativeClaudeDesktopPendingForTest(Child.ToSharedRef())) && !Jobs.GetOutstandingJobs()) return true;
		FPlatformProcess::Sleep(.001f);
	}
	return false;
}
inline FNativeClientConnectionsFixture Inputs(FNativeChatBackgroundJobs& Jobs, NeoStackClaudeDesktop::FWorker Worker)
{
	using namespace NeoStackClientReadiness;
	FNativeClientConnectionsFixture F; F.Jobs = &Jobs;
	F.Input.Key.Client = EClient::Claude; F.Input.Key.Surface = ESurface::Desktop; F.Input.Key.Environment = EEnvironment::Windows;
	F.Input.Key.CanonicalProject = TEXT("C:/Owned Desktop Chat fixture/Unreal project");
	F.Input.Candidates.Add({EClient::Claude, ESurface::Desktop, ECandidateSource::ExplicitPath, TEXT("C:/Owned Desktop Chat fixture/Claude.exe")});
	F.FileExists = [](const FString&) { return true; };
	F.DesktopChatSetup.Emplace(); F.DesktopChatWorker = MoveTemp(Worker); return F;
}
inline NeoStackClaudeDesktop::FResult Prepared(bool Opened)
{
	NeoStackClaudeDesktop::FResult R;
	R.State = Opened ? NeoStackClaudeDesktop::EState::OpenRequested : NeoStackClaudeDesktop::EState::Prepared;
	R.bPackageVerified = true; R.Version = TEXT("0.1.0");
	R.PackagePath = TEXT("C:/Owned Desktop Chat fixture/Connect/DesktopChat/neostack-connect.mcpb");
	R.Message = Opened ? TEXT("Package sent to Claude. Finish its installation prompt. Installation and editor connection have not been verified.")
		: TEXT("Package prepared, but Claude's file handler could not be confirmed. Use Show file and import it in Claude's Extensions settings.");
	return R;
}
}
#endif
