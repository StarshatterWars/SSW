// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Blueprint/AutoNodePlacement.h"
#include "Blueprint/GraphLayoutEngine.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "EdGraphNode_Comment.h"

namespace
{
	constexpr double MinimumNodeWidth = 160.0;
	constexpr double MinimumNodeHeight = 64.0;

	bool IsVisiblePin(const UEdGraphPin* Pin)
	{
		return Pin && !Pin->bHidden && !Pin->bOrphanedPin;
	}

	double EstimateTextWidth(const UEdGraphNode* Node)
	{
		int32 TitleLength = 0;
		TArray<FString> TitleLines;
		Node->GetNodeTitle(ENodeTitleType::ListView).ToString().ParseIntoArrayLines(TitleLines);
		for (const FString& Line : TitleLines)
		{
			TitleLength = FMath::Max(TitleLength, Line.Len());
		}

		int32 InputLength = 0;
		int32 OutputLength = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!IsVisiblePin(Pin))
			{
				continue;
			}
			int32& SideLength = Pin->Direction == EGPD_Input ? InputLength : OutputLength;
			SideLength = FMath::Max(SideLength, Pin->GetDisplayName().ToString().Len());
		}
		return FMath::Max(MinimumNodeWidth, 60.0 + 8.0 * FMath::Max(TitleLength, InputLength + OutputLength + 4));
	}

	double EstimatePinHeight(const UEdGraphNode* Node)
	{
		int32 Inputs = 0;
		int32 Outputs = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!IsVisiblePin(Pin))
			{
				continue;
			}
			(Pin->Direction == EGPD_Input ? Inputs : Outputs)++;
		}
		return FMath::Max(MinimumNodeHeight, 56.0 + 28.0 * FMath::Max(FMath::Max(Inputs, Outputs), 1));
	}

	FVector2D GetNodeSize(UEdGraphNode* Node)
	{
		double Width = Node->NodeWidth > 0 ? Node->NodeWidth : 0.0;
		double Height = Node->NodeHeight > 0 ? Node->NodeHeight : 0.0;

		// UE 5.8 added the engine's own width estimator. Height was exported in
		// 5.7; calling the earlier non-exported symbol from a plugin would fail to
		// link, so 5.5/5.6 retain the conservative pin-count fallback.
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
		if (Width <= 0.0)
		{
			Width = UEdGraphSchema_K2::EstimateNodeWidth(Node);
		}
		if (Height <= 0.0)
		{
			Height = UEdGraphSchema_K2::EstimateNodeHeight(Node);
		}
#elif ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		if (Height <= 0.0)
		{
			Height = UEdGraphSchema_K2::EstimateNodeHeight(Node);
		}
#endif

		if (Width <= 0.0)
		{
			Width = EstimateTextWidth(Node);
		}
		if (Height <= 0.0)
		{
			Height = EstimatePinHeight(Node);
		}
		return FVector2D(FMath::Max(Width, MinimumNodeWidth), FMath::Max(Height, MinimumNodeHeight));
	}

	int32 VisiblePinOrder(const UEdGraphNode* Node, const UEdGraphPin* WantedPin)
	{
		int32 InputOrder = 0;
		int32 OutputOrder = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!IsVisiblePin(Pin))
			{
				continue;
			}
			const int32 Order = Pin->Direction == EGPD_Input ? InputOrder++ : OutputOrder++;
			if (Pin == WantedPin)
			{
				return Order;
			}
		}
		return 0;
	}

	void ArrangeGraph(UEdGraph* Graph, const TArray<UEdGraphNode*>& MovableNodes)
	{
		if (!Graph || MovableNodes.IsEmpty())
		{
			return;
		}

		TSet<UEdGraphNode*> MovableSet;
		for (UEdGraphNode* Node : MovableNodes)
		{
			MovableSet.Add(Node);
		}
		TMap<UEdGraphNode*, int32> NodeIds;
		TMap<UEdGraphNode*, int32> MovableOrder;
		for (int32 Index = 0; Index < MovableNodes.Num(); ++Index)
		{
			MovableOrder.Add(MovableNodes[Index], Index);
		}

		TArray<NeoGraphLayout::FNode> LayoutNodes;
		LayoutNodes.Reserve(Graph->Nodes.Num());
		for (int32 GraphIndex = 0; GraphIndex < Graph->Nodes.Num(); ++GraphIndex)
		{
			UEdGraphNode* Node = Graph->Nodes[GraphIndex];
			if (!IsValid(Node))
			{
				continue;
			}
			const int32 Id = LayoutNodes.Num();
			NodeIds.Add(Node, Id);
			NeoGraphLayout::FNode& LayoutNode = LayoutNodes.AddDefaulted_GetRef();
			LayoutNode.Id = Id;
			LayoutNode.Position = FVector2D(Node->NodePosX, Node->NodePosY);
			LayoutNode.Size = GetNodeSize(Node);
			LayoutNode.bMovable = MovableSet.Contains(Node);
			LayoutNode.bObstacle = !Node->IsA<UEdGraphNode_Comment>();
			LayoutNode.StableOrder = LayoutNode.bMovable ? MovableOrder.FindRef(Node) : GraphIndex;
		}

		TArray<NeoGraphLayout::FEdge> LayoutEdges;
		for (UEdGraphNode* SourceNode : Graph->Nodes)
		{
			const int32* SourceId = NodeIds.Find(SourceNode);
			if (!SourceId)
			{
				continue;
			}
			for (UEdGraphPin* SourcePin : SourceNode->Pins)
			{
				if (!IsVisiblePin(SourcePin) || SourcePin->Direction != EGPD_Output)
				{
					continue;
				}
				for (UEdGraphPin* TargetPin : SourcePin->LinkedTo)
				{
					UEdGraphNode* TargetNode = TargetPin ? TargetPin->GetOwningNode() : nullptr;
					const int32* TargetId = NodeIds.Find(TargetNode);
					if (!TargetId || *SourceId == *TargetId)
					{
						continue;
					}
					NeoGraphLayout::FEdge& Edge = LayoutEdges.AddDefaulted_GetRef();
					Edge.From = *SourceId;
					Edge.To = *TargetId;
					Edge.FromPinOrder = VisiblePinOrder(SourceNode, SourcePin);
					Edge.ToPinOrder = VisiblePinOrder(TargetNode, TargetPin);
					Edge.bExecution = SourcePin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec;
				}
			}
		}

		const NeoGraphLayout::FResult Layout = NeoGraphLayout::Arrange(LayoutNodes, LayoutEdges);
		for (UEdGraphNode* Node : MovableNodes)
		{
			const int32* Id = NodeIds.Find(Node);
			const FIntPoint* Position = Id ? Layout.Positions.Find(*Id) : nullptr;
			if (!Position)
			{
				continue;
			}
			Node->Modify();
			Node->NodePosX = Position->X;
			Node->NodePosY = Position->Y;
		}
	}
}

namespace NeoAutoPlace
{
	int32 ArrangeNodes(const TArray<UEdGraphNode*>& Nodes)
	{
		TMap<UEdGraph*, TArray<UEdGraphNode*>> NodesByGraph;
		TArray<UEdGraph*> GraphOrder;
		int32 EligibleCount = 0;
		for (UEdGraphNode* Node : Nodes)
		{
			UEdGraph* Graph = IsValid(Node) ? Node->GetGraph() : nullptr;
			if (!IsValid(Graph) || Node->IsA<UEdGraphNode_Comment>())
			{
				continue;
			}
			TArray<UEdGraphNode*>& GraphNodes = NodesByGraph.FindOrAdd(Graph);
			if (GraphNodes.IsEmpty())
			{
				GraphOrder.Add(Graph);
			}
			if (!GraphNodes.Contains(Node))
			{
				GraphNodes.Add(Node);
				++EligibleCount;
			}
		}

		for (UEdGraph* Graph : GraphOrder)
		{
			ArrangeGraph(Graph, NodesByGraph.FindChecked(Graph));
		}
		return EligibleCount;
	}

	void PlaceAutoNodes(TArray<TWeakObjectPtr<UEdGraphNode>>& AutoNodes)
	{
		TArray<UEdGraphNode*> EligibleNodes;
		EligibleNodes.Reserve(AutoNodes.Num());
		for (const TWeakObjectPtr<UEdGraphNode>& WeakNode : AutoNodes)
		{
			UEdGraphNode* Node = WeakNode.Get();
			UEdGraph* Graph = Node ? Node->GetGraph() : nullptr;
			if (!IsValid(Node) || !IsValid(Graph))
			{
				continue;
			}
			if (Node->NodePosX != 0 || Node->NodePosY != 0)
			{
				continue; // An explicit move after add_node always wins.
			}
			EligibleNodes.AddUnique(Node);
		}
		ArrangeNodes(EligibleNodes);
		AutoNodes.Reset();
	}
}
