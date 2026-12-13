// Copyright 2026 Betide Studio. All Rights Reserved.
//
// See MutableGraphAuthoring.h. Engine references (UE 5.8, identical names on 5.7):
//   node lifecycle   CustomizableObjectEditor/Private/MuCOE/CustomizableObjectSchemaActions.cpp:228-246
//                    (AddNode, CreateNewGuid, PostPlacedNewNode, ReconstructNode)
//   root pins        Private/MuCOE/Nodes/CustomizableObjectNodeObject.cpp:32-35 ("Children", "Components", "Modifiers", "Object")
//   group pins       Private/MuCOE/Nodes/CustomizableObjectNodeObjectGroup.cpp:133-141 ("Name", "Objects", "Projectors", "Group")
//   group properties Private/MuCOE/Nodes/CustomizableObjectNodeObjectGroup.h:29-33,79-80 (GroupType, DefaultValue, GroupName)
//   object properties Private/MuCOE/Nodes/CustomizableObjectNodeObject.h:116-117,180-181 (ObjectName, bIsBase)
//   child ctor       Private/MuCOE/Nodes/CustomizableObjectNodeObjectChild.cpp:16-20 (bIsBase = false)
//   group type enum  CustomizableObject/Public/MuCO/CustomizableObjectParameterTypeDefinitions.h:32-38
//   connection rules Private/MuCOE/EdGraphSchema_CustomizableObject.cpp:875-943,1584-1600

#include "MutableGraphAuthoring.h"

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "Misc/Guid.h"
#include "Modules/ModuleManager.h"
#include "MuCO/CustomizableObject.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

namespace NSAIMutableGraph
{
	namespace
	{
		const TCHAR* NodeObjectClassPath = TEXT("/Script/CustomizableObjectEditor.CustomizableObjectNodeObject");
		const TCHAR* NodeObjectChildClassPath = TEXT("/Script/CustomizableObjectEditor.CustomizableObjectNodeObjectChild");
		const TCHAR* NodeObjectGroupClassPath = TEXT("/Script/CustomizableObjectEditor.CustomizableObjectNodeObjectGroup");
		const TCHAR* GraphClassPath = TEXT("/Script/CustomizableObjectEditor.CustomizableObjectGraph");

		const FName ChildrenPinName(TEXT("Children"));
		const FName ObjectOutputPinName(TEXT("Object"));
		const FName GroupObjectsPinName(TEXT("Objects"));
		const FName GroupOutputPinName(TEXT("Group"));

		const FName GroupNameProperty(TEXT("GroupName"));
		const FName GroupTypeProperty(TEXT("GroupType"));
		const FName ObjectNameProperty(TEXT("ObjectName"));
		const FName ParameterNameProperty(TEXT("ParameterName"));
		const FName IsBaseProperty(TEXT("bIsBase"));

		/** Friendly name -> ECustomizableObjectGroupType enumerator name, in enum order. */
		const TArray<TPair<FString, FString>>& GroupTypeTable()
		{
			static const TArray<TPair<FString, FString>> Table = {
				{ TEXT("Toggle"), TEXT("COGT_TOGGLE") },
				{ TEXT("All"), TEXT("COGT_ALL") },
				{ TEXT("One"), TEXT("COGT_ONE") },
				{ TEXT("OneOrNone"), TEXT("COGT_ONE_OR_NONE") },
			};
			return Table;
		}

		UClass* LoadEditorClass(const TCHAR* ClassPath, FString& OutError)
		{
			// The node classes register when the editor module loads; nothing else in the module forces it.
			FModuleManager::Get().LoadModule(TEXT("CustomizableObjectEditor"));
			UClass* Class = FindObject<UClass>(nullptr, ClassPath);
			if (!Class)
			{
				OutError = FString::Printf(TEXT("engine class %s is not registered (CustomizableObjectEditor module missing?)"), ClassPath);
			}
			return Class;
		}

		bool IsOfClass(const UObject* Object, const TCHAR* ClassPath)
		{
			const UClass* Class = FindObject<UClass>(nullptr, ClassPath);
			return Object && Class && Object->GetClass()->IsChildOf(Class);
		}

		FString ReadString(const UObject* Object, const FName& PropertyName)
		{
			if (!Object) return FString();
			const FStrProperty* Property = CastField<FStrProperty>(Object->GetClass()->FindPropertyByName(PropertyName));
			return Property ? Property->GetPropertyValue_InContainer(Object) : FString();
		}

		bool HasProperty(const UObject* Object, const FName& PropertyName)
		{
			return Object && Object->GetClass()->FindPropertyByName(PropertyName) != nullptr;
		}

		bool WriteString(UObject* Object, const FName& PropertyName, const FString& Value, FString& OutError)
		{
			FStrProperty* Property = Object ? CastField<FStrProperty>(Object->GetClass()->FindPropertyByName(PropertyName)) : nullptr;
			if (!Property)
			{
				OutError = FString::Printf(TEXT("%s has no string property %s"), Object ? *Object->GetClass()->GetName() : TEXT("null"), *PropertyName.ToString());
				return false;
			}
			Property->SetPropertyValue_InContainer(Object, Value);
			return true;
		}

		bool ReadBool(const UObject* Object, const FName& PropertyName)
		{
			if (!Object) return false;
			const FBoolProperty* Property = CastField<FBoolProperty>(Object->GetClass()->FindPropertyByName(PropertyName));
			return Property && Property->GetPropertyValue_InContainer(Object);
		}

		/** The UEnum behind an enum-class (FEnumProperty) or TEnumAsByte (FByteProperty) property. */
		const UEnum* EnumOf(const UClass* Class, const FName& PropertyName, FProperty*& OutProperty)
		{
			OutProperty = Class ? Class->FindPropertyByName(PropertyName) : nullptr;
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(OutProperty))
			{
				return EnumProperty->GetEnum();
			}
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(OutProperty))
			{
				return ByteProperty->Enum;
			}
			return nullptr;
		}

		bool ReadEnumValue(const UObject* Object, const FName& PropertyName, int64& OutValue)
		{
			FProperty* Property = nullptr;
			if (!Object || !EnumOf(Object->GetClass(), PropertyName, Property))
			{
				return false;
			}
			if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				OutValue = EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Object));
				return true;
			}
			if (const FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
			{
				OutValue = ByteProperty->GetPropertyValue_InContainer(Object);
				return true;
			}
			return false;
		}

		bool WriteEnumValue(UObject* Object, const FName& PropertyName, int64 Value, FString& OutError)
		{
			FProperty* Property = nullptr;
			if (!Object || !EnumOf(Object->GetClass(), PropertyName, Property))
			{
				OutError = FString::Printf(TEXT("%s has no enum property %s"), Object ? *Object->GetClass()->GetName() : TEXT("null"), *PropertyName.ToString());
				return false;
			}
			if (FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property))
			{
				EnumProperty->GetUnderlyingProperty()->SetIntPropertyValue(EnumProperty->ContainerPtrToValuePtr<void>(Object), Value);
				return true;
			}
			if (FByteProperty* ByteProperty = CastField<FByteProperty>(Property))
			{
				ByteProperty->SetPropertyValue_InContainer(Object, static_cast<uint8>(Value));
				return true;
			}
			OutError = FString::Printf(TEXT("%s is neither an enum nor a byte property"), *PropertyName.ToString());
			return false;
		}

		/** Resolve a friendly or raw group type name to the engine enum value through the property's UEnum. */
		bool ResolveGroupType(const UClass* GroupClass, const FString& TypeName, int64& OutValue, FString& OutEnumName, FString& OutError)
		{
			FProperty* Property = nullptr;
			const UEnum* Enum = EnumOf(GroupClass, GroupTypeProperty, Property);
			if (!Enum)
			{
				OutError = TEXT("CustomizableObjectNodeObjectGroup.GroupType is not an enum property on this engine");
				return false;
			}
			FString EnumName;
			for (const TPair<FString, FString>& Pair : GroupTypeTable())
			{
				if (Pair.Key.Equals(TypeName, ESearchCase::IgnoreCase) || Pair.Value.Equals(TypeName, ESearchCase::IgnoreCase))
				{
					EnumName = Pair.Value;
					break;
				}
			}
			if (EnumName.IsEmpty())
			{
				OutError = FString::Printf(TEXT("unknown group type '%s'; expected one of %s"), *TypeName, *FString::Join(GroupTypeNames(), TEXT(", ")));
				return false;
			}
			const int64 Value = Enum->GetValueByNameString(EnumName);
			if (Value == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("ECustomizableObjectGroupType has no enumerator %s on this engine"), *EnumName);
				return false;
			}
			OutValue = Value;
			OutEnumName = EnumName;
			return true;
		}

		FString GroupTypeFriendlyName(const UObject* GroupNode)
		{
			int64 Value = 0;
			FProperty* Property = nullptr;
			const UEnum* Enum = GroupNode ? EnumOf(GroupNode->GetClass(), GroupTypeProperty, Property) : nullptr;
			if (!Enum || !ReadEnumValue(GroupNode, GroupTypeProperty, Value))
			{
				return FString();
			}
			const FString EnumName = Enum->GetNameStringByValue(Value);
			for (const TPair<FString, FString>& Pair : GroupTypeTable())
			{
				if (Pair.Value == EnumName)
				{
					return Pair.Key;
				}
			}
			return EnumName;
		}

		/** Any node whose reflected group/object/parameter name equals Name (parameter names must be unique across the graph). */
		UEdGraphNode* FindNamedNode(UEdGraph* Graph, const FString& Name)
		{
			if (!Graph || Name.IsEmpty()) return nullptr;
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (!Node) continue;
				if (ReadString(Node, GroupNameProperty) == Name && HasProperty(Node, GroupNameProperty)) return Node;
				if (ReadString(Node, ObjectNameProperty) == Name && HasProperty(Node, ObjectNameProperty)) return Node;
				if (ReadString(Node, ParameterNameProperty) == Name && HasProperty(Node, ParameterNameProperty)) return Node;
			}
			return nullptr;
		}

		/** Mirrors FCustomizableObjectSchemaAction_NewNode::CreateNode minus the template duplication. */
		UEdGraphNode* CreateNode(UEdGraph* Graph, UClass* NodeClass, int32 PosX, int32 PosY)
		{
			Graph->Modify();
			UEdGraphNode* Node = NewObject<UEdGraphNode>(Graph, NodeClass, NAME_None, RF_Transactional);
			Graph->AddNode(Node, /*bUserAction*/ true, /*bSelectNewNode*/ false);
			Node->CreateNewGuid();
			Node->PostPlacedNewNode();
			// Mutable nodes allocate their pins from ReconstructNode (CustomizableObjectNode.h:153-156: AllocateDefaultPins is final
			// and ReconstructNode routes through the remap-pins action). No Mutable node overrides BeginConstruct.
			Node->ReconstructNode();
			Node->NodePosX = PosX;
			Node->NodePosY = PosY;
			return Node;
		}

		bool Connect(UEdGraph* Graph, UEdGraphPin* Output, UEdGraphPin* Input, FString& OutError)
		{
			const UEdGraphSchema* Schema = Graph ? Graph->GetSchema() : nullptr;
			if (!Schema)
			{
				OutError = TEXT("the source graph has no schema");
				return false;
			}
			const FPinConnectionResponse Response = Schema->CanCreateConnection(Output, Input);
			if (Response.Response == CONNECT_RESPONSE_DISALLOW)
			{
				OutError = FString::Printf(TEXT("the schema refused the connection %s -> %s: %s"),
					*Output->PinName.ToString(), *Input->PinName.ToString(), *Response.Message.ToString());
				return false;
			}
			if (!Schema->TryCreateConnection(Output, Input))
			{
				OutError = FString::Printf(TEXT("TryCreateConnection failed for %s -> %s"), *Output->PinName.ToString(), *Input->PinName.ToString());
				return false;
			}
			return true;
		}

		int32 CountNodesOfClass(const UEdGraph* Graph, const TCHAR* ClassPath)
		{
			int32 Count = 0;
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				if (IsOfClass(Node, ClassPath)) ++Count;
			}
			return Count;
		}
	}

	const TArray<FString>& GroupTypeNames()
	{
		static const TArray<FString> Names = []()
		{
			TArray<FString> Out;
			for (const TPair<FString, FString>& Pair : GroupTypeTable()) Out.Add(Pair.Key);
			return Out;
		}();
		return Names;
	}

	UEdGraph* FindSourceGraph(UCustomizableObject* Object, FString& OutError)
	{
		if (!Object)
		{
			OutError = TEXT("Customizable Object required");
			return nullptr;
		}
		// UCustomizableObjectFactory creates the graph as a direct subobject of the object
		// (CustomizableObjectFactory.cpp:58-66) and loading restores it the same way.
		UEdGraph* Found = nullptr;
		UEdGraph* AnyGraph = nullptr;
		ForEachObjectWithOuter(Object, [&Found, &AnyGraph](UObject* Sub)
		{
			if (UEdGraph* Graph = Cast<UEdGraph>(Sub))
			{
				if (!AnyGraph) AnyGraph = Graph;
				if (!Found && IsOfClass(Graph, GraphClassPath)) Found = Graph;
			}
		}, EGetObjectsFlags::None);
		if (!Found) Found = AnyGraph;
		if (!Found)
		{
			OutError = FString::Printf(TEXT("'%s' has no source graph (create it through mutable_new / UCustomizableObjectFactory)"), *Object->GetPathName());
		}
		return Found;
	}

	UEdGraphNode* FindRootNode(UEdGraph* Graph)
	{
		if (!Graph) return nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (IsOfClass(Node, NodeObjectClassPath) && ReadBool(Node, IsBaseProperty))
			{
				return Node;
			}
		}
		return nullptr;
	}

	UEdGraphNode* FindGroupNode(UEdGraph* Graph, const FString& GroupName)
	{
		if (!Graph || GroupName.IsEmpty()) return nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (IsOfClass(Node, NodeObjectGroupClassPath) && ReadString(Node, GroupNameProperty) == GroupName)
			{
				return Node;
			}
		}
		return nullptr;
	}

	UEdGraphNode* FindObjectNode(UEdGraph* Graph, const FString& ObjectName)
	{
		if (!Graph || ObjectName.IsEmpty()) return nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (IsOfClass(Node, NodeObjectClassPath) && ReadString(Node, ObjectNameProperty) == ObjectName)
			{
				return Node;
			}
		}
		return nullptr;
	}

	UEdGraphNode* FindNodeById(UEdGraph* Graph, const FString& Id)
	{
		FGuid Guid;
		if (!Graph || !FGuid::Parse(Id, Guid)) return nullptr;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node && Node->NodeGuid == Guid) return Node;
		}
		return nullptr;
	}

	FNodeSummary Summarize(const UEdGraphNode* Node)
	{
		FNodeSummary Summary;
		if (!Node) return Summary;
		Summary.Id = Node->NodeGuid.ToString();
		Summary.Class = Node->GetClass()->GetName();
		Summary.Title = Node->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
		if (HasProperty(Node, GroupNameProperty)) Summary.Name = ReadString(Node, GroupNameProperty);
		else if (HasProperty(Node, ObjectNameProperty)) Summary.Name = ReadString(Node, ObjectNameProperty);
		else if (HasProperty(Node, ParameterNameProperty)) Summary.Name = ReadString(Node, ParameterNameProperty);
		if (IsOfClass(Node, NodeObjectGroupClassPath)) Summary.GroupType = GroupTypeFriendlyName(Node);
		Summary.bRoot = IsOfClass(Node, NodeObjectClassPath) && ReadBool(Node, IsBaseProperty);
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (!Pin || Pin->bOrphanedPin) continue;
			const FString PinName = Pin->PinName.ToString();
			if (Pin->Direction == EGPD_Input)
			{
				Summary.InputPins.Add(PinName);
			}
			else
			{
				Summary.OutputPins.Add(PinName);
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (!Linked || !Linked->GetOwningNode()) continue;
					FNodeLink Link;
					Link.FromPin = PinName;
					Link.ToNode = Linked->GetOwningNode()->NodeGuid.ToString();
					Link.ToPin = Linked->PinName.ToString();
					Summary.Links.Add(MoveTemp(Link));
				}
			}
		}
		return Summary;
	}

	TArray<FNodeSummary> ListNodes(UCustomizableObject* Object, FString& OutError)
	{
		TArray<FNodeSummary> Out;
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		if (!Graph) return Out;
		for (const UEdGraphNode* Node : Graph->Nodes)
		{
			if (Node) Out.Add(Summarize(Node));
		}
		return Out;
	}

	bool ValidateAddGroup(UCustomizableObject* Object, const FString& GroupName, const FString& TypeName,
		const FString& ParentObjectName, FString& OutError)
	{
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		if (!Graph) return false;
		if (GroupName.IsEmpty())
		{
			OutError = TEXT("group name required");
			return false;
		}
		if (UEdGraphNode* Clash = FindNamedNode(Graph, GroupName))
		{
			OutError = FString::Printf(TEXT("a %s node named '%s' already exists (parameter names must be unique)"), *Clash->GetClass()->GetName(), *GroupName);
			return false;
		}
		UClass* GroupClass = LoadEditorClass(NodeObjectGroupClassPath, OutError);
		if (!GroupClass) return false;
		int64 TypeValue = 0;
		FString EnumName;
		if (!ResolveGroupType(GroupClass, TypeName, TypeValue, EnumName, OutError)) return false;
		UEdGraphNode* Parent = ParentObjectName.IsEmpty() ? FindRootNode(Graph) : FindObjectNode(Graph, ParentObjectName);
		if (!Parent)
		{
			OutError = ParentObjectName.IsEmpty()
				? TEXT("the graph has no base object node")
				: FString::Printf(TEXT("no object node named '%s' to parent the group; use list('nodes')"), *ParentObjectName);
			return false;
		}
		if (!Parent->FindPin(ChildrenPinName, EGPD_Input))
		{
			OutError = FString::Printf(TEXT("object node '%s' has no Children pin"), *Summarize(Parent).Title);
			return false;
		}
		return true;
	}

	UEdGraphNode* AddGroup(UCustomizableObject* Object, const FString& GroupName, const FString& TypeName,
		const FString& ParentObjectName, FString& OutError)
	{
		if (!ValidateAddGroup(Object, GroupName, TypeName, ParentObjectName, OutError)) return nullptr;
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		UClass* GroupClass = LoadEditorClass(NodeObjectGroupClassPath, OutError);
		UEdGraphNode* Parent = ParentObjectName.IsEmpty() ? FindRootNode(Graph) : FindObjectNode(Graph, ParentObjectName);
		int64 TypeValue = 0;
		FString EnumName;
		ResolveGroupType(GroupClass, TypeName, TypeValue, EnumName, OutError);

		const int32 Existing = CountNodesOfClass(Graph, NodeObjectGroupClassPath);
		UEdGraphNode* Node = CreateNode(Graph, GroupClass, Parent->NodePosX - 400, Parent->NodePosY + 200 * Existing);
		Node->Modify();
		if (!WriteString(Node, GroupNameProperty, GroupName, OutError) || !WriteEnumValue(Node, GroupTypeProperty, TypeValue, OutError))
		{
			Graph->RemoveNode(Node);
			return nullptr;
		}
		UEdGraphPin* Output = Node->FindPin(GroupOutputPinName, EGPD_Output);
		UEdGraphPin* Input = Parent->FindPin(ChildrenPinName, EGPD_Input);
		if (!Output)
		{
			OutError = TEXT("the new group node has no 'Group' output pin (engine pin names changed)");
			Graph->RemoveNode(Node);
			return nullptr;
		}
		Parent->Modify();
		if (!Connect(Graph, Output, Input, OutError))
		{
			Graph->RemoveNode(Node);
			return nullptr;
		}
		return Node;
	}

	bool ValidateAddChildObject(UCustomizableObject* Object, const FString& GroupName, const FString& ObjectName, FString& OutError)
	{
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		if (!Graph) return false;
		if (ObjectName.IsEmpty())
		{
			OutError = TEXT("object name required");
			return false;
		}
		if (GroupName.IsEmpty())
		{
			OutError = TEXT("group name required (add a group first)");
			return false;
		}
		if (UEdGraphNode* Clash = FindNamedNode(Graph, ObjectName))
		{
			OutError = FString::Printf(TEXT("a %s node named '%s' already exists (parameter names must be unique)"), *Clash->GetClass()->GetName(), *ObjectName);
			return false;
		}
		UEdGraphNode* Group = FindGroupNode(Graph, GroupName);
		if (!Group)
		{
			OutError = FString::Printf(TEXT("no group node named '%s'; use list('nodes')"), *GroupName);
			return false;
		}
		if (!Group->FindPin(GroupObjectsPinName, EGPD_Input))
		{
			OutError = FString::Printf(TEXT("group node '%s' has no Objects pin"), *GroupName);
			return false;
		}
		return LoadEditorClass(NodeObjectChildClassPath, OutError) != nullptr;
	}

	UEdGraphNode* AddChildObject(UCustomizableObject* Object, const FString& GroupName, const FString& ObjectName, FString& OutError)
	{
		if (!ValidateAddChildObject(Object, GroupName, ObjectName, OutError)) return nullptr;
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		UClass* ChildClass = LoadEditorClass(NodeObjectChildClassPath, OutError);
		UEdGraphNode* Group = FindGroupNode(Graph, GroupName);

		const int32 Existing = CountNodesOfClass(Graph, NodeObjectChildClassPath);
		UEdGraphNode* Node = CreateNode(Graph, ChildClass, Group->NodePosX - 400, Group->NodePosY + 200 * Existing);
		Node->Modify();
		if (!WriteString(Node, ObjectNameProperty, ObjectName, OutError))
		{
			Graph->RemoveNode(Node);
			return nullptr;
		}
		UEdGraphPin* Output = Node->FindPin(ObjectOutputPinName, EGPD_Output);
		UEdGraphPin* Input = Group->FindPin(GroupObjectsPinName, EGPD_Input);
		if (!Output)
		{
			OutError = TEXT("the new child object node has no 'Object' output pin (engine pin names changed)");
			Graph->RemoveNode(Node);
			return nullptr;
		}
		Group->Modify();
		if (!Connect(Graph, Output, Input, OutError))
		{
			Graph->RemoveNode(Node);
			return nullptr;
		}
		return Node;
	}

	UEdGraphNode* FindNodeByIdOrName(UEdGraph* Graph, const FString& IdOrName)
	{
		if (UEdGraphNode* ById = FindNodeById(Graph, IdOrName)) return ById;
		return FindNamedNode(Graph, IdOrName);
	}

	bool ValidateRemoveNode(UCustomizableObject* Object, const FString& IdOrName, FString& OutError)
	{
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		if (!Graph) return false;
		UEdGraphNode* Node = FindNodeByIdOrName(Graph, IdOrName);
		if (!Node)
		{
			OutError = FString::Printf(TEXT("no node with id or name '%s'; use list('nodes')"), *IdOrName);
			return false;
		}
		if (Summarize(Node).bRoot)
		{
			OutError = TEXT("the base object node cannot be removed (the compiler requires it)");
			return false;
		}
		return true;
	}

	bool RemoveNode(UCustomizableObject* Object, const FString& IdOrName, FString& OutError)
	{
		if (!ValidateRemoveNode(Object, IdOrName, OutError)) return false;
		UEdGraph* Graph = FindSourceGraph(Object, OutError);
		UEdGraphNode* Node = FindNodeByIdOrName(Graph, IdOrName);
		Graph->Modify();
		Node->Modify();
		for (UEdGraphPin* Pin : Node->Pins)
		{
			for (UEdGraphPin* Linked : Pin ? Pin->LinkedTo : TArray<UEdGraphPin*>())
			{
				if (Linked && Linked->GetOwningNode()) Linked->GetOwningNode()->Modify();
			}
		}
		// UCustomizableObjectNode::DestroyNode is virtual (CustomizableObjectNode.h:148); it breaks the links and removes the node.
		Node->DestroyNode();
		return true;
	}
}

#endif // WITH_NSAI_MUTABLE_INTEGRATION
