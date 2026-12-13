// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Blueprint/GraphLayoutEngine.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	NeoGraphLayout::FNode MakeNode(
		int32 Id,
		int32 StableOrder,
		double Width = 240.0,
		double Height = 120.0,
		bool bMovable = true,
		FVector2D Position = FVector2D::ZeroVector)
	{
		NeoGraphLayout::FNode Node;
		Node.Id = Id;
		Node.StableOrder = StableOrder;
		Node.Size = FVector2D(Width, Height);
		Node.bMovable = bMovable;
		Node.Position = Position;
		return Node;
	}

	NeoGraphLayout::FEdge MakeEdge(
		int32 From,
		int32 To,
		int32 FromPinOrder = 0,
		bool bExecution = true)
	{
		NeoGraphLayout::FEdge Edge;
		Edge.From = From;
		Edge.To = To;
		Edge.FromPinOrder = FromPinOrder;
		Edge.bExecution = bExecution;
		return Edge;
	}

	NeoGraphLayout::FResult ArrangeForTest(
		const TArray<NeoGraphLayout::FNode>& Nodes,
		const TArray<NeoGraphLayout::FEdge>& Edges)
	{
		NeoGraphLayout::FOptions Options;
		Options.bCollectMetrics = true;
		return NeoGraphLayout::Arrange(Nodes, Edges, Options);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutChainTest,
	"NeoStackAI.Blueprint.AutoPlacement.LayeredChain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutChainTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0), MakeNode(1, 1), MakeNode(2, 2)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 1), MakeEdge(1, 2)
	};
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("chain successor 1 is right of its producer"), Result.Positions[1].X > Result.Positions[0].X);
	TestTrue(TEXT("chain successor 2 is right of its producer"), Result.Positions[2].X > Result.Positions[1].X);
	TestEqual(TEXT("straight chain remains on one row"), Result.Positions[0].Y, Result.Positions[1].Y);
	TestEqual(TEXT("straight chain remains on one row through the sink"), Result.Positions[1].Y, Result.Positions[2].Y);
	TestEqual(TEXT("chain has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutTallBranchTest,
	"NeoStackAI.Blueprint.AutoPlacement.TallBranchSeparation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutTallBranchTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0, 260.0, 220.0),
		MakeNode(1, 1, 320.0, 360.0),
		MakeNode(2, 2, 300.0, 240.0)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 1, 0), MakeEdge(0, 2, 1)
	};
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestEqual(TEXT("branch bodies start in the same column"), Result.Positions[1].X, Result.Positions[2].X);
	TestTrue(TEXT("second branch is below the full height of the first"),
		Result.Positions[2].Y >= Result.Positions[1].Y + 360);
	TestEqual(TEXT("tall branch has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutCycleTest,
	"NeoStackAI.Blueprint.AutoPlacement.CycleSafeLayering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutCycleTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0), MakeNode(1, 1), MakeNode(2, 2), MakeNode(3, 3)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 1), MakeEdge(1, 2), MakeEdge(2, 0), MakeEdge(2, 3)
	};
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestEqual(TEXT("every cyclic node receives a position"), Result.Positions.Num(), 4);
	TestTrue(TEXT("cycle member 1 is spread rightward"), Result.Positions[1].X > Result.Positions[0].X);
	TestTrue(TEXT("cycle member 2 is spread rightward"), Result.Positions[2].X > Result.Positions[1].X);
	TestTrue(TEXT("cycle consumer follows the SCC span"), Result.Positions[3].X > Result.Positions[2].X);
	TestEqual(TEXT("cycle layout has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutCrossingReductionTest,
	"NeoStackAI.Blueprint.AutoPlacement.CrossingReduction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutCrossingReductionTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0), MakeNode(1, 1), MakeNode(2, 2), MakeNode(3, 3)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 3), MakeEdge(1, 2), MakeEdge(0, 2, 1)
	};
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("fixture begins with a crossing"), Result.CrossingsBefore > 0);
	TestEqual(TEXT("barycenter sweeps remove the crossing"), Result.CrossingsAfter, 0);
	TestEqual(TEXT("crossing fixture has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutLongEdgeLaneTest,
	"NeoStackAI.Blueprint.AutoPlacement.LongEdgeLane",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutLongEdgeLaneTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0), MakeNode(1, 1), MakeNode(2, 2, 280.0, 220.0), MakeNode(3, 3)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 3), MakeEdge(1, 2), MakeEdge(2, 3)
	};
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("long edge spans more than one real column"), Result.Positions[3].X > Result.Positions[0].X + 600);
	TestTrue(TEXT("intermediate node is separated from the reserved long-edge lane"),
		Result.Positions[2].Y > Result.Positions[0].Y);
	TestEqual(TEXT("long-edge fixture has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutAnchorTest,
	"NeoStackAI.Blueprint.AutoPlacement.FixedAnchorAndObstacle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutAnchorTest::RunTest(const FString& Parameters)
{
	const TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0, 200.0, 120.0, false, FVector2D(128.0, 256.0)),
		MakeNode(1, 1, 300.0, 180.0)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = { MakeEdge(0, 1) };
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("new node is anchored to the right of fixed producer"), Result.Positions[1].X >= 128 + 200 + 160);
	TestEqual(TEXT("fixed anchor is not returned as movable"), Result.Positions.Contains(0), false);
	TestEqual(TEXT("anchored layout has no overlaps"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutCommentContainerTest,
	"NeoStackAI.Blueprint.AutoPlacement.CommentContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutCommentContainerTest::RunTest(const FString& Parameters)
{
	TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0, 1000.0, 600.0, false, FVector2D::ZeroVector),
		MakeNode(1, 1, 200.0, 120.0, false, FVector2D(100.0, 100.0)),
		MakeNode(2, 2)
	};
	Nodes[0].bObstacle = false; // UEdGraphNode_Comment equivalent.
	const TArray<NeoGraphLayout::FEdge> Edges = { MakeEdge(1, 2) };
	const NeoGraphLayout::FResult Result = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("comment container does not push an anchored child below itself"), Result.Positions[2].Y < 600);
	TestTrue(TEXT("anchored child remains to the right of the fixed node"), Result.Positions[2].X > 300);
	TestEqual(TEXT("comment containment is not reported as a node overlap"), Result.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutDeterminismTest,
	"NeoStackAI.Blueprint.AutoPlacement.DeterministicAndIdempotent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutDeterminismTest::RunTest(const FString& Parameters)
{
	TArray<NeoGraphLayout::FNode> Nodes = {
		MakeNode(0, 0), MakeNode(1, 1, 300.0, 260.0), MakeNode(2, 2), MakeNode(3, 3)
	};
	const TArray<NeoGraphLayout::FEdge> Edges = {
		MakeEdge(0, 1), MakeEdge(0, 2, 1), MakeEdge(1, 3), MakeEdge(2, 3)
	};
	const NeoGraphLayout::FResult First = ArrangeForTest(Nodes, Edges);
	for (NeoGraphLayout::FNode& Node : Nodes)
	{
		const FIntPoint Position = First.Positions.FindChecked(Node.Id);
		Node.Position = FVector2D(Position.X, Position.Y);
	}
	const NeoGraphLayout::FResult Second = ArrangeForTest(Nodes, Edges);

	TestTrue(TEXT("same graph produces the same deterministic positions"),
		Second.Positions.OrderIndependentCompareEqual(First.Positions));
	TestEqual(TEXT("deterministic fixture has no overlaps"), Second.OverlapsAfter, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNeoGraphLayoutStressTest,
	"NeoStackAI.Blueprint.AutoPlacement.Stress120Nodes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNeoGraphLayoutStressTest::RunTest(const FString& Parameters)
{
	constexpr int32 Rows = 12;
	constexpr int32 Layers = 10;
	TArray<NeoGraphLayout::FNode> Nodes;
	TArray<NeoGraphLayout::FEdge> Edges;
	for (int32 Layer = 0; Layer < Layers; ++Layer)
	{
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			const int32 Id = Layer * Rows + Row;
			Nodes.Add(MakeNode(Id, Id, 180.0 + (Row % 3) * 40.0, 80.0 + (Row % 4) * 50.0));
			if (Layer > 0)
			{
				Edges.Add(MakeEdge((Layer - 1) * Rows + Row, Id, Row % 2));
				Edges.Add(MakeEdge((Layer - 1) * Rows + (Row + 3) % Rows, Id, (Row + 1) % 2, false));
			}
		}
	}

	const double StartedAt = FPlatformTime::Seconds();
	const NeoGraphLayout::FResult Result = NeoGraphLayout::Arrange(Nodes, Edges);
	const double ElapsedSeconds = FPlatformTime::Seconds() - StartedAt;

	TestEqual(TEXT("stress graph positions every node"), Result.Positions.Num(), Rows * Layers);
	TestEqual(TEXT("stress graph has no overlaps"), NeoGraphLayout::CountOverlaps(Nodes, Result.Positions), 0);
	TestTrue(TEXT("interactive-sized graph remains comfortably sub-second"), ElapsedSeconds < 1.0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
