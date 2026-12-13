// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Notifications/NeoStackNotificationService.h"
#include "ACPAgentManager.h"
#include "NeoStackAIModule.h"
#include "Modules/ModuleManager.h"
#include "ACPSessionManager.h"
#include "UserPreferencesSubsystem.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundBase.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/SWindow.h"
#include "GenericPlatform/GenericWindow.h"
#include "HAL/PlatformApplicationMisc.h"
#include "UObject/GarbageCollection.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Chat/ChatStore.h"
#include "Framework/Docking/TabManager.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#endif

#define LOCTEXT_NAMESPACE "NeoStack.NeoStackNotificationService"

namespace NeoStackNotifications
{
TSharedPtr<FGenericWindow> FindAttentionWindow(const TSharedPtr<SWindow>& ActiveWindow,
	const TArray<TSharedRef<SWindow>>& TopLevelWindows)
{
	auto NativeEditorWindow = [](const TSharedPtr<SWindow>& Window) -> TSharedPtr<FGenericWindow>
	{
		if (!Window || Window->GetType() != EWindowType::Normal || !Window->IsRegularWindow()) return nullptr;
		const auto Native = Window->GetNativeWindow();
		return Native && Native->GetOSWindowHandle() ? Native : nullptr;
	};
	if (auto Native = NativeEditorWindow(ActiveWindow)) return Native;
	// Slate clears its active top-level weak pointer on deactivation. Keep
	// minimized editor windows eligible, while excluding popups and dead handles.
	for (const auto& Window : TopLevelWindows) if (auto Native = NativeEditorWindow(Window)) return Native;
	return nullptr;
}
namespace
{
class FService : public TSharedFromThis<FService>
{
public:
	void Start()
	{
		auto& Agents = FACPAgentManager::Get();
		Sent = Agents.OnAgentPromptSent.AddSP(this, &FService::PromptSent);
		State = Agents.OnAgentStateChanged.AddSP(this, &FService::StateChanged);
		Complete = Agents.OnAgentPromptComplete.AddSP(this, &FService::PromptComplete);
		ErrorHandle = Agents.OnAgentError.AddSP(this, &FService::AgentError);
		Permission = Agents.OnAgentPermissionRequest.AddSP(this, &FService::PermissionRequested);
		Resolved = Agents.OnAgentPermissionResolved.AddSP(this, &FService::PermissionResolved);
		Closed = FACPSessionManager::Get().OnSessionClosed.AddSP(this, &FService::SessionClosed);
	}
	void Stop()
	{
		bStopped = true;
		auto& Agents = FACPAgentManager::Get();
		Agents.OnAgentPromptSent.Remove(Sent); Agents.OnAgentStateChanged.Remove(State);
		Agents.OnAgentPromptComplete.Remove(Complete); Agents.OnAgentPermissionRequest.Remove(Permission);
		Agents.OnAgentError.Remove(ErrorHandle);
		Agents.OnAgentPermissionResolved.Remove(Resolved); FACPSessionManager::Get().OnSessionClosed.Remove(Closed);
		if (TickHandle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset(); Pending.Reset();
		for (auto& Job : Sounds) if (Job.Value.Handle) Job.Value.Handle->CancelHandle();
		Sounds.Reset();
	}
	FGuid Sound(const FSoftObjectPath& Path, float Volume, TFunction<void(bool, const FString&)> Callback,
		TFunction<bool()> Eligible = TFunction<bool()>(), FSoftObjectPath Fallback = FSoftObjectPath())
	{
		check(IsInGameThread());
		if (bStopped || Sounds.Num() >= 32 || !Path.IsValid() || !FMath::IsFinite(Volume) || Volume < 0 || Volume > 1)
		{
			if (Callback) Callback(false, TEXT("Sound preview is unavailable or the asset path/volume is invalid."));
			return FGuid();
		}
		const FGuid Id = FGuid::NewGuid(); auto& Job = Sounds.Add(Id);
		Job.Path = Path; Job.Fallback = Fallback; Job.Volume = Volume; Job.Completion = MoveTemp(Callback); Job.Eligible = MoveTemp(Eligible);
		Job.Deadline = FPlatformTime::Seconds() + 20.0; EnsureTick(); return Id;
	}
	void Cancel(const FGuid& Id)
	{
		if (auto* Job = Sounds.Find(Id)) { if (Job->Handle) Job->Handle->CancelHandle(); Sounds.Remove(Id); }
	}
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FNativeNotificationDeliveryTest;
	friend class FNativeNotificationOpenChatTest;
	friend class FNotificationEditorClickCheck;
	TFunction<TOptional<FString>(const FString&)> TestSessionTitle;
	TFunction<void(const FString&)> TestOpenChat;
	TFunction<void()> TestDelivery;
#endif
	struct FPending { FString Session, Request; uint64 Revision = 0; bool bSuccess = true; };
	struct FSound
	{
		FSoftObjectPath Path, Fallback; float Volume = 1; double Deadline = 0;
		TSharedPtr<FStreamableHandle> Handle;
		TFunction<void(bool, const FString&)> Completion; TFunction<bool()> Eligible;
	};
	void PromptSent(const FString& Session, const FString&, const FString&) { Tracker.Begin(Session); }
	void StateChanged(const FString& Session, const FString&, EACPClientState Value, const FString& Message)
	{
		// Built-in chat cancellation can settle as Ready/Cancelled without a
		// separate PromptComplete event. Cancellation wins over completion.
		if ((Value == EACPClientState::Ready || Value == EACPClientState::InSession)
			&& Message.Contains(TEXT("cancel"), ESearchCase::IgnoreCase)) { Tracker.Close(Session); return; }
		if (Value == EACPClientState::Prompting) Tracker.Begin(Session);
		else if (Value == EACPClientState::Ready || Value == EACPClientState::InSession || Value == EACPClientState::Error)
			Finish(Session, Value != EACPClientState::Error && !Message.StartsWith(TEXT("Prompt failed")));
		else if (Value == EACPClientState::Disconnected) Tracker.Close(Session);
	}
	void PromptComplete(const FString& Session, const FString&, const FString& Reason)
	{
		if (Reason.Contains(TEXT("cancel"), ESearchCase::IgnoreCase)) { Tracker.Close(Session); return; }
		Finish(Session, !Reason.Contains(TEXT("error"), ESearchCase::IgnoreCase));
	}
	void AgentError(const FString& Session, const FString&, int32, const FString&) { Finish(Session, false); }
	void Finish(const FString& Session, bool Success)
	{
		const uint64 Revision = Tracker.Finish(Session);
		if (Revision && Pending.Num() < 64) { Pending.Add({Session, FString(), Revision, Success}); EnsureTick(); }
	}
	void PermissionRequested(const FString& Session, const FString&, const FACPPermissionRequest& Request)
	{
		const uint64 Revision = Tracker.Request(Session, Request.RequestId);
		if (Revision && Pending.Num() < 64) { Pending.Add({Session, Request.RequestId, Revision, true}); EnsureTick(); }
	}
	void PermissionResolved(const FString& Session, const FString&, const FString& Request, const FString&) { Tracker.Resolve(Session, Request); }
	void SessionClosed(const FString& Session) { Tracker.Close(Session); }
	void EnsureTick()
	{
		if (!TickHandle.IsValid()) TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FService::Tick), 0.05f);
	}
	bool Allowed(const FPending& Event, bool bSound) const
	{
		if (!Tracker.IsCurrent(Event.Session, Event.Revision, Event.Request)) return false;
		const auto* Prefs = UUserPreferencesSubsystem::Get();
		if (!Prefs || (Prefs->bOnlyNotifyWhenUnfocused && FPlatformApplicationMisc::IsThisApplicationForeground())) return false;
		return !bSound || (Event.Request.IsEmpty() ? Prefs->bPlayCompletionSound : Prefs->bPlayPermissionRequestSound);
	}
	TOptional<FString> SessionTitle(const FString& Id) const
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (TestSessionTitle) return TestSessionTitle(Id);
#endif
		const auto* Session = FACPSessionManager::Get().GetActiveSession(Id);
		return Session ? TOptional<FString>(Session->Metadata.Title) : TOptional<FString>();
	}
	bool CanOpen(const FPending& Event) const
	{
		return !bStopped && Tracker.IsCurrent(Event.Session, Event.Revision) && SessionTitle(Event.Session).IsSet();
	}
	FNotificationInfo CompletionNotice(const FPending& Event)
	{
		const auto Found = SessionTitle(Event.Session);
		FString Title = Found.IsSet() ? Found.GetValue().Left(120) : FString();
		Title.ReplaceInline(TEXT("\r"), TEXT(" ")); Title.ReplaceInline(TEXT("\n"), TEXT(" ")); Title.TrimStartAndEndInline();
		if (Title.IsEmpty()) Title = TEXT("Agent chat");
		FNotificationInfo Info(FText::FromString(Title + (Event.bSuccess ? TEXT(" - task finished") : TEXT(" - task failed"))));
		Info.bFireAndForget = true; Info.ExpireDuration = 8; Info.FadeOutDuration = 1;
		const TWeakPtr<FService> Weak = AsShared();
		Info.ButtonDetails.Add(FNotificationButtonInfo(LOCTEXT("OpenChatd2104c", "Open chat"), LOCTEXT("ReturnToThisConversation1ebc23", "Return to this conversation"),
			FSimpleDelegate::CreateLambda([Weak, Event]
			{
				const auto Self = Weak.Pin(); if (!Self || !Self->CanOpen(Event)) return;
#if WITH_DEV_AUTOMATION_TESTS
				if (Self->TestOpenChat) { Self->TestOpenChat(Event.Session); return; }
#endif
				if (auto* Module = FModuleManager::GetModulePtr<FNeoStackAIModule>(TEXT("NeoStackAI")))
					if (FACPSessionManager::Get().SwitchToSession(Event.Session)) Module->OpenAgentChatWindow();
			}), FNotificationButtonInfo::FVisibilityDelegate::CreateLambda([](SNotificationItem::ECompletionState) { return EVisibility::Visible; }),
			FNotificationButtonInfo::FIsEnabledDelegate::CreateLambda([Weak, Event](SNotificationItem::ECompletionState)
			{ const auto Self = Weak.Pin(); return Self && Self->CanOpen(Event); })));
		return Info;
	}
	void Deliver(const FPending& Event)
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (TestDelivery) { if (Tracker.IsCurrent(Event.Session, Event.Revision, Event.Request)) TestDelivery(); return; }
#endif
		if (!Allowed(Event, false)) return;
		const auto* Prefs = UUserPreferencesSubsystem::Get();
		const bool bPermission = !Event.Request.IsEmpty();
		if (!bPermission && FSlateApplication::IsInitialized())
		{
			if (Prefs->bNotifyOnTaskComplete)
			{
				FNotificationInfo Info = CompletionNotice(Event);
				FSlateNotificationManager::Get().AddNotification(Info);
			}
			if (Prefs->bFlashTaskbarOnComplete)
				if (const auto Native = FindAttentionWindow(FSlateApplication::Get().GetActiveTopLevelWindow(), FSlateApplication::Get().GetTopLevelWindows()))
					Native->DrawAttention(FWindowDrawAttentionParameters(EWindowDrawAttentionRequestType::UntilActivated));
		}
		if (!Allowed(Event, true)) return;
		if (bPermission && FPlatformTime::Seconds() - LastPermissionSound < 2.0) return;
		FSoftObjectPath Path = bPermission ? Prefs->PermissionRequestSound : (Event.bSuccess ? Prefs->CompletionSound : Prefs->ErrorSound);
		if (!Path.IsValid() && !bPermission) Path = FSoftObjectPath(Event.bSuccess
			? TEXT("/Engine/EditorSounds/Notifications/CompileSuccess_Cue.CompileSuccess_Cue")
			: TEXT("/Engine/EditorSounds/Notifications/CompileFailed_Cue.CompileFailed_Cue"));
		if (!Path.IsValid()) return;
		TWeakPtr<FService> Weak = AsShared();
		Sound(Path, bPermission ? Prefs->PermissionRequestSoundVolume : Prefs->CompletionSoundVolume,
			[Weak, bPermission](bool Played, const FString&) { if (auto Self = Weak.Pin()) if (Played && bPermission) Self->LastPermissionSound = FPlatformTime::Seconds(); },
			[Weak, Event, bPermission] { const auto Self = Weak.Pin(); return Self && !Self->bStopped && Self->Allowed(Event, true)
				&& (!bPermission || FPlatformTime::Seconds() - Self->LastPermissionSound >= 2.0); },
			bPermission ? FSoftObjectPath() : FSoftObjectPath(Event.bSuccess
				? TEXT("/Engine/EditorSounds/Notifications/CompileSuccess_Cue.CompileSuccess_Cue")
				: TEXT("/Engine/EditorSounds/Notifications/CompileFailed_Cue.CompileFailed_Cue")));
	}
	bool Tick(float)
	{
		// Event callbacks can run during package serialization. Asset/UObject access
		// is deferred until the editor is safe; no TryLoad or registry wait occurs.
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
		if (UE::IsSavingPackage() || IsGarbageCollecting()) return !bStopped;
#else
		if (GIsSavingPackage || IsGarbageCollecting()) return !bStopped;
#endif
		TArray<FPending> Events = MoveTemp(Pending); Pending.Reset();
		for (const auto& Event : Events) Deliver(Event);
		TArray<FGuid> Ids; Sounds.GetKeys(Ids);
		for (const FGuid& Id : Ids)
		{
			auto* Job = Sounds.Find(Id); if (!Job) continue;
			FString Error; bool Done = false, Played = false;
			if (Job->Eligible && !Job->Eligible()) { Error = TEXT("Notification is no longer pending."); Done = true; }
			else if (FPlatformTime::Seconds() >= Job->Deadline) { Error = TEXT("Sound loading timed out. Retry preview."); Done = true; }
			else
			{
				if (!Job->Handle) Job->Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(Job->Path);
				if (!Job->Handle) { Error = TEXT("Sound asset could not be loaded."); Done = true; }
				else if (Job->Handle->HasLoadCompleted())
				{
					USoundBase* Asset = Cast<USoundBase>(Job->Path.ResolveObject());
					if (Asset && GEditor) if (auto* Audio = GEditor->PlayPreviewSound(Asset)) { Audio->SetVolumeMultiplier(Job->Volume); Played = true; }
					if (!Played) Error = TEXT("Sound asset or editor audio playback is unavailable.");
					Done = true;
				}
			}
			if (Done)
			{
				if (!Played && Job->Fallback.IsValid() && Job->Fallback != Job->Path && (!Job->Eligible || Job->Eligible()) && FPlatformTime::Seconds() < Job->Deadline)
				{
					if (Job->Handle) Job->Handle->CancelHandle(); Job->Handle.Reset();
					Job->Path = Job->Fallback; Job->Fallback.Reset(); continue;
				}
				// Remove before callback: preview callbacks can close their widget or
				// queue another preview without invalidating this iteration.
				auto Callback = MoveTemp(Job->Completion); if (Job->Handle) Job->Handle->CancelHandle(); Sounds.Remove(Id);
				if (Callback) Callback(Played, Error);
			}
		}
		if (Pending.IsEmpty() && Sounds.IsEmpty()) { TickHandle.Reset(); return false; }
		return !bStopped;
	}
	FEventTracker Tracker; TArray<FPending> Pending; TMap<FGuid, FSound> Sounds;
	FDelegateHandle Sent, State, Complete, ErrorHandle, Permission, Resolved, Closed; FTSTicker::FDelegateHandle TickHandle;
	bool bStopped = false; double LastPermissionSound = -2.0;
};
TSharedPtr<FService> Service;
#if WITH_DEV_AUTOMATION_TESTS
class FNotificationEditorClickCheck final : public IAutomationLatentCommand
{
public:
	explicit FNotificationEditorClickCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		auto& Manager = FACPSessionManager::Get();
		// An earlier test or a restored layout may have left the workspace open;
		// the test only needs its own two chats. Restore what it found.
		bHadTab = FGlobalTabmanager::Get()->FindExistingLiveTab(NeoStackNativeChat::GetTabName()).IsValid();
		PriorSession = Manager.GetCurrentSessionId();
		First = Manager.CreateSession(TEXT("notification-test")); Second = Manager.CreateSession(TEXT("notification-test"));
		Manager.UpdateSessionTitle(First, TEXT("Notification test first chat"));
		Manager.UpdateSessionTitle(Second, TEXT("Notification test second chat"));
		Manager.SwitchToSession(Second);
		Fixture = MakeShared<FService>(); Fixture->Tracker.Begin(First);
		const FService::FPending Event{First, FString(), Fixture->Tracker.Finish(First), true};
		Info = MakeShared<FNotificationInfo>(Fixture->CompletionNotice(Event));
		Info->bFireAndForget = false;
		Item = FSlateNotificationManager::Get().AddNotification(*Info);
		if (!Item) { Test->AddError(TEXT("Native notification was not created.")); Cleanup(); Done = true; }
	}
	~FNotificationEditorClickCheck() { Cleanup(); }
	bool Update() override
	{
		if (Done) return true;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 15) { Test->AddError(TEXT("Notification editor click timed out.")); Cleanup(); return true; }
		if (Now - Changed < .5) return false;
		if (!Clicked)
		{
			const auto Button = FindButton(Item.ToSharedRef());
			if (!Test->TestTrue(TEXT("Visible native notification has Open chat button"), Button.IsValid())) { Cleanup(); return true; }
			TArray<FColor> Pixels; FIntVector Size;
			if (Test->TestTrue(TEXT("Capture actual editor notification"), FSlateApplication::Get().TakeScreenshot(Item.ToSharedRef(), Pixels, Size)) && !Pixels.IsEmpty())
			{
				const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat/notification-open-chat.png");
				IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
				Test->TestTrue(TEXT("Save notification capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
			}
			Button->SimulateClick(); Clicked = true; Changed = Now; return false;
		}
		const auto Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(NeoStackNativeChat::GetTabName());
		if (!Tab && Now - Started < 10) return false;
		Test->TestTrue(TEXT("Notification opens the registered native chat tab"), Tab.IsValid());
		Test->TestEqual(TEXT("Real manager selects the notification's chat, not the other completed chat"), FACPSessionManager::Get().GetCurrentSessionId(), First);
		if (Tab)
		{
			const auto Title = FindTitle(Tab->GetContent());
			Test->TestTrue(TEXT("Native pane displays the intended conversation"), Title && Title->GetText().ToString().Contains(TEXT("Notification test first chat")));
		}
		Cleanup(); return true;
	}
private:
	bool HasOpenCaption(const TSharedRef<SWidget>& Root)
	{
		if (Root->GetType() == FName(TEXT("STextBlock")) && StaticCastSharedRef<STextBlock>(Root)->GetText().ToString() == TEXT("Open chat")) return true;
		auto* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (HasOpenCaption(Children->GetChildAt(I))) return true;
		return false;
	}
	TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& Root)
	{
		if (Root->GetType() == FName(TEXT("SButton")) && HasOpenCaption(Root)) return StaticCastSharedRef<SButton>(Root);
		auto* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindButton(Children->GetChildAt(I))) return Found;
		return {};
	}
	TSharedPtr<STextBlock> FindTitle(const TSharedRef<SWidget>& Root)
	{
		if (Root->GetTag() == FName(TEXT("NativeChat.Title"))) return StaticCastSharedRef<STextBlock>(Root);
		auto* Children = Root->GetChildren();
		for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindTitle(Children->GetChildAt(I))) return Found;
		return {};
	}
	void Cleanup()
	{
		if (Cleaned) return; Cleaned = true;
		if (Fixture) Fixture->Stop();
		if (Item) Item->ExpireAndFadeout();
		if (!First.IsEmpty())
		{
			if (!bHadTab) if (const auto Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(NeoStackNativeChat::GetTabName())) Tab->RequestCloseTab();
			for (const auto& Id : {First, Second}) { FACPSessionManager::Get().CloseSession(Id); FNeoStackChatStore::Get().MarkSessionDeleted(Id); }
			if (!PriorSession.IsEmpty() && FACPSessionManager::Get().GetActiveSession(PriorSession)) FACPSessionManager::Get().SwitchToSession(PriorSession);
		}
		Fixture.Reset(); Item.Reset(); Info.Reset();
	}
	FAutomationTestBase* Test; FString First, Second; TSharedPtr<FService> Fixture; TSharedPtr<FNotificationInfo> Info; TSharedPtr<SNotificationItem> Item;
	double Started = FPlatformTime::Seconds(), Changed = Started; bool Done = false, Clicked = false, Cleaned = false, bHadTab = false;
	FString PriorSession;
};
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationEditorClickTest, "NeoStack.NativeChat.Settings.NotificationEditorClick", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeNotificationEditorClickTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNotificationEditorClickCheck(this)); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationOpenChatTest, "NeoStack.NativeChat.Settings.NotificationOpenChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeNotificationOpenChatTest::RunTest(const FString&)
{
	TSharedPtr<FService> Fixture = MakeShared<FService>();
	TMap<FString, FString> Sessions{{TEXT("a"), TEXT("First task")}, {TEXT("b"), TEXT("Second task")}};
	TArray<FString> Opened;
	Fixture->TestSessionTitle = [&Sessions](const FString& Id) -> TOptional<FString> { const auto* Title = Sessions.Find(Id); return Title ? TOptional<FString>(*Title) : TOptional<FString>(); };
	Fixture->TestOpenChat = [&Opened](const FString& Id) { Opened.Add(Id); };
	Fixture->Tracker.Begin(TEXT("a")); Fixture->Tracker.Begin(TEXT("b"));
	const FService::FPending A{TEXT("a"), FString(), Fixture->Tracker.Finish(TEXT("a")), true};
	const FService::FPending B{TEXT("b"), FString(), Fixture->Tracker.Finish(TEXT("b")), false};
	auto First = Fixture->CompletionNotice(A), Second = Fixture->CompletionNotice(B);
	TestTrue(TEXT("Success identifies its own conversation"), First.Text.Get().ToString().Contains(TEXT("First task")));
	TestTrue(TEXT("Failure identifies its own conversation"), Second.Text.Get().ToString().Contains(TEXT("Second task")));
	First.ButtonDetails[0].Callback.Execute(); Second.ButtonDetails[0].Callback.Execute();
	TestTrue(TEXT("Simultaneous notifications route independently"), Opened == TArray<FString>{TEXT("a"), TEXT("b")});
	Sessions.Remove(TEXT("a")); First.ButtonDetails[0].Callback.Execute();
	TestEqual(TEXT("Deleted session is never reopened"), Opened.Num(), 2);
	Fixture->Tracker.Begin(TEXT("b")); Second.ButtonDetails[0].Callback.Execute();
	TestEqual(TEXT("Older turn notification cannot navigate"), Opened.Num(), 2);
	Fixture->Stop(); Second.ButtonDetails[0].Callback.Execute();
	TestFalse(TEXT("Shutdown disables retained action"), Second.ButtonDetails[0].IsEnabledCallback.Execute(SNotificationItem::CS_None));
	Fixture.Reset(); First.ButtonDetails[0].Callback.Execute();
	TestEqual(TEXT("Retained callbacks do not resurrect a stopped service"), Opened.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationDeliveryTest, "NeoStack.NativeChat.Settings.NotificationDeliveryLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeNotificationDeliveryTest::RunTest(const FString&)
{
	// A private instance exercises the actual queue without touching module
	// subscriptions, user preferences, real sessions, OS toasts or audio devices.
	auto Fixture = MakeShared<FService>(); int32 Deliveries = 0;
	Fixture->TestDelivery = [&Deliveries] { ++Deliveries; };
	auto Pump = [&Fixture]
	{
		if (Fixture->TickHandle.IsValid()) FTSTicker::GetCoreTicker().RemoveTicker(Fixture->TickHandle);
		Fixture->TickHandle.Reset(); Fixture->Tick(0);
	};
	Fixture->PromptSent(TEXT("fixture"), FString(), FString());
	Fixture->StateChanged(TEXT("fixture"), FString(), EACPClientState::Prompting, FString());
	Fixture->PromptComplete(TEXT("fixture"), FString(), TEXT("end_turn"));
	Fixture->StateChanged(TEXT("fixture"), FString(), EACPClientState::InSession, FString());
	TestTrue(TEXT("Work owns a finite ticker"), Fixture->TickHandle.IsValid()); Pump();
	TestEqual(TEXT("State and completion streams deliver once regardless of UI surfaces"), Deliveries, 1);
	TestFalse(TEXT("Idle delivery does not leave a perpetual ticker"), Fixture->TickHandle.IsValid());
	Fixture->PromptSent(TEXT("fixture"), FString(), FString());
	FACPPermissionRequest Request; Request.RequestId = TEXT("request");
	Fixture->PermissionRequested(TEXT("fixture"), FString(), Request);
	Fixture->PermissionRequested(TEXT("fixture"), FString(), Request);
	Fixture->PermissionResolved(TEXT("fixture"), FString(), Request.RequestId, TEXT("allow")); Pump();
	TestEqual(TEXT("Resolved request is removed before deferred delivery"), Deliveries, 1);
	Fixture->PromptComplete(TEXT("fixture"), FString(), TEXT("end_turn"));
	Fixture->SessionClosed(TEXT("fixture")); Pump();
	TestEqual(TEXT("Closing a chat suppresses deferred completion"), Deliveries, 1);
	Fixture->PromptSent(TEXT("cancelled"), FString(), FString());
	Fixture->StateChanged(TEXT("cancelled"), FString(), EACPClientState::InSession, FString());
	Fixture->PromptComplete(TEXT("cancelled"), FString(), TEXT("cancelled")); Pump();
	TestEqual(TEXT("Ready then cancelled does not announce success or error"), Deliveries, 1);
	Fixture->PromptSent(TEXT("builtin-cancel"), FString(), FString());
	Fixture->StateChanged(TEXT("builtin-cancel"), FString(), EACPClientState::Ready, TEXT("Cancelled")); Pump();
	TestEqual(TEXT("Built-in Ready/Cancelled without PromptComplete stays silent"), Deliveries, 1);
	int32 PreviewCallbacks = 0;
	const FGuid Id = Fixture->Sound(FSoftObjectPath(TEXT("/Game/SyntheticNeverLoaded.Sound")), 1,
		[&PreviewCallbacks](bool, const FString&) { ++PreviewCallbacks; });
	TestTrue(TEXT("Preview queued without loading synchronously"), Id.IsValid() && Fixture->Sounds.Num() == 1);
	Fixture->Cancel(Id); Pump();
	TestEqual(TEXT("Closing a preview owner suppresses its callback"), PreviewCallbacks, 0);
	TestTrue(TEXT("Cancelled preview releases queued resources"), Fixture->Sounds.IsEmpty() && !Fixture->TickHandle.IsValid());
	Fixture->Sound(FSoftObjectPath(TEXT("/Game/SyntheticNeverLoaded.Sound")), 1,
		[&PreviewCallbacks](bool, const FString&) { ++PreviewCallbacks; });
	Fixture->PromptSent(TEXT("shutdown"), FString(), FString());
	Fixture->PromptComplete(TEXT("shutdown"), FString(), TEXT("end_turn"));
	Fixture->Stop();
	TestTrue(TEXT("Shutdown removes pending delivery, async ownership and ticker"), Fixture->Pending.IsEmpty() && Fixture->Sounds.IsEmpty() && !Fixture->TickHandle.IsValid());
	TestEqual(TEXT("Shutdown does not call closed preview owners"), PreviewCallbacks, 0);
	Fixture->Sound(FSoftObjectPath(TEXT("/Game/SyntheticNeverLoaded.Sound")), 1,
		[&PreviewCallbacks](bool Played, const FString&) { if (!Played) ++PreviewCallbacks; });
	TestEqual(TEXT("Stopped service rejects new work exactly once"), PreviewCallbacks, 1);
	return true;
}
#endif
}
void Startup() { check(IsInGameThread()); if (!Service) { Service = MakeShared<FService>(); Service->Start(); } }
void Shutdown() { check(IsInGameThread()); if (Service) { Service->Stop(); Service.Reset(); } }
FGuid PreviewSound(const FSoftObjectPath& Path, float Volume, TFunction<void(bool, const FString&)> Completion)
{
	if (Service) return Service->Sound(Path, Volume, MoveTemp(Completion));
	if (Completion) Completion(false, TEXT("Notification service is unavailable.")); return FGuid();
}
void CancelPreview(const FGuid& Id) { if (Service) Service->Cancel(Id); }
}

#undef LOCTEXT_NAMESPACE
