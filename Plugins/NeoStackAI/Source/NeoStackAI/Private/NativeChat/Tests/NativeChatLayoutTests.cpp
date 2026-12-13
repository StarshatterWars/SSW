// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "NativeChat/NativeChatForms.h"
#include "NativeChat/NativeChatStyle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
TSharedPtr<SWidget> FindLayoutWidget(const TSharedRef<SWidget>& Widget, const FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindLayoutWidget(Children->GetChildAt(Index), Tag)) return Found;
	return nullptr;
}

TSharedPtr<SMultiLineEditableText> FindComposerText(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeComposerText")) return StaticCastSharedRef<SMultiLineEditableText>(Widget);
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindComposerText(Children->GetChildAt(Index))) return Found;
	return nullptr;
}

TSharedPtr<SWidget> FindLastFocusableControl(const TSharedRef<SWidget>& Widget)
{
	if (!Widget->GetVisibility().IsVisible() || !Widget->IsEnabled()) return nullptr;
	TSharedPtr<SWidget> Result = Widget->SupportsKeyboardFocus() ? Widget : TSharedPtr<SWidget>();
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindLastFocusableControl(Children->GetChildAt(Index))) Result = Found;
	return Result;
}

TSharedPtr<SMultiLineEditableText> FindLongMessage(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeMessageText"))
	{
		const auto Text = StaticCastSharedRef<SMultiLineEditableText>(Widget);
		if (Text->GetText().ToString().Len() > 300) return Text;
	}
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		if (auto Found = FindLongMessage(Children->GetChildAt(Index))) return Found;
	return nullptr;
}

FSlateRect WidgetBounds(const TSharedRef<SWidget>& Widget)
{
	const FGeometry& Geometry = Widget->GetCachedGeometry();
	return FSlateRect(Geometry.LocalToAbsolute(FVector2D::ZeroVector), Geometry.LocalToAbsolute(Geometry.GetLocalSize()));
}

// Check arranged widget geometry, not desired size: ellipsized labels may have
// a larger desired size while still arranging correctly within their control.
void FindHorizontalOverflow(const TSharedRef<SWidget>& Widget, const FSlateRect& Bounds, const float Tolerance,
	TArray<FString>& Failures)
{
	if (!Widget->GetVisibility().IsVisible()) return;
	const FSlateRect ChildBounds = WidgetBounds(Widget);
	if (ChildBounds.Right > ChildBounds.Left &&
		(ChildBounds.Left < Bounds.Left - Tolerance || ChildBounds.Right > Bounds.Right + Tolerance))
	{
		Failures.Add(FString::Printf(TEXT("%s [%.1f, %.1f] outside [%.1f, %.1f]"),
			*Widget->GetTypeAsString(), ChildBounds.Left, ChildBounds.Right, Bounds.Left, Bounds.Right));
		return; // Report the first offending ancestor, rather than every child.
	}
	FChildren* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
		FindHorizontalOverflow(Children->GetChildAt(Index), Bounds, Tolerance, Failures);
}

class FNativeChatLayoutCheck final : public IAutomationLatentCommand
{
public:
	FNativeChatLayoutCheck(FAutomationTestBase* InTest, TSharedRef<SWindow> InWindow, TSharedRef<SWidget> InWidget)
		: Test(InTest), Window(InWindow), Widget(InWidget)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		SavedScale = Slate.GetApplicationScale();
		SavedFocus = Slate.GetKeyboardFocusedWidget();
		Slate.SetApplicationScale(1.0f);
		Resize(FVector2D(1000, 700));
	}

	~FNativeChatLayoutCheck() override { Cleanup(); }

	virtual bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 20.0)
		{
			Test->AddError(TEXT("Responsive chat layout did not settle within its bounded test window."));
			return Finish();
		}
		if (Now - StepStarted < 0.4) return false;
		// Native window resize, application scale, wrapping and list backfill may
		// complete in successive frames. Observe the real editor; do not force Tick.
		const FVector2D ActualSize = Widget->GetCachedGeometry().GetLocalSize();
		if (!ActualSize.Equals(TargetSize, 4.0) && Now - StepStarted < 2.0)
		{
			// Window chrome and client size use slightly different scaling rules
			// at non-default application scale. Correct once from measured content
			// geometry so we test the requested dock, not native title-bar sizing.
			if (!bAdjustedNativeClient && ActualSize.X > 0 && ActualSize.Y > 0)
			{
				const float Scale = Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
				const FVector2D ClientSize = Window->GetClientSizeInScreen();
				Window->Resize(ClientSize + (TargetSize - ActualSize) * Scale);
				bAdjustedNativeClient = true;
			}
			return false;
		}

		if (Step == 0)
		{
			Header = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Header"));
			ComposerBorder = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Composer"));
			History = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.History"));
			Transcript = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Transcript"));
			Composer = FindComposerText(Widget.ToSharedRef());
			if (!Test->TestTrue(TEXT("The real chat exposes its header, composer, history and transcript"),
				Header && ComposerBorder && History && Transcript && Composer)) return Finish();
			CheckLayout(TEXT("Wide"), false);
			bSavedWideHistoryVisible = NeoStackNativeChat::IsHistoryVisibleForTest(Widget.ToSharedRef());
			Draft = TEXT("Keep this unsent draft while resizing.\nA second line exercises the multiline composer.\nKeyboard input must stay available.");
			Composer->SetText(FText::FromString(Draft));
			TypeInComposer();
			Resize(FVector2D(400, 600));
		}
		else if (Step == 1)
		{
			CheckLayout(TEXT("Narrow"), true);
			Test->TestFalse(TEXT("Narrow chat releases sidebar space by default"), NeoStackNativeChat::IsHistoryVisibleForTest(Widget.ToSharedRef()));
			CheckDraft(TEXT("Draft survives the first narrow resize"));
			Test->TestTrue(TEXT("Resizing keeps the active composer focused"), Composer->HasKeyboardFocus());
			Press(EKeys::H, true); // Route the actual panel shortcut through Slate.
		}
		else if (Step == 2)
		{
			Test->TestTrue(TEXT("Ctrl+H opens history in a narrow chat"), NeoStackNativeChat::IsHistoryVisibleForTest(Widget.ToSharedRef()));
			Test->TestTrue(TEXT("History drawer has visible arranged geometry"), History->GetVisibility().IsVisible() && History->GetCachedGeometry().GetLocalSize().X > 0);
			CheckInside(TEXT("Narrow history drawer fits the chat"), History.ToSharedRef());
			Test->TestTrue(TEXT("Opening history transfers keyboard focus into its search area"), History->HasFocusedDescendants());
			Press(EKeys::Escape);
		}
		else if (Step == 3)
		{
			Test->TestFalse(TEXT("Escape dismisses the narrow history drawer"), NeoStackNativeChat::IsHistoryVisibleForTest(Widget.ToSharedRef()));
			Test->TestTrue(TEXT("Dismissed history returns focus to a visible header control"), Header->HasFocusedDescendants());
			CheckDraft(TEXT("Opening and closing history preserves the draft"));
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			Resize(FVector2D(320, 400));
		}
		else if (Step == 4)
		{
			CheckLayout(TEXT("Small dock"), true);
			CheckDraft(TEXT("Draft survives a small dock"));
			if (!AddAccessoryFixtures()) return Finish();
		}
		else if (Step == 5)
		{
			CheckLayout(TEXT("Small dock with questions and attachments"), true);
			CheckDraft(TEXT("Populated accessory sections preserve the draft"));
			Test->TestTrue(TEXT("The realistic question form exceeds its bounded viewport"),
				FixtureForm->GetCachedGeometry().GetLocalSize().Y > PermissionScroll->GetCachedGeometry().GetLocalSize().Y);
			const FSlateRect ControlBounds = WidgetBounds(LastFormControl.ToSharedRef());
			const FSlateRect InitialViewport = WidgetBounds(PermissionScroll.ToSharedRef());
			// Fully clipped children can have no cached paint geometry yet.
			Test->TestFalse(TEXT("The last form action starts outside the permission viewport"),
				ControlBounds.Bottom > ControlBounds.Top && ControlBounds.Top >= InitialViewport.Top && ControlBounds.Bottom <= InitialViewport.Bottom);
			FSlateApplication::Get().SetKeyboardFocus(LastFormControl, EFocusCause::Navigation);
		}
		else if (Step == 6)
		{
			CheckLayout(TEXT("Small dock focused question action"), true);
			Test->TestTrue(TEXT("Keyboard focus reaches the last form action"), LastFormControl->HasKeyboardFocus());
			Test->TestTrue(TEXT("The host permission viewport scrolls on focus without explicit test scrolling"), PermissionScroll->GetScrollOffset() > 0);
			const FSlateRect Viewport = WidgetBounds(PermissionScroll.ToSharedRef());
			const FSlateRect Control = WidgetBounds(LastFormControl.ToSharedRef());
			const float Tolerance = 2.0f * Window->GetDPIScaleFactor();
			Test->TestTrue(TEXT("The focused form action is fully inside the permission viewport"),
				Control.Top >= Viewport.Top - Tolerance && Control.Bottom <= Viewport.Bottom + Tolerance);
			const FVector2D Center = LastFormControl->GetCachedGeometry().LocalToAbsolute(LastFormControl->GetCachedGeometry().GetLocalSize() * 0.5f);
			const FWidgetPath Path = FSlateApplication::Get().LocateWindowUnderMouse(Center, {Window.ToSharedRef()});
			Test->TestTrue(TEXT("The focused action is actually exposed to pointer input, not clipped behind another section"),
				Path.IsValid() && Path.ContainsWidget(LastFormControl.Get()));
			Test->TestEqual(TEXT("Layout and focus never submit the local question fixture"), LocalFormSubmits, 0);
			FSlateApplication::Get().SetKeyboardFocus(Composer);
			RemoveAccessoryFixtures();
			FSlateApplication::Get().SetApplicationScale(1.5f);
			Resize(FVector2D(320, 400));
		}
		else if (Step == 7)
		{
			CheckLayout(TEXT("Small dock at 150 percent"), true);
			CheckDraft(TEXT("DPI scale change preserves the draft"));
			TypeInComposer();
			Resize(FVector2D(1000, 700));
		}
		else if (Step == 8)
		{
			CheckLayout(TEXT("Wide at 150 percent"), false);
			Test->TestEqual(TEXT("Returning to wide restores the preferred history rail"),
				NeoStackNativeChat::IsHistoryVisibleForTest(Widget.ToSharedRef()), bSavedWideHistoryVisible);
			CheckDraft(TEXT("Returning to wide preserves the edited draft"));
			FSlateApplication::Get().SetApplicationScale(1.0f);
			Resize(FVector2D(1000, 700));
		}
		else
		{
			CheckLayout(TEXT("Restored wide"), false);
			CheckDraft(TEXT("The complete resize cycle preserves the unsent draft"));
			return Finish();
		}
		++Step;
		StepStarted = Now;
		return false;
	}

private:
	bool AddAccessoryFixtures()
	{
		const auto PermissionWidget = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Permissions"));
		const auto AttachmentWidget = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Attachments"));
		const auto CompletionWidget = FindLayoutWidget(Widget.ToSharedRef(), TEXT("NativeChat.Completions"));
		if (!Test->TestTrue(TEXT("The host exposes its actual accessory containers"), PermissionWidget && AttachmentWidget && CompletionWidget)) return false;
		Permissions = StaticCastSharedPtr<SVerticalBox>(PermissionWidget);
		Attachments = StaticCastSharedPtr<SWrapBox>(AttachmentWidget);
		Completions = StaticCastSharedPtr<SVerticalBox>(CompletionWidget);
		for (auto Parent = Permissions->GetParentWidget(); Parent; Parent = Parent->GetParentWidget())
			if (Parent->GetTypeAsString() == TEXT("SScrollBox")) { PermissionScroll = StaticCastSharedPtr<SScrollBox>(Parent); break; }
		if (!Test->TestTrue(TEXT("The production permission container has an enclosing scroll viewport"), PermissionScroll.IsValid())) return false;

		NeoStackNativeChat::FFormModel Model;
		Model.bSchemaValid = Model.bQuestions = true;
		Model.Title = TEXT("Choose how to update the character movement system");
		Model.Description = TEXT("Review the alternatives before the agent continues. These questions include the longer descriptions used to explain project-wide changes and their effects on existing Blueprints.");
		for (int32 Question = 0; Question < 2; ++Question)
		{
			NeoStackNativeChat::FFormField Field;
			Field.Id = FString::FromInt(Question);
			Field.Label = FString::Printf(TEXT("Question %d: Which approach should the agent use for the movement and input changes in this project?"), Question + 1);
			Field.Description = TEXT("Consider compatibility with existing player characters, input mappings, animation Blueprints and multiplayer behavior.");
			Field.Control = NeoStackNativeChat::EFormControl::Select;
			Field.bRequired = Field.bAllowOther = true;
			for (int32 Choice = 0; Choice < 3; ++Choice)
				Field.Choices.Add({FString::FromInt(Choice), FString::Printf(TEXT("Approach %d: Preserve existing gameplay behavior while updating the selected components"), Choice + 1),
					TEXT("Keep the current character setup available for comparison and apply the proposed changes only after reviewing their impact on input, animation and network replication.")});
			Model.Fields.Add(MoveTemp(Field));
		}
		FixtureForm = SNew(NeoStackNativeChat::SNativeChatForm).Model(MoveTemp(Model))
			.OnSubmit([this](const TSharedRef<FJsonObject>&, bool, FString&) { ++LocalFormSubmits; return true; });
		Permissions->AddSlot().AutoHeight()[FixtureForm.ToSharedRef()];
		LastFormControl = FindLastFocusableControl(FixtureForm.ToSharedRef());
		if (!Test->TestTrue(TEXT("The real question form contains a focusable final action"), LastFormControl.IsValid())) return false;

		const auto& Style = NeoStackNativeChat::FNativeChatStyle::Get();
		for (int32 Index = 0; Index < 5; ++Index)
		{
			const auto Chip = SNew(SBox).MaxDesiredWidth(168)
				[SNew(SBorder).BorderImage(&Style.Chip).Padding(FMargin(6, 2))
					[SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("BP_PlayerCharacter_Component_%d.uasset"), Index + 1)))
						.Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
			AttachmentFixtures.Add(Chip);
			Attachments->AddSlot().Padding(FMargin(0, 0, 4, 4))[Chip];
		}
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const auto Completion = SNew(SBox).MinDesiredHeight(NeoStackNativeChat::FNativeChatStyle::ControlHeight)
				[SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButtonLabelAndIcon").ContentPadding(FMargin(6, 2))
					[SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("/inspect-character-%d - inspect the selected character assets"), Index + 1)))
						.Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]];
			CompletionFixtures.Add(Completion);
			Completions->AddSlot().AutoHeight()[Completion];
		}
		return true;
	}

	void RemoveAccessoryFixtures()
	{
		if (Permissions && FixtureForm) Permissions->RemoveSlot(FixtureForm.ToSharedRef());
		if (Attachments) for (const auto& Fixture : AttachmentFixtures) Attachments->RemoveSlot(Fixture);
		if (Completions) for (const auto& Fixture : CompletionFixtures) Completions->RemoveSlot(Fixture);
		AttachmentFixtures.Reset(); CompletionFixtures.Reset();
		LastFormControl.Reset(); FixtureForm.Reset(); PermissionScroll.Reset();
		Permissions.Reset(); Attachments.Reset(); Completions.Reset();
	}

	void Resize(const FVector2D Size)
	{
		TargetSize = Size;
		bAdjustedNativeClient = false;
		// SWindow::Resize takes already DPI-scaled client pixels. Keep each
		// scenario's logical dock size consistent across monitor and app scale.
		Window->Resize(Size * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
	}

	void Press(const FKey& Key, const bool bControl = false)
	{
		const FModifierKeysState Modifiers(false, false, bControl, false, false, false, false, false, false);
		const FKeyEvent Event(Key, Modifiers, 0, false, 0, 0);
		FSlateApplication::Get().ProcessKeyDownEvent(Event);
		FSlateApplication::Get().ProcessKeyUpEvent(Event);
	}

	void TypeInComposer()
	{
		FSlateApplication::Get().SetKeyboardFocus(Composer);
		Composer->GoTo(ETextLocation::EndOfDocument);
		FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(TEXT('!'), FModifierKeysState(), 0, false));
		Draft += TEXT("!");
		CheckDraft(TEXT("Focused composer accepts real keyboard input after layout changes"));
	}

	void CheckDraft(const TCHAR* Message)
	{
		// The Windows text marshaller emits CRLF after an edit. Compare the
		// content and line boundaries without treating that convention as loss.
		const FString Actual = Composer->GetText().ToString().Replace(TEXT("\r\n"), TEXT("\n"));
		Test->TestEqual(Message, Actual, Draft);
	}

	void CheckInside(const TCHAR* Message, const TSharedRef<SWidget>& Child)
	{
		const FSlateRect Outer = WidgetBounds(Widget.ToSharedRef());
		const FSlateRect Inner = WidgetBounds(Child);
		const float Tolerance = 2.0f * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
		Test->TestTrue(Message, Inner.Right > Inner.Left && Inner.Bottom > Inner.Top &&
			Inner.Left >= Outer.Left - Tolerance && Inner.Right <= Outer.Right + Tolerance &&
			Inner.Top >= Outer.Top - Tolerance && Inner.Bottom <= Outer.Bottom + Tolerance);
	}

	void CheckLayout(const TCHAR* Scenario, const bool bExpectedNarrow)
	{
		const FVector2D ActualSize = Widget->GetCachedGeometry().GetLocalSize();
		Test->AddInfo(FString::Printf(TEXT("NativeChat layout: %s, %.1f x %.1f logical units, %.2f application scale, header %.1f, composer %.1f, transcript %.1f units high, %d constructed rows"),
			Scenario, ActualSize.X, ActualSize.Y, FSlateApplication::Get().GetApplicationScale(),
			Header->GetCachedGeometry().GetLocalSize().Y, ComposerBorder->GetCachedGeometry().GetLocalSize().Y,
			Transcript->GetCachedGeometry().GetLocalSize().Y,
			NeoStackNativeChat::VisibleRowsForTest(Widget.ToSharedRef())));
		Test->TestTrue(FString::Printf(TEXT("%s reaches the requested dock size"), Scenario), ActualSize.Equals(TargetSize, 4.0));
		Test->TestEqual(FString::Printf(TEXT("%s selects the usable layout"), Scenario), NeoStackNativeChat::IsNarrowForTest(Widget.ToSharedRef()), bExpectedNarrow);
		CheckInside(*FString::Printf(TEXT("%s header remains inside the panel"), Scenario), Header.ToSharedRef());
		CheckInside(*FString::Printf(TEXT("%s composer remains inside the panel"), Scenario), ComposerBorder.ToSharedRef());
		CheckInside(*FString::Printf(TEXT("%s transcript retains visible reading space"), Scenario), Transcript.ToSharedRef());
		const float Tolerance = 2.0f * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale();
		TArray<FString> Overflow;
		FindHorizontalOverflow(Header.ToSharedRef(), WidgetBounds(Header.ToSharedRef()), Tolerance, Overflow);
		FindHorizontalOverflow(ComposerBorder.ToSharedRef(), WidgetBounds(ComposerBorder.ToSharedRef()), Tolerance, Overflow);
		Test->TestTrue(FString::Printf(TEXT("%s controls and labels fit horizontally: %s"), Scenario, *FString::Join(Overflow, TEXT("; "))), Overflow.IsEmpty());
		if (bExpectedNarrow)
		{
			if (const auto Message = FindLongMessage(Transcript.ToSharedRef()))
			{
				// Repeated streaming text should use the released rail space. A
				// stale cached wrap width leaves a visibly empty half-column.
				const float Available = Message->GetCachedGeometry().GetLocalSize().X;
				Test->AddInfo(FString::Printf(TEXT("NativeChat body width: %.1f desired / %.1f available"), Message->GetDesiredSize().X, Available));
				Test->TestTrue(FString::Printf(TEXT("%s text reflows into the released sidebar space"), Scenario), Message->GetDesiredSize().X >= Available * 0.75f);
			}
		}
		const int32 Constructed = NeoStackNativeChat::VisibleRowsForTest(Widget.ToSharedRef());
		Test->TestTrue(FString::Printf(TEXT("%s retains bounded visible widgets"), Scenario), Constructed > 0 && Constructed < 100);
		Test->TestTrue(FString::Printf(TEXT("%s preserves streaming follow"), Scenario), NeoStackNativeChat::IsFollowingLatestForTest(Widget.ToSharedRef()));
		Test->TestTrue(FString::Printf(TEXT("%s still exposes the final message pixel"), Scenario),
			FMath::Abs(NeoStackNativeChat::TailBottomOverflowForTest(Widget.ToSharedRef())) <= Tolerance);
		SaveScreenshot(Scenario);
	}

	void SaveScreenshot(const TCHAR* Scenario)
	{
		TArray<FColor> Pixels;
		FIntVector Size;
		const bool bCaptured = FSlateApplication::Get().TakeScreenshot(Widget.ToSharedRef(), Pixels, Size);
		Test->TestTrue(FString::Printf(TEXT("%s captures the real rendered chat"), Scenario),
			bCaptured && Size.X > 0 && Size.Y > 0 && Pixels.Num() > 0);
		if (!bCaptured || Size.X <= 0 || Size.Y <= 0 || Pixels.IsEmpty()) return;
		const FString Slug = FString(Scenario).ToLower().Replace(TEXT(" "), TEXT("-"));
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("polish-") + Slug + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(FString::Printf(TEXT("%s saves its rendered layout screenshot"), Scenario),
			FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		Test->AddInfo(FString::Printf(TEXT("NativeChat layout screenshot: %s"), *Path));
	}

	bool Finish() { Cleanup(); return true; }

	void Cleanup()
	{
		if (bCleanedUp) return;
		bCleanedUp = true;
		if (!FSlateApplication::IsInitialized()) return;
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.SetApplicationScale(SavedScale);
		Slate.ClearKeyboardFocus(EFocusCause::Cleared);
		RemoveAccessoryFixtures();
		Composer.Reset(); Header.Reset(); ComposerBorder.Reset(); History.Reset(); Transcript.Reset();
		if (Widget) NeoStackNativeChat::ShutdownForTest(Widget.ToSharedRef());
		if (Window) Window->SetContent(SNullWidget::NullWidget);
		Widget.Reset();
		if (Window) Slate.RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (auto Focus = SavedFocus.Pin()) Slate.SetKeyboardFocus(Focus);
	}

	FAutomationTestBase* Test;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Widget, Header, ComposerBorder, History, Transcript;
	TSharedPtr<SMultiLineEditableText> Composer;
	TSharedPtr<SVerticalBox> Permissions, Completions;
	TSharedPtr<SWrapBox> Attachments;
	TSharedPtr<SScrollBox> PermissionScroll;
	TSharedPtr<NeoStackNativeChat::SNativeChatForm> FixtureForm;
	TSharedPtr<SWidget> LastFormControl;
	TArray<TSharedRef<SWidget>> AttachmentFixtures, CompletionFixtures;
	TWeakPtr<SWidget> SavedFocus;
	FVector2D TargetSize;
	FString Draft;
	float SavedScale = 1.0f;
	int32 Step = 0, LocalFormSubmits = 0;
	bool bCleanedUp = false, bAdjustedNativeClient = false, bSavedWideHistoryVisible = false;
	double Started = FPlatformTime::Seconds(), StepStarted = Started;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeChatLayoutTest, "NeoStack.NativeChat.ResponsiveLayout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeChatLayoutTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!FSlateApplication::IsInitialized()) { AddError(TEXT("A live editor with Slate is required.")); return false; }
	auto Widget = NeoStackNativeChat::CreateDemoForTest();
	auto Window = SNew(SWindow).Title(FText::FromString(TEXT("NeoStack Native Chat layout test")))
		.ClientSize(FVector2D(1000, 700)).MinWidth(240).MinHeight(240)[Widget];
	FSlateApplication::Get().AddWindow(Window);
	ADD_LATENT_AUTOMATION_COMMAND(FNativeChatLayoutCheck(this, Window, Widget));
	return true;
}
#endif
