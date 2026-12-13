// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatPreview.h"
#include "NeoStackUrl.h"
#include "Interfaces/IMainFrameModule.h"
#include "Widgets/Text/SlateEditableTextLayout.h"
#include "NativeChat/NativeChatDesign.h"
#include "AgentRuntime/ManagedAgentReadiness.h"
#include "NativeChat/NativeChatWorkspace.h"
#include "NativeChat/NativeChatStudio.h"
#include "NativeChat/NativeChatTerminal.h"
#include "NativeChat/NativeChatMatchedPreview.h"
#include "NativeChat/NativeChatWheelGeometry.h"
#include "NativeChat/NativeChatWheelScroll.h"
#include "NativeChat/NativeChatOptions.h"
#include "NativeChat/NativeChatOptionPicker.h"
#include "NativeChat/NativeChatDocument.h"
#include "NativeChat/NativeChatForms.h"
#include "NativeChat/NativeChatStyle.h"
#include "NativeChat/NativeChatLoadedSearch.h"
#include "NativeChat/NativeChatTranscriptHit.h"
#include "NativeChat/NativeChatHistorySearch.h"
#include "NativeChat/NativeChatPresentation.h"
#include "NativeChat/NativeChatMarkdown.h"
#include "NativeChat/NativeChatRows.h"
#include "NativeChat/NativeChatSelection.h"
#include "NativeChat/NativeChatStatus.h"
#include "NativeChat/NativeChatSettings.h"
#include "NativeChat/NativePluginSettings.h"
#include "NativeChat/NativeChatSetupIntent.h"
#include "NativeChat/NativeChatAgentChoice.h"
#include "AgentRuntime/RegistryAgentSetup.h"
#include "ACPSettings.h"
#include "ACPRegistryClient.h"
#include "NativeChat/NativeChatFirstUse.h"
#include "NativeChat/NativeChatOnboardingPersistence.h"
#include "NativeChat/NativeChatAgentAuthSettings.h"
#include "NativeChat/NativeChatSessionActions.h"
#include "NativeChat/NativeChatPreferencesSettings.h"
#include "NativeChat/NativeChatPreferenceWrites.h"
#include "NativeChat/NativeChatUsage.h"
#include "NativeChat/NativeChatUsagePill.h"
#include "NativeChat/NativeChatSignals.h"
#include "NativeChat/NativeChatLicenceChip.h"
#include "NativeChat/NativeChatRemoteStatus.h"
#include "NativeChat/NativeChatRuntimeInstall.h"
#include "NativeChat/NativeChatSourceControl.h"
#include "NativeChat/NativeChatPlanGoal.h"
#include "NativeChat/NativeChatSignInCard.h"
#include "NeoStackAIModule.h"
#include "NativeChat/NativeChatFilePreview.h"
#include "NativeChat/NativeChatToolDetail.h"
#include "NativeChat/NativeChatToolNavigation.h"
#include "NativeChat/NativeChatToolActions.h"
#include "NativeChat/NativeChatStaging.h"
#include "NativeChat/NativeChatWindowPlan.h"
#include "NativeChat/NativeChatStreamDrip.h"
#include "NativeChat/NativeChatSnapshot.h"
#include "NativeChat/NativeChatStoredSources.h"
#include "NativeChat/NativeChatImagePreview.h"
#include "NativeChat/NativeChatPreviewWindow.h"
#include "NativeChat/NativeChatSmoke.h"
#include "ACPSessionManager.h"
#include "ACPAgentManager.h"
#include "ACPAttachmentManager.h"
#include "ACPClipboardImageReader.h"
#include "NativeChat/NativeChatComposerInteractions.h"
#include "NativeChat/NativeChatContextPicker.h"
#include "NativeChat/NativeChatAttachmentIngress.h"
#include "NativeChat/NativeChatAssetReferenceIngress.h"
#include "NativeChat/NativeChatPromptRecall.h"
#include "AgentRuntime/RuntimeHostSessionBridge.h"
#include "AgentRuntime/AgentRuntimeService.h"
#include "AgentService.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "AssetRegistry/AssetData.h"
#include "DesktopPlatformModule.h"
#include "IDesktopPlatform.h"
#include "Misc/Paths.h"
#include "Misc/ConfigCacheIni.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Chat/ChatModelRegistry.h"
#include "Chat/ChatStore.h"
#include "Chat/ChatSessionManager.h"
#include "NativeChat/NativeChatBackgroundJobs.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/IConsoleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "ToolMenus.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWindow.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Views/SListView.h"

#define LOCTEXT_NAMESPACE "NeoStackNativeChat"

namespace NeoStackNativeChat
{
static const FName TabName(TEXT("NeoStackNativeChat"));
static TAutoConsoleVariable<int32> CVarStreamDrip(TEXT("NeoStack.NativeChat.StreamDrip"), 1,
	TEXT("Reveal streamed answer text at a bounded rate. 0 publishes every chunk immediately."));
static TAutoConsoleVariable<int32> CVarSnapshotTimings(TEXT("NeoStack.NativeChat.SnapshotTimings"), 0,
	TEXT("Measure live transcript snapshot lock wait/held and worker acquisition/preparation. Opt-in; excludes rendering."));

FString FormatChatMessage(const FACPChatMessage& Message)
{
	FString Result;
	bool bTruncated = false;
	auto Append = [&](const FString& Value)
	{
		const int32 Remaining = MaxPreviewCharacters - Result.Len();
		Result.Append(Value.Left(FMath::Max(0, Remaining)));
		bTruncated |= Value.Len() > Remaining;
	};
	for (const FACPContentBlock& Block : Message.ContentBlocks)
	{
		if (Result.Len() >= MaxPreviewCharacters) { bTruncated = true; break; }
		if (!Result.IsEmpty()) Append(TEXT("\n\n"));
		switch (Block.Type)
		{
		case EACPContentBlockType::Thought: Append(TEXT("Thinking\n")); Append(Block.Text); break;
		case EACPContentBlockType::ToolCall:
			Append(TEXT("Tool: ")); Append(Block.ToolName); Append(TEXT("\n")); Append(Block.ToolArguments); break;
		case EACPContentBlockType::ToolResult:
			Append(Block.bToolSuccess ? TEXT("Tool result\n") : TEXT("Tool failed\n"));
			Append(Block.ToolResultContent);
			if (!Block.ToolResultImages.IsEmpty()) Append(TEXT("\n[Images available in Agent Chat]"));
			break;
		case EACPContentBlockType::Image: Append(TEXT("[Recorded image: use Images to preview; missing data is unavailable]")); break;
		case EACPContentBlockType::Error: Append(TEXT("Error: ")); Append(Block.Text); break;
		default: Append(Block.Text); break;
		}
	}
	if (bTruncated) Result += TEXT("\n\n[Preview truncated. Open Agent Chat for the full content.]");
	return Result;
}

using FRow = FTranscriptBlock;
struct FSessionItem
{
	FString Id, Title, Agent, Model;
	FText DisplayTitle, Tooltip, StateLabel, Source;
	ENativeSessionSignal Signal = ENativeSessionSignal::None;
	FDateTime UpdatedAt;
	int32 MessageCount = 0;
};
struct FHistoryQueryResult { uint64 Generation=0; bool bSuccess=false,bHasMore=false; int32 Offset=0; TArray<FNeoStackStoredSession> Sessions; };
struct FHistoryPageResult { uint64 Generation=0; FString SessionId; bool bSuccess=false,bPrepend=false; FStoredTranscriptPage Page; };
// "Sent" only locks the buttons while a confirmation can still be expected; a
// lost or refused answer must never leave a prompt nobody can answer.
struct FPermissionDecisionState
{
	bool bSubmitted=false; double SentAt=0; FText Status;
	bool IsLocked() const { return bSubmitted && FPlatformTime::Seconds()-SentAt < SNativeChatForm::UnconfirmedSeconds; }
};
struct FPendingPermission { FString SessionId; FString Agent; FACPPermissionRequest Request; TSharedPtr<SWidget> Form; TSharedPtr<FPermissionDecisionState> Decision; };
struct FPendingForm { FString SessionId, Id; TSharedPtr<SWidget> Widget; };

class SNativeTranscript : public SListView<TSharedPtr<FRow>>
{
public:
	void Construct(const FArguments& Args)
	{
		SListView<TSharedPtr<FRow>>::Construct(Args);
		ScrollBar->SetOnUserScrolled(FOnUserScrolled::CreateSPLambda(this, [this](float Offset)
		{
			TGuardValue<bool> Guard(bHandlingScrollInput, true);
			// The normalized scrollbar input is float; retain the item-space
			// multiplication in double, matching the base route's clamping.
			SetNativeScrollOffset(FMath::Clamp(double(Offset), 0.0, 1.0) * GetNumItemsBeingObserved());
		}));
	}
	// UE's public Set/GetScrollOffset narrow item offsets to float despite its
	// double internal state. Native wheel and anchor paths must keep the fraction
	// at large absolute row indices. Preserve the base setter's notification and
	// normal layout request; do not write CurrentScrollOffset for ordinary input.
	double GetNativeScrollOffset() const { return DesiredScrollOffset; }
	void SetNativeScrollOffset(double Offset)
	{
		if (!FMath::IsFinite(Offset)) return;
		const double Validated = FMath::Max(0.0, Offset);
		if (DesiredScrollOffset == Validated) return;
		DesiredScrollOffset = Validated;
		OnTableViewScrolled.ExecuteIfBound(DesiredScrollOffset);
		RequestLayoutRefresh();
	}
	void NotifyDisplayedGeometryChanged()
	{
		WheelTailOffset.Reset();
		RequestLayoutRefresh();
	}
#if WITH_DEV_AUTOMATION_TESTS
	void RequestWheelLayoutForTest() { RequestLayoutRefresh(); }
#endif
	void SetWheelLayoutStamp(FNativeWheelLayoutStampGetter InGetter)
	{
		WheelLayoutStamp = MoveTemp(InGetter);
		WheelTailOffset.Reset();
	}
	virtual void RequestListRefresh() override
	{
		WheelTailOffset.Reset();
		SListView<TSharedPtr<FRow>>::RequestListRefresh();
	}
	virtual void Tick(const FGeometry& Geometry, double Now, float Delta) override
	{
		if (!HasCurrentWheelTail(Geometry)) WheelTailOffset.Reset();
		TGuardValue<bool> TickGuard(bInNativeTick, true);
		bRegeneratedForWheel = false;
		SListView<TSharedPtr<FRow>>::Tick(Geometry, Now, Delta);
		if (bRegeneratedForWheel)
		{
			RestoreExactBackfill(Geometry);
			CaptureWheelTail(Geometry);
		}
	}
	bool HasCurrentWheelTail(const FGeometry& Geometry) const
	{
		const auto Items = GetItems();
		return WheelTailOffset.IsSet() && WheelLayoutStamp.IsBound()
			&& WheelLayoutStamp.Execute() == WheelTailStamp
			&& Items.Num() == WheelTailCount && Items.GetData() == WheelTailSource
			&& !Items.IsEmpty() && WheelTailLast.Pin() == Items.Last()
			&& Geometry.GetLocalSize().Equals(WheelTailListSize, 0.01f)
			&& FMath::IsNearlyEqual(double(Geometry.GetAccumulatedLayoutTransform().GetScale()), WheelTailScale, 0.0001);
	}
	bool IsScrollInput() const
	{
		return bHandlingScrollInput || IsUserScrolling() || InertialScrollManager.GetScrollVelocity() != 0.0f;
	}
	virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		TGuardValue<bool> Guard(bHandlingScrollInput, true);
		TGuardValue<bool> PixelGuard(bHandlingPixelScrollInput, true);
		return SListView<TSharedPtr<FRow>>::OnMouseWheel(Geometry, Event);
	}
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		TGuardValue<bool> Guard(bHandlingScrollInput, true);
		const FKey Key = Event.GetKey();
		if (Orientation == Orient_Vertical && GetNumItemsBeingObserved() > 0
			&& !Event.IsAltDown() && !Event.IsControlDown() && !Event.IsCommandDown() && !Event.IsShiftDown())
		{
			if (Key == EKeys::Home || Key == EKeys::End)
			{
				CancelScrollIntoView(); EndInertialScrolling();
				if (Key == EKeys::Home) SetNativeScrollOffset(0.0);
				else ScrollToTail();
				return FReply::Handled();
			}
			const double Height = Geometry.GetLocalSize().Y;
			if ((Key == EKeys::PageUp || Key == EKeys::PageDown) && FMath::IsFinite(Height) && Height > 0.0)
			{
				// SListView pages from its selected item, not the reader's offset.
				// This transcript has no selected rows. Page through actual pixels,
				// including within an oversized row, and keep a little reading context.
				CancelScrollIntoView(); EndInertialScrolling();
				TGuardValue<bool> PixelGuard(bHandlingPixelScrollInput, true);
				const float Distance = float(FMath::Max(1.0, Height * 0.9));
				ScrollBy(Geometry, Key == EKeys::PageUp ? -Distance : Distance, EAllowOverscroll::No);
				return FReply::Handled();
			}
		}
		return SListView<TSharedPtr<FRow>>::OnKeyDown(Geometry, Event);
	}
	int32 VisibleCount() const { return GetConstructedTableItems()->Num(); }
#if WITH_DEV_AUTOMATION_TESTS
	bool WasAtEndForWheelGeometry() const { return bWasAtEndOfList; }
	void ReadMatchedMarkers(FMatchedWheelObservation& Out) const
	{
		const auto& Geometry = GetCachedGeometry();
		Out.ViewportPosition = Geometry.GetAbsolutePosition(); Out.ViewportSize = Geometry.GetAbsoluteSize();
		Out.Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
		if (IsPendingRefresh()) return;
		const FChildren* Children = GetConstructedTableItems();
		const auto Items = GetItems();
		if (!Children || Children->Num() == 0 || Items.IsEmpty()) return;
		if (Children->Num() > MatchedWheelMaxMarkers) { Out.bCapacityExceeded = true; return; }
		for (int32 I = 0; I < Children->Num(); ++I)
		{
			const auto Child = Children->GetChildAt(I);
			// GenerateRow exclusively creates this exact type for native rows.
			const auto Table = StaticCastSharedRef<const STableRow<TSharedPtr<FRow>>>(Child);
			const auto* Item = ItemFromWidget(&Table.Get());
			if (!Item || !*Item) return;
			const auto Associated = WidgetGenerator.GetWidgetForItem(*Item);
			if (!Associated || &Associated->AsWidget().Get() != &Child.Get()) return;
			auto& Marker = Out.Markers[Out.MarkerCount++];
			Marker.Id = (*Item)->Id; Marker.Revision = (*Item)->TextRevision;
			Marker.Position = Child->GetCachedGeometry().GetAbsolutePosition(); Marker.Size = Child->GetCachedGeometry().GetAbsoluteSize();
			Marker.bTail = Marker.Id.MessageId == Items.Last()->Id.MessageId;
			if (*Item == Items[0]) Out.bAtTop = FMath::Abs(Marker.Position.Y - Out.ViewportPosition.Y) <= MatchedWheelGeometryTolerance;
			if (*Item == Items.Last())
			{
				Out.bTailAvailable = true; Out.TailAnchor = Marker.Position.Y + Marker.Size.Y;
				Out.bAtTail = Out.TailAnchor >= Out.ViewportPosition.Y && Out.TailAnchor <= Out.ViewportPosition.Y + Out.ViewportSize.Y + MatchedWheelGeometryTolerance;
				Out.bRangeEnd = FMath::Abs(Out.TailAnchor - Out.ViewportPosition.Y - Out.ViewportSize.Y) <= MatchedWheelGeometryTolerance;
			}
		}
		Out.bReady = true;
	}
	uint64 GenerationCountForWheelGeometry() const { return GeometryGenerationCount; }
	uint64 BackfillCorrectionsForWheelGeometry() const { return GeometryBackfillCorrections; }
#endif
	void ScrollToTail()
	{
		CancelScrollIntoView(); EndInertialScrolling();
		// The exact integer item count can expose the start of an oversized last
		// row. A position inside its final fraction makes SListView backfill to
		// the final pixel, including when one text block exceeds the viewport.
		SetNativeScrollOffset(FMath::Max(0.0, double(GetNumItemsBeingObserved()) - 0.001));
		RequestLayoutRefresh();
	}
protected:
	virtual FReGenerateResults ReGenerateItems(const FGeometry& Geometry) override
	{
		bRegeneratedForWheel = true;
		WheelTailPanelHeight = Geometry.GetLocalSize().Y;
		WheelGenerationStamp = WheelLayoutStamp.IsBound() ? WheelLayoutStamp.Execute() : FNativeWheelLayoutStamp();
		const auto Items = GetItems();
		GenerationSource = Items.GetData(); GenerationCount = Items.Num();
		GenerationLast = Items.IsEmpty() ? nullptr : Items.Last();
#if WITH_DEV_AUTOMATION_TESTS
		++GeometryGenerationCount;
#endif
		return SListView<TSharedPtr<FRow>>::ReGenerateItems(Geometry);
	}
	virtual float ScrollBy(const FGeometry& Geometry, float Distance, EAllowOverscroll InAllowOverscroll) override
	{
		if (!bHandlingPixelScrollInput || Orientation != Orient_Vertical || InAllowOverscroll != EAllowOverscroll::No)
			return SListView<TSharedPtr<FRow>>::ScrollBy(Geometry, Distance, InAllowOverscroll);
		if (!FMath::IsFinite(Distance) || Distance == 0.0f) return 0.0f;
		const double Previous = DesiredScrollOffset;
		// The last laid-out tail remains a valid upper bound during a same-frame
		// upward notch followed by a downward reversal. Its cached end flag must
		// not prevent returning to that tail before another layout tick.
		const TOptional<double> UpperBound = HasCurrentWheelTail(Geometry) ? WheelTailOffset
			: bWasAtEndOfList ? TOptional<double>(CurrentScrollOffset) : TOptional<double>();
		if (UpperBound.IsSet() && Distance > 0.0f && Previous >= UpperBound.GetValue()) return 0.0f;
		const auto Items = GetItems();
		const float Scale = Geometry.GetAccumulatedLayoutTransform().GetScale();
		const auto Mapped = MapNativeWheelDistance(Previous, Items.Num(), Distance, [this, Items, Scale](int32 Index)
		{
			const auto& Item = Items[Index];
			if (!Item) return 0.0;
			auto Widget = WidgetGenerator.GetWidgetForItem(Item);
			if (!Widget)
			{
				// Same on-demand measurement as SListView, with the correct row.
				Widget = GenerateNewWidget(Item);
				Widget->SetIndexInList(Index);
				WidgetGenerator.OnItemSeen(Item, Widget.ToSharedRef());
				Widget->AsWidget()->SlatePrepass(Scale);
			}
			return double(Widget->AsWidget()->GetDesiredSize().Y);
		});
		// A known viewport tail bounds each accepted event, including before
		// the next layout has updated the engine end flag.
		const double Target = UpperBound.IsSet() ? FMath::Min(Mapped.Offset, UpperBound.GetValue()) : Mapped.Offset;
		SetNativeScrollOffset(FMath::Clamp(Target, 0.0, double(Items.Num()) + 10.0));
		// Return actual movement; the base ScrollTo also reports zero for a
		// downward reversal while its previous-frame end flag is still set.
		return static_cast<float>(FMath::Abs(DesiredScrollOffset - Previous));
	}
	virtual float GetFirstLineScrollOffset() const override
	{
		// The base Tick installs this value on its private SListPanel.
		// Supply the precise generated fraction through the existing virtual hook;
		// no private engine header, const mutation, or second layout is needed.
		if (const auto Exact = ExactBackfillOffset())
			return float(Exact.GetValue() - FMath::FloorToDouble(Exact.GetValue()));
		return SListView<TSharedPtr<FRow>>::GetFirstLineScrollOffset();
	}
private:
	TOptional<double> ExactBackfillOffset() const
	{
		// UE5.8 STableViewBase::Tick narrows ReGenerateResults.NewScrollOffset
		// through its nonvirtual float setter. Only that current publication is
		// eligible; reentrant callbacks may already have requested another state.
		const auto Items = GetItems();
		const auto& Result = LastGenerateResults;
		if (!bInNativeTick || !bRegeneratedForWheel || !ItemsPanel || !ScrollBar || Orientation != Orient_Vertical
			|| !Result.bGeneratedPastLastItem || Items.IsEmpty()
			|| Result.ExactNumLinesOnScreen >= Items.Num()
			|| !FMath::IsFinite(Result.NewScrollOffset) || !FMath::IsFinite(Result.ExactNumLinesOnScreen)
			|| !FMath::IsFinite(Result.LengthOfGeneratedItems) || Result.LengthOfGeneratedItems <= 0.0
			|| !WheelLayoutStamp.IsBound() || !(WheelLayoutStamp.Execute() == WheelGenerationStamp)
			|| Items.GetData() != GenerationSource || Items.Num() != GenerationCount
			|| GenerationLast.Pin() != Items.Last()) return {};
		const double Exact = FMath::Max(0.0, Result.NewScrollOffset);
		const double Rounded = double(float(Exact));
		// A delegate can replace/scroll the list during the base Tick. Do not
		// overwrite its newer request or correct a result which was never rounded.
		if (Exact == Rounded || Exact >= Items.Num()
			|| DesiredScrollOffset != Rounded || CurrentScrollOffset != Rounded) return {};
		return Exact;
	}
	void RestoreExactBackfill(const FGeometry& Geometry)
	{
		if (IsPendingRefresh()) return; // Preserve a refresh still pending after base Tick.
		const auto Exact = ExactBackfillOffset();
		if (!Exact) return;
		// The base Tick already used our precise fraction for its panel. Restore
		// the matching double state before painting these same generated children.
		// Do not request another generation/prepass or change its refresh flags.
		DesiredScrollOffset = CurrentScrollOffset = Exact.GetValue();
		const auto& Result = LastGenerateResults;
		const int32 ItemCount = GetNumItemsBeingObserved();
		// Match the base Tick's scrollbar formulas; SetState's default false
		// prevents invoking OnUserScrolled. Fractional thumb precision remains a
		// scrollbar API limit, independent of the exact content position.
		const double Thumb = Result.ExactNumLinesOnScreen < 1.0
			? FMath::Min(double(Geometry.GetLocalSize().Y) / Result.LengthOfGeneratedItems / ItemCount, 1.0)
			: Result.ExactNumLinesOnScreen / ItemCount;
		ScrollBar->SetState(float(Exact.GetValue() / ItemCount), float(Thumb));
		bWasAtEndOfList = ScrollBar->DistanceFromBottom() < SMALL_NUMBER;
#if WITH_DEV_AUTOMATION_TESTS
		++GeometryBackfillCorrections;
#endif
		// Notify after all repaired state is coherent. The existing native
		// listener records the precise position; any reentrant request survives.
		OnTableViewScrolled.ExecuteIfBound(DesiredScrollOffset);
	}
	void CaptureWheelTail(const FGeometry& Geometry)
	{
		// GetConstructedTableItems is deliberately empty while refresh is pending
		// in UE. Read it only after base Tick completed the real generation pass.
		if (!HasCurrentWheelTail(Geometry)) WheelTailOffset.Reset();
		if (IsPendingRefresh() || !WheelLayoutStamp.IsBound() || !(WheelLayoutStamp.Execute() == WheelGenerationStamp)) return;
		const auto Items = GetItems();
		const FChildren* Children = GetConstructedTableItems();
		if (Items.IsEmpty() || !Children || Children->Num() == 0) return;
		int32 ChildIndex = Children->Num() - 1;
		const auto Candidate = FindNativeWheelTailOffset(Items.Num(), WheelTailPanelHeight, [this, Items, Children, &ChildIndex](int32 Index) -> TOptional<double>
		{
			if (ChildIndex < 0 || !Items[Index]) return {};
			const auto Row = WidgetGenerator.GetWidgetForItem(Items[Index]);
			if (!Row) return {};
			const auto Child = Children->GetChildAt(ChildIndex--);
			if (&Child.Get() != &Row->AsWidget().Get()) return {};
			// These are the exact existing children just prepassed by SListView.
			// Never generate a missing row, trigger another prepass, or scan source.
			return double(Child->GetDesiredSize().Y);
		});
		// Scrolling away does not invalidate a proven bound for unchanged data.
		if (!Candidate.IsSet()) return;
		WheelTailOffset = Candidate; WheelTailStamp = WheelGenerationStamp;
		WheelTailCount = Items.Num(); WheelTailSource = Items.GetData(); WheelTailLast = Items.Last();
		WheelTailListSize = Geometry.GetLocalSize();
		WheelTailScale = Geometry.GetAccumulatedLayoutTransform().GetScale();
	}
	FNativeWheelLayoutStampGetter WheelLayoutStamp;
	FNativeWheelLayoutStamp WheelTailStamp, WheelGenerationStamp;
	TOptional<double> WheelTailOffset;
	TWeakPtr<FRow> WheelTailLast;
	const TSharedPtr<FRow>* WheelTailSource = nullptr;
	const TSharedPtr<FRow>* GenerationSource = nullptr;
	TWeakPtr<FRow> GenerationLast;
	int32 GenerationCount = 0;
#if WITH_DEV_AUTOMATION_TESTS
	uint64 GeometryGenerationCount = 0, GeometryBackfillCorrections = 0;
#endif
	FVector2D WheelTailListSize = FVector2D::ZeroVector;
	double WheelTailPanelHeight = 0.0, WheelTailScale = 0.0;
	int32 WheelTailCount = 0;
	bool bRegeneratedForWheel = false, bInNativeTick = false;
	bool bHandlingScrollInput = false;
	bool bHandlingPixelScrollInput = false;
};

#if WITH_DEV_AUTOMATION_TESTS
// Uses the exact production list subclass. Fixed real Slate row geometries
// isolate pixel-to-item mapping from document preparation and Markdown reflow.
class SNativeWheelGeometryProbe final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeWheelGeometryProbe) {}
		SLATE_ARGUMENT(TArray<float>, Heights)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args)
	{
		check(Args._Heights.Num() >= 1 && Args._Heights.Num() <= 65536);
		Heights = Args._Heights;
		for (int32 Index = 0; Index < Heights.Num(); ++Index)
		{
			check(FMath::IsFinite(Heights[Index]) && Heights[Index] >= 16 && Heights[Index] <= 32768);
			auto Row = MakeShared<FRow>();
			Row->Id.MessageId = FGuid(0x57484545, 0x4C47454F, 0, Index + 1);
			Rows.Add(MoveTemp(Row));
		}
		ChildSlot
		[
			SAssignNew(List, SNativeTranscript).Tag("NativeChat.WheelGeometry.List")
				.ListViewStyle(&FNativeChatStyle::Get().TranscriptList)
				.ListItemsSource(&Rows).WheelScrollMultiplier(96.0f)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SNativeWheelGeometryProbe::GenerateRow)
		];
		GeometryMessage.Role = EACPMessageRole::Assistant; GeometryMessage.bIsStreaming = true;
		FACPContentBlock Part; Part.Type = EACPContentBlockType::Text; Part.Text = TEXT("Fixture source");
		GeometryMessage.ContentBlocks.Add(Part); GeometryDocument.UpdateMessage(GeometryMessage, GeometryMessageRevision);
		GeometryPresentation.Rebuild(GeometryDocument, {GeometryMessage.MessageId}, GeometryRows);
		List->SetWheelLayoutStamp(FNativeWheelLayoutStampGetter::CreateSPLambda(this, [this]
		{
			FNativeWheelLayoutStamp Result = GeometryStamp;
			Result.PresentationRevision = GeometryPresentation.GetGeometryRevision(); return Result;
		}));
	}
	void ChangeStampForTest(int32 Kind)
	{
		if (Kind == 0)
		{
			GeometryMessage.ContentBlocks[0].Text += TEXT("\nAn actual appended fixture line");
			GeometryDocument.UpdateMessage(GeometryMessage, ++GeometryMessageRevision);
			GeometryPresentation.Rebuild(GeometryDocument, {GeometryMessage.MessageId}, GeometryRows);
			Heights.Last() += 96.0f;
		}
		else if (Kind == 1)
		{
			GeometryPresentation.Toggle({GeometryMessage.MessageId, 0, -1});
			Heights.Last() += 96.0f;
		}
		else if (Kind == 2) GeometryStamp.WrapWidth += 1.0f;
		else if (Kind == 3) ++GeometryStamp.ReadingTextSize;
		else if (Kind == 4) Rows.Last() = MakeShared<FRow>(*Rows.Last());
		else if (Kind == 5) List->RequestListRefresh();
	}
	virtual ~SNativeWheelGeometryProbe()
	{
		ChildSlot[SNullWidget::NullWidget];
		List.Reset();
	}
	void Position(int32 RowIndex)
	{
		check(Rows.IsValidIndex(RowIndex));
		List->CancelScrollIntoView();
		List->EndInertialScrolling();
		List->SetScrollOffset(RowIndex);
		List->RequestListRefresh();
	}
	void PositionTail()
	{
		FirstTailPaint = {}; bCaptureTailPaint = true;
		TailRequestedGeneration = List->GenerationCountForWheelGeometry();
		List->ScrollToTail();
	}
	FNativeWheelGeometrySample ReadFirstTailPaint() const { return FirstTailPaint; }
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Clip,
		FSlateWindowElementList& Elements, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override
	{
		const int32 Result = SCompoundWidget::OnPaint(Args, Geometry, Clip, Elements, Layer, Style, bEnabled);
		if (bCaptureTailPaint && List->GenerationCountForWheelGeometry() > TailRequestedGeneration)
		{
			// Direct final-item lookup after normal child paint; no source scan.
			// Capture even if another refresh is pending, so a first wrong paint
			// followed by a later repair cannot hide behind settlement.
			FirstTailPaint = Read(Rows.Num() - 1); bCaptureTailPaint = false;
			// An unavailable first marker is evidence of a blank/culled paint,
			// not permission to replace this sample with a later successful one.
		}
		return Result;
	}
	void PositionOffset(float Offset)
	{
		check(FMath::IsFinite(Offset) && Offset >= 0 && Offset < Rows.Num());
		List->CancelScrollIntoView(); List->EndInertialScrolling();
		List->SetScrollOffset(Offset); List->RequestListRefresh();
	}
	FNativeWheelGeometrySample Read(int32 MarkerIndex) const
	{
		FNativeWheelGeometrySample Result;
		const FGeometry& Geometry = List->GetCachedGeometry();
		Result.ViewportSize = Geometry.GetLocalSize();
		Result.LayoutScale = Geometry.GetAccumulatedLayoutTransform().GetScale();
		Result.ConstructedRows = List->VisibleCount();
		Result.GenerationCount = List->GenerationCountForWheelGeometry();
		Result.BackfillCorrections = List->BackfillCorrectionsForWheelGeometry();
		Result.bWasAtEndOfList = List->WasAtEndForWheelGeometry();
		Result.bHasCurrentTailBound = List->HasCurrentWheelTail(Geometry);
		if (!Rows.IsValidIndex(MarkerIndex)) return Result;
		const auto Marker = List->WidgetFromItem(Rows[MarkerIndex]);
		if (!Marker) return Result;
		const FGeometry& MarkerGeometry = Marker->AsWidget()->GetCachedGeometry();
		Result.MarkerAbsolutePosition = MarkerGeometry.LocalToAbsolute(FVector2D::ZeroVector);
		Result.MarkerPosition = Geometry.AbsoluteToLocal(Result.MarkerAbsolutePosition);
		Result.MarkerSize = MarkerGeometry.GetLocalSize();
		Result.bMarkerAvailable = Result.MarkerSize.X > 0 && Result.MarkerSize.Y > 0;
		return Result;
	}
private:
	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FRow> Row, const TSharedRef<STableViewBase>& Owner)
	{
		const int32 Index = Rows.IndexOfByKey(Row);
		check(Heights.IsValidIndex(Index));
		return SNew(STableRow<TSharedPtr<FRow>>, Owner)
			.Style(&FNativeChatStyle::Get().TranscriptRow).Padding(0)
			[SNew(SBox).HeightOverride_Lambda([this, Index] { return Heights[Index]; })
				[SNew(STextBlock).Text(FText::FromString(FString::Printf(TEXT("Owned row %d, height %.0f"), Index, Heights[Index])))]];
	}
	// Shutdown detaches the child while its item source still exists.
	mutable FNativeWheelGeometrySample FirstTailPaint;
	mutable bool bCaptureTailPaint = false;
	uint64 TailRequestedGeneration = 0;
	FNativeWheelLayoutStamp GeometryStamp;
	FACPChatMessage GeometryMessage;
	FTranscriptDocument GeometryDocument;
	FTranscriptPresentation GeometryPresentation;
	TArray<FTranscriptBlockPtr> GeometryRows;
	uint64 GeometryMessageRevision = 1;
	TArray<float> Heights;
	TArray<TSharedPtr<FRow>> Rows;
	TSharedPtr<SNativeTranscript> List;
};

TSharedRef<SWidget> CreateNativeWheelGeometryForTest(const TArray<float>& Heights)
{
	return SNew(SNativeWheelGeometryProbe).Heights(Heights);
}
void PositionNativeWheelGeometryForTest(const TSharedRef<SWidget>& Widget, int32 RowIndex)
{
	StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->Position(RowIndex);
}
void PositionNativeWheelGeometryAtTailForTest(const TSharedRef<SWidget>& Widget)
{
	StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->PositionTail();
}
void PositionNativeWheelGeometryAtOffsetForTest(const TSharedRef<SWidget>& Widget, float Offset)
{
	StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->PositionOffset(Offset);
}
FNativeWheelGeometrySample ReadNativeWheelFirstTailPaintForTest(const TSharedRef<SWidget>& Widget)
{
	return StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->ReadFirstTailPaint();
}
void ChangeNativeWheelGeometryStampForTest(const TSharedRef<SWidget>& Widget, int32 Kind)
{
	StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->ChangeStampForTest(Kind);
}
FNativeWheelGeometrySample ReadNativeWheelGeometryForTest(const TSharedRef<SWidget>& Widget, int32 MarkerIndex)
{
	return StaticCastSharedRef<SNativeWheelGeometryProbe>(Widget)->Read(MarkerIndex);
}
#endif

// Selectable document text: no input border, editable caret or nested scrolling.
// The type name is what tests and SelectedTranscriptMessage look for.
class SNativeMessageText : public SNativeSelectableText {};

class SNativeComposerText : public SMultiLineEditableText
{
public:
	FSimpleDelegate ContextChanged;
	bool bAcceptedEnterHeld = false;
	bool bImagePasteHeld = false;
	FReply OnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		if (Event.GetKey() == EKeys::Enter) bAcceptedEnterHeld = false;
		if (Event.GetKey() == EKeys::V) bImagePasteHeld = false;
		return SMultiLineEditableText::OnKeyUp(Geometry, Event);
	}
	void OnFocusLost(const FFocusEvent& Event) override
	{
		bAcceptedEnterHeld = false;
		bImagePasteHeld = false;
		SMultiLineEditableText::OnFocusLost(Event);
		const auto Changed = ContextChanged;
		Changed.ExecuteIfBound();
	}
#if WITH_DEV_AUTOMATION_TESTS
	void SetCompositionForTest(bool bBegin)
	{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
		const auto Context = SlateEditableTextLayout.GetTextInputMethodContext();
#else
		const auto Context = EditableTextLayout->GetTextInputMethodContext();
#endif
		if (bBegin) Context->BeginComposition(); else Context->EndComposition();
	}
#endif
	bool IsComposing() const
	{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
		return SlateEditableTextLayout.GetTextInputMethodContext()->IsComposing();
#else
		return EditableTextLayout->GetTextInputMethodContext()->IsComposing();
#endif
	}
	bool IsRecallBoundary(bool bOlder) const
	{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 8
		const auto& Layout = SlateEditableTextLayout;
#else
		const auto& Layout = *EditableTextLayout;
#endif
		// Logical first/last-line tests steal Up/Down while navigating a wrapped
		// line. Document boundaries need no visual-layout scan or stale geometry.
		const auto Cursor = GetCursorLocation();
		return bOlder ? Layout.IsAtBeginningOfDocument(Cursor) : Layout.IsAtEndOfDocument(Cursor);
	}
};

class SNativeChatPreview final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeChatPreview) : _PersistOnboarding(false) {}
		// Only the production workspace factory opts in; synthetic transcript
		// factories must not read or write the OS user's onboarding choices.
		SLATE_ARGUMENT(bool, PersistOnboarding)
#if WITH_DEV_AUTOMATION_TESTS
		SLATE_ARGUMENT(TSharedPtr<const FNativeMatchedPreviewContext>, MatchedContext)
#endif
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual ~SNativeChatPreview() override;
	void Shutdown();
	void SetWorkspaceActive(bool bActive);
	void FocusComposer()
	{
		if (bShuttingDown || !bWorkspaceActive || !FSlateApplication::IsInitialized()) return;
		if (IsFirstUse() && FirstUse) { FocusNativeChatFirstUse(FirstUse.ToSharedRef()); return; }
		if (Composer) FSlateApplication::Get().SetKeyboardFocus(Composer, EFocusCause::SetDirectly);
	}
	bool StartNativeAccount(const FString& RegistryId, FText& Error);
	void OpenWorkspaceSettings(FName Section = NAME_None) { OpenSettings(nullptr, Section); }
	virtual void Tick(const FGeometry& Geometry, double Now, float Delta) override;
	virtual FReply OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	void ShowDemo();
	void ShowShowcase();
	int32 NumRows() const { return TotalMessages; }
	int32 NumVisibleRows() const { return Transcript.IsValid() ? Transcript->VisibleCount() : 0; }
	void ScrollToStart() { bFollowLatest = false; Transcript->SetNativeScrollOffset(0); }
	double ScrollOffset() const { return Transcript->GetNativeScrollOffset(); }
	double DistanceToTail() const { return Transcript->GetScrollDistanceRemaining().Y; }
	bool IsFollowingLatest() const { return bFollowLatest; }
	double TailBottomOverflow() const
	{
		if (Rows.IsEmpty()) return TNumericLimits<double>::Max();
		const auto Row=Transcript->WidgetFromItem(Rows.Last());
		if (!Row) return TNumericLimits<double>::Max();
		const auto& RowGeometry=Row->AsWidget()->GetCachedGeometry();
		const auto& ViewGeometry=Transcript->GetCachedGeometry();
		return RowGeometry.GetAbsolutePosition().Y+RowGeometry.GetAbsoluteSize().Y-ViewGeometry.GetAbsolutePosition().Y-ViewGeometry.GetAbsoluteSize().Y;
	}
#if WITH_DEV_AUTOMATION_TESTS
	bool MatchedSettled() const;
	FNativeMatchedPreviewCounters MatchedCounters() const;
	FNativeMatchedPreviewInspection InspectMatched() const;
	FMatchedWheelObservation MatchedScrollObservation(const FString& ExpectedDraft) const;
	TSharedRef<SWidget> MatchedComposer() const { check(bMatchedFixture); return Composer.ToSharedRef(); }
	void SetMatchedStreaming(bool bStreaming) { check(bMatchedFixture); if (bStreaming) BusySessions.Add(SelectedSession); else BusySessions.Remove(SelectedSession); RefreshComposerState(); QueueUiUpdate(); }
	FHistoryCompletionRegressionResult ExerciseHistoryCompletionsForTest();
	TSharedRef<SWidget> SearchForTest() { return LoadedSearch.ToSharedRef(); }
	FGuid SavedSearchOwnerForTest = FGuid::NewGuid();
	void InvalidateSearchForTest() { ClearTranscriptHitForOwner(SavedSearchOwnerForTest); }
	void SavedSearchPageForTest(const FNativeHistorySearchMatch& Match, FNeoStackStoredMessagePage&& Page)
	{
		check(bStoredFixtureForTest);
		NavigateHistoryMatch(SelectedSession, Match, SavedSearchOwnerForTest);
		bStoredPagePending = false;
		QueueStoredFixtureForTest(MoveTemp(Page), false);
	}
	FTranscriptPreparationRegressionResult ExerciseTranscriptPreparationForTest();
	void StartSmoke(const FString& Agent);
	void InspectDocumentStats() const
	{
		const auto Stats = Document.GetStats();
		UE_LOG(LogTemp, Display, TEXT("NativeChatDocumentStats: messages=%d blocks=%d sourceTCHAR=%lld updates=%llu appendDeltas=%llu comparedTCHAR=%llu segmentedTCHAR=%llu"),
			Stats.RetainedMessages, Stats.RetainedBlocks, Stats.RetainedSourceCharacters, Stats.MessageUpdates,
			Stats.AcceptedAppendDeltas, Stats.SourceComparisonCharacters, Stats.SegmentedCharacters);
		const auto Projection = Presentation.GetStats();
		UE_LOG(LogTemp, Display, TEXT("NativeChatPresentationStats: rebuilds=%llu appendDeltas=%llu headerOnly=%llu bodyBlockVisits=%llu rowReferences=%llu parsedTCHAR=%llu"),
			Projection.Rebuilds, Projection.AcceptedAppends, Projection.HeaderOnlyAppends,
			Projection.BodyBlockVisits, Projection.RowReferences, Presentation.GetParsedCharacters());
		UE_LOG(LogTemp,Display,TEXT("NativeChatSnapshotStats: descriptors=%d slices=%llu copiedTCHAR=%llu records=%llu maxTCHARPerSlice=%d maxRecordsPerSlice=%d rendering=excluded"),
			SnapshotStats.DescriptorCount,SnapshotStats.Slices,SnapshotStats.Characters,SnapshotStats.Records,SnapshotStats.MaxCharacters,SnapshotStats.MaxRecords);
		if (SnapshotStats.bTimingsMeasured)
			UE_LOG(LogTemp,Display,TEXT("NativeChatSnapshotTiming: lockSlices=%llu waitTotalMs=%.3f waitMaxMs=%.3f heldTotalMs=%.3f heldMaxMs=%.3f acquisitionMs=%.3f preparationMs=%.3f heldExcludesUnlock=true queueStagingRendering=excluded"),
				SnapshotStats.MeasuredLockSlices,SnapshotStats.LockWaitSeconds*1000,SnapshotStats.MaxLockWaitSeconds*1000,
				SnapshotStats.LockHeldSeconds*1000,SnapshotStats.MaxLockHeldSeconds*1000,SnapshotStats.AcquisitionSeconds*1000,SnapshotStats.PreparationSeconds*1000);
	}
	void InspectOptions()
	{
		RefreshAgentOptions();
		for (const auto& Option : AgentOptions)
		{
			UE_LOG(LogTemp, Display, TEXT("NativeChatOptions: %s (%s) current=%s choices=%d"), *Option.Id, *Option.Name, *Option.Current, Option.Choices.Num());
			for (const auto& Choice : Option.Choices) UE_LOG(LogTemp, Display, TEXT("NativeChatChoice: %s %s"), *Option.Id, *Choice.Value);
		}
	}
	void SetOptionForTest(const FString& Id, const FString& Value) { ChangeOption(SelectedSession, Id, Value); }
	void AppendVisibleForTest(const TSharedRef<SWidget>& Text)
	{
		for (const auto& Visible:VisibleText) if (Visible.Widget.Pin()==Text)
		{
			if (auto Row=Visible.Row.Pin())
			{
				FACPChatMessage Message; Message.MessageId=Row->Id.MessageId; Message.Role=Row->Role; Message.bIsStreaming=true;
				FACPContentBlock Block; Block.Type=EACPContentBlockType::Text; Block.Text=Document.CopyMessageText(Message.MessageId)+TEXT(" Appended text must reach the visible Slate layout."); Message.ContentBlocks.Add(MoveTemp(Block));
				Document.UpdateMessage(Message,++TestTextRevision);
				if (RebuildPresentation()) Transcript->RequestListRefresh();
				RefreshVisibleText(); return;
			}
		}
	}
	void RefreshTextForTest() { RefreshVisibleText(); }
	FNativeWheelDisplayedStateForTest WheelDisplayedStateForTest() const
	{
		return {Transcript->HasCurrentWheelTail(Transcript->GetCachedGeometry()), Rows.Num(),
			Presentation.GetGeometryRevision(), DisplayedGeometryRevision};
	}
	TArray<FNativeParagraphGeometryForTest> ParagraphGeometryForTest() const
	{
		TArray<FNativeParagraphGeometryForTest> Result;
		for (const auto& Visible : VisibleText)
		{
			const auto Text = Visible.Widget.Pin(); const auto Row = Visible.Row.Pin();
			const auto Layout = Visible.Layout && Visible.Layout->Hit ? Visible.Layout->Hit->Layout.Pin() : nullptr;
			if (!Text || !Row || !Layout || Visible.Revision != Row->TextRevision || Layout->GetScale() <= 0) continue;
			const auto& Lines = Layout->GetLineViews();
			if (Lines.IsEmpty() || Text->GetCachedGeometry().GetLocalSize().Y <= 0) continue;
			const auto& Geometry = Text->GetCachedGeometry(); const double Scale = Layout->GetScale();
			auto& Out = Result.AddDefaulted_GetRef(); Out.MessageId = Row->Id.MessageId;
			Out.PartIndex = Row->Id.PartIndex; Out.SourceOffset = Row->Id.SourceOffset; Out.LineCount = Lines.Num();
			Out.bBefore = Row->HasParagraphContinuation(true); Out.bAfter = Row->HasParagraphContinuation(false); Out.Text = Text;
			Out.FirstLineY = Geometry.LocalToAbsolute(FVector2D(Lines[0].Offset) / Scale).Y;
			Out.LastLineY = Geometry.LocalToAbsolute(FVector2D(Lines.Last().Offset) / Scale).Y;
			Out.LastLineAdvance = Geometry.LocalToAbsolute(FVector2D(Lines.Last().Offset + FVector2D(0, Lines.Last().Size.Y)) / Scale).Y - Out.LastLineY;
		}
		Result.Sort([](const auto& A, const auto& B) { return A.SourceOffset < B.SourceOffset; }); return Result;
	}
	void RequestWheelLayoutForTest() { Transcript->RequestWheelLayoutForTest(); }
	void ConfigureCompletionsForTest(const FString& Session, const TArray<FACPSlashCommand>& Commands)
	{
		++PageGeneration;
		SelectedSession = Session;
		RestoreRecalledDraft();
		PromptRecall.Reset(SelectedSession, PageGeneration);
		CommandsBySession.Add(Session, Commands);
		RefreshCompletions(Composer->GetText());
	}
	void SetComposerEnterForTest(bool Enabled) { bEnterToSend = Enabled; }
	FReply ComposerKeyForTest(const FKeyEvent& Event) { return HandleComposerKey(Event); }
	void ConfigureContextPickerForTest(FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query)
	{ InitializeContextPicker(Jobs, MoveTemp(Query)); }
	void SeedRecallForTest(const TArray<FString>& Prompts)
	{
		FNativePromptRecallSeed Seed;
		for (const auto& Prompt : Prompts) Seed.Add(FGuid::NewGuid(), Prompt);
		PromptRecall.ReplaceSeed(SelectedSession, PageGeneration, MoveTemp(Seed));
	}
	void CompletePromptForTest(const FString& Json, bool bTextOnly, bool bStaleOwner)
	{
		auto Target = CaptureAttachmentTarget();
		if (bStaleOwner) --Target.Generation;
		CompleteSend(Json, Target, Composer->GetText().ToString(), bTextOnly);
	}
	void SelectRecallSessionForTest(const FString& Id, bool bAcceptedResume)
	{
		auto Item = MakeShared<FSessionItem>(); Item->Id = Id;
		SelectSessionView(Item, bAcceptedResume);
	}
	int32 RecallCountForTest() const { return PromptRecall.Count(); }
	bool RecallParkedForTest() const { return PromptRecall.HasParkedDraft(); }
	TFunction<FACPClipboardImageCapture()> ClipboardCaptureForTest;
	bool SetComposerCompositionForTest(bool bBegin) { Composer->SetCompositionForTest(bBegin); return Composer->IsComposing(); }
	FString UsageFixtureId;
	void SetUsageFixtureForTest(const FString& Id) { UsageFixtureId = Id; RefreshComposerState(); QueueUiUpdate(); }
	void SetTextSizesForTest(int32 ReadingSize, int32 CodeSize)
	{
		FNativeChatPreferences Next; Next.ReadingTextSize = ReadingSize; Next.CodeTextSize = CodeSize;
		PendingTypography = Next; ApplyPendingTypography(); QueueUiUpdate();
	}
	void ResetTranscriptForTest() { MarkPresentationChanged(INDEX_NONE); FlushMessages(); }
	bool IsTranscriptStagedForTest() const { return bStagedReady; }
	void SetMessageForTest(const FACPChatMessage& Message)
	{
		bDemo = true; bDemoStreaming = false; bReloadWindow = bResetMessages = false; DirtyMessages.Reset();
		WindowMessageIds = {Message.MessageId}; TotalMessages = WindowCount = 1; WindowStart = 0;
		Document.UpdateMessage(Message, ++TestTextRevision);
		if (RebuildPresentation()) Transcript->RequestListRefresh();
		RefreshVisibleText(); QueueUiUpdate();
	}
	void ShowSelectionFollowForTest()
	{
		ShowDemo(); bDemoStreaming = false; DemoMessageCount = TotalMessages = 2;
		WindowStart = 0; WindowCount = 2; bResetMessages = true; FlushMessages();
	}
	void ShowIncrementalSelectionForTest()
	{
		ShowSelectionFollowForTest();
		FACPChatMessage Message; Message.MessageId = WindowMessageIds.Last(); Message.Role = EACPMessageRole::Assistant; Message.bIsStreaming = true;
		FACPContentBlock Part; Part.Text = Document.CopyMessageText(Message.MessageId); Part.bIsStreaming = true;
		Message.ContentBlocks.Add(MoveTemp(Part)); Document.UpdateMessage(Message, ++TestTextRevision);
		RebuildPresentation(); Transcript->RequestListRefresh();
	}
	FTranscriptPresentationStats PresentationStatsForTest() const { return Presentation.GetStats(); }
	bool AppendProjectedForTest(const TSharedRef<SWidget>& Text, const FString& Suffix)
	{
		for (const auto& Visible : VisibleText) if (Visible.Widget.Pin() == Text)
		{
			if (auto Row = Visible.Row.Pin())
			{
				// Synthetic owned input; exercise the production document/projection
				// and selection paths without creating an agent or user session.
				FACPMessageAppend Append;
				if (!Document.GetAppendCursor(Row->Id.MessageId, Append.Base)) return false;
				Append.Revision = ++TestTextRevision; Append.Type = EACPContentBlockType::Text; Append.Text = Suffix;
				const auto Anchor = CaptureTranscriptAnchor(Rows, Transcript->GetNativeScrollOffset());
				PauseFollowForSelection();
				FTranscriptDocumentUpdate Update;
				if (!Document.ApplyAppend(Append, Update)) return false;
				bool Changed = false;
				if (!ProjectAppend(Append, Changed)) Changed = RebuildPresentation();
				if (Changed)
				{
					Transcript->RequestListRefresh();
					if (!bFollowLatest) if (const auto Offset = ResolveTranscriptAnchor(Rows, Anchor))
					{ TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->SetNativeScrollOffset(*Offset); }
				}
				RefreshVisibleText(); QueueUiUpdate(); return true;
			}
		}
		return false;
	}
	void SetStatusForTest(const FText& Text) { SetNotice(Text); }
	bool HasDeferredPresentationForTest() const { return bDeferredPresentation; }
	bool IsNarrowForTest() const { return bNarrow; }
	bool IsHistoryVisibleForTest() const { return IsHistoryVisible(); }
	int32 RetainedForTest() const { return Document.GetStats().RetainedMessages; }
	int32 WindowStartForTest() const { return WindowStart; }
	void PageOlderForTest() { PageMessages(-1); }
	void JumpLatestForTest() { JumpToLatest(); }
	void AppendDemoMessageForTest() { if (bDemo) { ++DemoMessageCount; FlushMessages(); } }
	bool HasUiWakeForTest() const { return UiWakeTimer.IsValid(); }
	uint64 UiWakeRegistrationsForTest() const { return UiWakeRegistrations; }
	uint64 UiWakeExecutionsForTest() const { return UiWakeExecutions; }
	void NotifyDemoTextForTest() { if (bDemo) { ++DemoChunks; MarkPresentationChanged(9999); } }
	void SetSnapshotManagerForTest(TSharedRef<FACPSessionManager,ESPMode::ThreadSafe> Manager, const FString& Id)
	{
		ShowDemo(); bDemo=false; bDemoStreaming=false; SnapshotManagerForTest=Manager;
		SelectedSession=Id; bSessionsDirty=false; bFollowLatest=false; WindowStart=0; WindowCount=100;
		PromptRecall.Reset(SelectedSession, PageGeneration);
		Manager->OnSessionMessageChanged.AddSPLambda(this,[this](const FString& ChangedId,int32 Index,uint64)
		{ if (ChangedId==SelectedSession) MarkPresentationChanged(Index); });
		bResetMessages=bReloadWindow=true; FlushMessages();
	}
	void FlushLiveSnapshotForTest() { FlushMessages(); }
	bool IsLiveSnapshotReadyForTest() const { return bStagedReady; }
	FString LiveSnapshotTextForTest(const FGuid& Id) const { return Document.CopyMessageText(Id); }
	void SetStoredFixtureForTest(const FString& Id);
	void QueueStoredFixtureForTest(FNeoStackStoredMessagePage&& Page, bool bPrepend);
	bool StoredFixtureSettledForTest() const { return !HistoryPage.IsValid() && !IsPreparingTranscript(); }
	bool StoredFixtureFailedForTest() const { return bHistoryReadFailed || bTranscriptPreparationFailed; }
	bool HasNewerStoredHistoryForTest() const { return bStoredHasNewer; }
	int32 RejectedOwnedHistoryPagesForTest() const { return RejectedOwnedHistoryPages; }
#endif
private:
	TArray<TSharedPtr<FRow>> Rows;
	FTranscriptDocument Document;
	FTranscriptPresentation Presentation;
	FNativePromptRecall PromptRecall;
	TOptional<FNativePromptRecallSeed> PreparedRecallSeed;
	bool bApplyingRecall = false;
	FBackgroundJobScope TranscriptJobScope;
	TFuture<TOptional<FPreparedTranscriptWindow>> PreparedTranscript;
	TFuture<TOptional<FPreparedLiveTranscript>> LiveTranscript;
	TOptional<FACPTranscriptSnapshotPlan> PreparedLivePlan;
	FACPTranscriptSnapshotStats SnapshotStats;
	TUniquePtr<FTranscriptStaging> StagedTranscript;
	TArray<FGuid> PreparedMessageIds;
	FString PreparedSession;
	uint64 PreparedPageGeneration=0;
	uint64 StoredWindowGeneration=0, PreparedStoredWindowGeneration=0, InstalledStoredWindowGeneration=0;
	int32 PreparedWindowStart=0;
	bool bPreparedStored=false,bPreparedPreserveAnchor=false,bPreparedReuseRows=false,bStagedReady=false,bTranscriptPreparationFailed=false;
	TArray<FGuid> WindowMessageIds;
	int32 WindowStart = 0, WindowCount = 100, TotalMessages = 0;
	bool bReloadWindow = true, bRestoringScroll = false;
	double LastObservedScrollOffset=0;
	uint64 FollowCheckFrame=0;
	float WrapWidth = 500;
	uint64 DisplayedGeometryRevision = 0;
	float PanelHeight = 600;
	struct FBodyLayout { bool bDetail = false; TSharedPtr<FNativeTranscriptHitLayout> Hit; };
	struct FVisibleText { TWeakPtr<SNativeMessageText> Widget; TWeakPtr<FRow> Row; uint64 Revision = 0; bool bDeferred=false; TSharedPtr<FBodyLayout> Layout; };
	struct FVisibleRow { TWeakPtr<SWidget> Widget; TWeakPtr<FRow> Row; };
	TArray<FVisibleRow> VisibleRows;
	TArray<TWeakPtr<SWidget>> ToolActionRows;
	bool bDeferredPresentation = false;
	TArray<FVisibleText> VisibleText;
	TSharedPtr<FNativeTextSelectionGroup> SelectionGroup = MakeShared<FNativeTextSelectionGroup>();
	TArray<TSharedPtr<FSessionItem>> Sessions;
	TArray<TSharedPtr<FSessionItem>> FilteredSessions;
	FString SessionFilter;
	TArray<FNeoStackStoredSession> HistorySessions;
	TArray<FStoredTranscriptEntry> StoredMessages;
	TArray<FStoredTranscriptEntry> PreparedStoredEntries;
	double StoredPageRetryDue=0, StoredPageWaitStarted=0;
	FBackgroundJobScope HistoryJobScope;
	TFuture<TOptional<FHistoryQueryResult>> HistoryQuery;
	TFuture<TOptional<FHistoryPageResult>> HistoryPage;
	uint64 SubmittedHistoryGeneration=0,SubmittedPageGeneration=0;
	FString SubmittedPageSession;
	uint64 HistoryGeneration=0,PageGeneration=0;
	int32 HistoryOffset=0;
	bool bHistoryQueryPending=true,bHistoryQueryFailed=false,bHistoryHasMore=false,bViewingStored=false,bStoredHasOlder=false,bStoredHasNewer=false,bNeedsResume=false;
	bool bShuttingDown=false;
	bool bWorkspaceActive=true;
	struct FPendingHistoryHit
	{
		FString SessionId, Literal;
		uint64 Page = 0;
		FGuid MessageId;
		int32 MessageIndex = INDEX_NONE, PartIndex = INDEX_NONE, SourceOffset = INDEX_NONE;
		FGuid RevealOwner;
	};
	TOptional<FPendingHistoryHit> PendingHistorySearchMessage;
	TSharedPtr<FNativeTranscriptHitState> TranscriptHit;
	const FGuid LoadedSearchRevealOwner = FGuid::NewGuid();
	TWeakPtr<FActiveTimerHandle> UiWakeTimer;
	TWeakPtr<FActiveTimerHandle> ReadinessTimer;
	FString ReadinessSession, ReadinessConfiguration;
	uint64 ReadinessPage = 0;
	double ReadinessDeadline = 0.;
	bool bReadinessFresh = false, bReadinessAwaiting = false;
	void StartReadinessFeedback();
	int32 UiWakeSettlePasses=0;
#if WITH_DEV_AUTOMATION_TESTS
	uint64 UiWakeRegistrations=0,UiWakeExecutions=0;
#endif
	bool bStoredPagePending=false,bPendingPrepend=false,bPendingForward=false;
	bool bHistoryReadFailed = false;
	int32 PendingBefore=INDEX_NONE;
	double HistoryQueryDue=0;
	FText HistoryStatus;
	TSharedPtr<FString> SelectedAgent;
	TSharedPtr<SNativeTranscript> Transcript;
	TSharedPtr<SListView<TSharedPtr<FSessionItem>>> SessionList;
	TSharedPtr<SNativeComposerText> Composer;
	TSharedPtr<SWidget> UsageIndicator;
	TSharedPtr<SWidget> UsagePill;
	TOptional<FString> UsagePillAgent;
	TSharedPtr<SWidget> LicenceChip;
	TSharedPtr<SWidget> RemoteStatus;
	TSharedPtr<SWidget> SourceControlIndicator;
	TSharedPtr<SWidget> PlanGoal;
	TSharedPtr<SNativeChatSignInCard> SignInCard;
	NeoStackNativeChat::FSignInCardView CurrentSignInView() const;
	void SubmitSignInCode(const FString& Code, FText& OutError);
	TSharedPtr<SWidget> FirstUse;
	TSharedPtr<FNativeOnboardingJourney> OnboardingJourney;
	TSharedPtr<SSearchBox> HistorySearch;
	TSharedPtr<SButton> HistoryToggle;
	TSharedPtr<SWidget> HistoryPanel;
	bool bNarrow = false, bHistoryDrawerOpen = false;
	TSharedPtr<SVerticalBox> PermissionBox;
	TSharedPtr<SWrapBox> AttachmentBox;
	FNativeComposerCompletions Completions;
	TSharedPtr<SWidget> ContextPicker;
	TSharedPtr<SBox> ContextPickerSlot;
	FNativeContextCompletedMention CompletedContextMention;
	uint64 ContextDraftRevision = 0;
	bool bApplyingContext = false;
	void InitializeContextPicker(FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query = {});
	void RefreshContextPicker();
	bool CaptureContextPicker(FNativeContextCapture& Out) const;
	bool ApplyContextPicker(const FNativeContextCapture& Expected, const FNativeContextItem& Item);
	TSharedPtr<SScrollBox> ComposerAccessoryScroll;
	void RenderCompletions();
	FReply HandleComposerKey(const FKeyEvent& Event);
	FReply AcceptCompletion(uint64 Generation, int32 Index);
	TSharedPtr<SVerticalBox> CompletionBox;
	TArray<FPendingPermission> Permissions;
	TArray<FPendingForm> Forms;
	TMap<FString, TArray<FACPSlashCommand>> CommandsBySession;
	TSet<int32> DirtyMessages;
	// Changes applied to the visible document while a snapshot was in flight.
	// Re-flushed against the published snapshot, whose revisions predate them.
	TSet<int32> DirtyDuringPreparation;
	double ReplayHoldStarted = 0;
	// Adaptive reveal of the streaming tail row (NativeChatStreamDrip.h).
	struct FStreamReveal
	{
		FTranscriptBlockId RowId; FGuid MessageId;
		int32 Revealed = 0, Published = 0;
		double LastTick = 0;
		FTranscriptStreamDrip Drip;
	};
	FStreamReveal Reveal;
	bool bDripPending = false, bDripPublished = false, bVisibleTextPublished = false;
	// Slate measures a changed row only in the next prepass, but SListView positions
	// rows from the cached size. Measure now so the tail stays pinned in the frame
	// the text changed.
	void MeasureVisibleRow(const FTranscriptBlockPtr& Row);
	bool IsStreamDripEnabled() const;
	bool IsStreamingTail(const FTranscriptBlockPtr& Row) const;
	void StepStreamingReveal(const FTranscriptBlockPtr& Row, FText& OutPublished, bool& bOutPublish, bool& bOutComplete);
	bool InstallLiveMessage(int32 Index, bool& bRebuildPresentation);
	void ApplyAppendsDuringPreparation();
	bool IsSessionLoadingHistory() const;
	TSet<FString> BusySessions;
	// Chats that finished a prompt while another chat was open; cleared on opening them.
	TSet<FString> FinishedSessions;
	TMap<FString, FString> Drafts;
	TArray<FAgentOption> AgentOptions;
	bool bOptionsDirty = true;
	FText CachedOptionsLabel;
	FText CachedChatTitle;
	bool bCanSend = false, bEnterToSend = false, bShowHistory = true;
	int32 ReadingTextSize = 10, CodeTextSize = 9;
	TOptional<FNativeChatPreferences> PendingTypography;
	void ApplyPendingTypography();
	struct FPendingOption { FString SessionId, AgentName, Id, Value; double Started = 0; };
	TOptional<FPendingOption> PendingOption;
	FString SelectedSession;
	FText Status; // Selected-view notice; session failures live independently.
	FText CachedStatus, CachedStatusLabel;
	bool bPersistenceFailed = false;
	TMap<FString, FSessionFeedback> SessionFeedback;
	TSet<FString> ClosingSessions;
	bool bSessionsDirty = true;
	bool bResetMessages = false;
	bool bDemo = false;
	bool bPersistOnboarding = false;
	bool bShowcase = false;
	bool bDemoStreaming = false;
	bool bFollowLatest = true;
	double LastFlush = 0;
	int32 DemoChunks = 0;
	int32 DemoMessageCount = 10000;
#if WITH_DEV_AUTOMATION_TESTS
	FNativeChatSmokeRun Smoke;
	void TickSmoke();
	uint64 TestTextRevision=100000;
	TSharedPtr<FACPSessionManager,ESPMode::ThreadSafe> SnapshotManagerForTest;
	bool bStoredFixtureForTest=false;
	bool bMatchedFixture=false;
	int32 RejectedOwnedHistoryPages=0;
#endif
	bool IsMatchedFixture() const
	{
#if WITH_DEV_AUTOMATION_TESTS
		return bMatchedFixture;
#else
		return false;
#endif
	}
	FACPSessionManager& TranscriptManager() const
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (SnapshotManagerForTest) return *SnapshotManagerForTest;
#endif
		return FACPSessionManager::Get();
	}
	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FRow> Row, const TSharedRef<STableViewBase>& Owner);
	void RefreshSessions();
	void SelectSession(TSharedPtr<FSessionItem> Item, ESelectInfo::Type);
	void RefreshAvailableAgents();
	void SelectSessionView(TSharedPtr<FSessionItem> Item, bool bAcceptedResume);
	void CompleteSend(const FString& Json, const FNativeAttachmentTarget& Target, const FString& Prompt, bool bTextOnly);
	void FlushMessages();
	void QueueLiveTranscriptSnapshot(bool bPreserveAnchor);
	bool TryPrepareTranscriptWindow(TArray<FACPChatMessage>& Messages,const TArray<uint64>& Revisions,bool bPreserveAnchor);
	void TickTranscriptPreparation();
	void CancelTranscriptPreparation();
	bool IsPreparingTranscript() const { return LiveTranscript.IsValid() || PreparedTranscript.IsValid() || !!StagedTranscript; }
	void InstallStoredTranscript(bool bPreserveAnchor);
	void RefreshVisibleText();
	void OnDisplayedTranscriptGeometryChanged()
	{
		if (bShuttingDown) return;
		++DisplayedGeometryRevision;
		if (Transcript) Transcript->NotifyDisplayedGeometryChanged();
	}
	TOptional<FGuid> SelectedTranscriptMessage() const;
	void PauseFollowForSelection();
	void OnTranscriptSelectionInteraction();
	bool RebuildPresentation();
	bool ProjectAppend(const FACPMessageAppend& Append, bool& bRowsChanged)
	{
		return Presentation.TryApplyAppend(Document, Append, Rows, bRowsChanged,
			SelectedTranscriptMessage(), bDeferredPresentation);
	}
	FReply ToggleActivity(const FTranscriptBlockId& Id);
	void RefreshComposerState();
	void RefreshStatus();
	void SetNotice(const FText& Notice);
	FReply OpenSettings(TSharedPtr<FNativeChatSetupIntent> Intent = nullptr, FName Section = NAME_None);
	TSharedRef<FNativeChatSetupIntent> GetSetupIntent();
	bool StartNewChat(const FString& AgentName, const FString& RequestedAuthMethod = FString());
	void CloseSetupSettings();
	void OpenAuthOptions(const FString& SessionId, const FString& AgentName, const FText& Title, const FString& InitialMethodId = {});
	FReply CloseCurrentSession();
	void RunSessionAction(ENativeSessionAction Action, const FString& SessionId, const FString& Title);
	void OnSessionActionComplete(const FNativeSessionActionResult& Result);
	TUniquePtr<FNativeChatSettingsWindow> SettingsWindow;
	TSharedPtr<FNativeChatSetupIntent> SetupIntent;
	TWeakPtr<SWindow> AuthWindow;
	FString PendingAccountSignIn;
	uint64 PendingAccountSignInPage = 0;
	void RefreshAttachments();
	void RefreshCompletions(const FText& Text);
	void FilterSessions();
	void TickHistory();
	void RequestStoredPage(int32 Cursor,bool bPrepend,bool bForward=false);
	FReply PageMessages(int32 Direction);
	FReply JumpToLatest();
	FReply AttachFiles();
	FNativeAttachmentTarget CaptureAttachmentTarget() const;
	bool IsAttachmentTargetCurrent(const FNativeAttachmentTarget& Target) const;
	void ShowAttachmentIngress(const FNativeAttachmentTarget& Target, const FNativeAttachmentIngressResult& Result);
	void ShowAssetIngress(const FNativeAttachmentTarget& Target, const FNativeAssetReferenceIngressResult& Result);
	void ApplyRecallText(FString&& Text, FNativePromptRecallCaret Caret);
	void RestoreRecalledDraft();
	FReply HandlePromptRecallKey(const FKeyEvent& Event);
	FReply AttachSelectedAssets();
	TSharedRef<SWidget> BuildViewMenu();
	TSharedRef<SWidget> BuildHeader();
	TSharedRef<SWidget> BuildLoadedSearchBar();
	ELoadedSearchReveal RevealLoadedSearchMatch(const FLoadedSearchMatch& Match, const FGuid& RevealOwner);
	TSharedRef<FNativeTranscriptHitState> GetTranscriptHit();
	void ClearTranscriptHit();
	void ClearTranscriptHitForOwner(FGuid RevealOwner);
	void ResolvePendingHistoryHit();
	TSharedPtr<SWidget> LoadedSearch;
	TSharedRef<SWidget> BuildSidebar();
	TSharedRef<SWidget> BuildConversation();
	TSharedRef<SWidget> BuildComposer();
	TSharedRef<SWidget> BuildNewChatMenu();
	bool IsFirstUse() const;
	TSharedRef<SWidget> BuildFirstUse();
	TSharedRef<SWidget> BuildAttachmentMenu();
	TSharedRef<ITableRow> GenerateSessionRow(TSharedPtr<FSessionItem> Item, const TSharedRef<STableViewBase>& Owner);
	FReply ToggleHistory();
	void ReloadPreferences();
	FReply CloseHistoryDrawer();
	void CacheChatTitle();
	bool IsHistoryVisible() const { return bNarrow ? bHistoryDrawerOpen : bShowHistory; }
	bool HasOlderMessages() const { return bViewingStored ? bStoredHasOlder : WindowStart > 0; }
	bool HasNewerMessages() const { return bViewingStored ? bStoredHasNewer : WindowStart + WindowMessageIds.Num() < TotalMessages; }
	void RefreshPermissions();
	void HydratePendingRequests();
	void AddElicitation(const FString& SessionId,const FString& RequestId,const TSharedRef<FJsonObject>& Request);
	void MarkChanged(const FString& Id, int32 Index, uint64 Revision);
	void MarkPresentationChanged(int32 Index);
	void QueueUiUpdate();
	void SearchSavedHistory();
	void NavigateHistoryMatch(const FString& SessionId, const FNativeHistorySearchMatch& Match, const FGuid& RevealOwner);
	bool HasPendingUiWork() const;
	EActiveTimerReturnType WakeUi(double CurrentTime,float DeltaTime);
	FReply NewChat();
	FReply Send();
	FReply Stop();
	bool IsBusy() const;
	bool HasPendingInteraction() const;
	bool CanSend() const;
	void SetActionResult(const FString& Json);
	FString SessionAgent() const;
	void RefreshAgentOptions();
	void CacheOptionsLabel();
	bool CanChangeOptions() const;
	FText OptionsLabel() const;
	TSharedRef<SWidget> BuildOptionsMenu();
	void AddOptionChoices(FMenuBuilder& Menu, const FAgentOption& Option, const FString& SessionId);
	void ChangeOption(const FString& SessionId, const FString& OptionId, const FString& Value);
};

static TWeakPtr<SNativeChatPreview> CurrentPreview;
static TWeakPtr<SWidget> CurrentWorkspace;

bool OpenNativeAccountSetup(const FString& RegistryId,FText& Error,TSharedPtr<SWidget> Source)
{
 if (RegistryId != TEXT("codex-acp") && RegistryId != TEXT("claude-acp"))
 { Error=LOCTEXT("ThisAccountIsNotSupportedByManagedSetup020804", "This account is not supported by managed setup."); return false; }
 const auto Tab=FGlobalTabmanager::Get()->TryInvokeTab(GetTabName());
 const auto Preview=CurrentPreview.Pin();
 if (!Tab || !Preview) { Error=LOCTEXT("TheNativeChatWorkspaceCouldNotBeOpened3b656c", "The native chat workspace could not be opened."); return false; }
 if (const auto Workspace=CurrentWorkspace.Pin()) RevealNativeWorkspacePane(Workspace.ToSharedRef(),Preview.ToSharedRef());
 if (!Preview->StartNativeAccount(RegistryId,Error)) return false;
 if (Source) FNativeChatSettingsWindow::CloseOwningWindow(Source.ToSharedRef());
 // Setup was accepted before hiding its owner. Bring the resulting workspace
 // forward even when an existing floating settings window had keyboard focus.
 if (const auto Window=FSlateApplication::Get().FindWidgetWindow(Tab.ToSharedRef())) Window->BringToFront();
 return true;
}


#if WITH_DEV_AUTOMATION_TESTS
bool SNativeChatPreview::MatchedSettled() const
{
	check(bMatchedFixture);
	return !bShuttingDown && !bTranscriptPreparationFailed && !bHistoryReadFailed
		&& !LiveTranscript.IsValid() && !PreparedTranscript.IsValid() && !StagedTranscript
		&& !PreparedLivePlan.IsSet() && !bStagedReady && !bDeferredPresentation
		&& !bResetMessages && !bReloadWindow && DirtyMessages.IsEmpty()
		&& !HistoryQuery.IsValid() && !HistoryPage.IsValid() && !bHistoryQueryPending && !bStoredPagePending
		&& !bSessionsDirty && !bOptionsDirty && !PendingTypography.IsSet() && FollowCheckFrame == 0
		&& !UiWakeTimer.IsValid() && Transcript && !Transcript->IsPendingRefresh();
}

FNativeMatchedPreviewCounters SNativeChatPreview::MatchedCounters() const
{
	check(bMatchedFixture);
	FNativeMatchedPreviewCounters Out;
	Out.Document = Document.GetWorkCounters(); Out.Presentation = Presentation.GetStats();
	Out.ParsedCharacters = Presentation.GetParsedCharacters();
	Out.WakeRegistrations = UiWakeRegistrations; Out.WakeExecutions = UiWakeExecutions;
	return Out;
}

FMatchedWheelObservation SNativeChatPreview::MatchedScrollObservation(const FString& ExpectedDraft) const
{
	check(bMatchedFixture);
	FMatchedWheelObservation Out;
	if (bShuttingDown || !Transcript || !Composer || ExpectedDraft.Len() > 64) return Out;
	Out.bFocused = Composer->HasKeyboardFocus();
	Out.bDraftMatches = Composer->GetText().ToString().Equals(ExpectedDraft, ESearchCase::CaseSensitive);
	Out.bSelectionEmpty = !Composer->AnyTextSelected();
	Out.bFollowKnown = true; Out.bFollowing = bFollowLatest;
	Transcript->ReadMatchedMarkers(Out);
	return Out;
}
FNativeMatchedPreviewInspection SNativeChatPreview::InspectMatched() const
{
	check(bMatchedFixture);
	FNativeMatchedPreviewInspection Out;
	Out.bSettled = MatchedSettled();
	Out.bFailed = bShuttingDown || bTranscriptPreparationFailed || bHistoryReadFailed;
	Out.Counters = MatchedCounters();
	Out.Counters.Document = Document.GetStats();
	if (Composer)
	{
		Out.Draft = Composer->GetText().ToString(); Out.bComposerFocused = Composer->HasKeyboardFocus();
		Out.ComposerPosition = Composer->GetCachedGeometry().GetAbsolutePosition();
		Out.ComposerSize = Composer->GetCachedGeometry().GetAbsoluteSize();
	}
	if (Transcript)
	{
		Out.TranscriptPosition = Transcript->GetCachedGeometry().GetAbsolutePosition();
		Out.TranscriptSize = Transcript->GetCachedGeometry().GetAbsoluteSize();
		Out.ScrollOffset = Transcript->GetNativeScrollOffset(); Out.DistanceToTail = Transcript->GetScrollDistanceRemaining().Y;
	}
	Out.Messages.Reserve(WindowMessageIds.Num());
	for (const FGuid& Id : WindowMessageIds)
	{
		FNativeMatchedPreviewMessage& Message = Out.Messages.AddDefaulted_GetRef(); Message.Id = Id;
		Message.Role = Document.MessageRole(Id); Message.Timestamp = Document.MessageTimestamp(Id);
		Message.bStreaming = Document.IsStreaming(Id);
		for (const auto& Part : Document.GetParts(Id))
			Message.Parts.Add({Part.Type, Part.Source, Part.ToolId, Part.ToolName, Part.ToolKind, Part.ToolStatus, Part.Timestamp, Part.bSuccess});
	}
	return Out;
}

TSharedRef<SWidget> CreateMatchedPreview(const FNativeMatchedPreviewContext& Context)
{
	check(IsInGameThread() && Context.Manager && Context.Manager->IsIsolatedForTest()
		&& !Context.SessionId.IsEmpty() && Context.Manager->GetActiveSession(Context.SessionId));
	return SNew(SNativeChatPreview).MatchedContext(MakeShared<FNativeMatchedPreviewContext>(Context));
}
TSharedRef<SWidget> GetMatchedComposer(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->MatchedComposer(); }
bool IsMatchedPreviewSettled(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->MatchedSettled(); }
FNativeMatchedPreviewCounters ReadMatchedPreviewCounters(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->MatchedCounters(); }
FMatchedWheelObservation ReadMatchedScrollObservation(const TSharedRef<SWidget>& Widget, const FString& ExpectedDraft)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->MatchedScrollObservation(ExpectedDraft); }
FNativeMatchedPreviewInspection InspectMatchedPreview(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->InspectMatched(); }
void SetMatchedPreviewStreaming(const TSharedRef<SWidget>& Widget, bool bStreaming)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SetMatchedStreaming(bStreaming); }
void StopMatchedPreview(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->Shutdown(); }
#endif

static TSharedRef<SWidget> ChatIcon(const FName Name)
{
	return SNew(SBox).WidthOverride(FNativeChatStyle::IconSize).HeightOverride(FNativeChatStyle::IconSize)
		[SNew(SImage).Image(Name == FName("GenericCommands.Copy") ? FNativeChatStyle::CopyIcon() : FAppStyle::GetBrush(Name)).ColorAndOpacity(FSlateColor::UseForeground())];
}

static TSharedRef<SButton> ChatIconButton(const FName Icon, const FText& Label, FOnClicked Action)
{
	auto Button = SNew(SButton).ButtonStyle(&FNativeChatStyle::Get().QuietButton)
		.ContentPadding(FMargin(4)).ToolTipText(Label).OnClicked(Action)
		[SNew(SBox).WidthOverride(18).HeightOverride(18).HAlign(HAlign_Center).VAlign(VAlign_Center)[ChatIcon(Icon)]];
	Button->SetAccessibleBehavior(EAccessibleBehavior::Custom, Label);
	return Button;
}

TSharedRef<SWidget> SNativeChatPreview::BuildLoadedSearchBar()
{
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	FLoadedSearchCallbacks Callbacks;
	Callbacks.Owner = [Weak]
	{
		const auto Self = Weak.Pin();
		return Self ? Self->SelectedSession + FString::Printf(TEXT(":%llu"), static_cast<unsigned long long>(Self->PageGeneration)) : FString();
	};
	Callbacks.SelectionOwner = [Weak]
	{ const auto Self = Weak.Pin(); return Self ? Self->SelectedSession : FString(); };
	Callbacks.InvalidateReveal = FSimpleDelegate::CreateSP(this, &SNativeChatPreview::ClearTranscriptHitForOwner, LoadedSearchRevealOwner);
	Callbacks.Begin = [Weak](FLoadedSearchCapture& Capture)
	{ if (const auto Self = Weak.Pin()) Capture.Begin(Self->WindowMessageIds); };
	Callbacks.Advance = [Weak](FLoadedSearchCapture& Capture)
	{ const auto Self = Weak.Pin(); return !Self || Capture.Advance(Self->Document); };
	Callbacks.Reveal = [Weak](const FLoadedSearchMatch& Match)
	{ const auto Self = Weak.Pin(); return Self ? Self->RevealLoadedSearchMatch(Match, Self->LoadedSearchRevealOwner) : ELoadedSearchReveal::Missing; };
	LoadedSearch = BuildNativeLoadedSearch(MoveTemp(Callbacks));
	return LoadedSearch.ToSharedRef();
}

TSharedRef<FNativeTranscriptHitState> SNativeChatPreview::GetTranscriptHit()
{
	if (!TranscriptHit)
	{
		const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
		TranscriptHit = MakeShared<FNativeTranscriptHitState>([Weak](const FNativeTranscriptHitIdentity& Identity)
		{
			const auto Self = Weak.Pin();
			return Self && !Self->bShuttingDown && Self->bWorkspaceActive && Self->PageGeneration == Identity.Page
				&& Self->SelectedSession.Equals(Identity.SessionId, ESearchCase::CaseSensitive)
				&& Self->Document.MessageRevision(Identity.RowId.MessageId) == Identity.MessageRevision;
		});
	}
	return TranscriptHit.ToSharedRef();
}
void SNativeChatPreview::ClearTranscriptHit()
{
	PendingHistorySearchMessage.Reset();
	if (TranscriptHit) TranscriptHit->Clear();
}

void SNativeChatPreview::ClearTranscriptHitForOwner(FGuid RevealOwner)
{
	if (!RevealOwner.IsValid()) return;
	if (PendingHistorySearchMessage && PendingHistorySearchMessage->RevealOwner == RevealOwner) PendingHistorySearchMessage.Reset();
	if (TranscriptHit) TranscriptHit->ClearForOwner(RevealOwner);
}
ELoadedSearchReveal SNativeChatPreview::RevealLoadedSearchMatch(const FLoadedSearchMatch& Match, const FGuid& RevealOwner)
{
	if (!RevealOwner.IsValid()) return ELoadedSearchReveal::Missing;
	if (bShuttingDown || !bWorkspaceActive || !Transcript || Document.MessageRevision(Match.MessageId) != Match.Revision) return ELoadedSearchReveal::Missing;
	const auto& Parts = Document.GetParts(Match.MessageId);
	if (!Parts.IsValidIndex(Match.PartIndex) || !NativeTranscriptHitSourceMatches(Parts[Match.PartIndex], Match.Offset, Match.Context.Highlight)) return ELoadedSearchReveal::Missing;
	if (Match.Offset > MAX_int32 - Parts[Match.PartIndex].Prefix.Len()) return ELoadedSearchReveal::Missing;
	const int32 DocumentOffset = Parts[Match.PartIndex].Prefix.Len() + Match.Offset;
	const auto& Part = Parts[Match.PartIndex];
	TSharedPtr<FRow> Target, PartHeader, ToolHeader, ActivityHeader;
	for (const auto& Row : Rows)
	{
		if (Row->Id.MessageId != Match.MessageId) continue;
		const auto Kind = Row->Presentation ? Row->Presentation->Kind : ETranscriptRowKind::Text;
		if (Kind == ETranscriptRowKind::Activity) ActivityHeader = Row;
		if (Row->Id.PartIndex == Match.PartIndex)
		{
			if (Kind == ETranscriptRowKind::Thought || Kind == ETranscriptRowKind::Tool) PartHeader = Row;
			else if (Kind == ETranscriptRowKind::Text && Row->Id.SourceOffset <= DocumentOffset
				&& (!Target || Row->Id.SourceOffset > Target->Id.SourceOffset)) Target = Row;
		}
		// Paired results are disclosed by the call's header, which has a
		// different part index. Identity comes from the canonical tool ID.
		if (Part.Type == EACPContentBlockType::ToolResult && !Part.ToolId.IsEmpty()
			&& Kind == ETranscriptRowKind::Tool && Parts.IsValidIndex(Row->Id.PartIndex)
			&& Parts[Row->Id.PartIndex].Type == EACPContentBlockType::ToolCall
			&& Parts[Row->Id.PartIndex].ToolId == Part.ToolId) ToolHeader = Row;
	}
	const bool bFolded = !Target;
	if (!Target) Target = PartHeader ? PartHeader : ToolHeader ? ToolHeader : ActivityHeader;
	if (!Target) return ELoadedSearchReveal::Missing;
	// Navigation changes the scroll target only. Never rebuild selected text,
	// change keyboard focus or mutate the composer to reveal a search result.
	ClearTranscriptHit();
	FNativeTranscriptHitIdentity Identity{SelectedSession, PageGeneration, Match.Revision, Target->Id, Target->TextRevision, RevealOwner};
	// Folded headers identify the disclosure without inventing a display range.
	GetTranscriptHit()->Show(MoveTemp(Identity), Target, bFolded ? FString() : Match.Context.Highlight);
	bFollowLatest = false; FollowCheckFrame = 0;
	Transcript->RequestScrollIntoView(Target);
	QueueUiUpdate();
	return bFolded ? ELoadedSearchReveal::Folded : ELoadedSearchReveal::Visible;
}

TSharedRef<SWidget> SNativeChatPreview::BuildHeader()
{
	const auto& Style = FNativeChatStyle::Get();
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	SourceControlIndicator = BuildNativeSourceControlIndicator(TAttribute<bool>::CreateLambda([Weak]
	{
		const auto Preview = Weak.Pin();
		return !Preview || Preview->bNarrow;
	}));
	HistoryToggle = ChatIconButton("Icons.Comment", LOCTEXT("ToggleChats", "Show or hide chats (Ctrl+H)"),
		FOnClicked::CreateSP(this, &SNativeChatPreview::ToggleHistory));
	if (!IsMatchedFixture()) UsagePill = BuildNativeUsagePill();
	return SNew(SBorder).Tag("NativeChat.Header").BorderImage(&Style.Panel).Padding(FMargin(6, 3))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()[HistoryToggle.ToSharedRef()]
		+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0)
		[SNew(STextBlock).Tag("NativeChat.Title").Text_Lambda([this] { return CachedChatTitle; }).ToolTipText_Lambda([this] { return CachedChatTitle; })
			.Font(Style.StrongFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
		[UsagePill ? UsagePill.ToSharedRef() : SNullWidget::NullWidget]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2, 0)
		[SourceControlIndicator.ToSharedRef()]
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SBox).Visibility_Lambda([this] { return HasOlderMessages() ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsEnabled_Lambda([this] { return !HistoryPage.IsValid() && !bStoredPagePending; })
			[ChatIconButton("Icons.ArrowUp", LOCTEXT("LoadOlderTip", "Load older messages"),
				FOnClicked::CreateSPLambda(this, [this] { return PageMessages(-1); }))]]
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SComboButton).Tag("NativeChat.NewChat").ComboButtonStyle(&Style.ComboButton)
			.IsEnabled_Lambda([] { return !FNativeRuntimeInstallService::Get().Blocks(); })
			.ContentPadding(FMargin(4, 2)).ToolTipText(LOCTEXT("NewChatTip", "Start a new chat with an agent"))
			.OnGetMenuContent(this, &SNativeChatPreview::BuildNewChatMenu)
			.ButtonContent()
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ChatIcon("Icons.Plus")]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
				[SNew(STextBlock).Text(LOCTEXT("NewChatLabel", "New chat")).Font(Style.LabelFont)
					.Visibility_Lambda([this] { return bNarrow ? EVisibility::Collapsed : EVisibility::Visible; })]]]
		+ SHorizontalBox::Slot().AutoWidth().Padding(2, 0)
		[SNew(SComboButton).ComboButtonStyle(&Style.ComboButton)
			.HasDownArrow(false).ContentPadding(FMargin(4)).ToolTipText(LOCTEXT("ChatMenu", "Chat preferences and diagnostics"))
			.OnGetMenuContent(this, &SNativeChatPreview::BuildViewMenu)
			.AccessibleText(LOCTEXT("ChatMenuAccessible", "Chat preferences and diagnostics"))
			.ButtonContent()[SNew(SBox).WidthOverride(18).HeightOverride(18).HAlign(HAlign_Center).VAlign(VAlign_Center)[ChatIcon("Icons.EllipsisVerticalNarrow")]]]
	];
}

TSharedRef<SWidget> SNativeChatPreview::BuildNewChatMenu()
{
	return BuildNativeNewChatMenu(FACPAgentManager::Get().GetAllAgentConfigs(), GetSetupIntent(),
		FSimpleDelegate::CreateSPLambda(this, [this] { OpenSettings(); }));
}

bool SNativeChatPreview::IsFirstUse() const
{
	return ShouldShowNativeChatFirstUse({!SelectedSession.IsEmpty(), !Rows.IsEmpty(), bDemo,
		IsPreparingTranscript() || bStoredPagePending || HistoryPage.IsValid(),
		bHistoryReadFailed || bTranscriptPreparationFailed, bViewingStored, bShuttingDown, bWorkspaceActive});
}

bool SNativeChatPreview::StartNativeAccount(const FString& RegistryId, FText& HandoffError)
{
 const auto Self=SharedThis(this);
 if (bShuttingDown || (RegistryId != TEXT("codex-acp") && RegistryId != TEXT("claude-acp")))
 { HandoffError=LOCTEXT("AccountHandoff0", "This account setup is unavailable."); return false; }

		// The account button is explicit authorization to prepare this exact managed
		// adapter. Registry selection works without a previously installed agent or
		// online catalog; the runtime's built-in managed specs own installation.
		auto FindManaged = [&RegistryId]() -> FString
		{
			const auto* Settings = UACPSettings::Get();
			return Settings ? ResolveNativeManagedAccountAgent(RegistryId, FACPAgentManager::Get().GetAllAgentConfigs(), Settings->InstalledAgentIds) : FString();
		};
		FString AgentName = FindManaged();
		if (AgentName.IsEmpty())
		{
			FString Error;
			if (!NeoStackAgentSetup::SetRegistryAgentEnabled(RegistryId, true, Error))
			{ HandoffError = FText::FromString(Error.Left(512)); return false; }
			if (Self->bShuttingDown) return false; // Configuration callbacks may replace this view.
			AgentName = FindManaged();
		}
		if (AgentName.IsEmpty())
		{ HandoffError = LOCTEXT("AccountHandoff1", "This managed agent could not be prepared."); return false; }
		// Create the owned native session directly. Its existing runtime status,
		// cancellation and advertised sign-in actions own all subsequent work.
		if (Self->StartNewChat(AgentName, RegistryId == TEXT("codex-acp") ? TEXT("chat-gpt") : FString()))
		{
			Self->PendingAccountSignIn = Self->SelectedSession;
			Self->PendingAccountSignInPage = Self->PageGeneration;
			Self->QueueUiUpdate();
			return true;
		}
		HandoffError = LOCTEXT("AccountHandoff2", "The agent session could not be started.");
		return false;
}

TSharedRef<SWidget> SNativeChatPreview::BuildFirstUse()
{
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	const auto Current = TAttribute<bool>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self && Self->IsFirstUse(); });
	if (FirstUse) ShutdownNativeChatFirstUse(FirstUse.ToSharedRef());
	if (!OnboardingJourney) OnboardingJourney = bPersistOnboarding ? OpenPersistentNativeOnboardingJourney()
		: CreateNativeOnboardingJourney(CaptureNativeOnboardingProject());
	FNativeOnboardingActions JourneyActions;
	JourneyActions.UseNativeAgent = FOnNativeOnboardingAgent::CreateLambda([Weak](const FString& RegistryId,FText& Error)
	{ const auto Self=Weak.Pin(); return Self && Self->IsFirstUse() && Self->StartNativeAccount(RegistryId,Error); });
	FirstUse = BuildNativeChatFirstUse(Current,
		520.f, // First-use measures its own viewport; transcript batching does not govern onboarding width.
		[Weak](TAttribute<bool> CurrentVisit) -> TSharedRef<SWidget>
		{
			const auto Self = Weak.Pin(); if (!Self || !Self->IsFirstUse() || !CurrentVisit.Get(false)) return SNullWidget::NullWidget;
			return BuildNativeNewChatMenu(FACPAgentManager::Get().GetAllAgentConfigs(), Self->GetSetupIntent(),
				FSimpleDelegate::CreateLambda([Weak, CurrentVisit] { if (const auto Owner = Weak.Pin()) if (Owner->IsFirstUse() && CurrentVisit.Get(false)) Owner->OpenSettings(); }), CurrentVisit);
		},
		FSimpleDelegate::CreateLambda([Weak] { if (const auto Self = Weak.Pin()) if (Self->IsFirstUse()) Self->OpenSettings(nullptr, "MCP"); }), OnboardingJourney, MoveTemp(JourneyActions),
		[Weak](TAttribute<bool> Visit, TAttribute<float> Width) -> TSharedRef<SWidget>
		{
			const auto Self=Weak.Pin(); if (!Self || !Self->IsFirstUse() || !Visit.Get(false)) return SNullWidget::NullWidget;
			const auto Choices=NativeAgentChoices(FACPAgentManager::Get().GetAllAgentConfigs(),FACPRegistryClient::Get().GetAgents(),FACPRegistryClient::GetCurrentPlatformKey());
			return BuildNativeAgentChoice(Choices,[Weak,Visit](const FNativeAgentChoice& Choice,FString& Error)
			{
				const auto Owner=Weak.Pin(); if (!Owner || !Owner->IsFirstUse() || !Visit.Get(false)) return false;
				if (!Choice.bRegistry)
				{
					FACPAgentConfig CurrentConfig;
					if (!FACPAgentManager::Get().GetAgentConfig(Choice.AgentName,CurrentConfig)
						|| CurrentConfig.RegistryId != Choice.RegistryId) { Error=LOCTEXT("ThisAgentChangedChooseItAgaindb9fdc", "This agent changed. Choose it again.").ToString(); return false; }
					if (CurrentConfig.Status == EACPAgentStatus::Available)
					{ if (Owner->StartNewChat(Choice.AgentName)) return true; Error=LOCTEXT("TheAgentSessionCouldNotBeStarted15b3b4", "The agent session could not be started.").ToString(); return false; }
					const auto Intent=Owner->GetSetupIntent(); Intent->ChooseAgent(Choice.AgentName);
					if (Intent->HasTarget() && Intent->IsTargetCurrent()) return true;
					Error=LOCTEXT("ThisAgentSSetupCouldNotBeOpenedbfc28c", "This agent's setup could not be opened.").ToString(); return false;
				}
				const auto* Catalog=FACPRegistryClient::Get().FindAgent(Choice.RegistryId);
				if (!NeoStackAgentSetup::IsRegistryAgentLaunchable(Choice.RegistryId,Catalog,FACPRegistryClient::GetCurrentPlatformKey()))
				{ Error=LOCTEXT("ThisAgentIsNoLongerSupportedOnThisPlatform2ee8ee", "This agent is no longer supported on this platform.").ToString(); return false; }
				const auto* Settings=UACPSettings::Get();
				if (!Settings || !Settings->InstalledAgentIds.Contains(Choice.RegistryId))
					if (!NeoStackAgentSetup::SetRegistryAgentEnabled(Choice.RegistryId,true,Error)) return false;
				if (!Owner->IsFirstUse() || !Visit.Get(false)) return false;
				FString AgentName;
				for (const auto& Config:FACPAgentManager::Get().GetAllAgentConfigs())
					if (Config.RegistryId==Choice.RegistryId && !Config.bIsBuiltIn && Config.GatewayProviderId.IsEmpty() && Config.ExecutablePath.IsEmpty())
					{ if (!AgentName.IsEmpty()) { Error=LOCTEXT("ThisAgentHasConflictingConfigurations5c816a", "This agent has conflicting configurations.").ToString(); return false; } AgentName=Config.AgentName; }
				if (AgentName.IsEmpty()) { Error=LOCTEXT("TheSelectedAgentCouldNotBePrepared1268cc", "The selected agent could not be prepared.").ToString(); return false; }
				if (!Owner->StartNewChat(AgentName)) { Error=LOCTEXT("TheAgentSessionCouldNotBeStarted15b3b4", "The agent session could not be started.").ToString(); return false; }
				return true;
			},Visit,Width);
		});
	return FirstUse.ToSharedRef();
}

TSharedRef<SWidget> SNativeChatPreview::BuildSidebar()
{
	const auto& Style = FNativeChatStyle::Get();
	return SNew(SBorder).BorderImage(&Style.Sidebar).Padding(FMargin(6))
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(4, 2, 4, 6)
		[SNew(STextBlock).Text(LOCTEXT("ChatsHeading", "Chats")).Font(Style.StrongFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
		[SAssignNew(HistorySearch, SSearchBox).HintText(LOCTEXT("SearchSessions", "Search chats"))
			.OnTextChanged_Lambda([this](const FText& Text)
			{
				SessionFilter = Text.ToString(); HistoryOffset = 0; ++HistoryGeneration;
				bHistoryQueryPending = true; HistoryQueryDue = FPlatformTime::Seconds() + 0.2;
				FilterSessions(); QueueUiUpdate();
			})]
		+ SVerticalBox::Slot().FillHeight(1)
		[SNew(SOverlay)
			+ SOverlay::Slot()
			[SAssignNew(SessionList, SListView<TSharedPtr<FSessionItem>>).ListViewStyle(&Style.HistoryList).ListItemsSource(&FilteredSessions)
				.SelectionMode(ESelectionMode::Single).WheelScrollMultiplier(48.0f)
				.OnContextMenuOpening_Lambda([this] { return BuildViewMenu(); })
				.OnGenerateRow(this, &SNativeChatPreview::GenerateSessionRow)
				.OnSelectionChanged(this, &SNativeChatPreview::SelectSession)]
			+ SOverlay::Slot().VAlign(VAlign_Top).Padding(6, 12)
			[SNew(STextBlock).Text(LOCTEXT("NoChats", "No chats found")).Font(Style.LabelFont)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([this] { return FilteredSessions.IsEmpty() && !bHistoryQueryFailed && !bHistoryQueryPending && !HistoryQuery.IsValid() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })]]
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(STextBlock).Text_Lambda([this] { return bHistoryQueryPending || HistoryQuery.IsValid() ? LOCTEXT("LoadingSessionList", "Loading saved chats…") : HistoryStatus; }).Font(Style.LabelFont)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground()).AutoWrapText(true)
			.Visibility_Lambda([this] { return !bHistoryQueryPending && !HistoryQuery.IsValid() && HistoryStatus.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })]
		+ SVerticalBox::Slot().AutoHeight().Padding(6, 2)
		[SNew(SButton).Text(LOCTEXT("RetrySavedChats", "Retry loading chats"))
			.Visibility_Lambda([this] { return bHistoryQueryFailed ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsEnabled_Lambda([this] { return !bHistoryQueryPending && !HistoryQuery.IsValid(); })
			.OnClicked_Lambda([this]
			{
				HistoryOffset=0; ++HistoryGeneration; bHistoryQueryPending=true; bHistoryQueryFailed=false;
				HistoryQueryDue=0; QueueUiUpdate(); return FReply::Handled();
			})]
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButtonLabelAndIcon").ContentPadding(FMargin(6, 3))
			.Text(LOCTEXT("MoreChats", "More chats")).TextStyle(FAppStyle::Get(), "SmallButtonText")
			.Visibility_Lambda([this] { return bHistoryHasMore ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsEnabled_Lambda([this] { return !bHistoryQueryFailed && !bHistoryQueryPending && !HistoryQuery.IsValid(); })
			.OnClicked_Lambda([this] { HistoryOffset += 50; bHistoryQueryPending = true; QueueUiUpdate(); return FReply::Handled(); })]
	];
}

TSharedRef<ITableRow> SNativeChatPreview::GenerateSessionRow(TSharedPtr<FSessionItem> Item, const TSharedRef<STableViewBase>& Owner)
{
	const auto& Style = FNativeChatStyle::Get();
	return SNew(STableRow<TSharedPtr<FSessionItem>>, Owner).Padding(FMargin(6, 5))
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Text_Lambda([Item] { return Item->DisplayTitle; })
				.ToolTipText_Lambda([Item] { return Item->Tooltip; })
				.Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4,0,0,0)
			[SNew(SBox).WidthOverride(8).HeightOverride(8).Tag("NativeChat.SessionSignal")
				.Visibility_Lambda([Item] { return Item->Signal == ENativeSessionSignal::None ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
				[SNew(SImage).Image(&Style.SignalDot).ColorAndOpacity_Lambda([Item] { return FSlateColor(NativeSessionSignalColor(Item->Signal)); })]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4,0)
			[SNew(STextBlock).Text_Lambda([Item] { return Item->StateLabel; }).Font(Style.LabelFont)
				.ColorAndOpacity_Lambda([Item] { return Item->Signal == ENativeSessionSignal::None ? FSlateColor::UseSubduedForeground() : FSlateColor(NativeSessionSignalColor(Item->Signal)); })]]
		// Which agent ran the chat, and on which model when the chat recorded one.
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 1, 0, 0)
		[SNew(STextBlock).Tag("NativeChat.SessionSource").Text_Lambda([Item] { return Item->Source; })
			.ToolTipText_Lambda([Item] { return Item->Tooltip; })
			.Font(Style.CaptionFont).ColorAndOpacity(FSlateColor::UseSubduedForeground()).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			.Visibility_Lambda([Item] { return Item->Source.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })]
	];
}

TSharedRef<SWidget> SNativeChatPreview::BuildConversation()
{
	const auto& Style = FNativeChatStyle::Get();
	if (!IsMatchedFixture())
	{
		PlanGoal = BuildNativePlanGoal();
		RemoteStatus = BuildNativeRemoteStatus(FNativeRemoteStopRequested::CreateSPLambda(this, [this](const FString& Id)
		{
			if (!bShuttingDown && !bDemo && SelectedSession == Id)
				RunSessionAction(ENativeSessionAction::StopRemoteControl, Id, CachedChatTitle.ToString());
		}));
	}
	TSharedRef<SWidget> Content = SNew(SVerticalBox).IsEnabled_Lambda([this] { return !bNarrow || !bHistoryDrawerOpen; })
		+ SVerticalBox::Slot().FillHeight(1)
		[SNew(SOverlay)
			+ SOverlay::Slot()
			[SAssignNew(Transcript, SNativeTranscript).Tag("NativeChat.Transcript").ListViewStyle(&Style.TranscriptList).ListItemsSource(&Rows).WheelScrollMultiplier(96.0f)
				.SelectionMode(ESelectionMode::None).OnGenerateRow(this, &SNativeChatPreview::GenerateRow)
				.OnListViewScrolled_Lambda([this](double Offset)
				{
					// SetScrollOffset fires before scrollbar geometry updates. Stop
					// following immediately when the reader leaves the streaming tail.
					// SListView also emits this delegate for geometry/backfill.
					// Only actual input may abandon or resume following the tail.
					if (!bRestoringScroll && Transcript->IsScrollInput())
					{
						if (Offset < LastObservedScrollOffset - 0.000001) bFollowLatest = false;
						FollowCheckFrame = GFrameCounter + 2;
						QueueUiUpdate();
					}
					LastObservedScrollOffset = Offset;
				})]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(20)
			[SNew(SVerticalBox).Visibility_Lambda([this] { return Rows.IsEmpty() && !IsFirstUse() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[SNew(STextBlock).Text_Lambda([this] { return bHistoryReadFailed || bTranscriptPreparationFailed ? LOCTEXT("FailedChatHeading", "Could not load this chat") : IsPreparingTranscript() || bStoredPagePending || HistoryPage.IsValid() ? LOCTEXT("LoadingChatHeading", "Loading conversation…") : LOCTEXT("EmptyHeading", "What are you working on?"); }).Font(FNativeChatStyle::Font(12, true))
					.Justification(ETextJustify::Center).AutoWrapText(false).WrapTextAt_Lambda([this] { return FMath::Min(WrapWidth, 440.0f); })]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 6)
				[SNew(STextBlock).Text_Lambda([this] { return bHistoryReadFailed || bTranscriptPreparationFailed ? LOCTEXT("FailedChatHint", "Retry loading your saved messages below.") : IsPreparingTranscript() || bStoredPagePending || HistoryPage.IsValid() ? LOCTEXT("LoadingChatHint", "Your saved messages will appear here.") : SelectedSession.IsEmpty() ? LOCTEXT("EmptyStart", "Choose New chat to get started.") : LOCTEXT("EmptyPrompt", "Ask a question or attach project context below."); })
					.Font(Style.LabelFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					// Centered auto-sized children cannot provide a stable wrapping
					// width. Use the known transcript width to avoid iterative shrink.
					.Justification(ETextJustify::Center).AutoWrapText(false).WrapTextAt_Lambda([this] { return FMath::Min(WrapWidth, 440.0f); })]]
			+ SOverlay::Slot().Padding(20)[BuildFirstUse()]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0, 8)
		[SNew(SHorizontalBox).Visibility_Lambda([this] { return bHistoryReadFailed || bTranscriptPreparationFailed || (!bFollowLatest && !Rows.IsEmpty() && (HasNewerMessages() || Transcript->GetScrollDistanceRemaining().Y > 0.001f)) ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SButton).ButtonStyle(&Style.FloatingButton).ContentPadding(FMargin(12, 6))
				.Text(LOCTEXT("Newer", "Newer messages")).TextStyle(FAppStyle::Get(), "SmallButtonText")
				.Visibility_Lambda([this] { return HasNewerMessages() ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsEnabled_Lambda([this] { return !HistoryPage.IsValid() && !bStoredPagePending; })
				.OnClicked_Lambda([this] { return PageMessages(1); })]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4,0)
			[SNew(SButton).Tag("NativeChat.Latest").ButtonStyle(&Style.FloatingButton).ContentPadding(FMargin(12, 6))
				.Text_Lambda([this] { return bHistoryReadFailed || bTranscriptPreparationFailed ? LOCTEXT("RetryHistory", "Retry loading messages") : LOCTEXT("Latest", "Jump to latest"); })
				.TextStyle(FAppStyle::Get(), "SmallButtonText")
				.OnClicked(this, &SNativeChatPreview::JumpToLatest)]]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8, 0)
		// The agent is blocked until a pending question or permission is answered,
		// so it may take close to half the panel; a multi-question form in a
		// 200-unit strip read as a cut-off UI.
		[SNew(SBox).MaxDesiredHeight_Lambda([this] { return HasPendingInteraction() ? FMath::Clamp(PanelHeight * 0.45f, 24.0f, 480.0f) : FMath::Clamp(PanelHeight * 0.25f, 24.0f, 200.0f); })
			[SNew(SScrollBox).Orientation(Orient_Vertical)
				.ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll).NavigationScrollPadding(4)
				+ SScrollBox::Slot()[SAssignNew(PermissionBox, SVerticalBox).Tag("NativeChat.Permissions")]]]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8, 0)
		[SNew(SBox).MinDesiredHeight(22).WidthOverride_Lambda([this] { return WrapWidth + 16; }).VAlign(VAlign_Center)
			.Visibility_Lambda([this] { return IsFirstUse() ? EVisibility::Collapsed : EVisibility::Visible; })
			[SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[SNew(STextBlock).Tag("NativeChat.Status").Text_Lambda([this] { return CachedStatusLabel; }).ToolTipText_Lambda([this] { return CachedStatus; })
					.Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.ColorAndOpacity_Lambda([this] { return bPersistenceFailed ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })]
				+ SHorizontalBox::Slot().AutoWidth().Padding(8,0,0,0)
				[SNew(SBox).Visibility_Lambda([this] { return bPersistenceFailed ? EVisibility::Visible : EVisibility::Collapsed; })
					[MakeNativeDesignAction({LOCTEXT("RetryHistorySave", "Retry save"), LOCTEXT("RetryHistorySaveHint", "Retry saving this chat's unsaved history."),
						FOnClicked::CreateSPLambda(this, [this]
						{
							FACPSessionManager::Get().RetrySessionPersistence(SelectedSession);
							RefreshComposerState(); QueueUiUpdate(); return FReply::Handled();
						}), true, ENativeDesignEmphasis::Secondary, ENativeDesignIcon::None, TEXT("NativeChat.RetrySave")})]]]]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8, 4, 8, 0)
		[SNew(SBox).WidthOverride_Lambda([this] { return WrapWidth + 16; })
			[SAssignNew(SignInCard, SNativeChatSignInCard)
				.View_Lambda([this] { return CurrentSignInView(); })
				.OnSignIn_Lambda([this]
				{
					const FSignInCardView View = CurrentSignInView();
					if (!View.bVisible || View.bRunning) return;
					if (const auto* Session = FACPSessionManager::Get().GetActiveSession(SelectedSession))
					{
						const FString& Agent = Session->Metadata.AgentName;
						OpenAuthOptions(SelectedSession, Agent, LOCTEXT("SignInToContinue", "Sign in to continue"),
							PreferredSignInMethod(FRuntimeHostSessionBridge::ProviderIdForAgent(Agent)));
					}
				})
				.OnOpenUrl_Lambda([](const FString& Url)
				{
					// The default-browser handoff: Unreal resolves the user's
					// registered browser, so the page opens where they signed in.
					FString Error; NeoStackUrl::Open(Url, &Error);
				})
				.OnSubmitCode_Lambda([this](const FString& Code, FText& OutError)
				{
					SubmitSignInCode(Code, OutError);
					return OutError.IsEmpty();
				})]]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8, 0)
		[SNew(SBox).WidthOverride_Lambda([this] { return WrapWidth + 16; })[RemoteStatus ? RemoteStatus.ToSharedRef() : SNullWidget::NullWidget]]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8, 0)
		[SNew(SBox).WidthOverride_Lambda([this] { return WrapWidth + 16; })[PlanGoal ? PlanGoal.ToSharedRef() : SNullWidget::NullWidget]]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(8, 4, 8, 12)
		[SNew(SBox).Tag("NativeChat.ComposerRegion").WidthOverride_Lambda([this] { return WrapWidth + 16; })
			// Setup owns this empty-chat space. Keep the composer instance and
			// draft, then reveal it immediately when a real chat is selected.
			.Visibility_Lambda([this] { return IsFirstUse() ? EVisibility::Collapsed : EVisibility::Visible; })
			[SNew(SNativeAttachmentDropTarget).Tag("NativeChat.FileDrop")
				.CaptureTarget(FNativeAttachmentTargetCapture::CreateSP(this, &SNativeChatPreview::CaptureAttachmentTarget))
				.IsCurrent(FNativeAttachmentTargetValidation::CreateSP(this, &SNativeChatPreview::IsAttachmentTargetCurrent))
				.OnCompleted(FNativeAttachmentIngressCompleted::CreateSP(this, &SNativeChatPreview::ShowAttachmentIngress))
				.OnAssetsCompleted(FNativeAssetReferenceIngressCompleted::CreateSP(this, &SNativeChatPreview::ShowAssetIngress))
				[BuildComposer()]]];
	Transcript->SetWheelLayoutStamp(FNativeWheelLayoutStampGetter::CreateSPLambda(this, [this]
	{
		return FNativeWheelLayoutStamp{Presentation.GetGeometryRevision(), WrapWidth, ReadingTextSize, CodeTextSize, DisplayedGeometryRevision};
	}));
	return Content;
}

TSharedRef<SWidget> SNativeChatPreview::BuildAttachmentMenu()
{
	FMenuBuilder Menu(true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("AttachFile", "Attach files…"), FText(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this] { AttachFiles(); })));
	Menu.AddMenuEntry(LOCTEXT("AttachAsset", "Attach selected assets"), FText(), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this, [this] { AttachSelectedAssets(); })));
	return Menu.MakeWidget();
}

TSharedRef<SWidget> SNativeChatPreview::BuildComposer()
{
	if (!IsMatchedFixture()) UsageIndicator = BuildNativeUsageIndicator();
	if (!IsMatchedFixture()) LicenceChip = BuildNativeLicenceChip(FSimpleDelegate::CreateSPLambda(this, [this] { OpenSettings(nullptr, TEXT("Account")); }));
	const auto& Style = FNativeChatStyle::Get();
	auto ComposerRoot = SNew(SBorder).Tag("NativeChat.Composer").Padding(6)
		.BorderImage_Lambda([this] { const auto& Style = FNativeChatStyle::Get(); return Composer && Composer->HasKeyboardFocus() ? &Style.ComposerFocused : &Style.Composer; })
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[SAssignNew(ContextPickerSlot, SBox)]
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SBox).MaxDesiredHeight_Lambda([this] { return FMath::Clamp(PanelHeight * 0.12f, 24.0f, 100.0f); })
			[SAssignNew(ComposerAccessoryScroll, SScrollBox).Style(&FNativeChatStyle::Get().ComposerScroll)
				.ScrollBarThickness(FVector2D(4, 4)).ScrollWhenFocusChanges(EScrollWhenFocusChanges::InstantScroll).NavigationScrollPadding(4)
				+ SScrollBox::Slot()
				[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(AttachmentBox, SWrapBox).Tag("NativeChat.Attachments").UseAllottedSize(true)]
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(CompletionBox, SVerticalBox).Tag("NativeChat.Completions")]
					+ SVerticalBox::Slot().AutoHeight()
					[SNew(SHorizontalBox).Tag("NativeChat.PromptRecall")
						.Visibility_Lambda([this] { return PromptRecall.HasParkedDraft() ? EVisibility::Visible : EVisibility::Collapsed; })
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
						[SNew(STextBlock).Font(Style.LabelFont).AutoWrapText(true)
							.Text(LOCTEXT("RecallingPrompt", "Recent loaded prompt · Esc restores your draft"))]
						+ SHorizontalBox::Slot().AutoWidth()
						[SNew(SButton).ButtonStyle(&Style.QuietButton).ContentPadding(FMargin(4, 2))
							.Text(LOCTEXT("RestorePromptDraft", "Restore draft"))
							.OnClicked_Lambda([this] { RestoreRecalledDraft(); return FReply::Handled().SetUserFocus(Composer.ToSharedRef(), EFocusCause::SetDirectly); })]]]]]
		+ SVerticalBox::Slot().AutoHeight().Padding(2, 2, 2, 4)
		[SNew(SBox).MinDesiredHeight(32).MaxDesiredHeight_Lambda([this] { return FMath::Clamp(PanelHeight * 0.15f, 32.0f, 120.0f); })
			[SAssignNew(Composer, SNativeComposerText).Font(FNativeChatStyle::ReadingFont(ReadingTextSize)).AutoWrapText(true)
				.AllowContextMenu(!IsMatchedFixture())
				.HintText(LOCTEXT("PromptHint", "Ask about your project…"))
				.OnTextChanged_Lambda([this](const FText& Text) { ++ContextDraftRevision; RefreshComposerState(); if (!bApplyingRecall) RefreshCompletions(Text); RefreshContextPicker(); if (PendingTypography.IsSet()) QueueUiUpdate(); })
				.OnCursorMoved(SMultiLineEditableText::FOnCursorMoved::CreateSPLambda(this, [this](const FTextLocation&) { RefreshContextPicker(); }))
				.OnKeyDownHandler_Lambda([this](const FGeometry&, const FKeyEvent& Event)
				{
					return HandleComposerKey(Event);
				})]]
		+ SVerticalBox::Slot().AutoHeight()
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SComboButton).ComboButtonStyle(&Style.ComboButton).HasDownArrow(false)
				.ContentPadding(FMargin(4)).MenuPlacement(MenuPlacement_AboveAnchor).ToolTipText(LOCTEXT("AttachTip", "Attach files or selected assets"))
				.IsEnabled_Lambda([this] { return !IsMatchedFixture() && !bDemo && !SelectedSession.IsEmpty(); })
				.OnGetMenuContent(this, &SNativeChatPreview::BuildAttachmentMenu)
				.AccessibleText(LOCTEXT("AttachAccessible", "Attach files or selected assets"))
				.ButtonContent()[SNew(SBox).WidthOverride(18).HeightOverride(18).HAlign(HAlign_Center).VAlign(VAlign_Center)[ChatIcon("Icons.Plus")]]]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 6, 0)
			[SNew(SComboButton).Tag("NativeChat.Options").ComboButtonStyle(&Style.ComboButton).HAlign(HAlign_Fill)
				.ContentPadding(FMargin(4, 2)).MenuPlacement(MenuPlacement_AboveAnchor)
				.IsEnabled_Lambda([this] { return !bDemo; }).OnGetMenuContent(this, &SNativeChatPreview::BuildOptionsMenu)
				.ToolTipText(this, &SNativeChatPreview::OptionsLabel)
				.ButtonContent()[SNew(STextBlock).Text(this, &SNativeChatPreview::OptionsLabel).Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[LicenceChip ? LicenceChip.ToSharedRef() : SNullWidget::NullWidget]
			+ SHorizontalBox::Slot().AutoWidth()
			[UsageIndicator ? UsageIndicator.ToSharedRef() : SNullWidget::NullWidget]
			+ SHorizontalBox::Slot().AutoWidth()
			[SNew(SBox).WidthOverride(30).HeightOverride(30)
				[SNew(SButton).Tag("NativeChat.Send").ButtonStyle(&Style.SendButton).ContentPadding(0).HAlign(HAlign_Center).VAlign(VAlign_Center)
					.AccessibleText_Lambda([this] { return !bViewingStored && IsBusy() ? LOCTEXT("Stop", "Stop") : (bViewingStored || bNeedsResume) ? LOCTEXT("ContinueChat", "Resume") : LOCTEXT("Send", "Send"); })
					.ToolTipText_Lambda([this] { return !bViewingStored && IsBusy() ? LOCTEXT("StopTip", "Stop the current response") : (bViewingStored || bNeedsResume) ? LOCTEXT("ResumeTip", "Reconnect this agent. Your draft will be kept.") : bEnterToSend ? LOCTEXT("SendEnterTip", "Send (Enter). Shift+Enter for a new line.") : LOCTEXT("SendCtrlTip", "Send (Ctrl/Cmd+Enter). Enter for a new line."); })
					.IsEnabled_Lambda([this] { return !IsMatchedFixture() && ((!bViewingStored && IsBusy()) || CanSend()); })
					.OnClicked_Lambda([this] { return !bViewingStored && IsBusy() ? Stop() : Send(); })
					[SNew(SImage).DesiredSizeOverride(FVector2D(18, 18)).ColorAndOpacity(FSlateColor::UseForeground())
						.Image_Lambda([this] { return FNativeChatStyle::ComposerActionIcon(!bViewingStored && IsBusy(), bViewingStored || bNeedsResume); })]]]
		]
	];
	Composer->ContextChanged = FSimpleDelegate::CreateSP(this, &SNativeChatPreview::RefreshContextPicker);
	InitializeContextPicker(GetBackgroundJobs());
	return ComposerRoot;
}

FReply SNativeChatPreview::ToggleHistory()
{
	if (bNarrow) bHistoryDrawerOpen = !bHistoryDrawerOpen;
	else
	{
		FString Error;
		if (!SetNativeChatPreferenceChecked(ENativeChatPreference::ShowHistory,!bShowHistory,Error))
			SetNotice(FText::FromString(Error));
	}
	QueueUiUpdate();
	return FReply::Handled().SetUserFocus(IsHistoryVisible() ? StaticCastSharedRef<SWidget>(HistorySearch.ToSharedRef()) : StaticCastSharedRef<SWidget>(Composer.ToSharedRef()), EFocusCause::SetDirectly);
}

void SNativeChatPreview::ReloadPreferences()
{
	FNativeChatPreferences Preferences; FString Error;
	if (!LoadNativeChatPreferences(Preferences,Error)) { SetNotice(FText::FromString(Error)); return; }
	const bool bHistoryHadFocus=HistoryPanel && HistoryPanel->HasFocusedDescendants();
	bEnterToSend=Preferences.bEnterToSend; bShowHistory=Preferences.bShowHistory;
	PendingTypography = Preferences; ApplyPendingTypography();
	if (bHistoryHadFocus && !IsHistoryVisible()) FSlateApplication::Get().SetKeyboardFocus(HistoryToggle,EFocusCause::SetDirectly);
	QueueUiUpdate();
}

FReply SNativeChatPreview::CloseHistoryDrawer()
{
	bHistoryDrawerOpen = false;
	QueueUiUpdate();
	return FReply::Handled().SetUserFocus(HistoryToggle.ToSharedRef(), EFocusCause::SetDirectly);
}

FReply SNativeChatPreview::OnPreviewKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (IsMatchedFixture())
	{
		const bool Modified = Event.IsControlDown() || Event.IsCommandDown();
		if ((Modified && (Event.GetKey() == EKeys::C || Event.GetKey() == EKeys::X || Event.GetKey() == EKeys::V || Event.GetKey() == EKeys::Insert))
			|| (Event.IsShiftDown() && (Event.GetKey() == EKeys::Insert || Event.GetKey() == EKeys::Delete))) return FReply::Handled();
		return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
	}
	if (Composer && Composer->HasKeyboardFocus() && Composer->IsComposing()) return FReply::Unhandled();
	if (Event.GetKey() == EKeys::F && (Event.IsControlDown() || Event.IsCommandDown()) && Event.IsShiftDown() && !Event.IsAltDown() && !Event.IsRepeat())
	{ SearchSavedHistory(); return FReply::Handled(); }
	if (LoadedSearch && Event.GetKey() == EKeys::F && (Event.IsControlDown() || Event.IsCommandDown())
		&& !Event.IsAltDown() && !Event.IsShiftDown() && !Event.IsRepeat())
	{
		if (bHistoryDrawerOpen) CloseHistoryDrawer();
		OpenNativeLoadedSearch(LoadedSearch.ToSharedRef());
		return FReply::Handled();
	}
	if (Composer && Composer->HasKeyboardFocus() && Event.GetKey() == EKeys::Escape && (!Completions.Matches.IsEmpty() || Completions.IsSearching()
		|| (ContextPicker && ContextPicker->GetVisibility() != EVisibility::Collapsed))
		&& !Event.IsAltDown() && !Event.IsShiftDown() && !Event.IsControlDown() && !Event.IsCommandDown())
	{
		return HandleComposerKey(Event);
	}
	if (Event.GetKey() == EKeys::Escape && bHistoryDrawerOpen) return CloseHistoryDrawer();
	if (!Event.IsRepeat() && !Event.IsAltDown() && !Event.IsShiftDown())
	{
		if (Event.GetKey() == EKeys::Comma && (Event.IsControlDown() || Event.IsCommandDown()))
		{ OpenSettings(); return FReply::Handled(); }
		if (Event.GetKey() == EKeys::F2 && !Event.IsControlDown() && !Event.IsCommandDown() && !bDemo && !SelectedSession.IsEmpty())
		{ RunSessionAction(ENativeSessionAction::Rename,SelectedSession,CachedChatTitle.ToString()); return FReply::Handled(); }
	}
	if (Event.GetKey() == EKeys::H && (Event.IsControlDown() || Event.IsCommandDown()) && !Event.IsAltDown()) return ToggleHistory();
	return SCompoundWidget::OnPreviewKeyDown(Geometry, Event);
}

void SNativeChatPreview::CacheChatTitle()
{
	if (bDemo) CachedChatTitle = LOCTEXT("DemoTitle", "Local demo");
	else if (const auto* Item = Sessions.FindByPredicate([this](const auto& Session) { return Session->Id == SelectedSession; }))
		CachedChatTitle = ((*Item)->Title.IsEmpty() ? LOCTEXT("NewChat009bf6", "New chat") : FText::FromString((*Item)->Title));
	else CachedChatTitle = LOCTEXT("ChatTitle", "NeoStack");
}

void SNativeChatPreview::RefreshAvailableAgents()
{
	TArray<FString> Available;
	for (const FACPAgentConfig& Config : FACPAgentManager::Get().GetAllAgentConfigs())
	{
		if (Config.Status == EACPAgentStatus::Available) Available.Add(Config.AgentName);
	}
	if (SelectedAgent && Available.Contains(*SelectedAgent)) return;
	Available.Sort();
	SelectedAgent.Reset();
	if (!Available.IsEmpty()) SelectedAgent = MakeShared<FString>(Available[0]);
}

void SNativeChatPreview::Construct(const FArguments& Args)
{
	bPersistOnboarding = Args._PersistOnboarding;
#if WITH_DEV_AUTOMATION_TESTS
	if (Args._MatchedContext)
	{
		const auto& Context = *Args._MatchedContext;
		check(Context.Manager && !Context.SessionId.IsEmpty());
		bMatchedFixture = true;
		SnapshotManagerForTest = Context.Manager;
		SelectedSession = Context.SessionId;
		ReadingTextSize = FMath::Clamp(Context.ReadingTextSize, 9, 12);
		CodeTextSize = FMath::Clamp(Context.CodeTextSize, 8, 11);
		bFollowLatest = Context.bFollowLatest;
		bSessionsDirty = bOptionsDirty = bHistoryQueryPending = bShowHistory = false;
		bResetMessages = bReloadWindow = true;
		PromptRecall.Reset(SelectedSession, PageGeneration);
		SnapshotManagerForTest->OnSessionMessageChanged.AddSP(this, &SNativeChatPreview::MarkChanged);
		CacheOptionsLabel();
		ChildSlot[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(0)[BuildConversation()]];
		FlushMessages(); RefreshComposerState(); QueueUiUpdate();
		return;
	}
#endif
	RefreshAvailableAgents();
	FNativeChatPreferences Preferences; FString PreferenceError;
	if (LoadNativeChatPreferences(Preferences,PreferenceError))
	{ bEnterToSend=Preferences.bEnterToSend; bShowHistory=Preferences.bShowHistory; ReadingTextSize=Preferences.ReadingTextSize; CodeTextSize=Preferences.CodeTextSize; }
	else Status=FText::FromString(PreferenceError);
	OnNativeChatPreferencesChanged().AddSP(this,&SNativeChatPreview::ReloadPreferences);
	const auto& Style = FNativeChatStyle::Get();
	ChildSlot
	[
		SNew(SBorder).BorderImage(&Style.Panel).Padding(0)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BuildHeader()]
			+ SVerticalBox::Slot().AutoHeight()[BuildLoadedSearchBar()]
			+ SVerticalBox::Slot().FillHeight(1)
			[
				// A source install has no agent runtime until it downloads one.
				// Until then the page below the header is the install step and
				// nothing else; the header, and with it Settings, stays live.
				SNew(SOverlay)
				+ SOverlay::Slot()
				[
					SNew(SHorizontalBox)
					.Visibility_Lambda([] { return FNativeRuntimeInstallService::Get().Blocks() ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible; })
					+ SHorizontalBox::Slot().AutoWidth()
					[SNew(SBox).WidthOverride_Lambda([this] { return !bNarrow && bShowHistory ? FNativeChatStyle::SidebarWidth : 0.0f; })]
					+ SHorizontalBox::Slot().FillWidth(1)[BuildConversation()]
				]
				+ SOverlay::Slot()
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "InvisibleButton").IsFocusable(false)
					.Visibility_Lambda([this] { return bNarrow && bHistoryDrawerOpen && !FNativeRuntimeInstallService::Get().Blocks() ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked(this, &SNativeChatPreview::CloseHistoryDrawer)
				]
				+ SOverlay::Slot().HAlign(HAlign_Left)
				[
					SAssignNew(HistoryPanel, SBox).Tag("NativeChat.History").WidthOverride(FNativeChatStyle::SidebarWidth)
					.Visibility_Lambda([this] { return IsHistoryVisible() && !FNativeRuntimeInstallService::Get().Blocks() ? EVisibility::Visible : EVisibility::Collapsed; })
					[BuildSidebar()]
				]
				+ SOverlay::Slot()
				[
					SNew(SBorder).Tag("NativeChat.RuntimeGate").BorderImage(&Style.Panel).Padding(0)
					.Visibility_Lambda([] { return FNativeRuntimeInstallService::Get().Blocks() ? EVisibility::Visible : EVisibility::Collapsed; })
					[BuildNativeRuntimeInstallPanel(FSimpleDelegate::CreateSPLambda(this, [this] { OpenSettings(); }))]
				]
			]
		]
	];

	// The step appears and lifts with the resolver's verdict, not with a frame.
	FNativeRuntimeInstallService::Get().OnChanged().AddSPLambda(this, [this] { QueueUiUpdate(); });
	auto& Manager = FACPSessionManager::Get();
	Manager.OnSessionMessageChanged.AddSP(this, &SNativeChatPreview::MarkChanged);
	Manager.OnActiveSessionsChanged.AddSPLambda(this, [this](const TArray<FString>&) { bSessionsDirty = true; QueueUiUpdate(); });
	Manager.OnSessionPersistenceChanged.AddSPLambda(this, [this](const FString& Id)
	{ if (Id == SelectedSession) RefreshComposerState(); bSessionsDirty = true; QueueUiUpdate(); });
	Manager.OnSessionSwitched.AddSPLambda(this, [this](const FString&, const FString& Id)
	{
		// External navigation (for example a completion notification) must select
		// the visible pane too. Ignore delayed events superseded by another switch.
		if (bShuttingDown || Id == SelectedSession || FACPSessionManager::Get().GetCurrentSessionId() != Id) return;
		RefreshSessions();
		if (const auto* Item = Sessions.FindByPredicate([&Id](const auto& Row) { return Row->Id == Id; }))
			SessionList->SetSelection(*Item);
	});
	auto& Hub = FACPAgentManager::Get();
	Hub.OnConfigurationChanged.AddSPLambda(this, [this] { UsagePillAgent.Reset(); RefreshAvailableAgents(); QueueUiUpdate(); });
	Hub.OnAgentStateChanged.AddSPLambda(this, [this](const FString& Id, const FString&, EACPClientState State, const FString& Message)
	{
		SessionFeedback.FindOrAdd(Id).ApplyState(State, Message);
		if (Id == SelectedSession && SessionFeedback[Id].IsConnecting()) StartReadinessFeedback();
		// Gateway chats have no prompt-complete event; their turn ends when a busy chat goes idle.
		const bool bGatewayTurnEnded = BusySessions.Contains(Id) && (State == EACPClientState::Ready || State == EACPClientState::InSession)
			&& Id != SelectedSession && FChatSessionManager::Get().FindSession(Id).IsValid();
		if (State == EACPClientState::Prompting) { BusySessions.Add(Id); FinishedSessions.Remove(Id); }
		else if (State == EACPClientState::Error || State == EACPClientState::Disconnected || State == EACPClientState::Ready || State == EACPClientState::InSession) BusySessions.Remove(Id);
		if (bGatewayTurnEnded) FinishedSessions.Add(Id);
		if (State == EACPClientState::Disconnected || State == EACPClientState::Error)
		{
			if (PendingOption && PendingOption->SessionId == Id) PendingOption.Reset();
			Permissions.RemoveAll([&](const FPendingPermission& P) { return P.SessionId==Id; });
			Forms.RemoveAll([&](const FPendingForm& Form) { return Form.SessionId==Id; });
			RefreshPermissions();
		}

		if (Id == SelectedSession) bOptionsDirty = true;
		QueueUiUpdate();
	});
	Hub.OnAgentPromptComplete.AddSPLambda(this, [this](const FString& Id, const FString&, const FString& StopReason)
	{
		BusySessions.Remove(Id); SessionFeedback.FindOrAdd(Id).Complete();
		// A stopped turn did not finish anything.
		if (Id != SelectedSession && StopReason != TEXT("cancelled")) FinishedSessions.Add(Id);
		bSessionsDirty=true; RefreshComposerState(); QueueUiUpdate();
	});
	Hub.OnAgentError.AddSPLambda(this, [this](const FString& Id, const FString&, int32, const FString& Message)
	{
		BusySessions.Remove(Id); FinishedSessions.Remove(Id); SessionFeedback.FindOrAdd(Id).Fail(FText::FromString(Message), true);
		Permissions.RemoveAll([&](const FPendingPermission& P) { return P.SessionId == Id; });
		Forms.RemoveAll([&](const FPendingForm& Form) { return Form.SessionId == Id; });
		if (PendingOption && PendingOption->SessionId == Id) PendingOption.Reset();
		RefreshPermissions(); RefreshComposerState(); QueueUiUpdate();
	});
	Hub.OnAgentPermissionRequest.AddSPLambda(this, [this](const FString& Id, const FString& Agent, const FACPPermissionRequest& Request)
	{
		if (!Permissions.ContainsByPredicate([&](const FPendingPermission& P) { return P.SessionId == Id && P.Request.RequestId == Request.RequestId; }))
			Permissions.Add({Id, Agent, Request});
		BusySessions.Add(Id);
		RefreshPermissions(); RefreshComposerState();
	});
	Hub.OnAgentPermissionResolved.AddSPLambda(this, [this](const FString& Id, const FString&, const FString& RequestId, const FString&)
	{ Permissions.RemoveAll([&](const FPendingPermission& P) { return P.SessionId == Id && P.Request.RequestId == RequestId; }); RefreshPermissions(); });
	Hub.OnAgentElicitationRequest.AddSPLambda(this, [this](const FString& Id, const FString&, const FString& RequestId, const TSharedRef<FJsonObject>& Request)
	{ AddElicitation(Id,RequestId,Request); });
	Hub.OnAgentElicitationResolved.AddSPLambda(this, [this](const FString& Id, const FString&, const FString& RequestId)
	{ Forms.RemoveAll([&](const FPendingForm& Form) { return Form.SessionId == Id && Form.Id == RequestId; }); RefreshPermissions(); });
	Hub.OnAgentCommandsAvailable.AddSPLambda(this, [this](const FString& Id, const FString&, const TArray<FACPSlashCommand>& Commands)
	{ CommandsBySession.Add(Id, Commands); if (Id == SelectedSession) { RefreshCompletions(Composer->GetText()); QueueUiUpdate(); } });
	FACPAttachmentManager::Get().OnAttachmentsChanged.AddSPLambda(this, [this](const FString& Id) { if (Id == SelectedSession) { RefreshAttachments(); RefreshComposerState(); } });
	FACPAttachmentManager::Get().OnAttachmentRejected.AddSPLambda(this, [this](const FString& Id, const FString& Message) { SessionFeedback.FindOrAdd(Id).Fail(FText::FromString(Message)); RefreshStatus(); if (Id == SelectedSession) { RefreshComposerState(); QueueUiUpdate(); } });
	Hub.OnAgentConfigOptionsAvailable.AddSPLambda(this, [this](const FString& Id, const FString&, const TArray<TSharedPtr<FJsonValue>>&)
	{ if (Id == SelectedSession || (PendingOption && PendingOption->SessionId == Id)) { bOptionsDirty = true; QueueUiUpdate(); } });
	Hub.OnAgentModelsAvailable.AddSPLambda(this, [this](const FString& Id, const FString&, const FACPSessionModelState&)
	{
		// The bridge has just recorded this chat's model; the rail names it.
		bSessionsDirty = true;
		if (Id == SelectedSession || (PendingOption && PendingOption->SessionId == Id)) bOptionsDirty = true;
		QueueUiUpdate();
	});
	Hub.OnAgentModesAvailable.AddSPLambda(this, [this](const FString& Id, const FString&, const FACPSessionModeState&)
	{ if (Id == SelectedSession || (PendingOption && PendingOption->SessionId == Id)) { bOptionsDirty = true; QueueUiUpdate(); } });
	Hub.OnAgentModeChanged.AddSPLambda(this, [this](const FString& Id, const FString&, const FString&)
	{ if (Id == SelectedSession || (PendingOption && PendingOption->SessionId == Id)) { bOptionsDirty = true; QueueUiUpdate(); } });
	// Registry discovery also names stored chats' models, so the rail re-labels too.
	FChatModelRegistry::Get().OnChanged.AddSPLambda(this, [this](const FChatModelRegistryChange&) { bOptionsDirty = true; bSessionsDirty = true; QueueUiUpdate(); });
	// A chat the detached runtime kept running is live again after an editor
	// restart or a dropped connection: say so, and pick up its pending requests.
	FRuntimeHostSessionBridge::Get().OnInteractionResponseRejected.AddSPLambda(this, [this](const FString& Id, const FString& RequestId, const FString& Message)
	{
		if (bShuttingDown) return;
		// The request is still open in the runtime: unlock its prompt and say why.
		const FText Reason = Message.IsEmpty() ? LOCTEXT("ResponseRejected", "The agent did not accept the response. Try again.")
			: FText::Format(LOCTEXT("ResponseRejectedWhy", "The agent did not accept the response. Try again. ({Reason})"), FFormatNamedArguments{{TEXT("Reason"), FText::FromString(Message.Left(300))}});
		for (FPendingPermission& Pending : Permissions)
		{
			if (Pending.SessionId != Id || Pending.Request.RequestId != RequestId) continue;
			if (Pending.Decision) { Pending.Decision->bSubmitted = false; Pending.Decision->Status = Reason; }
			if (Pending.Form) StaticCastSharedPtr<SNativeChatForm>(Pending.Form)->ReopenForRetry(Reason);
		}
		for (const FPendingForm& Form : Forms)
			if (Form.SessionId == Id && Form.Id == RequestId) StaticCastSharedPtr<SNativeChatForm>(Form.Widget)->ReopenForRetry(Reason);
		QueueUiUpdate();
	});
	FRuntimeHostSessionBridge::Get().OnSessionReattached.AddSPLambda(this, [this](const FString& Id)
	{
		if (bShuttingDown) return;
		BusySessions.Remove(Id);
		bSessionsDirty = true;
		if (Id == SelectedSession)
		{
			SetNotice(LOCTEXT("ReconnectedNotice", "Reconnected. The agent kept working while the editor was away."));
			HydratePendingRequests();
			bOptionsDirty = true;
		}
		QueueUiUpdate();
	});
	RefreshSessions();
	RefreshAgentOptions();
	RefreshAttachments(); RefreshComposerState(); QueueUiUpdate();
}

SNativeChatPreview::~SNativeChatPreview()
{
	Shutdown();
}

void SNativeChatPreview::Shutdown()
{
	if (ContextPicker) ShutdownNativeContextPicker(ContextPicker.ToSharedRef());
	if (TranscriptHit) TranscriptHit->Shutdown();
	PendingHistorySearchMessage.Reset();
	if (LoadedSearch) ShutdownNativeLoadedSearchWidget(LoadedSearch.ToSharedRef());
	if (UsageIndicator) ShutdownNativeUsageIndicator(UsageIndicator.ToSharedRef());
	if (UsagePill) ShutdownNativeUsagePill(UsagePill.ToSharedRef());
	if (LicenceChip) ShutdownNativeLicenceChip(LicenceChip.ToSharedRef());
	if (RemoteStatus) ShutdownNativeRemoteStatus(RemoteStatus.ToSharedRef());
	if (SourceControlIndicator) ShutdownNativeSourceControlIndicator(SourceControlIndicator.ToSharedRef());
	if (PlanGoal) ShutdownNativePlanGoal(PlanGoal.ToSharedRef());
	if (FirstUse) ShutdownNativeChatFirstUse(FirstUse.ToSharedRef());
	if (bShuttingDown) return;
	bShuttingDown=true; bHistoryQueryPending=false; bStoredPagePending=false; bCanSend=false;
	for (const auto& Weak : ToolActionRows) if (auto Action = Weak.Pin()) ShutdownNativeToolActions(Action.ToSharedRef());
	ToolActionRows.Reset();
	ShutdownNativeHistorySearchForOwner(this);
#if WITH_DEV_AUTOMATION_TESTS
	Smoke.Reset();
#endif
	if (const auto Timer=UiWakeTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
	UiWakeTimer.Reset(); UiWakeSettlePasses=0; bDeferredPresentation=false;
	SettingsWindow.Reset(); SetupIntent.Reset();
	if (auto Window=AuthWindow.Pin()) { Window->SetContent(SNullWidget::NullWidget); Window->RequestDestroyWindow(); }
	AuthWindow.Reset();
	// No completion callbacks enter unloaded plugin code. Worker results are
	// consumed only by TickHistory, and bounded store queries finish before teardown.
	// Closing the panel invalidates interest immediately. The module-owned pool
	// joins workers at unload, before ChatStore shuts down.
	HistoryJobScope.Cancel();
	CancelTranscriptPreparation();
	RetireTranscriptView(Document,Presentation,Rows);
	HistoryQuery=TFuture<TOptional<FHistoryQueryResult>>(); HistoryPage=TFuture<TOptional<FHistoryPageResult>>();
	StoredMessages.Reset(); ++StoredWindowGeneration;
#if WITH_DEV_AUTOMATION_TESTS
	if (SnapshotManagerForTest) SnapshotManagerForTest->OnSessionMessageChanged.RemoveAll(this);
	if (bMatchedFixture) return;
#endif
	auto& Manager = FACPSessionManager::Get();
	Manager.OnSessionMessageChanged.RemoveAll(this);
	Manager.OnActiveSessionsChanged.RemoveAll(this);
	Manager.OnSessionPersistenceChanged.RemoveAll(this);
	Manager.OnSessionSwitched.RemoveAll(this);
	auto& Hub = FACPAgentManager::Get();
	Hub.OnConfigurationChanged.RemoveAll(this);
	Hub.OnAgentStateChanged.RemoveAll(this);
	Hub.OnAgentPromptComplete.RemoveAll(this);
	Hub.OnAgentError.RemoveAll(this);
	Hub.OnAgentPermissionRequest.RemoveAll(this);
	Hub.OnAgentPermissionResolved.RemoveAll(this);
	Hub.OnAgentElicitationRequest.RemoveAll(this);
	Hub.OnAgentElicitationResolved.RemoveAll(this);
	Hub.OnAgentCommandsAvailable.RemoveAll(this);
	FACPAttachmentManager::Get().OnAttachmentsChanged.RemoveAll(this);
	FACPAttachmentManager::Get().OnAttachmentRejected.RemoveAll(this);
	Hub.OnAgentConfigOptionsAvailable.RemoveAll(this);
	Hub.OnAgentModelsAvailable.RemoveAll(this);
	Hub.OnAgentModesAvailable.RemoveAll(this);
	Hub.OnAgentModeChanged.RemoveAll(this);
	FChatModelRegistry::Get().OnChanged.RemoveAll(this);
	OnNativeChatPreferencesChanged().RemoveAll(this);
}

void SNativeChatPreview::SetWorkspaceActive(bool bActive)
{
	if (bShuttingDown || bWorkspaceActive == bActive) return;
	bWorkspaceActive = bActive;
	RefreshComposerState();
	if (!bActive && ContextPicker) DismissNativeContextPicker(ContextPicker.ToSharedRef());
	if (bActive)
	{
		// Model events continue recording dirty revisions while hidden. Resume the
		// existing bounded projection without recreating the view or its draft.
		bSessionsDirty = true; bOptionsDirty = true;
		QueueUiUpdate();
	}
	else
	{
		if (const auto Timer = UiWakeTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		UiWakeTimer.Reset(); UiWakeSettlePasses = 0;
		ClearTranscriptHit();
	}
}

void SNativeChatPreview::QueueUiUpdate()
{
	check(IsInGameThread());
	if (bShuttingDown || !bWorkspaceActive) return;
	// Incoming model events and worker futures cannot rely on passive Tick:
	// Slate can skip its entire widget pass while the user and viewports are idle.
	// One timer wakes this widget at the same bounded cadence as its UI flush.
	UiWakeSettlePasses=2;
	if (!UiWakeTimer.IsValid())
	{
		UiWakeTimer=RegisterActiveTimer(TranscriptStreamTickSeconds,FWidgetActiveTimerDelegate::CreateSP(this,&SNativeChatPreview::WakeUi));
#if WITH_DEV_AUTOMATION_TESTS
		++UiWakeRegistrations;
#endif
	}
}

bool SNativeChatPreview::HasPendingUiWork() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (Smoke.IsActive()) return true; // The explicit diagnostic has a finite 120 s deadline.
#endif
	const bool bHasTranscriptWork=!bViewingStored && !bTranscriptPreparationFailed && (bDemo || !SelectedSession.IsEmpty())
		&& (bReloadWindow || bResetMessages || !DirtyMessages.IsEmpty());
	return Completions.IsSearching() || bHasTranscriptWork || bDripPending || bSessionsDirty || bOptionsDirty || PendingOption.IsSet()
		|| LiveTranscript.IsValid() || PreparedTranscript.IsValid() || (StagedTranscript && (!bStagedReady || !SelectedTranscriptMessage().IsSet()))
		|| bHistoryQueryPending || HistoryQuery.IsValid() || bStoredPagePending || HistoryPage.IsValid()
		|| bDemoStreaming || FollowCheckFrame!=0 || (bDeferredPresentation && !SelectedTranscriptMessage().IsSet());
}

EActiveTimerReturnType SNativeChatPreview::WakeUi(double,float)
{
	// Only an explicit subscription journey may reveal sign-in automatically.
	// Defer window creation until outside provider callbacks, and retire the
	// request on navigation rather than opening a dialog over another chat.
	if (!PendingAccountSignIn.IsEmpty())
	{
		if (bShuttingDown || !bWorkspaceActive || SelectedSession != PendingAccountSignIn || PageGeneration != PendingAccountSignInPage)
			PendingAccountSignIn.Reset();
		else
		{
			const auto State = FRuntimeHostSessionBridge::Get().GetSessionState(PendingAccountSignIn);
			if (State.IsSet() && (*State == EACPClientState::Ready || *State == EACPClientState::InSession)) PendingAccountSignIn.Reset();
			else if (State.IsSet() && (*State == EACPClientState::Error || *State == EACPClientState::Disconnected))
			{
				const FString Id = MoveTemp(PendingAccountSignIn); PendingAccountSignIn.Reset();
				if (FRuntimeHostSessionBridge::Get().SessionNeedsAuthentication(Id))
					if (const auto* Session = FACPSessionManager::Get().GetActiveSession(Id))
						OpenAuthOptions(Id, Session->Metadata.AgentName, LOCTEXT("SignInToContinue", "Sign in to continue"),
							PreferredSignInMethod(FRuntimeHostSessionBridge::ProviderIdForAgent(Session->Metadata.AgentName)));
			}
		}
	}
	if (!bShuttingDown && bWorkspaceActive && Completions.IsSearching())
	{
		if (Completions.Continue(SelectedSession, Composer->GetText().ToString(),
			CommandsBySession.Find(SelectedSession), Completions.Generation)) RenderCompletions();
	}
#if WITH_DEV_AUTOMATION_TESTS
	++UiWakeExecutions;
#endif
	if (!bShuttingDown && bWorkspaceActive && (HasPendingUiWork() || --UiWakeSettlePasses>0)) return EActiveTimerReturnType::Continue;
	// Keep two final paint/layout passes after pending work drains, then release
	// the wake request. Waiting for an agent alone never holds the timer open.
	UiWakeTimer.Reset(); UiWakeSettlePasses=0;
	return EActiveTimerReturnType::Stop;
}

FReply SNativeChatPreview::ToggleActivity(const FTranscriptBlockId& Id)
{
	const FTranscriptAnchor Anchor = CaptureTranscriptAnchor(Rows, Transcript->GetNativeScrollOffset());
	bFollowLatest = false; FollowCheckFrame = 0;
	Presentation.Toggle(Id);
	RebuildPresentation();
	Transcript->RequestListRefresh();
	if (const auto Offset = ResolveTranscriptAnchor(Rows, Anchor))
	{
		TGuardValue<bool> Guard(bRestoringScroll, true);
		Transcript->SetNativeScrollOffset(*Offset);
	}
	else
	{
		const int32 HeaderIndex = Rows.IndexOfByPredicate([&](const FTranscriptBlockPtr& Item) { return Item->Id == Id; });
		if (HeaderIndex != INDEX_NONE) { TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->SetNativeScrollOffset(HeaderIndex); }
	}
	QueueUiUpdate();
	return FReply::Handled();
}

TSharedRef<ITableRow> SNativeChatPreview::GenerateRow(TSharedPtr<FRow> Row, const TSharedRef<STableViewBase>& Owner)
{
	const auto& Style = FNativeChatStyle::Get();
	const bool User = Row->Role == EACPMessageRole::User;
	const auto View = Row->Presentation;
	const auto Kind = View ? View->Kind : ETranscriptRowKind::Text;
	auto TableRow = SNew(STableRow<TSharedPtr<FRow>>, Owner).Style(&Style.TranscriptRow).ShowSelection(false)
		.Padding_Lambda([Row] { return FMargin(8, Row->bFirstInMessage ? 8 : Row->HasParagraphContinuation(true) ? 0 : 2, 8, 0); });
	VisibleRows.RemoveAll([](const FVisibleRow& Existing) { return !Existing.Widget.IsValid(); });
	VisibleRows.Add({TableRow, Row});
	// Centered reading column, using allotted width rather than child feedback.
	const auto HitLayout = MakeShared<FNativeTranscriptHitLayout>(); HitLayout->DisplayedRevision = Row->TextRevision;
	auto SetRowContent = [this, TableRow, Row, HitLayout](TSharedRef<SWidget> Content)
	{
		TableRow->SetContent(SNew(SBox).HAlign(HAlign_Center)
			[SNew(SBox).WidthOverride_Lambda([this] { return WrapWidth + 16; })[DecorateNativeTranscriptHit(Content, Row, GetTranscriptHit(), HitLayout)]]);
	};
	auto Copy = FOnClicked::CreateSPLambda(this, [this, Id = Row->Id.MessageId]
	{
		if (!IsMatchedFixture()) FPlatformApplicationMisc::ClipboardCopy(*Document.CopyMessageText(Id));
		return FReply::Handled();
	});
	if (Kind == ETranscriptRowKind::Footer)
	{
		SetRowContent(MakeAnswerFooter(Row, Copy));
		return TableRow;
	}
	const int32 WindowIndex=WindowMessageIds.IndexOfByKey(Row->Id.MessageId);
	const int32 MessageIndex=WindowIndex==INDEX_NONE ? INDEX_NONE : WindowStart+WindowIndex;
	const auto OpenImage = FOnNativeToolImage::CreateSPLambda(this,[this,SessionId=SelectedSession,Generation=PageGeneration,ImageGeneration=InstalledStoredWindowGeneration,MessageIndex](const FGuid& MessageId,int32 Part,int32 Image)
			{
				if (IsMatchedFixture()) return;
				if (SelectedSession != SessionId || PageGeneration != Generation)
				{ SetNotice(LOCTEXT("SavedImageViewChanged", "The chat changed. Open its Images menu again.")); return; }
				if (bViewingStored)
				{
					if (ImageGeneration != StoredWindowGeneration)
					{ SetNotice(LOCTEXT("SavedImagePageChanged", "The saved page changed. Wait for it to finish loading, then open Images again.")); return; }
					const auto* Entry = StoredMessages.FindByPredicate([&](const FStoredTranscriptEntry& Item) { return Item.MessageId == MessageId; });
					FStoredToolImageReference Reference; FText Error;
					if (!Entry || !FindStoredToolImage(*Entry, Part, Image, Reference, Error))
					{ SetNotice(Error.IsEmpty() ? LOCTEXT("SavedImageMissing", "This saved image is no longer available. Open the chat again.") : Error); return; }
					OpenNativeSavedImagePreview(SessionId, Reference, Image, SharedThis(this)); return;
				}
				OpenNativeImagePreview(SessionId,MessageIndex,MessageId,Part,Image,SharedThis(this));
			});
	if (Kind != ETranscriptRowKind::Text)
	{
		TSharedPtr<SWidget> ToolActions;
		const auto& Parts = Document.GetParts(Row->Id.MessageId);
		if (Kind == ETranscriptRowKind::Tool && !IsMatchedFixture() && !bDemo && !bViewingStored && !SelectedSession.IsEmpty()
			&& Parts.IsValidIndex(Row->Id.PartIndex) && !Parts[Row->Id.PartIndex].ToolId.IsEmpty())
		{
			const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
			ToolActions = BuildNativeToolActions(SelectedSession, Row->Id.MessageId, Parts[Row->Id.PartIndex].ToolId,
				[Weak, SessionId = SelectedSession, Generation = PageGeneration]
				{
					const auto Owner = Weak.Pin();
					return Owner && !Owner->bShuttingDown && !Owner->bDemo && !Owner->bViewingStored
						&& Owner->SelectedSession.Equals(SessionId, ESearchCase::CaseSensitive) && Owner->PageGeneration == Generation;
				});
			ToolActionRows.RemoveAll([](const auto& WeakRow) { return !WeakRow.IsValid(); });
			ToolActionRows.Add(ToolActions);
		}
		const TWeakPtr<SNativeChatPreview> WeakDetails = SharedThis(this);
		const TWeakPtr<FRow> WeakDetailRow = Row;
		const FString ExpectedTool = Parts.IsValidIndex(Row->Id.PartIndex) && Parts[Row->Id.PartIndex].ToolId.Len() <= 512 ? Parts[Row->Id.PartIndex].ToolId : FString();
		const auto OpenDetails = FOnClicked::CreateSPLambda(this, [this, WeakDetails, WeakDetailRow, ExpectedTool, Id=Row->Id, SessionId=SelectedSession,
			Generation=PageGeneration, ImageGeneration=InstalledStoredWindowGeneration]
		{
			const auto CurrentRow = WeakDetailRow.Pin();
			if (bShuttingDown || !bWorkspaceActive || IsMatchedFixture() || !CurrentRow || !CurrentRow->Presentation
				|| PageGeneration != Generation || !SelectedSession.Equals(SessionId, ESearchCase::CaseSensitive)
				|| (bViewingStored && StoredWindowGeneration != ImageGeneration)) return FReply::Handled();
			const auto& CurrentParts = Document.GetParts(Id.MessageId);
			if (!CurrentParts.IsValidIndex(Id.PartIndex) || ExpectedTool.IsEmpty() || !CurrentParts[Id.PartIndex].ToolId.Equals(ExpectedTool, ESearchCase::CaseSensitive))
			{ SetNotice(LOCTEXT("ToolDetailsChanged", "The recorded tool changed. Open Details again.")); return FReply::Handled(); }
			const uint64 Revision = Document.MessageRevision(Id.MessageId); const bool Stored = bViewingStored;
			auto Navigation = MakeShared<FNativeToolNavigationContext>(BuildNativeToolNavigation(CurrentParts, Id.PartIndex));
			const auto& Catalog = Navigation->GetData();
			if (Catalog.Tools.IsValidIndex(Catalog.Root) && !Catalog.Tools[Catalog.Root].Refusal.IsEmpty())
			{ SetNotice(Catalog.Tools[Catalog.Root].Refusal); return FReply::Handled(); }
			Navigation->IsCurrent = [WeakDetails, SessionId, Generation, ImageGeneration, Stored, Revision, MessageId=Id.MessageId]
			{
				const auto Self = WeakDetails.Pin();
				return Self && !Self->bShuttingDown && Self->bWorkspaceActive && Self->PageGeneration == Generation
					&& Self->SelectedSession.Equals(SessionId, ESearchCase::CaseSensitive) && Self->bViewingStored == Stored
					&& (!Stored || Self->StoredWindowGeneration == ImageGeneration) && Revision != 0 && Self->Document.MessageRevision(MessageId) == Revision;
			};
			const auto Current = Navigation->IsCurrent;
			Navigation->Read = [WeakDetails, Current, MessageId=Id.MessageId](const FNativeRecordedTool& Target, FNativeToolDetailSnapshot& Out)
			{
				const auto Self = WeakDetails.Pin(); if (!Self || !Current()) return false;
				const auto& Source = Self->Document.GetParts(MessageId);
				auto Matches = [&](int32 Index, EACPContentBlockType Type)
				{ return Index == INDEX_NONE || (Source.IsValidIndex(Index) && Source[Index].Type == Type && Source[Index].ToolId.Equals(Target.Id, ESearchCase::CaseSensitive)); };
				if (!Matches(Target.CallPart, EACPContentBlockType::ToolCall) || !Matches(Target.ResultPart, EACPContentBlockType::ToolResult)) return false;
				FNativeToolRecordBudget Budget; Budget.Records = 2; Budget.Blocks = 2 * NativeToolRecordBlockLimit;
				const auto Input = Target.CallPart == INDEX_NONE ? TSharedPtr<const FNativeToolDetailRecord>() : MakeNativeToolRecord(Source[Target.CallPart], Budget);
				const auto Output = Target.ResultPart == INDEX_NONE ? TSharedPtr<const FNativeToolDetailRecord>() : MakeNativeToolRecord(Source[Target.ResultPart], Budget);
				Out = SnapshotNativeToolDetail(Input, Output); return Current();
			};
			OpenNativeToolDetail(CurrentRow->Presentation->ToolInput, CurrentRow->Presentation->ToolOutput,
				CurrentRow->Presentation->ChildToolCount, SharedThis(this), Navigation);
			return FReply::Handled();
		});
		SetRowContent(MakeActivityRow(Row, FOnClicked::CreateSPLambda(this, [this, Id = Row->Id] { return ToggleActivity(Id); }), CodeTextSize, OpenImage, !IsMatchedFixture(), ToolActions, OpenDetails));
		return TableRow;
	}

	if (View && View->bTable)
	{
		auto TableContent = SNew(SVerticalBox);
		if (View->ImageCount > 0) TableContent->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 4)[MakeNativeImageMenu(Row, OpenImage, !IsMatchedFixture())];
		TableContent->AddSlot().AutoHeight()[MakeMarkdownTable(Row, FSimpleDelegate::CreateSP(this, &SNativeChatPreview::OnTranscriptSelectionInteraction), ReadingTextSize, CodeTextSize, !IsMatchedFixture(), FSimpleDelegate::CreateSP(this, &SNativeChatPreview::OnDisplayedTranscriptGeometryChanged), SelectionGroup)];
		SetRowContent(SNew(SBox).Padding(FMargin(8, 0)).WidthOverride_Lambda([this] { return WrapWidth + 16; })[TableContent]);
		return TableRow;
	}
	auto Content = SNew(SVerticalBox);
	if (View && View->ImageCount > 0) Content->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 4)[MakeNativeImageMenu(Row, OpenImage, !IsMatchedFixture())];
	if (View && View->bCodeStart)
	{
		Content->AddSlot().AutoHeight().Padding(0, 0, 0, 6)
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Text((View->Language.IsEmpty() ? LOCTEXT("Codeadac69", "Code") : FText::FromString(View->Language))).Font(Style.LabelFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())]
			+ SHorizontalBox::Slot().AutoWidth()
			[ChatIconButton("GenericCommands.Copy", LOCTEXT("CopyCode", "Copy code block"), FOnClicked::CreateSPLambda(this, [this, Row]
			{ if (!IsMatchedFixture()) FPlatformApplicationMisc::ClipboardCopy(*FTranscriptPresentation::CopyCode(Document, Row->Id)); return FReply::Handled(); }))]];
	}
	TSharedPtr<ITextLayoutMarshaller> Marshaller;
	if (View && (View->bMarkdown || View->bCode)) Marshaller = MakeShared<FNativeMarkdownMarshaller>(View->bCode, ReadingTextSize, CodeTextSize);
	auto Layout = MakeShared<FBodyLayout>(); Layout->bDetail = View && View->bDetail; Layout->Hit = HitLayout;
	auto Text = SNew(SNativeMessageText).Text(FTranscriptPresentation::ContentDisplayText(*Row))
		.AllowContextMenu(!IsMatchedFixture())
		.Font(View && View->bCode ? FNativeChatStyle::MonospaceFont(CodeTextSize) : FNativeChatStyle::ReadingFont(ReadingTextSize))
		.Marshaller(Marshaller)
		.CreateSlateTextLayout(HitLayout->Factory())
		.IsReadOnly(true).AutoWrapText(false).WrapTextAt_Lambda([this, User, Layout] { return FMath::Max(40.0f, WrapWidth - (User ? 20.0f : Layout->bDetail ? 24.0f : 0.0f)); })
		.LineHeightPercentage(1.45f).ApplyLineHeightToBottomLine(true);
	// Keep the leading every engine version actually applied (UE 5.8 ignores the
	// construction argument); only continuation padding differs.
	Text->SetApplyLineHeightToBottomLine(true);
	Text->OnSelectionInteraction = FSimpleDelegate::CreateSP(this, &SNativeChatPreview::OnTranscriptSelectionInteraction);
	Text->JoinSelectionGroup(SelectionGroup, Row);
	Text->SetAccessibleBehavior(EAccessibleBehavior::Custom, FTranscriptPresentation::ContentDisplayText(*Row));
	VisibleText.RemoveAll([](const FVisibleText& Existing) { return !Existing.Widget.IsValid(); });
	VisibleText.Add({Text, Row, Row->TextRevision, false, Layout});
	Content->AddSlot().AutoHeight()[Text];
	TSharedRef<SWidget> Body = SNew(SBorder)
		.BorderImage_Lambda([User, View, Layout] { const auto& Styles = FNativeChatStyle::Get(); return User ? &Styles.MessageBubble : View && View->bCode && !Layout->bDetail ? &Styles.CodePanel : FAppStyle::GetBrush("NoBorder"); })
		.Padding_Lambda([Row, User] { const auto Current = Row->Presentation; return FMargin(8, User || (Current && Current->bCodeStart) ? 8 : 0, User ? 28 : 8, Row->HasParagraphContinuation(false) ? 0 : 6); })[Content];
	if (User && Row->bFirstInMessage)
	{
		Body = SNew(SOverlay)
			+ SOverlay::Slot()[Body]
			+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top)
			[ChatIconButton("GenericCommands.Copy", LOCTEXT("CopyPrompt", "Copy message"), Copy)];
	}
	Body = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[SNew(SBox).Visibility_Lambda([Layout] { return Layout->bDetail ? EVisibility::Visible : EVisibility::Collapsed; }).Padding(FMargin(16, 0, 7, 0))
			[SNew(SBox).WidthOverride(1)[SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FStyleColors::InputOutline).Padding(0)]]]
		+ SHorizontalBox::Slot().FillWidth(1)[Body];
	SetRowContent(Body);
	return TableRow;
}

TOptional<FGuid> SNativeChatPreview::SelectedTranscriptMessage() const
{
	const auto Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focus || (Focus->GetTypeAsString() != TEXT("SNativeMessageText") && Focus->GetTypeAsString() != TEXT("SNativeTableText"))) return {};
	if (!StaticCastSharedPtr<SMultiLineEditableText>(Focus)->AnyTextSelected()) return {};
	for (const auto& Visible : VisibleRows)
	{
		const auto Widget = Visible.Widget.Pin(); const auto Row = Visible.Row.Pin();
		if (Widget && Row && Widget->HasFocusedDescendants()) return Row->Id.MessageId;
	}
	return {};
}

void SNativeChatPreview::PauseFollowForSelection()
{
	if ((bFollowLatest || FollowCheckFrame) && SelectedTranscriptMessage().IsSet())
	{
		// Selecting any message is a reader action, even when only a different
		// message is changing. Pause before paging or tail-follow can recycle it.
		bFollowLatest = false; FollowCheckFrame = 0;
	}
}

void SNativeChatPreview::OnTranscriptSelectionInteraction()
{
	PauseFollowForSelection();
	QueueUiUpdate();
}

bool SNativeChatPreview::RebuildPresentation()
{
	TArray<FTranscriptBlockPtr> Next;
	Presentation.Rebuild(Document, WindowMessageIds, Next);
	bDeferredPresentation = false;
	const auto Selected = SelectedTranscriptMessage();
	if (Selected.IsSet()) { bFollowLatest = false; FollowCheckFrame = 0; }
	if (Selected.IsSet() && WindowMessageIds.Contains(Selected.GetValue()))
	{
		TArray<FTranscriptBlockPtr> PreviousMessage, NextMessage;
		for (const auto& Row : Rows) if (Row->Id.MessageId == Selected.GetValue()) PreviousMessage.Add(Row);
		for (const auto& Row : Next) if (Row->Id.MessageId == Selected.GetValue()) NextMessage.Add(Row);
		if (!PreviousMessage.IsEmpty() && PreviousMessage != NextMessage)
		{
			// Keep only the selected message's existing structure. Other messages,
			// status and unchanged table cells continue updating during selection.
			TArray<FTranscriptBlockPtr> Deferred;
			bool Inserted = false;
			for (const auto& Row : Next)
			{
				if (Row->Id.MessageId == Selected.GetValue())
				{
					if (!Inserted) { Deferred.Append(PreviousMessage); Inserted = true; }
				}
				else Deferred.Add(Row);
			}
			if (!Inserted) Deferred.Append(PreviousMessage);
			Next = MoveTemp(Deferred); bDeferredPresentation = true;
			bFollowLatest = false; FollowCheckFrame = 0;
		}
	}
	const bool Changed = Next != Rows; Rows = MoveTemp(Next); return Changed;
}

void SNativeChatPreview::ApplyPendingTypography()
{
	if (!PendingTypography.IsSet()) return;
	if (PendingTypography->ReadingTextSize == ReadingTextSize && PendingTypography->CodeTextSize == CodeTextSize)
	{ PendingTypography.Reset(); return; }
	// Retain selected widgets and IME composition. The existing interaction wake
	// applies the pending change when selection ends; no additional polling timer.
	if (SelectedTranscriptMessage().IsSet() || (Composer && Composer->IsComposing())) return;
	const auto Anchor = CaptureTranscriptAnchor(Rows, Transcript->GetNativeScrollOffset());
	ReadingTextSize = PendingTypography->ReadingTextSize; CodeTextSize = PendingTypography->CodeTextSize;
	PendingTypography.Reset();
	Composer->SetFont(FNativeChatStyle::ReadingFont(ReadingTextSize));
	// UE SListView::RebuildList clears only generated widget caches. Source rows,
	// document, presentation, drafts and message history stay intact.
	VisibleText.Reset(); VisibleRows.Reset(); Transcript->RebuildList();
	if (const auto Offset = ResolveTranscriptAnchor(Rows, Anchor))
	{ TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->SetNativeScrollOffset(*Offset); }
	QueueUiUpdate();
}

bool SNativeChatPreview::IsStreamDripEnabled() const
{
	return CVarStreamDrip.GetValueOnGameThread() != 0 && !GIsAutomationTesting && !IsMatchedFixture();
}

bool SNativeChatPreview::IsStreamingTail(const FTranscriptBlockPtr& Row) const
{
	return Row && Row->bStreaming && Row->Type == EACPContentBlockType::Text && Row->Presentation
		&& Row->Presentation->Kind == ETranscriptRowKind::Text && !Row->Presentation->bDetail
		&& !Rows.IsEmpty() && Rows.Last() == Row;
}

void SNativeChatPreview::StepStreamingReveal(const FTranscriptBlockPtr& Row, FText& OutPublished, bool& bOutPublish, bool& bOutComplete)
{
	const FString Full = FTranscriptPresentation::ContentText(*Row);
	const double Now = FPlatformTime::Seconds();
	if (!(Reveal.RowId == Row->Id))
	{
		// A new row of the message already being revealed continues the drip;
		// a fresh message shows what has arrived so far and drips from there.
		const bool bContinues = Reveal.MessageId == Row->Id.MessageId;
		Reveal = FStreamReveal();
		Reveal.RowId = Row->Id; Reveal.MessageId = Row->Id.MessageId; Reveal.LastTick = Now;
		Reveal.Revealed = Reveal.Published = bContinues ? 0 : Full.Len();
		bOutPublish = true;
	}
	// Snap when the reader left the tail: no trailing typewriter under them.
	if (!bFollowLatest) Reveal.Revealed = Full.Len();
	else Reveal.Revealed += DripTranscriptText(Full, Reveal.Revealed, Now - Reveal.LastTick, Reveal.Drip);
	Reveal.LastTick = Now;
	Reveal.Revealed = FMath::Min(Reveal.Revealed, Full.Len());
	bOutComplete = Reveal.Revealed >= Full.Len();
	if (Reveal.Published != Reveal.Revealed) bOutPublish = true;
	if (bOutPublish)
	{
		OutPublished = bOutComplete ? FTranscriptPresentation::ContentDisplayText(*Row) : FText::FromString(Full.Left(Reveal.Revealed));
		Reveal.Published = Reveal.Revealed;
	}
}

void SNativeChatPreview::MeasureVisibleRow(const FTranscriptBlockPtr& Row)
{
	if (!Transcript) return;
	for (int32 Index = VisibleRows.Num() - 1; Index >= 0; --Index)
	{
		const auto Widget = VisibleRows[Index].Widget.Pin();
		if (!Widget) { VisibleRows.RemoveAtSwap(Index); continue; }
		if (VisibleRows[Index].Row.Pin() != Row) continue;
		Widget->SlatePrepass(Transcript->GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale());
		return;
	}
}

void SNativeChatPreview::RefreshVisibleText()
{
	ApplyPendingTypography();
	PauseFollowForSelection();
	bDripPending = false; bVisibleTextPublished = false;
	if (bDeferredPresentation && !SelectedTranscriptMessage().IsSet())
	{
		const auto Anchor = CaptureTranscriptAnchor(Rows, Transcript->GetNativeScrollOffset());
		if (RebuildPresentation())
		{
			Transcript->RequestListRefresh();
			if (const auto Offset = ResolveTranscriptAnchor(Rows, Anchor))
			{ TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->SetNativeScrollOffset(*Offset); }
		}
		QueueUiUpdate();
	}
	bool bDisplayedGeometryChanged = false;
	for (int32 Index = VisibleText.Num()-1; Index >= 0; --Index)
	{
		auto Text = VisibleText[Index].Widget.Pin(); auto Row = VisibleText[Index].Row.Pin();
		if (!Text || !Row) { VisibleText.RemoveAtSwap(Index); continue; }
		if (VisibleText[Index].Layout && !(Text->HasKeyboardFocus() && Text->AnyTextSelected()))
		{
			const bool bDetail = Row->Presentation && Row->Presentation->bDetail;
			if (VisibleText[Index].Layout->bDetail != bDetail)
			{ VisibleText[Index].Layout->bDetail = bDetail; bDisplayedGeometryChanged = true; }
		}
		if (VisibleText[Index].Revision != Row->TextRevision)
		{
			if (Text->HasKeyboardFocus() && Text->AnyTextSelected())
			{
				bFollowLatest=false; FollowCheckFrame=0;
				if (!VisibleText[Index].bDeferred) Text->SetToolTipText(LOCTEXT("SelectionPaused","New text is waiting. Finish your selection to display the update."));
				VisibleText[Index].bDeferred=true;
				continue;
			}
			FText PublishedText; bool bPublish = true, bComplete = true;
			if (IsStreamDripEnabled() && IsStreamingTail(Row)) { bPublish = false; StepStreamingReveal(Row, PublishedText, bPublish, bComplete); }
			else PublishedText = FTranscriptPresentation::ContentDisplayText(*Row);
			if (bPublish)
			{
				bDisplayedGeometryChanged = true; bVisibleTextPublished = true;
				Text->SetText(PublishedText);
				Text->SetAccessibleBehavior(EAccessibleBehavior::Custom, PublishedText);
				MeasureVisibleRow(Row);
				if (!bComplete) bDripPublished = true;
			}
			if (!bComplete) { bDripPending = true; continue; }
			VisibleText[Index].Revision = Row->TextRevision;
			if (VisibleText[Index].Layout && VisibleText[Index].Layout->Hit) VisibleText[Index].Layout->Hit->DisplayedRevision = Row->TextRevision;
			if (VisibleText[Index].bDeferred) Text->SetToolTipText(FText::GetEmpty());
			VisibleText[Index].bDeferred=false;
		}
	}
	// One normal list layout for actual published changes, including selection
	// release. Canonical revision can already have advanced while text was held.
	if (bDisplayedGeometryChanged) OnDisplayedTranscriptGeometryChanged();
}

void SNativeChatPreview::RefreshSessions()
{
#if WITH_DEV_AUTOMATION_TESTS
	if (SnapshotManagerForTest || bStoredFixtureForTest) { bSessionsDirty=false; return; }
#endif
	TMap<FString, TSharedPtr<FSessionItem>> PreviousItems;
	for (const auto& Item : Sessions) PreviousItems.Add(Item->Id, Item);
	Sessions.Reset();
	for (const FString& Id : FACPSessionManager::Get().GetActiveSessionIds())
	{
		const FACPActiveSession* Session = FACPSessionManager::Get().GetActiveSession(Id);
		if (Session)
		{
			TSharedPtr<FSessionItem> Item = PreviousItems.FindRef(Id);
			if (!Item) Item = MakeShared<FSessionItem>();
			Item->Id=Id; Item->Title=Session->Metadata.Title; Item->Agent=Session->Metadata.AgentName; Item->MessageCount=Session->Metadata.MessageCount;
			Item->Model=Session->Metadata.ModelId; Item->UpdatedAt=Session->Metadata.LastModifiedAt; Sessions.Add(Item);
		}
	}
	for (const auto& Stored:HistorySessions)
	{
		if (Sessions.ContainsByPredicate([&](const auto& Item) { return Item->Id==Stored.Metadata.SessionId; })) continue;
		auto Item=PreviousItems.FindRef(Stored.Metadata.SessionId); if (!Item) Item=MakeShared<FSessionItem>();
		Item->Id=Stored.Metadata.SessionId; Item->Title=Stored.Metadata.Title; Item->Agent=Stored.Metadata.AgentName; Item->MessageCount=Stored.Metadata.MessageCount;
		Item->Model=Stored.Metadata.ModelId; Item->UpdatedAt=Stored.Metadata.LastModifiedAt; Sessions.Add(Item);
	}
	Sessions.StableSort([](const auto& A,const auto& B)
	{ return A->UpdatedAt==B->UpdatedAt ? A->Id<B->Id : A->UpdatedAt>B->UpdatedAt; });
	// One registry snapshot for the whole rail; live adapter names come from the bridge per chat.
	const TArray<FChatModelInfo> RegistryModels = FChatModelRegistry::Get().GetAllModelsFlat();
	for (const auto& Item : Sessions)
	{
		Item->DisplayTitle = (Item->Title.IsEmpty() ? LOCTEXT("NewChat009bf6", "New chat") : FText::FromString(Item->Title));
		const FString Model = Item->Model.IsEmpty() ? FString()
			: ModelLabel(Item->Model, FRuntimeHostSessionBridge::Get().GetModelState(Item->Id).AvailableModels, RegistryModels);
		Item->Source = SessionSourceLabel(Item->Agent, Model);
		Item->Tooltip = FText::FromString(Item->Title + TEXT("\n") + Item->Source.ToString());
	}
	FilterSessions();
	CacheChatTitle();
	bSessionsDirty = false;
	if (!bDemo && SelectedSession.IsEmpty() && !Sessions.IsEmpty())
	{
		const FString Current = FACPSessionManager::Get().GetCurrentSessionId();
		const auto* CurrentItem = Sessions.FindByPredicate([&Current](const auto& Item) { return Item->Id == Current; });
		SessionList->SetSelection(CurrentItem ? *CurrentItem : Sessions[0]);
	}
	if (!bDemo && !bViewingStored && !SelectedSession.IsEmpty() && !FACPSessionManager::Get().GetActiveSession(SelectedSession))
	{
		Drafts.FindOrAdd(SelectedSession) = PromptRecall.PersistedText(Composer->GetText().ToString());
		RestoreRecalledDraft();
		CancelTranscriptPreparation(); RetireTranscriptView(Document,Presentation,Rows);
		StoredMessages.Reset(); ++StoredWindowGeneration;
		SelectedSession.Reset(); WindowMessageIds.Reset(); TotalMessages=0; DirtyMessages.Reset(); Transcript->RequestListRefresh();
		PromptRecall.Reset(SelectedSession, ++PageGeneration);
		RefreshComposerState();
		CacheChatTitle();
		SetNotice(LOCTEXT("Closed", "This session was closed. Choose a session or start a new chat.")); RefreshPermissions();
		bOptionsDirty = true;
	}
}

void SNativeChatPreview::SelectSession(TSharedPtr<FSessionItem> Item, ESelectInfo::Type)
{
	SelectSessionView(MoveTemp(Item), false);
}

void SNativeChatPreview::SelectSessionView(TSharedPtr<FSessionItem> Item, bool bAcceptedResume)
{
	if (!Item) return;
#if WITH_DEV_AUTOMATION_TESTS
	if (Smoke.IsActive() && Smoke.SessionId != Item->Id)
	{
		UE_LOG(LogTemp, Display, TEXT("NativeChatSmoke: cancelled - selected chat changed."));
		Smoke.Reset();
	}
#endif
	QueueUiUpdate();
	if (!bDemo && !SelectedSession.IsEmpty()) Drafts.FindOrAdd(SelectedSession) = PromptRecall.PersistedText(Composer->GetText().ToString());
	const uint64 PreviousGeneration = PageGeneration;
	const bool bPreserveRecall = bAcceptedResume && !bDemo && SelectedSession == Item->Id;
	const FString VisibleDraft = bPreserveRecall ? Composer->GetText().ToString() : FString();
	const FTextLocation VisibleCaret = Composer->GetCursorLocation();
	CancelTranscriptPreparation();
	StoredMessages.Reset(); ++StoredWindowGeneration;
	if (SelectedSession!=Item->Id)
	{
		RetireTranscriptView(Document,Presentation,Rows); WindowMessageIds.Reset(); Transcript->RequestListRefresh();
	}
	bDemo = bDemoStreaming = false;
	SelectedSession = Item->Id;
	ClearTranscriptHit();
	Completions.Dismiss();
	if (ContextPicker) DismissNativeContextPicker(ContextPicker.ToSharedRef());
	CompletedContextMention = {};
	RenderCompletions();
	SetNotice(FText::GetEmpty());
	CacheChatTitle();
	if (bNarrow && bHistoryDrawerOpen)
	{
		bHistoryDrawerOpen = false;
		FSlateApplication::Get().SetKeyboardFocus(Composer, EFocusCause::SetDirectly);
	}
	++PageGeneration; bStoredPagePending=false; bStoredHasOlder=false; bStoredHasNewer=false; bHistoryReadFailed=false;
	if (!bPreserveRecall || !PromptRecall.RebindAfterResume(SelectedSession, PreviousGeneration, PageGeneration))
		PromptRecall.Reset(SelectedSession, PageGeneration);
	FollowCheckFrame=0; LastObservedScrollOffset=0;
	bViewingStored=!TranscriptManager().GetActiveSession(SelectedSession);
	Composer->SetText(FText::FromString(bPreserveRecall ? VisibleDraft : Drafts.FindRef(SelectedSession)));
	if (bPreserveRecall) Composer->GoTo(VisibleCaret);
	bResetMessages = true; bReloadWindow=true; TotalMessages=0; WindowStart=0; WindowCount=100; DirtyMessages.Reset(); bFollowLatest = true;
	if (bViewingStored)
	{
		RetireTranscriptView(Document,Presentation,Rows); WindowMessageIds.Reset(); StoredMessages.Reset(); TotalMessages=Item->MessageCount;
		Transcript->RequestListRefresh(); RequestStoredPage(INDEX_NONE,false); RefreshPermissions(); RefreshAttachments(); RefreshAgentOptions(); RefreshComposerState(); return;
	}
	CommandsBySession.Add(SelectedSession,FRuntimeHostSessionBridge::Get().GetCommands(SelectedSession));
	RefreshCompletions(Composer->GetText());
	HydratePendingRequests();
	FlushMessages(); RefreshPermissions(); RefreshAttachments(); RefreshComposerState();
	RefreshAgentOptions();
}

void SNativeChatPreview::FilterSessions()
{
	FilteredSessions.Reset();
	for (const auto& Session:Sessions) if (SessionFilter.IsEmpty() || Session->Title.Contains(SessionFilter)) FilteredSessions.Add(Session);
	if (SessionList) SessionList->RequestListRefresh();
}

void SNativeChatPreview::RequestStoredPage(int32 Cursor,bool bPrepend,bool bForward)
{
	CancelTranscriptPreparation();
	StoredPageRetryDue=0; StoredPageWaitStarted=FPlatformTime::Seconds();
	PendingBefore=Cursor; bPendingPrepend=bPrepend; bPendingForward=bForward; bStoredPagePending=true; bHistoryReadFailed=false;
	SetNotice(FText::GetEmpty()); RefreshComposerState(); QueueUiUpdate();
}

void SNativeChatPreview::TickHistory()
{
	if (HistoryQuery.IsValid() && HistoryQuery.IsReady())
	{
		auto Completed=HistoryQuery.Consume();
		FHistoryQueryResult Result; Result.Generation=SubmittedHistoryGeneration;
		if (Completed.IsSet()) Result=MoveTemp(Completed.GetValue());
		if (Result.Generation==HistoryGeneration)
		{
			if (Result.bSuccess)
			{
				if (Result.Offset==0) HistorySessions.Reset();
				HistorySessions.Append(MoveTemp(Result.Sessions)); bHistoryHasMore=Result.bHasMore;
				HistoryStatus=FText::GetEmpty(); bHistoryQueryFailed=false; bSessionsDirty=true;
			}
			else { bHistoryQueryFailed=true; HistoryStatus=LOCTEXT("HistoryUnavailable","Saved chats could not be loaded. Retry when ready."); }
		}
	}
	if (bHistoryQueryPending && !HistoryQuery.IsValid() && FPlatformTime::Seconds()>=HistoryQueryDue)
	{
		bHistoryQueryPending=false;
		SubmittedHistoryGeneration=HistoryGeneration;
		HistoryQuery=GetBackgroundJobs().Submit<FHistoryQueryResult>(HistoryJobScope,[Search=SessionFilter,Offset=HistoryOffset,Generation=HistoryGeneration](const FBackgroundJobCancellation& Cancellation)
		{
			FHistoryQueryResult Result; Result.Generation=Generation; Result.Offset=Offset;
			if (!Cancellation.IsCancelled()) Result.bSuccess=FNeoStackChatStore::Get().ListSessionsPage(Search,Offset,50,Result.Sessions,Result.bHasMore); return Result;
		});
		QueueUiUpdate();
	}
	if (HistoryPage.IsValid() && HistoryPage.IsReady())
	{
		auto Completed=HistoryPage.Consume();
		FHistoryPageResult Result; Result.Generation=SubmittedPageGeneration; Result.SessionId=SubmittedPageSession;
		if (Completed.IsSet()) Result=MoveTemp(Completed.GetValue());
		#if WITH_DEV_AUTOMATION_TESTS
		if (bStoredFixtureForTest && (!bViewingStored || Result.SessionId!=SelectedSession || Result.Generation!=PageGeneration)
			&& Result.bSuccess && !Result.Page.Entries.IsEmpty()) ++RejectedOwnedHistoryPages;
		#endif
		if (bViewingStored && Result.SessionId==SelectedSession && Result.Generation==PageGeneration)
		{
			bHistoryReadFailed=!Result.bSuccess;
			if (!Result.bSuccess)
			{
				bHistoryReadFailed = true;
				SetNotice(LOCTEXT("HistoryReadFailed", "Messages could not be read. Retry loading, or Resume to reconnect."));
			}
			else if (Result.Page.bRequiresLegacyMigration) SetNotice(LOCTEXT("HistoryMigration","This older chat needs migration before it can be previewed. Resume to load it through the agent service."));
			else
			{
				const bool bHadRetained=Result.bPrepend && !StoredMessages.IsEmpty();
				const bool bPreviousHasNewer=bStoredHasNewer;
				if (!Result.bPrepend) StoredMessages.Reset();
				Result.Page.Entries.Append(MoveTemp(StoredMessages)); StoredMessages=MoveTemp(Result.Page.Entries);
				const bool bTrimmed=StoredMessages.Num()>200;
				if (bTrimmed) StoredMessages.SetNum(200);
				++StoredWindowGeneration;
				bStoredHasOlder=Result.Page.bHasOlder;
				bStoredHasNewer=bHadRetained ? bPreviousHasNewer || bTrimmed : Result.Page.bHasNewer;
				InstallStoredTranscript(Result.bPrepend);
			}
			RefreshComposerState();
		}
	}
	if (bViewingStored && bStoredPagePending && !HistoryPage.IsValid())
	{
		const double Now=FPlatformTime::Seconds();
		if (Now<StoredPageRetryDue) return;
		auto& Sources=GetStoredSourceRetirement();
		if (!Sources.CanAcquire())
		{
			if (!GetBackgroundJobs().IsRunning() || Now-StoredPageWaitStarted>=30.0)
			{
				bStoredPagePending=false; bHistoryReadFailed=true;
				SetNotice(LOCTEXT("HistoryWorkerBusy","Messages could not finish loading. Retry when ready.")); RefreshComposerState();
			}
			else StoredPageRetryDue=Now+0.1;
			return;
		}
		bStoredPagePending=false;
		SubmittedPageGeneration=PageGeneration; SubmittedPageSession=SelectedSession;
		HistoryPage=GetBackgroundJobs().Submit<FHistoryPageResult>(HistoryJobScope,[Sources=&Sources,Id=SelectedSession,Cursor=PendingBefore,bForward=bPendingForward,bPrepend=bPendingPrepend,Generation=PageGeneration](const FBackgroundJobCancellation& Cancellation)
		{
			FHistoryPageResult Result; Result.SessionId=Id; Result.Generation=Generation; Result.bPrepend=bPrepend;
			FNeoStackStoredMessagePage Page;
			if (!Cancellation.IsCancelled()) Result.bSuccess=bForward ? FNeoStackChatStore::Get().LoadMessagesAfter(Id,Cursor,100,Page) : FNeoStackChatStore::Get().LoadMessagesBefore(Id,Cursor,100,Page);
			if (Result.bSuccess && !Cancellation.IsCancelled()) Result.Page=Sources->AdoptPage(MoveTemp(Page),Generation);
			return Result;
		});
		QueueUiUpdate();
	}
}

void SNativeChatPreview::MarkChanged(const FString& Id, int32 Index, uint64 Revision)
{
	if (!bDemo && !IsMatchedFixture())
	{
		const auto* Session=FACPSessionManager::Get().GetActiveSession(Id);
		const auto* Item=Sessions.FindByPredicate([&](const auto& Entry) { return Entry->Id==Id; });
		if (Session && (!Item || (*Item)->Title!=Session->Metadata.Title || (*Item)->MessageCount!=Session->Metadata.MessageCount))
		{ bSessionsDirty=true; QueueUiUpdate(); }
	}
	if (Id != SelectedSession || bDemo) return;
	MarkPresentationChanged(Index);
}

void SNativeChatPreview::MarkPresentationChanged(int32 Index)
{
	DirtyMessages.Add(Index);
	if (Index == INDEX_NONE) { bResetMessages = true; bReloadWindow = true; }
	QueueUiUpdate();
}

static FACPChatMessage DemoMessage(int32 Index, int32 Chunks)
{
	FACPChatMessage Message;
	Message.MessageId = FGuid(0x4e415449,0x56454445,0x4d4f0000,Index+1);
	Message.Role = Index % 2 == 0 ? EACPMessageRole::User : EACPMessageRole::Assistant;
	FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
	Block.Text = Index % 2 == 0 ? FString::Printf(TEXT("Message %d - How should I investigate this Blueprint?"),Index+1)
		: TEXT("Start with its event graph and inspect the connections around BeginPlay.\n\nTool: inspect_blueprint\nSample result: 24 nodes, 3 functions, no compile errors.\n\nThis is local demonstration content. No project assets were read or modified.");
	if (Index == 9999) { Block.Text = TEXT("Streaming a response with 10,000 messages available.\n"); for (int32 C=0;C<Chunks;++C) Block.Text += TEXT(" Native streaming stays inside Slate."); Message.bIsStreaming = Chunks < 80; }
	Message.ContentBlocks.Add(MoveTemp(Block)); return Message;
}

static FACPChatMessage ShowcaseMessage(int32 Index)
{
	FACPChatMessage Message;
	Message.MessageId = FGuid(0x53484f57, 0x43415345, 0, Index + 1);
	Message.Role = Index == 0 ? EACPMessageRole::User : EACPMessageRole::Assistant;
	Message.Timestamp = FDateTime(2026, 9, 6, 12, 0, 0);
	if (Index == 0)
	{
		FACPContentBlock Prompt; Prompt.Text = TEXT("Check the character movement code and explain the fix. Keep the changes small.");
		Message.ContentBlocks.Add(Prompt); return Message;
	}
	FACPContentBlock Thought; Thought.Type = EACPContentBlockType::Thought;
	Thought.Text = TEXT("**Check the movement component**\nI will read the movement settings, then compare the speed calculation with the input scale.");
	Thought.Timestamp = Message.Timestamp; Message.ContentBlocks.Add(Thought);
	FACPContentBlock Tool; Tool.Type = EACPContentBlockType::ToolCall; Tool.ToolCallId = TEXT("showcase-read");
	Tool.ToolName = TEXT("Read"); Tool.ToolCallKind = TEXT("read"); Tool.ToolCallStatus = TEXT("completed");
	Tool.ToolArguments = TEXT("{\"file_path\":\"Source/CharacterMovement.cpp\"}"); Tool.Timestamp = Message.Timestamp + FTimespan::FromSeconds(1);
	Message.ContentBlocks.Add(Tool);
	FACPContentBlock Result; Result.Type = EACPContentBlockType::ToolResult; Result.ToolCallId = Tool.ToolCallId;
	Result.ToolCallStatus = TEXT("completed"); Result.Timestamp = Message.Timestamp + FTimespan::FromSeconds(3);
	Result.ToolResultContent = TEXT("void ACharacter::MoveForward(float Value)\n{\n    AddMovementInput(GetActorForwardVector(), Value);\n}");
	Message.ContentBlocks.Add(Result);
	Tool.ToolCallId = TEXT("showcase-build"); Tool.ToolName = TEXT("Build"); Tool.ToolCallKind = TEXT("execute");
	Tool.ToolArguments = TEXT("{\"command\":\"Build CharacterMovement\"}"); Tool.Timestamp = Message.Timestamp + FTimespan::FromSeconds(4);
	Message.ContentBlocks.Add(Tool);
	Result.ToolCallId = Tool.ToolCallId; Result.Timestamp = Message.Timestamp + FTimespan::FromSeconds(8);
	Result.ToolResultContent = TEXT("[1/2] Compile CharacterMovement.cpp\n[2/2] Link UnrealEditor\nBuild succeeded.");
	Message.ContentBlocks.Add(Result);
	FACPContentBlock Answer;
	Answer.Timestamp = Message.Timestamp + FTimespan::FromSeconds(9);
	Answer.Text = TEXT("## Movement is consistent now\nThe input scale was applied twice. Keep **MaxWalkSpeed** on the movement component and pass the original input value.\n\n```cpp\nvoid ACharacter::MoveForward(float Value)\n{\n    // The movement component owns the speed.\n    AddMovementInput(GetActorForwardVector(), Value);\n}\n```\n\n- Preserves analog input.\n- Keeps acceleration and braking settings.\n\n| Check | Result |\n| --- | --- |\n| Compile | Passed |\n| Input scale | Applied once |\n\nThis is local sample content; no project files were read or changed.");
	Message.ContentBlocks.Add(Answer); return Message;
}

void SNativeChatPreview::CancelTranscriptPreparation()
{
	TranscriptJobScope.Cancel();
	DirtyMessages.Append(DirtyDuringPreparation); DirtyDuringPreparation.Reset();
	if (LiveTranscript.IsValid() && LiveTranscript.IsReady())
	{
		auto Ready=LiveTranscript.Consume();
		if (Ready.IsSet()) QueueTranscriptRetirement(MakeUnique<FTranscriptStaging>(MoveTemp(Ready->Window),Presentation));
	}
	LiveTranscript=TFuture<TOptional<FPreparedLiveTranscript>>(); PreparedLivePlan.Reset();
	// Ready plain data also needs bounded retirement. A running worker owns and
	// releases its rejected result; no game-thread callback captures this panel.
	if (PreparedTranscript.IsValid() && PreparedTranscript.IsReady())
	{
		auto Ready=PreparedTranscript.Consume();
		if (Ready.IsSet()) QueueTranscriptRetirement(MakeUnique<FTranscriptStaging>(MoveTemp(Ready.GetValue()),Presentation));
	}
	PreparedTranscript=TFuture<TOptional<FPreparedTranscriptWindow>>();
	PreparedRecallSeed.Reset();
	QueueTranscriptRetirement(MoveTemp(StagedTranscript));
	PreparedMessageIds.Reset(); PreparedStoredEntries.Reset(); PreparedSession.Reset(); bStagedReady=false; bTranscriptPreparationFailed=false;
}

void SNativeChatPreview::QueueLiveTranscriptSnapshot(bool bPreserveAnchor)
{
	CancelTranscriptPreparation(); TranscriptJobScope.Reset();
	PreparedSession=SelectedSession; PreparedPageGeneration=PageGeneration; PreparedWindowStart=WindowStart;
	bPreparedStored=false; bPreparedPreserveAnchor=bPreserveAnchor || SelectedTranscriptMessage().IsSet();
	// A reset renumbers the page; its row widgets captured the old generation.
	bPreparedReuseRows=!bResetMessages;
	// Everything after this submission remains dirty, including changes observed
	// before the worker actually captures its coherent source plan.
	DirtyMessages.Reset(); DirtyDuringPreparation.Reset(); bResetMessages=false; bReloadWindow=false;
	LiveTranscript=GetBackgroundJobs().Submit<FPreparedLiveTranscript>(TranscriptJobScope,
		[Manager=&TranscriptManager(),Id=SelectedSession,First=bFollowLatest ? INDEX_NONE : WindowStart,Count=WindowCount,
		bMeasureTimings=CVarSnapshotTimings.GetValueOnGameThread()!=0
#if WITH_DEV_AUTOMATION_TESTS
		,TestOwner=SnapshotManagerForTest
#endif
		](const FBackgroundJobCancellation& Cancellation)
		{ return PrepareLiveTranscriptSnapshot(*Manager,Id,First,Count,Cancellation,bMeasureTimings); });
	RefreshStatus(); QueueUiUpdate();
}

bool SNativeChatPreview::TryPrepareTranscriptWindow(TArray<FACPChatMessage>& Messages,const TArray<uint64>& Revisions,bool bPreserveAnchor)
{
	// A same-chat history replacement must also preserve a focused text
	// selection when the replacement is small. Staging defers the ownership
	// swap without blocking drafting, menus or incoming provider events.
	const bool bPreserveSelection=bResetMessages && SelectedTranscriptMessage().IsSet();
	bool bLarge=bPreserveSelection;
	int64 Characters=0; int32 Parts=0;
	for (const auto& Message:Messages)
	{
		if (bLarge) break;
		const auto Estimate=EstimateTranscriptWorkload(Message);
		Characters+=Estimate.Characters; Parts+=Estimate.ContentParts;
		if (!Estimate.bFullyCounted || Characters>=64*1024 || Parts>256) { bLarge=true; break; }
	}
	for (const auto& Message:Messages)
	{
		if (bLarge) break;
		if (Document.ClassifyPreparation(Message)==ETranscriptPreparationClass::Background
			|| Document.GetMessageBlocks(Message.MessageId).Num()>64) { bLarge=true; break; }
	}
	if (!bLarge) return false;
	CancelTranscriptPreparation(); TranscriptJobScope.Reset();
	TArray<FTranscriptSourceMessage> Sources; Sources.Reserve(Messages.Num());
	for (int32 Index=0;Index<Messages.Num();++Index)
	{
		PreparedMessageIds.Add(Messages[Index].MessageId);
		Sources.Add({MoveTemp(Messages[Index]),Revisions[Index]});
	}
	PreparedSession=SelectedSession; PreparedPageGeneration=PageGeneration; PreparedWindowStart=WindowStart;
	bPreparedStored=bViewingStored; bPreparedPreserveAnchor=bPreserveAnchor || bPreserveSelection;
	bPreparedReuseRows=!bViewingStored && !bResetMessages;
	// This snapshot contains all changes received so far. Later notifications
	// remain dirty until publication, so continuous streaming cannot starve it.
	DirtyMessages.Reset(); DirtyDuringPreparation.Reset(); bResetMessages=false; bReloadWindow=false;
	PreparedTranscript=GetBackgroundJobs().Submit<FPreparedTranscriptWindow>(TranscriptJobScope,
		[Sources=MoveTemp(Sources)](const FBackgroundJobCancellation& Cancellation) mutable
		{ return PrepareTranscriptWindow(MoveTemp(Sources),Cancellation); });
	RefreshStatus(); QueueUiUpdate(); return true;
}

void SNativeChatPreview::InstallStoredTranscript(bool bPreserveAnchor)
{
	WindowStart=StoredMessages.IsEmpty() ? 0 : StoredMessages[0].MessageIndex; WindowCount=StoredMessages.Num();
	if (!StoredMessages.IsEmpty()) TotalMessages=FMath::Max(TotalMessages,StoredMessages.Last().MessageIndex+1);
	CancelTranscriptPreparation(); TranscriptJobScope.Reset();
	PreparedSession=SelectedSession; PreparedPageGeneration=PageGeneration; PreparedWindowStart=WindowStart;
	PreparedStoredWindowGeneration=StoredWindowGeneration; bPreparedStored=true; bPreparedReuseRows=false;
	bPreparedPreserveAnchor=bPreserveAnchor || SelectedTranscriptMessage().IsSet();
	PreparedStoredEntries=StoredMessages;
	for (const auto& Entry:StoredMessages) PreparedMessageIds.Add(Entry.MessageId);
	bResetMessages=false; bReloadWindow=false; DirtyMessages.Reset(); DirtyDuringPreparation.Reset();
	PreparedTranscript=GetBackgroundJobs().Submit<FPreparedTranscriptWindow>(TranscriptJobScope,
		[Sources=&GetStoredSourceRetirement(),Entries=StoredMessages](const FBackgroundJobCancellation& Cancellation) mutable
		{ return Sources->PrepareWindow(MoveTemp(Entries),Cancellation); });
	SetNotice(FText::GetEmpty());
	RefreshStatus(); QueueUiUpdate();
}

void SNativeChatPreview::TickTranscriptPreparation()
{
	if (!IsPreparingTranscript()) return;
	if (PreparedSession!=SelectedSession || PreparedPageGeneration!=PageGeneration || bPreparedStored!=bViewingStored
		|| PreparedWindowStart!=WindowStart || (bPreparedStored && PreparedStoredWindowGeneration!=StoredWindowGeneration) || bResetMessages || bReloadWindow)
	{ CancelTranscriptPreparation(); return; }
	if (LiveTranscript.IsValid())
	{
		if (!LiveTranscript.IsReady()) return;
		auto Ready=LiveTranscript.Consume();
		if (!Ready.IsSet() || Ready->Window.bCancelled)
		{
			CancelTranscriptPreparation(); bTranscriptPreparationFailed=true;
			SetNotice(LOCTEXT("SnapshotFailed","Messages could not be prepared. Retry loading messages.")); return;
		}
		if (Ready->bObsolete)
		{
			CancelTranscriptPreparation(); bSessionsDirty=true;
			if (!TranscriptManager().GetActiveSession(SelectedSession))
			{
				bTranscriptPreparationFailed=true;
				SetNotice(LOCTEXT("SnapshotSessionClosed","This chat is no longer active. Reopen it from history."));
			}
			else bReloadWindow=true;
			QueueUiUpdate(); return;
		}
		SnapshotStats=Ready->Stats; PreparedLivePlan=MoveTemp(Ready->Plan);
		WindowStart=PreparedWindowStart=PreparedLivePlan->First; TotalMessages=PreparedLivePlan->Total;
		PreparedMessageIds.Reset();
		for (const auto& Message:PreparedLivePlan->Messages) PreparedMessageIds.Add(Message.MessageId);
		PreparedRecallSeed = MoveTemp(Ready->Window.PromptRecall);
		StagedTranscript=MakeUnique<FTranscriptStaging>(MoveTemp(Ready->Window),Presentation);
	}
	if (PreparedTranscript.IsValid())
	{
		if (!PreparedTranscript.IsReady()) return;
		auto Ready=PreparedTranscript.Consume();
		if (!Ready.IsSet() || Ready->bCancelled)
		{
			CancelTranscriptPreparation(); bTranscriptPreparationFailed=true;
			SetNotice(LOCTEXT("PreparationFailed","Message preparation could not finish. Retry loading messages.")); return;
		}
		PreparedRecallSeed = MoveTemp(Ready->PromptRecall);
		StagedTranscript=MakeUnique<FTranscriptStaging>(MoveTemp(Ready.GetValue()),Presentation);
	}
	if (!bStagedReady)
	{
		const auto Result=StagedTranscript->Drain(FTranscriptWorkBudget());
		if (Result==ETranscriptStageResult::Obsolete)
		{
			const bool Preserve=bPreparedPreserveAnchor;
			CancelTranscriptPreparation();
			if (bViewingStored) InstallStoredTranscript(Preserve); else bReloadWindow=true;
			QueueUiUpdate(); return;
		}
		if (Result==ETranscriptStageResult::Pending) return;
		bStagedReady=true;
	}
	// Preserve an active selection. Other controls remain usable, and passive
	// selection does not hold Slate's wake timer open indefinitely.
	if (SelectedTranscriptMessage().IsSet()) return;
	bool bMatches=!PreparedLivePlan.IsSet() || TranscriptManager().ValidateTranscriptSnapshot(*PreparedLivePlan);
	for (int32 Index=0;Index<PreparedMessageIds.Num();++Index)
	{
		if (bViewingStored) bMatches &= StoredMessages.IsValidIndex(Index) && PreparedStoredEntries.IsValidIndex(Index)
			&& StoredMessages[Index].MessageId==PreparedMessageIds[Index] && StoredMessages[Index].Source==PreparedStoredEntries[Index].Source;
		else if (!bDemo && !PreparedLivePlan.IsSet()) bMatches=false;
	}
	if (!bMatches)
	{
		CancelTranscriptPreparation();
		if (bViewingStored) RequestStoredPage(INDEX_NONE,false); else bReloadWindow=true;
		QueueUiUpdate(); return;
	}
	const auto Anchor=CaptureTranscriptAnchor(Rows,Transcript->GetNativeScrollOffset());
	if (!StagedTranscript->Publish(Document,Presentation,Rows,bPreparedReuseRows))
	{
		const bool Preserve=bPreparedPreserveAnchor;
		CancelTranscriptPreparation();
		if (bViewingStored) InstallStoredTranscript(Preserve); else bReloadWindow=true;
		QueueUiUpdate(); return;
	}
	InstalledStoredWindowGeneration = bPreparedStored ? PreparedStoredWindowGeneration : 0;
	WindowMessageIds=MoveTemp(PreparedMessageIds);
	DirtyMessages.Append(DirtyDuringPreparation); DirtyDuringPreparation.Reset();
	if (PreparedRecallSeed.IsSet())
	{
		PromptRecall.ReplaceSeed(SelectedSession, PageGeneration, MoveTemp(PreparedRecallSeed.GetValue()));
		PreparedRecallSeed.Reset();
	}
	PreparedStoredEntries.Reset();
	PreparedLivePlan.Reset();
	bDeferredPresentation=false;
	QueueTranscriptRetirement(MoveTemp(StagedTranscript)); bStagedReady=false;
	Transcript->RequestListRefresh(); RefreshVisibleText();
	{
		TGuardValue<bool> Guard(bRestoringScroll,true);
		if (bFollowLatest && !Rows.IsEmpty()) Transcript->ScrollToTail();
		else if (bPreparedPreserveAnchor) { if (const auto Offset=ResolveTranscriptAnchor(Rows,Anchor)) Transcript->SetNativeScrollOffset(*Offset); }
		else Transcript->SetNativeScrollOffset(0);
	}
	// Newer revisions are still in DirtyMessages. Flush uses their revisioned
	// append path after this consistent snapshot is visible.
	RefreshComposerState(); QueueUiUpdate();
}

bool SNativeChatPreview::IsSessionLoadingHistory() const
{
	if (bDemo || SelectedSession.IsEmpty()) return false;
	const auto* Session = TranscriptManager().GetActiveSession(SelectedSession);
	return Session && Session->bIsLoadingHistory;
}

bool SNativeChatPreview::InstallLiveMessage(int32 Index, bool& bRebuildPresentation)
{
	// One message, in place: every other row keeps its identity, so SListView
	// keeps its widgets. Very large messages keep the worker preparation.
	const int32 Slot = Index - WindowStart;
	if (bDemo || Slot < 0 || Slot > WindowMessageIds.Num()) return false;
	// A focused selection keeps the staged publication path: the replacement
	// waits, ready, until the reader releases the selection.
	if (SelectedTranscriptMessage().IsSet()) return false;
	FACPChatMessage Message; uint64 Revision = 0;
	if (!TranscriptManager().TryGetSessionMessage(SelectedSession, Index, Message, &Revision)) return false;
	if (Slot < WindowMessageIds.Num())
	{
		if (WindowMessageIds[Slot] != Message.MessageId) return false;
		if (Revision != 0 && Document.MessageRevision(Message.MessageId) == Revision) return true;
	}
	if (Document.ClassifyPreparation(Message) == ETranscriptPreparationClass::Background) return false;
	Document.UpdateMessage(Message, Revision);
	if (Slot == WindowMessageIds.Num()) WindowMessageIds.Add(Message.MessageId);
	bRebuildPresentation = true;
	return true;
}

void SNativeChatPreview::ApplyAppendsDuringPreparation()
{
	// Streaming never waits for a window snapshot. Proven appends land on the
	// visible document now and are replayed against the snapshot's older
	// revision after publication.
	if (bDemo || DirtyMessages.IsEmpty()) return;
	auto& Manager = TranscriptManager();
	bool bRebuild = false, bStructureChanged = false;
	for (int32 Index : DirtyMessages)
	{
		DirtyDuringPreparation.Add(Index);
		if (Index < WindowStart || Index >= WindowStart + WindowMessageIds.Num()) continue;
		FACPMessageAppendCursor Cursor; FACPMessageAppend Append; FTranscriptDocumentUpdate Update;
		if (Document.GetAppendCursor(WindowMessageIds[Index - WindowStart], Cursor)
			&& Manager.TryGetSessionMessageAppend(SelectedSession, Index, Cursor, Append)
			&& Document.ApplyAppend(Append, Update))
		{
			bool bRowsChanged = false;
			if (!bRebuild && ProjectAppend(Append, bRowsChanged)) bStructureChanged |= bRowsChanged;
			else bRebuild = true;
		}
	}
	DirtyMessages.Reset();
	if (bRebuild) bStructureChanged |= RebuildPresentation();
	if (bStructureChanged) Transcript->RequestListRefresh();
	RefreshVisibleText();
	if (bFollowLatest && !Rows.IsEmpty() && (bStructureChanged || bVisibleTextPublished))
	{ TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->ScrollToTail(); }
}

void SNativeChatPreview::FlushMessages()
{
	if (bViewingStored || (!bDemo && SelectedSession.IsEmpty())) return;
	if (IsPreparingTranscript())
	{
		if (bResetMessages || bReloadWindow) CancelTranscriptPreparation();
		else { ApplyAppendsDuringPreparation(); return; }
	}
	if (bTranscriptPreparationFailed && !bResetMessages && !bReloadWindow) return;
	PauseFollowForSelection();
	auto& Manager = TranscriptManager();
	const int32 NewTotal = bDemo ? DemoMessageCount : Manager.GetSessionMessageCount(SelectedSession);
	// A history replay empties the collection before refilling it. Keep the
	// rows on screen until messages return instead of publishing a blank page.
	if (!bDemo && NewTotal == 0 && bResetMessages && IsSessionLoadingHistory())
	{
		const double Now = FPlatformTime::Seconds();
		if (ReplayHoldStarted == 0) ReplayHoldStarted = Now;
		if (Now - ReplayHoldStarted < 30.0) { QueueUiUpdate(); return; }
	}
	ReplayHoldStarted = 0;
	int32 GrowFrom = INDEX_NONE;
	if (NewTotal != TotalMessages)
	{
		FTranscriptWindowState State;
		State.OldTotal = TotalMessages; State.NewTotal = NewTotal;
		State.WindowStart = WindowStart; State.WindowCount = WindowMessageIds.Num();
		State.bFollowLatest = bFollowLatest; State.bForceReload = bDemo || bReloadWindow || bResetMessages;
		TotalMessages = NewTotal;
		const auto Change = PlanTranscriptWindowChange(State);
		if (Change.Action == FTranscriptWindowChange::EAction::Reload)
		{ WindowStart = Change.WindowStart; WindowCount = Change.WindowCount; bReloadWindow = true; }
		else if (Change.Action == FTranscriptWindowChange::EAction::Grow) GrowFrom = Change.GrowFrom;
	}
	if (bResetMessages) bReloadWindow=true;
	const FTranscriptAnchor Anchor = CaptureTranscriptAnchor(Rows, Transcript->GetNativeScrollOffset());
	bool bStructureChanged = bReloadWindow;
	bool bRebuildPresentation = bReloadWindow;
	if (bReloadWindow)
	{
		WindowStart=FMath::Clamp(WindowStart,0,FMath::Max(0,TotalMessages-1)); WindowCount=FMath::Clamp(WindowCount,1,TranscriptWindowLimit);
		if (!bDemo) { QueueLiveTranscriptSnapshot(!bResetMessages); return; }
		TArray<FACPChatMessage> Messages;
		TArray<uint64> Revisions;
		if (bDemo) for (int32 Index=WindowStart;Index<FMath::Min(TotalMessages,WindowStart+WindowCount);++Index) Messages.Add(bShowcase ? ShowcaseMessage(Index) : DemoMessage(Index,DemoChunks));
		if (bDemo) for (int32 Index=0;Index<Messages.Num();++Index) Revisions.Add(static_cast<uint64>(DemoChunks+1));
		if (TryPrepareTranscriptWindow(Messages,Revisions,!bResetMessages)) return;
		if (bResetMessages) RetireTranscriptView(Document,Presentation,Rows);
		WindowMessageIds.Reset(); TSet<FGuid> Retained;
		for (int32 Index=0;Index<Messages.Num();++Index)
		{
			const auto& Message=Messages[Index]; WindowMessageIds.Add(Message.MessageId); Retained.Add(Message.MessageId);
			Document.UpdateMessage(Message,Revisions[Index]);
		}
		Document.RetainMessages(Retained);
	}
	else
	{
		// Messages that arrived while the window held the tail join it in place:
		// nothing above them moves, and their rows are the only new widgets.
		for (int32 Index = GrowFrom; GrowFrom != INDEX_NONE && Index < TotalMessages; ++Index)
		{
			if (Index < WindowStart + WindowMessageIds.Num()) continue;
			if (!InstallLiveMessage(Index, bRebuildPresentation)) { QueueLiveTranscriptSnapshot(true); return; }
		}
		if (bFollowLatest && WindowMessageIds.Num() > TranscriptWindowLimit)
		{
			// Following readers keep a bounded tail. Historical pages are never
			// trimmed under the cursor; they stop growing instead.
			const int32 Excess = WindowMessageIds.Num() - TranscriptWindowLimit;
			WindowStart += Excess; WindowMessageIds.RemoveAt(0, Excess);
			TSet<FGuid> Retained; for (const FGuid& Id : WindowMessageIds) Retained.Add(Id);
			Document.RetainMessages(Retained); bRebuildPresentation = true;
		}
		if (!WindowMessageIds.IsEmpty()) WindowCount = FMath::Clamp(FMath::Max(WindowCount, WindowMessageIds.Num()), 1, TranscriptWindowLimit);
		for (int32 Index:DirtyMessages)
		{
			if (Index<WindowStart || Index>=WindowStart+WindowMessageIds.Num()) continue;
			if (!bDemo)
			{
				FACPMessageAppendCursor Cursor; FACPMessageAppend Append; FTranscriptDocumentUpdate Update;
				if (Document.GetAppendCursor(WindowMessageIds[Index-WindowStart], Cursor)
					&& Manager.TryGetSessionMessageAppend(SelectedSession,Index,Cursor,Append)
					&& Document.ApplyAppend(Append,Update))
				{
					bool bProjectedRowsChanged = false;
					if (!bRebuildPresentation && ProjectAppend(Append, bProjectedRowsChanged))
						bStructureChanged |= bProjectedRowsChanged;
					else bRebuildPresentation = true;
					continue;
				}
				// Not a proven append: a tool status, a new part, a finished turn.
				// One bounded in-place update; a snapshot only for huge messages.
				if (InstallLiveMessage(Index, bRebuildPresentation)) continue;
				QueueLiveTranscriptSnapshot(true); return;
			}
			FACPChatMessage Message; uint64 Revision=0;
			if (bDemo) { Message=bShowcase ? ShowcaseMessage(Index) : DemoMessage(Index,DemoChunks); Revision=DemoChunks+1; }
			if (Document.ClassifyPreparation(Message,FACPMessageAppend::MaxCharacters)==ETranscriptPreparationClass::Background)
			{ bReloadWindow=true; FlushMessages(); return; }
			Document.UpdateMessage(Message,Revision); bRebuildPresentation = true;
		}
	}
	if (bRebuildPresentation) bStructureChanged |= RebuildPresentation();
	if (bStructureChanged)
	{
		Transcript->RequestListRefresh();
		if (!bFollowLatest) if (const auto Offset=ResolveTranscriptAnchor(Rows,Anchor)) { bRestoringScroll=true; Transcript->SetNativeScrollOffset(*Offset); bRestoringScroll=false; }
	}
	RefreshVisibleText();
	// Re-pin only when rows or text changed; an unconditional re-pin restarts the
	// list's backfill.
	if (bFollowLatest && !Rows.IsEmpty() && (bStructureChanged || bVisibleTextPublished))
	{ TGuardValue<bool> Guard(bRestoringScroll,true); Transcript->ScrollToTail(); }
	DirtyMessages.Reset(); bResetMessages=false; bReloadWindow=false; RefreshComposerState();
}

FReply SNativeChatPreview::PageMessages(int32 Direction)
{
	ClearTranscriptHit();
	bFollowLatest=false; FollowCheckFrame=0;
	QueueUiUpdate();
	if (bViewingStored)
	{
		if (HistoryPage.IsValid() || bStoredPagePending || StoredMessages.IsEmpty()) return FReply::Handled();
		RequestStoredPage(Direction<0 ? StoredMessages[0].MessageIndex : StoredMessages.Last().MessageIndex,Direction<0,Direction>0);
		return FReply::Handled();
	}
	if (Direction<0) { const int32 Added=FMath::Min(50,WindowStart); WindowStart-=Added; WindowCount=FMath::Min(200,WindowCount+Added); }
	else { WindowStart=FMath::Min(FMath::Max(0,TotalMessages-100),WindowStart+50); WindowCount=100; }
	bReloadWindow=true; FlushMessages(); return FReply::Handled();
}
FReply SNativeChatPreview::JumpToLatest()
{
	ClearTranscriptHit();
	FollowCheckFrame=0;
	QueueUiUpdate();
	if (bViewingStored) { RestoreRecalledDraft(); bFollowLatest=true; ++PageGeneration; PromptRecall.Reset(SelectedSession, PageGeneration); RequestStoredPage(INDEX_NONE,false); return FReply::Handled(); }
	bFollowLatest=true;
	// A window that already holds the tail only needs the scroll; reloading it
	// would throw away every older page the reader had opened.
	if (WindowMessageIds.IsEmpty() || WindowStart+WindowMessageIds.Num()<TotalMessages)
	{ WindowStart=FMath::Max(0,TotalMessages-TranscriptWindowPage); WindowCount=TranscriptWindowPage; bReloadWindow=true; }
	FlushMessages(); return FReply::Handled();
}

void SNativeChatPreview::Tick(const FGeometry& Geometry, double Now, float Delta)
{
	if (bShuttingDown || !bWorkspaceActive) return;
	SCompoundWidget::Tick(Geometry, Now, Delta);
	// A no-op IME end need not emit OnTextChanged. Use the next existing native
	// input/caret tick before the streaming throttle; no additional polling timer.
	ApplyPendingTypography();
	TickTranscriptPreparation();
	PanelHeight = Geometry.GetLocalSize().Y;
	const bool bNewNarrow = Geometry.GetLocalSize().X < FNativeChatStyle::NarrowWidth;
	if (bNarrow != bNewNarrow)
	{
		const bool bHistoryHadFocus = HistoryPanel && HistoryPanel->HasFocusedDescendants();
		bNarrow = bNewNarrow;
		bHistoryDrawerOpen = false;
		if (bHistoryHadFocus && !IsHistoryVisible()) FSlateApplication::Get().SetKeyboardFocus(HistoryToggle, EFocusCause::SetDirectly);
		QueueUiUpdate();
	}
	if (Now - LastFlush < TranscriptStreamTickSeconds) return;
	LastFlush = Now;
	if (FollowCheckFrame && GFrameCounter>=FollowCheckFrame)
	{
		FollowCheckFrame=0;
		// A historical window has its own bottom. Reaching it must not resume
		// follow and abandon that page when the next live message arrives.
		const bool bWindowIncludesLatest=bViewingStored ? !bStoredHasNewer
			: WindowStart+WindowMessageIds.Num()>=TotalMessages;
		bFollowLatest=bWindowIncludesLatest && Transcript->GetScrollDistanceRemaining().Y<=0.000001;
	}
	TickHistory();
	RefreshVisibleText();
	if (bDripPublished || bVisibleTextPublished)
	{
		bDripPublished = false;
		if (bFollowLatest && !Rows.IsEmpty()) { TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->ScrollToTail(); }
	}
	if (bDripPending) QueueUiUpdate();
	// The child's cached width can still include the old rail for a resize
	// frame. Derive the current allocation from our outer geometry instead.
	const float RailWidth = !bNarrow && bShowHistory ? FNativeChatStyle::SidebarWidth : 0.0f;
	const float NewWrapWidth = FMath::Clamp(Geometry.GetLocalSize().X - RailWidth - FNativeChatStyle::TranscriptInset, 40.0f, 720.0f);
	if (!FMath::IsNearlyEqual(WrapWidth,NewWrapWidth,1.0f))
	{
		WrapWidth=NewWrapWidth;
		if (bFollowLatest && !Rows.IsEmpty()) { TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->ScrollToTail(); }
		QueueUiUpdate();
	}
	if (bSessionsDirty) RefreshSessions();
	if (bReloadWindow || bResetMessages || !DirtyMessages.IsEmpty()) FlushMessages();
	if (bOptionsDirty) RefreshAgentOptions();
	if (PendingHistorySearchMessage && !IsPreparingTranscript() && !bStoredPagePending && !HistoryPage.IsValid() && !bReloadWindow && !bResetMessages)
		ResolvePendingHistoryHit();
	if (PendingOption && FPlatformTime::Seconds() - PendingOption->Started > 15.0)
	{
		if (PendingOption->SessionId == SelectedSession) SetNotice(LOCTEXT("OptionsUnconfirmed", "The agent has not confirmed the setting change. Showing its current settings; you can retry."));
		PendingOption.Reset(); bOptionsDirty = true;
	}
	if (bDemoStreaming)
	{
		bDemoStreaming=++DemoChunks<80; MarkPresentationChanged(9999); FlushMessages();
		if (!bDemoStreaming) SetNotice(LOCTEXT("DemoDone","Demo complete. Older/newer pages retain a bounded transcript window."));
	}
	RefreshComposerState();
#if WITH_DEV_AUTOMATION_TESTS
	TickSmoke();
#endif
}

FString SNativeChatPreview::SessionAgent() const
{
	const FACPActiveSession* Session = TranscriptManager().GetActiveSession(SelectedSession);
	return Session ? Session->Metadata.AgentName : FString();
}

void SNativeChatPreview::RefreshAgentOptions()
{
	bOptionsDirty = false;
	AgentOptions = bDemo ? TArray<FAgentOption>() : ReadAgentOptions(SelectedSession, SessionAgent());
	if (PendingOption.IsSet())
	{
		// A response for another chat must not replace the focused chat's controls.
		const auto Confirmed = ReadAgentOptions(PendingOption->SessionId, PendingOption->AgentName);
		const FAgentOption* Option = Confirmed.FindByPredicate([&](const FAgentOption& O)
		{ return O.Id == PendingOption->Id && O.Current == PendingOption->Value; });
		if (Option)
		{
			PersistConfirmedOption(PendingOption->AgentName, *Option);
			if (Option->IsModel())
			{
				FACPSessionManager::Get().UpdateSessionModel(PendingOption->SessionId, Option->Current);
				bSessionsDirty = true;
			}
			const bool bSelected = PendingOption->SessionId == SelectedSession;
			UE_LOG(LogTemp, Display, TEXT("NativeChatOptions: confirmed %s=%s for session %s"), *Option->Id, *Option->Current, *PendingOption->SessionId);
			PendingOption.Reset();
			if (bSelected) SetNotice(FText::FromString(Option->Name + TEXT(": ") + Option->CurrentLabel()));
		}
	}
	CacheOptionsLabel();
}

bool SNativeChatPreview::CanChangeOptions() const
{
	return !bDemo && !bViewingStored && !bNeedsResume && !SelectedSession.IsEmpty()
		&& !AgentOptions.IsEmpty() && !IsBusy() && !PendingOption.IsSet()
		&& !(SessionFeedback.Contains(SelectedSession) && SessionFeedback[SelectedSession].IsConnecting());
}

FText SNativeChatPreview::OptionsLabel() const
{
	if (bDemo) return LOCTEXT("DemoOptions", "Local demo");
	if (SelectedSession.IsEmpty()) return LOCTEXT("StartForOptions", "Agent options");
	if (bViewingStored || bNeedsResume) return LOCTEXT("ResumeForOptions", "Resume for agent options");
	if (PendingOption.IsSet() && PendingOption->SessionId == SelectedSession) return LOCTEXT("ApplyingOptions", "Applying setting…");
	return CachedOptionsLabel;
}

void SNativeChatPreview::CacheOptionsLabel()
{
	FText Model;
	for (const auto& Option : AgentOptions) if (Option.IsModel()) { Model = FText::FromString(Option.CurrentLabel()); break; }
	if (Model.IsEmpty()) Model = AgentOptions.IsEmpty() ? LOCTEXT("AgentOptionsLabel", "Agent options") : LOCTEXT("SessionSettingsLabel", "Session settings");
	FFormatOrderedArguments Labels{Model};
	for (const auto& Option : AgentOptions)
	{
		if (Option.IsReasoning()) Labels.Add(FText::FromString(Option.CurrentLabel()));
		const FString NormalId = Option.Id.ToLower().Replace(TEXT("-"), TEXT("" )).Replace(TEXT("_"), TEXT(""));
		if ((NormalId == TEXT("fast") || NormalId == TEXT("fastmode")) && (Option.Current == TEXT("true") || Option.Current == TEXT("on"))) Labels.Add(LOCTEXT("FastOption", "Fast"));
	}
	CachedOptionsLabel = FText::Join(FText::AsCultureInvariant(TEXT("  /  ")), Labels);
}

void SNativeChatPreview::ChangeOption(const FString& SessionId, const FString& OptionId, const FString& Value)
{
	if (SessionId != SelectedSession || !CanChangeOptions()) return;
	const FString Agent = SessionAgent();
	FString Error;
	if (!ApplyAgentOption(SessionId, Agent, OptionId, Value, Error))
	{
		SetNotice(FText::FromString(Error)); RefreshAgentOptions(); return;
	}
	PendingOption = FPendingOption{SessionId, Agent, OptionId, Value, FPlatformTime::Seconds()};
	QueueUiUpdate();
	SetNotice(LOCTEXT("WaitingOption", "Waiting for the agent to confirm the setting..."));
	RefreshAgentOptions();
}

void SNativeChatPreview::AddOptionChoices(FMenuBuilder& Menu, const FAgentOption& Option, const FString& SessionId)
{
	if (Option.IsModel() && Option.Choices.Num()>12)
	{
		TWeakPtr<SNativeChatPreview> WeakPreview=SharedThis(this);
		Menu.AddWidget(MakeOptionPicker(Option,[WeakPreview,SessionId,Id=Option.Id](const FString& Value) { if (auto Self=WeakPreview.Pin()) Self->ChangeOption(SessionId,Id,Value); }),FText::GetEmpty(),true,false);
		return;
	}
	FString PreviousGroup;
	for (const auto& Choice : Option.Choices)
	{
		if (!Choice.Group.IsEmpty() && Choice.Group != PreviousGroup)
		{
			Menu.AddMenuSeparator(); Menu.AddWidget(SNew(STextBlock).Text(FText::FromString(Choice.Group)), FText::GetEmpty(), true);
			PreviousGroup = Choice.Group;
		}
		Menu.AddMenuEntry(FText::FromString(Choice.Name), FText::FromString(Choice.Description), FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSPLambda(this, [this, SessionId, Id = Option.Id, Value = Choice.Value] { ChangeOption(SessionId, Id, Value); }),
				FCanExecuteAction::CreateSPLambda(this, [this, SessionId] { return SessionId == SelectedSession && CanChangeOptions(); }),
				FIsActionChecked::CreateLambda([Current = Option.Current, Value = Choice.Value] { return Current == Value; })),
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
}

TSharedRef<SWidget> SNativeChatPreview::BuildOptionsMenu()
{
	RefreshAgentOptions();
	const FString SessionId = SelectedSession;
	FMenuBuilder Menu(true, nullptr);
	if (AgentOptions.IsEmpty())
	{
		Menu.AddWidget(SNew(STextBlock).Text(LOCTEXT("OptionsNeedConnection", "Model choices appear after the agent connects. Check the connection status above the composer."))
			.Font(FNativeChatStyle::Get().LabelFont).AutoWrapText(true), FText(), true);
		Menu.AddMenuEntry(LOCTEXT("EnterSends", "Enter sends a message"), LOCTEXT("EnterSendsTip", "Shift+Enter inserts a new line. When disabled, use Ctrl/Cmd+Enter to send."), FSlateIcon(),
			FUIAction(FExecuteAction::CreateSPLambda(this, [this] { FString Error; if (!SetNativeChatPreferenceChecked(ENativeChatPreference::EnterToSend, !bEnterToSend, Error)) SetNotice(FText::FromString(Error)); }), FCanExecuteAction(), FIsActionChecked::CreateSPLambda(this, [this] { return bEnterToSend; })), NAME_None, EUserInterfaceActionType::ToggleButton);
		return Menu.MakeWidget();
	}

	if (!CanChangeOptions()) Menu.AddWidget(SNew(STextBlock).Text(PendingOption
		? LOCTEXT("OptionsPending", "Waiting for a setting change to finish. You can keep reading or drafting in any chat.")
		: LOCTEXT("OptionsBusy", "Settings are read-only while the agent is working or reconnecting."))
		.Font(FNativeChatStyle::Get().LabelFont).AutoWrapText(true), FText(), true);
	Menu.BeginSection(NAME_None, LOCTEXT("SessionSettingsMenu", "Session settings"));
	for (const auto& Option : AgentOptions) if (Option.IsModel()) AddOptionChoices(Menu, Option, SessionId);
	Menu.EndSection();
	Menu.BeginSection(NAME_None, LOCTEXT("OtherSettings", "Agent options"));
	for (const auto& Option : AgentOptions)
	{
		if (Option.IsModel()) continue;
		if (Option.bBoolean)
		{
			Menu.AddMenuEntry(FText::FromString(Option.Name), FText::FromString(Option.Description), FSlateIcon(),
				FUIAction(
					FExecuteAction::CreateSPLambda(this, [this, SessionId, Id = Option.Id, Value = FString(Option.Current == TEXT("true") ? TEXT("false") : TEXT("true"))] { ChangeOption(SessionId, Id, Value); }),
					FCanExecuteAction::CreateSPLambda(this, [this, SessionId] { return SessionId == SelectedSession && CanChangeOptions(); }),
					FIsActionChecked::CreateLambda([Current = Option.Current] { return Current == TEXT("true"); })),
				NAME_None, EUserInterfaceActionType::ToggleButton);
		}
		else
		{
			Menu.AddSubMenu(FText::FromString(Option.Name + TEXT("  /  ") + Option.CurrentLabel()), FText::FromString(Option.Description),
				FNewMenuDelegate::CreateSPLambda(this, [this, Option, SessionId](FMenuBuilder& SubMenu) { AddOptionChoices(SubMenu, Option, SessionId); }));
		}
	}
	Menu.EndSection();
	return Menu.MakeWidget();
}

bool SNativeChatPreview::HasPendingInteraction() const
{
	return Permissions.ContainsByPredicate([this](const FPendingPermission& Pending) { return Pending.SessionId==SelectedSession; })
		|| Forms.ContainsByPredicate([this](const FPendingForm& Form) { return Form.SessionId==SelectedSession; });
}
bool SNativeChatPreview::IsBusy() const
{
	if (bViewingStored) return bStoredPagePending || HistoryPage.IsValid();
	if (bDemo) return bDemoStreaming;
	const FACPActiveSession* Session = TranscriptManager().GetActiveSession(SelectedSession);
	return HasPendingInteraction() || BusySessions.Contains(SelectedSession) || (Session && (Session->CurrentStreamingMessageIndex != INDEX_NONE || Session->bIsLoadingHistory));
}
bool SNativeChatPreview::CanSend() const
{
	return bCanSend;
}
void SNativeChatPreview::RefreshComposerState()
{
	if (IsMatchedFixture()) { bCanSend = bNeedsResume = false; RefreshStatus(); return; }
	if (PlanGoal) SetNativePlanGoalSession(PlanGoal.ToSharedRef(), bDemo ? FString() : SelectedSession);
	if (RemoteStatus) SetNativeRemoteStatusSession(RemoteStatus.ToSharedRef(), bDemo ? FString() : SelectedSession);
#if WITH_DEV_AUTOMATION_TESTS
	if (bDemo && UsageIndicator && !UsageFixtureId.IsEmpty()) SetNativeUsageSession(UsageIndicator.ToSharedRef(), UsageFixtureId);
	else
#endif
	if (UsageIndicator) SetNativeUsageSession(UsageIndicator.ToSharedRef(), bDemo ? FString() : SelectedSession);
	const FACPActiveSession* Active=TranscriptManager().GetActiveSession(SelectedSession);
	if (UsagePill)
	{
		// A stored chat names its agent on its rail row; with no chat open the
		// meter follows the agent a new chat would use.
		const auto* Row = Active ? nullptr : Sessions.FindByPredicate([this](const auto& Item) { return Item->Id == SelectedSession; });
		// A hidden pane (Studio, Terminal, a closed split) shows no meter, so it polls nothing.
		const FString PillAgent = bDemo || !bWorkspaceActive ? FString() : Active ? Active->Metadata.AgentName : Row ? (*Row)->Agent : SelectedSession.IsEmpty() && SelectedAgent ? *SelectedAgent : FString();
		// This runs on every keystroke; resolve the agent's configuration only when the agent changes.
		if (!UsagePillAgent.IsSet() || *UsagePillAgent != PillAgent)
		{
			UsagePillAgent = PillAgent;
			SetNativeUsagePillAgent(UsagePill.ToSharedRef(), NativeRateLimitAgent(PillAgent));
		}
	}
	bNeedsResume=!bDemo && Active && !Active->bIsConnected && !Active->bIsLoadingHistory && !FNeoStackAgentRuntimeService::Get().HasLiveSession(SelectedSession);
	RefreshStatus();
	if (!bDemo && TranscriptManager().IsSessionPersistenceBusy(SelectedSession)) { bCanSend=false; return; }
	if (bViewingStored || bNeedsResume) { bCanSend=!SelectedSession.IsEmpty() && !bStoredPagePending && !HistoryPage.IsValid(); return; }
	bCanSend=Composer && !bDemo && !SelectedSession.IsEmpty() && TranscriptManager().GetActiveSession(SelectedSession)
		&& !IsBusy() && !(SessionFeedback.Contains(SelectedSession) && SessionFeedback[SelectedSession].IsConnecting()) && !FACPAttachmentManager::Get().HasPendingAttachments(SelectedSession) && !(PendingOption && PendingOption->SessionId==SelectedSession)
		&& !Composer->GetText().ToString().TrimStartAndEnd().IsEmpty();
}
void SNativeChatPreview::SetNotice(const FText& Notice)
{
	Status = Notice;
	RefreshStatus();
	QueueUiUpdate();
}

void SNativeChatPreview::StartReadinessFeedback()
{
	const auto StopTimer = [this]
	{
		if (const auto Timer = ReadinessTimer.Pin()) UnRegisterActiveTimer(Timer.ToSharedRef());
		ReadinessTimer.Reset(); bReadinessFresh = false; bReadinessAwaiting = false;
	};
	if (bDemo || bShuttingDown || !bWorkspaceActive || SelectedSession.IsEmpty())
	{ StopTimer(); ReadinessSession.Reset(); return; }
	const auto* Feedback = SessionFeedback.Find(SelectedSession);
	bool Managed = false;
	const auto* Active = FACPSessionManager::Get().GetActiveSession(SelectedSession);
	if (!bDemo && !bShuttingDown && bWorkspaceActive && Feedback && Feedback->IsConnecting() && Active)
		for (const auto& Config : FACPAgentManager::Get().GetAllAgentConfigs())
			if (Config.AgentName == Active->Metadata.AgentName && (Config.RegistryId == TEXT("codex-acp") || Config.RegistryId == TEXT("claude-acp"))) Managed = true;
	if (!Managed) { StopTimer(); ReadinessSession.Reset(); return; }
	const FString Configuration = FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().SavedRevision;
	if (ReadinessSession != SelectedSession || ReadinessPage != PageGeneration || ReadinessConfiguration != Configuration)
	{
		StopTimer(); ReadinessSession = SelectedSession; ReadinessPage = PageGeneration; ReadinessConfiguration = Configuration;
		ReadinessDeadline = FPlatformTime::Seconds() + 180.;
	}
	if (ReadinessTimer.IsValid() || FPlatformTime::Seconds() >= ReadinessDeadline) return;
	const FString OwnedSession = ReadinessSession; const uint64 OwnedPage = ReadinessPage;
	ReadinessTimer = RegisterActiveTimer(1.f, FWidgetActiveTimerDelegate::CreateLambda(
		[Weak = TWeakPtr<SNativeChatPreview>(SharedThis(this)), OwnedSession, OwnedPage, Configuration](double, float)
		{
			const auto Self = Weak.Pin();
			if (!Self) return EActiveTimerReturnType::Stop;
			const auto* Current = Self->SessionFeedback.Find(OwnedSession);
			if (Self->bShuttingDown || !Self->bWorkspaceActive || Self->SelectedSession != OwnedSession
				|| Self->PageGeneration != OwnedPage || FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().SavedRevision != Configuration
				|| !Current || !Current->IsConnecting() || FPlatformTime::Seconds() >= Self->ReadinessDeadline)
			{
				Self->ReadinessTimer.Reset(); Self->bReadinessFresh = false; Self->bReadinessAwaiting = false;
				Self->RefreshStatus();
				return EActiveTimerReturnType::Stop;
			}
			auto& Bridge = FRuntimeHostSessionBridge::Get();
			// Never present a cached snapshot from before this selected startup.
			// A full asynchronous updater request must finish in this scope first.
			if (Self->bReadinessAwaiting && !Bridge.AreAgentUpdatesPending()) Self->bReadinessFresh = true;
			if (!Bridge.AreAgentUpdatesPending())
			{
				Bridge.RequestAgentUpdates(false);
				Self->bReadinessAwaiting = Bridge.AreAgentUpdatesPending();
			}
			Self->RefreshStatus();
			return EActiveTimerReturnType::Continue;
		}));
}

static FText FlattenStatusLabel(const FText& Text)
{
	FString Line = Text.ToString();
	if (!Line.Contains(TEXT("\n")) && !Line.Contains(TEXT("\r"))) return Text;
	Line.ReplaceInline(TEXT("\r\n"), TEXT(" ")); Line.ReplaceInline(TEXT("\r"), TEXT(" ")); Line.ReplaceInline(TEXT("\n"), TEXT(" "));
	return FText::AsCultureInvariant(Line);
}

void SNativeChatPreview::RefreshStatus()
{
	StartReadinessFeedback();
	FChatStatusContext Context;
	Context.bWaitingForInput=HasPendingInteraction();
	const FACPActiveSession* Active=TranscriptManager().GetActiveSession(SelectedSession);
	Context.bLoadingHistory=IsPreparingTranscript() || bStoredPagePending || (bViewingStored && HistoryPage.IsValid()) || (Active && Active->bIsLoadingHistory);
	Context.bApplyingOption=PendingOption && PendingOption->SessionId==SelectedSession;
	Context.bPreparingAttachments=!IsMatchedFixture() && !bDemo && !SelectedSession.IsEmpty() && FACPAttachmentManager::Get().HasPendingAttachments(SelectedSession);
	Context.bWorking=IsBusy(); Context.bSaved=bViewingStored; Context.bNeedsResume=bNeedsResume; Context.Notice=Status;
	const FSessionFeedback Empty;
	const FSessionFeedback* Feedback=bViewingStored ? nullptr : SessionFeedback.Find(SelectedSession);
	FText NewStatus=bDemo ? Status : ResolveChatStatus(Feedback ? *Feedback : Empty, Context);
	if (!bDemo && TranscriptManager().IsSessionClosing(SelectedSession)) NewStatus = LOCTEXT("SavingBeforeClose", "Saving chat…");
	else if (!bDemo && TranscriptManager().IsSessionPersistenceBusy(SelectedSession)) NewStatus = LOCTEXT("PendingChatAction", "Finishing chat action…");
	const FString PersistenceError = bDemo ? FString() : TranscriptManager().GetSessionPersistenceError(SelectedSession);
	bPersistenceFailed = !PersistenceError.IsEmpty();
	if (bPersistenceFailed) NewStatus = FText::Format(LOCTEXT("ChatNotSavedDetail", "Chat not saved. {Error}"),
		FFormatNamedArguments{{TEXT("Error"), FText::FromString(PersistenceError)}});
	if (!bDemo && Active && Feedback && Feedback->IsConnecting() && ReadinessTimer.IsValid()
		&& bReadinessFresh && ReadinessSession == SelectedSession && ReadinessPage == PageGeneration)
	{
		FString RegistryId;
		for (const auto& Config : FACPAgentManager::Get().GetAllAgentConfigs())
			if (Config.AgentName == Active->Metadata.AgentName) { RegistryId = Config.RegistryId; break; }
		const FText Readiness = NeoStackManagedReadiness::Describe(FRuntimeHostSessionBridge::Get().GetCachedAgentUpdates(), RegistryId);
		if (!Readiness.IsEmpty()) NewStatus = FText::Format(LOCTEXT("StatusAndReadiness", "{Status} {Readiness}"),
			FFormatNamedArguments{{TEXT("Status"), NewStatus}, {TEXT("Readiness"), Readiness}});
	}
	if (!CachedStatus.EqualTo(NewStatus))
	{
		CachedStatus=NewStatus;
		// The compact strip is one line; a multi-line notice keeps its full text
		// in the tooltip. Single-line text stays the live localized FText.
		CachedStatusLabel=bPersistenceFailed ? LOCTEXT("HistoryNotSaved", "Chat not saved")
			: FlattenStatusLabel(NewStatus);
	}
	// Opening a chat is how its "finished" mark is acknowledged.
	FinishedSessions.Remove(SelectedSession);
	for (const auto& Item:Sessions)
	{
		FNativeSessionSignalState Signal;
		Signal.bAttention=Permissions.ContainsByPredicate([&](const FPendingPermission& P) { return P.SessionId==Item->Id; })
			|| Forms.ContainsByPredicate([&](const FPendingForm& F) { return F.SessionId==Item->Id; });
		const FSessionFeedback* State=SessionFeedback.Find(Item->Id);
		Signal.bError=State && !State->Error.IsEmpty(); Signal.bConnecting=State && State->IsConnecting();
		Signal.bBusy=BusySessions.Contains(Item->Id); Signal.bFinished=FinishedSessions.Contains(Item->Id);
		Item->Signal=ResolveNativeSessionSignal(Signal);
		const FText Label=Item->Signal==ENativeSessionSignal::Attention ? LOCTEXT("ChatNeedsInput","Reply needed") : Item->Signal==ENativeSessionSignal::Error ? LOCTEXT("ChatFailed","Error")
			: Item->Signal==ENativeSessionSignal::Connecting ? LOCTEXT("ChatConnecting","Connecting") : Item->Signal==ENativeSessionSignal::Working ? LOCTEXT("ChatWorking","Working")
			: Item->Signal==ENativeSessionSignal::Finished ? LOCTEXT("ChatFinished","Finished") : FText::GetEmpty();
		if (!Item->StateLabel.EqualTo(Label)) Item->StateLabel=Label;
	}
}

void SNativeChatPreview::SetActionResult(const FString& Json)
{
	QueueUiUpdate();
	TSharedPtr<FJsonObject> Object;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object) && Object)
	{
		FString Message;
		const bool bHasError=Object->TryGetStringField(TEXT("error"), Message);
		if (!bHasError) Object->TryGetStringField(TEXT("message"), Message);
		bool bAccepted=true; Object->TryGetBoolField(TEXT("accepted"), bAccepted);
		bool bSuccess=true; Object->TryGetBoolField(TEXT("success"), bSuccess);
		if (bHasError || !bAccepted || !bSuccess) SessionFeedback.FindOrAdd(SelectedSession).Fail((Message.IsEmpty() ? LOCTEXT("TheRequestCouldNotBeCompletedTryAgainacab81", "The request could not be completed. Try again.") : FText::FromString(Message)));
		else if (!Message.IsEmpty()) SetNotice(FText::FromString(Message));
		RefreshStatus();
	}
}
FReply SNativeChatPreview::NewChat()
{
	if (!SelectedAgent) { SetNotice(LOCTEXT("Configure", "Choose an agent in Settings to get started.")); return OpenSettings(); }
	GetSetupIntent()->ChooseAgent(*SelectedAgent);
	return FReply::Handled();
}

bool SNativeChatPreview::StartNewChat(const FString& AgentName, const FString& RequestedAuthMethod)
{
	const TSharedRef<SNativeChatPreview> KeepAlive = SharedThis(this);
	if (bShuttingDown) return false;
	if (FACPSessionManager::Get().GetActiveSessionCount() >= FACPSessionManager::MaxActiveSessions)
	{ SetNotice(LOCTEXT("Limit", "Close an active chat from its menu before creating another.")); return false; }
	const FString RequestedAgent = AgentName;
	const auto IntentAtStart = SetupIntent;
	const uint64 IntentGeneration = IntentAtStart ? IntentAtStart->GetGeneration() : 0;
	const FString Json = FAgentService::Get().CreateSession(RequestedAgent, RequestedAuthMethod);
	// Service callbacks may close the widget or replace the user's setup target.
	if (bShuttingDown || SetupIntent != IntentAtStart || (IntentAtStart && IntentAtStart->GetGeneration() != IntentGeneration)) return false;
	TSharedPtr<FJsonObject> Result; FString Id;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result) || !Result || !Result->TryGetStringField(TEXT("sessionId"), Id) || Id.IsEmpty())
	{ SetActionResult(Json); return false; }
	RefreshSessions();
	if (bShuttingDown || SetupIntent != IntentAtStart || (IntentAtStart && IntentAtStart->GetGeneration() != IntentGeneration)) return false;
	SelectedAgent = MakeShared<FString>(RequestedAgent);
	for (const auto& Item : Sessions) if (Item->Id == Id) { SessionList->SetSelection(Item); break; }
	if (!bShuttingDown) FSlateApplication::Get().SetKeyboardFocus(Composer, EFocusCause::SetDirectly);
	return !bShuttingDown;
}
FReply SNativeChatPreview::Send()
{
	if (!CanSend()) return FReply::Handled();
	const auto KeepAlive = SharedThis(this);
	const FNativeAttachmentTarget Target = CaptureAttachmentTarget();
	if (bViewingStored || bNeedsResume)
	{
		SessionFeedback.FindOrAdd(SelectedSession).BeginWork(); SetNotice(FText::GetEmpty());
		const FString Json=FAgentService::Get().ResumeSession(Target.SessionId);
		if (bShuttingDown || SelectedSession != Target.SessionId || PageGeneration != Target.Generation) return FReply::Handled();
		SetActionResult(Json);
		TSharedPtr<FJsonObject> Result; bool bSuccess=false;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Result) && Result && Result->TryGetBoolField(TEXT("success"),bSuccess) && bSuccess
			&& FACPSessionManager::Get().GetActiveSession(SelectedSession))
		{
			CancelTranscriptPreparation(); StoredMessages.Reset(); ++StoredWindowGeneration;
			bViewingStored=false; RefreshSessions();
			for (const auto& Item:Sessions) if (Item->Id==Target.SessionId) { SelectSessionView(Item, true); break; }
		}
		RefreshComposerState();
		return FReply::Handled().SetUserFocus(Composer.ToSharedRef(),EFocusCause::SetDirectly);
	}
	const FString Prompt = Composer->GetText().ToString();
	const auto& Attachments = FACPAttachmentManager::Get();
	const bool bTextOnly = Attachments.GetAttachmentCount(Target.SessionId) == 0 && !Attachments.HasPendingAttachments(Target.SessionId);
	const FString Json = FAgentService::Get().SendPrompt(Target.SessionId, Prompt);
	CompleteSend(Json, Target, Prompt, bTextOnly);
	return !bShuttingDown && SelectedSession == Target.SessionId && PageGeneration == Target.Generation
		? FReply::Handled().SetUserFocus(Composer.ToSharedRef(), EFocusCause::SetDirectly) : FReply::Handled();
}

void SNativeChatPreview::CompleteSend(const FString& Json, const FNativeAttachmentTarget& Target, const FString& Prompt, bool bTextOnly)
{
	// Service callbacks may close the view or select a different chat. A receipt
	// for the previous owner must never clear that chat's newly visible draft.
	if (bShuttingDown || SelectedSession != Target.SessionId || PageGeneration != Target.Generation) return;
	SetActionResult(Json);
	TSharedPtr<FJsonObject> Result; bool bAccepted = false;
	if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result) && Result && Result->TryGetBoolField(TEXT("accepted"), bAccepted) && bAccepted)
	{
		// A synchronous service callback can reject startup before this receipt
		// returns. Do not erase that failure or its still-visible draft.
		if (const auto* Feedback = SessionFeedback.Find(SelectedSession); Feedback && Feedback->bTerminalFailure)
		{ RefreshComposerState(); return; }
		PromptRecall.RecordAccepted(bTextOnly ? Prompt : FString());
		SessionFeedback.FindOrAdd(SelectedSession).BeginWork(); SetNotice(FText::GetEmpty()); BusySessions.Add(SelectedSession);
		Composer->SetText(FText::GetEmpty()); Drafts.Remove(SelectedSession); bFollowLatest = true; RefreshComposerState();
	}
}
FReply SNativeChatPreview::Stop()
{
	if (bDemo) { bDemoStreaming = false; SetNotice(LOCTEXT("DemoStopped", "Demo streaming stopped.")); }
	else
	{
		const FString Json=FAgentService::Get().CancelPrompt(SelectedSession); SetActionResult(Json);
		TSharedPtr<FJsonObject> Result; bool bAccepted=false;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Result) && Result && Result->TryGetBoolField(TEXT("accepted"), bAccepted) && bAccepted)
			SessionFeedback.FindOrAdd(SelectedSession).bStopping=IsBusy();
		RefreshStatus();
	}
	return FReply::Handled();
}

void SNativeChatPreview::RefreshPermissions()
{
	QueueUiUpdate();
	PermissionBox->ClearChildren();
	if (bDemo) return;
	const auto& Style = FNativeChatStyle::Get();
	for (FPendingPermission& Pending : Permissions)
	{
		if (Pending.SessionId != SelectedSession) continue;
		if (Pending.Request.bIsAskUserQuestion)
		{
			if (!Pending.Form)
			{
				Pending.Form=SNew(SNativeChatForm).Model(MakeQuestionForm(Pending.Request))
					.OnSubmit([Id=Pending.SessionId,RequestId=Pending.Request.RequestId](const TSharedRef<FJsonObject>& Content,bool bDecline,FString& Error)
					{
						TSharedRef<FJsonObject> Meta=MakeShared<FJsonObject>(); Meta->SetObjectField(TEXT("answers"),Content);
						TSharedPtr<FJsonObject> OutcomeMeta = bDecline ? TSharedPtr<FJsonObject>() : TSharedPtr<FJsonObject>(Meta);
						return FRuntimeHostSessionBridge::Get().RespondToPermission(Id,RequestId,bDecline ? TEXT("skip") : TEXT("submit"),OutcomeMeta);
					});
			}
			PermissionBox->AddSlot().AutoHeight()[Pending.Form.ToSharedRef()];
			continue;
		}
		// An approval to leave plan mode is a go-ahead, not a risky tool call.
		const bool bPlanReady = IsNativePlanReadyRequest(Pending.Request.ToolCall.ToolCallId, Pending.Request.ToolCall.Title);
		const FLinearColor Accent = bPlanReady ? FNativeChatStyle::Allow() : FNativeChatStyle::Attention();
		TSharedRef<SVerticalBox> Card = SNew(SVerticalBox);
		Card->AddSlot().AutoHeight()
		[SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(FNativeChatStyle::IconSize).HeightOverride(FNativeChatStyle::IconSize)
				[SNew(SImage).Image(FAppStyle::GetBrush(bPlanReady ? "Icons.Success" : "Icons.Lock")).ColorAndOpacity(FSlateColor(Accent))]]
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center).Padding(6, 0, 0, 0)
			[SNew(STextBlock).Text(bPlanReady ? LOCTEXT("PlanReadyHeading", "Ready to code?") : LOCTEXT("PermissionRequired", "Permission required"))
				.Font(Style.StrongFont).ColorAndOpacity(FSlateColor(Accent))]];
		Card->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
		[SNew(STextBlock).Text(Pending.Request.ToolCall.Title.IsEmpty() ? LOCTEXT("PermissionToolRequest", "Tool request") : FText::FromString(Pending.Request.ToolCall.Title))
			.Font(Style.LabelFont).AutoWrapText(true)];
		if (!Pending.Request.ToolCall.RawInput.IsEmpty())
		{
			Card->AddSlot().AutoHeight().Padding(0, 4, 0, 0)
			[SNew(SExpandableArea).InitiallyCollapsed(true).AllowAnimatedTransition(false).AreaTitle(LOCTEXT("ToolInput", "Tool input"))
				.AreaTitleFont(Style.LabelFont).HeaderPadding(FMargin(2))
				.BodyContent()
				[SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[SNew(SNativeMessageText).Text(FText::FromString(Pending.Request.ToolCall.RawInput.Left(2000)))
						.IsReadOnly(true).Font(Style.LabelFont).AutoWrapText(true)]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
					[SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButtonLabelAndIcon")
						.Text(Pending.Request.ToolCall.RawInput.Len() > 2000 ? LOCTEXT("CopyFullInput", "Preview shortened — copy full input") : LOCTEXT("CopyInput", "Copy input"))
						.OnClicked_Lambda([Input = Pending.Request.ToolCall.RawInput] { FPlatformApplicationMisc::ClipboardCopy(*Input); return FReply::Handled(); })]]];
		}
		if (!Pending.Decision) Pending.Decision=MakeShared<FPermissionDecisionState>();
		const TSharedRef<FPermissionDecisionState> Decision=Pending.Decision.ToSharedRef();
		TSharedRef<SWrapBox> Options = SNew(SWrapBox).UseAllottedSize(true);
		for (const FACPPermissionOption& Option : Pending.Request.Options)
		{
			// Green allows and red declines, so the choice reads from across the room.
			const ENativePermissionTone Tone = NativePermissionTone(Option.Kind);
			const FButtonStyle& ToneStyle = Tone == ENativePermissionTone::Allow ? Style.AllowButton : Tone == ENativePermissionTone::Reject ? Style.RejectButton : Style.NeutralDecisionButton;
			const FLinearColor ToneColor = Tone == ENativePermissionTone::Allow ? FNativeChatStyle::Allow() : FNativeChatStyle::Reject();
			Options->AddSlot().Padding(0, 6, 6, 0)
			[SNew(SBox).MaxDesiredWidth(240).MinDesiredHeight(30)
			[SNew(SButton).ButtonStyle(&ToneStyle).ToolTipText(FText::FromString(Option.Name))
				.Tag(Tone == ENativePermissionTone::Allow ? FName("NativeChat.Permission.Allow") : Tone == ENativePermissionTone::Reject ? FName("NativeChat.Permission.Reject") : FName("NativeChat.Permission.Option"))
				.ContentPadding(FMargin(12, 5)).VAlign(VAlign_Center)
				.IsEnabled_Lambda([Decision] { return !Decision->IsLocked(); })
				.OnClicked_Lambda([Decision,SessionId=Pending.SessionId,RequestId=Pending.Request.RequestId,OptionId=Option.OptionId]
				{
					if (Decision->IsLocked()) return FReply::Handled();
					Decision->bSubmitted=FRuntimeHostSessionBridge::Get().RespondToPermission(SessionId,RequestId,OptionId);
					Decision->SentAt=FPlatformTime::Seconds();
					Decision->Status=Decision->bSubmitted ? LOCTEXT("PermissionSent","Response sent.") : LOCTEXT("PermissionFailed","Could not send the response. Try again.");
					return FReply::Handled();
				})
				[SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
					[SNew(SBox).WidthOverride(12).HeightOverride(12).Visibility(Tone == ENativePermissionTone::Neutral ? EVisibility::Collapsed : EVisibility::HitTestInvisible)
						[SNew(SImage).Image(FAppStyle::GetBrush(Tone == ENativePermissionTone::Reject ? "Icons.X" : "Icons.Check")).ColorAndOpacity(FSlateColor(ToneColor))]]
					+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
					[SNew(STextBlock).Text(FText::FromString(Option.Name)).Font(Style.StrongFont).AutoWrapText(true)]]]];
		}
		Card->AddSlot().AutoHeight()[Options];
		Card->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[SNew(STextBlock).Tag("NativeChat.Permission.Status")
			.Text_Lambda([Decision] { return Decision->bSubmitted && !Decision->IsLocked() ? LOCTEXT("PermissionUnconfirmed","The agent has not confirmed this response. You can answer again.") : Decision->Status; }).Font(Style.LabelFont)
			.AutoWrapText(true).Visibility_Lambda([Decision] { return Decision->Status.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })];
		PermissionBox->AddSlot().AutoHeight().Padding(0, 6, 0, 2)
		[SNew(SBorder).Tag("NativeChat.PermissionCard").BorderImage(bPlanReady ? &Style.PlanReadyCard : &Style.PermissionCard).Padding(FMargin(10, 8))[Card]];
	}
	for (const auto& Form:Forms) if (Form.SessionId==SelectedSession) PermissionBox->AddSlot().AutoHeight().Padding(0,6)[Form.Widget.ToSharedRef()];
}

void SNativeChatPreview::AddElicitation(const FString& SessionId,const FString& RequestId,const TSharedRef<FJsonObject>& Request)
{
	if (Forms.ContainsByPredicate([&](const FPendingForm& Form) { return Form.SessionId==SessionId && Form.Id==RequestId; })) return;
	TSharedRef<SWidget> Widget=SNew(SNativeChatForm).Model(ParseElicitationForm(Request))
		.OnSubmit([SessionId,RequestId](const TSharedRef<FJsonObject>& Content,bool bDecline,FString& Error)
		{
			TSharedRef<FJsonObject> Response=MakeShared<FJsonObject>(); Response->SetStringField(TEXT("action"),bDecline ? TEXT("decline") : TEXT("accept"));
			if (!bDecline) Response->SetObjectField(TEXT("content"),Content);
			FString Json; FJsonSerializer::Serialize(Response,TJsonWriterFactory<>::Create(&Json));
			return FRuntimeHostSessionBridge::Get().RespondToElicitation(SessionId,RequestId,Json);
		});
	Forms.Add({SessionId,RequestId,Widget}); BusySessions.Add(SessionId);
	RefreshPermissions(); RefreshComposerState();
}

void SNativeChatPreview::HydratePendingRequests()
{
	if (bDemo || SelectedSession.IsEmpty()) return;
	const auto* Feedback = SessionFeedback.Find(SelectedSession);
	if (Feedback && Feedback->bTerminalFailure) { RefreshPermissions(); RefreshComposerState(); return; }
	auto& Bridge=FRuntimeHostSessionBridge::Get();
	for (const auto& Pending:Bridge.GetPendingPermissionRequests(SelectedSession))
		if (!Permissions.ContainsByPredicate([&](const FPendingPermission& P) { return P.SessionId==Pending.SessionId && P.Request.RequestId==Pending.Request.RequestId; }))
			Permissions.Add({Pending.SessionId,Pending.AgentName,Pending.Request,nullptr});
	for (const auto& Pending:Bridge.GetPendingElicitationRequests(SelectedSession))
		if (Pending.Request) AddElicitation(Pending.SessionId,Pending.RequestId,Pending.Request.ToSharedRef());
	const auto RuntimeState=Bridge.GetSessionState(SelectedSession);
	if (RuntimeState.IsSet()) SessionFeedback.FindOrAdd(SelectedSession).State = RuntimeState.GetValue();
	if (HasPendingInteraction() || (RuntimeState.IsSet() && RuntimeState.GetValue()==EACPClientState::Prompting)) BusySessions.Add(SelectedSession);
	else if (RuntimeState.IsSet()) BusySessions.Remove(SelectedSession);
	RefreshPermissions(); RefreshComposerState();
}

void SNativeChatPreview::SearchSavedHistory()
{
	if (bShuttingDown || bDemo || SelectedSession.IsEmpty()) return;
	const FString Id = SelectedSession; const FGuid RevealOwner = FGuid::NewGuid();
	OpenNativeHistorySearch(Id, SharedThis(this), FNativeHistorySearchNavigate::CreateSPLambda(this,
		[this, Id, RevealOwner](const FNativeHistorySearchMatch& Match) { NavigateHistoryMatch(Id, Match, RevealOwner); }),
		FSimpleDelegate::CreateSP(this, &SNativeChatPreview::ClearTranscriptHitForOwner, RevealOwner));
}

void SNativeChatPreview::NavigateHistoryMatch(const FString& Id, const FNativeHistorySearchMatch& Match, const FGuid& RevealOwner)
{
	if (!RevealOwner.IsValid()) return;
	if (bShuttingDown || bDemo || Match.MessageIndex < 0 || !Match.MessageId.IsValid() || Match.Highlight.Len() > 128) return;
	if (!SelectedSession.Equals(Id, ESearchCase::CaseSensitive))
	{
		SetNotice(LOCTEXT("SearchOtherChat", "Select the chat being searched before opening its saved result."));
		return;
	}
	if (const auto Workspace = CurrentWorkspace.Pin()) RevealNativeWorkspacePane(Workspace.ToSharedRef(), SharedThis(this));
	ClearTranscriptHit();
	RestoreRecalledDraft(); CancelTranscriptPreparation(); ++PageGeneration;
	PromptRecall.Reset(SelectedSession, PageGeneration);
	PendingHistorySearchMessage = FPendingHistoryHit{Id, Match.Highlight, PageGeneration, Match.MessageId, Match.MessageIndex, Match.PartIndex, Match.SourceOffset, RevealOwner};
	bFollowLatest = false; FollowCheckFrame = 0;
	if (bViewingStored)
	{
		// Seek directly by the original store index. No provider is resumed and
		// no full transcript is loaded just to reveal a result.
		bResetMessages = false; bReloadWindow = false;
		RequestStoredPage(Match.MessageIndex - 1, false, true);
	}
	else
	{
		WindowStart = Match.MessageIndex; WindowCount = 100;
		bReloadWindow = true; bResetMessages = true; DirtyMessages.Reset();
	}
	QueueUiUpdate();
	// Keep keyboard focus and existing text selection with the search owner.
}

void SNativeChatPreview::ResolvePendingHistoryHit()
{
	if (!PendingHistorySearchMessage) return;
	const auto Pending = MoveTemp(PendingHistorySearchMessage.GetValue()); PendingHistorySearchMessage.Reset();
	if (bShuttingDown || !bWorkspaceActive || Pending.Page != PageGeneration
		|| !Pending.SessionId.Equals(SelectedSession, ESearchCase::CaseSensitive)) return;
	// The saved index is part of the original result's identity. A reused GUID
	// elsewhere in a replaced page must not inherit the prior target accent.
	if (bViewingStored && !StoredMessages.ContainsByPredicate([&](const FStoredTranscriptEntry& Entry)
		{ return Entry.MessageIndex == Pending.MessageIndex && Entry.MessageId == Pending.MessageId; }))
	{ SetNotice(LOCTEXT("SearchMatchChangedIndex", "That saved message has changed or is unavailable. Search the chat again.")); return; }
	const int32 Index = Rows.IndexOfByPredicate([&](const FTranscriptBlockPtr& Row) { return Row->Id.MessageId == Pending.MessageId; });
	if (Index == INDEX_NONE)
	{ SetNotice(LOCTEXT("SearchMatchChanged", "That saved message has changed or is unavailable. Search the chat again.")); return; }
	const auto& Parts = Document.GetParts(Pending.MessageId);
	if (Parts.IsValidIndex(Pending.PartIndex) && NativeTranscriptHitSourceMatches(Parts[Pending.PartIndex], Pending.SourceOffset, Pending.Literal))
	{
		FLoadedSearchMatch Match; Match.MessageId = Pending.MessageId; Match.Revision = Document.MessageRevision(Pending.MessageId);
		Match.PartIndex = Pending.PartIndex; Match.Offset = Pending.SourceOffset; Match.Context.Highlight = Pending.Literal;
		if (RevealLoadedSearchMatch(Match, Pending.RevealOwner) != ELoadedSearchReveal::Missing) return;
	}
	// Legacy/tool representations may differ from display text. Mark the exact
	// saved message only; never infer a Markdown range from its source offset.
	const auto& Target = Rows[Index];
	GetTranscriptHit()->Show({SelectedSession, PageGeneration, Document.MessageRevision(Pending.MessageId), Target->Id, Target->TextRevision, Pending.RevealOwner}, Target, {});
	bFollowLatest = false; FollowCheckFrame = 0;
	TGuardValue<bool> Guard(bRestoringScroll, true); Transcript->SetNativeScrollOffset(Index); QueueUiUpdate();
}

TSharedRef<SWidget> SNativeChatPreview::BuildViewMenu()
{
	FMenuBuilder Menu(true,nullptr);
	if (!bDemo && !SelectedSession.IsEmpty())
	{
		// Capture the chat this menu describes. A modeless action must never
		// silently operate on whichever chat is selected when it completes.
		const FString Id=SelectedSession;
		FString Title;
		FString AgentName;
		for (const auto& Item:Sessions) if (Item->Id==Id) { Title=Item->Title; AgentName=Item->Agent; break; }
		auto AddAction=[&](ENativeSessionAction Action, const FText& Label, const FText& Tip)
		{
			Menu.AddMenuEntry(Label,Tip,FSlateIcon(),FUIAction(FExecuteAction::CreateSPLambda(this,
				[this,Action,Id,Title] { RunSessionAction(Action,Id,Title); })));
		};
		Menu.AddMenuEntry(LOCTEXT("SearchSavedChat", "Search saved history…"), LOCTEXT("SearchSavedChatTip", "Search all saved message pages without loading the entire chat"), FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SNativeChatPreview::SearchSavedHistory)));
		AddAction(ENativeSessionAction::Rename,LOCTEXT("RenameChat","Rename chat…"),LOCTEXT("RenameChatTip","Give this saved chat a recognizable name (F2)"));
		AddAction(ENativeSessionAction::ExportMarkdown,LOCTEXT("ExportChat","Export chat…"),LOCTEXT("ExportChatTip","Save the complete stored conversation to files"));
		AddAction(ENativeSessionAction::TerminalCommand,LOCTEXT("TerminalChat","Continue in terminal…"),LOCTEXT("TerminalChatTip","Show a resume command for supported agents"));
		if (!AgentName.IsEmpty() && !FACPAgentManager::Get().IsChatGatewayAgent(AgentName))
			Menu.AddMenuEntry(LOCTEXT("SignInOptions", "Sign-in options…"), LOCTEXT("SignInOptionsTip", "Choose an advertised sign-in method for this chat, then retry when ready"), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSPLambda(this, [this, Id, AgentName, Title] { OpenAuthOptions(Id, AgentName, FText::FromString(Title.Left(200))); })));
		AddAction(ENativeSessionAction::StopRemoteControl,LOCTEXT("StopRemoteChat","Stop remote control…"),LOCTEXT("StopRemoteChatTip","Disconnect remote control for this chat"));
		Menu.AddMenuEntry(LOCTEXT("OpenChatInBrowser","Open in browser"),LOCTEXT("OpenChatInBrowserTip","Show this chat in the runtime's local page. It keeps working there while the editor is closed or restarting."),FSlateIcon(),
			FUIAction(FExecuteAction::CreateSPLambda(this,[Id]
			{
				const FString Url=FRuntimeHostSessionBridge::Get().GetDaemonPageLaunchUrl(Id);
				if (!Url.IsEmpty()) NeoStackUrl::Open(Url);
			}),FCanExecuteAction::CreateLambda([] { return FRuntimeHostSessionBridge::Get().IsDaemonAttached() && !FRuntimeHostSessionBridge::Get().GetDaemonPageUrl().IsEmpty(); })));
		AddAction(ENativeSessionAction::Delete,LOCTEXT("DeleteChat","Delete chat…"),LOCTEXT("DeleteChatTip","Review and delete this saved conversation"));
		Menu.AddMenuSeparator();
	}
	Menu.AddMenuEntry(LOCTEXT("Settings", "Settings…"), LOCTEXT("SettingsTip", "Configure accounts, agents and plugin preferences (Ctrl/Cmd+,)"), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this,[this] { OpenSettings(); })));
	Menu.AddMenuEntry(LOCTEXT("CloseChat", "Close active chat"), LOCTEXT("CloseChatTip", "Disconnect this agent and free an active slot. Saved messages remain available."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this,[this] { CloseCurrentSession(); }), FCanExecuteAction::CreateSPLambda(this,[this] { return !bDemo && FACPSessionManager::Get().GetActiveSession(SelectedSession)!=nullptr; })));
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(LOCTEXT("EnterSends","Enter sends a message"),LOCTEXT("EnterSendsTip","Shift+Enter inserts a new line. When disabled, use Ctrl/Cmd+Enter to send."),FSlateIcon(),
		FUIAction(FExecuteAction::CreateSPLambda(this,[this] { FString Error;
			if (!SetNativeChatPreferenceChecked(ENativeChatPreference::EnterToSend,!bEnterToSend,Error)) SetNotice(FText::FromString(Error));
		}),FCanExecuteAction(),FIsActionChecked::CreateSPLambda(this,[this] { return bEnterToSend; })),NAME_None,EUserInterfaceActionType::ToggleButton);
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(LOCTEXT("Demo","Run local 10,000-message demo"),LOCTEXT("DemoHint","Diagnostic sample data. No network or agent requests."),FSlateIcon(),FUIAction(FExecuteAction::CreateSP(this,&SNativeChatPreview::ShowDemo)));
	return Menu.MakeWidget();
}

void SNativeChatPreview::RunSessionAction(ENativeSessionAction Action, const FString& SessionId, const FString& Title)
{
	if (bShuttingDown || SessionId.IsEmpty()) return;
	OpenNativeSessionAction(Action,SessionId,Title,AsShared(),
		FOnNativeSessionActionComplete::CreateSP(this,&SNativeChatPreview::OnSessionActionComplete));
}

void SNativeChatPreview::OnSessionActionComplete(const FNativeSessionActionResult& Result)
{
	if (bShuttingDown || Result.bCancelled) return;
	if (!Result.bSuccess)
	{
		// The action dialog retains its result even when another chat is open.
		// A failed export or rename must not become an agent transport failure.
		if (SelectedSession==Result.SessionId) SetNotice(Result.Message);
		QueueUiUpdate(); return;
	}
	if (Result.Action==ENativeSessionAction::Delete)
	{
		HistorySessions.RemoveAll([&](const auto& Item) { return Item.Metadata.SessionId==Result.SessionId; });
		Drafts.Remove(Result.SessionId); BusySessions.Remove(Result.SessionId); FinishedSessions.Remove(Result.SessionId); SessionFeedback.Remove(Result.SessionId);
		CommandsBySession.Remove(Result.SessionId);
		Permissions.RemoveAll([&](const auto& Item) { return Item.SessionId==Result.SessionId; });
		Forms.RemoveAll([&](const auto& Item) { return Item.SessionId==Result.SessionId; });
		if (PendingOption && PendingOption->SessionId==Result.SessionId) PendingOption.Reset();
		if (SelectedSession==Result.SessionId)
		{
			++PageGeneration; bStoredPagePending=false; bViewingStored=false; bNeedsResume=false;
			bStoredHasOlder=bStoredHasNewer=bHistoryReadFailed=false;
			SelectedSession.Reset(); StoredMessages.Reset(); WindowMessageIds.Reset();
			PromptRecall.Reset(SelectedSession, PageGeneration);
			CancelTranscriptPreparation(); RetireTranscriptView(Document,Presentation,Rows); DirtyMessages.Reset(); TotalMessages=0;
			Composer->SetText(FText::GetEmpty()); Transcript->RequestListRefresh();
			SessionList->ClearSelection(); CacheChatTitle(); SetNotice(Result.Message);
		}
	}
	else if (SelectedSession==Result.SessionId) SetNotice(Result.Message);
	if (Result.Action==ENativeSessionAction::Rename || Result.Action==ENativeSessionAction::Delete)
	{
		// Discard any catalog read started before the mutation committed.
		++HistoryGeneration; HistoryOffset=0; HistoryQueryDue=0;
		bHistoryQueryPending=true; bSessionsDirty=true;
	}
	RefreshPermissions(); RefreshAttachments(); RefreshComposerState(); QueueUiUpdate();
}

FSignInCardView SNativeChatPreview::CurrentSignInView() const
{
	if (bDemo || bShuttingDown || SelectedSession.IsEmpty()) return {};
	const auto* Session = FACPSessionManager::Get().GetActiveSession(SelectedSession);
	if (!Session) return {};
	const auto& Bridge = FRuntimeHostSessionBridge::Get();
	// Sign-in restarts a stopped chat. Until the runtime reports it stopped, the
	// sign-in window could only save a choice, so the card waits for that.
	const auto State = Bridge.GetSessionState(SelectedSession);
	const bool bStopped = State.IsSet() && (*State == EACPClientState::Error || *State == EACPClientState::Disconnected);
	return ResolveSignInCardView(Session->Metadata.AgentName, bStopped && Bridge.SessionNeedsAuthentication(SelectedSession),
		Bridge.GetAuthProgress(SelectedSession), Bridge.GetAuthFailure(SelectedSession));
}

void SNativeChatPreview::SubmitSignInCode(const FString& Code, FText& OutError)
{
	const FString SessionId = SelectedSession;
	const TWeakPtr<SNativeChatSignInCard> Card = SignInCard;
	FString Error;
	const bool bSent = FRuntimeHostSessionBridge::Get().SubmitAuthInput(SessionId, Code,
		[Card](bool bOk, const FString& Message)
		{
			if (const auto Live = Card.Pin()) Live->SetSubmitError(bOk ? FText::GetEmpty() : FText::FromString(Message.Left(400)));
		}, &Error);
	if (!bSent) OutError = Error.IsEmpty() ? LOCTEXT("SignInCodeNotSent", "The code could not be sent.") : FText::FromString(Error.Left(400));
}

void SNativeChatPreview::OpenAuthOptions(const FString& SessionId, const FString& AgentName, const FText& Title, const FString& InitialMethodId)
{
	if (bShuttingDown || bDemo || SessionId.IsEmpty() || AgentName.IsEmpty()) return;
	if (PendingAccountSignIn == SessionId) PendingAccountSignIn.Reset();
	if (auto Existing=AuthWindow.Pin()) { Existing->SetContent(SNullWidget::NullWidget); Existing->RequestDestroyWindow(); }
	NeoStackNativeAgentAuth::FContext Context;
	Context.ProjectDirectory=FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
	Context.ProviderId=FRuntimeHostSessionBridge::ProviderIdForAgent(AgentName);
	Context.SessionId=SessionId;
	Context.ConfigurationRevision=FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().SavedRevision;
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	const uint64 ExpectedPage = PageGeneration;
	const auto IsCurrent = [Weak, Context, AgentName, ExpectedPage]
	{
		const auto Self = Weak.Pin();
		const auto* Session = FACPSessionManager::Get().GetActiveSession(Context.SessionId);
		return Self && !Self->bShuttingDown && Self->SelectedSession == Context.SessionId && Self->PageGeneration == ExpectedPage
			&& Session && Session->Metadata.AgentName == AgentName
			&& FRuntimeHostSessionBridge::ProviderIdForAgent(AgentName) == Context.ProviderId
			&& FRuntimeHostSessionBridge::Get().GetAgentConfigurationApplyState().SavedRevision == Context.ConfigurationRevision;
	};
	TFunction<bool(const NeoStackNativeAgentAuth::FContext&, const FString&, FString&)> SignIn;
	const auto RuntimeState = FRuntimeHostSessionBridge::Get().GetSessionState(SessionId);
	if (RuntimeState && (*RuntimeState == EACPClientState::Error || *RuntimeState == EACPClientState::Disconnected))
	{
		SignIn = [Weak, Context, IsCurrent](const NeoStackNativeAgentAuth::FContext& Confirmed, const FString& Method, FString& Error)
		{
			if (!(Confirmed == Context) || !IsCurrent())
			{
				UE_LOG(LogNeoStackAI, Log, TEXT("NativeChat: sign-in for %s refused: the chat or its configuration changed"), *Context.SessionId);
				Error = LOCTEXT("ThisChatChangedReopenSignInOptions2b274e", "This chat changed. Reopen sign-in options.").ToString(); return false;
			}
			const auto Self = Weak.Pin();
			Self->SessionFeedback.FindOrAdd(Context.SessionId).BeginWork();
			Self->SessionFeedback.FindOrAdd(Context.SessionId).ApplyState(EACPClientState::Initializing, LOCTEXT("RestartingSignIn", "Restarting sign-in..."));
			Self->SetNotice(FText::GetEmpty());
			const bool Accepted = FRuntimeHostSessionBridge::Get().BeginAuthenticationRetry(Context.SessionId, Method, IsCurrent,
				[Weak, IsCurrent](bool Started, const FString& Message)
				{
					if (!IsCurrent()) return;
					if (const auto Owner = Weak.Pin())
					{
						Owner->SetNotice(Started ? FText::GetEmpty() : FText::FromString(Message));
						Owner->RefreshComposerState(); Owner->QueueUiUpdate();
					}
				}, &Error);
			if (!Accepted) { if (IsCurrent()) { Self->SessionFeedback.FindOrAdd(Context.SessionId).Fail(FText::FromString(Error)); Self->SetNotice(FText::FromString(Error)); } return false; }
			if (IsCurrent())
			{
				if (auto Auth = Self->AuthWindow.Pin()) Auth->RequestDestroyWindow();
				Self->RefreshComposerState(); Self->QueueUiUpdate();
			}
			return true;
		};
	}
	const auto Panel=BuildNativeAgentAuthSettings(Context, nullptr, IsCurrent, MoveTemp(SignIn), InitialMethodId);
	auto Window=SNew(SWindow).Title(FText::Format(LOCTEXT("AgentSignInOptions", "{Agent} · Sign-in options"),
		FFormatNamedArguments{{TEXT("Agent"), FText::FromString(AgentName.Left(160))}}))
		.ClientSize(FVector2D(520, 600)).MinWidth(320).MinHeight(300).SupportsMaximize(false).SupportsMinimize(false)
		[SNew(SBorder).BorderImage(&FNativeChatStyle::Get().Panel).Padding(12)
			.ToolTipText(Title)[Panel]];
	Window->SetOnWindowClosed(FOnWindowClosed::CreateLambda([Weak=TWeakPtr<SWidget>(Panel)](const TSharedRef<SWindow>&)
	{ if (auto Widget=Weak.Pin()) ShutdownNativeAgentAuthSettings(Widget.ToSharedRef()); }));
	AuthWindow=Window;
	ShowNativePreviewWindow(Window,SharedThis(this));
}

TSharedRef<FNativeChatSetupIntent> SNativeChatPreview::GetSetupIntent()
{
	if (!SetupIntent)
	{
		const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
		SetupIntent = MakeShared<FNativeChatSetupIntent>(
			[Weak](const FString& Name, FACPAgentConfig& Out) { const auto Self = Weak.Pin(); return Self && !Self->bShuttingDown && FACPAgentManager::Get().GetAgentConfig(Name, Out); },
			[Weak](const FString& Name)
			{
				const auto Self = Weak.Pin(); if (!Self || !Self->StartNewChat(Name)) return false;
				if (const auto Workspace = CurrentWorkspace.Pin()) RevealNativeWorkspacePane(Workspace.ToSharedRef(), Self.ToSharedRef());
				if (Self->SettingsWindow && Self->SettingsWindow->IsSetup()) Self->CloseSetupSettings();
				return true;
			},
			FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) if (!Self->bShuttingDown) Self->OpenSettings(Self->SetupIntent); }),
			FSimpleDelegate::CreateLambda([Weak] { if (auto Self = Weak.Pin()) if (!Self->bShuttingDown) Self->CloseSetupSettings(); }),
			[Weak](const FText& Message) { if (auto Self = Weak.Pin()) if (!Self->bShuttingDown) Self->SetNotice(Message); });
	}
	return SetupIntent.ToSharedRef();
}

void SNativeChatPreview::CloseSetupSettings()
{
	if (SettingsWindow) SettingsWindow->Close();
	if (bShuttingDown || !bWorkspaceActive) return;
	if (auto Window = FSlateApplication::Get().FindWidgetWindow(SharedThis(this))) Window->BringToFront();
	FocusComposer();
}

FReply SNativeChatPreview::OpenSettings(TSharedPtr<FNativeChatSetupIntent> Intent, FName Section)
{
	if (bShuttingDown) return FReply::Handled();
	if (!SettingsWindow)
	{
		const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
		SettingsWindow = MakeUnique<FNativeChatSettingsWindow>([Weak](const TSharedRef<SWindow>& Window, bool bNew)
		{
			if (auto Self = Weak.Pin()) if (!Self->bShuttingDown)
			{ if (bNew) ShowNativePreviewWindow(Window, Self.ToSharedRef()); else Window->BringToFront(); }
		}, [Persist = bPersistOnboarding](TSharedPtr<FNativeChatSetupIntent> Pending) -> TSharedRef<SWidget>
		{ return BuildNativeChatSettings(MoveTemp(Pending), Persist); });
	}
	if (!Section.IsNone()) SettingsWindow->OpenSection(Section);
	else SettingsWindow->Open(MoveTemp(Intent));
	return FReply::Handled();
}

FReply SNativeChatPreview::CloseCurrentSession()
{
	if (bDemo || !FACPSessionManager::Get().GetActiveSession(SelectedSession)) return FReply::Handled();
	const FString Id=SelectedSession;
	if (ClosingSessions.Contains(Id)) return FReply::Handled();
	Drafts.FindOrAdd(Id)=PromptRecall.PersistedText(Composer->GetText().ToString());
	ClosingSessions.Add(Id);
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	FString CloseError;
	if (!CloseNativeSession(Id, [Weak, Id](bool bSaved, const FString& Error)
	{
		const auto Self = Weak.Pin();
		if (!Self || Self->bShuttingDown || !Self->ClosingSessions.Remove(Id)) return;
		if (!bSaved)
		{
			Self->SessionFeedback.FindOrAdd(Id).Fail(FText::FromString(Error));
			Self->RefreshComposerState(); Self->QueueUiUpdate(); return;
		}
		if (Self->PendingOption && Self->PendingOption->SessionId == Id) Self->PendingOption.Reset();
		Self->BusySessions.Remove(Id); Self->FinishedSessions.Remove(Id); Self->SessionFeedback.Remove(Id);
		Self->Permissions.RemoveAll([&](const FPendingPermission& P) { return P.SessionId==Id; });
		Self->Forms.RemoveAll([&](const FPendingForm& F) { return F.SessionId==Id; });
		// Completion belongs to this chat, not whichever chat the user navigated to.
		if (Self->SelectedSession == Id)
		{
			TSharedPtr<FSessionItem> Item;
			for (const auto& Candidate : Self->Sessions) if (Candidate->Id == Id) { Item=Candidate; break; }
			if (Item) Self->SelectSession(Item, ESelectInfo::Direct);
		}
		Self->bSessionsDirty=true; Self->bHistoryQueryPending=true;
		Self->HistoryOffset=0; ++Self->HistoryGeneration;
		Self->RefreshComposerState(); Self->QueueUiUpdate();
	}, CloseError))
	{
		ClosingSessions.Remove(Id);
		SessionFeedback.FindOrAdd(Id).Fail(FText::FromString(CloseError)); RefreshStatus(); QueueUiUpdate();
		return FReply::Handled();
	}
	RefreshComposerState(); QueueUiUpdate();
	return FReply::Handled();
}

FNativeAttachmentTarget SNativeChatPreview::CaptureAttachmentTarget() const
{
	return {SelectedSession, PageGeneration};
}

bool SNativeChatPreview::IsAttachmentTargetCurrent(const FNativeAttachmentTarget& Target) const
{
	return !IsMatchedFixture() && !bDemo && !bShuttingDown && Target.IsSet() && Target.SessionId == SelectedSession
		&& Target.Generation == PageGeneration && (bViewingStored || TranscriptManager().GetActiveSession(Target.SessionId));
}

void SNativeChatPreview::ShowAttachmentIngress(const FNativeAttachmentTarget& Target, const FNativeAttachmentIngressResult& Result)
{
	if (!IsAttachmentTargetCurrent(Target)) return;
	if (Result.Accepted > 0) RestoreRecalledDraft();
	SetNotice(FText::Format(LOCTEXT("AttachmentBatchStatus", "{0}\n{1}"), Result.Summary(), Result.Details()));
	RefreshComposerState();
}

void SNativeChatPreview::ShowAssetIngress(const FNativeAttachmentTarget& Target, const FNativeAssetReferenceIngressResult& Result)
{
	if (!IsAttachmentTargetCurrent(Target)) return;
	if (Result.Added > 0) RestoreRecalledDraft();
	SetNotice(FText::Format(LOCTEXT("AssetBatchStatus", "{0}\n{1}"), Result.Summary(), Result.Details()));
	RefreshComposerState();
}

FReply SNativeChatPreview::AttachFiles()
{
	const FNativeAttachmentTarget Target = CaptureAttachmentTarget();
	if (!IsAttachmentTargetCurrent(Target)) return FReply::Handled();
	RestoreRecalledDraft();
	// A native file dialog runs a nested event loop. Keep this view alive and
	// revalidate its identity after the dialog and every admitted-file callback.
	const auto KeepAlive = SharedThis(this);
	if (IDesktopPlatform* Desktop=FDesktopPlatformModule::Get())
	{
		TArray<FString> Files;
		if (Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()),LOCTEXT("AttachFilesDialog", "Attach files").ToString(),FPaths::ProjectDir(),FString(),LOCTEXT("AllFilesFilter", "All files").ToString() + TEXT(" (*.*)|*.*"),EFileDialogFlags::Multiple,Files))
		{
			const auto Result = AdmitNativeAttachmentPaths(Files, Target,
				[this](const FNativeAttachmentTarget& Expected) { return IsAttachmentTargetCurrent(Expected); });
			ShowAttachmentIngress(Target, Result);
		}
	}
	return IsAttachmentTargetCurrent(Target)
		? FReply::Handled().SetUserFocus(Composer.ToSharedRef(),EFocusCause::SetDirectly) : FReply::Handled();
}

FReply SNativeChatPreview::AttachSelectedAssets()
{
	const FNativeAttachmentTarget Target = CaptureAttachmentTarget();
	if (!IsAttachmentTargetCurrent(Target)) return FReply::Handled();
	RestoreRecalledDraft();
	const auto KeepAlive = SharedThis(this);
	TArray<FAssetData> Assets;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().GetSelectedAssets(Assets);
	const auto Result = AdmitNativeAssetReferences(Assets, 0, Target,
		[this](const FNativeAttachmentTarget& Expected) { return IsAttachmentTargetCurrent(Expected); });
	if (Assets.IsEmpty() && IsAttachmentTargetCurrent(Target)) SetNotice(LOCTEXT("SelectAssets","Select assets in the Content Browser, then attach them here."));
	else ShowAssetIngress(Target, Result);
	return IsAttachmentTargetCurrent(Target)
		? FReply::Handled().SetUserFocus(Composer.ToSharedRef(),EFocusCause::SetDirectly) : FReply::Handled();
}

void SNativeChatPreview::RefreshAttachments()
{
	if (!AttachmentBox) return;
	QueueUiUpdate();
	AttachmentBox->ClearChildren();
	if (bDemo || SelectedSession.IsEmpty()) return;
	const int32 Preparing=FACPAttachmentManager::Get().GetPendingAttachmentCount(SelectedSession);
	if (Preparing>0) AttachmentBox->AddSlot().Padding(0,0,6,4)[SNew(STextBlock).Font(FNativeChatStyle::Get().LabelFont)
		.Text(FText::Format(LOCTEXT("PendingAttachments","Preparing {0} attachment(s)…"),FText::AsNumber(Preparing)))];
	for (const FACPContextAttachment& Attachment:FACPAttachmentManager::Get().GetAttachments(SelectedSession))
	{
		FString Name;
		switch (Attachment.Type)
		{
		case EACPAttachmentType::BlueprintNode: Name=Attachment.NodeAttachment.NodeTitle; break;
		case EACPAttachmentType::Blueprint: Name=Attachment.BlueprintAttachment.DisplayName; break;
		case EACPAttachmentType::ImageAsset: Name=Attachment.ImageAttachment.DisplayName; break;
		case EACPAttachmentType::FileAsset: Name=Attachment.FileAttachment.DisplayName; break;
		case EACPAttachmentType::Actor: Name=Attachment.ActorAttachment.ActorLabel; break;
		default: Name=Attachment.GenericObjectAttachment.DisplayName; break;
		}
		AttachmentBox->AddSlot().Padding(0, 0, 4, 4)
		[
			BuildNativeAttachmentChip(Name, FSimpleDelegate::CreateLambda([Id = SelectedSession, AttachmentId = Attachment.AttachmentId]
			{
				FACPAttachmentManager::Get().RemoveAttachment(Id, AttachmentId);
			}))
		];
	}
}

FReply SNativeChatPreview::HandleComposerKey(const FKeyEvent& Event)
{
	// Diagnostic input exercises Slate editing only. No provider, OS clipboard,
	// attachment or completion action can escape the owned fixture.
	if (IsMatchedFixture())
	{
		if ((Event.GetKey() == EKeys::V || Event.GetKey() == EKeys::Enter)
			&& (Event.IsControlDown() || Event.IsCommandDown())) return FReply::Handled();
		return FReply::Unhandled();
	}
	if (Event.GetKey() == EKeys::Enter && !Event.IsRepeat()) Composer->bAcceptedEnterHeld = false;
	if (Event.GetKey() == EKeys::V && !Event.IsRepeat()) Composer->bImagePasteHeld = false;
	if (Composer->IsComposing()) return FReply::Unhandled();
	if (Event.GetKey() == EKeys::V && (Event.IsControlDown() || Event.IsCommandDown())
		&& !Event.IsAltDown() && !Event.IsShiftDown())
	{
		if (Event.IsRepeat() && Composer->bImagePasteHeld) return FReply::Handled();
		const FNativeAttachmentTarget Target = CaptureAttachmentTarget();
		FACPClipboardImageCapture Capture;
#if WITH_DEV_AUTOMATION_TESTS
		if (ClipboardCaptureForTest) Capture = ClipboardCaptureForTest();
		else
#endif
		Capture = FACPClipboardImageReader::CaptureImageFromClipboard();
		// Text paste remains Slate's operation. Never clear or replace the draft
		// while capturing an image, and never carry an OS clipboard pointer away.
		if (!Capture.bImagePresent && Capture.Error.IsEmpty()) return FReply::Unhandled();
		Composer->bImagePasteHeld = true;
		if (bShuttingDown || SelectedSession != Target.SessionId || PageGeneration != Target.Generation) return FReply::Handled();
		if (!Capture.IsValid())
		{
			SetNotice(Capture.Error.IsEmpty() ? LOCTEXT("ClipboardUnsupported", "This clipboard image format is not supported.") : FText::FromString(Capture.Error));
			return FReply::Handled();
		}
		if (bDemo || !Target.IsSet())
		{
			SetNotice(LOCTEXT("ClipboardNeedsChat", "Open a chat before attaching an image."));
			return FReply::Handled();
		}
		if (!IsAttachmentTargetCurrent(Target)) return FReply::Handled();
		RestoreRecalledDraft();
		const bool bQueued = FACPAttachmentManager::Get().QueueCapturedClipboardImage(Target.SessionId, MoveTemp(Capture));
		if (IsAttachmentTargetCurrent(Target))
		{
			if (bQueued) SetNotice(FText::GetEmpty());
			RefreshComposerState();
		}
		return FReply::Handled();
	}
	// Suppress only repeats of the Enter that accepted a completion. Ordinary
	// Enter/newline routing and modifier behavior remain owned by the composer.
	if (Event.GetKey() == EKeys::Enter && Event.IsRepeat() && Composer->bAcceptedEnterHeld
		&& !Event.IsShiftDown() && !Event.IsControlDown() && !Event.IsCommandDown() && !Event.IsAltDown())
	{
		return FReply::Handled();
	}
	bool ContextAccepted = false;
	if (ContextPicker && NativeContextPickerKey(ContextPicker.ToSharedRef(), Event, ContextAccepted))
	{
		Composer->bAcceptedEnterHeld = ContextAccepted && Event.GetKey() == EKeys::Enter;
		return FReply::Handled();
	}
	const auto Result = Completions.Key(Event, false);
	if (Result == ECompletionKeyResult::Accept)
	{
		const bool bValid = !Completions.Accept(SelectedSession, Composer->GetText().ToString(),
			Completions.Generation, Completions.Selected).IsEmpty();
		const FReply Reply = AcceptCompletion(Completions.Generation, Completions.Selected);
		Composer->bAcceptedEnterHeld = bValid && Event.GetKey() == EKeys::Enter;
		return Reply;
	}
	if (Result == ECompletionKeyResult::Changed || Result == ECompletionKeyResult::Dismiss)
	{
		RenderCompletions();
		return FReply::Handled();
	}
	const FReply RecallReply = HandlePromptRecallKey(Event);
	if (RecallReply.IsEventHandled()) return RecallReply;
	if (Event.GetKey() == EKeys::Enter && !Event.IsAltDown() &&
		((bEnterToSend && !Event.IsShiftDown()) || Event.IsControlDown() || Event.IsCommandDown())) return Send();
	return FReply::Unhandled();
}

void SNativeChatPreview::ApplyRecallText(FString&& Text, FNativePromptRecallCaret Caret)
{
	TGuardValue<bool> Guard(bApplyingRecall, true);
	Composer->SetText(FText::FromString(MoveTemp(Text)));
	Composer->GoTo(FTextLocation(Caret.Line, Caret.Offset));
	RefreshCompletions(Composer->GetText());
	RefreshComposerState();
}

void SNativeChatPreview::RestoreRecalledDraft()
{
	FString Text;
	FNativePromptRecallCaret Caret;
	if (PromptRecall.Restore(Text, Caret)) ApplyRecallText(MoveTemp(Text), Caret);
}

FReply SNativeChatPreview::HandlePromptRecallKey(const FKeyEvent& Event)
{
	if (Event.IsAltDown() || Event.IsShiftDown() || Event.IsControlDown() || Event.IsCommandDown()) return FReply::Unhandled();
	if (Event.GetKey() == EKeys::Escape && PromptRecall.HasParkedDraft())
	{ RestoreRecalledDraft(); return FReply::Handled(); }
	if (Event.GetKey() != EKeys::Up && Event.GetKey() != EKeys::Down) return FReply::Unhandled();
	if (bDemo || SelectedSession.IsEmpty() || Composer->AnyTextSelected()) return FReply::Unhandled();
	const auto& Attachments = FACPAttachmentManager::Get();
	if (Attachments.GetPendingAttachmentCount(SelectedSession) > 0 || !Attachments.GetAttachments(SelectedSession).IsEmpty()) return FReply::Unhandled();
	const auto Cursor = Composer->GetCursorLocation();
	const bool bOlder = Event.GetKey() == EKeys::Up;
	if (!Composer->IsRecallBoundary(bOlder)) return FReply::Unhandled();
	FString Recalled;
	FNativePromptRecallCaret Caret;
	if (!PromptRecall.Navigate(bOlder ? ENativePromptRecallDirection::Older : ENativePromptRecallDirection::Newer,
		Composer->GetText().ToString(), {Cursor.GetLineIndex(), Cursor.GetOffset()}, Recalled, Caret)) return FReply::Unhandled();
	ApplyRecallText(MoveTemp(Recalled), Caret);
	return FReply::Handled();
}

FReply SNativeChatPreview::AcceptCompletion(uint64 Generation, int32 Index)
{
	if (Composer->IsComposing()) return FReply::Unhandled();
	const FString Accepted = Completions.Accept(SelectedSession, Composer->GetText().ToString(), Generation, Index);
	if (Accepted.IsEmpty())
	{
		RefreshCompletions(Composer->GetText());
		return FReply::Handled();
	}
	Composer->SetText(FText::FromString(Accepted));
	Composer->GoTo(ETextLocation::EndOfDocument);
	return FReply::Handled().SetUserFocus(Composer.ToSharedRef(), EFocusCause::SetDirectly);
}

void SNativeChatPreview::InitializeContextPicker(FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query)
{
	if (!ContextPickerSlot || bShuttingDown) return;
	if (ContextPicker) ShutdownNativeContextPicker(ContextPicker.ToSharedRef());
	const TWeakPtr<SNativeChatPreview> Weak = SharedThis(this);
	FNativeContextCallbacks Callbacks;
	Callbacks.Capture = [Weak](FNativeContextCapture& Out) { const auto Self = Weak.Pin(); return Self && Self->CaptureContextPicker(Out); };
	Callbacks.Apply = [Weak](const FNativeContextCapture& Expected, const FNativeContextItem& Item)
	{ const auto Self = Weak.Pin(); return Self && Self->ApplyContextPicker(Expected, Item); };
	ContextPicker = BuildNativeContextPicker(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), MoveTemp(Callbacks), Jobs, MoveTemp(Query),
		TAttribute<float>::CreateLambda([Weak] { const auto Self = Weak.Pin(); return Self ? FMath::Clamp(Self->PanelHeight * 0.25f, 72.0f, 180.0f) : 72.0f; }));
	ContextPickerSlot->SetContent(ContextPicker.ToSharedRef());
}
void SNativeChatPreview::RefreshContextPicker()
{
	if (!bApplyingContext && ContextPicker) RefreshNativeContextPicker(ContextPicker.ToSharedRef());
}
bool SNativeChatPreview::CaptureContextPicker(FNativeContextCapture& Out) const
{
	if (bShuttingDown || !bWorkspaceActive || bDemo || IsMatchedFixture() || SelectedSession.IsEmpty() || !Composer
		|| !Composer->HasKeyboardFocus() || Composer->IsComposing() || Composer->AnyTextSelected()
		|| Composer->GetText().ToString().Len() > ContextDraftLimit) return false;
	const auto Cursor = Composer->GetCursorLocation();
	Out.Session = SelectedSession; Out.View = PageGeneration; Out.Draft = ContextDraftRevision;
	Out.Line = Cursor.GetLineIndex(); Out.Caret = Cursor.GetOffset();
	FString Line; Composer->GetTextLine(Out.Line, Line);
	return FindNativeContextMention(Line, CompletedContextMention, Out);
}
bool SNativeChatPreview::ApplyContextPicker(const FNativeContextCapture& Expected, const FNativeContextItem& Item)
{
	FNativeContextCapture Fresh;
	const FString Inserted = NativeContextInsertion(Item);
	if (Inserted.IsEmpty() || !CaptureContextPicker(Fresh) || !Expected.Same(Fresh)) return false;
	// Slate performs the actual selection replacement/undo. Keep the prefix,
	// suffix, independent chat draft and original recall recovery state intact.
	{
		TGuardValue<bool> Guard(bApplyingContext, true);
		Composer->SelectText(FTextLocation(Expected.Line, Expected.Begin), FTextLocation(Expected.Line, Expected.Caret));
		Composer->InsertTextAtCursor(Inserted);
		if (bShuttingDown || !bWorkspaceActive || !SelectedSession.Equals(Expected.Session, ESearchCase::CaseSensitive) || PageGeneration != Expected.View) return false;
		if (Item.Kind != ENativeContextKind::Folder)
		{
			CompletedContextMention.Session = Expected.Session; CompletedContextMention.View = Expected.View;
			CompletedContextMention.Line = Expected.Line; CompletedContextMention.Begin = Expected.Begin; CompletedContextMention.Text = Inserted;
		}
		else CompletedContextMention = {};
	}
	return true;
}

void SNativeChatPreview::RefreshCompletions(const FText& Text)
{
	if (IsMatchedFixture()) return;
	const bool bHadMatches = !Completions.Matches.IsEmpty() || Completions.IsSearching();
	Completions.Update(SelectedSession, Text.ToString(), CommandsBySession.Find(SelectedSession));
	if (bHadMatches || !Completions.Matches.IsEmpty() || Completions.IsSearching()) RenderCompletions();
	if (Completions.IsSearching()) QueueUiUpdate();
}

void SNativeChatPreview::RenderCompletions()
{
	if (!CompletionBox) return;
	CompletionBox->ClearChildren();
	if (Completions.IsSearching() && Completions.Matches.IsEmpty())
	{
		CompletionBox->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Tag("NativeChat.Completion.Searching")
			.Text(LOCTEXT("FindingCommands", "Finding commands…"))
			.Font(FNativeChatStyle::Get().LabelFont).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
	}
	TSharedPtr<SButton> SelectedButton;
	for (int32 Index = 0; Index < Completions.Matches.Num(); ++Index)
	{
		const auto& Command = Completions.Matches[Index];
		TSharedPtr<SButton> Button;
		CompletionBox->AddSlot().AutoHeight()
		[
			SAssignNew(Button, SButton).Tag(FName(*FString::Printf(TEXT("NativeChat.Completion.%d"), Index)))
			.ButtonStyle(FAppStyle::Get(), "SimpleButtonLabelAndIcon")
			.ContentPadding(FMargin(4, 3)).HAlign(HAlign_Fill)
			.ToolTipText(FText::FromString(Command.Description))
			.OnClicked(FOnClicked::CreateSPLambda(this, [this, Generation = Completions.Generation, Index]
			{
				return AcceptCompletion(Generation, Index);
			}))
			[
				SNew(STextBlock)
				.Text(FText::FromString((Index == Completions.Selected ? TEXT("› /") : TEXT("  /")) + Command.Name + TEXT("  ") + Command.Description))
				.Font(Index == Completions.Selected ? FNativeChatStyle::Get().StrongFont : FNativeChatStyle::Get().LabelFont)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
		];
		if (Index == Completions.Selected) SelectedButton = Button;
	}
	if (SelectedButton && ComposerAccessoryScroll)
	{
		ComposerAccessoryScroll->ScrollDescendantIntoView(SelectedButton, false);
	}
	QueueUiUpdate();
}

void SNativeChatPreview::ShowDemo()
{
#if WITH_DEV_AUTOMATION_TESTS
	Smoke.Reset();
#endif
	if (!bDemo && !SelectedSession.IsEmpty()) Drafts.FindOrAdd(SelectedSession)=PromptRecall.PersistedText(Composer->GetText().ToString());
	CancelTranscriptPreparation(); StoredMessages.Reset(); ++StoredWindowGeneration;
	bShowcase = false;
	bDemo=bDemoStreaming=true; DemoChunks=0; DemoMessageCount=10000; SelectedSession.Reset(); DirtyMessages.Reset();
	bViewingStored=false; bStoredPagePending=false; bHistoryReadFailed=false; ++PageGeneration;
	PromptRecall.Reset(SelectedSession, PageGeneration);
	SessionList->ClearSelection(); Composer->SetText(FText::GetEmpty()); RefreshPermissions(); RefreshAttachments(); RefreshAgentOptions();
	TotalMessages=10000; WindowStart=9900; WindowCount=100; bResetMessages=true; bFollowLatest=true; FlushMessages();
	CacheChatTitle();
	SetNotice(LOCTEXT("DemoStatus","Local 10,000-message demo. No network requests."));
}

void SNativeChatPreview::ShowShowcase()
{
	ShowDemo();
	bShowcase = true; bDemoStreaming = false; DemoMessageCount = TotalMessages = 2;
	WindowStart = 0; WindowCount = 2; bResetMessages = true; FlushMessages();
	SetNotice(LOCTEXT("ShowcaseStatus", "Local presentation sample. No network requests."));
}

static TWeakPtr<SDockTab> PreviewTab;
#if WITH_DEV_AUTOMATION_TESTS
void SNativeChatPreview::StartSmoke(const FString& Agent)
{
	Smoke.Reset();
	TSharedPtr<FString> DiagnosticAgent;
	for (const auto& Config : FACPAgentManager::Get().GetAllAgentConfigs())
		if (Config.Status == EACPAgentStatus::Available && Config.AgentName.Equals(Agent, ESearchCase::IgnoreCase))
			DiagnosticAgent = MakeShared<FString>(Config.AgentName);
	if (!DiagnosticAgent)
	{
		UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: unavailable agent '%s'"), *Agent);
		return;
	}
	SelectedAgent = DiagnosticAgent;
	const FString PreviousSession = SelectedSession;
	NewChat();
	if (SelectedSession.IsEmpty() || SelectedSession == PreviousSession)
	{
		UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: could not create a diagnostic chat. %s"), *CachedStatus.ToString());
		return;
	}
	if (!Composer->GetText().IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: cancelled - the new chat already has a draft; it was kept."));
		return;
	}
	Smoke.Start(SelectedSession, FPlatformTime::Seconds());
	Composer->SetText(FText::FromString(FNativeChatSmokeRun::Prompt()));
	RefreshComposerState(); QueueUiUpdate();
	UE_LOG(LogTemp, Display, TEXT("NativeChatSmoke: queued - waiting for '%s' to be ready; no prompt sent yet."), *Agent);
}

void SNativeChatPreview::TickSmoke()
{
	if (!Smoke.IsActive()) return;
	const auto* Session = FACPSessionManager::Get().GetActiveSession(Smoke.SessionId);
	const auto* Feedback = SessionFeedback.Find(Smoke.SessionId);
	const ESmokeStep Step = Smoke.Poll(SelectedSession, Session != nullptr, Composer->GetText().ToString(),
		CanSend() && !bViewingStored && !bNeedsResume, Feedback && Feedback->bTerminalFailure, FPlatformTime::Seconds());
	switch (Step)
	{
	case ESmokeStep::Inactive: case ESmokeStep::Waiting: return;
	case ESmokeStep::Cancelled:
		UE_LOG(LogTemp, Display, TEXT("NativeChatSmoke: cancelled - the chat closed, selection changed, or diagnostic draft was edited. No automatic retry.")); return;
	case ESmokeStep::TimedOut:
		UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: FAILED - no completed response within 120 seconds. %s"), *CachedStatus.ToString()); return;
	case ESmokeStep::Failed:
		UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: FAILED - %s"), *CachedStatus.ToString()); return;
	case ESmokeStep::Send:
	{
		// Poll authorizes exactly one attempt and only while the fixed diagnostic
		// prompt is untouched. Ordinary drafts never enter this path.
		Send();
		const bool bAccepted = Composer->GetText().IsEmpty();
		Smoke.RecordSend(bAccepted);
		if (bAccepted) { UE_LOG(LogTemp, Display, TEXT("NativeChatSmoke: sent - native composer accepted the diagnostic prompt.")); }
		else { UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: FAILED - native composer did not accept the prompt. %s"), *CachedStatus.ToString()); }
		return;
	}
	case ESmokeStep::Observe: break;
	}
	bool bReceived = false, bFinishedResponse = false;
	for (const FACPChatMessage& Message : Session->Messages)
		if (Message.Role == EACPMessageRole::Assistant && !Message.bIsStreaming)
		{
			bFinishedResponse = true;
			for (const FACPContentBlock& Block : Message.ContentBlocks)
				bReceived |= Block.Type == EACPContentBlockType::Text && Block.Text.Contains(TEXT("NEOSTACK_NATIVE_CHAT_OK"));
		}
	if (bFinishedResponse && !IsBusy())
	{
		if (bReceived) { UE_LOG(LogTemp, Display, TEXT("NativeChatSmoke: PASS - native Send received agent response; %d rows, %d visible"), Rows.Num(), NumVisibleRows()); }
		else { UE_LOG(LogTemp, Warning, TEXT("NativeChatSmoke: FAILED - agent replied without the expected marker; see the native transcript.")); }
		Smoke.Reset();
	}
}

template <typename TResult>
static TFuture<TOptional<TResult>> ReadyHistoryCompletionForTest(TOptional<TResult> Result = {})
{
	TPromise<TOptional<TResult>> Promise;
	auto Future = Promise.GetFuture();
	Promise.SetValue(MoveTemp(Result));
	return Future;
}

FTranscriptPreparationRegressionResult SNativeChatPreview::ExerciseTranscriptPreparationForTest()
{
	// No displayed widget, store reads, provider calls or production job-service
	// mutation. Inject owned plain completions into the real panel lifecycle.
	HistoryJobScope.Cancel(); TranscriptJobScope.Cancel();
	bHistoryQueryPending = bStoredPagePending = false;
	bDemo = true; bDemoStreaming = false; bViewingStored = false;
	bResetMessages = bReloadWindow = bDeferredPresentation = false;
	bFollowLatest = false; WindowStart = 0; WindowCount = 1;
	PageGeneration = 71;
	SelectedSession = TEXT("native-preparation-test-") + FGuid::NewGuid().ToString();
	const FString CurrentSession = SelectedSession;
	const FGuid MessageId = FGuid::NewGuid();
	const FString SnapshotText = TEXT("Owned prepared snapshot; a later stream revision remains queued.");
	FTranscriptPreparationRegressionResult Out;
	auto MakePrepared = [&]
	{
		FPreparedTranscriptWindow Window;
		FPreparedTranscriptMessage Message;
		Message.Id = MessageId; Message.Revision = 7;
		Message.Role = EACPMessageRole::Assistant; Message.bStreaming = true;
		Message.BlockCount = 1; Message.RowCapacity = 3;
		FPreparedTranscriptPart Part; Part.Source = SnapshotText;
		FPreparedTranscriptSegment Segment; Segment.Text = SnapshotText;
		FPreparedTranscriptRow Row; Row.Text = SnapshotText; Row.bMarkdown = true;
		Segment.Markdown.Add(MoveTemp(Row)); Part.Segments.Add(MoveTemp(Segment));
		Message.Parts.Add(MoveTemp(Part)); Window.Messages.Add(MoveTemp(Message));
		Window.BlockCount = 1; Window.RowCapacity = 3;
		Window.SegmentedCharacters = Window.MarkdownCharacters = SnapshotText.Len();
		return Window;
	};
	auto SubmitIdentity = [&]
	{
		PreparedSession = CurrentSession; PreparedPageGeneration = PageGeneration;
		PreparedWindowStart = WindowStart; bPreparedStored = false;
		PreparedMessageIds = {MessageId}; bPreparedPreserveAnchor = true;
		bResetMessages = bReloadWindow = bStagedReady = false;
	};

	SubmitIdentity(); PreparedSession = TEXT("another-native-preparation-test-session");
	PreparedTranscript = ReadyHistoryCompletionForTest<FPreparedTranscriptWindow>(MakePrepared());
	TickTranscriptPreparation();
	Out.bOldSessionIgnored = !IsPreparingTranscript() && !bTranscriptPreparationFailed
		&& Document.MessageRevision(MessageId) == 0 && Rows.IsEmpty();

	SubmitIdentity(); PreparedPageGeneration = PageGeneration - 1;
	PreparedTranscript = ReadyHistoryCompletionForTest<FPreparedTranscriptWindow>(MakePrepared());
	TickTranscriptPreparation();
	Out.bOldPageIgnored = !IsPreparingTranscript() && !bTranscriptPreparationFailed
		&& Document.MessageRevision(MessageId) == 0 && Rows.IsEmpty();

	SubmitIdentity();
	PreparedTranscript = ReadyHistoryCompletionForTest<FPreparedTranscriptWindow>(MakePrepared());
	// Real notification path after snapshot capture; the fixture flag only removes
	// the need for a live provider chat.
	MarkPresentationChanged(0);
	bDeferredPresentation = true;
	for (int32 Step = 0; Step < 100 && IsPreparingTranscript(); ++Step) TickTranscriptPreparation();
	Out.bSnapshotInstalled = !IsPreparingTranscript() && Document.MessageRevision(MessageId) == 7
		&& Document.CopyMessageText(MessageId) == SnapshotText && WindowMessageIds.Num() == 1
		&& WindowMessageIds[0] == MessageId;
	Out.bNewerDirtyRevisionPreserved = DirtyMessages.Contains(0) && Document.MessageRevision(MessageId) == 7;
	Out.bDeferredProjectionCleared = !bDeferredPresentation;

	// A ready stage can wait for text selection. Changing an activity before
	// publication must reschedule it, even though Drain had already said Ready.
	SubmitIdentity();
	StagedTranscript = MakeUnique<FTranscriptStaging>(MakePrepared(), Presentation);
	FTranscriptWorkBudget Budget; Budget.MaxOperations = 128; Budget.MaxSeconds = 0.01;
	for (int32 Step = 0; Step < 100 && !bStagedReady; ++Step)
		bStagedReady = StagedTranscript->Drain(Budget) == ETranscriptStageResult::Ready;
	Presentation.Toggle({MessageId, -1, -1});
	TickTranscriptPreparation();
	Out.bObsoleteReadyStageRescheduled = !IsPreparingTranscript() && bReloadWindow
		&& Document.MessageRevision(MessageId) == 7;

	// Closing while a completion is still pending drops eligibility immediately.
	// Its late owned result must never restore rows or re-register a wake timer.
	SubmitIdentity();
	TPromise<TOptional<FPreparedTranscriptWindow>> Pending;
	PreparedTranscript = Pending.GetFuture();
	Shutdown();
	Pending.SetValue(TOptional<FPreparedTranscriptWindow>(MakePrepared()));
	TickTranscriptPreparation();
	Out.bShutdownCancelsPreparation = bShuttingDown && !IsPreparingTranscript()
		&& Rows.IsEmpty() && Document.MessageRevision(MessageId) == 0 && !UiWakeTimer.IsValid();
	return Out;
}

FTranscriptPreparationRegressionResult ExerciseTranscriptPreparationForTest()
{
	auto Preview = SNew(SNativeChatPreview);
	const auto Result = Preview->ExerciseTranscriptPreparationForTest();
	Preview->Shutdown();
	return Result;
}

FHistoryCompletionRegressionResult SNativeChatPreview::ExerciseHistoryCompletionsForTest()
{
	// This widget is never shown or ticked by Slate. Prevent queued refreshes
	// from touching user history even if TickHistory's dispatch logic changes.
	HistoryJobScope.Cancel();
	bHistoryQueryPending = bStoredPagePending = false;
	bViewingStored = true; bDemo = false; bDemoStreaming = false;
	const FString CurrentSession = TEXT("native-history-test-") + FGuid::NewGuid().ToString();
	const FString PreviousSession = TEXT("native-history-test-") + FGuid::NewGuid().ToString();
	FHistoryCompletionRegressionResult Out;

	// An empty completion has no payload identity. The submitted session must
	// remain authoritative even after the user selects a different chat.
	SubmittedPageSession = PreviousSession; SubmittedPageGeneration = 2;
	HistoryPage = ReadyHistoryCompletionForTest<FHistoryPageResult>();
	SelectedSession = CurrentSession; PageGeneration = HistoryGeneration = 2;
	Status = HistoryStatus = FText::GetEmpty();
	bHistoryReadFailed = bHistoryQueryFailed = false;
	TickHistory();
	Out.bOldSessionIgnored = !bHistoryReadFailed && Status.IsEmpty();

	// A retry/filter change within the same chat also invalidates old work.
	SubmittedPageSession = CurrentSession; SubmittedPageGeneration = 1;
	SubmittedHistoryGeneration = 1;
	HistoryPage = ReadyHistoryCompletionForTest<FHistoryPageResult>();
	HistoryQuery = ReadyHistoryCompletionForTest<FHistoryQueryResult>();
	TickHistory();
	Out.bOldPageGenerationIgnored = !bHistoryReadFailed && Status.IsEmpty();
	Out.bOldQueryGenerationIgnored = !bHistoryQueryFailed && HistoryStatus.IsEmpty();

	SubmittedPageGeneration = PageGeneration;
	SubmittedHistoryGeneration = HistoryGeneration;
	HistoryPage = ReadyHistoryCompletionForTest<FHistoryPageResult>();
	HistoryQuery = ReadyHistoryCompletionForTest<FHistoryQueryResult>();
	TickHistory();
	Out.bCurrentPageRejectionVisible = bHistoryReadFailed && !Status.IsEmpty();
	Out.bCurrentQueryRejectionVisible = bHistoryQueryFailed && !HistoryStatus.IsEmpty();

	// Complete the actual successful page-install path after a failure. Its
	// message must be usable and both error surfaces must recover together.
	FNeoStackStoredMessagePage RawPage;
	FNeoStackStoredMessage Stored;
	Stored.MessageIndex = 0; Stored.Message.MessageId = FGuid::NewGuid();
	Stored.Message.Role = EACPMessageRole::Assistant;
	FACPContentBlock Block; Block.Type = EACPContentBlockType::Text;
	Block.Text = TEXT("Recovered owned history message");
	const FGuid RecoveredId = Stored.Message.MessageId;
	const FString RecoveredText = Block.Text;
	Stored.Message.ContentBlocks.Add(MoveTemp(Block));
	RawPage.Messages.Add(MoveTemp(Stored));
	FBackgroundJobScope FixtureScope;
	auto& StoredSources=GetStoredSourceRetirement();
	HistoryPage=GetBackgroundJobs().Submit<FHistoryPageResult>(FixtureScope,
		[Sources=&StoredSources,RawPage=MoveTemp(RawPage),CurrentSession,Generation=PageGeneration](const FBackgroundJobCancellation&) mutable
		{
			FHistoryPageResult Page; Page.SessionId=CurrentSession; Page.Generation=Generation; Page.bSuccess=true;
			Page.Page=Sources->AdoptPage(MoveTemp(RawPage),Generation); return Page;
		});
	HistoryPage.WaitFor(FTimespan::FromSeconds(5));
	FHistoryQueryResult Query;
	Query.Generation = HistoryGeneration; Query.bSuccess = true;
	FNeoStackStoredSession Session; Session.Metadata.SessionId = CurrentSession;
	Session.Metadata.Title = TEXT("Recovered history session");
	Query.Sessions.Add(MoveTemp(Session));
	HistoryQuery = ReadyHistoryCompletionForTest<FHistoryQueryResult>(MoveTemp(Query));
	TickHistory();
	const double PreparationDeadline=FPlatformTime::Seconds()+5;
	while (IsPreparingTranscript() && FPlatformTime::Seconds()<PreparationDeadline)
	{
		if (PreparedTranscript.IsValid() && !PreparedTranscript.IsReady()) PreparedTranscript.WaitFor(FTimespan::FromMilliseconds(10));
		TickTranscriptPreparation();
	}
	Out.bSuccessfulPageClearsFailure = !bHistoryReadFailed && Status.IsEmpty();
	Out.bSuccessfulQueryClearsFailure = !bHistoryQueryFailed && HistoryStatus.IsEmpty()
		&& HistorySessions.Num() == 1 && HistorySessions[0].Metadata.SessionId == CurrentSession;
	Out.bRecoveredMessageInstalled = StoredMessages.Num() == 1
		&& Document.CopyMessageText(RecoveredId) == RecoveredText;
	Out.bFuturesConsumed = !HistoryPage.IsValid() && !HistoryQuery.IsValid();
	return Out;
}

FHistoryCompletionRegressionResult ExerciseHistoryCompletionsForTest()
{
	auto Preview = SNew(SNativeChatPreview);
	const auto Result = Preview->ExerciseHistoryCompletionsForTest();
	Preview->Shutdown();
	return Result;
}

TSharedRef<SWidget> CreateDemoForTest()
{
	auto Preview = SNew(SNativeChatPreview);
	Preview->ShowDemo();
	return Preview;
}
void SNativeChatPreview::SetStoredFixtureForTest(const FString& Id)
{
	// Leave an old page future alive so switching exercises the real generation
	// rejection path. No fixture path queries the editor's saved conversations.
	if (!bStoredFixtureForTest) { HistoryJobScope.Cancel(); HistoryJobScope.Reset(); }
	bStoredFixtureForTest=true; bHistoryQueryPending=bStoredPagePending=false;
	bSessionsDirty=false; bDemo=bDemoStreaming=bShowcase=false;
	CancelTranscriptPreparation(); StoredMessages.Reset(); ++StoredWindowGeneration;
	++PageGeneration; SelectedSession=Id; bViewingStored=true;
	RestoreRecalledDraft(); PromptRecall.Reset(SelectedSession, PageGeneration);
	bHistoryReadFailed=bTranscriptPreparationFailed=false;
	bStoredHasOlder=bStoredHasNewer=false; bFollowLatest=false;
	bResetMessages=bReloadWindow=false; DirtyMessages.Reset();
	RetireTranscriptView(Document,Presentation,Rows); WindowMessageIds.Reset();
	WindowStart=TotalMessages=0; WindowCount=100; Transcript->RequestListRefresh();
	SetNotice(FText::GetEmpty()); CacheChatTitle(); RefreshComposerState(); QueueUiUpdate();
}
void SNativeChatPreview::QueueStoredFixtureForTest(FNeoStackStoredMessagePage&& Page, bool bPrepend)
{
	check(bStoredFixtureForTest && !HistoryPage.IsValid());
	SubmittedPageGeneration=PageGeneration; SubmittedPageSession=SelectedSession;
	HistoryPage=GetBackgroundJobs().Submit<FHistoryPageResult>(HistoryJobScope,
		[Sources=&GetStoredSourceRetirement(),Raw=MoveTemp(Page),Id=SelectedSession,Generation=PageGeneration,bPrepend]
		(const FBackgroundJobCancellation& Cancellation) mutable
		{
			FHistoryPageResult Result; Result.SessionId=Id; Result.Generation=Generation; Result.bPrepend=bPrepend;
			if (!Cancellation.IsCancelled()) { Result.Page=Sources->AdoptPage(MoveTemp(Raw),Generation); Result.bSuccess=true; }
			return Result;
		});
	RefreshStatus(); QueueUiUpdate();
}
TSharedRef<SWidget> CreateStoredHistoryForTest(const FString& Id)
{ auto Preview=SNew(SNativeChatPreview); Preview->SetStoredFixtureForTest(Id); return Preview; }
void SwitchStoredHistoryForTest(const TSharedRef<SWidget>& Widget,const FString& Id)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SetStoredFixtureForTest(Id); }
void QueueStoredHistoryForTest(const TSharedRef<SWidget>& Widget,FNeoStackStoredMessagePage&& Page,bool bPrepend)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->QueueStoredFixtureForTest(MoveTemp(Page),bPrepend); }
bool IsStoredHistorySettledForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->StoredFixtureSettledForTest(); }
bool HasStoredHistoryFailureForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->StoredFixtureFailedForTest(); }
bool HasNewerStoredHistoryForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->HasNewerStoredHistoryForTest(); }
int32 RejectedOwnedHistoryPagesForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->RejectedOwnedHistoryPagesForTest(); }
TSharedRef<SWidget> CreateLiveSnapshotForTest(TSharedRef<FACPSessionManager,ESPMode::ThreadSafe> Manager,const FString& Id)
{
	auto Preview=SNew(SNativeChatPreview); Preview->SetSnapshotManagerForTest(Manager,Id); return Preview;
}
void FlushLiveSnapshotForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->FlushLiveSnapshotForTest(); }
bool IsLiveSnapshotReadyForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->IsLiveSnapshotReadyForTest(); }
FString LiveSnapshotTextForTest(const TSharedRef<SWidget>& Widget,const FGuid& Id)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->LiveSnapshotTextForTest(Id); }
void InvalidateTranscriptSearchForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->InvalidateSearchForTest(); }
TSharedRef<SWidget> TranscriptSearchForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->SearchForTest(); }
void QueueSavedTranscriptSearchForTest(const TSharedRef<SWidget>& Widget, const FNativeHistorySearchMatch& Match, FNeoStackStoredMessagePage&& Page)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SavedSearchPageForTest(Match, MoveTemp(Page)); }
TSharedRef<SWidget> CreateShowcaseForTest() { auto Preview = SNew(SNativeChatPreview); Preview->ShowShowcase(); return Preview; }
TSharedRef<SWidget> CreateSelectionFollowForTest() { auto Preview = SNew(SNativeChatPreview); Preview->ShowSelectionFollowForTest(); return Preview; }
TSharedRef<SWidget> CreateIncrementalSelectionForTest() { auto Preview = SNew(SNativeChatPreview); Preview->ShowIncrementalSelectionForTest(); return Preview; }
FTranscriptPresentationStats PresentationStatsForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->PresentationStatsForTest(); }
bool AppendProjectedMessageForTest(const TSharedRef<SWidget>& Widget, const TSharedRef<SWidget>& Text, const FString& Suffix)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->AppendProjectedForTest(Text, Suffix); }
void SetTextSizesForTest(const TSharedRef<SWidget>& Widget, int32 ReadingSize, int32 CodeSize)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SetTextSizesForTest(ReadingSize, CodeSize); }
void SetUsageFixtureForTest(const TSharedRef<SWidget>& Widget, const FString& Id)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SetUsageFixtureForTest(Id); }
void ConfigureNativeContextPickerForTest(const TSharedRef<SWidget>& Widget, FNativeChatBackgroundJobs& Jobs, FNativeContextQuery Query)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->ConfigureContextPickerForTest(Jobs, MoveTemp(Query)); }
void ConfigureNativeCompletionsForTest(const TSharedRef<SWidget>& Widget, const FString& Session, const TArray<FACPSlashCommand>& Commands)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->ConfigureCompletionsForTest(Session, Commands); }
void SetNativeComposerEnterForTest(const TSharedRef<SWidget>& Widget, bool Enabled)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SetComposerEnterForTest(Enabled); }
FReply NativeComposerKeyForTest(const TSharedRef<SWidget>& Widget, const FKeyEvent& Event)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->ComposerKeyForTest(Event); }
void SeedNativePromptRecallForTest(const TSharedRef<SWidget>& Widget, const TArray<FString>& Prompts)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SeedRecallForTest(Prompts); }
void CompleteNativePromptForTest(const TSharedRef<SWidget>& Widget, const FString& Json, bool bTextOnly, bool bStaleOwner)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->CompletePromptForTest(Json, bTextOnly, bStaleOwner); }
void SelectNativeRecallSessionForTest(const TSharedRef<SWidget>& Widget, const FString& Session, bool bAcceptedResume)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->SelectRecallSessionForTest(Session, bAcceptedResume); }
int32 NativePromptRecallCountForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->RecallCountForTest(); }
bool NativePromptRecallParkedForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->RecallParkedForTest(); }
void SetNativeClipboardCaptureForTest(const TSharedRef<SWidget>& Widget, TFunction<FACPClipboardImageCapture()> Capture)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->ClipboardCaptureForTest = MoveTemp(Capture); }
bool SetComposerCompositionForTest(const TSharedRef<SWidget>& Widget, bool bBegin)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->SetComposerCompositionForTest(bBegin); }
int32 VisibleRowsForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->NumVisibleRows(); }
int32 MessageCountForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->NumRows(); }
void ScrollToStartForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->ScrollToStart(); }
TArray<FNativeParagraphGeometryForTest> ReadParagraphGeometryForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->ParagraphGeometryForTest(); }
double ScrollOffsetForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->ScrollOffset(); }
double DistanceToTailForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->DistanceToTail(); }
bool IsFollowingLatestForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->IsFollowingLatest(); }
double TailBottomOverflowForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->TailBottomOverflow(); }
void AppendVisibleMessageForTest(const TSharedRef<SWidget>& Widget,const TSharedRef<SWidget>& Text) { StaticCastSharedRef<SNativeChatPreview>(Widget)->AppendVisibleForTest(Text); }
FNativeWheelDisplayedStateForTest ReadWheelDisplayedStateForTest(const TSharedRef<SWidget>& Widget)
{ return StaticCastSharedRef<SNativeChatPreview>(Widget)->WheelDisplayedStateForTest(); }
void RequestWheelLayoutForTest(const TSharedRef<SWidget>& Widget)
{ StaticCastSharedRef<SNativeChatPreview>(Widget)->RequestWheelLayoutForTest(); }
void RefreshVisibleTextForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->RefreshTextForTest(); }
void ResetTranscriptForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->ResetTranscriptForTest(); }
bool IsTranscriptStagedForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->IsTranscriptStagedForTest(); }
int32 RetainedMessagesForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->RetainedForTest(); }
int32 WindowStartForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->WindowStartForTest(); }
void PageOlderForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->PageOlderForTest(); }
void JumpLatestForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->JumpLatestForTest(); }
void AppendDemoMessageForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->AppendDemoMessageForTest(); }
bool HasUiWakeForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->HasUiWakeForTest(); }
uint64 UiWakeRegistrationsForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->UiWakeRegistrationsForTest(); }
uint64 UiWakeExecutionsForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->UiWakeExecutionsForTest(); }
void NotifyDemoTextForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->NotifyDemoTextForTest(); }
void SetTranscriptMessageForTest(const TSharedRef<SWidget>& Widget, const FACPChatMessage& Message) { StaticCastSharedRef<SNativeChatPreview>(Widget)->SetMessageForTest(Message); }
void SetChatStatusForTest(const TSharedRef<SWidget>& Widget, const FText& Text) { StaticCastSharedRef<SNativeChatPreview>(Widget)->SetStatusForTest(Text); }
bool HasDeferredPresentationForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->HasDeferredPresentationForTest(); }
void ShutdownForTest(const TSharedRef<SWidget>& Widget) { StaticCastSharedRef<SNativeChatPreview>(Widget)->Shutdown(); }
bool IsNarrowForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->IsNarrowForTest(); }
bool IsHistoryVisibleForTest(const TSharedRef<SWidget>& Widget) { return StaticCastSharedRef<SNativeChatPreview>(Widget)->IsHistoryVisibleForTest(); }
#endif

void Register()
{
	GetBackgroundJobs().Start();
	GetClientSetupJobs().Start(2, 8);
	FNativeRuntimeInstallService::Get().Initialize();
	StartNativeTerminalService();
	GetStoredSourceRetirement();
	FGlobalTabmanager::Get()->AddLegacyTabType(TEXT("AgentChat"), TabName);
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(TabName, FOnSpawnTab::CreateStatic(&SpawnTab))
	.SetDisplayName(LOCTEXT("Tab", "NeoStack Agent"))
	.SetTooltipText(LOCTEXT("TabTip", "Chat with your AI agents"))
	.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Comment"));
}
const FName& GetTabName() { return TabName; }
bool IsForeground() { const auto Tab = PreviewTab.Pin(); return Tab && Tab->IsForeground(); }
TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs&)
{
	if (const auto Existing = PreviewTab.Pin()) return Existing.ToSharedRef();
	FNativeWorkspaceFactories Factories;
	Factories.Chat = [](bool bPrimary)
	{
		const TSharedRef<SNativeChatPreview> Preview = SNew(SNativeChatPreview).PersistOnboarding(true);
		if (bPrimary) CurrentPreview = Preview;
		FNativeWorkspacePane Pane; Pane.Widget = Preview;
		const TWeakPtr<SNativeChatPreview> Weak = Preview;
		Pane.SetActive = [Weak](bool bActive) { if (const auto Pinned = Weak.Pin()) Pinned->SetWorkspaceActive(bActive); };
		Pane.Shutdown = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) Pinned->Shutdown(); });
		Pane.Focus = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) Pinned->FocusComposer(); });
		Pane.OpenSettings = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) Pinned->OpenWorkspaceSettings(); });
		return Pane;
	};
	Factories.Studio = []
	{
		FNativeWorkspacePane Pane;
		Pane.Widget = BuildNativeChatStudio(FSimpleDelegate::CreateLambda([] { if (const auto Preview = CurrentPreview.Pin()) Preview->OpenWorkspaceSettings("Account"); }));
		const TWeakPtr<SWidget> Weak = Pane.Widget;
		Pane.SetActive = [Weak](bool bActive) { if (const auto Pinned = Weak.Pin()) SetNativeChatStudioActive(Pinned.ToSharedRef(), bActive); };
		Pane.Shutdown = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) ShutdownNativeChatStudio(Pinned.ToSharedRef()); });
		return Pane;
	};
	Factories.Terminal = []
	{
		FNativeWorkspacePane Pane; Pane.Widget = BuildNativeTerminalPanel();
		const TWeakPtr<SWidget> Weak = Pane.Widget;
		Pane.SetActive = [Weak](bool bActive) { if (const auto Pinned = Weak.Pin()) SetNativeTerminalPanelActive(Pinned.ToSharedRef(), bActive); };
		Pane.Shutdown = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) ShutdownNativeTerminalPanel(Pinned.ToSharedRef()); });
		Pane.Focus = FSimpleDelegate::CreateLambda([Weak] { if (const auto Pinned = Weak.Pin()) FocusNativeTerminalPanel(Pinned.ToSharedRef()); });
		return Pane;
	};
	const auto Workspace = BuildNativeChatWorkspace(MoveTemp(Factories));
	CurrentWorkspace = Workspace;
	TSharedRef<SDockTab> Tab = SNew(SDockTab).TabRole(ETabRole::NomadTab)[Workspace];
	Tab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda([Weak = TWeakPtr<SWidget>(Workspace)](TSharedRef<SDockTab>)
	{ if (const auto Pinned = Weak.Pin()) ShutdownNativeChatWorkspace(Pinned.ToSharedRef()); }));
	PreviewTab = Tab; return Tab;
}

void Unregister()
{
	CloseStandaloneNativeSettings();
	ShutdownNativePluginSettings();
	if (const auto Workspace = CurrentWorkspace.Pin()) ShutdownNativeChatWorkspace(Workspace.ToSharedRef());
	CurrentWorkspace.Reset();
	CurrentPreview.Reset();
	if (auto Tab=PreviewTab.Pin()) { Tab->SetContent(SNullWidget::NullWidget); Tab->RequestCloseTab(); }
	PreviewTab.Reset();
	ShutdownNativeTerminalService();
	ShutdownNativeSessionActions();
	ShutdownNativeHistorySearch();
	ShutdownNativeFilePreviews();
	ShutdownNativeToolDetails();
	ShutdownNativeImagePreviews();
	ShutdownNativeOnboardingPersistence();
	ShutdownNativePreferenceWrites();
	// Before its worker pool: the pending install is cancelled, then joined.
	FNativeRuntimeInstallService::Get().Shutdown();
	GetClientSetupJobs().Shutdown();
	GetBackgroundJobs().Shutdown();
	FinalizeNativeSessionActionsShutdown();
	ShutdownNativeLoadedSearchRetirement();
	GetStoredSourceRetirement().Shutdown();
	ShutdownTranscriptRetirement();
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(TabName);
}
bool OpenNativeTerminalCommand(const FString& Command, const FString& WorkingDirectory)
{
	if (Command.IsEmpty()) return false;
	FGlobalTabmanager::Get()->TryInvokeTab(TabName);
	const auto Workspace = CurrentWorkspace.Pin();
	if (!Workspace || !IsNativeWorkspaceSurfaceAvailable(Workspace.ToSharedRef(), ENativeWorkspaceSurface::Terminal)) return false;
	if (!TrySelectNativeWorkspaceSurface(Workspace.ToSharedRef(), ENativeWorkspaceSurface::Terminal)) return false;
	const auto Terminal = NativeWorkspaceSurfaceWidget(Workspace.ToSharedRef(), ENativeWorkspaceSurface::Terminal);
	return Terminal && QueueNativeTerminalCommand(Terminal.ToSharedRef(), Command, false, WorkingDirectory);
}

void AddMenuEntry(FToolMenuSection& Section)
{
	Section.AddMenuEntry("OpenNativeSettings", LOCTEXT("SettingsMenu", "NeoStack settings"),
		LOCTEXT("SettingsMenuTip", "Settings and recovery, available without an active agent"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Settings"),
		FUIAction(FExecuteAction::CreateLambda([] { OpenStandaloneNativeSettings(); })));

	Section.AddMenuEntry("OpenNativeChatPreview", LOCTEXT("Menu", "NeoStack Agent"),
		LOCTEXT("MenuTip", "Open NeoStack Agent"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Comment"),
		FUIAction(FExecuteAction::CreateLambda([] { FGlobalTabmanager::Get()->TryInvokeTab(TabName); })));
}
static void OpenNativeChatFromCommand(const TArray<FString>& Args);
static FAutoConsoleCommand OpenCommand(TEXT("NSAI.NativeChat"), TEXT("Open NeoStack Agent. Pass demo for 10,000 local messages."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		// From -ExecCmds this runs before the main frame exists and the tab
		// would open into nothing; wait for the window, then open.
		IMainFrameModule& MainFrame = IMainFrameModule::Get();
		if (!MainFrame.IsWindowInitialized())
		{
			MainFrame.OnMainFrameCreationFinished().AddLambda([Args](TSharedPtr<SWindow>, bool) { OpenNativeChatFromCommand(Args); });
			return;
		}
		OpenNativeChatFromCommand(Args);
	}));
static void OpenNativeChatFromCommand(const TArray<FString>& Args)
{
	{
		FGlobalTabmanager::Get()->TryInvokeTab(TabName);
		if (Args.Contains(TEXT("showcase"))) if (auto Preview = CurrentPreview.Pin()) Preview->ShowShowcase();
		if (Args.Contains(TEXT("demo"))) if (auto Preview = CurrentPreview.Pin()) Preview->ShowDemo();
#if WITH_DEV_AUTOMATION_TESTS
		if (Args.Num() > 1 && Args[0] == TEXT("smoke")) if (auto Preview = CurrentPreview.Pin()) Preview->StartSmoke(Args[1]);
		if (Args.Contains(TEXT("options"))) if (auto Preview = CurrentPreview.Pin()) Preview->InspectOptions();
		if (Args.Contains(TEXT("stats"))) if (auto Preview = CurrentPreview.Pin()) Preview->InspectDocumentStats();
		if (Args.Num() > 2 && Args[0] == TEXT("option")) if (auto Preview = CurrentPreview.Pin()) Preview->SetOptionForTest(Args[1], Args[2]);
#endif
	}
}
}
#undef LOCTEXT_NAMESPACE
