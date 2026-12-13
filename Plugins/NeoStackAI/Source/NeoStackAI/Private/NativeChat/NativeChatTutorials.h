// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Styling/SlateTypes.h"

namespace NeoStackNativeChat
{
enum class ENativeTutorialTopic : uint8 { Overview, ClaudeCode };
enum class ENativeTutorialLayout : uint8 { Overview, Compact };

// Replace the video, thumbnail and attribution together. These are optional
// introductions, not evidence of setup, authentication or tutorial completion.
struct FNativeTutorialInfo
{
	ENativeTutorialTopic Topic;
	// DisplayTitle is our short navigation label; Title preserves the source title.
	FText DisplayTitle, Title, Description, Creator, ContextNote;
	FString VideoId, ThumbnailFile;
	FString WatchUrl() const;
};
TConstArrayView<FNativeTutorialInfo> NativeTutorialCatalog();
const FNativeTutorialInfo* FindNativeTutorial(ENativeTutorialTopic Topic);

// An idle card has no web view, HTTP request, worker, timer or playback resource.
// The owner must Shutdown when hiding/retiring its step, even if Slate retains
// the old widget. IsCurrent is evaluated again at every deliberate action.
class SNativeTutorialCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeTutorialCard)
		: _Topic(ENativeTutorialTopic::Overview), _Layout(ENativeTutorialLayout::Compact), _IsCurrent(true), _ContentWidth(0.f) {}
		SLATE_ARGUMENT(ENativeTutorialTopic, Topic)
		SLATE_ARGUMENT(ENativeTutorialLayout, Layout)
		SLATE_ATTRIBUTE(bool, IsCurrent)
		SLATE_ATTRIBUTE(float, ContentWidth)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual ~SNativeTutorialCard() override;
	void Shutdown();
private:
	friend struct FNativeTutorialTestAccess;
	bool IsAdmitted() const;
	FReply Watch();
	FReply CopyLink();
	TSharedRef<SWidget> Thumbnail(bool bCompact);
	const FNativeTutorialInfo* Info = nullptr;
	TAttribute<bool> Current = true;
	TFunction<bool(const FString&)> OpenBrowser;
	TFunction<void(const FString&)> CopyToClipboard;
	bool bStopped = false, bOpening = false, bFailed = false, bCopied = false;
};

TSharedRef<SNativeTutorialCard> BuildNativeTutorialCard(ENativeTutorialTopic Topic,
	ENativeTutorialLayout Layout = ENativeTutorialLayout::Compact, TAttribute<bool> IsCurrent = true, TAttribute<float> ContentWidth = 0.f);

// Reusable Settings/Help content. Keep the returned typed owner and retire it
// before replacing a section. The settings shell supplies its ordinary scroll.
class SNativeTutorialHelp : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNativeTutorialHelp) : _IsCurrent(true), _ContentWidth(0.f) {}
		SLATE_ATTRIBUTE(bool, IsCurrent)
		SLATE_ATTRIBUTE(float, ContentWidth)
	SLATE_END_ARGS()
	void Construct(const FArguments& Args);
	virtual ~SNativeTutorialHelp() override;
	void Shutdown();
private:
	TArray<TSharedRef<SNativeTutorialCard>> Cards;
};
TSharedRef<SNativeTutorialHelp> BuildNativeTutorialHelp(TAttribute<bool> IsCurrent = true, TAttribute<float> ContentWidth = 0.f);
void ShutdownNativeTutorialHelp(const TSharedRef<SNativeTutorialHelp>& Help);
}
