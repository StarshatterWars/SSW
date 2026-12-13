// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/Tests/NativeChatRenderingRequirements.h"
#include "NativeChat/NativeChatMatchedPreview.h"
#include "ACPSessionManager.h"
#include "Chat/ChatHistoryProducer.h"
#include "Chat/ChatStore.h"
#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SQLitePreparedStatement.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/SMultiLineEditableText.h"

// A real file-backed store and the real producer; never a process-wide manager.
class FNativePersistencePerformanceFixture
{
public:
	FNativePersistencePerformanceFixture()
	{
		Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/NativePersistencePerformance") / FGuid::NewGuid().ToString(EGuidFormats::Digits));
		IFileManager::Get().MakeDirectory(*Root, true);
		Store.SnapshotTestDatabasePath = Root / TEXT("history.sqlite");
		if (!Store.Initialize()) return;
		Store.Database->Execute(TEXT("PRAGMA journal_mode;"), [this](const FSQLitePreparedStatement& Row)
		{ Row.GetColumnValueByIndex(0, Journal); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		Store.Database->Execute(TEXT("PRAGMA synchronous;"), [this](const FSQLitePreparedStatement& Row)
		{ Row.GetColumnValueByIndex(0, Synchronous); return ESQLitePreparedStatementExecuteRowResult::Stop; });
		if (Journal.IsEmpty() || Synchronous < 0) return;
		FACPSessionMetadata Metadata; Metadata.SessionId = Id; Metadata.AgentName = TEXT("isolated-performance");
		Metadata.Title = TEXT("Warm persistence benchmark"); Metadata.MessageCount = 1000;
		Metadata.CreatedAt = Metadata.LastModifiedAt = FDateTime(2026, 9, 9);
		TArray<FACPChatMessage> Messages;
		const FString Body = FString::ChrN(768, TEXT('a'));
		InitialTail = FString::ChrN(256 * 1024, TEXT('b'));
		for (int32 Index = 0; Index < Metadata.MessageCount; ++Index)
		{
			FACPChatMessage Message; Message.MessageId = FGuid(0x50455246, 0, 0, Index + 1);
			Message.Timestamp = Metadata.CreatedAt;
			Message.Role = Index % 2 ? EACPMessageRole::Assistant : EACPMessageRole::User;
			FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
			Block.Timestamp = Metadata.CreatedAt;
			Block.Text = Index == 999 ? InitialTail : Body;
			Message.ContentBlocks.Add(MoveTemp(Block)); Messages.Add(MoveTemp(Message));
		}
		if (!Store.UpsertSession(Metadata) || !Store.SaveMessages(Id, Messages)) return;
		Manager = TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe>(new FACPSessionManager(false), [](FACPSessionManager* Value) { delete Value; });
		Manager->bFixtureWithoutStorage = false; Manager->bOwnedStorageFixture = true;
		Manager->HistoryProducer = MakeUnique<FNeoStackHistoryProducer>([this](const FString& SessionId, int32 Index, FACPChatMessage& Out)
		{
			FScopeLock Lock(&Manager->SessionLock); const auto* Session = Manager->ActiveSessions.Find(SessionId);
			if (!Session || !Session->Messages.IsValidIndex(Index)) return false;
			Out = Session->Messages[Index]; return true;
		}, &Store);
		FString Error;
		if (!Manager->ResumeSessionFromStore(Id, Store, &Error)) return;
		Manager->SetSessionLoadingHistory(Id, false);
		auto& Session = Manager->ActiveSessions.FindChecked(Id);
		Session.CurrentStreamingMessageIndex = 999; Session.Messages[999].bIsStreaming = true;
		Session.Messages[999].ContentBlocks[0].bIsStreaming = true;
		Manager->QueueMessageChange(Id, 999); Manager->FlushMessageChanges();
		bReady = true;
	}
	~FNativePersistencePerformanceFixture()
	{
		if (Manager) Manager->ShutdownPersistence();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		Manager.Reset(); Store.Shutdown();
		// Leave the measured CSV, remove only this fixture's database files.
		for (const TCHAR* Suffix : {TEXT(""), TEXT("-wal"), TEXT("-shm")})
			IFileManager::Get().Delete(*(Root / (FString(TEXT("history.sqlite")) + Suffix)), false, true);
	}
	FNeoStackChatStore Store;
	TSharedPtr<FACPSessionManager, ESPMode::ThreadSafe> Manager;
	FString Root, Journal, InitialTail;
	const FString Id = TEXT("owned-native-persistence-performance");
	int32 Synchronous = -1;
	bool bReady = false;
};

namespace
{
// All callbacks run on the game thread. No allocations after capture starts.
struct FPerfTimelineEntry
{
	const TCHAR* Kind = TEXT("");
	uint64 Frame = 0;
	int32 Phase = 0;
	double Start = 0, End = 0;
};
struct FPerfTimeline
{
	static constexpr int32 Capacity = 32768;
	TArray<FPerfTimelineEntry> Entries;
	uint64 Frame = 0;
	int32 Phase = 0, OpenFrame = INDEX_NONE;
	bool bOverflow = false;
	FPerfTimeline() { Entries.Reserve(Capacity); }
	int32 Add(const TCHAR* Kind, double Start, double End = 0)
	{
		if (Phase != 1 && Phase != 2) return INDEX_NONE;
		if (Entries.Num() == Capacity) { bOverflow = true; return INDEX_NONE; }
		return Entries.Add({Kind, Frame, Phase, Start, End});
	}
};
struct FPersistencePerfSample
{
	bool bStreaming = false, bInput = false;
	int32 Sequence = 0;
	double Scheduled = 0, Delivered = 0, CpuMs = 0, PaintMs = -1;
	uint64 DeliveryFrame = 0, PaintFrame = 0;
};
class SPersistencePaintObserver final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPersistencePaintObserver) {} SLATE_DEFAULT_SLOT(FArguments, Content) SLATE_END_ARGS()
	void Construct(const FArguments& Args) { ChildSlot[Args._Content.Widget]; }
	TWeakPtr<SMultiLineEditableText> Composer;
	TArray<FPersistencePerfSample>* Samples = nullptr;
	FPerfTimeline* Timeline = nullptr;
	FString Draft;
	bool bCapture = false;
	mutable bool bForegroundLost = false;
	void Stop() { Samples = nullptr; Timeline = nullptr; Composer.Reset(); }
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Culling,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool Enabled) const override
	{
		const double PaintStart = FPlatformTime::Seconds();
		const int32 Result = SCompoundWidget::OnPaint(Args, Geometry, Culling, Elements, Layer, Style, Enabled);
		const double PaintEnd = FPlatformTime::Seconds();
		if (Timeline) Timeline->Add(TEXT("widget_paint"), PaintStart, PaintEnd);
		const auto Text = Composer.Pin();
		if (bCapture && (!FPlatformApplicationMisc::IsThisApplicationForeground() || !GEditor
			|| GEditor->ShouldThrottleCPUUsage() || !Text || !Text->HasKeyboardFocus())) bForegroundLost = true;
		if (Samples && Text && Text->GetText().ToString() == Draft)
		{
			const double Now = FPlatformTime::Seconds();
			for (auto& Sample : *Samples)
				if (Sample.bInput && Sample.PaintMs < 0)
				{
					Sample.PaintMs = (Now - Sample.Delivered) * 1000.0;
					Sample.PaintFrame = Timeline ? Timeline->Frame : 0;
				}
		}
		return Result;
	}
};
void Distribution(FAutomationTestBase& Test, const TCHAR* Name, TArray<double> Values)
{
	if (Values.IsEmpty()) { Test.AddError(FString::Printf(TEXT("Missing measurement samples: %s"), Name)); return; }
	Values.Sort(); double Sum = 0; for (double Value : Values) Sum += Value;
	Test.AddInfo(FString::Printf(TEXT("PersistencePerf %s: n=%d mean_ms=%.3f p95_ms=%.3f max_ms=%.3f"),
		Name, Values.Num(), Sum / Values.Num(), Values[FMath::CeilToInt(Values.Num() * .95) - 1], Values.Last()));
}
class FNativePersistencePerformanceCommand final : public IAutomationLatentCommand
{
public:
	explicit FNativePersistencePerformanceCommand(FAutomationTestBase* InTest) : Test(InTest)
	{
		using namespace NeoStackNativeChat;
		Fixture = MakeUnique<FNativePersistencePerformanceFixture>();
		if (!Fixture->bReady) { Test->AddError(TEXT("Owned real SQLite fixture failed initialization")); return; }
		PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		FNativeMatchedPreviewContext Context; Context.Manager = Fixture->Manager; Context.SessionId = Fixture->Id;
		Preview = CreateMatchedPreview(Context);
		Observer = SNew(SPersistencePaintObserver)[Preview.ToSharedRef()];
		Window = SNew(SWindow).Title(FText::FromString(TEXT("Native persistence performance — keep foreground"))).ClientSize(FVector2D(920, 700))[Observer.ToSharedRef()];
		FSlateApplication::Get().AddWindow(Window.ToSharedRef());
		Window->Resize(FVector2D(920, 700) * Window->GetDPIScaleFactor());
		Samples.Reserve(120);
		Observer->Timeline = &Timeline;
		BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddLambda([this]
		{
			++Timeline.Frame;
			Timeline.OpenFrame = Timeline.Add(TEXT("game_frame"), FPlatformTime::Seconds());
		});
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddLambda([this]
		{
			if (Timeline.OpenFrame != INDEX_NONE)
				Timeline.Entries[Timeline.OpenFrame].End = FPlatformTime::Seconds();
			Timeline.OpenFrame = INDEX_NONE;
		});
	}
	~FNativePersistencePerformanceCommand() { Cleanup(); }
	bool Update() override
	{
		using namespace NeoStackNativeChat;
		const double Now = FPlatformTime::Seconds();
		Timeline.Add(TEXT("automation_update"), Now, Now);
		if (!Fixture || !Fixture->bReady) { Cleanup(); return true; }
		if (Now - Started > 120) { Test->AddError(TEXT("Finite performance deadline exceeded; no background result accepted")); Cleanup(); return true; }
		if (!Composer)
		{
			if (!IsMatchedPreviewSettled(Preview.ToSharedRef())) return false;
			Composer = StaticCastSharedRef<SMultiLineEditableText>(GetMatchedComposer(Preview.ToSharedRef()));
			Observer->Composer = Composer; Observer->Samples = &Samples;
			FSlateApplication::Get().SetKeyboardFocus(Composer);
		}
		const bool Foreground = FPlatformApplicationMisc::IsThisApplicationForeground();
		const bool Throttled = !GEditor || GEditor->ShouldThrottleCPUUsage();
		const bool OwnedFocus = FSlateApplication::Get().GetActiveTopLevelWindow() == Window && Composer->HasKeyboardFocus();
		if (Phase == 0)
		{
			if (!Foreground || Throttled || !OwnedFocus) { ReadySince = 0; return false; }
			if (ReadySince == 0) ReadySince = Now;
			// Let foreground activation and controller release settle outside capture.
			if (Now - ReadySince < 5.0) return false;
			Phase = 1; PhaseStarted = Now; Observer->bCapture = true;
			Timeline.Phase = Phase;
			Timeline.Add(TEXT("automation_update"), Now, Now);
			Test->AddInfo(FString::Printf(TEXT("PersistencePerf admission: foreground=1 throttle=0 renderer=%s vendor=%x journal=%s synchronous=%d logical=%.0fx%.0f dpi=%.3f application_scale=%.3f"),
				*GRHIAdapterName, GRHIVendorId, *Fixture->Journal, Fixture->Synchronous,
				Preview->GetCachedGeometry().GetLocalSize().X, Preview->GetCachedGeometry().GetLocalSize().Y,
				Window->GetDPIScaleFactor(), FSlateApplication::Get().GetApplicationScale()));
		}
		if (!Foreground || Throttled || !OwnedFocus || Observer->bForegroundLost)
		{ Test->AddError(TEXT("Foreground/focus lost or editor throttled during capture; measurements rejected")); Cleanup(); return true; }
		if (Phase == 1 || Phase == 2)
		{
			// Fixed deadlines never move when a tick is late. Catch-up is bounded,
			// every event is retained and lateness is exported rather than hidden.
			for (int32 Budget = 0; Budget < 8 && InputInPhase < 20 && Now >= PhaseStarted + InputInPhase * .2; ++Budget)
			{
				FPersistencePerfSample Sample; Sample.bInput = true; Sample.bStreaming = Phase == 2;
				Sample.Sequence = InputInPhase; Sample.Scheduled = PhaseStarted + InputInPhase * .2;
				const TCHAR Character = static_cast<TCHAR>(TEXT('a') + Draft.Len() % 26); Draft.AppendChar(Character);
				Observer->Draft = Draft; Sample.Delivered = FPlatformTime::Seconds();
				Sample.DeliveryFrame = Timeline.Frame;
				const bool Handled = FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Character, FModifierKeysState(), 0, false));
				Sample.CpuMs = (FPlatformTime::Seconds() - Sample.Delivered) * 1000.0;
				Samples.Add(Sample); ++InputInPhase; Observer->Invalidate(EInvalidateWidgetReason::Paint);
				if (!Handled || Composer->GetText().ToString() != Draft)
				{ Test->AddError(TEXT("Actual composer lost scheduled input")); Cleanup(); return true; }
			}
			for (int32 Budget = 0; Phase == 2 && Budget < 8 && Appends < 80 && Now >= PhaseStarted + Appends * .05; ++Budget)
			{
				FPersistencePerfSample Sample; Sample.bStreaming = true; Sample.Sequence = Appends;
				Sample.Scheduled = PhaseStarted + Appends * .05; Sample.Delivered = FPlatformTime::Seconds();
				Sample.DeliveryFrame = Timeline.Frame;
				Fixture->Manager->AppendStreamingText(Fixture->Id, 999, EACPContentBlockType::Text, Chunk);
				Sample.CpuMs = (FPlatformTime::Seconds() - Sample.Delivered) * 1000.0;
				Samples.Add(Sample); ++Appends;
			}
			const bool Painted = !Samples.ContainsByPredicate([](const auto& S) { return S.bInput && S.PaintMs < 0; });
			if (InputInPhase == 20 && Painted && Now >= PhaseStarted + 4.0 && (Phase == 1 || Appends == 80))
			{
				if (Phase == 1) { Phase = 2; InputInPhase = 0; PhaseStarted = Now; SetMatchedPreviewStreaming(Preview.ToSharedRef(), true); }
				else { Phase = 3; Observer->bCapture = false; Fixture->Manager->FinishMessage(Fixture->Id, 999); SetMatchedPreviewStreaming(Preview.ToSharedRef(), false); }
				Timeline.Phase = Phase;
			}
			return false;
		}
		if (Phase == 3)
		{
			if (!IsMatchedPreviewSettled(Preview.ToSharedRef())) return false;
			const auto View = InspectMatchedPreview(Preview.ToSharedRef()); // full oracle outside capture
			FString Expected = Fixture->InitialTail; for (int32 I = 0; I < 80; ++I) Expected += Chunk;
			if (!Test->TestTrue(TEXT("Final rendered source and unsent draft remain exact"), View.bSettled && View.Draft == Draft
				&& View.Messages.Num() > 0 && View.Messages.Last().Parts.Num() == 1 && View.Messages.Last().Parts[0].Source == Expected))
			{ Cleanup(); return true; }
			FString Error; Close = MakeShared<FCloseResult>();
			if (!Fixture->Manager->RequestCloseSession(Fixture->Id, [Result = Close](bool Saved, const FString& Failure)
			{ Result->bDone = true; Result->bSaved = Saved; Result->Error = Failure; }, Error))
			{ Test->AddError(Error); Cleanup(); return true; }
			Phase = 4; return false;
		}
		if (!Close->bDone) return false;
		if (!Test->TestTrue(TEXT("Final checkpoint durably closes owned session"), Close->bSaved)) { Test->AddError(Close->Error); Cleanup(); return true; }
		TArray<FACPChatMessage> Saved;
		const bool Loaded = Fixture->Store.LoadMessages(Fixture->Id, Saved);
		FString Expected = Fixture->InitialTail; for (int32 I = 0; I < 80; ++I) Expected += Chunk;
		Test->TestTrue(TEXT("Real SQLite reload keeps all 1000 messages and exact settled streamed tail"), Loaded && Saved.Num() == 1000
			&& Saved.Last().ContentBlocks.Num() == 1 && Saved.Last().ContentBlocks[0].Text == Expected && !Saved.Last().bIsStreaming);
		Report(); Cleanup(); return true;
	}
private:
	struct FCloseResult { bool bDone = false, bSaved = false; FString Error; };
	void Report()
	{
		TArray<double> IdleCpu, IdlePaint, IdleLate, StreamCpu, StreamPaint, StreamLate, AppendCpu, AppendLate;
		FString Csv = TEXT("phase,kind,sequence,scheduled_s,delivered_s,lateness_ms,cpu_ms,slate_cpu_paint_ms,delivery_frame,paint_frame\n");
		for (const auto& S : Samples)
		{
			const double Late = (S.Delivered - S.Scheduled) * 1000.0;
			if (S.bInput) { (S.bStreaming ? StreamCpu : IdleCpu).Add(S.CpuMs); (S.bStreaming ? StreamPaint : IdlePaint).Add(S.PaintMs); (S.bStreaming ? StreamLate : IdleLate).Add(Late); }
			else { AppendCpu.Add(S.CpuMs); AppendLate.Add(Late); }
			Csv += FString::Printf(TEXT("%s,%s,%d,%.6f,%.6f,%.3f,%.3f,%.3f,%llu,%llu\n"), S.bStreaming ? TEXT("stream") : TEXT("idle"), S.bInput ? TEXT("input") : TEXT("append"),
				S.Sequence, S.Scheduled - Started, S.Delivered - Started, Late, S.CpuMs, S.PaintMs, S.DeliveryFrame, S.PaintFrame);
		}
		Distribution(*Test, TEXT("idle_input_cpu"), IdleCpu); Distribution(*Test, TEXT("idle_input_to_cpu_paint"), IdlePaint); Distribution(*Test, TEXT("idle_input_lateness"), IdleLate);
		Distribution(*Test, TEXT("stream_input_cpu"), StreamCpu); Distribution(*Test, TEXT("stream_input_to_cpu_paint"), StreamPaint); Distribution(*Test, TEXT("stream_input_lateness"), StreamLate);
		Distribution(*Test, TEXT("append_cpu"), AppendCpu); Distribution(*Test, TEXT("append_lateness"), AppendLate);
		Test->TestEqual(TEXT("All scheduled events delivered"), Samples.Num(), 120);
		Test->TestFalse(TEXT("Bounded timeline did not overflow"), Timeline.bOverflow);
		Test->TestTrue(TEXT("Every input has ordered delivery/paint frame evidence"), !Samples.ContainsByPredicate([](const auto& S)
		{ return S.bInput && (S.DeliveryFrame == 0 || S.PaintFrame < S.DeliveryFrame); }));
		FString TimelineCsv = TEXT("phase,kind,frame,start_s,end_s\n");
		for (const auto& Entry : Timeline.Entries)
			TimelineCsv += FString::Printf(TEXT("%s,%s,%llu,%.6f,%.6f\n"), Entry.Phase == 1 ? TEXT("idle") : TEXT("stream"),
				Entry.Kind, Entry.Frame, Entry.Start - Started, Entry.End > 0 ? Entry.End - Started : -1.0);
		for (int32 CapturePhase : {1, 2})
		{
			TArray<double> FrameIntervals, FrameSpans, PaintSpans, UpdateIntervals;
			double PreviousFrame = 0, PreviousUpdate = 0;
			for (const auto& Entry : Timeline.Entries)
			{
				if (Entry.Phase != CapturePhase) continue;
				if (FCString::Strcmp(Entry.Kind, TEXT("game_frame")) == 0)
				{
					if (PreviousFrame > 0) FrameIntervals.Add((Entry.Start - PreviousFrame) * 1000.0);
					PreviousFrame = Entry.Start;
					if (Entry.End >= Entry.Start) FrameSpans.Add((Entry.End - Entry.Start) * 1000.0);
				}
				else if (FCString::Strcmp(Entry.Kind, TEXT("widget_paint")) == 0) PaintSpans.Add((Entry.End - Entry.Start) * 1000.0);
				else
				{
					if (PreviousUpdate > 0) UpdateIntervals.Add((Entry.Start - PreviousUpdate) * 1000.0);
					PreviousUpdate = Entry.Start;
				}
			}
			const FString Prefix = CapturePhase == 1 ? TEXT("idle_") : TEXT("stream_");
			Distribution(*Test, *(Prefix + TEXT("frame_interval")), MoveTemp(FrameIntervals));
			Distribution(*Test, *(Prefix + TEXT("frame_delegate_span")), MoveTemp(FrameSpans));
			Distribution(*Test, *(Prefix + TEXT("widget_paint_span")), MoveTemp(PaintSpans));
			Distribution(*Test, *(Prefix + TEXT("automation_update_interval")), MoveTemp(UpdateIntervals));
		}
		Test->TestTrue(TEXT("Write bounded frame/paint/update timeline"), FFileHelper::SaveStringToFile(TimelineCsv, *(Fixture->Root / TEXT("timeline.csv"))));
		const FString Path = Fixture->Root / TEXT("samples.csv");
		Test->TestTrue(TEXT("Write exact per-event measurement evidence"), FFileHelper::SaveStringToFile(Csv, *Path));
		Test->AddInfo(FString::Printf(TEXT("PersistencePerf warm-loaded-history-v1: file-backed SQLite;1000 messages;262144-TCHAR tail;80 appends;40 inputs; CSV=%s. Seed/load/close/reload excluded from capture. Normal250ms producer timer included. Synthetic Slate input-to-CPU-paint, not GPU presentation; append paint latency not inferred. Idle phase first; no cross-hardware or speedup claim."), *Path));
	}
	void Cleanup()
	{
		using namespace NeoStackNativeChat;
		if (bCleaned) return; bCleaned = true;
		FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		if (Observer) Observer->Stop();
		if (Preview) StopMatchedPreview(Preview.ToSharedRef());
		Composer.Reset();
		if (Window && FSlateApplication::IsInitialized())
		{
			Window->SetContent(SNullWidget::NullWidget); FSlateApplication::Get().RequestDestroyWindow(Window.ToSharedRef());
			if (const auto Focus = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Focus);
		}
		Preview.Reset(); Observer.Reset(); Window.Reset();
		if (Fixture && Fixture->Manager)
		{
			const bool Drained = Fixture->Manager->ShutdownPersistence();
			Test->TestTrue(TEXT("Owned producer sealed and drained before store teardown"), Drained);
			Test->AddInfo(FString::Printf(TEXT("PersistencePerf teardown: producer_drained=%d; database=%s/history.sqlite; only owned database files removed, CSV retained."), Drained, *Fixture->Root));
		}
		Fixture.Reset();
	}
	FAutomationTestBase* Test;
	TUniquePtr<FNativePersistencePerformanceFixture> Fixture;
	TSharedPtr<SWidget> Preview;
	TSharedPtr<SPersistencePaintObserver> Observer;
	TSharedPtr<SWindow> Window;
	TSharedPtr<SMultiLineEditableText> Composer;
	TWeakPtr<SWidget> PreviousFocus;
	TSharedPtr<FCloseResult> Close;
	TArray<FPersistencePerfSample> Samples;
	FPerfTimeline Timeline;
	FDelegateHandle BeginFrameHandle, EndFrameHandle;
	FString Draft;
	const FString Chunk = TEXT(" scheduled stream chunk");
	double Started = FPlatformTime::Seconds(), ReadySince = 0, PhaseStarted = 0;
	int32 Phase = 0, InputInPhase = 0, Appends = 0;
	bool bCleaned = false;
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNativePersistenceRenderingBenchmark, "NeoStack.Diagnostics.NativeChat.PersistenceRenderingBenchmark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FNativePersistenceRenderingBenchmark::RunTest(const FString&)
{
	if (!FParse::Param(FCommandLine::Get(), TEXT("NSAINativePersistencePerf")))
	{ AddError(TEXT("Explicit benchmark admission requires -NSAINativePersistencePerf and foreground ownership.")); return false; }
	if (!NeoStackNativeChat::RequireNativeChatRendering(*this)) return false;
	ADD_LATENT_AUTOMATION_COMMAND(FNativePersistencePerformanceCommand(this));
	return true;
}
#endif
