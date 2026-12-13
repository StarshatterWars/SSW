// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Reflection-driven authoring of the Customizable Object source graph. The
// node classes live in CustomizableObjectEditor/Private (MinimalAPI, no
// exported StaticClass), but they are registered UCLASSes, so they are found
// by class path, instantiated with NewObject and configured through
// FProperty. Only the object-hierarchy nodes are covered: Object Group
// (UCustomizableObjectNodeObjectGroup, GroupType/GroupName) and Child Object
// (UCustomizableObjectNodeObjectChild, ObjectName). A Toggle group yields one
// Bool parameter per child, a One/OneOrNone group one Int parameter
// (MutableTools/Private/MuT/CodeGenerator_FirstPass.cpp:934-990), and the
// compiler keeps every parameter even when nothing consumes it
// (MutableTools/Private/MuT/Compiler.cpp:418-427), so a base-node-only object
// becomes a parameterised, compilable fixture without any mesh content.

#pragma once

#include "CoreMinimal.h"

#ifndef WITH_NSAI_MUTABLE_INTEGRATION
#define WITH_NSAI_MUTABLE_INTEGRATION 0
#endif

#if WITH_NSAI_MUTABLE_INTEGRATION

class UCustomizableObject;
class UEdGraph;
class UEdGraphNode;

namespace NSAIMutableGraph
{
	struct FNodeLink
	{
		FString FromPin;
		FString ToNode;
		FString ToPin;
	};

	struct FNodeSummary
	{
		/** Node guid (the id accepted by Remove). */
		FString Id;
		/** Short class name (CustomizableObjectNodeObject, CustomizableObjectNodeObjectGroup, ...). */
		FString Class;
		/** GetNodeTitle(FullTitle). */
		FString Title;
		/** Reflected GroupName / ObjectName / ParameterName, empty for other nodes. */
		FString Name;
		/** ECustomizableObjectGroupType friendly name for group nodes (Toggle, All, One, OneOrNone). */
		FString GroupType;
		bool bRoot = false;
		TArray<FString> InputPins;
		TArray<FString> OutputPins;
		TArray<FNodeLink> Links;
	};

	/** Friendly group type names accepted by AddGroup, in ECustomizableObjectGroupType order. */
	const TArray<FString>& GroupTypeNames();

	/** The UCustomizableObjectGraph owned by the object (factory-created or loaded); null with OutError otherwise. */
	UEdGraph* FindSourceGraph(UCustomizableObject* Object, FString& OutError);

	/** The base object node (bIsBase) of the graph; null when the graph has none. */
	UEdGraphNode* FindRootNode(UEdGraph* Graph);

	/** Group node by GroupName, child/base object node by ObjectName, any node by guid string. */
	UEdGraphNode* FindGroupNode(UEdGraph* Graph, const FString& GroupName);
	UEdGraphNode* FindObjectNode(UEdGraph* Graph, const FString& ObjectName);
	UEdGraphNode* FindNodeById(UEdGraph* Graph, const FString& Id);

	TArray<FNodeSummary> ListNodes(UCustomizableObject* Object, FString& OutError);
	FNodeSummary Summarize(const UEdGraphNode* Node);

	/**
	 * Add an Object Group node linked into the parent's Children pin (the base object node, or the
	 * child object named ParentObjectName). TypeName: Toggle | All | One | OneOrNone (case-insensitive,
	 * the raw COGT_* names are accepted too). Validates everything (unique name, known type, parent and
	 * its pin) before any mutation; the caller owns the transaction.
	 */
	UEdGraphNode* AddGroup(UCustomizableObject* Object, const FString& GroupName, const FString& TypeName,
		const FString& ParentObjectName, FString& OutError);

	/** Add a Child Object node (ObjectName) linked into the Objects pin of the named group. */
	UEdGraphNode* AddChildObject(UCustomizableObject* Object, const FString& GroupName, const FString& ObjectName, FString& OutError);

	/** Remove a node by guid or by reflected name; the base object node is refused. */
	bool RemoveNode(UCustomizableObject* Object, const FString& IdOrName, FString& OutError);
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION
