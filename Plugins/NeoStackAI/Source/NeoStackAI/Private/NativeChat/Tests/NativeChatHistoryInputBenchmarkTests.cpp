// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatPreview.h"
#include "Chat/ChatStore.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"

namespace
{
// The real SQLite pager admits a single oversized first row rather than losing
// it to its 1MiB page budget. Exercise that supported long-answer shape, not an
// injected many-record page that ordinary paging could never return.
constexpr int32 HistoryMessages = 1;
constexpr int32 MessageCharacters = 4 * 1024 * 1024;
constexpr int32 IdleSamples = 12;
constexpr int32 HistorySamples = 32;

TSharedPtr<SMultiLineEditableText> FindComposer(const TSharedRef<SWidget>& Widget)
{
	if (Widget->GetTypeAsString() == TEXT("SNativeComposerText"))
	{
		return StaticCastSharedRef<SMultiLineEditableText>(Widget);
	}
	auto* Children = Widget->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (auto Composer = FindComposer(Children->GetChildAt(Index))) return Composer;
	}
	return nullptr;
}

FNeoStackStoredMessagePage MakeHistory(bool bLarge)
{
	FNeoStackStoredMessagePage Page;
	const FString Line = TEXT("History benchmark: prose with **emphasis**, a `symbol`, and a linked explanation.\n\n");
	FString Body;
	if (bLarge)
	{
		Body.Reserve(MessageCharacters + Line.Len());
		while (Body.Len() < MessageCharacters) Body += Line;
		Body.LeftInline(MessageCharacters);
	}
	const int32 Count = bLarge ? HistoryMessages : 2;
	Page.Messages.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		auto& Entry = Page.Messages.AddDefaulted_GetRef();
		Entry.MessageIndex = Index;
		Entry.Message.MessageId = FGuid(0x54595045, 0x48495354, bLarge ? 1 : 0, Index + 1);
		Entry.Message.Role = bLarge || Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
		auto& Part = Entry.Message.ContentBlocks.AddDefaulted_GetRef();
		Part.Type = EACPContentBlockType::Text;
		Part.Text = bLarge ? Body : TEXT("Small saved history used for the idle typing baseline.");
	}
	Page.NextBeforeIndex = 0;
	Page.NextAfterIndex = Count - 1;
	return Page;
}

// Test-only observer: the timestamp follows the child's Slate CPU paint. It is
// not a GPU fence, OS input timestamp or input-to-photon measurement. Arming
// invalidates this wrapper's paint equally in both measured phases.
class SHistoryInputPaintObserver final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SHistoryInputPaintObserver) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args) { ChildSlot[Args._Content.Widget]; }
	void SetTargets(TSharedRef<SWidget> InPreview, TSharedRef<SMultiLineEditableText> InComposer)
	{
		Preview = InPreview;
		Composer = InComposer;
	}
	void Arm(const FString& Text, double Started)
	{
		Expected = Text;
		InputStarted = Started;
		InputPaintMs.Reset();
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	void BeginHistory(double Started) { HistoryStarted = Started; HistoryPaintMs.Reset(); }
	TOptional<double> GetInputPaintMs() const { return InputPaintMs; }
	TOptional<double> GetHistoryPaintMs() const { return HistoryPaintMs; }
	void Stop() { Expected.Reset(); Composer.Reset(); Preview.Reset(); HistoryStarted = 0; }
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{
		const int32 Result = SCompoundWidget::OnPaint(Args, Geometry, CullingRect, Elements, Layer, Style, bEnabled);
		if (!Expected.IsEmpty() && !InputPaintMs.IsSet())
		{
			if (const auto Text = Composer.Pin(); Text && Text->GetText().ToString() == Expected)
			{
				InputPaintMs = (FPlatformTime::Seconds() - InputStarted) * 1000.0;
			}
		}
		if (HistoryStarted > 0 && !HistoryPaintMs.IsSet())
		{
			if (const auto Widget = Preview.Pin(); Widget && NeoStackNativeChat::IsStoredHistorySettledForTest(Widget.ToSharedRef()))
			{
				HistoryPaintMs = (FPlatformTime::Seconds() - HistoryStarted) * 1000.0;
			}
		}
		return Result;
	}
private:
	TWeakPtr<SWidget> Preview;
	TWeakPtr<SMultiLineEditableText> Composer;
	FString Expected;
	double InputStarted = 0, HistoryStarted = 0;
	mutable TOptional<double> InputPaintMs, HistoryPaintMs;
};

struct FInputSample
{
	double RouteMs = 0, PaintMs = 0;
	bool bHistoryPhase = false, bHistoryPending = false;
};

void ReportDistribution(FAutomationTestBase& Test, const TCHAR* Label, TArray<double> Values)
{
	if (Values.IsEmpty())
	{
		Test.AddInfo(FString::Printf(TEXT("HistoryInputBenchmark %s: samples=0"), Label));
		return;
	}
	double Total = 0;
	for (double Value : Values) Total += Value;
	Values.Sort();
	const int32 P95 = FMath::Clamp(FMath::CeilToInt(Values.Num() * 0.95) - 1, 0, Values.Num() - 1);
	Test.AddInfo(FString::Printf(TEXT("HistoryInputBenchmark %s: samples=%d mean_ms=%.3f p95_ms=%.3f max_ms=%.3f"),
		Label, Values.Num(), Total / Values.Num(), Values[P95], Values.Last()));
}

class FHistoryInputBenchmark final : public IAutomationLatentCommand
{
public:
	explicit FHistoryInputBenchmark(FAutomationTestBase* InTest)
		: Test(InTest), PreviousFocus(FSlateApplication::Get().GetKeyboardFocusedWidget()),
		  Preview(NeoStackNativeChat::CreateStoredHistoryForTest(TEXT("isolated-history-input-benchmark"))),
		  Observer(SNew(SHistoryInputPaintObserver)[Preview]),
		  Window(SNew(SWindow).Title(FText::FromString(TEXT("Native history typing benchmark")))
			.ClientSize(FVector2D(920, 700))[Observer]), LargePage(MakeHistory(true))
	{
		// Payload construction is deliberately outside every measured interval.
		NeoStackNativeChat::QueueStoredHistoryForTest(Preview, MakeHistory(false));
		FSlateApplication::Get().AddWindow(Window);
		Window->Resize(FVector2D(920, 700) * Window->GetDPIScaleFactor());
		Samples.Reserve(IdleSamples + HistorySamples);
	}
	~FHistoryInputBenchmark() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		if (Now - Started > 30)
		{
			Test->AddError(FString::Printf(TEXT("History input benchmark timed out at sample %d"), Samples.Num()));
			Cleanup();
			return true;
		}
		if (!Composer)
		{
			if (!IsStoredHistorySettledForTest(Preview) || Now - Started < 0.5) return false;
			Composer = FindComposer(Preview);
			if (!Composer) return false;
			Observer->SetTargets(Preview, Composer.ToSharedRef());
			FSlateApplication::Get().SetKeyboardFocus(Composer, EFocusCause::SetDirectly);
			return false;
		}
		if (bAwaitingPaint)
		{
			if (!Observer->GetInputPaintMs().IsSet()) return false;
			Samples.Last().PaintMs = Observer->GetInputPaintMs().GetValue();
			bAwaitingPaint = false;
			if (!Test->TestEqual(TEXT("Every routed character survives history publication"), Composer->GetText().ToString(), Draft)
				|| !Test->TestTrue(TEXT("History publication retains composer focus"), Composer->HasKeyboardFocus()))
			{
				Cleanup();
				return true;
			}
		}
		if (Samples.Num() == IdleSamples && !bHistoryStarted)
		{
			bHistoryStarted = true;
			const double HistoryStart = FPlatformTime::Seconds();
			QueueStoredHistoryForTest(Preview, MoveTemp(LargePage));
			HistorySubmitMs = (FPlatformTime::Seconds() - HistoryStart) * 1000.0;
			Observer->BeginHistory(HistoryStart);
		}
		if (Samples.Num() == IdleSamples + HistorySamples)
		{
			if (!IsStoredHistorySettledForTest(Preview) || !Observer->GetHistoryPaintMs().IsSet()) return false;
			Test->TestFalse(TEXT("Large saved history loads without a current failure"), HasStoredHistoryFailureForTest(Preview));
			Test->TestEqual(TEXT("All requested saved records publish"), RetainedMessagesForTest(Preview), HistoryMessages);
			int32 BusySamples = 0;
			TArray<double> IdleRoute, IdlePaint, LoadRoute, LoadPaint, BusyRoute, BusyPaint;
			for (const auto& Sample : Samples)
			{
				(Sample.bHistoryPhase ? LoadRoute : IdleRoute).Add(Sample.RouteMs);
				(Sample.bHistoryPhase ? LoadPaint : IdlePaint).Add(Sample.PaintMs);
				if (Sample.bHistoryPending)
				{
					++BusySamples;
					BusyRoute.Add(Sample.RouteMs);
					BusyPaint.Add(Sample.PaintMs);
				}
			}
			Test->TestTrue(TEXT("Printable input was routed while history work was pending"), BusySamples > 0);
			ReportDistribution(*Test, TEXT("idle_route"), MoveTemp(IdleRoute));
			ReportDistribution(*Test, TEXT("idle_to_slate_paint"), MoveTemp(IdlePaint));
			ReportDistribution(*Test, TEXT("history_phase_route"), MoveTemp(LoadRoute));
			ReportDistribution(*Test, TEXT("history_phase_to_slate_paint"), MoveTemp(LoadPaint));
			ReportDistribution(*Test, TEXT("pending_history_route"), MoveTemp(BusyRoute));
			ReportDistribution(*Test, TEXT("pending_history_to_slate_paint"), MoveTemp(BusyPaint));
			Test->AddInfo(FString::Printf(TEXT("HistoryInputBenchmark: records=%d source_tchars=%d submit_ms=%.3f settled_slate_paint_ms=%.3f; synthetic routed input, CPU paint only, no GPU/presentation fence; payload construction, SQLite read and provider replay excluded; no duration threshold."),
				HistoryMessages, HistoryMessages * MessageCharacters, HistorySubmitMs, Observer->GetHistoryPaintMs().GetValue()));
			const FVector2D ActualSize = Preview->GetCachedGeometry().GetLocalSize();
			Test->AddInfo(FString::Printf(TEXT("HistoryInputBenchmark geometry: logical_width=%.1f logical_height=%.1f window_dpi=%.3f application_scale=%.3f; idle baseline runs first, one large replacement follows; pending-history samples reported separately from the full history phase."),
				ActualSize.X, ActualSize.Y, Window->GetDPIScaleFactor(), FSlateApplication::Get().GetApplicationScale()));
			Cleanup();
			return true;
		}
		if (!Test->TestTrue(TEXT("Composer stays enabled during history work"), Composer->IsEnabled()))
		{
			Cleanup();
			return true;
		}
		const TCHAR Character = static_cast<TCHAR>(TEXT('a') + Samples.Num() % 26);
		Draft.AppendChar(Character);
		auto& Sample = Samples.AddDefaulted_GetRef();
		Sample.bHistoryPhase = bHistoryStarted;
		Sample.bHistoryPending = bHistoryStarted && !IsStoredHistorySettledForTest(Preview);
		const double InputStart = FPlatformTime::Seconds();
		Observer->Arm(Draft, InputStart);
		const double RouteStart = FPlatformTime::Seconds();
		const bool bHandled = FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
		Sample.RouteMs = (FPlatformTime::Seconds() - RouteStart) * 1000.0;
		if (!Test->TestTrue(TEXT("Actual composer handles printable character input"), bHandled))
		{
			Cleanup();
			return true;
		}
		bAwaitingPaint = true;
		return false;
	}
private:
	void Cleanup()
	{
		if (bCleaned || !FSlateApplication::IsInitialized()) return;
		bCleaned = true;
		Observer->Stop();
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
		Composer.Reset();
		NeoStackNativeChat::ShutdownForTest(Preview);
		Window->SetContent(SNullWidget::NullWidget);
		FSlateApplication::Get().RequestDestroyWindow(Window);
		if (const auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
	}
	FAutomationTestBase* Test;
	TWeakPtr<SWidget> PreviousFocus;
	TSharedRef<SWidget> Preview;
	TSharedRef<SHistoryInputPaintObserver> Observer;
	TSharedRef<SWindow> Window;
	FNeoStackStoredMessagePage LargePage;
	TSharedPtr<SMultiLineEditableText> Composer;
	TArray<FInputSample> Samples;
	FString Draft;
	double Started = FPlatformTime::Seconds(), HistorySubmitMs = 0;
	bool bAwaitingPaint = false, bHistoryStarted = false, bCleaned = false;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativeHistoryInputBenchmarkTest, "NeoStack.NativeChat.HistoryInputRenderingBenchmark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativeHistoryInputBenchmarkTest::RunTest(const FString&)
{
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	if (!TestTrue(TEXT("History input benchmark requires rendered Slate"), FSlateApplication::IsInitialized())) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FHistoryInputBenchmark(this));
	return true;
}
#endif
