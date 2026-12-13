// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class SWidget;
class SWindow;
class UGameViewportClient;
class UWidget;
class UWorld;

namespace NeoSlateTree
{
	struct FNode
	{
		FString Id;
		FString ParentId;
		int32 Depth = 0;
		TWeakPtr<SWidget> Widget;
		FString Type;
		FString Visibility;
		bool bVisible = false;
		bool bHitTestable = false;
		bool bEnabled = false;
		bool bArranged = false;
		bool bFocused = false;
		FVector2D AbsolutePosition = FVector2D::ZeroVector;
		FVector2D AbsoluteSize = FVector2D::ZeroVector;
		TOptional<FString> Text;
		TOptional<bool> bPressed;
		TOptional<bool> bChecked;
		TOptional<float> Value;
		FString UmgName;
		FString UmgClass;
		FString UmgLabel;
		FString UserWidgetClass;

		FVector2D Center() const { return AbsolutePosition + AbsoluteSize * 0.5; }
	};

	struct FSelector
	{
		FString Type;
		FString Text;
		FString TextContains;
		FString Umg;
		FString UserWidget;
		FString Path;
		TOptional<int32> Index;
		bool bAllowHidden = false;

		bool IsEmpty() const { return Type.IsEmpty() && Text.IsEmpty() && TextContains.IsEmpty() && Umg.IsEmpty() && UserWidget.IsEmpty() && Path.IsEmpty(); }
	};

	struct FSnapshot
	{
		TArray<FNode> Nodes;
		bool bTruncated = false;
		TWeakPtr<SWindow> Window;
		TWeakPtr<SWidget> Root;
	};

	// Walks the PIE game viewport widget; UMG nodes are annotated from the world's live user widgets.
	bool Capture(UGameViewportClient* Client, UWorld* World, int32 MaxDepth, int32 MaxNodes, FSnapshot& Out, FString& OutError);

	void Match(const FSnapshot& Snapshot, const FSelector& Selector, TArray<int32>& OutIndices);
	bool NodeMatches(const FNode& Node, const FSelector& Selector);
}
