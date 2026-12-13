// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Blueprint/GraphLayoutEngine.h"

namespace NeoGraphLayout
{
namespace
{
	struct FRect
	{
		double Left = 0.0;
		double Top = 0.0;
		double Right = 0.0;
		double Bottom = 0.0;
	};

	struct FLocalComponent
	{
		TArray<int32> NodeIds;
		TMap<int32, FVector2D> Positions;
		TMap<int32, int32> Layers;
		TMap<int32, int32> Orders;
		int32 StableOrder = MAX_int32;
		FRect Bounds;
	};

	int32 Snap(double Value, int32 GridSize)
	{
		if (GridSize <= 1)
		{
			return FMath::RoundToInt(Value);
		}
		return FMath::RoundToInt(Value / static_cast<double>(GridSize)) * GridSize;
	}

	FVector2D GetPosition(const FNode& Node, const TMap<int32, FIntPoint>& Positions)
	{
		if (const FIntPoint* Position = Positions.Find(Node.Id))
		{
			return FVector2D(Position->X, Position->Y);
		}
		return Node.Position;
	}

	FRect MakeRect(const FVector2D& Position, const FVector2D& Size, double Padding = 0.0)
	{
		return {
			Position.X - Padding,
			Position.Y - Padding,
			Position.X + Size.X + Padding,
			Position.Y + Size.Y + Padding
		};
	}

	bool Intersects(const FRect& A, const FRect& B)
	{
		return A.Left < B.Right && A.Right > B.Left && A.Top < B.Bottom && A.Bottom > B.Top;
	}

	double Median(TArray<double> Values)
	{
		if (Values.IsEmpty())
		{
			return 0.0;
		}
		Values.Sort();
		const int32 Middle = Values.Num() / 2;
		return Values.Num() % 2 == 0
			? (Values[Middle - 1] + Values[Middle]) * 0.5
			: Values[Middle];
	}

	const FNode* FindNode(const TMap<int32, const FNode*>& NodesById, int32 Id)
	{
		const FNode* const* Found = NodesById.Find(Id);
		return Found ? *Found : nullptr;
	}

	TMap<int32, int32> BuildOrderMap(const TMap<int32, TArray<int32>>& Columns)
	{
		TMap<int32, int32> Result;
		for (const TPair<int32, TArray<int32>>& Pair : Columns)
		{
			for (int32 Index = 0; Index < Pair.Value.Num(); ++Index)
			{
				Result.Add(Pair.Value[Index], Index);
			}
		}
		return Result;
	}

	int32 CountCrossingsFromOrders(
		const TArray<FEdge>& Edges,
		const TSet<int32>& ComponentSet,
		const TMap<int32, int32>& Layers,
		const TMap<int32, int32>& Orders)
	{
		int32 Count = 0;
		for (int32 AIndex = 0; AIndex < Edges.Num(); ++AIndex)
		{
			const FEdge& A = Edges[AIndex];
			if (!ComponentSet.Contains(A.From) || !ComponentSet.Contains(A.To))
			{
				continue;
			}
			const int32* AFromLayer = Layers.Find(A.From);
			const int32* AToLayer = Layers.Find(A.To);
			if (!AFromLayer || !AToLayer || *AFromLayer >= *AToLayer)
			{
				continue;
			}
			for (int32 BIndex = AIndex + 1; BIndex < Edges.Num(); ++BIndex)
			{
				const FEdge& B = Edges[BIndex];
				if (!ComponentSet.Contains(B.From) || !ComponentSet.Contains(B.To) ||
					A.From == B.From || A.To == B.To)
				{
					continue;
				}
				const int32* BFromLayer = Layers.Find(B.From);
				const int32* BToLayer = Layers.Find(B.To);
				if (!BFromLayer || !BToLayer || *BFromLayer >= *BToLayer ||
					*AFromLayer != *BFromLayer || *AToLayer != *BToLayer)
				{
					continue;
				}
				const int32 ASourceOrder = Orders.FindRef(A.From);
				const int32 ATargetOrder = Orders.FindRef(A.To);
				const int32 BSourceOrder = Orders.FindRef(B.From);
				const int32 BTargetOrder = Orders.FindRef(B.To);
				if ((ASourceOrder - BSourceOrder) * (ATargetOrder - BTargetOrder) < 0)
				{
					++Count;
				}
			}
		}
		return Count;
	}

	void SortColumnByBarycenter(
		TArray<int32>& Column,
		int32 Layer,
		bool bForward,
		const TArray<FEdge>& Edges,
		const TMap<int32, int32>& Layers,
		const TMap<int32, int32>& CurrentOrders,
		const TMap<int32, const FNode*>& NodesById)
	{
		struct FScore
		{
			int32 Id = INDEX_NONE;
			double Value = 0.0;
			bool bHasValue = false;
			int32 PreviousOrder = 0;
			int32 StableOrder = 0;
		};

		TArray<FScore> Scores;
		Scores.Reserve(Column.Num());
		for (int32 Id : Column)
		{
			double WeightedSum = 0.0;
			double WeightSum = 0.0;
			for (const FEdge& Edge : Edges)
			{
				const bool bTouches = bForward ? Edge.To == Id : Edge.From == Id;
				const int32 OtherId = bForward ? Edge.From : Edge.To;
				const int32* OtherLayer = Layers.Find(OtherId);
				if (!bTouches || !OtherLayer || (bForward ? *OtherLayer >= Layer : *OtherLayer <= Layer))
				{
					continue;
				}
				const double Weight = Edge.bExecution ? 4.0 : 1.0;
				const double PinBias = static_cast<double>(bForward ? Edge.FromPinOrder : Edge.ToPinOrder) * 0.05;
				WeightedSum += (static_cast<double>(CurrentOrders.FindRef(OtherId)) + PinBias) * Weight;
				WeightSum += Weight;
			}
			const FNode* Node = FindNode(NodesById, Id);
			Scores.Add({
				Id,
				WeightSum > 0.0 ? WeightedSum / WeightSum : 0.0,
				WeightSum > 0.0,
				CurrentOrders.FindRef(Id),
				Node ? Node->StableOrder : Id
			});
		}

		Scores.Sort([](const FScore& A, const FScore& B)
		{
			if (A.bHasValue != B.bHasValue)
			{
				return A.bHasValue;
			}
			if (A.bHasValue && !FMath::IsNearlyEqual(A.Value, B.Value))
			{
				return A.Value < B.Value;
			}
			if (A.PreviousOrder != B.PreviousOrder)
			{
				return A.PreviousOrder < B.PreviousOrder;
			}
			return A.StableOrder < B.StableOrder;
		});

		Column.Reset(Scores.Num());
		for (const FScore& Score : Scores)
		{
			Column.Add(Score.Id);
		}
	}

	void PackColumn(
		const TArray<int32>& Column,
		const TMap<int32, double>& DesiredCenters,
		const TMap<int32, const FNode*>& NodesById,
		double VerticalGap,
		TMap<int32, FVector2D>& Positions)
	{
		if (Column.IsEmpty())
		{
			return;
		}

		double PreviousBottom = 0.0;
		double DesiredCenterSum = 0.0;
		double ActualCenterSum = 0.0;
		for (int32 Index = 0; Index < Column.Num(); ++Index)
		{
			const int32 Id = Column[Index];
			const FNode* Node = FindNode(NodesById, Id);
			if (!Node)
			{
				continue;
			}
			const double DesiredCenter = DesiredCenters.FindRef(Id);
			double Top = DesiredCenter - Node->Size.Y * 0.5;
			if (Index > 0)
			{
				Top = FMath::Max(Top, PreviousBottom + VerticalGap);
			}
			Positions.FindOrAdd(Id).Y = Top;
			PreviousBottom = Top + Node->Size.Y;
			DesiredCenterSum += DesiredCenter;
			ActualCenterSum += Top + Node->Size.Y * 0.5;
		}

		const double BalanceShift = (DesiredCenterSum - ActualCenterSum) / static_cast<double>(Column.Num());
		for (int32 Id : Column)
		{
			Positions.FindChecked(Id).Y += BalanceShift;
		}
	}

	void ComputeBounds(FLocalComponent& Component, const TMap<int32, const FNode*>& NodesById)
	{
		Component.Bounds = { DBL_MAX, DBL_MAX, -DBL_MAX, -DBL_MAX };
		for (int32 Id : Component.NodeIds)
		{
			const FNode* Node = FindNode(NodesById, Id);
			const FVector2D* Position = Component.Positions.Find(Id);
			if (!Node || !Position)
			{
				continue;
			}
			Component.Bounds.Left = FMath::Min(Component.Bounds.Left, Position->X);
			Component.Bounds.Top = FMath::Min(Component.Bounds.Top, Position->Y);
			Component.Bounds.Right = FMath::Max(Component.Bounds.Right, Position->X + Node->Size.X);
			Component.Bounds.Bottom = FMath::Max(Component.Bounds.Bottom, Position->Y + Node->Size.Y);
		}
	}

	FLocalComponent LayoutComponent(
		const TArray<int32>& ComponentNodes,
		const TArray<FEdge>& Edges,
		const TMap<int32, const FNode*>& NodesById,
		const FOptions& Options,
		int32& OutCrossingsBefore,
		int32& OutCrossingsAfter)
	{
		FLocalComponent Result;
		Result.NodeIds = ComponentNodes;
		TSet<int32> ComponentSet;
		for (int32 Id : ComponentNodes)
		{
			ComponentSet.Add(Id);
		}
		for (int32 Id : ComponentNodes)
		{
			if (const FNode* Node = FindNode(NodesById, Id))
			{
				Result.StableOrder = FMath::Min(Result.StableOrder, Node->StableOrder);
			}
		}

		// Tarjan SCCs make cycles explicit. A cyclic SCC is spread over adjacent
		// columns; the condensed graph remains a DAG for longest-path layering.
		TMap<int32, int32> Indices;
		TMap<int32, int32> LowLinks;
		TSet<int32> OnStack;
		TArray<int32> Stack;
		TArray<TArray<int32>> Sccs;
		int32 NextIndex = 0;
		TFunction<void(int32)> StrongConnect = [&](int32 Id)
		{
			Indices.Add(Id, NextIndex);
			LowLinks.Add(Id, NextIndex);
			++NextIndex;
			Stack.Add(Id);
			OnStack.Add(Id);

			for (const FEdge& Edge : Edges)
			{
				if (Edge.From != Id || !ComponentSet.Contains(Edge.To))
				{
					continue;
				}
				if (!Indices.Contains(Edge.To))
				{
					StrongConnect(Edge.To);
					LowLinks.FindChecked(Id) = FMath::Min(LowLinks.FindChecked(Id), LowLinks.FindChecked(Edge.To));
				}
				else if (OnStack.Contains(Edge.To))
				{
					LowLinks.FindChecked(Id) = FMath::Min(LowLinks.FindChecked(Id), Indices.FindChecked(Edge.To));
				}
			}

			if (LowLinks.FindChecked(Id) == Indices.FindChecked(Id))
			{
				TArray<int32>& Scc = Sccs.AddDefaulted_GetRef();
				while (!Stack.IsEmpty())
				{
					const int32 Member = Stack.Pop(EAllowShrinking::No);
					OnStack.Remove(Member);
					Scc.Add(Member);
					if (Member == Id)
					{
						break;
					}
				}
				Scc.Sort([&](int32 A, int32 B)
				{
					return FindNode(NodesById, A)->StableOrder < FindNode(NodesById, B)->StableOrder;
				});
			}
		};

		TArray<int32> StableNodes = ComponentNodes;
		StableNodes.Sort([&](int32 A, int32 B)
		{
			return FindNode(NodesById, A)->StableOrder < FindNode(NodesById, B)->StableOrder;
		});
		for (int32 Id : StableNodes)
		{
			if (!Indices.Contains(Id))
			{
				StrongConnect(Id);
			}
		}

		TMap<int32, int32> SccByNode;
		TArray<int32> SccStableOrder;
		TArray<int32> SccSpan;
		for (int32 SccIndex = 0; SccIndex < Sccs.Num(); ++SccIndex)
		{
			int32 StableOrder = MAX_int32;
			for (int32 Id : Sccs[SccIndex])
			{
				SccByNode.Add(Id, SccIndex);
				StableOrder = FMath::Min(StableOrder, FindNode(NodesById, Id)->StableOrder);
			}
			SccStableOrder.Add(StableOrder);
			SccSpan.Add(FMath::Max(1, Sccs[SccIndex].Num()));
		}

		TArray<TSet<int32>> SccOutgoing;
		TArray<int32> SccInDegree;
		TArray<int32> SccLayers;
		SccOutgoing.SetNum(Sccs.Num());
		SccInDegree.Init(0, Sccs.Num());
		SccLayers.Init(0, Sccs.Num());
		for (const FEdge& Edge : Edges)
		{
			const int32* FromScc = SccByNode.Find(Edge.From);
			const int32* ToScc = SccByNode.Find(Edge.To);
			if (!FromScc || !ToScc || *FromScc == *ToScc || SccOutgoing[*FromScc].Contains(*ToScc))
			{
				continue;
			}
			SccOutgoing[*FromScc].Add(*ToScc);
			++SccInDegree[*ToScc];
		}

		TArray<int32> Ready;
		for (int32 Index = 0; Index < Sccs.Num(); ++Index)
		{
			if (SccInDegree[Index] == 0)
			{
				Ready.Add(Index);
			}
		}
		while (!Ready.IsEmpty())
		{
			Ready.Sort([&](int32 A, int32 B) { return SccStableOrder[A] < SccStableOrder[B]; });
			const int32 Current = Ready[0];
			Ready.RemoveAt(0, 1, EAllowShrinking::No);
			TArray<int32> Targets = SccOutgoing[Current].Array();
			Targets.Sort([&](int32 A, int32 B) { return SccStableOrder[A] < SccStableOrder[B]; });
			for (int32 Target : Targets)
			{
				SccLayers[Target] = FMath::Max(SccLayers[Target], SccLayers[Current] + SccSpan[Current]);
				if (--SccInDegree[Target] == 0)
				{
					Ready.Add(Target);
				}
			}
		}

		int32 MaxLayer = 0;
		TMap<int32, TArray<int32>> Columns;
		for (int32 SccIndex = 0; SccIndex < Sccs.Num(); ++SccIndex)
		{
			for (int32 MemberIndex = 0; MemberIndex < Sccs[SccIndex].Num(); ++MemberIndex)
			{
				const int32 Id = Sccs[SccIndex][MemberIndex];
				const int32 Layer = SccLayers[SccIndex] + MemberIndex;
				Result.Layers.Add(Id, Layer);
				Columns.FindOrAdd(Layer).Add(Id);
				MaxLayer = FMath::Max(MaxLayer, Layer);
			}
		}

		// Replace every edge that skips columns with a chain of zero-width
		// virtual vertices. They reserve a stable wire lane through intervening
		// columns, which lets the barycenter sweeps reduce crossings along the
		// whole edge instead of considering only its distant endpoints.
		int32 VirtualCount = 0;
		for (const FEdge& Edge : Edges)
		{
			const int32* FromLayer = Result.Layers.Find(Edge.From);
			const int32* ToLayer = Result.Layers.Find(Edge.To);
			if (FromLayer && ToLayer && *ToLayer > *FromLayer + 1)
			{
				VirtualCount += *ToLayer - *FromLayer - 1;
			}
		}
		TArray<FNode> VirtualNodes;
		VirtualNodes.Reserve(VirtualCount);
		TMap<int32, const FNode*> WorkingNodesById = NodesById;
		TArray<FEdge> WorkingEdges;
		WorkingEdges.Reserve(Edges.Num() + VirtualCount);
		int32 NextVirtualId = -1;
		for (int32 EdgeIndex = 0; EdgeIndex < Edges.Num(); ++EdgeIndex)
		{
			const FEdge& Edge = Edges[EdgeIndex];
			const int32* FromLayer = Result.Layers.Find(Edge.From);
			const int32* ToLayer = Result.Layers.Find(Edge.To);
			if (!FromLayer || !ToLayer || *ToLayer <= *FromLayer + 1)
			{
				WorkingEdges.Add(Edge);
				continue;
			}

			int32 PreviousId = Edge.From;
			for (int32 Layer = *FromLayer + 1; Layer < *ToLayer; ++Layer)
			{
				FNode& Virtual = VirtualNodes.AddDefaulted_GetRef();
				Virtual.Id = NextVirtualId--;
				Virtual.Size = FVector2D(1.0, 1.0);
				Virtual.StableOrder = 1000000 + EdgeIndex * 256 + Layer;
				Virtual.bMovable = true;
				WorkingNodesById.Add(Virtual.Id, &Virtual);
				ComponentSet.Add(Virtual.Id);
				Result.Layers.Add(Virtual.Id, Layer);
				Columns.FindOrAdd(Layer).Add(Virtual.Id);

				FEdge Segment;
				Segment.From = PreviousId;
				Segment.To = Virtual.Id;
				Segment.FromPinOrder = PreviousId == Edge.From ? Edge.FromPinOrder : 0;
				Segment.bExecution = Edge.bExecution;
				WorkingEdges.Add(Segment);
				PreviousId = Virtual.Id;
			}

			FEdge FinalSegment;
			FinalSegment.From = PreviousId;
			FinalSegment.To = Edge.To;
			FinalSegment.ToPinOrder = Edge.ToPinOrder;
			FinalSegment.bExecution = Edge.bExecution;
			WorkingEdges.Add(FinalSegment);
		}
		for (TPair<int32, TArray<int32>>& Pair : Columns)
		{
			Pair.Value.Sort([&](int32 A, int32 B)
			{
				return FindNode(WorkingNodesById, A)->StableOrder < FindNode(WorkingNodesById, B)->StableOrder;
			});
		}

		Result.Orders = BuildOrderMap(Columns);
		if (Options.bCollectMetrics)
		{
			OutCrossingsBefore += CountCrossingsFromOrders(WorkingEdges, ComponentSet, Result.Layers, Result.Orders);
		}
		for (int32 Sweep = 0; Sweep < Options.CrossingSweeps; ++Sweep)
		{
			for (int32 Layer = 1; Layer <= MaxLayer; ++Layer)
			{
				if (TArray<int32>* Column = Columns.Find(Layer))
				{
					SortColumnByBarycenter(*Column, Layer, true, WorkingEdges, Result.Layers, Result.Orders, WorkingNodesById);
					Result.Orders = BuildOrderMap(Columns);
				}
			}
			for (int32 Layer = MaxLayer - 1; Layer >= 0; --Layer)
			{
				if (TArray<int32>* Column = Columns.Find(Layer))
				{
					SortColumnByBarycenter(*Column, Layer, false, WorkingEdges, Result.Layers, Result.Orders, WorkingNodesById);
					Result.Orders = BuildOrderMap(Columns);
				}
			}
		}
		if (Options.bCollectMetrics)
		{
			OutCrossingsAfter += CountCrossingsFromOrders(WorkingEdges, ComponentSet, Result.Layers, Result.Orders);
		}

		TArray<double> ColumnWidths;
		ColumnWidths.Init(0.0, MaxLayer + 1);
		for (int32 Id : ComponentNodes)
		{
			ColumnWidths[Result.Layers.FindChecked(Id)] = FMath::Max(
				ColumnWidths[Result.Layers.FindChecked(Id)], FindNode(NodesById, Id)->Size.X);
		}
		TArray<double> ColumnX;
		ColumnX.Init(0.0, MaxLayer + 1);
		for (int32 Layer = 1; Layer <= MaxLayer; ++Layer)
		{
			ColumnX[Layer] = ColumnX[Layer - 1] + ColumnWidths[Layer - 1] + Options.HorizontalGap;
		}

		for (int32 Layer = 0; Layer <= MaxLayer; ++Layer)
		{
			const TArray<int32>* Column = Columns.Find(Layer);
			if (!Column)
			{
				continue;
			}
			double TotalHeight = 0.0;
			for (int32 Id : *Column)
			{
				TotalHeight += FindNode(WorkingNodesById, Id)->Size.Y;
			}
			TotalHeight += Options.VerticalGap * FMath::Max(0, Column->Num() - 1);
			double Y = -TotalHeight * 0.5;
			for (int32 Id : *Column)
			{
				Result.Positions.Add(Id, FVector2D(ColumnX[Layer], Y));
				Y += FindNode(WorkingNodesById, Id)->Size.Y + Options.VerticalGap;
			}
		}

		// Alternate alignment passes after ordering. Packing enforces node-height
		// separation while centering each lane around its weighted neighbours.
		for (int32 Sweep = 0; Sweep < 4; ++Sweep)
		{
			for (int32 Direction = 0; Direction < 2; ++Direction)
			{
				const bool bForward = Direction == 0;
				for (int32 Step = 0; Step <= MaxLayer; ++Step)
				{
					const int32 Layer = bForward ? Step : MaxLayer - Step;
					const TArray<int32>* Column = Columns.Find(Layer);
					if (!Column)
					{
						continue;
					}
					TMap<int32, double> DesiredCenters;
					for (int32 Id : *Column)
					{
						const FNode* Node = FindNode(WorkingNodesById, Id);
						double WeightedSum = 0.0;
						double WeightSum = 0.0;
						for (const FEdge& Edge : WorkingEdges)
						{
							const bool bTouches = bForward ? Edge.To == Id : Edge.From == Id;
							const int32 OtherId = bForward ? Edge.From : Edge.To;
							const int32* OtherLayer = Result.Layers.Find(OtherId);
							const FNode* OtherNode = FindNode(WorkingNodesById, OtherId);
							const FVector2D* OtherPosition = Result.Positions.Find(OtherId);
							if (!bTouches || !OtherLayer || !OtherNode || !OtherPosition ||
								(bForward ? *OtherLayer >= Layer : *OtherLayer <= Layer))
							{
								continue;
							}
							const double Weight = Edge.bExecution ? 4.0 : 1.0;
							const int32 PinOrder = bForward ? Edge.FromPinOrder : Edge.ToPinOrder;
							const double PinOffset = Edge.bExecution ? PinOrder * Options.BranchLaneOffset : PinOrder * 12.0;
							WeightedSum += (OtherPosition->Y + OtherNode->Size.Y * 0.5 + PinOffset) * Weight;
							WeightSum += Weight;
						}
						const double CurrentCenter = Result.Positions.FindChecked(Id).Y + Node->Size.Y * 0.5;
						DesiredCenters.Add(Id, WeightSum > 0.0
							? (WeightedSum / WeightSum) * 0.75 + CurrentCenter * 0.25
							: CurrentCenter);
					}
					PackColumn(*Column, DesiredCenters, WorkingNodesById, Options.VerticalGap, Result.Positions);
				}
			}
		}

		ComputeBounds(Result, NodesById);
		const FVector2D Normalize(-Result.Bounds.Left, -Result.Bounds.Top);
		for (int32 Id : Result.NodeIds)
		{
			Result.Positions.FindChecked(Id) += Normalize;
		}
		ComputeBounds(Result, NodesById);
		return Result;
	}
}

	int32 CountOverlaps(const TArray<FNode>& Nodes, const TMap<int32, FIntPoint>& Positions)
	{
		int32 Count = 0;
		for (int32 AIndex = 0; AIndex < Nodes.Num(); ++AIndex)
		{
			if (!Nodes[AIndex].bObstacle)
			{
				continue;
			}
			const FRect A = MakeRect(GetPosition(Nodes[AIndex], Positions), Nodes[AIndex].Size);
			for (int32 BIndex = AIndex + 1; BIndex < Nodes.Num(); ++BIndex)
			{
				if (!Nodes[BIndex].bObstacle)
				{
					continue;
				}
				const FRect B = MakeRect(GetPosition(Nodes[BIndex], Positions), Nodes[BIndex].Size);
				if (Intersects(A, B))
				{
					++Count;
				}
			}
		}
		return Count;
	}

	int32 CountEdgeCrossings(
		const TArray<FNode>& Nodes,
		const TArray<FEdge>& Edges,
		const TMap<int32, FIntPoint>& Positions)
	{
		TMap<int32, const FNode*> NodesById;
		for (const FNode& Node : Nodes)
		{
			NodesById.Add(Node.Id, &Node);
		}
		int32 Count = 0;
		for (int32 AIndex = 0; AIndex < Edges.Num(); ++AIndex)
		{
			const FEdge& A = Edges[AIndex];
			const FNode* AFrom = FindNode(NodesById, A.From);
			const FNode* ATo = FindNode(NodesById, A.To);
			if (!AFrom || !ATo || A.From == A.To)
			{
				continue;
			}
			const FVector2D AFromPosition = GetPosition(*AFrom, Positions);
			const FVector2D AToPosition = GetPosition(*ATo, Positions);
			const double AFromX = AFromPosition.X + AFrom->Size.X;
			const double AToX = AToPosition.X;
			if (AToX <= AFromX)
			{
				continue;
			}
			const double AFromY = AFromPosition.Y + AFrom->Size.Y * 0.5;
			const double AToY = AToPosition.Y + ATo->Size.Y * 0.5;

			for (int32 BIndex = AIndex + 1; BIndex < Edges.Num(); ++BIndex)
			{
				const FEdge& B = Edges[BIndex];
				if (A.From == B.From || A.To == B.To)
				{
					continue;
				}
				const FNode* BFrom = FindNode(NodesById, B.From);
				const FNode* BTo = FindNode(NodesById, B.To);
				if (!BFrom || !BTo)
				{
					continue;
				}
				const FVector2D BFromPosition = GetPosition(*BFrom, Positions);
				const FVector2D BToPosition = GetPosition(*BTo, Positions);
				const double BFromX = BFromPosition.X + BFrom->Size.X;
				const double BToX = BToPosition.X;
				if (BToX <= BFromX || !FMath::IsNearlyEqual(AFromX, BFromX, 1.0) || !FMath::IsNearlyEqual(AToX, BToX, 1.0))
				{
					continue;
				}
				const double BFromY = BFromPosition.Y + BFrom->Size.Y * 0.5;
				const double BToY = BToPosition.Y + BTo->Size.Y * 0.5;
				if ((AFromY - BFromY) * (AToY - BToY) < 0.0)
				{
					++Count;
				}
			}
		}
		return Count;
	}

	FResult Arrange(const TArray<FNode>& Nodes, const TArray<FEdge>& Edges, const FOptions& Options)
	{
		FResult Result;
		TMap<int32, const FNode*> NodesById;
		TArray<int32> MovableIds;
		TSet<int32> MovableSet;
		for (const FNode& Node : Nodes)
		{
			if (Node.Id == INDEX_NONE || NodesById.Contains(Node.Id))
			{
				continue;
			}
			NodesById.Add(Node.Id, &Node);
			if (Node.bMovable)
			{
				MovableIds.Add(Node.Id);
				MovableSet.Add(Node.Id);
			}
		}
		MovableIds.Sort([&](int32 A, int32 B)
		{
			return FindNode(NodesById, A)->StableOrder < FindNode(NodesById, B)->StableOrder;
		});
		if (MovableIds.IsEmpty())
		{
			return Result;
		}

		TMap<int32, TArray<int32>> Undirected;
		for (int32 Id : MovableIds)
		{
			Undirected.FindOrAdd(Id);
		}
		for (const FEdge& Edge : Edges)
		{
			if (MovableSet.Contains(Edge.From) && MovableSet.Contains(Edge.To) && Edge.From != Edge.To)
			{
				Undirected.FindOrAdd(Edge.From).AddUnique(Edge.To);
				Undirected.FindOrAdd(Edge.To).AddUnique(Edge.From);
			}
		}

		TArray<TArray<int32>> Components;
		TSet<int32> Visited;
		for (int32 Root : MovableIds)
		{
			if (Visited.Contains(Root))
			{
				continue;
			}
			TArray<int32>& Component = Components.AddDefaulted_GetRef();
			TArray<int32> Pending = { Root };
			Visited.Add(Root);
			while (!Pending.IsEmpty())
			{
				const int32 Current = Pending.Pop(EAllowShrinking::No);
				Component.Add(Current);
				TArray<int32> Neighbours = Undirected.FindRef(Current);
				Neighbours.Sort([&](int32 A, int32 B)
				{
					return FindNode(NodesById, A)->StableOrder < FindNode(NodesById, B)->StableOrder;
				});
				for (int32 Neighbour : Neighbours)
				{
					if (!Visited.Contains(Neighbour))
					{
						Visited.Add(Neighbour);
						Pending.Add(Neighbour);
					}
				}
			}
		}

		TArray<FLocalComponent> LocalComponents;
		for (const TArray<int32>& Component : Components)
		{
			LocalComponents.Add(LayoutComponent(
				Component, Edges, NodesById, Options,
				Result.CrossingsBefore, Result.CrossingsAfter));
		}
		LocalComponents.Sort([](const FLocalComponent& A, const FLocalComponent& B)
		{
			return A.StableOrder < B.StableOrder;
		});

		TArray<FRect> Obstacles;
		double ExistingLeft = DBL_MAX;
		double ExistingBottom = -DBL_MAX;
		for (const FNode& Node : Nodes)
		{
			if (Node.bMovable)
			{
				continue;
			}
			if (Node.bObstacle)
			{
				Obstacles.Add(MakeRect(Node.Position, Node.Size, Options.VerticalGap * 0.5));
			}
			ExistingLeft = FMath::Min(ExistingLeft, Node.Position.X);
			ExistingBottom = FMath::Max(ExistingBottom, Node.Position.Y + Node.Size.Y);
		}
		if (ExistingLeft == DBL_MAX)
		{
			ExistingLeft = 0.0;
			ExistingBottom = -Options.ComponentGap;
		}

		double NextUnanchoredY = ExistingBottom + Options.ComponentGap;
		for (FLocalComponent& Component : LocalComponents)
		{
			TSet<int32> ComponentSet;
			for (int32 Id : Component.NodeIds)
			{
				ComponentSet.Add(Id);
			}
			TArray<double> CandidateX;
			TArray<double> CandidateY;
			for (const FEdge& Edge : Edges)
			{
				const bool bFromMovable = ComponentSet.Contains(Edge.From);
				const bool bToMovable = ComponentSet.Contains(Edge.To);
				if (bFromMovable == bToMovable)
				{
					continue;
				}
				const int32 MovableId = bFromMovable ? Edge.From : Edge.To;
				const int32 AnchorId = bFromMovable ? Edge.To : Edge.From;
				const FNode* Movable = FindNode(NodesById, MovableId);
				const FNode* Anchor = FindNode(NodesById, AnchorId);
				const FVector2D* Local = Component.Positions.Find(MovableId);
				if (!Movable || !Anchor || Anchor->bMovable || !Local)
				{
					continue;
				}
				CandidateX.Add(bFromMovable
					? Anchor->Position.X - Options.HorizontalGap - Movable->Size.X - Local->X
					: Anchor->Position.X + Anchor->Size.X + Options.HorizontalGap - Local->X);
				CandidateY.Add(
					Anchor->Position.Y + Anchor->Size.Y * 0.5 - (Local->Y + Movable->Size.Y * 0.5));
			}

			double TranslateX = CandidateX.IsEmpty() ? ExistingLeft - Component.Bounds.Left : Median(CandidateX);
			double TranslateY = CandidateY.IsEmpty() ? NextUnanchoredY - Component.Bounds.Top : Median(CandidateY);

			// Keep fixed nodes and earlier components as hard obstacles. Shifting a
			// component as one unit retains the topology and deterministic ordering.
			for (int32 Attempt = 0; Attempt < 128; ++Attempt)
			{
				double RequiredShift = 0.0;
				for (int32 Id : Component.NodeIds)
				{
					const FNode* Node = FindNode(NodesById, Id);
					const FVector2D Local = Component.Positions.FindChecked(Id);
					const FRect NodeRect = MakeRect(
						FVector2D(Local.X + TranslateX, Local.Y + TranslateY),
						Node->Size,
						Options.VerticalGap * 0.5);
					for (const FRect& Obstacle : Obstacles)
					{
						if (Intersects(NodeRect, Obstacle))
						{
							RequiredShift = FMath::Max(RequiredShift, Obstacle.Bottom - NodeRect.Top + Options.VerticalGap);
						}
					}
				}
				if (RequiredShift <= 0.0)
				{
					break;
				}
				TranslateY += RequiredShift;
			}

			double ComponentBottom = -DBL_MAX;
			for (int32 Id : Component.NodeIds)
			{
				const FNode* Node = FindNode(NodesById, Id);
				const FVector2D Local = Component.Positions.FindChecked(Id);
				const FIntPoint Final(
					Snap(Local.X + TranslateX, Options.GridSize),
					Snap(Local.Y + TranslateY, Options.GridSize));
				Result.Positions.Add(Id, Final);
				Obstacles.Add(MakeRect(FVector2D(Final.X, Final.Y), Node->Size, Options.VerticalGap * 0.5));
				ComponentBottom = FMath::Max(ComponentBottom, static_cast<double>(Final.Y) + Node->Size.Y);
			}
			NextUnanchoredY = FMath::Max(NextUnanchoredY, ComponentBottom + Options.ComponentGap);
		}

		if (Options.bCollectMetrics)
		{
			Result.OverlapsAfter = CountOverlaps(Nodes, Result.Positions);
		}
		return Result;
	}
}
