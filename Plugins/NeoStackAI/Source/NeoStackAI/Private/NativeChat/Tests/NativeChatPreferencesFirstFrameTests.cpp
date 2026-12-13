// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatDesign.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Text/STextBlock.h"
#include "InputCoreTypes.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "SlateGlobals.h"

namespace NeoStackNativeChat::PreferencesFirstFrameTests
{
namespace
{
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Widget, FName Tag)
{
	if (Widget->GetTag() == Tag) return Widget;
	for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I)
		if (const auto Found = Find(Widget->GetChildren()->GetChildAt(I), Tag)) return Found;
	return {};
}
void CollectRows(const TSharedRef<SWidget>& Widget, TArray<TSharedRef<SWidget>>& Rows)
{
	if (Widget->GetTag() == FName("NativeChat.Design.SettingRow")) { Rows.Add(Widget); return; }
	for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I) CollectRows(Widget->GetChildren()->GetChildAt(I), Rows);
}
void CollectText(const TSharedRef<SWidget>& Widget, TArray<TSharedRef<STextBlock>>& Text)
{
	if (Widget->GetType() == FName("STextBlock")) { Text.Add(StaticCastSharedRef<STextBlock>(Widget)); return; }
	for (int32 I = 0; I < Widget->GetChildren()->Num(); ++I) CollectText(Widget->GetChildren()->GetChildAt(I), Text);
}
struct FSnapshot
{
	bool Seen = false;
	uint64 Frame = 0;
	float ScrollEnd = 0, ScrollOffset = 0;
	TArray<FVector4> Rows, Copy, Descriptions, Controls;
	bool SupportingTypography = true;
};
struct FProbeState
{
	TWeakPtr<SWidget> Preferences;
	FSnapshot First;
	float Scale = 1.f;
};
// Observe the first actual paint. No DrawWidget, forced prepass, screenshot or
// preparatory paint is used to make the initial layout settle before sampling.
class SPaintProbe final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPaintProbe) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args, TSharedRef<FProbeState> InState)
	{ State = InState; SetCanTick(false); ChildSlot[Args._Content.Widget]; }
	FSnapshot Measure() const
	{
		FSnapshot Result; const auto Page = State->Preferences.Pin(); if (!Page) return Result;
		Result.Seen = true; Result.Frame = GFrameCounter;
		const auto Scroll = StaticCastSharedPtr<SScrollBox>(Find(Page.ToSharedRef(), "NativePreferences.Scroll"));
		if (Scroll) { Result.ScrollEnd = Scroll->GetScrollOffsetOfEnd(); Result.ScrollOffset = Scroll->GetScrollOffset(); }
		auto Bounds = [&](const TSharedRef<SWidget>& Widget)
		{
			// Includes offscreen allocations; their wrapped heights determine the
			// scroll extent even when the corresponding text paint is culled.
			const auto G = FindChildGeometry(GetCachedGeometry(), Widget);
			const auto P = Page->GetCachedGeometry().AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
			return FVector4(P.X, P.Y, G.GetLocalSize().X, G.GetLocalSize().Y);
		};
		TArray<TSharedRef<SWidget>> Rows; CollectRows(Page.ToSharedRef(), Rows);
		const FName Tags[] = {"NativePreferences.EnterToSend", "NativePreferences.ShowHistory", "NativePreferences.ShowStudio", "NativePreferences.ShowTerminal",
			"NativePreferences.AllowAgentIssueReports", "NativePreferences.Language", "NativePreferences.EditorAppearance", "NativePreferences.ReadingSize", "NativePreferences.CodeSize"};
		for (const auto& Row : Rows)
		{
			Result.Rows.Add(Bounds(Row));
			if (const auto Copy = Find(Row, "NativeChat.Design.SettingCopy"))
			{
				Result.Copy.Add(Bounds(Copy.ToSharedRef()));
				TArray<TSharedRef<STextBlock>> Text; CollectText(Copy.ToSharedRef(), Text);
				if (Text.Num() == 2)
				{
					Result.Descriptions.Add(Bounds(Text[1]));
					Result.SupportingTypography &= Text[1]->GetFont() == FNativeChatDesign::Get().HelperFont
						&& Text[1]->GetColorAndOpacity() == FNativeChatDesign::Get().MutedText;
				}
			}
		}
		for (const FName ControlTag : Tags) if (const auto Control = Find(Page.ToSharedRef(), ControlTag)) Result.Controls.Add(Bounds(Control.ToSharedRef()));
		return Result;
	}
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling, FSlateWindowElementList& Elements,
		int32 Layer, const FWidgetStyle& Style, bool Enabled) const override
	{
		const int32 Result = SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, Enabled);
		if (!State->First.Seen && State->Preferences.IsValid()) State->First = Measure();
		return Result;
	}
private:
	TSharedPtr<FProbeState> State;
};
class FRendering final : public IAutomationLatentCommand
{
public:
	explicit FRendering(FAutomationTestBase* InTest) : Test(InTest), State(MakeShared<FProbeState>())
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Output = FPaths::ProjectSavedDir() / TEXT("Automation/NativePreferencesFirstFrame");
		// Missing owned paths deliberately load defaults without reading real user
		// preferences. No save is invoked, so no worker or directory is created here.
		const FString Owned = Output / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Writes = FNativePreferenceWrites::Create({Owned / TEXT("native.ini"), Owned / TEXT("report.ini"), TEXT("fixture")},
			[this](ENativePreferenceWrite, bool, bool) { ++Publications; });
		Shell = BuildNativeChatSetupSettingsForTest(nullptr, [this, Owned](FName Section) -> TSharedRef<SWidget>
		{
			RetirePage();
			if (Section != FName("Preferences")) return SNullWidget::NullWidget;
			Page = BuildNativePreferencesSettingsForTest(Writes.ToSharedRef(), Owned / TEXT("native.ini"), true);
			State->First = {}; State->Preferences = Page; return Page.ToSharedRef();
		});
		Probe = SNew(SPaintProbe, State)[Shell.ToSharedRef()];
		Scaled = SNew(SDPIScaler).DPIScale_Lambda([OwnedState = State] { return OwnedState->Scale; })[Probe.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Preferences first visible frame"))).ClientSize(FVector2D(806,680))
			.MinWidth(240).MinHeight(240)[Scaled.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true); Resize();
	}
	~FRendering() { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 30) { Test->AddError(FString::Printf(TEXT("Preferences first-frame timeout: case %d stage %d"), Case, Stage)); Cleanup(); return true; }
		if (Stage == 0)
		{
			if (Now - Changed < .15) return false;
			const FVector2D Actual = Shell->GetCachedGeometry().GetLocalSize();
			const FString Geometry = DescribeGeometry(Actual);
			Test->AddInfo(Geometry);
			if (!Actual.Equals(Size(), 1.f))
			{
				if (++Adjustments > 3) { Test->AddError(TEXT("Already visible settings did not receive requested logical size: ") + Geometry); Cleanup(); return true; }
				// Resize takes client pixels. An outer-window base adds chrome again
				// on every correction and cannot converge to the requested shell size.
				Window->Resize(Window->GetClientSizeInScreen() + (Size() - Actual) * EffectiveScale()); Changed = Now; return false;
			}
			const auto Navigation = Find(Shell.ToSharedRef(), "NativeSettings.Navigation");
			if (!Test->TestTrue(TEXT("Actual settings navigation is present before opening Preferences"), Navigation.IsValid())) { Cleanup(); return true; }
			FSlateApplication::Get().SetKeyboardFocus(Navigation, EFocusCause::SetDirectly);
			Key(EKeys::Home); Key(EKeys::Down);
			Test->TestEqual(TEXT("Real navigation selects Preferences in the already visible shell"), NativeChatSettingsSectionForTest(Shell.ToSharedRef()), FName("Preferences"));
			Stage = 1; Changed = Now; return false;
		}
		if (Stage == 1)
		{
			if (!State->First.Seen || GFrameCounter < State->First.Frame + 3 || Now - Changed < .35) return false;
			const FSnapshot Current = Probe->Measure();
			Test->TestEqual(TEXT("First actual paint includes all nine preference rows"), State->First.Rows.Num(), 9);
			Compare(TEXT("rows"), State->First.Rows, Current.Rows); Compare(TEXT("wrapped copy"), State->First.Copy, Current.Copy);
			Compare(TEXT("descriptions"), State->First.Descriptions, Current.Descriptions); Compare(TEXT("real controls"), State->First.Controls, Current.Controls);
			Test->TestTrue(TEXT("Explicit widths preserve compact muted description typography"), State->First.SupportingTypography && Current.SupportingTypography);
			for (int32 Index = 0; Index < Current.Copy.Num() && Index < Current.Controls.Num(); ++Index)
			{
				// Compact rows wrap their copy inside the copy column; responsive rows
				// stack the control under the copy below 280 px. Either way the control
				// never overlaps the copy and the description stays inside its column.
				const bool bStacked = Current.Controls[Index].Y >= Current.Copy[Index].Y + Current.Copy[Index].W - .5f;
				if (bStacked) Test->TestTrue(TEXT("A stacked preference control sits below its copy inside the row"), Current.Controls[Index].X >= Current.Copy[Index].X - .5f);
				else Test->TestTrue(TEXT("Every preference control stays to the right of its copy"), Current.Controls[Index].X >= Current.Copy[Index].X + Current.Copy[Index].Z - .5f);
				const FVector4 Description = Current.Descriptions.IsValidIndex(Index) ? Current.Descriptions[Index] : FVector4(-1, -1, -1, -1);
				Test->TestTrue(FString::Printf(TEXT("Preference description %d fits its copy column (copy %.0fx%.0f at %.0f,%.0f; description %.0fx%.0f at %.0f,%.0f; control at %.0f,%.0f)"),
					Index, Current.Copy[Index].Z, Current.Copy[Index].W, Current.Copy[Index].X, Current.Copy[Index].Y, Description.Z, Description.W, Description.X, Description.Y, Current.Controls[Index].X, Current.Controls[Index].Y),
					Current.Descriptions.IsValidIndex(Index) && Description.Z <= Current.Copy[Index].Z + .5f && Description.W <= 80.f);
			}
			Test->TestTrue(TEXT("Scroll extent is correct on first paint and stays fixed while idle"), FMath::IsNearlyEqual(State->First.ScrollEnd, Current.ScrollEnd, .5f));
			Test->TestTrue(TEXT("Nothing scrolled to repair the first layout"), FMath::IsNearlyZero(State->First.ScrollOffset) && FMath::IsNearlyZero(Current.ScrollOffset));
			Test->TestEqual(TEXT("Rendering does not publish or send preferences"), Publications, 0);
			Test->TestEqual(TEXT("No preference write was admitted"), Writes->GetState(), ENativePreferenceSaveState::Idle);
			Capture(TEXT("top"));
			Scroll = StaticCastSharedPtr<SScrollBox>(Find(Page.ToSharedRef(), "NativePreferences.Scroll"));
			if (!Test->TestTrue(TEXT("Actual preferences scroll container remains available"), Scroll.IsValid())) { Cleanup(); return true; }
			const auto Details = StaticCastSharedPtr<SExpandableArea>(Find(Page.ToSharedRef(), "NativePreferences.Details"));
			if (!Test->TestTrue(TEXT("Preferences explanations have one Details section"), Details.IsValid())) { Cleanup(); return true; }
			Details->SetExpanded(true);
			Scroll->ScrollToEnd(); Stage = 2; Changed = Now; return false;
		}
		if (Now - Changed < .25) return false;
		Test->TestTrue(TEXT("Final control is reachable with one ordinary scroll"), FMath::IsNearlyEqual(Scroll->GetScrollOffset(), Scroll->GetScrollOffsetOfEnd(), .5f));
		const auto Reload = Find(Page.ToSharedRef(), "NativePreferences.Reload");
		if (Test->TestTrue(TEXT("Final real Reload action exists"), Reload.IsValid()))
		{
			const auto G = Reload->GetCachedGeometry(); const auto P = Page->GetCachedGeometry().AbsoluteToLocal(G.LocalToAbsolute(FVector2D::ZeroVector));
			Test->TestTrue(TEXT("Final Reload action actually fits in viewport"), P.X >= 0 && P.Y >= 0 && G.GetLocalSize().X > 0 && G.GetLocalSize().Y > 0
				&& P.X + G.GetLocalSize().X <= Page->GetCachedGeometry().GetLocalSize().X + 1 && P.Y + G.GetLocalSize().Y <= Page->GetCachedGeometry().GetLocalSize().Y + 1);
		}
		Capture(TEXT("bottom"));
		if (++Case == 4) { Cleanup(); return true; }
		SelectNativeChatSettingsSectionForTest(Shell.ToSharedRef(), "Account"); Stage = 0; Resize(); return false;
	}
private:
	void Compare(const TCHAR* Label, const TArray<FVector4>& First, const TArray<FVector4>& Current)
	{
		if (!Test->TestEqual(FString(Label) + TEXT(" count retained"), Current.Num(), 9) || !Test->TestEqual(TEXT("First-frame geometry count"), First.Num(), Current.Num())) return;
		for (int32 I = 0; I < First.Num(); ++I)
		{
			Test->TestTrue(FString::Printf(TEXT("%s[%d] does not move or grow after first paint"), Label, I), First[I].Equals(Current[I], .5));
			Test->TestTrue(TEXT("First painted row/copy/control has usable size"), First[I].Z > 0 && First[I].W > 0);
			Test->AddInfo(FString::Printf(TEXT("PreferencesFirstPaint case=%d %s[%d] first=%.2f,%.2f,%.2f,%.2f settled=%.2f,%.2f,%.2f,%.2f"), Case, Label, I,
				First[I].X, First[I].Y, First[I].Z, First[I].W, Current[I].X, Current[I].Y, Current[I].Z, Current[I].W));
		}
	}
	void Key(FKey Value) { FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(Value,FModifierKeysState(),0,false,0,0)); FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(Value,FModifierKeysState(),0,false,0,0)); }
	FVector2D Size() const { return Case == 1 ? FVector2D(640,400) : Case == 3 ? FVector2D(320,680) : FVector2D(1024,680); }
	float EffectiveScale() const { return FSlateApplication::Get().GetApplicationScale() * Window->GetDPIScaleFactor() * State->Scale; }
	FString DescribeGeometry(FVector2D Actual) const
	{
		const FVector2D Client = Window->GetClientSizeInScreen(), Outer = Window->GetSizeInScreen();
		const auto Limits = Window->GetSizeLimits();
		return FString::Printf(TEXT("PreferencesViewport case=%d adjustment=%d requested=%.2fx%.2f actual=%.2fx%.2f client=%.2fx%.2f outer=%.2fx%.2f appScale=%.3f windowDpi=%.3f contentDpi=%.3f min=%.2fx%.2f max=%.2fx%.2f"),
			Case, Adjustments, Size().X, Size().Y, Actual.X, Actual.Y, Client.X, Client.Y, Outer.X, Outer.Y,
			FSlateApplication::Get().GetApplicationScale(), Window->GetDPIScaleFactor(), State->Scale,
			Limits.GetMinWidth().Get(-1.f), Limits.GetMinHeight().Get(-1.f), Limits.GetMaxWidth().Get(-1.f), Limits.GetMaxHeight().Get(-1.f));
	}
	void Resize() { Adjustments = 0; State->Scale = Case == 2 ? 1.25f : 1.f; Window->Resize(Size() * EffectiveScale()); Changed = FPlatformTime::Seconds(); }
	void Capture(const TCHAR* Suffix)
	{
		TArray<FColor> Pixels; FIntVector Dimensions;
		if (!Test->TestTrue(TEXT("Capture actual Preferences pixels"), FSlateApplication::Get().TakeScreenshot(Shell.ToSharedRef(), Pixels, Dimensions) && !Pixels.IsEmpty())) return;
		IFileManager::Get().MakeDirectory(*Output, true);
		const FString Path = Output / FString::Printf(TEXT("preferences-%dx%d-dpi%d-%s.png"), FMath::RoundToInt(Size().X), FMath::RoundToInt(Size().Y), FMath::RoundToInt(State->Scale * 100), Suffix);
		Test->TestTrue(TEXT("Save Preferences capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Dimensions.X, Dimensions.Y)));
	}
	void RetirePage() { State->Preferences.Reset(); Scroll.Reset(); if (Page) ShutdownNativePreferencesSettings(Page.ToSharedRef()); Page.Reset(); }
	void Cleanup()
	{
		if (bClosed) return; bClosed = true; RetirePage(); if (Window) Window->SetContent(SNullWidget::NullWidget);
		Probe.Reset(); Scaled.Reset(); Shell.Reset(); if (Writes) Writes->Shutdown(); Writes.Reset();
		if (Window) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef()); Window.Reset();
		if (const auto Previous = PreviousFocus.Pin()) if (FSlateApplication::Get().FindWidgetWindow(Previous.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Previous);
	}
	FAutomationTestBase* Test;
	TSharedRef<FProbeState> State;
	TSharedPtr<FNativePreferenceWrites> Writes;
	TSharedPtr<SWidget> Page, Shell;
	TSharedPtr<SPaintProbe> Probe;
	TSharedPtr<SDPIScaler> Scaled;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> PreviousFocus;
	FString Output;
	int32 Case = 0, Stage = 0, Adjustments = 0, Publications = 0;
	double Started = FPlatformTime::Seconds(), Changed = Started;
	bool bClosed = false;
};
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePreferencesFirstFrameRendering, "NeoStack.NativeChat.Settings.PreferencesFirstFrameRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativePreferencesFirstFrameRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(NeoStackNativeChat::PreferencesFirstFrameTests::FRendering(this)); return true;
}
#endif
