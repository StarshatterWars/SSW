// Copyright 2026 Betide Studio. All Rights Reserved.
// Deterministic topology-aware placement for Blueprint nodes added without
// explicit coordinates. Runs once per script execution after every connect(),
// using real/fallback dimensions, cycle-safe layering, crossing reduction,
// connected-component packing, and fixed-node obstacle avoidance.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

class UEdGraphNode;

namespace NeoAutoPlace
{
	// Explicitly arrange existing Blueprint nodes. All nodes outside the input
	// remain fixed anchors/obstacles; comment boxes remain fixed containers.
	// Returns the number of nodes actually eligible for movement.
	int32 ArrangeNodes(const TArray<UEdGraphNode*>& Nodes);

	// Position every surviving node in AutoNodes from the completed graph, then
	// empty the array. Nodes moved away from (0,0) mid-script remain fixed, so an
	// explicit add_node coordinate or move_node command always wins.
	void PlaceAutoNodes(TArray<TWeakObjectPtr<UEdGraphNode>>& AutoNodes);
}
