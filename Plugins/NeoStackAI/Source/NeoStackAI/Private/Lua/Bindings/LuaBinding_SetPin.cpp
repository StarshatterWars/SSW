#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaAssetResolver.h"
#include "Modules/ModuleManager.h"
#include "Lua/LuaGraphCapabilityRegistry.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/LuaPinHelper.h"
#include "Lua/LuaStr.h"
#include "Blueprint/BlueprintUtils.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "EdGraphSchema_K2_Actions.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Animation/AnimationAsset.h"
#include "AnimGraphNode_AssetPlayerBase.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// Pin finding, listing and sol-to-string live in NeoLuaPin:: (LuaPinHelper.h).

static double TableGetNum(const sol::table& T, const char* Key, double Default = 0.0)
{
	auto V = T.get<sol::optional<double>>(Key);
	return V.has_value() ? V.value() : Default;
}

using FSetPinReturn = std::tuple<sol::object, sol::object>;

static FSetPinReturn SetPinFailure(sol::this_state S)
{
	return { sol::make_object(S, sol::lua_nil), sol::make_object(S, sol::lua_nil) };
}

static FSetPinReturn SetPinSuccess(sol::this_state S, const FString& RequestedValue,
	const FString& StoredValue, bool bFormatNormalized, const TCHAR* TargetKind = TEXT("pin"))
{
	sol::state_view LuaView(S);
	sol::table Details = LuaView.create_table();
	Details["success"] = true;
	Details["status"] = "updated";
	Details["target"] = TCHAR_TO_UTF8(TargetKind);
	Details["requested_value"] = TCHAR_TO_UTF8(*RequestedValue);
	Details["stored_value"] = TCHAR_TO_UTF8(*StoredValue);
	Details["format_normalized"] = bFormatNormalized;
	return { sol::make_object(S, true), sol::make_object(S, Details) };
}

static FSetPinReturn SetPinLinkedTextSuccess(sol::this_state S, const FString& RequestedValue,
	const FString& StoredValue, const FString& LiteralNodeHandle)
{
	sol::state_view LuaView(S);
	sol::table Details = LuaView.create_table();
	Details["success"] = true;
	Details["status"] = "updated";
	Details["target"] = "linked_text_literal";
	Details["requested_value"] = TCHAR_TO_UTF8(*RequestedValue);
	Details["stored_value"] = TCHAR_TO_UTF8(*StoredValue);
	Details["format_normalized"] = StoredValue != RequestedValue;
	Details["literal_node_handle"] = TCHAR_TO_UTF8(*LiteralNodeHandle);
	return { sol::make_object(S, true), sol::make_object(S, Details) };
}

static bool IsMakeLiteralTextNode(const UEdGraphNode* Node, const UFunction* MakeLiteralFunction)
{
	const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
	return Call && Call->GetTargetFunction() == MakeLiteralFunction;
}

// A const-ref FText input without AutoCreateRefTerm cannot hold a default.
// Materialize the engine's canonical MakeLiteralText node and wire it instead.
// This is the same graph shape UE 5.8 creates when upgrading text defaults in
// UK2Node_FormatText.
static bool SetPin_HandleTextReference(FLuaSessionData& Session, UEdGraphNode* Node,
	UEdGraphPin* Pin, const FString& FHandle, const FString& FPinName,
	const FString& FValue, const UEdGraphSchema* Schema, sol::this_state S,
	FSetPinReturn& OutResult)
{
	if (!Pin || Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Text)
	{
		return false;
	}

	UEdGraph* Graph = Node ? Node->GetGraph() : nullptr;
	const UEdGraphSchema_K2* K2Schema = Cast<UEdGraphSchema_K2>(Schema);
	const bool bIsAutoCreateRefTerm = UEdGraphSchema_K2::IsAutoCreateRefTerm(Pin);
	const bool bRequiresLiteral = !bIsAutoCreateRefTerm
		&& (Pin->bDefaultValueIsIgnored || Pin->PinType.bIsReference);
	if (!bRequiresLiteral)
	{
		return false;
	}

	UFunction* MakeLiteralFunction = UKismetSystemLibrary::StaticClass()->FindFunctionByName(
		GET_MEMBER_NAME_CHECKED(UKismetSystemLibrary, MakeLiteralText));
	if (!Graph || !K2Schema || !MakeLiteralFunction)
	{
		Session.Log(FString::Printf(
			TEXT("[FAIL] set_pin(%s, \"%s\") -> text reference literal support is unavailable"),
			*FHandle, *FPinName));
		OutResult = SetPinFailure(S);
		return true;
	}

	auto FindLiteralPins = [MakeLiteralFunction](UEdGraphNode* Candidate,
		UEdGraphPin*& OutValuePin, UEdGraphPin*& OutReturnPin) -> bool
	{
		if (!IsMakeLiteralTextNode(Candidate, MakeLiteralFunction))
		{
			return false;
		}
		OutValuePin = Candidate->FindPin(TEXT("Value"), EGPD_Input);
		OutReturnPin = Candidate->FindPin(UEdGraphSchema_K2::PN_ReturnValue, EGPD_Output);
		return OutValuePin && OutReturnPin;
	};

	// Idempotently update an exclusive literal previously wired to this pin.
	if (Pin->LinkedTo.Num() > 0)
	{
		if (Pin->LinkedTo.Num() != 1)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> text reference pin has %d existing links; disconnect it before assigning a literal"),
				*FHandle, *FPinName, Pin->LinkedTo.Num()));
			OutResult = SetPinFailure(S);
			return true;
		}

		UEdGraphPin* LinkedPin = Pin->LinkedTo[0];
		UEdGraphNode* LiteralNode = LinkedPin ? LinkedPin->GetOwningNode() : nullptr;
		UEdGraphPin* LiteralValuePin = nullptr;
		UEdGraphPin* LiteralReturnPin = nullptr;
		if (!FindLiteralPins(LiteralNode, LiteralValuePin, LiteralReturnPin)
			|| LinkedPin != LiteralReturnPin
			|| !LiteralValuePin->LinkedTo.IsEmpty()
			|| LiteralReturnPin->LinkedTo.Num() != 1
			|| !LiteralReturnPin->LinkedTo.Contains(Pin))
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> pin is already wired to a non-exclusive source; disconnect it before assigning a literal"),
				*FHandle, *FPinName));
			OutResult = SetPinFailure(S);
			return true;
		}

		const FString LiteralHandle = LiteralNode->NodeGuid.ToString();
		const FString StoredBefore = LiteralValuePin->GetDefaultAsString();
		if (LiteralValuePin->DefaultTextValue.ToString() == FValue)
		{
			Session.Nodes.Add(LiteralHandle, LiteralNode);
			OutResult = SetPinLinkedTextSuccess(S, FValue, StoredBefore, LiteralHandle);
			return true;
		}

		const FText TextBefore = LiteralValuePin->DefaultTextValue;
		const bool bPackageWasDirty = Graph->GetOutermost()->IsDirty();
		UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
		const EBlueprintStatus BlueprintStatusBefore =
			Blueprint ? Blueprint->Status.GetValue() : BS_Unknown;
		LiteralValuePin->Modify();
		K2Schema->TrySetDefaultText(*LiteralValuePin, FText::FromString(FValue));
		if (LiteralValuePin->DefaultTextValue.ToString() != FValue
			|| !LiteralReturnPin->LinkedTo.Contains(Pin)
			|| !Pin->LinkedTo.Contains(LiteralReturnPin))
		{
			LiteralValuePin->Modify();
			K2Schema->TrySetDefaultText(*LiteralValuePin, TextBefore, false);
			const bool bRestored = LiteralValuePin->DefaultTextValue.IdenticalTo(TextBefore)
				&& LiteralReturnPin->LinkedTo.Contains(Pin)
				&& Pin->LinkedTo.Contains(LiteralReturnPin);
			if (Blueprint)
			{
				Blueprint->Status = BlueprintStatusBefore;
			}
			if (!bPackageWasDirty)
			{
				Graph->GetOutermost()->SetDirtyFlag(false);
			}
			if (bRestored)
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] set_pin(%s, \"%s\") -> linked text literal readback mismatch; previous value restored"),
					*FHandle, *FPinName));
			}
			else
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] set_pin(%s, \"%s\") -> linked text literal readback mismatch and rollback verification failed"),
					*FHandle, *FPinName));
			}
			OutResult = SetPinFailure(S);
			return true;
		}

		const FString StoredAfter = LiteralValuePin->GetDefaultAsString();
		Session.MarkGraphDirty(Graph);
		Session.Nodes.Add(LiteralHandle, LiteralNode);
		Session.Log(FString::Printf(
			TEXT("[OK] set_pin(%s, \"%s\") -> updated linked Make Literal Text \"%s\""),
			*FHandle, *FPinName, *LiteralHandle));
		OutResult = SetPinLinkedTextSuccess(S, FValue, StoredAfter, LiteralHandle);
		return true;
	}

	const bool bPackageWasDirty = Graph->GetOutermost()->IsDirty();
	UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
	const EBlueprintStatus BlueprintStatusBefore =
		Blueprint ? Blueprint->Status.GetValue() : BS_Unknown;
	const FVector2D SpawnLocation(Node->NodePosX - 300, Node->NodePosY + 80);
	UK2Node_CallFunction* LiteralNode =
		FEdGraphSchemaAction_K2NewNode::SpawnNode<UK2Node_CallFunction>(
			Graph,
			SpawnLocation,
			EK2NewNodeFlags::None,
			[MakeLiteralFunction](UK2Node_CallFunction* NewInstance)
			{
				NewInstance->SetFromFunction(MakeLiteralFunction);
			});

	auto RollbackLiteral = [&]() -> bool
	{
		bool bRemoved = true;
		if (LiteralNode)
		{
			const FString LiteralHandle = LiteralNode->NodeGuid.ToString();
			Session.Nodes.Remove(LiteralHandle);
			UEdGraphNode* NodeToRemove = LiteralNode;
			bRemoved = NeoBlueprint::DeleteNode(NodeToRemove)
				&& !Graph->Nodes.Contains(NodeToRemove);
			LiteralNode = nullptr;
		}
		if (bRemoved)
		{
			if (Blueprint)
			{
				Blueprint->Status = BlueprintStatusBefore;
			}
			if (!bPackageWasDirty)
			{
				Graph->GetOutermost()->SetDirtyFlag(false);
			}
		}
		return bRemoved;
	};

	UEdGraphPin* LiteralValuePin = nullptr;
	UEdGraphPin* LiteralReturnPin = nullptr;
	if (!LiteralNode
		|| !FindLiteralPins(LiteralNode, LiteralValuePin, LiteralReturnPin))
	{
		const bool bRolledBack = RollbackLiteral();
		if (bRolledBack)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> failed to materialize Make Literal Text"),
				*FHandle, *FPinName));
		}
		else
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> failed to materialize Make Literal Text and temporary-node rollback failed"),
				*FHandle, *FPinName));
		}
		OutResult = SetPinFailure(S);
		return true;
	}

	LiteralValuePin->Modify();
	K2Schema->TrySetDefaultText(*LiteralValuePin, FText::FromString(FValue));
	if (LiteralValuePin->DefaultTextValue.ToString() != FValue)
	{
		const bool bRolledBack = RollbackLiteral();
		if (bRolledBack)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> Make Literal Text value readback mismatch"),
				*FHandle, *FPinName));
		}
		else
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> Make Literal Text value mismatch and temporary-node rollback failed"),
				*FHandle, *FPinName));
		}
		OutResult = SetPinFailure(S);
		return true;
	}

	if (!K2Schema->TryCreateConnection(LiteralReturnPin, Pin)
		|| !LiteralReturnPin->LinkedTo.Contains(Pin)
		|| !Pin->LinkedTo.Contains(LiteralReturnPin))
	{
		const bool bRolledBack = RollbackLiteral();
		if (bRolledBack)
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> Make Literal Text connection failed; temporary node removed"),
				*FHandle, *FPinName));
		}
		else
		{
			Session.Log(FString::Printf(
				TEXT("[FAIL] set_pin(%s, \"%s\") -> Make Literal Text connection failed and temporary-node rollback failed"),
				*FHandle, *FPinName));
		}
		OutResult = SetPinFailure(S);
		return true;
	}

	const FString LiteralHandle = LiteralNode->NodeGuid.ToString();
	const FString StoredAfter = LiteralValuePin->GetDefaultAsString();
	Session.Nodes.Add(LiteralHandle, LiteralNode);
	Session.MarkGraphDirty(Graph);
	Session.Log(FString::Printf(
		TEXT("[OK] set_pin(%s, \"%s\") -> linked Make Literal Text \"%s\""),
		*FHandle, *FPinName, *LiteralHandle));
	OutResult = SetPinLinkedTextSuccess(S, FValue, StoredAfter, LiteralHandle);
	return true;
}

// Find the "inner instanced object" on a graph node — the UObject that holds the node's
// configurable parameters (e.g., USoundNode on SoundCueGraphNode, UBTNode on BehaviorTreeGraphNode,
// UMaterialExpression on MaterialGraphNode). Uses UE's Instanced UPROPERTY pattern.
// Returns nullptr if the node stores properties directly on itself (Blueprint K2, Niagara, AnimGraph).
static UObject* FindNodeInnerObject(UEdGraphNode* Node)
{
	if (!Node) return nullptr;

	// Well-known property names (fast path, avoids full class iteration)
	static const FName KnownNames[] = {
		TEXT("SoundNode"),          // SoundCueGraphNode
		TEXT("NodeInstance"),       // UAIGraphNode (BehaviorTree, EQS)
		TEXT("MaterialExpression"), // MaterialGraphNode
	};

	for (const FName& PropName : KnownNames)
	{
		FObjectProperty* ObjProp = CastField<FObjectProperty>(Node->GetClass()->FindPropertyByName(PropName));
		if (ObjProp)
		{
			UObject* Inner = ObjProp->GetObjectPropertyValue_InContainer(Node);
			if (Inner) return Inner;
		}
	}

	// Generic fallback: scan for any Instanced UObject* property
	for (TFieldIterator<FObjectProperty> It(Node->GetClass()); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_InstancedReference) && !It->HasAnyPropertyFlags(CPF_Transient))
		{
			UObject* Inner = It->GetObjectPropertyValue_InContainer(Node);
			if (Inner && !Inner->IsA<UEdGraph>())
			{
				return Inner;
			}
		}
	}

	return nullptr;
}

// Try to set a property on a graph node's inner object. Returns true if handled (success or error logged).
static bool SetPin_HandleInnerObject(FLuaSessionData& Session, UEdGraphNode* Node, const FString& FHandle,
	const FString& FPinName, const FString& FValue, sol::this_state S, sol::object& OutResult)
{
	UObject* Inner = FindNodeInnerObject(Node);
	if (!Inner) return false;

	FProperty* Prop = NeoLuaProperty::FindPropertyByName(Inner->GetClass(), FPinName);

	if (Prop)
	{
		Inner->Modify();
		FString Error;
		NeoLuaProperty::FPropertyValueInput Input;
		Input.StringValue = FValue;
		Input.bIsString = true;
		if (NeoLuaProperty::SetPropertyValue(Prop, Prop->ContainerPtrToValuePtr<void>(Inner), Inner, Input, Error))
		{
			FPropertyChangedEvent Evt(Prop);
			Inner->PostEditChangeProperty(Evt);
			Session.Log(FString::Printf(TEXT("[OK] set_pin(%s, \"%s\") = \"%s\" (%s property)"),
				*FHandle, *FPinName, *FValue, *Inner->GetClass()->GetName()));
			OutResult = sol::make_object(S, true);
			return true;
		}

		Session.Log(FString::Printf(TEXT("[FAIL] set_pin(%s, \"%s\") -> %s"),
			*FHandle, *FPinName, *Error));
		OutResult = sol::object(sol::lua_nil);
		return true;
	}

	// Property not found on inner object — list available ones
	FString PropList;
	for (TFieldIterator<FProperty> It(Inner->GetClass()); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Edit))
		{
			if (PropList.Len() > 0) PropList += TEXT(", ");
			PropList += It->GetName();
		}
	}
	Session.Log(FString::Printf(TEXT("[FAIL] set_pin -> property \"%s\" not found on %s. Available: %s"),
		*FPinName, *Inner->GetClass()->GetName(), *PropList));
	OutResult = sol::object(sol::lua_nil);
	return true;
}

// Try to get a property from a graph node's inner object. Returns true if handled.
static bool GetPin_HandleInnerObject(FLuaSessionData& Session, UEdGraphNode* Node,
	const FString& FPinName, sol::this_state S, sol::object& OutResult)
{
	UObject* Inner = FindNodeInnerObject(Node);
	if (!Inner) return false;

	FProperty* Prop = Inner->GetClass()->FindPropertyByName(FName(*FPinName));
	if (!Prop)
	{
		for (TFieldIterator<FProperty> It(Inner->GetClass()); It; ++It)
		{
			if (It->GetName().Equals(FPinName, ESearchCase::IgnoreCase)
				|| It->GetAuthoredName().Equals(FPinName, ESearchCase::IgnoreCase))
			{
				Prop = *It;
				break;
			}
		}
	}

	if (Prop)
	{
		FString Value;
		const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Inner);
		Prop->ExportTextItem_Direct(Value, ValuePtr, nullptr, Inner, PPF_None);
		OutResult = sol::make_object(S, std::string(TCHAR_TO_UTF8(*Value)));
		return true;
	}

	return false; // not handled — let caller show normal pin error
}

// AnimGraph asset players keep hidden asset selectors (Sequence, BlendSpace,
// PoseAsset, etc.) inside their runtime Node struct. They also own an Instanced
// Binding UObject, so the generic inner-object fallback can otherwise select
// that unrelated binding first. Match the editor's asset-drop/update path:
// identify a real animation-asset property on the runtime struct, then let
// UAnimationGraphSchema update and reconstruct the node.
static FObjectPropertyBase* FindAnimAssetPlayerProperty(
	UAnimGraphNode_AssetPlayerBase* AssetPlayer,
	const FString& PropertyName)
{
	UScriptStruct* RuntimeNodeType = AssetPlayer ? AssetPlayer->GetFNodeType() : nullptr;
	FProperty* RuntimeProperty = RuntimeNodeType
		? NeoLuaProperty::FindPropertyByName(RuntimeNodeType, PropertyName)
		: nullptr;
	FObjectPropertyBase* AssetProperty = CastField<FObjectPropertyBase>(RuntimeProperty);
	if (!AssetProperty
		|| !AssetProperty->PropertyClass
		|| !AssetProperty->PropertyClass->IsChildOf(UAnimationAsset::StaticClass()))
	{
		return nullptr;
	}
	return AssetProperty;
}

static bool SetPin_HandleAnimAssetPlayer(
	FLuaSessionData& Session,
	UEdGraphNode* Node,
	const FString& FHandle,
	const FString& FPinName,
	const FString& FValue,
	sol::this_state S,
	FSetPinReturn& OutResult)
{
	UAnimGraphNode_AssetPlayerBase* AssetPlayer = Cast<UAnimGraphNode_AssetPlayerBase>(Node);
	if (!AssetPlayer)
	{
		return false;
	}

	if (!FindAnimAssetPlayerProperty(AssetPlayer, FPinName))
	{
		return false;
	}

	UAnimationAsset* RequestedAsset = NeoLuaAsset::ResolveWithRegistry<UAnimationAsset>(FValue);
	if (!RequestedAsset)
	{
		Session.Log(FString::Printf(
			TEXT("[FAIL] set_pin(%s, \"%s\") -> animation asset \"%s\" not found"),
			*FHandle, *FPinName, *FValue));
		OutResult = SetPinFailure(S);
		return true;
	}

	if (AssetPlayer->SupportsAssetClass(RequestedAsset->GetClass())
		== EAnimAssetHandlerType::NotSupported)
	{
		Session.Log(FString::Printf(
			TEXT("[FAIL] set_pin(%s, \"%s\") -> %s does not support asset class %s"),
			*FHandle,
			*FPinName,
			*AssetPlayer->GetClass()->GetName(),
			*RequestedAsset->GetClass()->GetName()));
		OutResult = SetPinFailure(S);
		return true;
	}

	const FString StoredPath = RequestedAsset->GetPathName();
	if (AssetPlayer->GetAnimationAsset() != RequestedAsset)
	{
		// UAnimationGraphSchema::UpdateNodeWithAsset is not exported from the
		// AnimGraph module. Mirror its UE 5.8 implementation exactly using the
		// exported virtual/editor operations.
		const FScopedTransaction Transaction(NSLOCTEXT(
			"NeoStackAI",
			"UpdateAnimGraphNodeWithAsset",
			"NeoStack: Update Animation Graph Node With Asset"));
		AssetPlayer->Modify();
		AssetPlayer->SetAnimationAsset(RequestedAsset);
		if (const UEdGraphSchema* GraphSchema = AssetPlayer->GetSchema())
		{
			GraphSchema->ForceVisualizationCacheClear();
		}
		AssetPlayer->ReconstructNode();
	}

	if (AssetPlayer->GetAnimationAsset() != RequestedAsset)
	{
		Session.Log(FString::Printf(
			TEXT("[FAIL] set_pin(%s, \"%s\") -> engine asset-player update did not persist \"%s\""),
			*FHandle, *FPinName, *StoredPath));
		OutResult = SetPinFailure(S);
		return true;
	}

	Session.MarkGraphDirty(AssetPlayer->GetGraph());
	Session.Log(FString::Printf(
		TEXT("[OK] set_pin(%s, \"%s\") = \"%s\" (animation asset via UAnimationGraphSchema)"),
		*FHandle, *FPinName, *StoredPath));
	OutResult = SetPinSuccess(
		S,
		FValue,
		StoredPath,
		StoredPath != FValue,
		TEXT("anim_asset_player"));
	return true;
}

static bool GetPin_HandleAnimAssetPlayer(
	UEdGraphNode* Node,
	const FString& FPinName,
	sol::this_state S,
	sol::object& OutResult)
{
	UAnimGraphNode_AssetPlayerBase* AssetPlayer = Cast<UAnimGraphNode_AssetPlayerBase>(Node);
	if (!AssetPlayer || !FindAnimAssetPlayerProperty(AssetPlayer, FPinName))
	{
		return false;
	}

	const UAnimationAsset* StoredAsset = AssetPlayer->GetAnimationAsset();
	const FString StoredPath = StoredAsset ? StoredAsset->GetPathName() : TEXT("None");
	OutResult = sol::make_object(
		S,
		std::string(TCHAR_TO_UTF8(*StoredPath)));
	return true;
}

// Check if a node lives in a material graph (uses UMaterialGraphSchema).
// Uses class name check to avoid adding a MaterialGraphSchema.h include.
static bool IsMaterialGraphPin(UEdGraphPin* Pin)
{
	if (!Pin) return false;
	UEdGraphNode* Node = Pin->GetOwningNode();
	if (!Node) return false;
	UEdGraph* Graph = Node->GetGraph();
	if (!Graph) return false;
	const UEdGraphSchema* Schema = Graph->GetSchema();
	return Schema && Schema->GetClass()->GetName() == TEXT("MaterialGraphSchema");
}

// Convert a Lua table to the value string format expected by UMaterialExpression::PinDefaultValueChanged.
// Material pins use custom PinCategories (PC_Mask, PC_Required, etc.) — not PC_Struct —
// so the generic TableToStructPinValue doesn't apply. The engine format depends on PinSubCategory:
//   "rgb"     → 3 comma-separated numbers (HideAlphaChannel FLinearColor, FVector, or 3 scalars)
//   "rgba"    → InitFromString "(R=%g,G=%g,B=%g,A=%g)" (FLinearColor without HideAlphaChannel)
//   "vector4" → 4 comma-separated numbers (FVector4)
//   "rg"      → InitFromString "(X=%g,Y=%g)" (FVector2D or 2 scalars)
static FString TableToMaterialPinValue(const sol::object& Value, UEdGraphPin* Pin)
{
	if (!Value.is<sol::table>() || !Pin) return FString();
	if (!IsMaterialGraphPin(Pin)) return FString();

	sol::table T = Value.as<sol::table>();
	FName SubCat = Pin->PinType.PinSubCategory;

	// Color tables: {r=, g=, b=, [a=]}
	auto HasR = T.get<sol::optional<double>>("r");
	if (HasR.has_value())
	{
		double R = TableGetNum(T, "r");
		double G = TableGetNum(T, "g");
		double B = TableGetNum(T, "b");

		if (SubCat == FName(TEXT("rgb")))
		{
			return FString::Printf(TEXT("%g,%g,%g"), R, G, B);
		}
		if (SubCat == FName(TEXT("rgba")))
		{
			double A = TableGetNum(T, "a", 1.0);
			return FString::Printf(TEXT("(R=%g,G=%g,B=%g,A=%g)"), R, G, B, A);
		}
		if (SubCat == FName(TEXT("vector4")))
		{
			double A = TableGetNum(T, "a", 0.0);
			return FString::Printf(TEXT("%g,%g,%g,%g"), R, G, B, A);
		}
		// Fallback for color tables on unknown subcategory: 3-comma format (safest default)
		return FString::Printf(TEXT("%g,%g,%g"), R, G, B);
	}

	// Vector tables: {x=, y=, z=, [w=]}
	auto HasX = T.get<sol::optional<double>>("x");
	if (HasX.has_value())
	{
		double X = TableGetNum(T, "x");
		double Y = TableGetNum(T, "y");
		double Z = TableGetNum(T, "z");

		if (SubCat == FName(TEXT("rgb")))
		{
			return FString::Printf(TEXT("%g,%g,%g"), X, Y, Z);
		}
		if (SubCat == FName(TEXT("vector4")))
		{
			double W = TableGetNum(T, "w", 0.0);
			return FString::Printf(TEXT("%g,%g,%g,%g"), X, Y, Z, W);
		}
		if (SubCat == FName(TEXT("rg")))
		{
			return FString::Printf(TEXT("(X=%g,Y=%g)"), X, Y);
		}
		// Fallback: 3-comma format
		return FString::Printf(TEXT("%g,%g,%g"), X, Y, Z);
	}

	return FString();
}

// Convert a Lua table to the UE string format for a struct pin, based on the pin's struct type.
// Returns empty string if the pin is not a recognized struct type or value is not a table.
static FString TableToStructPinValue(const sol::object& Value, UEdGraphPin* Pin)
{
	if (!Value.is<sol::table>() || !Pin) return FString();

	// Must be a struct pin
	if (Pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Struct) return FString();

	UScriptStruct* StructType = Cast<UScriptStruct>(Pin->PinType.PinSubCategoryObject.Get());
	if (!StructType) return FString();

	sol::table T = Value.as<sol::table>();
	FName StructName = StructType->GetFName();

	// FVector / FVector3d / FVector3f — comma-separated "x,y,z"
	// ParseVector primary path expects this format; also accepted by FVector::InitFromString fallback
	if (StructName == NAME_Vector || StructName == TEXT("Vector3d") || StructName == TEXT("Vector3f"))
	{
		return FString::Printf(TEXT("%g,%g,%g"),
			TableGetNum(T, "x"), TableGetNum(T, "y"), TableGetNum(T, "z"));
	}

	// FRotator — comma-separated "pitch,yaw,roll"
	// IsStringValidRotator delegates to IsStringValidVector -> ParseVector which expects comma-separated.
	// ParseRotator maps (X,Y,Z) -> (Pitch,Yaw,Roll). Named "P= Y= R=" format does NOT pass
	// IsStringValidVector validation (it falls back to FVector3d::InitFromString which expects X=/Y=/Z=).
	if (StructName == NAME_Rotator)
	{
		return FString::Printf(TEXT("%g,%g,%g"),
			TableGetNum(T, "pitch"), TableGetNum(T, "yaw"), TableGetNum(T, "roll"));
	}

	// FLinearColor — "(R=%g,G=%g,B=%g,A=%g)"
	if (StructName == NAME_LinearColor)
	{
		return FString::Printf(TEXT("(R=%g,G=%g,B=%g,A=%g)"),
			TableGetNum(T, "r"), TableGetNum(T, "g"), TableGetNum(T, "b"), TableGetNum(T, "a", 1.0));
	}

	// FTransform — combine translation, rotation, scale
	if (StructName == NAME_Transform)
	{
		// Translation
		double TX = 0, TY = 0, TZ = 0;
		auto TransSub = T.get<sol::optional<sol::table>>("translation");
		if (TransSub.has_value())
		{
			TX = TableGetNum(TransSub.value(), "x");
			TY = TableGetNum(TransSub.value(), "y");
			TZ = TableGetNum(TransSub.value(), "z");
		}

		// Rotation (as Euler pitch/yaw/roll)
		double RP = 0, RY = 0, RR = 0;
		auto RotSub = T.get<sol::optional<sol::table>>("rotation");
		if (RotSub.has_value())
		{
			RP = TableGetNum(RotSub.value(), "pitch");
			RY = TableGetNum(RotSub.value(), "yaw");
			RR = TableGetNum(RotSub.value(), "roll");
		}

		// Scale (default 1,1,1)
		double SX = 1, SY = 1, SZ = 1;
		auto ScaleSub = T.get<sol::optional<sol::table>>("scale");
		if (ScaleSub.has_value())
		{
			SX = TableGetNum(ScaleSub.value(), "x", 1.0);
			SY = TableGetNum(ScaleSub.value(), "y", 1.0);
			SZ = TableGetNum(ScaleSub.value(), "z", 1.0);
		}

		// FTransform::InitFromString expects "%f,%f,%f|%f,%f,%f|%f,%f,%f" (translation|rotation|scale)
		// Rotation component parsed by ParseRotator: comma-separated maps (X,Y,Z)->(Pitch,Yaw,Roll)
		return FString::Printf(TEXT("%g,%g,%g|%g,%g,%g|%g,%g,%g"),
			TX, TY, TZ, RP, RY, RR, SX, SY, SZ);
	}

	// FVector2D — "X=%g Y=%g"
	if (StructName == TEXT("Vector2D"))
	{
		return FString::Printf(TEXT("(X=%g,Y=%g)"),
			TableGetNum(T, "x"), TableGetNum(T, "y"));
	}

	return FString();
}

// Extension-owned graphs (e.g. ControlRig/RigVM) expose their own pin default-value
// path through the graph capability registry. Returns true when the bridge handled the
// call (success or failure), false when this graph has no owner or no pin bridge.
template <typename... ArgTypes>
static bool SetPin_InvokeGraphBridge(FLuaSessionData& Session, UEdGraph* Graph,
	const FString FLuaGraphCapabilityBridges::* BridgeMember, const TCHAR* OperationName,
	sol::this_state S, sol::object& OutResult, ArgTypes&&... Args)
{
	const FLuaGraphCapability* Capability = FLuaGraphCapabilityRegistry::Get().FindOwner(Graph);
	if (!Capability) return false;

	const FString& FunctionName = Capability->Bridges.*BridgeMember;
	if (FunctionName.IsEmpty()) return false;

	sol::state_view LuaView(S);
	sol::protected_function Function = LuaView[TCHAR_TO_UTF8(*FunctionName)];
	if (!Function.valid())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s on %s graph -> bridge \"%s\" is not available"),
			OperationName, *Capability->Name, *FunctionName));
		OutResult = sol::object(sol::lua_nil);
		return true;
	}

	sol::protected_function_result Result = Function(Forward<ArgTypes>(Args)...);
	if (!Result.valid())
	{
		sol::error Error = Result;
		Session.Log(FString::Printf(TEXT("[FAIL] %s on %s graph -> %s"),
			OperationName, *Capability->Name, UTF8_TO_TCHAR(Error.what())));
		OutResult = sol::object(sol::lua_nil);
		return true;
	}

	OutResult = Result.get<sol::object>();
	return true;
}

static TArray<FLuaFunctionDoc> SetPinDocs = {
	{
		TEXT("set_pin(handle, pin_name, value)"),
		TEXT("Set the default value of a pin on a node. Pin name is case-insensitive. Struct pins accept tables: {x,y,z} for Vector/Rotator, {r,g,b,a} for LinearColor, {translation={},rotation={},scale={}} for Transform."),
		TEXT("true, details on success; nil, nil on failure. details includes requested_value, stored_value, and format_normalized")
	},
	{
		TEXT("get_pin(handle, pin_name)"),
		TEXT("Get the default value of a pin on a node. Pin name is case-insensitive."),
		TEXT("string value or nil")
	},
	{
		TEXT("reset_pin(handle, pin_name)"),
		TEXT("Reset a pin's default value back to its autogenerated default. Pin name is case-insensitive."),
		TEXT("true on success, nil on failure")
	}
};

REGISTER_LUA_BINDING(SetPin, SetPinDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("set_pin", [&Session](const std::string& Handle, const std::string& PinName,
		sol::object Value, sol::this_state S) -> FSetPinReturn
	{
		FString FHandle = NeoLuaStr::ToFString(Handle);
		FString FPinName = NeoLuaStr::ToFString(PinName);

		UEdGraphNode* Node = Session.FindNode(FHandle);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_pin -> node \"%s\" not found. Call read_graph() or add_node() first."), *FHandle));
			return SetPinFailure(S);
		}

		// Extension-owned graphs (ControlRig/RigVM and friends) take string pin values only.
		{
			FString FBridgeValue = NeoLuaPin::SolToString(Value);
			sol::object BridgeResult;
			if (SetPin_InvokeGraphBridge(Session, Node->GetGraph(),
				&FLuaGraphCapabilityBridges::SetPinFunctionName, TEXT("set_pin"), S, BridgeResult,
				TCHAR_TO_UTF8(*FHandle), TCHAR_TO_UTF8(*FPinName), TCHAR_TO_UTF8(*FBridgeValue)))
			{
				if (BridgeResult.is<bool>() && BridgeResult.as<bool>())
				{
					Session.MarkGraphDirty(Node->GetGraph());
					return SetPinSuccess(S, FBridgeValue, FBridgeValue, false, TEXT("rigvm_pin"));
				}
				return SetPinFailure(S);
			}
		}

		UEdGraphPin* Pin = NeoLuaPin::Find(Node, FPinName);
		if (!Pin)
		{
			// AnimGraph asset-player properties are hidden struct members, not
			// normal graph pins. Route these through the same engine schema path
			// used when an animation asset is dropped onto an existing player.
			{
				FString FValue = NeoLuaPin::SolToString(Value);
				FSetPinReturn AnimAssetResult = SetPinFailure(S);
				if (SetPin_HandleAnimAssetPlayer(
					Session,
					Node,
					FHandle,
					FPinName,
					FValue,
					S,
					AnimAssetResult))
				{
					return AnimAssetResult;
				}
			}

			// Generic inner object fallback: many graph node types (SoundCue, BehaviorTree, Material, etc.)
			// store parameters as UPROPERTYs on an inner instanced object, not as pin defaults.
			{
				FString FValue = NeoLuaPin::SolToString(Value);
				sol::object InnerResult;
				if (SetPin_HandleInnerObject(Session, Node, FHandle, FPinName, FValue, S, InnerResult))
				{
					if (InnerResult.is<bool>() && InnerResult.as<bool>())
					{
						Session.MarkGraphDirty(Node->GetGraph());
						return SetPinSuccess(S, FValue, FValue, false, TEXT("inner_object_property"));
					}
					return SetPinFailure(S);
				}
			}

			Session.Log(FString::Printf(TEXT("[FAIL] set_pin -> pin \"%s\" not found on node. Available: %s"),
				*FPinName, *NeoLuaPin::ListAvailable(Node)));
			return SetPinFailure(S);
		}

		// Try material pin table conversion first (material pins don't use PC_Struct)
		FString FValue = TableToMaterialPinValue(Value, Pin);
		// Try struct table conversion (Vector, Rotator, Transform, LinearColor, Vector2D)
		if (FValue.IsEmpty())
		{
			FValue = TableToStructPinValue(Value, Pin);
		}
		if (FValue.IsEmpty())
		{
			FValue = NeoLuaPin::SolToString(Value);
		}

		if (Pin->Direction != EGPD_Input)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_pin -> pin \"%s\" is an output pin, can only set default values on input pins"), *FPinName));
			return SetPinFailure(S);
		}

		if (Pin->PinType.IsContainer())
		{
			FString ContainerKind = Pin->PinType.IsArray() ? TEXT("array") : (Pin->PinType.IsSet() ? TEXT("set") : TEXT("map"));
			Session.Log(FString::Printf(TEXT("[FAIL] set_pin -> pin \"%s\" is a %s pin. Container pins cannot have string default values — wire a Make%s node instead."),
				*FPinName, *ContainerKind, *ContainerKind));
			return SetPinFailure(S);
		}

		UEdGraph* Graph = Node->GetGraph();
		if (!Graph)
		{
			Session.Log(TEXT("[FAIL] set_pin -> node has no owning graph"));
			return SetPinFailure(S);
		}
		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (!Schema)
		{
			Session.Log(TEXT("[FAIL] set_pin -> could not get graph schema"));
			return SetPinFailure(S);
		}

		FSetPinReturn TextReferenceResult = SetPinFailure(S);
		if (SetPin_HandleTextReference(Session, Node, Pin, FHandle, FPinName,
			FValue, Schema, S, TextReferenceResult))
		{
			return TextReferenceResult;
		}

		// Pre-validate using schema to get specific error messages.
		// Skip for object/class/interface/text pins — TrySetDefaultValue internally resolves
		// string paths to DefaultObject via GetPinDefaultValuesFromString, but IsPinDefaultValid
		// rejects raw path strings for those categories (it expects resolved values).
		{
			const FName& Cat = Pin->PinType.PinCategory;
			bool bSkipPreValidation = (Cat == UEdGraphSchema_K2::PC_Object
				|| Cat == UEdGraphSchema_K2::PC_Class
				|| Cat == UEdGraphSchema_K2::PC_Interface
				|| Cat == UEdGraphSchema_K2::PC_SoftObject
				|| Cat == UEdGraphSchema_K2::PC_SoftClass
				|| Cat == UEdGraphSchema_K2::PC_Text);

			if (!bSkipPreValidation)
			{
				FString ValidationError = Schema->IsPinDefaultValid(Pin, FValue, nullptr, FText::GetEmpty());
				if (!ValidationError.IsEmpty() && ValidationError != TEXT("Not implemented by this schema"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_pin(%s, \"%s\") -> invalid value \"%s\": %s"),
						*FHandle, *FPinName, *FValue, *ValidationError));
					return SetPinFailure(S);
				}
			}
		}

		FString ValueBefore = Pin->GetDefaultAsString();
		UObject* ObjBefore = Pin->DefaultObject;
		const bool bIsTextPin = Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Text;
		const FText TextBefore = Pin->DefaultTextValue;
		const bool bPackageWasDirty = Graph->GetOutermost()->IsDirty();
		UBlueprint* Blueprint = FBlueprintEditorUtils::FindBlueprintForGraph(Graph);
		const EBlueprintStatus BlueprintStatusBefore =
			Blueprint ? Blueprint->Status.GetValue() : BS_Unknown;

		// FText pins do not store their value in DefaultValue. Match the graph
		// editor's TrySetDefaultText path because the Lua surface accepts a source
		// string, then compare the effective text rather than relying on the
		// serialization accepted by TrySetDefaultValue.
		if (bIsTextPin && Pin->DefaultTextValue.ToString() == FValue)
		{
			return SetPinSuccess(S, FValue, ValueBefore, ValueBefore != FValue);
		}

		// Cache pin identity by value — TrySetDefaultValue can reconstruct the node for
		// struct pins with split sub-pins (the K2 schema's PinDefaultValueChanged handler
		// calls ReconstructNode in some cases), which would invalidate `Pin`.
		const FName CachedPinName = Pin->PinName;
		if (bIsTextPin)
		{
			Pin->Modify();
			Schema->TrySetDefaultText(*Pin, FText::FromString(FValue));
		}
		else
		{
			Schema->TrySetDefaultValue(*Pin, FValue);
		}

		// Re-find in case reconstruction happened. Common path (primitives) is a no-op.
		Pin = Node->FindPin(CachedPinName);
		if (!Pin)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] set_pin(%s, \"%s\") -> pin lost after TrySetDefaultValue (node reconstructed)"),
				*FHandle, *FPinName));
			return SetPinFailure(S);
		}

		// For class/object/interface pins, TrySetDefaultValue sets Pin->DefaultObject
		// (not Pin->DefaultValue). Use GetDefaultAsString() which handles both.
		FString ValueAfter = Pin->GetDefaultAsString();

		if (bIsTextPin && Pin->DefaultTextValue.ToString() == FValue)
		{
			Session.MarkGraphDirty(Graph);
			Session.Log(FString::Printf(TEXT("[OK] set_pin(%s, \"%s\") = \"%s\""),
				*FHandle, *FPinName, *ValueAfter));
			return SetPinSuccess(S, FValue, ValueAfter, ValueAfter != FValue);
		}
		if (bIsTextPin)
		{
			Pin->Modify();
			Schema->TrySetDefaultText(*Pin, TextBefore, false);
			const bool bRestored = Pin->DefaultTextValue.IdenticalTo(TextBefore);
			if (Blueprint)
			{
				Blueprint->Status = BlueprintStatusBefore;
			}
			if (!bPackageWasDirty)
			{
				Graph->GetOutermost()->SetDirtyFlag(false);
			}
			if (bRestored)
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] set_pin(%s, \"%s\") -> FText semantic readback mismatch; previous value restored"),
					*FHandle, *FPinName));
			}
			else
			{
				Session.Log(FString::Printf(
					TEXT("[FAIL] set_pin(%s, \"%s\") -> FText semantic readback mismatch and rollback verification failed"),
					*FHandle, *FPinName));
			}
			return SetPinFailure(S);
		}

		if (ValueAfter == FValue)
		{
			// Exact match — value set successfully
			Session.MarkGraphDirty(Graph);
			Session.Log(FString::Printf(TEXT("[OK] set_pin(%s, \"%s\") = \"%s\""), *FHandle, *FPinName, *FValue));
			return SetPinSuccess(S, FValue, ValueAfter, false);
		}

		// Check if DefaultObject changed (class/object/soft-ref pins)
		if (Pin->DefaultObject != ObjBefore && Pin->DefaultObject != nullptr)
		{
			Session.MarkGraphDirty(Graph);
			Session.Log(FString::Printf(TEXT("[OK] set_pin(%s, \"%s\") = \"%s\""), *FHandle, *FPinName, *ValueAfter));
			return SetPinSuccess(S, FValue, ValueAfter, ValueAfter != FValue);
		}

		if (ValueAfter != ValueBefore)
		{
			// Value changed but format differs (e.g. "0.3" stored as "0.300000")
			Session.MarkGraphDirty(Graph);
			Session.Log(FString::Printf(TEXT("[OK] set_pin(%s, \"%s\") = \"%s\""), *FHandle, *FPinName, *ValueAfter));
			return SetPinSuccess(S, FValue, ValueAfter, true);
		}

		Session.Log(FString::Printf(TEXT("[FAIL] set_pin(%s, \"%s\") -> failed to set value \"%s\" (current: \"%s\")"),
			*FHandle, *FPinName, *FValue, *ValueAfter));
		return SetPinFailure(S);
	});

	Lua.set_function("get_pin", [&Session](const std::string& Handle, const std::string& PinName,
		sol::this_state S) -> sol::object
	{
		FString FHandle = NeoLuaStr::ToFString(Handle);
		FString FPinName = NeoLuaStr::ToFString(PinName);

		UEdGraphNode* Node = Session.FindNode(FHandle);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] get_pin -> node \"%s\" not found. Call read_graph() or add_node() first."), *FHandle));
			return sol::lua_nil;
		}

		// Extension-owned graphs (ControlRig/RigVM and friends) read defaults via their own bridge.
		{
			sol::object BridgeResult;
			if (SetPin_InvokeGraphBridge(Session, Node->GetGraph(),
				&FLuaGraphCapabilityBridges::GetPinFunctionName, TEXT("get_pin"), S, BridgeResult,
				TCHAR_TO_UTF8(*FHandle), TCHAR_TO_UTF8(*FPinName)))
			{
				return BridgeResult;
			}
		}

		UEdGraphPin* Pin = NeoLuaPin::Find(Node, FPinName);
		if (!Pin)
		{
			// Match the hidden AnimGraph asset-player write path so callers can
			// verify the engine-stored Sequence/BlendSpace/PoseAsset value.
			{
				sol::object AnimAssetResult;
				if (GetPin_HandleAnimAssetPlayer(
					Node,
					FPinName,
					S,
					AnimAssetResult))
				{
					return AnimAssetResult;
				}
			}

			// Generic inner object fallback for graph nodes with instanced backing objects
			{
				sol::object InnerResult;
				if (GetPin_HandleInnerObject(Session, Node, FPinName, S, InnerResult))
					return InnerResult;
			}

			Session.Log(FString::Printf(TEXT("[FAIL] get_pin -> pin \"%s\" not found on node. Available: %s"),
				*FPinName, *NeoLuaPin::ListAvailable(Node)));
			return sol::lua_nil;
		}

		// Use GetDefaultAsString() to handle both string values and object references
		// (class/object pins store their value in DefaultObject, not DefaultValue)
		return sol::make_object(S, std::string(TCHAR_TO_UTF8(*Pin->GetDefaultAsString())));
	});

	Lua.set_function("reset_pin", [&Session](const std::string& Handle, const std::string& PinName,
		sol::this_state S) -> sol::object
	{
		FString FHandle = NeoLuaStr::ToFString(Handle);
		FString FPinName = NeoLuaStr::ToFString(PinName);

		UEdGraphNode* Node = Session.FindNode(FHandle);
		if (!Node)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] reset_pin -> node \"%s\" not found. Call read_graph() or add_node() first."), *FHandle));
			return sol::lua_nil;
		}

		// Graphs owned by an integration (RigVM, PCG, ...) keep their defaults in their
		// own model, not on the UEdGraphPin; refuse like the other GraphOps verbs do.
		if (FLuaGraphCapabilityRegistry::Get().FindOwner(Node->GetGraph()) != nullptr)
		{
			Session.Log(TEXT("[FAIL] reset_pin -> not supported for this graph type"));
			return sol::lua_nil;
		}

		UEdGraphPin* Pin = NeoLuaPin::Find(Node, FPinName);
		if (!Pin)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] reset_pin -> pin \"%s\" not found on node. Available: %s"),
				*FPinName, *NeoLuaPin::ListAvailable(Node)));
			return sol::lua_nil;
		}

		UEdGraph* Graph = Node->GetGraph();
		if (!Graph)
		{
			Session.Log(TEXT("[FAIL] reset_pin -> node has no owning graph"));
			return sol::lua_nil;
		}
		const UEdGraphSchema* Schema = Graph->GetSchema();
		if (!Schema)
		{
			Session.Log(TEXT("[FAIL] reset_pin -> could not get graph schema"));
			return sol::lua_nil;
		}

		// Cache pin identity — ResetPinToAutogeneratedDefaultValue invokes the K2 schema's
		// PinDefaultValueChanged callback, which for promotable operators (UK2Node_PromotableOperator)
		// can recombine split sub-pins and mark the original pin garbage. Re-find after.
		const FName CachedPinName = Pin->PinName;
		Schema->ResetPinToAutogeneratedDefaultValue(Pin);

		FString ValueAfter = TEXT("<pin removed or recombined>");
		if (UEdGraphPin* RefreshedPin = Node->FindPin(CachedPinName))
		{
			if (!Schema->DoesDefaultValueMatchAutogenerated(*RefreshedPin))
			{
				Session.Log(FString::Printf(TEXT("[FAIL] reset_pin(%s, \"%s\") -> schema did not restore the autogenerated default. This graph type may not support reset_pin."),
					*FHandle, *FPinName));
				return sol::lua_nil;
			}
			ValueAfter = RefreshedPin->GetDefaultAsString();
		}

		Session.MarkGraphDirty(Graph);

		Session.Log(FString::Printf(TEXT("[OK] reset_pin(%s, \"%s\") -> default restored to \"%s\""), *FHandle, *FPinName, *ValueAfter));
		return sol::make_object(S, true);
	});
});
