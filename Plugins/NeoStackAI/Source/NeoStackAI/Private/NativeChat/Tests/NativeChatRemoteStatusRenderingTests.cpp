// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatRemoteStatus.h"
#include "NativeChat/NativeChatStyle.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"

namespace NeoStackNativeChat
{
namespace
{
class FRemoteRenderSource final : public INativeRemoteStatusSource
{
public:
	TMap<FString, FNeoStackRemoteSessionStatus> Rows;
	FNeoStackSessionMirror::FOnRemoteStatusChanged Events;
	mutable int32 Reads = 0;
	bool Read(const FString& Id, FNeoStackRemoteSessionStatus& Out) const override
	{ ++Reads; if (const auto* Row = Rows.Find(Id)) { Out = *Row; return true; } Out = {}; return false; }
	FNeoStackSessionMirror::FOnRemoteStatusChanged& Changed() override { return Events; }
};
TSharedPtr<SWidget> FindRemoteControl(const TSharedRef<SWidget>& Widget, FName Tag, const TCHAR* Type = nullptr)
{
	if ((!Tag.IsNone() && Widget->GetTag() == Tag) || (Type && Widget->GetTypeAsString() == Type)) return Widget;
	const auto Children = Widget->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I) if (auto Result = FindRemoteControl(Children->GetChildAt(I), Tag, Type)) return Result;
	return {};
}
class FRemoteStatusRenderCheck final : public IAutomationLatentCommand
{
public:
	explicit FRemoteStatusRenderCheck(FAutomationTestBase* InTest) : Test(InTest)
	{
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		Source = MakeShared<FRemoteRenderSource>();
		FNeoStackRemoteSessionStatus A; A.LocalId = TEXT("render-a"); A.ChatId = TEXT("remote-render-a"); A.Mirror = TEXT("stalled"); A.Origin = TEXT("mobile"); A.bRemoteControlled = true;
		A.LastError = TEXT("The gateway did not acknowledge this journal batch after 3 attempts."); Source->Rows.Add(A.LocalId, A);
		auto B = A; B.LocalId = TEXT("render-b"); B.ChatId = TEXT("remote-render-b"); B.Mirror = TEXT("ok"); B.Origin = TEXT("web"); B.LastError.Reset(); Source->Rows.Add(B.LocalId, B);
		AWidget = BuildNativeRemoteStatusForTest(Source.ToSharedRef(), FNativeRemoteStopRequested::CreateLambda([this](const FString&) { ++Requests; }));
		BWidget = BuildNativeRemoteStatusForTest(Source.ToSharedRef());
		SetNativeRemoteStatusSession(AWidget.ToSharedRef(), A.LocalId); SetNativeRemoteStatusSession(BWidget.ToSharedRef(), B.LocalId);
		Root = SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)
		[SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(TEXT("First chat"))).Font(FNativeChatStyle::Get().LabelFont)]
		+ SVerticalBox::Slot().AutoHeight()[AWidget.ToSharedRef()]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SAssignNew(Draft, SEditableTextBox)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0,8)[SNew(STextBlock).Text(FText::FromString(TEXT("Independent second chat"))).Font(FNativeChatStyle::Get().LabelFont)]
		+ SVerticalBox::Slot().AutoHeight()[BWidget.ToSharedRef()]];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned remote-status interaction"))).ClientSize(FVector2D(320,260))[Root.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef()); Changed = Started = FPlatformTime::Seconds();
	}
	~FRemoteStatusRenderCheck() override { Cleanup(); }
	bool Update() override
	{
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 15) { Test->AddError(FString::Printf(TEXT("Remote-status rendering timed out at step %d."), Step)); Capture(Root.ToSharedRef(), TEXT("remote-status-failure.png")); return Finish(); }
		if (Now - Changed < .25) return false;
		if (Step == 0)
		{
			if (!SizeReady(FVector2D(320,260))) return false;
			FSlateApplication::Get().SetKeyboardFocus(Draft, EFocusCause::SetDirectly);
			for (TCHAR C : FString(TEXT("Unsent first-chat draft"))) FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(C, FModifierKeysState(), 0, false));
			Source->Rows[TEXT("render-a")].LastError += TEXT(" Local messages are retained."); Source->Events.Broadcast();
			Reads = Source->Reads; Next(Now); return false;
		}
		if (Step == 1)
		{
			Test->TestEqual(TEXT("Settled UI and paint do not read cached mirror data again"), Source->Reads, Reads);
			Test->TestTrue(TEXT("Remote event preserves the current draft and keyboard focus"), Draft->GetText().ToString() == TEXT("Unsent first-chat draft") && (Draft->HasKeyboardFocus() || Draft->HasFocusedDescendants()));
			Test->TestTrue(TEXT("Each chat keeps its own origin and mirror state"), NativeRemoteStatusViewForTest(AWidget.ToSharedRef()).Label.ToString() == TEXT("Mobile · Remote mirror stalled")
				&& NativeRemoteStatusViewForTest(BWidget.ToSharedRef()).Label.ToString() == TEXT("Web · Remote control"));
			CheckBounds(); Capture(Root.ToSharedRef(), TEXT("remote-status320.png"));
			Combo = StaticCastSharedPtr<SComboButton>(FindRemoteControl(AWidget.ToSharedRef(), TEXT("NativeChat.RemoteStatus")));
			if (!Test->TestTrue(TEXT("Rendered indicator has its combo anchor"), Combo.IsValid())) return Finish();
			const auto Button = StaticCastSharedPtr<SButton>(FindRemoteControl(Combo.ToSharedRef(), NAME_None, TEXT("SButton")));
			if (!Test->TestTrue(TEXT("Indicator has its actual Slate button"), Button.IsValid())) return Finish();
			Button->SimulateClick(); Next(Now); return false;
		}
		if (Step == 2)
		{
			if (!Combo->IsOpen()) { Test->AddError(TEXT("Actual remote status button did not open its details.")); return Finish(); }
			const auto MenuWindow = Combo->GetMenuWindow();
			if (!Test->TestTrue(TEXT("Remote details have an owned native menu window"), MenuWindow.IsValid())) return Finish();
			const auto Menu = MenuWindow->GetContent(); MenuRoot = Menu;
			StopButton = StaticCastSharedPtr<SButton>(FindRemoteControl(Menu, TEXT("NativeChat.RemoteStatus.Stop")));
			const auto Details = FindRemoteControl(Menu, TEXT("NativeChat.RemoteStatus.Details"));
			if (!Test->TestTrue(TEXT("Recorded reason and production stop action are in the opened details"), StopButton && Details)) return Finish();
			Test->TestTrue(TEXT("Details menu remains bounded at narrow width"), Menu->GetCachedGeometry().GetLocalSize().X <= 310 && Menu->GetCachedGeometry().GetLocalSize().Y <= 350);
			Capture(Menu, TEXT("remote-status-details320.png"));
			Source->Rows[TEXT("render-a")].Mirror = TEXT("released"); Source->Events.Broadcast();
			StopButton->SimulateClick(); Test->TestEqual(TEXT("A release blocks the retained details action"), Requests, 0);
			Test->TestTrue(TEXT("Same binding keeps details open while recording release"), Combo->IsOpen());
			Test->TestTrue(TEXT("Release updates the retained detail text in the same event"),
				StaticCastSharedPtr<STextBlock>(Details)->GetText().ToString().Contains(TEXT("Mirroring: stopped")));
			Test->TestTrue(TEXT("Release immediately retires cached stop-button visibility without a prepass"), StopButton->GetVisibility() == EVisibility::Collapsed);
			Next(Now); return false;
		}
		if (Step == 3)
		{
			Test->TestTrue(TEXT("Released details remain open after normal Slate layout"), Combo->IsOpen());
			Capture(MenuRoot.ToSharedRef(), TEXT("remote-status-released320.png"));
			Source->Rows[TEXT("render-a")].ChatId = TEXT("new-remote-binding"); Source->Events.Broadcast();
			Test->TestFalse(TEXT("Changed binding retires the old details menu"), Combo->IsOpen());
			Window->Resize(Window->GetClientSizeInScreen() + (FVector2D(800,260) - Root->GetCachedGeometry().GetLocalSize()) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale());
			Adjusted = false; Next(Now); return false;
		}
		if (Step == 4)
		{
			if (!SizeReady(FVector2D(800,260))) return false;
			CheckBounds(); Capture(Root.ToSharedRef(), TEXT("remote-status800.png"));
			Reads = Source->Reads; Next(Now); return false;
		}
		if (Step == 5)
		{
			Test->TestEqual(TEXT("Resize and idle frames do not poll the source"), Source->Reads, Reads);
			Test->TestFalse(TEXT("Event-owned wake timer retires after settled layout"), AWidget->HasActiveTimers() || BWidget->HasActiveTimers());
			ShutdownNativeRemoteStatus(AWidget.ToSharedRef()); Reads = Source->Reads; Source->Events.Broadcast();
			Test->TestEqual(TEXT("Closed pane is unsubscribed while the independent pane still updates"), Source->Reads, Reads + 1);
			StopButton->SimulateClick(); Test->TestEqual(TEXT("Closed pane's retained action cannot dispatch"), Requests, 0);
			return Finish();
		}
		return false;
	}
private:
	bool SizeReady(FVector2D Target)
	{
		const auto Actual = Root->GetCachedGeometry().GetLocalSize();
		if (Actual.Equals(Target, 4)) return true;
		if (!Adjusted && Actual.X > 0)
		{
			Window->Resize(Window->GetClientSizeInScreen() + (Target - Actual) * Window->GetDPIScaleFactor() * FSlateApplication::Get().GetApplicationScale()); Adjusted = true;
		}
		return false;
	}
	void CheckBounds()
	{
		const auto& Bounds = Root->GetCachedGeometry();
		for (const auto& Widget : {AWidget, BWidget})
		{
			const auto& Geometry = Widget->GetCachedGeometry();
			const auto Start = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition());
			const auto End = Bounds.AbsoluteToLocal(Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			Test->TestTrue(TEXT("Remote status fits the available pane width"), Start.X >= 0 && End.X <= Bounds.GetLocalSize().X + 1 && Geometry.GetLocalSize().X > 0);
		}
	}
	void Capture(const TSharedRef<SWidget>& Widget, const TCHAR* Name)
	{
		TArray<FColor> Pixels; FIntVector Size;
		if (Test->TestTrue(TEXT("Capture actual remote status pixels"), FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size)) && !Pixels.IsEmpty())
		{
			const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / Name; IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			Test->TestTrue(TEXT("Save remote status capture"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
		}
	}
	void Next(double Now) { ++Step; Changed = Now; }
	bool Finish() { Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (AWidget) ShutdownNativeRemoteStatus(AWidget.ToSharedRef()); if (BWidget) ShutdownNativeRemoteStatus(BWidget.ToSharedRef());
		if (Window) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
		if (auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus, EFocusCause::SetDirectly);
	}
	FAutomationTestBase* Test;
	TSharedPtr<FRemoteRenderSource> Source;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SWidget> Root, AWidget, BWidget, MenuRoot;
	TSharedPtr<SEditableTextBox> Draft;
	TSharedPtr<SComboButton> Combo;
	TSharedPtr<SButton> StopButton;
	TWeakPtr<SWidget> PreviousFocus;
	int32 Step = 0, Reads = 0, Requests = 0;
	bool Adjusted = false, bCleaned = false;
	double Started = 0, Changed = 0;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeRemoteRenderingTest, "NeoStack.NativeChat.RemoteStatus.InteractionRendering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeRemoteRenderingTest::RunTest(const FString&)
{
	if (!RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FRemoteStatusRenderCheck(this)); return true;
}
}
#endif
