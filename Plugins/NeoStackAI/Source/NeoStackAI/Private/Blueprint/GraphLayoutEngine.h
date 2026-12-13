// Copyright 2026 Betide Studio. All Rights Reserved.
// Deterministic, engine-object-free layered graph layout used by Blueprint
// auto-placement. Keeping the algorithm independent of UEdGraph makes the
// hard topology cases cheap to exercise in native automation tests.

#pragma once

#include "CoreMinimal.h"

namespace NeoGraphLayout
{
	struct FNode
	{
		int32 Id = INDEX_NONE;
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D(280.0, 96.0);
		int32 StableOrder = 0;
		bool bMovable = true;
		// Comment boxes are visual containers, not solid rectangles. Their child
		// nodes still act as obstacles while the comment itself does not.
		bool bObstacle = true;
	};

	struct FEdge
	{
		int32 From = INDEX_NONE;
		int32 To = INDEX_NONE;
		int32 FromPinOrder = 0;
		int32 ToPinOrder = 0;
		bool bExecution = false;
	};

	struct FOptions
	{
		double HorizontalGap = 160.0;
		double VerticalGap = 96.0;
		double ComponentGap = 320.0;
		double BranchLaneOffset = 80.0;
		int32 GridSize = 16;
		int32 CrossingSweeps = 8;
		// O(E^2)/O(N^2) quality counters are useful in tests and diagnostics but
		// intentionally disabled on the interactive production path.
		bool bCollectMetrics = false;
	};

	struct FResult
	{
		TMap<int32, FIntPoint> Positions;
		int32 CrossingsBefore = 0;
		int32 CrossingsAfter = 0;
		int32 OverlapsAfter = 0;
	};

	/** Arrange every bMovable node while treating the remaining nodes as fixed obstacles/anchors. */
	FResult Arrange(const TArray<FNode>& Nodes, const TArray<FEdge>& Edges, const FOptions& Options = FOptions());

	/** Quality metrics shared by production diagnostics and native tests. */
	int32 CountOverlaps(const TArray<FNode>& Nodes, const TMap<int32, FIntPoint>& Positions);
	int32 CountEdgeCrossings(const TArray<FNode>& Nodes, const TArray<FEdge>& Edges, const TMap<int32, FIntPoint>& Positions);
}
