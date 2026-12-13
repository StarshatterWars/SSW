// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatAgentExecutionSettings.h"
#include "NativeChat/NativeChatSettings.h"
#include "UserPreferencesSubsystem.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
namespace
{
TSharedPtr<SWidget> FindExecutionWidget(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	FChildren* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Found = FindExecutionWidget(Children->GetChildAt(I), Tag)) return Found;
	return nullptr;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentExecutionDraftTest, "NeoStack.NativeChat.Settings.AgentExecutionDraft", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentExecutionDraftTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation/AgentExecution") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Path = Directory / TEXT("user_prefs.json"); IFileManager::Get().MakeDirectory(*Directory, true);
	FFileHelper::SaveStringToFile(TEXT("{\"agentExecution\":{\"systemPromptAppend\":\"Saved instructions\"},\"future\":42}"), *Path);
	TStrongObjectPtr<UUserPreferencesSubsystem> Preferences(NewObject<UUserPreferencesSubsystem>());
	FString Error; TestTrue(TEXT("Isolated preferences load"), Preferences->LoadPreferencesChecked(Error, Path));
	FNativeAgentInstructionDraft Draft; Draft.Observe(Preferences->ACPSystemPromptAppend); Draft.Text = TEXT("Unsaved instructions");
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true);
	TestFalse(TEXT("Read-only save is rejected"), Draft.Save(Preferences.Get(), Error, Path));
	TestTrue(TEXT("Failed save retains dirty draft and saved backend value"), Draft.IsDirty() && Draft.Text == TEXT("Unsaved instructions") && Preferences->ACPSystemPromptAppend == TEXT("Saved instructions"));
	FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
	FFileHelper::SaveStringToFile(TEXT("{\"agentExecution\":{\"systemPromptAppend\":\"Other editor\"},\"future\":42}"), *Path);
	TestFalse(TEXT("Concurrent edit requires reload"), Draft.Save(Preferences.Get(), Error, Path));
	TestTrue(TEXT("Explicit reload works"), Preferences->LoadPreferencesChecked(Error, Path)); Draft.Observe(Preferences->ACPSystemPromptAppend);
	TestEqual(TEXT("Reload preserves the user's draft"), Draft.Text, FString(TEXT("Unsaved instructions")));
	TestTrue(TEXT("Retry commits the retained draft"), Draft.Save(Preferences.Get(), Error, Path));
	TestFalse(TEXT("Successful save clears dirty state"), Draft.IsDirty());
	FString Saved; FFileHelper::LoadFileToString(Saved, *Path); TestTrue(TEXT("Unrelated preferences preserved"), Saved.Contains(TEXT("future")));
	if (FSlateApplication::IsInitialized())
	{
		TSharedPtr<SWidget> Panel = BuildNativeAgentExecutionSettings(FSimpleDelegate(), Preferences.Get(), Path);
		Panel->SlatePrepass(1.0f);
		StaticCastSharedPtr<SButton>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.EditInstructions")))->SimulateClick();
		auto Editor = StaticCastSharedPtr<SMultiLineEditableTextBox>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.Instructions")));
		Editor->SetText(FText::FromString(TEXT("UI draft retained during remote toggle")));
		Editor.Reset();
		StaticCastSharedPtr<SButton>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.InstructionsBack")))->SimulateClick();
		auto Remote = StaticCastSharedPtr<SCheckBox>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.Remote")));
		const bool Before = Preferences->bAcceptRemoteSessions; Remote->ToggleCheckedState();
		TestTrue(TEXT("Native toggle uses checked persistence"), Preferences->bAcceptRemoteSessions != Before);
		Preferences->OnPreferencesChanged.Broadcast();
		Remote.Reset();
		StaticCastSharedPtr<SButton>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.EditInstructions")))->SimulateClick();
		Editor = StaticCastSharedPtr<SMultiLineEditableTextBox>(FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.Instructions")));
		TestEqual(TEXT("Independent preference changes preserve instruction editing"), Editor->GetText().ToString(), FString(TEXT("UI draft retained during remote toggle")));
		TWeakPtr<SWidget> Weak = Panel; Editor.Reset(); Remote.Reset(); Panel.Reset();
		TestFalse(TEXT("Execution panel releases subscriptions and widget ownership"), Weak.IsValid());
		Preferences->OnPreferencesChanged.Broadcast(); // must not retain/invoke a destroyed panel
	}
	else AddError(TEXT("Slate must be initialized to exercise the actual native controls."));
	IFileManager::Get().DeleteDirectory(*Directory, false, true); return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentExecutionNavigationTest, "NeoStack.NativeChat.Settings.AgentExecutionNavigation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentExecutionNavigationTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	TStrongObjectPtr<UUserPreferencesSubsystem> Preferences(NewObject<UUserPreferencesSubsystem>());
	Preferences->ACPSystemPromptAppend = TEXT("Synthetic saved instructions");
	TSharedPtr<FNativeAgentInstructionDraft> Draft = MakeShared<FNativeAgentInstructionDraft>();
	TWeakPtr<FNativeAgentInstructionDraft> WeakDraft = Draft;
	TSharedPtr<SWidget> Shell = BuildNativeChatSettingsForTest(Preferences.Get(), Draft);
	// Only the shell/page retain draft data. This test never saves preferences.
	Draft.Reset();
	auto OpenExecution = [&]() -> TSharedPtr<SMultiLineEditableTextBox>
	{
		const auto Button = StaticCastSharedPtr<SButton>(FindExecutionWidget(Shell.ToSharedRef(), TEXT("NativeSettings.Agents.Execution")));
		if (!TestTrue(TEXT("Real agent section offers execution settings"), Button.IsValid())) return nullptr;
		Button->SimulateClick(); Shell->SlatePrepass(1.0f);
		const auto Edit = StaticCastSharedPtr<SButton>(FindExecutionWidget(Shell.ToSharedRef(), TEXT("NativeSettings.Agents.EditInstructions")));
		if (!TestTrue(TEXT("Instructions open in a dedicated editing view"), Edit.IsValid())) return nullptr;
		Edit->SimulateClick(); Shell->SlatePrepass(1.0f);
		return StaticCastSharedPtr<SMultiLineEditableTextBox>(FindExecutionWidget(Shell.ToSharedRef(), TEXT("NativeSettings.Agents.Instructions")));
	};
	auto Editor = OpenExecution();
	if (!TestTrue(TEXT("Real execution editor is constructed"), Editor.IsValid())) return false;
	Editor->SetText(FText::FromString(TEXT("Retain my unfinished instructions across navigation")));
	TWeakPtr<SWidget> OldEditor = Editor;
	Editor.Reset();
	TestTrue(TEXT("Actual shell selection leaves the agent section"), SelectNativeChatSettingsSectionForTest(Shell.ToSharedRef(), TEXT("Preferences")));
	TestFalse(TEXT("Navigation releases the previous execution widget and subscriptions"), OldEditor.IsValid());
	TestTrue(TEXT("Shell keeps the nonsecret draft without keeping the page"), WeakDraft.IsValid());
	Preferences->ACPSystemPromptAppend = TEXT("A newer saved value while page was closed");
	Preferences->OnPreferencesChanged.Broadcast();
	TestTrue(TEXT("Actual shell selection returns to agents"), SelectNativeChatSettingsSectionForTest(Shell.ToSharedRef(), TEXT("Agents")));
	Editor = OpenExecution();
	if (!TestTrue(TEXT("Execution editor is recreated"), Editor.IsValid())) return false;
	TestEqual(TEXT("Recreated editor preserves unfinished text"), Editor->GetText().ToString(), FString(TEXT("Retain my unfinished instructions across navigation")));
	{
		const auto Retained = WeakDraft.Pin();
		TestTrue(TEXT("Draft remains dirty against the latest saved value"), Retained && Retained->IsDirty() && Retained->Saved == Preferences->ACPSystemPromptAppend);
	}
	{
		const auto Save = FindExecutionWidget(Shell.ToSharedRef(), TEXT("NativeSettings.Agents.Save"));
		TestTrue(TEXT("Retained instructions can still be explicitly saved"), Save && Save->IsEnabled());
	}
	TWeakPtr<SWidget> LastEditor = Editor, WeakShell = Shell;
	Editor.Reset(); Shell.Reset();
	TestFalse(TEXT("Closing settings releases shell ownership"), WeakShell.IsValid());
	TestFalse(TEXT("Closing settings releases the final editor"), LastEditor.IsValid());
	TestFalse(TEXT("Closing settings releases the unsaved window-scoped draft"), WeakDraft.IsValid());
	Preferences->OnPreferencesChanged.Broadcast();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentUpdateSummaryTest, "NeoStack.NativeChat.Settings.AgentUpdateSummary", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeAgentUpdateSummaryTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Status = MakeShared<FJsonObject>(); Status->SetStringField(TEXT("installedVersion"), TEXT("1.2"));
	Status->SetBoolField(TEXT("checking"), true); TestTrue(TEXT("Active check precedes installed-success copy"), NativeAgentUpdateSummary(Status).ToString().Contains(TEXT("Checking")));
	Status->SetBoolField(TEXT("updating"), true); Status->SetStringField(TEXT("latestVersion"), TEXT("1.3"));
	TestTrue(TEXT("Download reflects actual target version"), NativeAgentUpdateSummary(Status).ToString().Contains(TEXT("verifying v1.3")));
	Status->SetStringField(TEXT("error"), TEXT("Download rejected")); TestTrue(TEXT("Failure remains visible over stale busy bits"), NativeAgentUpdateSummary(Status).ToString().Contains(TEXT("Download rejected")));
	Status->RemoveField(TEXT("error")); Status->SetBoolField(TEXT("checking"), false); Status->SetBoolField(TEXT("updating"), false); Status->SetBoolField(TEXT("restartRecommended"), true);
	TestTrue(TEXT("New-session adoption is explicit"), NativeAgentUpdateSummary(Status).ToString().Contains(TEXT("new chat")));
	TestTrue(TEXT("Absent status does not claim installed"), NativeAgentUpdateSummary(nullptr).IsEmpty());
	Status->SetStringField(TEXT("error"), TEXT("Backend failed\n\tReason: ") + FString::ChrN(10000, TEXT('x')));
	const FString Summary = NativeAgentUpdateSummary(Status).ToString(), Detail = NativeAgentUpdateSummary(Status, true).ToString();
	TestTrue(TEXT("Long backend failures remain a bounded single-line summary"), Summary.Len() <= 240 && !Summary.Contains(TEXT("\n")) && !Summary.Contains(TEXT("\t")) && Summary.StartsWith(TEXT("Update failed: Backend failed")));
	TestTrue(TEXT("Bounded detail preserves the actual reason and marks truncation"), Detail.Len() <= 2048 && Detail.Contains(TEXT("\n\tReason:")) && Detail.EndsWith(TEXT("[Details truncated]")));
	Status->RemoveField(TEXT("error")); Status->SetStringField(TEXT("installedVersion"), TEXT("version\n") + FString::ChrN(10000, TEXT('v')));
	TestTrue(TEXT("Malformed version text cannot expand a row"), NativeAgentUpdateSummary(Status).ToString().Len() <= 240 && !NativeAgentUpdateSummary(Status).ToString().Contains(TEXT("\n")));
	return true;
}

namespace
{
class FAgentExecutionLayout final : public IAutomationLatentCommand
{
public:
	FAgentExecutionLayout(FAutomationTestBase* InTest) : Test(InTest), Preferences(NewObject<UUserPreferencesSubsystem>())
	{
		using namespace NeoStackNativeChat;
		SavedScale = FSlateApplication::Get().GetApplicationScale(); SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		FSlateApplication::Get().SetApplicationScale(1.0f);
		Preferences->ACPSystemPromptAppend = TEXT("Synthetic instructions for layout only.");
		Panel = BuildNativeAgentExecutionSettings(FSimpleDelegate(), Preferences.Get());
		Window = SNew(SWindow).ClientSize(FVector2D(320,480)).SizingRule(ESizingRule::FixedSize).SupportsMaximize(false).SupportsMinimize(false)[Panel.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Changed = FPlatformTime::Seconds();
	}
	~FAgentExecutionLayout() { Cleanup(); }
	bool Update() override
	{
		if (FPlatformTime::Seconds() - Changed < 0.35) return false;
		const auto Root = Panel->GetCachedGeometry();
		const FVector2D Target = Size < 2 ? FVector2D(320,480) : FVector2D(1024,616);
		const FVector2D Actual = Root.GetLocalSize();
		if (!Actual.Equals(Target, 4.0) && FPlatformTime::Seconds() - Changed < 2)
		{
			if (!bAdjusted && Actual.X > 0 && Actual.Y > 0)
			{
				Window->Resize(Window->GetClientSizeInScreen() + (Target - Actual) * Window->GetDPIScaleFactor());
				bAdjusted = true;
			}
			return false;
		}
		Test->TestTrue(TEXT("Execution page reaches the requested logical content size"), Actual.Equals(Target, 4.0));
		const TArray<FName> Tags = Size % 2 == 0
			? TArray<FName>{"NativeSettings.Agents.Back", "NativeSettings.Agents.Remote", "NativeSettings.Agents.ToolTimeout", "NativeSettings.Agents.EditInstructions"}
			: TArray<FName>{"NativeSettings.Agents.InstructionsBack", "NativeSettings.Agents.Save", "NativeSettings.Agents.Reload"};
		for (FName Tag : Tags)
		{
			const auto Widget = FindExecutionWidget(Panel.ToSharedRef(), Tag);
			if (!Test->TestTrue(TEXT("Required native execution control exists"), Widget.IsValid())) continue;
			const auto Geometry = Widget->GetCachedGeometry(); const auto Min = Root.AbsoluteToLocal(Geometry.LocalToAbsolute(FVector2D::ZeroVector));
			const auto Max = Root.AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
			Test->TestTrue(*FString::Printf(TEXT("%s remains visible at content width %.0f"), *Tag.ToString(), Root.GetLocalSize().X),
				Min.X >= -2 && Min.Y >= -2 && Max.X <= Root.GetLocalSize().X + 2 && Max.Y <= Root.GetLocalSize().Y + 2);
		}
		const auto Editor = FindExecutionWidget(Panel.ToSharedRef(), TEXT("NativeSettings.Agents.Instructions"));
		if (Size % 2 == 1) Test->TestTrue(TEXT("Instructions receive usable remaining space"), Editor && Editor->GetCachedGeometry().GetLocalSize().Y > 120);
		else Test->TestFalse(TEXT("Overview does not expose a competing instruction form"), Editor.IsValid());
		TArray<FColor> Pixels; FIntVector PixelSize;
		const bool Captured = FSlateApplication::Get().TakeScreenshot(Panel.ToSharedRef(), Pixels, PixelSize);
		Test->TestTrue(TEXT("Execution page produces rendered pixels"), Captured && PixelSize.X > 0 && PixelSize.Y > 0 && !Pixels.IsEmpty());
		if (Captured && PixelSize.X > 0 && PixelSize.Y > 0 && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / FString::Printf(TEXT("settings-agent-execution-%s-%d.png"), Size % 2 == 0 ? TEXT("overview") : TEXT("instructions"), Size < 2 ? 320 : 1024);
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Execution screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), PixelSize.X, PixelSize.Y)));
		}
		if (++Size < 4)
		{
			const FName Action = Size % 2 == 1 ? FName("NativeSettings.Agents.EditInstructions") : FName("NativeSettings.Agents.InstructionsBack");
			StaticCastSharedPtr<SButton>(FindExecutionWidget(Panel.ToSharedRef(), Action))->SimulateClick();
			if (Size == 2) Window->Resize(FVector2D(1024,616) * Window->GetDPIScaleFactor());
			bAdjusted = false; Changed = FPlatformTime::Seconds(); return false;
		}
		Cleanup(); return true;
	}
private:
	void Cleanup()
	{
		if (!Window) return;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		Window->SetContent(SNullWidget::NullWidget); Panel.Reset(); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		FSlateApplication::Get().SetApplicationScale(SavedScale);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test; TStrongObjectPtr<UUserPreferencesSubsystem> Preferences;
	TSharedPtr<SWindow> Window; TSharedPtr<SWidget> Panel; TWeakPtr<SWidget> SavedFocus;
	double Changed = 0; int32 Size = 0; float SavedScale = 1; bool bAdjusted = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeAgentExecutionRenderingTest, "NeoStack.NativeChat.AgentExecutionRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeAgentExecutionRenderingTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("Slate is initialized"), FSlateApplication::IsInitialized())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FAgentExecutionLayout(this)); return true;
}
#endif
