#ifndef WITH_NSAI_PCG_INTEGRATION
#define WITH_NSAI_PCG_INTEGRATION 0
#endif
#if WITH_NSAI_PCG_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.

#include "NSAIPCGNodeSpawn.h"

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
#include "PCGEditor.h"
#include "Nodes/PCGEditorGraphNodeBase.h"
#endif

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	int32 IndexOfNode(const UPCGGraph* Graph, const UPCGNode* Node)
	{
		return (Graph && Node) ? Graph->GetNodes().IndexOfByKey(Node) : INDEX_NONE;
	}

	/** The editor graph of a PCG graph, when the PCG editor has already created one (never opens an editor). */
	UEdGraph* FindExistingEditorGraph(UPCGGraph* Graph)
	{
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		return Graph ? reinterpret_cast<UEdGraph*>(FPCGEditor::GetPCGEditorGraph(Graph)) : nullptr;
#else
		return nullptr;
#endif
	}

	UPCGNode* PCGNodeOfEditorNode(UEdGraphNode* EdNode, UPCGGraph* Graph);

	/**
	 * Auto-connect for the schema path: the core add_node string form has no from_handle/from_pin,
	 * so the edge is made here through the Lua `connect` global, into the spawned node's first
	 * input pin (UPCGNode::GetInputPins, PCGNode.h:159). Failure is reported, never fatal: the node
	 * stays, like the core's own auto-connect warnings (LuaBinding_AddNode.cpp:609-623).
	 */
	bool AutoConnect(sol::state_view Lua, FLuaSessionData& Session, const NSAIPCGNodeSpawn::FSpawnResult& To, const FString& FromHandle, const FString& FromPin, FString& OutError)
	{
		sol::object ConnectObj = Lua["connect"];
		if (!ConnectObj.valid() || ConnectObj.get_type() != sol::type::function)
		{
			OutError = TEXT("connect is not bound in this Lua state");
			return false;
		}
		FName ToPin = TEXT("In");
		if (To.Node)
		{
			const TArray<TObjectPtr<UPCGPin>>& Inputs = To.Node->GetInputPins();
			if (Inputs.Num() > 0 && Inputs[0])
			{
				ToPin = Inputs[0]->Properties.Label;
			}
		}
		sol::protected_function ConnectFn = ConnectObj.as<sol::protected_function>();
		sol::protected_function_result Result = ConnectFn(NeoLuaStr::ToStdString(FromHandle), NeoLuaStr::ToStdString(FromPin),
			NeoLuaStr::ToStdString(To.Handle), NeoLuaStr::ToStdString(ToPin.ToString()));
		if (!Result.valid())
		{
			sol::error Error = Result;
			OutError = FString::Printf(TEXT("connect raised: %s"), UTF8_TO_TCHAR(Error.what()));
			return false;
		}
		sol::object Obj = Result.get<sol::object>();
		const bool bOk = Obj.is<bool>() ? Obj.as<bool>() : (Obj.valid() && !Obj.is<sol::lua_nil_t>());
		if (bOk || (To.Node && To.Node->IsInputPinConnected(ToPin)))
		{
			return true;
		}
		const FString LastTrace = Session.Trace.Num() > 0 ? Session.Trace.Last() : FString();
		OutError = FString::Printf(TEXT("connect %s.%s -> %s.%s failed. %s"), *FromHandle, *FromPin, *To.Handle, *ToPin.ToString(), *LastTrace);
		return false;
	}

	UPCGNode* PCGNodeOfEditorNode(UEdGraphNode* EdNode, UPCGGraph* Graph)
	{
		if (!EdNode)
		{
			return nullptr;
		}
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		if (UPCGEditorGraphNodeBase* Base = Cast<UPCGEditorGraphNodeBase>(EdNode))
		{
			return Base->GetPCGNode();
		}
#endif
		// Pre-5.7: the editor node base class header is private; match by editor position.
		if (Graph)
		{
			for (UPCGNode* Node : Graph->GetNodes())
			{
				if (!Node)
				{
					continue;
				}
#if WITH_EDITOR
				int32 X = 0, Y = 0;
				Node->GetNodePosition(X, Y);
				if (X == EdNode->NodePosX && Y == EdNode->NodePosY)
				{
					return Node;
				}
#endif
			}
		}
		return nullptr;
	}
}

namespace NSAIPCGNodeSpawn
{
	UPCGNode* FindPCGNodeForHandle(FLuaSessionData& Session, UPCGGraph* Graph, const FString& Handle)
	{
		if (Handle.IsEmpty())
		{
			return nullptr;
		}
		if (UEdGraphNode* EdNode = Session.FindNode(Handle))
		{
			if (UPCGNode* Node = PCGNodeOfEditorNode(EdNode, Graph))
			{
				return Node;
			}
		}
		// Native-fallback handles are UPCGNode paths.
		if (UPCGNode* Direct = FindObject<UPCGNode>(nullptr, *Handle))
		{
			return (!Graph || Direct->GetGraph() == Graph) ? Direct : nullptr;
		}
		return nullptr;
	}

	FString RegisterEditorHandles(FLuaSessionData& Session, UPCGGraph* Graph, const UPCGNode* Node)
	{
		UEdGraph* EditorGraph = FindExistingEditorGraph(Graph);
		if (!EditorGraph)
		{
			return FString();
		}
		Session.RegisterGraphNodes(EditorGraph);
		for (UEdGraphNode* EdNode : EditorGraph->Nodes)
		{
			if (EdNode && PCGNodeOfEditorNode(EdNode, Graph) == Node)
			{
				return EdNode->NodeGuid.ToString();
			}
		}
		return FString();
	}

	bool Spawn(sol::state_view Lua, FLuaSessionData& Session, UPCGGraph* Graph, const FSpawnRequest& Request, FSpawnResult& OutResult, FString& OutError)
	{
		if (!Graph)
		{
			OutError = TEXT("graph required");
			return false;
		}

		sol::object AddNodeObj = Lua["add_node"];
		const bool bHasAddNode = AddNodeObj.valid() && AddNodeObj.get_type() == sol::type::function;
		if (bHasAddNode && !Request.AssetPath.IsEmpty() && !Request.Title.IsEmpty())
		{
			const int32 CountBefore = Graph->GetNodes().Num();
			sol::protected_function AddNode = AddNodeObj.as<sol::protected_function>();
			// add_node(path, "Title", x, y): the string form resolves the display title against the
			// editor schema actions (LuaBinding_AddNode.cpp:432-527, SpawnNodeViaSchema for non-Blueprint
			// graphs). The table form is reserved for find_nodes() results carrying _spawner_id or
			// _action_id and refuses a bare {name=} table (LuaBinding_AddNode.cpp:429-432), so
			// auto-connect is done below through `connect` instead of the table form's
			// from_handle/from_pin keys.
			sol::protected_function_result Result = AddNode(NeoLuaStr::ToStdString(Request.AssetPath), NeoLuaStr::ToStdString(Request.Title), Request.X, Request.Y);
			if (!Result.valid())
			{
				sol::error Error = Result;
				OutError = FString::Printf(TEXT("add_node(\"%s\") raised: %s"), *Request.Title, UTF8_TO_TCHAR(Error.what()));
				return false;
			}
			sol::object Obj = Result.get<sol::object>();
			if (!Obj.is<sol::table>())
			{
				const FString LastTrace = Session.Trace.Num() > 0 ? Session.Trace.Last() : FString();
				OutError = FString::Printf(TEXT("add_node(\"%s\") refused the node. %s"), *Request.Title, *LastTrace);
				return false;
			}
			sol::table T = Obj.as<sol::table>();
			OutResult.Handle = NeoLuaStr::ToFString(T.get_or<std::string>("handle", ""));
			OutResult.Title = NeoLuaStr::ToFString(T.get_or<std::string>("name", ""));
			OutResult.Node = FindPCGNodeForHandle(Session, Graph, OutResult.Handle);
			if (!OutResult.Node && Graph->GetNodes().Num() > CountBefore)
			{
				OutResult.Node = Graph->GetNodes().Last();
			}
			if (!OutResult.Node)
			{
				OutError = FString::Printf(TEXT("add_node(\"%s\") spawned editor node %s but no UPCGNode could be mapped to it"), *Request.Title, *OutResult.Handle);
				return false;
			}
			if (Request.SettingsClass && OutResult.Node->GetSettings() && !OutResult.Node->GetSettings()->GetClass()->IsChildOf(Request.SettingsClass))
			{
				OutError = FString::Printf(TEXT("add_node(\"%s\") spawned %s, expected %s; pass the exact schema title"),
					*Request.Title, *OutResult.Node->GetSettings()->GetClass()->GetName(), *Request.SettingsClass->GetName());
				return false;
			}
			OutResult.Settings = OutResult.Node->GetSettings();
			OutResult.Index = IndexOfNode(Graph, OutResult.Node);
			OutResult.bViaSchema = true;
			if (OutResult.Title.IsEmpty())
			{
				OutResult.Title = OutResult.Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
			}
			if (!Request.FromHandle.IsEmpty() && !Request.FromPin.IsEmpty())
			{
				FString ConnectError;
				if (!AutoConnect(Lua, Session, OutResult, Request.FromHandle, Request.FromPin, ConnectError))
				{
					Session.Log(FString::Printf(TEXT("[WARN] add_node(\"%s\") -> auto-connect skipped: %s"), *Request.Title, *ConnectError));
				}
			}
			return true;
		}

		// Native fallback (no add_node global bound: native automation tests, or no asset path).
		if (!Request.SettingsClass || !Request.SettingsClass->IsChildOf(UPCGSettings::StaticClass()) || Request.SettingsClass->HasAnyClassFlags(CLASS_Abstract))
		{
			OutError = bHasAddNode
				? TEXT("an asset path and a display title are required to spawn through add_node")
				: FString::Printf(TEXT("add_node is not bound in this Lua state and no concrete UPCGSettings class was given for \"%s\""), *Request.Title);
			return false;
		}
		UPCGSettings* Settings = nullptr;
		Graph->Modify();
		UPCGNode* Node = Graph->AddNodeOfType(Request.SettingsClass, Settings);
		if (!Node)
		{
			OutError = FString::Printf(TEXT("UPCGGraph::AddNodeOfType(%s) returned null"), *Request.SettingsClass->GetName());
			return false;
		}
#if WITH_EDITOR
		Node->SetNodePosition(FMath::RoundToInt(Request.X), FMath::RoundToInt(Request.Y));
#endif
		OutResult.Node = Node;
		OutResult.Settings = Settings ? Settings : Node->GetSettings();
		OutResult.Handle = Node->GetPathName();
		OutResult.Title = Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
		OutResult.Index = IndexOfNode(Graph, Node);
		OutResult.bViaSchema = false;
		return true;
	}

	bool Connect(sol::state_view Lua, FLuaSessionData& Session, UPCGGraph* Graph, const FSpawnResult& From, const FName& FromPin, const FSpawnResult& To, const FName& ToPin, FString& OutError)
	{
		if (!Graph || !From.Node || !To.Node)
		{
			OutError = TEXT("both nodes must exist before connecting");
			return false;
		}
		if (From.bViaSchema && To.bViaSchema)
		{
			sol::object ConnectObj = Lua["connect"];
			if (ConnectObj.valid() && ConnectObj.get_type() == sol::type::function)
			{
				sol::protected_function ConnectFn = ConnectObj.as<sol::protected_function>();
				sol::protected_function_result Result = ConnectFn(NeoLuaStr::ToStdString(From.Handle), NeoLuaStr::ToStdString(FromPin.ToString()),
					NeoLuaStr::ToStdString(To.Handle), NeoLuaStr::ToStdString(ToPin.ToString()));
				if (!Result.valid())
				{
					sol::error Error = Result;
					OutError = FString::Printf(TEXT("connect raised: %s"), UTF8_TO_TCHAR(Error.what()));
					return false;
				}
				sol::object Obj = Result.get<sol::object>();
				const bool bOk = Obj.is<bool>() ? Obj.as<bool>() : (Obj.valid() && !Obj.is<sol::lua_nil_t>());
				if (bOk || To.Node->IsInputPinConnected(ToPin))
				{
					return true;
				}
				const FString LastTrace = Session.Trace.Num() > 0 ? Session.Trace.Last() : FString();
				OutError = FString::Printf(TEXT("connect %s.%s -> %s.%s failed. %s"), *From.Title, *FromPin.ToString(), *To.Title, *ToPin.ToString(), *LastTrace);
				return false;
			}
		}
		Graph->Modify();
		Graph->AddEdge(From.Node, FromPin, To.Node, ToPin);
		if (!To.Node->IsInputPinConnected(ToPin))
		{
			OutError = FString::Printf(TEXT("UPCGGraph::AddEdge %s.%s -> %s.%s did not connect (check pin labels)"), *From.Title, *FromPin.ToString(), *To.Title, *ToPin.ToString());
			return false;
		}
		return true;
	}
}

#endif // WITH_NSAI_PCG_INTEGRATION
