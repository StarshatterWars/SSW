// Copyright 2026 Betide Studio. All Rights Reserved.
#include "Misc/AutomationTest.h"
#include "Notifications/NeoStackNotificationService.h"
#include "UserPreferencesSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "UObject/StrongObjectPtr.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/SWindow.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
class FNotificationTestWindow final : public FGenericWindow
{
public:
	bool bHasHandle = true, bMinimized = false;
	int32 AttentionCalls = 0;
	void* GetOSWindowHandle() const override { return bHasHandle ? const_cast<FNotificationTestWindow*>(this) : nullptr; }
	bool IsMinimized() const override { return bMinimized; }
	void DrawAttention(const FWindowDrawAttentionParameters&) override { ++AttentionCalls; }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationAttentionTest, "NeoStack.NativeChat.Settings.NotificationAttentionWindow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeNotificationAttentionTest::RunTest(const FString&)
{
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	// Unregistered Slate windows with synthetic native handles: no real window
	// is created, focused, flashed or added to the editor's window list.
	const auto Editor = SNew(SWindow).Type(EWindowType::Normal);
	const auto EditorNative = MakeShared<FNotificationTestWindow>(); Editor->SetNativeWindow(EditorNative);
	const auto Active = SNew(SWindow).Type(EWindowType::Normal);
	const auto ActiveNative = MakeShared<FNotificationTestWindow>(); Active->SetNativeWindow(ActiveNative);
	const auto Dead = SNew(SWindow).Type(EWindowType::Normal);
	const auto DeadNative = MakeShared<FNotificationTestWindow>(); DeadNative->bHasHandle = false; Dead->SetNativeWindow(DeadNative);
	const auto Unrealized = SNew(SWindow).Type(EWindowType::Normal);
	TArray<TSharedRef<SWindow>> Windows{Dead, Unrealized};
	TArray<TSharedRef<FNotificationTestWindow>> PopupNatives;
	for (const auto Type : {EWindowType::Menu, EWindowType::ToolTip, EWindowType::Notification, EWindowType::CursorDecorator})
	{
		const auto Popup = SNew(SWindow).Type(Type);
		const auto Native = MakeShared<FNotificationTestWindow>(); Popup->SetNativeWindow(Native);
		Windows.Add(Popup); PopupNatives.Add(Native);
	}
	const auto Popup = SNew(SWindow).Type(EWindowType::Normal).IsPopupWindow(true);
	const auto PopupNative = MakeShared<FNotificationTestWindow>(); Popup->SetNativeWindow(PopupNative); Windows.Add(Popup);
	TestFalse(TEXT("Only popup, unrealized or dead windows gives no attention target"), NeoStackNotifications::FindAttentionWindow(nullptr, Windows).IsValid());
	Windows.Add(Editor);
	TestTrue(TEXT("Deactivated application falls back to existing native editor window"), NeoStackNotifications::FindAttentionWindow(nullptr, Windows) == EditorNative);
	TestTrue(TEXT("Valid active editor window takes precedence"), NeoStackNotifications::FindAttentionWindow(Active, Windows) == ActiveNative);
	TestTrue(TEXT("Invalid active window falls back safely"), NeoStackNotifications::FindAttentionWindow(Dead, Windows) == EditorNative);
	TestTrue(TEXT("Active popup is not selected"), NeoStackNotifications::FindAttentionWindow(Popup, Windows) == EditorNative);
	EditorNative->bMinimized = true;
	TestTrue(TEXT("Minimized editor remains eligible for taskbar attention"), NeoStackNotifications::FindAttentionWindow(nullptr, Windows) == EditorNative);
	int32 AttentionCalls = EditorNative->AttentionCalls + ActiveNative->AttentionCalls + PopupNative->AttentionCalls;
	for (const auto& Native : PopupNatives) AttentionCalls += Native->AttentionCalls;
	TestEqual(TEXT("Selection alone does not flash a window"), AttentionCalls, 0);
	EditorNative->bHasHandle = false;
	TestFalse(TEXT("Closed editor native handle is rejected"), NeoStackNotifications::FindAttentionWindow(nullptr, Windows).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationEventsTest, "NeoStack.NativeChat.Settings.NotificationEvents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeNotificationEventsTest::RunTest(const FString&)
{
	NeoStackNotifications::FEventTracker Tracker;
	Tracker.Begin(TEXT("chat")); Tracker.Begin(TEXT("chat")); // prompt sent and state transition
	const uint64 Turn = Tracker.Finish(TEXT("chat"));
	TestTrue(TEXT("One completion accepted for the turn"), Turn != 0);
	TestEqual(TEXT("Prompt-complete/state duplicates do not deliver again"), Tracker.Finish(TEXT("chat")), uint64(0));
	TestTrue(TEXT("Queued completion remains eligible"), Tracker.IsCurrent(TEXT("chat"), Turn));
	Tracker.Begin(TEXT("chat"));
	TestFalse(TEXT("Next turn invalidates late completion load"), Tracker.IsCurrent(TEXT("chat"), Turn));
	const uint64 Request = Tracker.Request(TEXT("chat"), TEXT("permission"));
	TestTrue(TEXT("Permission is pending"), Tracker.IsCurrent(TEXT("chat"), Request, TEXT("permission")));
	TestEqual(TEXT("Duplicate request from another surface is ignored"), Tracker.Request(TEXT("chat"), TEXT("permission")), uint64(0));
	Tracker.Resolve(TEXT("chat"), TEXT("permission"));
	TestFalse(TEXT("Resolved permission suppresses late sound"), Tracker.IsCurrent(TEXT("chat"), Request, TEXT("permission")));
	TestEqual(TEXT("Replayed resolved request remains suppressed"), Tracker.Request(TEXT("chat"), TEXT("permission")), uint64(0));
	const uint64 Other = Tracker.Request(TEXT("other"), TEXT("permission"));
	TestTrue(TEXT("Same request ID in independent chat is allowed"), Other != 0);
	Tracker.Close(TEXT("other")); Tracker.Begin(TEXT("other"));
	TestFalse(TEXT("Close/reopen cannot revive an old async sound"), Tracker.IsCurrent(TEXT("other"), Other));
	for (int32 Index = 0; Index < 300; ++Index) Tracker.Request(TEXT("bounded"), FString::FromInt(Index));
	TestEqual(TEXT("Permission replay bookkeeping is bounded"), Tracker.Request(TEXT("bounded"), TEXT("overflow")), uint64(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeNotificationPersistenceTest, "NeoStack.NativeChat.Settings.NotificationPersistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeNotificationPersistenceTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/NotificationPersistence") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("user_prefs.json");
	IFileManager::Get().MakeDirectory(*Directory, true);
	FFileHelper::SaveStringToFile(TEXT("{\"futureSection\":{\"preserve\":true},\"notifications\":{\"notifyOnComplete\":true,\"futureOption\":7}}"), *Path);
	TStrongObjectPtr<UUserPreferencesSubsystem> First(NewObject<UUserPreferencesSubsystem>()), Second(NewObject<UUserPreferencesSubsystem>());
	// Never initialize a real editor subsystem or read the user's preferences.
	First->ACPSystemPromptAppend = TEXT("synthetic fixture"); Second->ACPSystemPromptAppend = TEXT("synthetic fixture");
	FString Error;
	TestTrue(TEXT("Fixture loads"), First->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Second editor records revision"), Second->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Preference durably changes"), First->SetNotificationPreferenceChecked(TEXT("notifyOnComplete"), TEXT("false"), Error, Path));
	TestFalse(TEXT("Live value updated after save"), First->bNotifyOnTaskComplete);
	TestFalse(TEXT("Stale editor rejected"), Second->SetNotificationPreferenceChecked(TEXT("playSound"), TEXT("false"), Error, Path));
	TestTrue(TEXT("Conflict has reload guidance and preserves live value"), Error.Contains(TEXT("Reload")) && Second->bPlayCompletionSound);
	TestTrue(TEXT("Explicit reload observes saved state"), Second->LoadPreferencesChecked(Error, Path) && !Second->bNotifyOnTaskComplete);
	TestTrue(TEXT("Retry after reload succeeds"), Second->SetNotificationPreferenceChecked(TEXT("playSound"), TEXT("false"), Error, Path));
	FString Before; FFileHelper::LoadFileToString(Before, *Path);
	TestTrue(TEXT("Unknown future values preserved"), Before.Contains(TEXT("futureSection")) && Before.Contains(TEXT("futureOption")));
	TestFalse(TEXT("Invalid volume rejected"), Second->SetNotificationPreferenceChecked(TEXT("soundVolume"), TEXT("NaN"), Error, Path));
	TestFalse(TEXT("Unknown setting rejected"), Second->SetNotificationPreferenceChecked(TEXT("typo"), TEXT("true"), Error, Path));
	TestFalse(TEXT("Unobserved path cannot be overwritten"), Second->SavePreferencesChecked(Error, Directory / TEXT("other.json")));
	TestTrue(TEXT("Fixture made read-only"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
	TestFalse(TEXT("Failed save reported"), Second->SetNotificationPreferenceChecked(TEXT("playSound"), TEXT("true"), Error, Path));
	TestFalse(TEXT("Failed save rolls back live setting"), Second->bPlayCompletionSound);
	FString After; FFileHelper::LoadFileToString(After, *Path); TestTrue(TEXT("Read-only failure preserves last good file"), Before == After);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	FFileHelper::SaveStringToFile(TEXT("{\"notifications\":{\"notifyOnComplete\":\"wrong type\"}}"), *Path);
	TestFalse(TEXT("Malformed snapshot rejected"), Second->LoadPreferencesChecked(Error, Path));
	TestFalse(TEXT("Failed load preserves live values"), Second->bPlayCompletionSound);
	TestFalse(TEXT("Malformed snapshot cannot be overwritten"), Second->SetNotificationPreferenceChecked(TEXT("playSound"), TEXT("true"), Error, Path));
	FFileHelper::SaveStringToFile(TEXT("{\"notifications\":{\"notifyOnComplete\":false}}"), *Path);
	TestTrue(TEXT("Sparse valid snapshot reloads"), Second->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Removed sound key returns to its declared default"), Second->bPlayCompletionSound == GetDefault<UUserPreferencesSubsystem>()->bPlayCompletionSound);
	TestFalse(TEXT("Present key still overrides the default"), Second->bNotifyOnTaskComplete);
	TestTrue(TEXT("Fixture file removed"), IFileManager::Get().Delete(*Path));
	TestTrue(TEXT("Absent file reloads defaults"), Second->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Removed file does not retain prior notification value"), Second->bNotifyOnTaskComplete == GetDefault<UUserPreferencesSubsystem>()->bNotifyOnTaskComplete);
	TestTrue(TEXT("Execution setting shares checked persistence"), Second->SetAgentExecutionPreferenceChecked(TEXT("toolTimeout"), TEXT("123"), Error, Path));
	TestEqual(TEXT("Saved timeout applied"), Second->ToolExecutionTimeoutSeconds, 123);
	TestTrue(TEXT("Other editor reloads latest execution revision"), First->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Other editor commits notification update"), First->SetNotificationPreferenceChecked(TEXT("notifyOnComplete"), TEXT("false"), Error, Path));
	TestFalse(TEXT("Stale execution write fails"), Second->SetAgentExecutionPreferenceChecked(TEXT("toolTimeout"), TEXT("200"), Error, Path));
	TestEqual(TEXT("Stale execution write rolls back live timeout"), Second->ToolExecutionTimeoutSeconds, 123);
	TestTrue(TEXT("Execution retry explicitly reloads"), Second->LoadPreferencesChecked(Error, Path));
	TestTrue(TEXT("Execution fixture made read-only"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true));
	TestFalse(TEXT("Read-only execution write fails"), Second->SetAgentExecutionPreferenceChecked(TEXT("toolTimeout"), TEXT("200"), Error, Path));
	TestEqual(TEXT("Read-only failure rolls back timeout"), Second->ToolExecutionTimeoutSeconds, 123);
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	TestFalse(TEXT("Malformed timeout is rejected, not clamped to zero"), Second->SetAgentExecutionPreferenceChecked(TEXT("toolTimeout"), TEXT("oops"), Error, Path));
	TestFalse(TEXT("Unsupported execution key rejected"), Second->SetAgentExecutionPreferenceChecked(TEXT("unknown"), TEXT("true"), Error, Path));
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}
#endif
