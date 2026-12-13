// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "NativeChat/NativeChatTutorials.h"
#include "Widgets/Input/SButton.h"
namespace NeoStackNativeChat
{
struct FNativeTutorialTestAccess
{
	static void OverrideHandoff(const TSharedRef<SNativeTutorialCard>& Card,
		TFunction<bool(const FString&)> Open, TFunction<void(const FString&)> Copy = {})
	{ Card->OpenBrowser = MoveTemp(Open); Card->CopyToClipboard = MoveTemp(Copy); }
	static bool Failed(const TSharedRef<SNativeTutorialCard>& Card) { return Card->bFailed; }
	static bool Copied(const TSharedRef<SNativeTutorialCard>& Card) { return Card->bCopied; }
};
namespace TutorialTests
{
inline TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& Root, FName Tag)
{
	if (Root->GetTag() == Tag) return Root;
	for (int32 I = 0; I < Root->GetChildren()->Num(); ++I)
		if (const auto Child = Find(Root->GetChildren()->GetChildAt(I), Tag)) return Child;
	return {};
}
inline TSharedPtr<SButton> Button(const TSharedRef<SWidget>& Root, FName Tag)
{ return StaticCastSharedPtr<SButton>(Find(Root, Tag)); }
}
}
#endif
