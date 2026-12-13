// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatStyle.h"
#include "Extensions/NeoStackExtensionProjectService.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
FNeoStackManagedExtension IntegrationFixture()
{
	FNeoStackManagedExtension Extension;
	Extension.ExtensionId = TEXT("fixture-read-only"); Extension.DisplayName = TEXT("Fixture integration");
	Extension.Description = TEXT("Internal module description that must not replace the authored summary.");
	Extension.UIMetadata.bHasMetadata = true;
	Extension.UIMetadata.AgentSummary = TEXT("Let the agent create and inspect spatial audio assets, adjust playback settings, and connect sound sources to gameplay.");
	Extension.UIMetadata.WhenToEnable = TEXT("Use this integration when your project needs procedural audio or sound that reacts to gameplay.");
	Extension.UIMetadata.EnablesAgentTo = { TEXT("Create audio assets and configure their playback settings."), TEXT("Inspect sound sources and their connections to gameplay."), TEXT("Adjust parameters in existing audio graphs.") };
	return Extension;
}
TSharedPtr<SWidget> FindIntegrationWidget(const TSharedRef<SWidget>& Widget, FName WidgetTag)
{
	if (Widget->GetTag() == WidgetTag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindIntegrationWidget(Children->GetChildAt(Index), WidgetTag)) return Found;
	return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationDescriptionTest, "NeoStack.NativeChat.Settings.IntegrationDescription", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNativeIntegrationDescriptionTest::RunTest(const FString&)
{
	using namespace NeoStackNativeChat;
	auto Extension = IntegrationFixture(); FMaintenanceIntegrationViewState State;
	UpdateNativeIntegrationDescription(State, Extension);
	TestEqual(TEXT("Authored summary wins over internal module description"), State.Summary.ToString(), Extension.UIMetadata.AgentSummary);
	TestEqual(TEXT("Best-use guidance is retained"), State.WhenToEnable.ToString(), Extension.UIMetadata.WhenToEnable);
	TestEqual(TEXT("Every authored capability is retained"), State.Capabilities.Num(), Extension.UIMetadata.EnablesAgentTo.Num());
	for (int32 Index = 0; Index < State.Capabilities.Num(); ++Index) TestEqual(TEXT("Capability text is retained"), State.Capabilities[Index].ToString(), Extension.UIMetadata.EnablesAgentTo[Index]);
	TestFalse(TEXT("Details begin collapsed"), State.bExpanded);
	State.bExpanded = true; Extension.UIMetadata.AgentSummary = TEXT("Updated summary"); Extension.bActiveInSession = true;
	UpdateNativeIntegrationDescription(State, Extension);
	TestTrue(TEXT("Refresh of the same integration preserves disclosure"), State.bExpanded);
	TestEqual(TEXT("Refresh replaces metadata without retaining stale descriptions"), State.Summary.ToString(), FString(TEXT("Updated summary")));
	TestTrue(TEXT("Description projection does not modify activation"), Extension.bActiveInSession);
	Extension.ExtensionId = TEXT("different-integration"); UpdateNativeIntegrationDescription(State, Extension);
	TestFalse(TEXT("A different integration cannot inherit disclosure state"), State.bExpanded);
	Extension.UIMetadata.bHasMetadata = false; State.bExpanded = true; UpdateNativeIntegrationDescription(State, Extension);
	TestEqual(TEXT("Missing metadata uses the supplied runtime description"), State.Summary.ToString(), Extension.Description);
	TestFalse(TEXT("Missing metadata cannot show stale capabilities or expanded detail"), State.HasDetails() || State.bExpanded);
	Extension.Description.Reset(); UpdateNativeIntegrationDescription(State, Extension);
	TestEqual(TEXT("Missing descriptions have an honest nonblank fallback"), State.Summary.ToString(), FString(TEXT("No integration description is available.")));
	Extension = IntegrationFixture(); Extension.UIMetadata.EnablesAgentTo.Reset(); Extension.UIMetadata.WhenToEnable.Reset();
	UpdateNativeIntegrationDescription(State, Extension);
	TestFalse(TEXT("Metadata without optional detail has no empty disclosure"), State.HasDetails());
	Extension.UIMetadata.AgentSummary = FString::ChrN(100000, TEXT('s'));
	Extension.UIMetadata.WhenToEnable = FString::ChrN(100000, TEXT('w'));
	for (int32 Index = 0; Index < 100; ++Index) Extension.UIMetadata.EnablesAgentTo.Add(FString::ChrN(1000, TEXT('c')));
	UpdateNativeIntegrationDescription(State, Extension);
	TestTrue(TEXT("Oversized metadata has an explicit bounded preview"), State.bShortened && State.Summary.ToString().Len() <= 483 && State.WhenToEnable.ToString().Len() <= 2051 && State.Capabilities.Num() == 16);
	for (const FText& Capability : State.Capabilities) TestTrue(TEXT("Each capability layout is bounded"), Capability.ToString().Len() <= 515);
	return true;
}

namespace
{
class FNativeIntegrationDetailsCheck final : public IAutomationLatentCommand
{
public:
	explicit FNativeIntegrationDetailsCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		SavedScale = FSlateApplication::Get().GetApplicationScale(); FSlateApplication::Get().SetApplicationScale(1.0f);
		State = MakeShared<NeoStackNativeChat::FMaintenanceIntegrationViewState>();
		Extension = IntegrationFixture(); NeoStackNativeChat::UpdateNativeIntegrationDescription(*State, Extension);
		Root = SNew(SBox).Padding(8); Install();
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Integration disclosure test"))).ClientSize(FVector2D(320,520))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Resize(320);
	}
	~FNativeIntegrationDetailsCheck() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20) { Test->AddError(TEXT("Integration disclosure render test timed out.")); Cleanup(); return true; }
		if (Now - Changed < 0.5) return false;
		if (Stage == 0)
		{
			CheckSummary(); CheckActions();
			Test->TestFalse(TEXT("Collapsed metadata owns no capability layouts"), Find(TEXT("NativeSettings.Integration.Details")).IsValid());
			Test->TestTrue(TEXT("Collapsed narrow integration stays compact"), Entry->GetDesiredSize().Y < 240);
			Capture(TEXT("320-collapsed")); Toggle();
		}
		else if (Stage == 1)
		{
			Test->TestTrue(TEXT("Keyboard opens list-owned disclosure"), State->bExpanded);
			CheckDetails(); CheckActions(); Capture(TEXT("320-expanded"));
			Extension.UIMetadata.AgentSummary = TEXT("Refreshed metadata remains readable while keeping this integration expanded.");
			for (int32 Index = 0; Index < 20; ++Index) Extension.UIMetadata.EnablesAgentTo.Add(TEXT("Additional fixture capability to verify that unusually long integration metadata stays inside a bounded detail viewport."));
			NeoStackNativeChat::UpdateNativeIntegrationDescription(*State, Extension);
			Install(); Resize(640);
		}
		else if (Stage == 2)
		{
			Test->TestTrue(TEXT("A refreshed recycled row stays expanded"), State->bExpanded);
			CheckSummary(); CheckDetails(); CheckActions(); Capture(TEXT("640-expanded"));
			WeakDetails = Find(TEXT("NativeSettings.Integration.Details")); Toggle();
		}
		else
		{
			Test->TestFalse(TEXT("Collapse releases all capability text layouts"), WeakDetails.IsValid());
			Test->TestFalse(TEXT("Collapsed state survives in the list data"), State->bExpanded);
			Test->TestFalse(TEXT("Finite layout wake stops while idle"), Entry->HasActiveTimers());
			Test->TestEqual(TEXT("Only user toggles notify the containing list"), DisclosureChanges, 2);
			Test->TestEqual(TEXT("Reading metadata never invokes integration mutations"), ActionCalls, 0);
			TWeakPtr<SWidget> WeakEntry = Entry; Cleanup();
			Test->TestFalse(TEXT("Closing the page releases entry and callback ownership"), WeakEntry.IsValid());
			return true;
		}
		++Stage; Changed = Now; return false;
	}
private:
	TSharedPtr<SWidget> Find(FName WidgetTag) { return FindIntegrationWidget(Entry.ToSharedRef(), WidgetTag); }
	void Install()
	{
		auto Actions = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(4,4));
		Actions->AddSlot()[SNew(SButton).Text(FText::FromString(TEXT("Enable integration"))).Tag("Fixture.IntegrationAction").IsEnabled(false)
			.OnClicked_Lambda([this] { ++ActionCalls; return FReply::Handled(); })];
		Actions->AddSlot()[SNew(SButton).Text(FText::FromString(TEXT("Enable required plugins"))).IsEnabled(false)];
		Entry = NeoStackNativeChat::BuildNativeIntegrationEntry(State.ToSharedRef(), FText::FromString(TEXT("Not active in this session\nBacking plugin is disabled. Restart required.")), Actions,
			FSimpleDelegate::CreateLambda([this] { ++DisclosureChanges; }));
		Root->SetContent(SNew(SBorder).BorderImage(&NeoStackNativeChat::FNativeChatStyle::Get().Panel).Padding(0)
			[SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Entry.ToSharedRef()]]);
	}
	void Resize(float Width) { Window->Resize(FVector2D(Width,520) * Window->GetDPIScaleFactor()); }
	void Toggle()
	{
		auto Button = Find(TEXT("NativeSettings.Integration.Toggle"));
		if (!Test->TestTrue(TEXT("Optional metadata has a keyboard disclosure control"), Button.IsValid())) return;
		FSlateApplication::Get().SetKeyboardFocus(Button);
		const FKeyEvent Event(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event); FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}
	void CheckSummary()
	{
		auto Summary = Find(TEXT("NativeSettings.Integration.Summary"));
		if (!Test->TestTrue(TEXT("The authored summary is visible"), Summary.IsValid())) return;
		Test->TestEqual(TEXT("Visible summary uses the current metadata"), StaticCastSharedPtr<STextBlock>(Summary)->GetText().ToString(), State->Summary.ToString());
		CheckLabel(StaticCastSharedPtr<STextBlock>(Summary).ToSharedRef());
		if (Stage == 0)
		{
			const float LineHeight = static_cast<float>(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(FText::FromString(TEXT("Line")), StaticCastSharedPtr<STextBlock>(Summary)->GetFont()).Y);
			Test->TestTrue(TEXT("Narrow first-open summary actually wraps across lines"), Summary->GetDesiredSize().Y > LineHeight * 1.5f);
		}
		Test->TestFalse(TEXT("Settled integration text does not keep Slate awake"), Entry->HasActiveTimers());
	}
	void CheckLabel(const TSharedRef<STextBlock>& Label)
	{
		const auto Size = Label->GetCachedGeometry().GetLocalSize(), Desired = Label->GetDesiredSize();
		const FString Context = FString::Printf(TEXT("%s desired %.1fx%.1f allotted %.1fx%.1f"), *Label->GetTag().ToString(), Desired.X, Desired.Y, Size.X, Size.Y);
		Test->TestTrue(Context + TEXT(" has height for every wrapped line"), Size.Y > 0 && Size.Y + 1 >= Desired.Y);
		// FTextLayout retains the first trailing whitespace advance on a soft
		// line. Permit that measured space, not arbitrary glyph clipping.
		const float SpaceAdvance = static_cast<float>(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(FText::FromString(TEXT(" ")), Label->GetFont()).X);
		Test->TestTrue(Context + TEXT(" fits without clipping visible glyphs"), Size.X > 0 && Size.X + SpaceAdvance + 1 >= Desired.X);
	}
	void CheckDetails()
	{
		auto Details = Find(TEXT("NativeSettings.Integration.Details"));
		if (!Test->TestTrue(TEXT("Details are created only when requested"), Details.IsValid())) return;
		const auto Size = Details->GetCachedGeometry().GetLocalSize();
		Test->TestTrue(TEXT("Expanded metadata keeps a bounded readable viewport"), Size.Y > 0 && Size.Y <= 189);
		Test->TestTrue(TEXT("Expanded metadata fits the current row width"), Size.X > 0 && Size.X <= Entry->GetCachedGeometry().GetLocalSize().X + 1);
		if (auto When = Find(TEXT("NativeSettings.Integration.When")))
		{
			Test->TestEqual(TEXT("Best-for text remains exact"), StaticCastSharedPtr<STextBlock>(When)->GetText().ToString(), State->WhenToEnable.ToString());
			CheckLabel(StaticCastSharedPtr<STextBlock>(When).ToSharedRef());
		}
		else Test->AddError(TEXT("Expanded metadata is missing best-for guidance."));
	}
	void CheckActions()
	{
		if (auto Action = Find(TEXT("Fixture.IntegrationAction")))
		{
			Test->TestFalse(TEXT("Disclosure preserves action enablement and ownership"), Action->IsEnabled());
			const auto& Geometry = Action->GetCachedGeometry();
			const auto BottomRight = Root->GetCachedGeometry().AbsoluteToLocal(Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
			Test->TestTrue(TEXT("Integration action remains within visible narrow/normal panel bounds"), Geometry.GetLocalSize().Y > 0 && BottomRight.X <= Root->GetCachedGeometry().GetLocalSize().X + 1 && BottomRight.Y <= Root->GetCachedGeometry().GetLocalSize().Y + 1);
		}
		else Test->AddError(TEXT("Integration action was lost while reading metadata."));
		if (auto Status = Find(TEXT("NativeSettings.Integration.Status")))
			Test->TestTrue(TEXT("Actual activation/restart status remains separate from capabilities"), StaticCastSharedPtr<STextBlock>(Status)->GetText().ToString().Contains(TEXT("Not active in this session")));
		else Test->AddError(TEXT("Integration status was lost while reading metadata."));
	}
	void Capture(const FString& Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		const bool bCaptured = FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size);
		Test->TestTrue(TEXT("Integration metadata renders real pixels"), bCaptured && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty());
		if (!bCaptured || Size.X <= 0 || Size.Y <= 0 || Pixels.IsEmpty()) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("settings-integration-") + Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Integration screenshot saved"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	void Cleanup()
	{
		if (bCleaned || !FSlateApplication::IsInitialized()) return; bCleaned = true;
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Entry.Reset(); Root.Reset();
		if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		FSlateApplication::Get().SetApplicationScale(SavedScale);
		if (auto Focus = SavedFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	FNeoStackManagedExtension Extension;
	TSharedPtr<NeoStackNativeChat::FMaintenanceIntegrationViewState> State;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWidget> Entry;
	TWeakPtr<SWidget> SavedFocus, WeakDetails;
	int32 Stage = 0, DisclosureChanges = 0, ActionCalls = 0;
	float SavedScale = 1;
	bool bCleaned = false;
	double Started = FPlatformTime::Seconds(), Changed = Started;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeIntegrationDetailsRenderTest, "NeoStack.NativeChat.IntegrationDetailsRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeIntegrationDetailsRenderTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("This test requires a rendered editor with Slate.")); return false; }
	ADD_LATENT_AUTOMATION_COMMAND(FNativeIntegrationDetailsCheck(this)); return true;
}
#endif
