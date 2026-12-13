// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/NeoSlateTree.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/ArrangedChildren.h"
#include "Misc/PackageName.h"
#include "Layout/Children.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWidget.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/SRichTextBlock.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	struct FSlateTreeUmgInfo
	{
		UWidget* Widget = nullptr;
		FString UserWidgetClass;
	};

	const TCHAR* SlateTreeVisibilityName(EVisibility Visibility)
	{
		if (Visibility == EVisibility::Visible) return TEXT("Visible");
		if (Visibility == EVisibility::Collapsed) return TEXT("Collapsed");
		if (Visibility == EVisibility::Hidden) return TEXT("Hidden");
		if (Visibility == EVisibility::HitTestInvisible) return TEXT("HitTestInvisible");
		if (Visibility == EVisibility::SelfHitTestInvisible) return TEXT("SelfHitTestInvisible");
		return TEXT("Unknown");
	}

	void SlateTreeReadTyped(const TSharedRef<SWidget>& Widget, NeoSlateTree::FNode& Node)
	{
		const FString& Type = Node.Type;
		if (Type == TEXT("STextBlock"))
		{
			Node.Text = StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SRichTextBlock"))
		{
			Node.Text = StaticCastSharedRef<SRichTextBlock>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SEditableText"))
		{
			Node.Text = StaticCastSharedRef<SEditableText>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SEditableTextBox"))
		{
			Node.Text = StaticCastSharedRef<SEditableTextBox>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SMultiLineEditableText"))
		{
			Node.Text = StaticCastSharedRef<SMultiLineEditableText>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SMultiLineEditableTextBox"))
		{
			Node.Text = StaticCastSharedRef<SMultiLineEditableTextBox>(Widget)->GetText().ToString();
		}
		else if (Type == TEXT("SButton"))
		{
			Node.bPressed = StaticCastSharedRef<SButton>(Widget)->IsPressed();
		}
		else if (Type == TEXT("SCheckBox"))
		{
			Node.bChecked = StaticCastSharedRef<SCheckBox>(Widget)->IsChecked();
		}
		else if (Type == TEXT("SSlider"))
		{
			Node.Value = StaticCastSharedRef<SSlider>(Widget)->GetValue();
		}
	}

	void SlateTreeWalk(const TSharedRef<SWidget>& Widget, const FString& Id, const FString& ParentId, int32 Depth, bool bArranged,
		int32 MaxDepth, int32 MaxNodes, const TMap<const SWidget*, FSlateTreeUmgInfo>& Umg, const TSharedPtr<SWidget>& Focused,
		NeoSlateTree::FSnapshot& Out)
	{
		if (Out.Nodes.Num() >= MaxNodes)
		{
			Out.bTruncated = true;
			return;
		}
		NeoSlateTree::FNode Node;
		Node.Id = Id;
		Node.ParentId = ParentId;
		Node.Depth = Depth;
		Node.Widget = Widget;
		Node.Type = Widget->GetTypeAsString();
		const EVisibility Visibility = Widget->GetVisibility();
		Node.Visibility = SlateTreeVisibilityName(Visibility);
		Node.bVisible = Visibility.IsVisible();
		Node.bEnabled = Widget->IsEnabled();
		Node.bArranged = bArranged;
		Node.bHitTestable = bArranged && Visibility.IsHitTestVisible() && Widget->IsEnabled();
		Node.bFocused = Focused.IsValid() && Focused.Get() == &Widget.Get();
		const FGeometry& Geometry = Widget->GetPaintSpaceGeometry();
		Node.AbsolutePosition = FVector2D(Geometry.GetAbsolutePosition());
		Node.AbsoluteSize = FVector2D(Geometry.GetAbsoluteSize());
		SlateTreeReadTyped(Widget, Node);
		if (const FSlateTreeUmgInfo* Info = Umg.Find(&Widget.Get()))
		{
			Node.UmgName = Info->Widget->GetName();
			Node.UmgClass = Info->Widget->GetClass()->GetPathName();
			Node.UmgLabel = Info->Widget->GetLabelText().ToString();
			Node.UserWidgetClass = Info->UserWidgetClass;
		}
		Out.Nodes.Add(MoveTemp(Node));
		if (Depth >= MaxDepth)
		{
			return;
		}

		FChildren* Children = Widget->GetChildren();
		if (!Children)
		{
			return;
		}
		FArrangedChildren Arranged(EVisibility::Visible);
		Widget->ArrangeChildren(Geometry, Arranged);
		const int32 Count = Children->Num();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			bool bChildArranged = false;
			for (int32 A = 0; A < Arranged.Num(); ++A)
			{
				if (&Arranged[A].Widget.Get() == &Child.Get())
				{
					bChildArranged = true;
					break;
				}
			}
			SlateTreeWalk(Child, FString::Printf(TEXT("%s/%d"), *Id, Index), Id, Depth + 1, bArranged && bChildArranged,
				MaxDepth, MaxNodes, Umg, Focused, Out);
		}
	}
}

bool NeoSlateTree::Capture(UGameViewportClient* Client, UWorld* World, int32 MaxDepth, int32 MaxNodes, FSnapshot& Out, FString& OutError)
{
	Out = FSnapshot();
	if (!Client || !FSlateApplication::IsInitialized())
	{
		OutError = TEXT("The PIE instance has no game viewport client.");
		return false;
	}
	const TSharedPtr<SViewport> Viewport = Client->GetGameViewportWidget();
	if (!Viewport.IsValid())
	{
		OutError = TEXT("The PIE viewport widget is not available.");
		return false;
	}
	Out.Window = FSlateApplication::Get().FindWidgetWindow(Viewport.ToSharedRef());
	Out.Root = Viewport;

	TMap<const SWidget*, FSlateTreeUmgInfo> Umg;
	if (World)
	{
		TArray<UUserWidget*> UserWidgets;
		UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, UserWidgets, UUserWidget::StaticClass(), false);
		for (UUserWidget* UserWidget : UserWidgets)
		{
			if (!IsValid(UserWidget))
			{
				continue;
			}
			const FString OwnerClass = UserWidget->GetClass()->GetPathName();
			if (const TSharedPtr<SWidget> Cached = UserWidget->GetCachedWidget())
			{
				Umg.Add(Cached.Get(), { UserWidget, OwnerClass });
			}
			if (UserWidget->WidgetTree)
			{
				TArray<UWidget*> Widgets;
				UserWidget->WidgetTree->GetAllWidgets(Widgets);
				for (UWidget* Widget : Widgets)
				{
					if (const TSharedPtr<SWidget> Cached = Widget ? Widget->GetCachedWidget() : nullptr)
					{
						Umg.Add(Cached.Get(), { Widget, OwnerClass });
					}
				}
			}
		}
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetUserFocusedWidget(0);
	SlateTreeWalk(Viewport.ToSharedRef(), TEXT("0"), FString(), 0, true, MaxDepth, MaxNodes, Umg, Focused, Out);
	return true;
}

bool NeoSlateTree::NodeMatches(const FNode& Node, const FSelector& Selector)
{
	if (!Selector.Type.IsEmpty() && Node.Type != Selector.Type) return false;
	if (!Selector.Path.IsEmpty() && Node.Id != Selector.Path) return false;
	if (!Selector.Umg.IsEmpty() && Node.UmgName != Selector.Umg) return false;
	if (!Selector.UserWidget.IsEmpty())
	{
		const FString ShortClass = FPackageName::ObjectPathToObjectName(Node.UserWidgetClass);
		if (Node.UserWidgetClass != Selector.UserWidget && ShortClass != Selector.UserWidget) return false;
	}
	if (!Selector.Text.IsEmpty() && (!Node.Text.IsSet() || Node.Text.GetValue() != Selector.Text)) return false;
	if (!Selector.TextContains.IsEmpty() && (!Node.Text.IsSet() || !Node.Text.GetValue().Contains(Selector.TextContains, ESearchCase::CaseSensitive))) return false;
	return true;
}

void NeoSlateTree::Match(const FSnapshot& Snapshot, const FSelector& Selector, TArray<int32>& OutIndices)
{
	OutIndices.Reset();
	for (int32 Index = 0; Index < Snapshot.Nodes.Num(); ++Index)
	{
		if (NodeMatches(Snapshot.Nodes[Index], Selector))
		{
			OutIndices.Add(Index);
		}
	}
	if (Selector.Index.IsSet())
	{
		const int32 Pick = Selector.Index.GetValue() - 1;
		if (OutIndices.IsValidIndex(Pick))
		{
			const int32 Kept = OutIndices[Pick];
			OutIndices.Reset();
			OutIndices.Add(Kept);
		}
		else
		{
			OutIndices.Reset();
		}
	}
}
