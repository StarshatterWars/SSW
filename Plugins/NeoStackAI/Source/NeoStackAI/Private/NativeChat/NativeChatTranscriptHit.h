// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "NativeChat/NativeChatDocument.h"
#include "Containers/Ticker.h"
#include "Framework/Text/SlateTextLayoutFactory.h"

class SWidget;
class FSlateTextLayout;
namespace NeoStackNativeChat
{
constexpr double TranscriptHitSeconds = 3.0;
struct FNativeTranscriptHitIdentity
{
	FString SessionId;
	uint64 Page = 0, MessageRevision = 0;
	FTranscriptBlockId RowId;
	uint64 TextRevision = 0;
	// Opaque search-instance lease, carried unchanged through async page reveal.
	FGuid RevealOwner;
};
// One bounded, short-lived presentation hint. It never owns message text, rows,
// layouts or its view. Admission compares source once; paint checks only identity.
class FNativeTranscriptHitState : public TSharedFromThis<FNativeTranscriptHitState>
{
public:
	using FValidate = TFunction<bool(const FNativeTranscriptHitIdentity&)>;
	explicit FNativeTranscriptHitState(FValidate InValidate) : Validate(MoveTemp(InValidate)) {}
	~FNativeTranscriptHitState();
	bool Show(FNativeTranscriptHitIdentity Identity, const FTranscriptBlockPtr& Row, FString Literal);
	void Clear();
	void ClearForOwner(const FGuid& Owner);
	void Shutdown();
	bool Matches(const FTranscriptBlockPtr& Row) const;
	uint64 GetGeneration() const { return Generation; }
	const FString& GetLiteral() const { return Literal; }
	FSimpleMulticastDelegate Changed;
private:
	FValidate Validate;
	TOptional<FNativeTranscriptHitIdentity> Current;
	TWeakPtr<FTranscriptBlock> Target;
	FString Literal;
	FTSTicker::FDelegateHandle Expiry;
	uint64 Generation = 0;
	bool bStopped = false;
};
// Capture the existing editable layout through its supported factory, without
// taking ownership of it or invoking BeginSearch (which changes the selection).
class FNativeTranscriptHitLayout : public TSharedFromThis<FNativeTranscriptHitLayout>
{
public:
	FCreateSlateTextLayout Factory();
	TWeakPtr<FSlateTextLayout> Layout;
	uint64 DisplayedRevision = 0;
};
bool NativeTranscriptHitSourceMatches(const FTranscriptDocument::FPart& Part, int32 Offset, const FString& Literal);
// Both raw and rendered text must contain a unique literal. This is deliberately
// conservative: ambiguous or transformed matches retain only the row accent.
bool NativeTranscriptHitCanHighlight(const FTranscriptBlock& Row, const FString& Literal);
struct FNativeTranscriptHitRange { int32 Line = 0; FTextRange Range; };
TOptional<FNativeTranscriptHitRange> FindNativeTranscriptHitRange(const FSlateTextLayout& Layout, const FString& Literal);
TSharedRef<SWidget> DecorateNativeTranscriptHit(const TSharedRef<SWidget>& Content,
	const FTranscriptBlockPtr& Row, const TSharedRef<FNativeTranscriptHitState>& State,
	const TSharedRef<FNativeTranscriptHitLayout>& Layout);
#if WITH_DEV_AUTOMATION_TESTS
bool IsNativeTranscriptHitActiveForTest(const TSharedRef<SWidget>& Widget);
int32 NativeTranscriptHitRangeCountForTest(const TSharedRef<SWidget>& Widget);
FGuid NativeTranscriptHitMessageForTest(const TSharedRef<SWidget>& Widget);
#endif
}
