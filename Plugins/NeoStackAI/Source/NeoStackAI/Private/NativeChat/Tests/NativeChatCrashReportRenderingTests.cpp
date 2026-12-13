// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/Tests/NativeChatCrashReportTestSupport.h"
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMaintenanceSettings.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Framework/Application/SlateApplication.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Interfaces/IHttpRequest.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
TSharedPtr<SWidget> FindReportWidget(const TSharedRef<SWidget>& Root, FName Tag, int32& Remaining)
{
	if (--Remaining < 0 || !Root->GetVisibility().IsVisible()) return {};
	if (Root->GetTag() == Tag) return Root;
	auto* Children = Root->GetChildren();
	for (int32 I = 0; I < Children->Num(); ++I)
		if (auto Found = FindReportWidget(Children->GetChildAt(I), Tag, Remaining)) return Found;
	return {};
}
void PressRetainedReport(const TSharedPtr<SWidget>& Widget)
{
	if (!Widget) return;
	const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
	Widget->OnKeyDown(Widget->GetCachedGeometry(), Key); Widget->OnKeyUp(Widget->GetCachedGeometry(), Key);
}
class FManualCrashReportRendering final : public IAutomationLatentCommand
{
public:
	explicit FManualCrashReportRendering(FAutomationTestBase* InTest) : Test(InTest)
	{
		SavedFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		bReady = Files.bOwned && HistoryJobs.Start(1, 4) && StartService(false);
		if (!bReady) { Test->AddError(TEXT("Owned manual crash report fixture failed to initialize.")); return; }
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Owned crash report preparation"))).ClientSize(FVector2D(320, 500));
		BuildPanel(); FSlateApplication::Get().AddWindow(Window.ToSharedRef(), true);
	}
	~FManualCrashReportRendering() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports; using namespace NeoStackNativeChat;
		if (!bReady) { Cleanup(); return true; }
		if (FPlatformTime::Seconds() - Started > 30)
		{ Test->AddError(FString::Printf(TEXT("Manual report renderer timed out at %d: %s"), Stage, *Status())); Capture(TEXT("failure")); Cleanup(); return true; }
		const auto Report = Find(TEXT("NativeSettings.Crash.Report"));
		const auto Cancel = Find(TEXT("NativeSettings.Crash.CancelPreparation"));
		switch (Stage)
		{
		case 0:
			if (!Ready(Report)) return false;
			RetainedReport = Report;
			if (!Press(Report)) return Fail();
			PressRetainedReport(RetainedReport);
			Test->TestEqual(TEXT("Same-frame retained Send cannot begin a second report"), Starts, 1); break;
		case 1:
			if (!Gate->Entered->Wait(0) || !Ready(Cancel)) return false;
			Test->TestTrue(TEXT("Current UI shows real pending worker preparation"), Status() == TEXT("Preparing the crash report...") && Operation->GetReceipt().State == EManualReportState::Preparing);
			Test->TestEqual(TEXT("Preparing cannot start HTTP by itself"), Dispatches, 0);
			Capture(TEXT("preparing-320")); Window->Resize(FVector2D(960, 500) * Window->GetDPIScaleFactor()); break;
		case 2:
			if (Root->GetCachedGeometry().GetLocalSize().X < 900 || !Ready(Cancel)) return false;
			Capture(TEXT("preparing-960"));
			if (!Press(Cancel)) return Fail();
			Test->TestTrue(TEXT("Cancel immediately retires admission before worker cleanup"), Operation->GetReceipt().State == EManualReportState::Cancelled);
			Gate->Release->Trigger(); break;
		case 3:
			if (!Ready(Report) || !Status().Contains(TEXT("preparation cancelled"))) return false;
			Capture(TEXT("cancelled-960"));
			Test->TestEqual(TEXT("Cancellation left history unchanged"), Files.ReadHistory(), Files.Json);
			Service->Shutdown();
			if (!StartService(false)) return Fail();
			if (!Press(Report)) return Fail(); break;
		case 4:
			if (!Gate->Entered->Wait(0) || !Ready(Cancel)) return false;
			RetainedCancel = Cancel;
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
			Root->SetContent(SNullWidget::NullWidget); Window->SetContent(SNullWidget::NullWidget); Panel.Reset(); Root.Reset();
			Test->TestTrue(TEXT("Closing the panel cancels its still-pending operation"), Operation->GetReceipt().State == EManualReportState::Cancelled);
			PressRetainedReport(RetainedCancel); PressRetainedReport(RetainedReport);
			Gate->Release->Trigger(); Service->Shutdown();
			Test->TestEqual(TEXT("Closed-owner controls and completion cannot dispatch"), Dispatches, 0);
			if (!StartService(true)) return Fail();
			Window->Resize(FVector2D(320, 500) * Window->GetDPIScaleFactor()); BuildPanel(); break;
		case 5:
			if (!Ready(Report)) return false;
			if (!Press(Report)) return Fail(); break;

  case 6:
   if (!Request || Operation->GetReceipt().State != EManualReportState::Sending || Status() != TEXT("Sending the crash report...")) return false;
   Test->TestEqual(TEXT("Exactly one deliberate fake HTTP request was admitted"), Dispatches, 1);
   Test->TestTrue(TEXT("Admission used the complete production payload builder"), bCompressedPayload);
   Test->TestFalse(TEXT("Admitted sending has no Cancel preparation action"), Cancel.IsValid());
   Capture(TEXT("sending-320"));
   Request->OnProcessRequestComplete().ExecuteIfBound(Request, MakeShared<FUploadResponse>(503), true); break;
  case 7:
   if (!Ready(Report) || Operation->GetReceipt().State != EManualReportState::Failed || Service->OutstandingJobsForTest() != 0) return false;
   Test->TestTrue(TEXT("A real callback exposes retryable failure"), Status().Contains(TEXT("could not accept")));
   Capture(TEXT("failed-320"));
   if (!Press(Report)) return Fail(); break;
  case 8:
   if (!Request || Operation->GetReceipt().State != EManualReportState::Sending) return false;
   Test->TestEqual(TEXT("Only explicit Retry starts a second upload"), Dispatches, 2);
   Request->OnProcessRequestComplete().ExecuteIfBound(Request, MakeShared<FUploadResponse>(200), true); break;
  case 9:
   if (Report || !Find(TEXT("NativeSettings.Crash.UploadStatus")) || Operation->GetReceipt().State != EManualReportState::Sent
    || !Operation->GetReceipt().bReceiptRecorded || Status() != TEXT("Sent to the report service.")) return false;
   Test->TestEqual(TEXT("Acceptance does not overwrite legacy history"), Files.ReadHistory(), Files.Json);
   Capture(TEXT("sent-320")); Window->Resize(FVector2D(960, 500) * Window->GetDPIScaleFactor()); break;
  case 10:
   if (Root->GetCachedGeometry().GetLocalSize().X < 900) return false;
   Capture(TEXT("sent-960")); Cleanup(); return true;
		}
		++Stage; return false;
	}
private:
	bool StartService(bool bRelease)
	{
		using namespace NeoStackCrashReportTests; using namespace NeoStackCrashReports;
		Gate = MakeShared<FPreparationGate, ESPMode::ThreadSafe>(); if (bRelease) Gate->Release->Trigger();
		Service = MakeShared<FManualReportService>();
		return Test->TestTrue(TEXT("Fixture service uses an explicit non-network dispatcher"), Service->StartForTest([this](const FHttpRequestRef& Http)
		{
			++Dispatches; Request = Http; bCompressedPayload = Http->GetVerb() == TEXT("POST") && !Http->GetContent().IsEmpty(); return true;
		}, [OwnedGate = Gate.ToSharedRef()](const auto& Cancellation) { OwnedGate->Wait(Cancellation); }));
	}
	void BuildPanel()
	{
		using namespace NeoStackNativeChat;
		Panel = BuildNativeCrashesPreparationForTest(Files.HistoryPath, [this](const FString& Id, const FString& Identity)
		{
			++Starts; auto Inputs = Files.Inputs(); Inputs.CrashId = Id; Inputs.HistoryIdentity = Identity;
			Operation = Service->Begin(MoveTemp(Inputs)); return Operation;
		}, HistoryJobs, [this](const FString& Id, const FString& Identity) { return Service->FindReceipt(Files.HistoryPath, Id, Identity); });
		Root = SNew(SBox).Padding(8)[Panel.ToSharedRef()]; Window->SetContent(Root.ToSharedRef());
	}
	TSharedPtr<SWidget> Find(FName Tag) const { int32 Budget = 2000; return Panel ? FindReportWidget(Panel.ToSharedRef(), Tag, Budget) : nullptr; }
	FString Status() const
	{ const auto Widget = Find(TEXT("NativeSettings.Maintenance.Status")); return Widget ? StaticCastSharedPtr<STextBlock>(Widget)->GetText().ToString() : FString(); }
	bool Ready(const TSharedPtr<SWidget>& Widget) const
	{ return Widget && Widget->IsEnabled() && Widget->GetCachedGeometry().GetLocalSize().X > 0; }
	bool Press(const TSharedPtr<SWidget>& Widget)
	{
		if (!Test->TestTrue(TEXT("Exact current action is enabled and laid out"), Ready(Widget))) return false;
		FSlateApplication::Get().SetKeyboardFocus(Widget);
		if (!Test->TestTrue(TEXT("Exact native action owns keyboard focus"), FSlateApplication::Get().GetKeyboardFocusedWidget() == Widget)) return false;
		const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
		const bool Down = FSlateApplication::Get().ProcessKeyDownEvent(Key), Up = FSlateApplication::Get().ProcessKeyUpEvent(Key);
		return Test->TestTrue(TEXT("Native Enter down/up handled"), Down && Up);
	}
	void Capture(const FString& Name)
	{
		if (!Root) return;
		TArray<FColor> Pixels; FIntVector Size;
		if (!Test->TestTrue(TEXT("Crash preparation capture has real rendered pixels"), FSlateApplication::Get().TakeScreenshot(Root.ToSharedRef(), Pixels, Size) && Size.X > 0 && Size.Y > 0 && !Pixels.IsEmpty())) return;
		const FString Path = FPaths::ProjectSavedDir() / TEXT("NativeChat") / (TEXT("crash-preparation-") + Name + TEXT(".png"));
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
		Test->TestTrue(TEXT("Crash preparation capture written"), FImageUtils::SaveImageByExtension(*Path, FImageView(Pixels.GetData(), Size.X, Size.Y)));
	}
	bool Fail() { Capture(TEXT("input-failure")); Cleanup(); return true; }
	void Cleanup()
	{
		if (bCleaned) return; bCleaned = true;
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
			if (Root) Root->SetContent(SNullWidget::NullWidget);
			if (Window) Window->SetContent(SNullWidget::NullWidget);
		}
		Panel.Reset(); Root.Reset(); RetainedReport.Reset(); RetainedCancel.Reset();
		if (Gate) Gate->Release->Trigger();
		if (Service) Service->Shutdown(); Service.Reset(); Operation.Reset(); Request.Reset(); HistoryJobs.Shutdown();
		if (Window && FSlateApplication::IsInitialized()) FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
		Window.Reset();
		if (FSlateApplication::IsInitialized()) if (auto Focus = SavedFocus.Pin(); Focus && FSlateApplication::Get().FindWidgetWindow(Focus.ToSharedRef())) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	NeoStackCrashReportTests::FOwnedFiles Files;
	NeoStackNativeChat::FNativeChatBackgroundJobs HistoryJobs;
	TSharedPtr<NeoStackCrashReportTests::FPreparationGate, ESPMode::ThreadSafe> Gate;
	TSharedPtr<NeoStackCrashReports::FManualReportService> Service;
	TSharedPtr<NeoStackCrashReports::FManualReportOperation> Operation;
 FHttpRequestPtr Request;
	TSharedPtr<SWidget> Panel, RetainedReport, RetainedCancel;
	TSharedPtr<SBox> Root;
	TSharedPtr<SWindow> Window;
	TWeakPtr<SWidget> SavedFocus;
	int32 Stage = 0, Starts = 0, Dispatches = 0;
	bool bReady = false, bCleaned = false, bCompressedPayload = false;
	double Started = FPlatformTime::Seconds();
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeCrashReportRendering, "NeoStack.NativeChat.CrashReportPreparation.CancellationRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeCrashReportRendering::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FManualCrashReportRendering(this)); return true;
}
#endif
