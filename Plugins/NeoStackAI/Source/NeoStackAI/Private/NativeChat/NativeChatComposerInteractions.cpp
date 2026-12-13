// Copyright 2026 Betide Studio. All Rights Reserved.
#include "NativeChat/NativeChatComposerInteractions.h"
#include "NativeChat/NativeChatStyle.h"
#include "InputCoreTypes.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Styling/AppStyle.h"
namespace NeoStackNativeChat
{
void FNativeComposerCompletions::Update(const FString& Session, const FString& Query,
										const TArray<FACPSlashCommand>* Commands)
{
	Dismiss();
	OwnerSession.Reset();
	SourceQuery.Reset();
	if (!Commands || Query.Len() > 80 || !Query.StartsWith(TEXT("/")))
	{
		return;
	}
	for (TCHAR Character : Query)
	{
		if (FChar::IsWhitespace(Character))
		{
			return;
		}
	}
	OwnerSession = Session;
	SourceQuery = Query;
	bSearching = true;
	Continue(Session, Query, Commands, Generation);
}

bool FNativeComposerCompletions::Continue(const FString& Session, const FString& Query,
										  const TArray<FACPSlashCommand>* Commands, uint64 ExpectedGeneration)
{
	if (!bSearching || ExpectedGeneration != Generation)
	{
		return false;
	}
	if (!Commands || NextCommand > Commands->Num() || Session != OwnerSession || Query != SourceQuery)
	{
		Dismiss();
		return true;
	}
	const int32 PreviousMatches = Matches.Num();
	const int32 End = NextCommand + FMath::Min(256, Commands->Num() - NextCommand);
	const FString Prefix = Query.Mid(1);
	for (; NextCommand < End && Matches.Num() < 6; ++NextCommand)
	{
		const auto& Command = (*Commands)[NextCommand];
		// Native completion UI bounds; ACP itself does not impose this name limit.
		if (Command.Name.IsEmpty() || Command.Name.Len() > 80 || (!Prefix.IsEmpty() && !Command.Name.StartsWith(Prefix)))
		{
			continue;
		}
		bool bValid = true;
		for (TCHAR Character : Command.Name)
		{
			bValid &= !FChar::IsWhitespace(Character);
		}
		if (!bValid || Matches.ContainsByPredicate([&Command](const FACPSlashCommand& Existing)
												   { return Existing.Name == Command.Name; }))
		{
			continue;
		}
		FACPSlashCommand Match;
		Match.Name = Command.Name;
		Match.Description = Command.Description.Left(512);
		Matches.Add(MoveTemp(Match));
	}
	bSearching = Matches.Num() < 6 && NextCommand < Commands->Num();
	return PreviousMatches != Matches.Num() || !bSearching;
}
ECompletionKeyResult FNativeComposerCompletions::Key(const FKeyEvent& Event, bool bComposing)
{
	if (bComposing || Event.IsAltDown() || Event.IsControlDown() || Event.IsCommandDown() || Event.IsShiftDown() ||
		(Matches.IsEmpty() && !bSearching))
	{
		return ECompletionKeyResult::Unhandled;
	}
	if (Event.GetKey() == EKeys::Escape)
	{
		Dismiss();
		return ECompletionKeyResult::Dismiss;
	}
	if (Matches.IsEmpty())
	{
		return Event.GetKey() == EKeys::Enter || Event.GetKey() == EKeys::Tab || Event.GetKey() == EKeys::Up ||
					   Event.GetKey() == EKeys::Down
				   ? ECompletionKeyResult::Changed
				   : ECompletionKeyResult::Unhandled;
	}
	if (Event.GetKey() == EKeys::Up || Event.GetKey() == EKeys::Down)
	{
		Selected = (Selected + (Event.GetKey() == EKeys::Down ? 1 : Matches.Num() - 1)) % Matches.Num();
		return ECompletionKeyResult::Changed;
	}
	if (Event.GetKey() == EKeys::Tab || Event.GetKey() == EKeys::Enter)
	{
		return ECompletionKeyResult::Accept;
	}
	return ECompletionKeyResult::Unhandled;
}
FString FNativeComposerCompletions::Accept(const FString& Session, const FString& Query, uint64 ExpectedGeneration,
										   int32 Index) const
{
	if (Session != OwnerSession || Query != SourceQuery || Generation != ExpectedGeneration ||
		!Matches.IsValidIndex(Index))
	{
		return FString();
	}
	return TEXT("/") + Matches[Index].Name + TEXT(" ");
}
void FNativeComposerCompletions::Dismiss()
{
	++Generation;
	bSearching = false;
	NextCommand = 0;
	Matches.Reset();
	Selected = 0;
}

TSharedRef<SWidget> BuildNativeAttachmentChip(const FString& Name, FSimpleDelegate Remove)
{
	const auto& Style = FNativeChatStyle::Get();
	return SNew(SBorder).BorderImage(&Style.Chip).Padding(FMargin(6, 2))
	[
		SNew(SBox).MaxDesiredWidth(180)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Tag("NativeChat.Attachment.Label")
				.Text(FText::FromString(Name)).ToolTipText(FText::FromString(Name))
				.Font(Style.LabelFont).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(SButton).Tag("NativeChat.Attachment.Remove").ButtonStyle(&Style.QuietButton)
				.ContentPadding(FMargin(4, 2))
				.ToolTipText(FText::Format(NSLOCTEXT("NeoStack.NativeComposer", "RemoveAttachment", "Remove attachment: {Name}"), FFormatNamedArguments{{TEXT("Name"), FText::FromString(Name)}}))
				.AccessibleText(FText::Format(NSLOCTEXT("NeoStack.NativeComposer", "RemoveAttachment", "Remove attachment: {Name}"), FFormatNamedArguments{{TEXT("Name"), FText::FromString(Name)}}))
				.OnClicked_Lambda([Remove] { Remove.ExecuteIfBound(); return FReply::Handled(); })
				[SNew(SImage).Image(FAppStyle::GetBrush("Icons.X"))]
			]
		]
	];
}
}
