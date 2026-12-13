// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatRemoteStatus.h"
#include "Misc/AutomationTest.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SWidget.h"
#include "Widgets/SNullWidget.h"

// This private mirror is never initialized; seeding it cannot bind a gateway,
// open a journal, touch active sessions, or start a provider.
struct FNativeRemoteStatusMirrorFixture
{
	FNeoStackSessionMirror Mirror;
	void Seed(const FString& Id, const FString& Chat, bool Released, bool Stalled, const FString& Error, const FString& Reason)
	{
		auto& State = Mirror.Sessions.FindOrAdd(Id);
		State.ServerSessionId = Released ? FString() : Chat; State.ReleasedServerSessionId = Released ? Chat : FString();
		State.bReleased = Released; State.bUploadStalled = Stalled;
		State.LastUploadErrorMessage = Error; State.ReleaseReason = Reason;
		State.RemoteOrigin = TEXT("mobile"); State.bRemoteControlled = true;
	}
};
namespace NeoStackNativeChat
{
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRemoteProjectionTest, "NeoStack.NativeChat.RemoteStatus.CachedProjection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRemoteProjectionTest::RunTest(const FString&)
{
	FNativeRemoteStatusMirrorFixture Fixture;
	Fixture.Seed(TEXT("a"), TEXT("remote-a"), false, true, TEXT("Upload rejected"), TEXT("old release"));
	Fixture.Seed(TEXT("b"), TEXT("remote-b"), true, true, FString(), TEXT("released by editor"));
	FNeoStackRemoteSessionStatus A, B;
	TestTrue(TEXT("Exact local-id snapshot exists"), Fixture.Mirror.GetRemoteSessionStatus(TEXT("a"), A));
	TestTrue(TEXT("Another chat has its own snapshot"), Fixture.Mirror.GetRemoteSessionStatus(TEXT("b"), B));
	TestEqual(TEXT("Released ID remains available"), B.ChatId, FString(TEXT("remote-b")));
	for (const auto& Value : Fixture.Mirror.BuildRemoteSessionStatus())
	{
		const auto Row = Value->AsObject(); FNeoStackRemoteSessionStatus Snapshot;
		TestTrue(TEXT("Native lookup finds every same-local-id WebUI row"), Fixture.Mirror.GetRemoteSessionStatus(Row->GetStringField(TEXT("localId")), Snapshot));
		TestTrue(TEXT("Native and WebUI share mirror/error/control/origin semantics"), Snapshot.Mirror == Row->GetStringField(TEXT("mirror"))
			&& Snapshot.LastError == Row->GetStringField(TEXT("lastError")) && Snapshot.ChatId == Row->GetStringField(TEXT("chatId"))
			&& Snapshot.Origin == Row->GetStringField(TEXT("origin")) && Snapshot.bRemoteControlled == Row->GetBoolField(TEXT("remoteControlled")));
	}
	TestFalse(TEXT("Remote chat IDs are never mistaken for local session identity"), Fixture.Mirror.GetRemoteSessionStatus(TEXT("remote-a"), B));
	TestTrue(TEXT("Missing lookup clears any previous snapshot"), B.LocalId.IsEmpty() && B.LastError.IsEmpty());
	Fixture.Seed(TEXT("a"), FString::ChrN(1024, TEXT('r')), false, false, FString::ChrN(20000, TEXT('x')), FString());
	TestEqual(TEXT("Earlier snapshot owns its recorded bytes"), A.LastError, FString(TEXT("Upload rejected")));
	TestTrue(TEXT("Current bounded snapshot remains available"), Fixture.Mirror.GetRemoteSessionStatus(TEXT("a"), A));
	TestTrue(TEXT("Oversized error and remote identity are explicitly capped"), A.LastError.Len() == 2048 && A.bErrorTruncated && A.ChatId.Len() == 256 && A.bChatIdTruncated);
	TestFalse(TEXT("An oversized local identity is refused rather than aliased by truncation"), Fixture.Mirror.GetRemoteSessionStatus(FString::ChrN(257, TEXT('a')), A));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRemoteFormattingTest, "NeoStack.NativeChat.RemoteStatus.RecordedFacts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRemoteFormattingTest::RunTest(const FString&)
{
	FNeoStackRemoteSessionStatus Snapshot;
	TestFalse(TEXT("Missing snapshot does not manufacture a local/remote state"), FormatNativeRemoteStatus(Snapshot).bVisible);
	Snapshot.LocalId = TEXT("a"); Snapshot.ChatId = TEXT("remote-a"); Snapshot.Mirror = TEXT("ok");
	auto View = FormatNativeRemoteStatus(Snapshot);
	TestEqual(TEXT("Normal mirror state uses a neutral label"), View.Label.ToString(), FString(TEXT("Remote status")));
	TestFalse(TEXT("Normal state does not claim synchronization or a connected socket"), View.Detail.ToString().Contains(TEXT("synced")) || View.Detail.ToString().Contains(TEXT("connected")));
	Snapshot.Origin = TEXT("mobile"); Snapshot.bRemoteControlled = true; Snapshot.Mirror = TEXT("stalled"); Snapshot.LastError = TEXT("Journal sequence 7 was rejected.");
	View = FormatNativeRemoteStatus(Snapshot);
	TestTrue(TEXT("Remote origin, stalled state and control remain distinct recorded facts"), View.Label.ToString() == TEXT("Mobile · Remote mirror stalled") && View.bAttention && View.bCanStop
		&& View.Detail.ToString().Contains(TEXT("Recorded remote origin: mobile")) && View.Detail.ToString().Contains(Snapshot.LastError));
	Snapshot.Mirror = TEXT("released"); View = FormatNativeRemoteStatus(Snapshot);
	TestFalse(TEXT("Released mirror cannot present a stale remote-controlled flag as an enabled action"), View.bCanStop);
	TestTrue(TEXT("Released local-copy recovery is available"), View.Detail.ToString().Contains(TEXT("local conversation remains available")) && View.Detail.ToString().Contains(TEXT("Remote control: stopped")));
	Snapshot.Mirror = TEXT("future-value"); View = FormatNativeRemoteStatus(Snapshot);
	TestFalse(TEXT("Unknown mirror state cannot enable control"), View.bCanStop);
	TestTrue(TEXT("Unknown state stays explicit"), View.Detail.ToString().Contains(TEXT("state unavailable")));
	Snapshot.LastError = FString::ChrN(100000, TEXT('x')); Snapshot.Origin = FString::ChrN(10000, TEXT('o')); Snapshot.ChatId = FString::ChrN(10000, TEXT('r'));
	View = FormatNativeRemoteStatus(Snapshot);
	TestTrue(TEXT("Untrusted display text has a fixed retained bound with visible shortening"), View.Detail.ToString().Len() < 3200 && View.Detail.ToString().Contains(TEXT("Reason shortened")));
	return true;
}
namespace
{
class FRemoteStatusTestSource final : public INativeRemoteStatusSource
{
public:
	TMap<FString, FNeoStackRemoteSessionStatus> Rows;
	mutable int32 Reads = 0;
	FNeoStackSessionMirror::FOnRemoteStatusChanged Events;
	bool Read(const FString& Id, FNeoStackRemoteSessionStatus& Out) const override
	{ ++Reads; if (const auto* Row = Rows.Find(Id)) { Out = *Row; return true; } Out = {}; return false; }
	FNeoStackSessionMirror::FOnRemoteStatusChanged& Changed() override { return Events; }
};
TSharedPtr<SWidget> FindRemoteTestWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	const auto Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindRemoteTestWidget(Children->GetChildAt(I), Tag)) return Found;
	return {};
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRemoteIdentityTest, "NeoStack.NativeChat.RemoteStatus.OwnedEvents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeRemoteIdentityTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Real Slate is available"), FSlateApplication::IsInitialized())) return false;
	auto Source = MakeShared<FRemoteStatusTestSource>();
	FNeoStackRemoteSessionStatus A; A.LocalId = TEXT("a"); A.ChatId = TEXT("remote-a"); A.Mirror = TEXT("ok"); A.bRemoteControlled = true;
	Source->Rows.Add(TEXT("a"), A);
	FNeoStackRemoteSessionStatus B = A; B.LocalId = TEXT("b"); B.ChatId = TEXT("remote-b"); B.Origin = TEXT("web"); Source->Rows.Add(TEXT("b"), B);
	TArray<FString> Requests;
	auto Widget = BuildNativeRemoteStatusForTest(Source, FNativeRemoteStopRequested::CreateLambda([&Requests](const FString& Id) { Requests.Add(Id); }));
	TestEqual(TEXT("Constructing an unselected indicator does not read the mirror"), Source->Reads, 0);
	SetNativeRemoteStatusSession(Widget, TEXT("a"));
	auto OldDetails = NativeRemoteStatusDetailsForTest(Widget);
	auto OldStop = StaticCastSharedPtr<SButton>(FindRemoteTestWidget(OldDetails, TEXT("NativeChat.RemoteStatus.Stop")));
	if (!TestTrue(TEXT("Recorded remote control has its production action button"), OldStop.IsValid())) { ShutdownNativeRemoteStatus(Widget); return false; }
	OldStop->SimulateClick(); TestTrue(TEXT("Action retains exact local identity"), Requests.Num() == 1 && Requests[0] == TEXT("a"));
	SetNativeRemoteStatusSession(Widget, TEXT("b")); OldStop->SimulateClick();
	SetNativeRemoteStatusSession(Widget, TEXT("a")); OldStop->SimulateClick();
	TestEqual(TEXT("A -> B -> A cannot resurrect a retained menu action from an earlier view generation"), Requests.Num(), 1);
	auto CurrentDetails = NativeRemoteStatusDetailsForTest(Widget);
	auto CurrentStop = StaticCastSharedPtr<SButton>(FindRemoteTestWidget(CurrentDetails, TEXT("NativeChat.RemoteStatus.Stop")));
	Source->Rows[TEXT("a")].ChatId = TEXT("replacement-binding");
	CurrentStop->SimulateClick(); TestEqual(TEXT("A changed remote binding blocks an old action even before a status event"), Requests.Num(), 1);
	Source->Rows[TEXT("a")].Mirror = TEXT("stalled"); Source->Rows[TEXT("a")].LastError = TEXT("Recorded upload failure"); Source->Events.Broadcast();
	TestTrue(TEXT("Owned event refreshes the selected chat's actual cached record"), NativeRemoteStatusViewForTest(Widget).Detail.ToString().Contains(TEXT("Recorded upload failure")));
	Source->Rows[TEXT("a")].LocalId = TEXT("b"); Source->Events.Broadcast();
	TestFalse(TEXT("A source returning another local identity cannot replace this chat"), NativeRemoteStatusViewForTest(Widget).bVisible);
	SetNativeRemoteStatusSession(Widget, FString()); const int32 Reads = Source->Reads; Source->Events.Broadcast();
	TestEqual(TEXT("Empty selected identity does not cause mirror reads on events"), Source->Reads, Reads);
	SetNativeRemoteStatusSession(Widget, TEXT("b")); ShutdownNativeRemoteStatus(Widget); const int32 ClosedReads = Source->Reads;
	Source->Events.Broadcast(); CurrentStop->SimulateClick(); SetNativeRemoteStatusSession(Widget, TEXT("a"));
	TestEqual(TEXT("Shutdown unbinds source events and blocks future reads"), Source->Reads, ClosedReads);
	TestEqual(TEXT("Retained controls after shutdown cannot request remote control changes"), Requests.Num(), 1);
	TestFalse(TEXT("Shutdown retires event-owned wake timers"), Widget->HasActiveTimers());
	TestTrue(TEXT("A retained stopped indicator cannot build new details or action controls"), NativeRemoteStatusDetailsForTest(Widget) == SNullWidget::NullWidget);
	return true;
}
}
#endif
