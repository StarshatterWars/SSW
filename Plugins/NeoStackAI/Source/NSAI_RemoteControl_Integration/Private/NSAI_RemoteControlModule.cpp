#ifndef WITH_NSAI_REMOTECONTROL_INTEGRATION
#define WITH_NSAI_REMOTECONTROL_INTEGRATION 0
#endif
#if WITH_NSAI_REMOTECONTROL_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "RemoteControlActor.h"
#include "RemoteControlEntity.h"
#include "RemoteControlField.h"
#include "RemoteControlFieldPath.h"
#include "RemoteControlPreset.h"
#include "RemoteControlSettings.h"
#include "Action/RCAction.h"
#include "Action/RCActionContainer.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
#include "Action/Path/RCSetAssetByPathActionNew.h"
#endif
#include "Action/RCPropertyAction.h"
#include "Behaviour/Builtin/Bind/RCBehaviourBindNode.h"
#include "Behaviour/Builtin/Conditional/RCBehaviourConditional.h"
#include "Behaviour/Builtin/Conditional/RCBehaviourConditionalNode.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
#include "Behaviour/Builtin/Path/RCBehaviorSetAssetByPathNodeNew.h"
#include "Behaviour/Builtin/Path/RCSetAssetByPathBehaviorNew.h"
#else
#include "Behaviour/Builtin/Path/RCBehaviourSetAssetByPathNode.h"
#include "Behaviour/Builtin/Path/RCSetAssetByPathBehaviour.h"
#endif
#include "Behaviour/Builtin/RCBehaviourOnValueChangedNode.h"
#include "Behaviour/Builtin/RangeMap/RCBehaviourRangeMapNode.h"
#include "Behaviour/Builtin/RangeMap/RCRangeMapBehaviour.h"
#include "Behaviour/RCBehaviour.h"
#include "Controller/RCController.h"
#include "IRemoteControlPropertyHandle.h"
#include "RCVirtualProperty.h"
#include "RCVirtualPropertyContainer.h"
#include "ScopedTransaction.h"

#include <sol/sol.hpp>

namespace
{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
	using FNeoStackSetAssetByPathBehavior = URCSetAssetByPathBehaviorNew;
	using FNeoStackSetAssetByPathNode = URCBehaviorSetAssetByPathNodeNew;
#else
	using FNeoStackSetAssetByPathBehavior = URCSetAssetByPathBehaviour;
	using FNeoStackSetAssetByPathNode = URCBehaviourSetAssetByPathNode;
#endif

	const TCHAR* RemoteControlExtensionId = TEXT("neostack.remote_control");

	FNeoStackExtensionDescriptor BuildRemoteControlDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = RemoteControlExtensionId;
		Descriptor.DisplayName = TEXT("Remote Control");
		Descriptor.ModuleName = TEXT("NSAI_RemoteControl_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("remote-control");
		Descriptor.Description = TEXT("Author Remote Control presets, exposed entities, and controllers from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("remote-control"), TEXT("preset") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	AActor* FindActor(const std::string& ActorId)
	{
		UWorld* World = GetEditorWorld();
		return World && !ActorId.empty() ? NeoLuaActor::FindByNameOrLabel(World, UTF8_TO_TCHAR(ActorId.c_str())) : nullptr;
	}

	URemoteControlPreset* LoadPreset(const std::string& PresetPath)
	{
		const FString Path = UTF8_TO_TCHAR(PresetPath.c_str());
		return Path.IsEmpty() ? nullptr : LoadObject<URemoteControlPreset>(nullptr, *Path);
	}

	UObject* ResolveOwnerObject(AActor* Actor, const FString& Owner)
	{
		if (!Actor)
		{
			return nullptr;
		}
		if (Owner.IsEmpty() || Owner.Equals(TEXT("actor"), ESearchCase::IgnoreCase))
		{
			return Actor;
		}
		if (Owner.Equals(TEXT("root"), ESearchCase::IgnoreCase) || Owner.Equals(TEXT("root_component"), ESearchCase::IgnoreCase))
		{
			return Actor->GetRootComponent();
		}
		for (UActorComponent* Component : Actor->GetComponents())
		{
			if (Component
				&& (Component->GetName().Equals(Owner, ESearchCase::IgnoreCase)
					|| Component->GetClass()->GetName().Equals(Owner, ESearchCase::IgnoreCase)))
			{
				return Component;
			}
		}
		return nullptr;
	}

	bool IsActorOwnedObject(const UObject* Object, const AActor* Actor)
	{
		return Object && Actor && (Object == Actor || Object->GetTypedOuter<AActor>() == Actor);
	}

	FString StringOpt(sol::table Table, const char* Key, const TCHAR* DefaultValue = TEXT(""))
	{
		if (sol::optional<std::string> Value = Table.get<sol::optional<std::string>>(Key))
		{
			return UTF8_TO_TCHAR(Value->c_str());
		}
		return DefaultValue;
	}

	EPropertyBagPropertyType ReadControllerType(const FString& Type)
	{
		if (Type.Equals(TEXT("bool"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("boolean"), ESearchCase::IgnoreCase))
		{
			return EPropertyBagPropertyType::Bool;
		}
		if (Type.Equals(TEXT("int"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("int32"), ESearchCase::IgnoreCase))
		{
			return EPropertyBagPropertyType::Int32;
		}
		if (Type.Equals(TEXT("float"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("double"), ESearchCase::IgnoreCase))
		{
			return EPropertyBagPropertyType::Float;
		}
		if (Type.Equals(TEXT("name"), ESearchCase::IgnoreCase))
		{
			return EPropertyBagPropertyType::Name;
		}
		return EPropertyBagPropertyType::String;
	}

	const char* ControllerTypeName(EPropertyBagPropertyType Type)
	{
		switch (Type)
		{
		case EPropertyBagPropertyType::Bool: return "Bool";
		case EPropertyBagPropertyType::Int32: return "Int32";
		case EPropertyBagPropertyType::Double: return "Double";
		case EPropertyBagPropertyType::Float: return "Float";
		case EPropertyBagPropertyType::Name: return "Name";
		case EPropertyBagPropertyType::String: return "String";
		default: return "Other";
		}
	}

	ERCBehaviourConditionType ReadConditionType(const FString& Type)
	{
		if (Type.Equals(TEXT("equals"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("is_equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("=="), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::IsEqual;
		}
		if (Type.Equals(TEXT("greater_than"), ESearchCase::IgnoreCase) || Type.Equals(TEXT(">"), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::IsGreaterThan;
		}
		if (Type.Equals(TEXT("less_than"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("<"), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::IsLesserThan;
		}
		if (Type.Equals(TEXT("greater_or_equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("greater_than_or_equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT(">="), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::IsGreaterThanOrEqualTo;
		}
		if (Type.Equals(TEXT("less_or_equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("less_than_or_equal"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("<="), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::IsLesserThanOrEqualTo;
		}
		if (Type.Equals(TEXT("else"), ESearchCase::IgnoreCase))
		{
			return ERCBehaviourConditionType::Else;
		}
		return ERCBehaviourConditionType::None;
	}

	const char* ConditionTypeName(ERCBehaviourConditionType Type)
	{
		switch (Type)
		{
		case ERCBehaviourConditionType::IsEqual: return "IsEqual";
		case ERCBehaviourConditionType::IsGreaterThan: return "IsGreaterThan";
		case ERCBehaviourConditionType::IsLesserThan: return "IsLesserThan";
		case ERCBehaviourConditionType::IsGreaterThanOrEqualTo: return "IsGreaterThanOrEqualTo";
		case ERCBehaviourConditionType::IsLesserThanOrEqualTo: return "IsLesserThanOrEqualTo";
		case ERCBehaviourConditionType::Else: return "Else";
		default: return "None";
		}
	}

	bool ApplyControllerValue(URCVirtualPropertyBase* Controller, sol::object Value)
	{
		if (!Controller || !Value.valid() || Value.is<sol::lua_nil_t>())
		{
			return true;
		}

		switch (Controller->GetValueType())
		{
		case EPropertyBagPropertyType::Bool:
			return Controller->SetValueBool(Value.as<bool>());
		case EPropertyBagPropertyType::Int32:
			return Controller->SetValueInt32(Value.as<int32>());
		case EPropertyBagPropertyType::Double:
			return Controller->SetValueDouble(Value.as<double>());
		case EPropertyBagPropertyType::Float:
			return Controller->SetValueFloat(Value.as<float>());
		case EPropertyBagPropertyType::Name:
			return Controller->SetValueName(FName(UTF8_TO_TCHAR(Value.as<std::string>().c_str())));
		case EPropertyBagPropertyType::String:
			return Controller->SetValueString(UTF8_TO_TCHAR(Value.as<std::string>().c_str()));
		default:
			return false;
		}
	}

	bool ApplySelfContainerValue(URCVirtualPropertySelfContainer* Container, sol::object Value)
	{
		if (!Container || !Value.valid() || Value.is<sol::lua_nil_t>())
		{
			return true;
		}

		switch (Container->GetValueType())
		{
		case EPropertyBagPropertyType::Bool:
			return Container->SetValueBool(Value.as<bool>());
		case EPropertyBagPropertyType::Int32:
			return Container->SetValueInt32(Value.as<int32>());
		case EPropertyBagPropertyType::Double:
			return Container->SetValueDouble(Value.as<double>());
		case EPropertyBagPropertyType::Float:
			return Container->SetValueFloat(Value.as<float>());
		case EPropertyBagPropertyType::Name:
			return Container->SetValueName(FName(UTF8_TO_TCHAR(Value.as<std::string>().c_str())));
		case EPropertyBagPropertyType::String:
			return Container->SetValueString(UTF8_TO_TCHAR(Value.as<std::string>().c_str()));
		default:
			return false;
		}
	}

	sol::object BuildVirtualPropertyValue(sol::state_view Lua, const URCVirtualPropertyBase* Property)
	{
		if (!Property)
		{
			return sol::make_object(Lua, sol::lua_nil);
		}

		switch (Property->GetValueType())
		{
		case EPropertyBagPropertyType::Bool:
		{
			bool Value = false;
			return Property->GetValueBool(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::Int32:
		{
			int32 Value = 0;
			return Property->GetValueInt32(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::Double:
		{
			double Value = 0.0;
			return Property->GetValueDouble(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::Float:
		{
			float Value = 0.0f;
			return Property->GetValueFloat(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::Name:
		{
			FName Value;
			return Property->GetValueName(Value) ? sol::make_object(Lua, TCHAR_TO_UTF8(*Value.ToString())) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::String:
		{
			FString Value;
			return Property->GetValueString(Value) ? sol::make_object(Lua, TCHAR_TO_UTF8(*Value)) : sol::make_object(Lua, sol::lua_nil);
		}
		case EPropertyBagPropertyType::None:
			return sol::make_object(Lua, sol::lua_nil);
		default:
			return sol::make_object(Lua, TCHAR_TO_UTF8(*Property->GetDisplayValueAsString()));
		}
	}

	sol::object BuildPropertyHandleValue(sol::state_view Lua, const TSharedPtr<IRemoteControlPropertyHandle>& PropertyHandle)
	{
		if (!PropertyHandle)
		{
			return sol::make_object(Lua, sol::lua_nil);
		}
		FProperty* Property = PropertyHandle->GetProperty();
		if (Property && Property->IsA<FBoolProperty>())
		{
			bool Value = false;
			return PropertyHandle->GetValue(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		if (Property && Property->IsA<FDoubleProperty>())
		{
			double Value = 0.0;
			return PropertyHandle->GetValue(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		if (Property && Property->IsA<FFloatProperty>())
		{
			float Value = 0.0f;
			return PropertyHandle->GetValue(Value) ? sol::make_object(Lua, Value) : sol::make_object(Lua, sol::lua_nil);
		}
		if (Property && Property->IsA<FObjectPropertyBase>())
		{
			UObject* ObjectValue = nullptr;
			return PropertyHandle->GetValue(ObjectValue) && ObjectValue ? sol::make_object(Lua, TCHAR_TO_UTF8(*ObjectValue->GetPathName())) : sol::make_object(Lua, "");
		}
		return sol::make_object(Lua, sol::lua_nil);
	}

	void ApplyEntityMetadata(TSharedPtr<FRemoteControlEntity> Entity, sol::table Options)
	{
		if (!Entity.IsValid())
		{
			return;
		}
		if (sol::optional<sol::table> Metadata = Options.get<sol::optional<sol::table>>("metadata"))
		{
			for (auto&& Entry : *Metadata)
			{
				const std::string Key = Entry.first.as<std::string>();
				const std::string Value = Entry.second.as<std::string>();
				Entity->SetMetadataValue(FName(UTF8_TO_TCHAR(Key.c_str())), UTF8_TO_TCHAR(Value.c_str()));
			}
		}
	}

	sol::table BuildMetadata(sol::state_view Lua, const TMap<FName, FString>& Metadata)
	{
		sol::table Table = Lua.create_table();
		for (const TPair<FName, FString>& Entry : Metadata)
		{
			Table[TCHAR_TO_UTF8(*Entry.Key.ToString())] = TCHAR_TO_UTF8(*Entry.Value);
		}
		return Table;
	}

	sol::table BuildEntityRow(sol::state_view Lua, const FRemoteControlEntity& Entity, const char* Type)
	{
		sol::table Row = Lua.create_table();
		Row["type"] = Type;
		Row["id"] = TCHAR_TO_UTF8(*Entity.GetId().ToString(EGuidFormats::Digits));
		Row["label"] = TCHAR_TO_UTF8(*Entity.GetLabel().ToString());
		Row["bound_object"] = Entity.GetBoundObject() ? TCHAR_TO_UTF8(*Entity.GetBoundObject()->GetName()) : "";
		Row["bound_object_path"] = Entity.GetBoundObject() ? TCHAR_TO_UTF8(*Entity.GetBoundObject()->GetPathName()) : "";
		Row["metadata"] = BuildMetadata(Lua, Entity.GetMetadata());
		Row["metadata_count"] = Entity.GetMetadata().Num();
		return Row;
	}

	void AddFieldFields(sol::table Row, const FRemoteControlField& Field)
	{
		Row["field_name"] = TCHAR_TO_UTF8(*Field.FieldName.ToString());
		Row["field_path"] = TCHAR_TO_UTF8(*Field.FieldPathInfo.ToString());
		Row["property_id"] = TCHAR_TO_UTF8(*Field.PropertyId.ToString());
		Row["protocol_binding_count"] = Field.ProtocolBindings.Num();
	}

	sol::table BuildControllerRow(sol::state_view Lua, URCVirtualPropertyBase* Controller)
	{
		sol::table Row = Lua.create_table();
		if (!Controller)
		{
			return Row;
		}

		Row["id"] = TCHAR_TO_UTF8(*Controller->Id.ToString(EGuidFormats::Digits));
		Row["property_name"] = TCHAR_TO_UTF8(*Controller->PropertyName.ToString());
		Row["display_name"] = TCHAR_TO_UTF8(*Controller->DisplayName.ToString());
		Row["field_id"] = TCHAR_TO_UTF8(*Controller->FieldId.ToString());
		Row["type"] = ControllerTypeName(Controller->GetValueType());
		Row["display_index"] = Controller->DisplayIndex;
		Row["value"] = TCHAR_TO_UTF8(*Controller->GetDisplayValueAsString());
		Row["metadata"] = BuildMetadata(Lua, Controller->Metadata);
		Row["metadata_count"] = Controller->Metadata.Num();

		sol::table Behaviours = Lua.create_table();
		int32 BehaviourIndex = 1;
		if (const URCController* LogicController = Cast<URCController>(Controller))
		{
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
			for (URCBehaviour* Behaviour : LogicController->GetBehaviors())
#else
			for (URCBehaviour* Behaviour : LogicController->Behaviours)
#endif
			{
				if (!Behaviour)
				{
					continue;
				}

				sol::table BehaviourRow = Lua.create_table();
				BehaviourRow["id"] = TCHAR_TO_UTF8(*Behaviour->Id.ToString(EGuidFormats::Digits));
				BehaviourRow["class"] = TCHAR_TO_UTF8(*Behaviour->GetClass()->GetName());
				BehaviourRow["node_class"] = Behaviour->BehaviourNodeClass ? TCHAR_TO_UTF8(*Behaviour->BehaviourNodeClass->GetName()) : "";
				BehaviourRow["enabled"] = Behaviour->bIsEnabled;
				BehaviourRow["execute_during_pre_change"] = Behaviour->bExecuteBehavioursDuringPreChange;

				sol::table Actions = Lua.create_table();
				int32 ActionIndex = 1;
				if (Behaviour->ActionContainer)
				{
					for (URCAction* Action : Behaviour->ActionContainer->GetActions())
					{
						if (!Action)
						{
							continue;
						}
						sol::table ActionRow = Lua.create_table();
						ActionRow["id"] = TCHAR_TO_UTF8(*Action->Id.ToString(EGuidFormats::Digits));
						ActionRow["class"] = TCHAR_TO_UTF8(*Action->GetClass()->GetName());
						ActionRow["exposed_field_id"] = TCHAR_TO_UTF8(*Action->ExposedFieldId.ToString(EGuidFormats::Digits));
						ActionRow["exposed_field_label"] = TCHAR_TO_UTF8(*Action->GetExposedFieldLabel().ToString());
						if (const URCPropertyAction* PropertyAction = Cast<URCPropertyAction>(Action))
						{
							ActionRow["property_value"] = BuildVirtualPropertyValue(Lua, PropertyAction->PropertySelfContainer);
							ActionRow["property_value_type"] = PropertyAction->PropertySelfContainer ? ControllerTypeName(PropertyAction->PropertySelfContainer->GetValueType()) : "";
						}
						if (const URCBehaviourConditional* Conditional = Cast<URCBehaviourConditional>(Behaviour))
						{
							if (const FRCBehaviourCondition* Condition = Conditional->Conditions.Find(Action))
							{
								ActionRow["condition_type"] = ConditionTypeName(Condition->ConditionType);
								ActionRow["condition_value"] = BuildVirtualPropertyValue(Lua, Condition->Comparand);
								ActionRow["condition_value_type"] = Condition->Comparand ? ControllerTypeName(Condition->Comparand->GetValueType()) : "";
							}
						}
						if (URCRangeMapBehaviour* RangeMap = Cast<URCRangeMapBehaviour>(Behaviour))
						{
							if (FRCRangeMapInput* RangeInput = RangeMap->RangeMapActionContainer.Find(Action))
							{
								double InputValue = 0.0;
								ActionRow["range_input"] = RangeInput->GetInputValue(InputValue) ? sol::make_object(Lua, InputValue) : sol::make_object(Lua, sol::lua_nil);
								ActionRow["range_value"] = BuildVirtualPropertyValue(Lua, RangeInput->PropertyValue);
								ActionRow["range_value_type"] = RangeInput->PropertyValue ? ControllerTypeName(RangeInput->PropertyValue->GetValueType()) : "";
							}
						}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
						if (URCSetAssetByPathActionNew* SetAssetAction = Cast<URCSetAssetByPathActionNew>(Action))
						{
							if (TSharedPtr<FRemoteControlProperty> RCProperty = SetAssetAction->GetRemoteControlProperty())
							{
								if (TSharedPtr<IRemoteControlPropertyHandle> PropertyHandle = RCProperty->GetPropertyHandle())
								{
									UObject* ObjectValue = nullptr;
									ActionRow["bound_asset_path"] = PropertyHandle->GetValue(ObjectValue) && ObjectValue ? TCHAR_TO_UTF8(*ObjectValue->GetPathName()) : "";
								}
							}
						}
#endif
						if (const URCPropertyAction* PropertyAction = Cast<URCPropertyAction>(Action))
						{
							if (TSharedPtr<FRemoteControlProperty> RCProperty = PropertyAction->GetRemoteControlProperty())
							{
								ActionRow["bound_property_value"] = BuildPropertyHandleValue(Lua, RCProperty->GetPropertyHandle());
							}
						}
						Actions[ActionIndex++] = ActionRow;
					}
				}
				BehaviourRow["actions"] = Actions;
				BehaviourRow["action_count"] = ActionIndex - 1;
				if (URCRangeMapBehaviour* RangeMap = Cast<URCRangeMapBehaviour>(Behaviour))
				{
					if (RangeMap->PropertyContainer)
					{
						if (URCVirtualPropertyBase* InputMin = RangeMap->PropertyContainer->GetVirtualProperty(TEXT("InputMin")))
						{
							BehaviourRow["input_min"] = BuildVirtualPropertyValue(Lua, InputMin);
						}
						if (URCVirtualPropertyBase* InputMax = RangeMap->PropertyContainer->GetVirtualProperty(TEXT("InputMax")))
						{
							BehaviourRow["input_max"] = BuildVirtualPropertyValue(Lua, InputMax);
						}
					}
					BehaviourRow["range_map_entry_count"] = RangeMap->RangeMapActionContainer.Num();
				}
				if (const URCBehaviourConditional* Conditional = Cast<URCBehaviourConditional>(Behaviour))
				{
					BehaviourRow["condition_count"] = Conditional->Conditions.Num();
				}
				if (FNeoStackSetAssetByPathBehavior* SetAssetByPath = Cast<FNeoStackSetAssetByPathBehavior>(Behaviour))
				{
					BehaviourRow["internal"] = SetAssetByPath->bInternal;
					BehaviourRow["current_path"] = TCHAR_TO_UTF8(*SetAssetByPath->GetCurrentPath());
					sol::table PathElements = Lua.create_table();
					int32 PathIndex = 1;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
					for (const FRCSetAssetByPathBehaviorNewPathElement& PathElement : SetAssetByPath->GetPathElements())
					{
						sol::table PathRow = Lua.create_table();
						PathRow["path"] = TCHAR_TO_UTF8(*PathElement.Path);
						PathRow["controller_name"] = TCHAR_TO_UTF8(*PathElement.ControllerName.ToString());
						PathRow["has_controller"] = PathElement.Controller != nullptr;
						PathRow["is_error"] = PathElement.bIsError;
						PathElements[PathIndex++] = PathRow;
					}
#else
					for (const FRCAssetPathElement& PathElement : SetAssetByPath->PathStruct.AssetPath)
					{
						sol::table PathRow = Lua.create_table();
						PathRow["path"] = TCHAR_TO_UTF8(*PathElement.Path);
						PathRow["controller_name"] = "";
						PathRow["has_controller"] = PathElement.bIsInput;
						PathRow["is_error"] = false;
						PathElements[PathIndex++] = PathRow;
					}
#endif
					BehaviourRow["path_elements"] = PathElements;
					BehaviourRow["path_element_count"] = PathIndex - 1;
				}
				Behaviours[BehaviourIndex++] = BehaviourRow;
			}
		}
		Row["behaviours"] = Behaviours;
		Row["behaviour_count"] = BehaviourIndex - 1;
		return Row;
	}

	URCController* FindLogicControllerByDisplayName(URemoteControlPreset* Preset, const FString& Name)
	{
		return Preset && !Name.IsEmpty()
			? Cast<URCController>(Preset->GetControllerByDisplayName(FName(*Name)))
			: nullptr;
	}

	UClass* ResolveBehaviourNodeClass(const FString& Type)
	{
		if (Type.Equals(TEXT("bind"), ESearchCase::IgnoreCase))
		{
			return URCBehaviourBindNode::StaticClass();
		}
		if (Type.Equals(TEXT("conditional"), ESearchCase::IgnoreCase))
		{
			return URCBehaviourConditionalNode::StaticClass();
		}
		if (Type.Equals(TEXT("range_map"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("rangemap"), ESearchCase::IgnoreCase))
		{
			return URCBehaviourRangeMapNode::StaticClass();
		}
		if (Type.Equals(TEXT("on_value_changed"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("value_changed"), ESearchCase::IgnoreCase))
		{
			return URCBehaviourOnValueChangedNode::StaticClass();
		}
		if (Type.Equals(TEXT("set_asset_by_path"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("asset_by_path"), ESearchCase::IgnoreCase) || Type.Equals(TEXT("path"), ESearchCase::IgnoreCase))
		{
			return FNeoStackSetAssetByPathNode::StaticClass();
		}
		return nullptr;
	}

	void ConfigureSetAssetPath(FNeoStackSetAssetByPathBehavior* Behaviour, sol::table Options)
	{
		if (!Behaviour)
		{
			return;
		}
		if (sol::optional<bool> bInternal = Options.get<sol::optional<bool>>("internal"))
		{
			Behaviour->bInternal = *bInternal;
		}
		if (sol::optional<sol::table> Path = Options.get<sol::optional<sol::table>>("path"))
		{
			Behaviour->PathStruct.AssetPath.Empty();
			for (auto&& Entry : *Path)
			{
				if (!Entry.second.is<sol::table>())
				{
					continue;
				}
				sol::table Row = Entry.second.as<sol::table>();
				const bool bIsInput = Row.get_or("input", false);
				const FString Value = StringOpt(Row, "path");
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
				Behaviour->PathStruct.AssetPath.Add(FRCAssetPathElementNew(bIsInput, Value));
#else
				Behaviour->PathStruct.AssetPath.Add(FRCAssetPathElement(bIsInput, Value));
#endif
			}
			Behaviour->RefreshPathArray();
		}
	}

	URCBehaviour* FindBehaviourByIndex(URCController* Controller, int32 OneBasedIndex)
	{
		if (!Controller || OneBasedIndex <= 0)
		{
			return nullptr;
		}
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
		const TConstArrayView<TObjectPtr<URCBehaviour>> Behaviours = Controller->GetBehaviors();
		const int32 ZeroBasedIndex = OneBasedIndex - 1;
		return Behaviours.IsValidIndex(ZeroBasedIndex) ? Behaviours[ZeroBasedIndex].Get() : nullptr;
#else
		int32 CurrentIndex = 1;
		for (URCBehaviour* Behaviour : Controller->Behaviours)
		{
			if (CurrentIndex++ == OneBasedIndex)
			{
				return Behaviour;
			}
		}
		return nullptr;
#endif
	}

	sol::table BuildPresetInfo(sol::state_view Lua, URemoteControlPreset* Preset)
	{
		sol::table Info = Lua.create_table();
		Info["preset_path"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
		Info["preset_name"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPresetName().ToString()) : "";
		Info["preset_id"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPresetId().ToString(EGuidFormats::Digits)) : "";
		Info["has_entities"] = Preset ? Preset->HasEntities() : false;
		Info["binding_count"] = Preset ? Preset->Bindings.Num() : 0;

		sol::table Actors = Lua.create_table();
		sol::table Properties = Lua.create_table();
		sol::table Functions = Lua.create_table();
		sol::table Controllers = Lua.create_table();

		int32 ActorIndex = 1;
		int32 PropertyIndex = 1;
		int32 FunctionIndex = 1;
		int32 ControllerIndex = 1;

		if (Preset)
		{
			for (const TWeakPtr<FRemoteControlActor>& WeakActor : Preset->GetExposedEntities<FRemoteControlActor>())
			{
				if (TSharedPtr<FRemoteControlActor> Actor = WeakActor.Pin())
				{
					sol::table Row = BuildEntityRow(Lua, *Actor, "actor");
					Row["actor_path"] = TCHAR_TO_UTF8(*Actor->Path.ToString());
					Actors[ActorIndex++] = Row;
				}
			}
			for (const TWeakPtr<FRemoteControlProperty>& WeakProperty : Preset->GetExposedEntities<FRemoteControlProperty>())
			{
				if (TSharedPtr<FRemoteControlProperty> Property = WeakProperty.Pin())
				{
					sol::table Row = BuildEntityRow(Lua, *Property, "property");
					AddFieldFields(Row, *Property);
					Row["is_editable"] = Property->IsEditable();
					Properties[PropertyIndex++] = Row;
				}
			}
			for (const TWeakPtr<FRemoteControlFunction>& WeakFunction : Preset->GetExposedEntities<FRemoteControlFunction>())
			{
				if (TSharedPtr<FRemoteControlFunction> Function = WeakFunction.Pin())
				{
					sol::table Row = BuildEntityRow(Lua, *Function, "function");
					AddFieldFields(Row, *Function);
					Row["is_callable_in_packaged"] = Function->IsCallableInPackaged();
					Functions[FunctionIndex++] = Row;
				}
			}
			for (URCVirtualPropertyBase* Controller : Preset->GetControllers())
			{
				Controllers[ControllerIndex++] = BuildControllerRow(Lua, Controller);
			}
		}

		Info["actors"] = Actors;
		Info["actor_count"] = ActorIndex - 1;
		Info["properties"] = Properties;
		Info["property_count"] = PropertyIndex - 1;
		Info["functions"] = Functions;
		Info["function_count"] = FunctionIndex - 1;
		Info["controllers"] = Controllers;
		Info["controller_count"] = ControllerIndex - 1;
		return Info;
	}

	TSharedPtr<FRemoteControlEntity> FindEntityByLabel(URemoteControlPreset* Preset, const FString& Label)
	{
		if (!Preset || Label.IsEmpty())
		{
			return nullptr;
		}
		const FGuid Id = Preset->GetExposedEntityId(FName(*Label));
		return Id.IsValid() ? Preset->GetExposedEntity<FRemoteControlEntity>(Id).Pin() : nullptr;
	}

	sol::table BuildSettingsInfo(sol::state_view Lua)
	{
		const URemoteControlSettings* Settings = GetDefault<URemoteControlSettings>();
		sol::table Info = Lua.create_table();
		Info["web_interface_bind_address"] = TCHAR_TO_UTF8(*Settings->RemoteControlWebInterfaceBindAddress);
		Info["web_interface_port"] = Settings->RemoteControlWebInterfacePort;
		Info["http_server_port"] = Settings->RemoteControlHttpServerPort;
		Info["websocket_server_port"] = Settings->RemoteControlWebSocketServerPort;
		Info["auto_start_web_server"] = Settings->bAutoStartWebServer;
		Info["auto_start_websocket_server"] = Settings->bAutoStartWebSocketServer;
		Info["ignore_protected_check"] = Settings->bIgnoreProtectedCheck;
		Info["ignore_getter_setter_check"] = Settings->bIgnoreGetterSetterCheck;
		Info["restrict_server_access"] = Settings->bRestrictServerAccess;
		Info["allowed_origin"] = TCHAR_TO_UTF8(*Settings->AllowedOrigin);
		Info["default_panel_mode"] = TCHAR_TO_UTF8(*Settings->DefaultPanelMode.ToString());
		Info["logic_panel_visibility"] = Settings->bLogicPanelVisibility;
		Info["refresh_exposed_entities_on_object_property_update"] = Settings->bRefreshExposedEntitiesOnObjectPropertyUpdate;
		return Info;
	}

	void BindRemoteControlLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("remote_control_settings", [](sol::this_state S, sol::optional<sol::table> Options) -> sol::object
		{
			sol::state_view State(S);
			URemoteControlSettings* Settings = GetMutableDefault<URemoteControlSettings>();
			if (Options)
			{
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "ConfigureSettings", "NeoStack: Configure Remote Control Settings"));
				Settings->Modify();
				if (sol::optional<std::string> Address = Options->get<sol::optional<std::string>>("web_interface_bind_address"))
				{
					Settings->RemoteControlWebInterfaceBindAddress = UTF8_TO_TCHAR(Address->c_str());
				}
				if (sol::optional<int32> Port = Options->get<sol::optional<int32>>("web_interface_port"))
				{
					Settings->RemoteControlWebInterfacePort = *Port;
				}
				if (sol::optional<int32> Port = Options->get<sol::optional<int32>>("http_server_port"))
				{
					Settings->RemoteControlHttpServerPort = *Port;
				}
				if (sol::optional<int32> Port = Options->get<sol::optional<int32>>("websocket_server_port"))
				{
					Settings->RemoteControlWebSocketServerPort = *Port;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("auto_start_web_server"))
				{
					Settings->bAutoStartWebServer = *Value;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("auto_start_websocket_server"))
				{
					Settings->bAutoStartWebSocketServer = *Value;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("ignore_protected_check"))
				{
					Settings->bIgnoreProtectedCheck = *Value;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("ignore_getter_setter_check"))
				{
					Settings->bIgnoreGetterSetterCheck = *Value;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("restrict_server_access"))
				{
					Settings->bRestrictServerAccess = *Value;
				}
				if (sol::optional<std::string> Origin = Options->get<sol::optional<std::string>>("allowed_origin"))
				{
					Settings->AllowedOrigin = UTF8_TO_TCHAR(Origin->c_str());
				}
				if (sol::optional<std::string> Mode = Options->get<sol::optional<std::string>>("default_panel_mode"))
				{
					Settings->DefaultPanelMode = FName(UTF8_TO_TCHAR(Mode->c_str()));
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("logic_panel_visibility"))
				{
					Settings->bLogicPanelVisibility = *Value;
				}
				if (sol::optional<bool> Value = Options->get<sol::optional<bool>>("refresh_exposed_entities_on_object_property_update"))
				{
					Settings->bRefreshExposedEntitiesOnObjectPropertyUpdate = *Value;
				}
				Settings->SaveConfig();
			}
			return sol::make_object(State, BuildSettingsInfo(State));
		});

		Lua.set_function("remote_control_preset", [](sol::this_state S, const std::string& PresetPath) -> sol::object
		{
			sol::state_view State(S);
			URemoteControlPreset* Preset = LoadPreset(PresetPath);
			if (!Preset)
			{
				return sol::lua_nil;
			}

			sol::table Handle = State.create_table();
			TWeakObjectPtr<URemoteControlPreset> PresetPtr = Preset;

			Handle.set_function("info", [PresetPtr](sol::this_state InnerS, sol::table) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				return sol::make_object(InnerState, BuildPresetInfo(InnerState, PresetPtr.Get()));
			});

			Handle.set_function("expose_actor", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ActorId, sol::optional<sol::table> Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				AActor* Actor = FindActor(ActorId);
				if (!CurrentPreset || !Actor)
				{
					return sol::lua_nil;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "ExposeActor", "NeoStack: Expose Remote Control Actor"));
				CurrentPreset->Modify();
				FRemoteControlPresetExposeArgs Args;
				if (Options)
				{
					const FString Label = StringOpt(*Options, "label");
					if (!Label.IsEmpty())
					{
						Args.Label = Label;
					}
				}
				TSharedPtr<FRemoteControlActor> Entity = CurrentPreset->ExposeActor(Actor, MoveTemp(Args)).Pin();
				if (Options)
				{
					ApplyEntityMetadata(Entity, *Options);
				}
				CurrentPreset->MarkPackageDirty();
				return Entity.IsValid() ? sol::make_object(InnerState, BuildEntityRow(InnerState, *Entity, "actor")) : sol::make_object(InnerState, sol::lua_nil);
			});

			Handle.set_function("expose_property", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ActorId, sol::table Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				AActor* Actor = FindActor(ActorId);
				const FString OwnerName = StringOpt(Options, "owner", TEXT("actor"));
				const FString PropertyPath = StringOpt(Options, "property");
				UObject* OwnerObject = ResolveOwnerObject(Actor, OwnerName);
				if (!CurrentPreset || !Actor || !OwnerObject || PropertyPath.IsEmpty())
				{
					return sol::lua_nil;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "ExposeProperty", "NeoStack: Expose Remote Control Property"));
				CurrentPreset->Modify();
				FRemoteControlPresetExposeArgs Args;
				const FString Label = StringOpt(Options, "label");
				if (!Label.IsEmpty())
				{
					Args.Label = Label;
				}
				TSharedPtr<FRemoteControlProperty> Property = CurrentPreset->ExposeProperty(OwnerObject, FRCFieldPathInfo(PropertyPath), MoveTemp(Args)).Pin();
				if (!Property.IsValid())
				{
					return sol::lua_nil;
				}
				if (const FString PropertyId = StringOpt(Options, "property_id"); !PropertyId.IsEmpty())
				{
					Property->PropertyId = FName(*PropertyId);
				}
				ApplyEntityMetadata(Property, Options);
				CurrentPreset->MarkPackageDirty();
				sol::table Row = BuildEntityRow(InnerState, *Property, "property");
				AddFieldFields(Row, *Property);
				return sol::make_object(InnerState, Row);
			});

			Handle.set_function("expose_function", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ActorId, sol::table Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				AActor* Actor = FindActor(ActorId);
				const FString OwnerName = StringOpt(Options, "owner", TEXT("actor"));
				const FString FunctionName = StringOpt(Options, "function");
				UObject* OwnerObject = ResolveOwnerObject(Actor, OwnerName);
				UFunction* Function = OwnerObject && !FunctionName.IsEmpty() ? OwnerObject->FindFunction(FName(*FunctionName)) : nullptr;
				if (!CurrentPreset || !Actor || !OwnerObject || !Function)
				{
					return sol::lua_nil;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "ExposeFunction", "NeoStack: Expose Remote Control Function"));
				CurrentPreset->Modify();
				FRemoteControlPresetExposeArgs Args;
				const FString Label = StringOpt(Options, "label");
				if (!Label.IsEmpty())
				{
					Args.Label = Label;
				}
				TSharedPtr<FRemoteControlFunction> FunctionEntity = CurrentPreset->ExposeFunction(OwnerObject, Function, MoveTemp(Args)).Pin();
				if (!FunctionEntity.IsValid())
				{
					return sol::lua_nil;
				}
				ApplyEntityMetadata(FunctionEntity, Options);
				CurrentPreset->MarkPackageDirty();
				sol::table Row = BuildEntityRow(InnerState, *FunctionEntity, "function");
				AddFieldFields(Row, *FunctionEntity);
				return sol::make_object(InnerState, Row);
			});

			Handle.set_function("rename_entity", [PresetPtr](sol::table, const std::string& Label, const std::string& NewLabel) -> std::string
			{
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				if (!CurrentPreset)
				{
					return "";
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "RenameEntity", "NeoStack: Rename Remote Control Entity"));
				CurrentPreset->Modify();
				const FGuid Id = CurrentPreset->GetExposedEntityId(FName(UTF8_TO_TCHAR(Label.c_str())));
				const FName Assigned = Id.IsValid() ? CurrentPreset->RenameExposedEntity(Id, FName(UTF8_TO_TCHAR(NewLabel.c_str()))) : NAME_None;
				CurrentPreset->MarkPackageDirty();
				return TCHAR_TO_UTF8(*Assigned.ToString());
			});

			Handle.set_function("set_entity_metadata", [PresetPtr](sol::table, const std::string& Label, const std::string& Key, const std::string& Value) -> bool
			{
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				TSharedPtr<FRemoteControlEntity> Entity = FindEntityByLabel(CurrentPreset, UTF8_TO_TCHAR(Label.c_str()));
				if (!CurrentPreset || !Entity.IsValid())
				{
					return false;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "SetEntityMetadata", "NeoStack: Set Remote Control Entity Metadata"));
				CurrentPreset->Modify();
				Entity->SetMetadataValue(FName(UTF8_TO_TCHAR(Key.c_str())), UTF8_TO_TCHAR(Value.c_str()));
				CurrentPreset->MarkPackageDirty();
				return true;
			});

			Handle.set_function("unexpose", [PresetPtr](sol::table, const std::string& Label) -> bool
			{
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				if (!CurrentPreset)
				{
					return false;
				}
				const FGuid Id = CurrentPreset->GetExposedEntityId(FName(UTF8_TO_TCHAR(Label.c_str())));
				if (!Id.IsValid())
				{
					return false;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "Unexpose", "NeoStack: Unexpose Remote Control Entity"));
				CurrentPreset->Modify();
				CurrentPreset->Unexpose(Id);
				CurrentPreset->MarkPackageDirty();
				return true;
			});

			Handle.set_function("add_controller", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& Name, sol::table Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				if (!CurrentPreset)
				{
					return sol::lua_nil;
				}
				const FString TypeName = StringOpt(Options, "type", TEXT("string"));
				const EPropertyBagPropertyType Type = ReadControllerType(TypeName);
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "AddController", "NeoStack: Add Remote Control Controller"));
				CurrentPreset->Modify();
				URCVirtualPropertyInContainer* Controller = CurrentPreset->AddController(URCController::StaticClass(), Type, nullptr, FName(UTF8_TO_TCHAR(Name.c_str())));
				if (!Controller)
				{
					return sol::lua_nil;
				}
				if (sol::optional<std::string> DisplayName = Options.get<sol::optional<std::string>>("display_name"))
				{
					CurrentPreset->SetControllerDisplayName(Controller->Id, FName(UTF8_TO_TCHAR(DisplayName->c_str())));
				}
				if (sol::optional<std::string> FieldId = Options.get<sol::optional<std::string>>("field_id"))
				{
					Controller->FieldId = FName(UTF8_TO_TCHAR(FieldId->c_str()));
				}
				if (sol::optional<int32> DisplayIndex = Options.get<sol::optional<int32>>("display_index"))
				{
					Controller->SetDisplayIndex(*DisplayIndex);
				}
				if (sol::optional<sol::table> Metadata = Options.get<sol::optional<sol::table>>("metadata"))
				{
					for (auto&& Entry : *Metadata)
					{
						Controller->SetMetadataValue(FName(UTF8_TO_TCHAR(Entry.first.as<std::string>().c_str())), UTF8_TO_TCHAR(Entry.second.as<std::string>().c_str()));
					}
				}
				ApplyControllerValue(Controller, Options["value"]);
				CurrentPreset->MarkPackageDirty();
				return sol::make_object(InnerState, BuildControllerRow(InnerState, Controller));
			});

			Handle.set_function("add_behavior", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ControllerName, sol::table Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				URCController* Controller = FindLogicControllerByDisplayName(CurrentPreset, UTF8_TO_TCHAR(ControllerName.c_str()));
				const FString Type = StringOpt(Options, "type", TEXT("bind"));
				UClass* BehaviourNodeClass = ResolveBehaviourNodeClass(Type);
				if (!CurrentPreset || !Controller || !BehaviourNodeClass)
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "AddBehaviour", "NeoStack: Add Remote Control Behaviour"));
				CurrentPreset->Modify();
				Controller->Modify();
				URCBehaviour* Behaviour = Controller->AddBehaviour(BehaviourNodeClass);
				if (!Behaviour)
				{
					return sol::lua_nil;
				}
				if (sol::optional<bool> Enabled = Options.get<sol::optional<bool>>("enabled"))
				{
					Behaviour->bIsEnabled = *Enabled;
				}
				if (sol::optional<bool> ExecutePreChange = Options.get<sol::optional<bool>>("execute_during_pre_change"))
				{
					Behaviour->bExecuteBehavioursDuringPreChange = *ExecutePreChange;
				}
				if (URCRangeMapBehaviour* RangeMap = Cast<URCRangeMapBehaviour>(Behaviour))
				{
					if (RangeMap->PropertyContainer)
					{
						if (sol::optional<double> InputMin = Options.get<sol::optional<double>>("input_min"))
						{
							if (URCVirtualPropertyBase* InputMinProperty = RangeMap->PropertyContainer->GetVirtualProperty(TEXT("InputMin")))
							{
								InputMinProperty->SetValueDouble(*InputMin);
							}
						}
						if (sol::optional<double> InputMax = Options.get<sol::optional<double>>("input_max"))
						{
							if (URCVirtualPropertyBase* InputMaxProperty = RangeMap->PropertyContainer->GetVirtualProperty(TEXT("InputMax")))
							{
								InputMaxProperty->SetValueDouble(*InputMax);
							}
						}
					}
				}
				if (FNeoStackSetAssetByPathBehavior* SetAssetByPath = Cast<FNeoStackSetAssetByPathBehavior>(Behaviour))
				{
					ConfigureSetAssetPath(SetAssetByPath, Options);
				}
				CurrentPreset->MarkPackageDirty();
				return sol::make_object(InnerState, BuildControllerRow(InnerState, Controller));
			});

			Handle.set_function("add_behavior_action", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ControllerName, int32 BehaviourIndex, const std::string& EntityLabel, sol::optional<sol::table> Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				URCController* Controller = FindLogicControllerByDisplayName(CurrentPreset, UTF8_TO_TCHAR(ControllerName.c_str()));
				URCBehaviour* Behaviour = FindBehaviourByIndex(Controller, BehaviourIndex);
				TSharedPtr<FRemoteControlField> Field;
				if (CurrentPreset)
				{
					const FGuid EntityId = CurrentPreset->GetExposedEntityId(FName(UTF8_TO_TCHAR(EntityLabel.c_str())));
					Field = EntityId.IsValid() ? CurrentPreset->GetExposedEntity<FRemoteControlField>(EntityId).Pin() : nullptr;
				}
				if (!CurrentPreset || !Controller || !Behaviour || !Field.IsValid())
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "AddBehaviourAction", "NeoStack: Add Remote Control Behaviour Action"));
				CurrentPreset->Modify();
				Controller->Modify();
				Behaviour->Modify();
				URCAction* Action = nullptr;
				if (URCBehaviourConditional* Conditional = Cast<URCBehaviourConditional>(Behaviour))
				{
					const ERCBehaviourConditionType ConditionType = Options ? ReadConditionType(StringOpt(*Options, "condition", TEXT("equals"))) : ERCBehaviourConditionType::IsEqual;
					URCVirtualPropertySelfContainer* Comparand = NewObject<URCVirtualPropertySelfContainer>(Conditional);
					const FName ComparandName = Options ? FName(*StringOpt(*Options, "comparand_name", TEXT("Comparand"))) : TEXT("Comparand");
					const FString ComparandType = Options ? StringOpt(*Options, "comparand_type", TEXT("float")) : TEXT("float");
					Comparand->AddProperty(ComparandName, ReadControllerType(ComparandType));
					if (Options)
					{
						ApplySelfContainerValue(Comparand, (*Options)["comparand"]);
					}
					Action = Conditional->AddConditionalAction(Field.ToSharedRef(), ConditionType, Comparand);
					if (Action)
					{
						Conditional->OnActionAdded(Action, ConditionType, Comparand);
						if (Options)
						{
							if (URCPropertyAction* PropertyAction = Cast<URCPropertyAction>(Action))
							{
								ApplySelfContainerValue(PropertyAction->PropertySelfContainer, (*Options)["value"]);
							}
						}
					}
				}
				else
				{
					Action = Behaviour->AddAction(Field.ToSharedRef());
					if (URCRangeMapBehaviour* RangeMap = Cast<URCRangeMapBehaviour>(Behaviour))
					{
						if (URCPropertyAction* PropertyAction = Cast<URCPropertyAction>(Action))
						{
							URCVirtualPropertySelfContainer* PropertyValue = PropertyAction->PropertySelfContainer;
							if (Options)
							{
								ApplySelfContainerValue(PropertyValue, (*Options)["value"]);
							}
							RangeMap->OnActionAdded(Action, PropertyValue);
							if (FRCRangeMapInput* Input = RangeMap->RangeMapActionContainer.Find(Action))
							{
								const double Step = Options ? Options->get_or("input", 0.0) : 0.0;
								Input->SetInputValue(Step);
							}
						}
					}
				}
				if (!Action)
				{
					return sol::lua_nil;
				}
				CurrentPreset->MarkPackageDirty();
				return sol::make_object(InnerState, BuildControllerRow(InnerState, Controller));
			});

			Handle.set_function("execute_controller", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& ControllerName, sol::optional<bool> bPreChange) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				URCController* Controller = FindLogicControllerByDisplayName(CurrentPreset, UTF8_TO_TCHAR(ControllerName.c_str()));
				if (!CurrentPreset || !Controller)
				{
					return sol::lua_nil;
				}
				Controller->ExecuteBehaviours(bPreChange.value_or(false));
				CurrentPreset->MarkPackageDirty();
				return sol::make_object(InnerState, BuildControllerRow(InnerState, Controller));
			});

			Handle.set_function("configure_controller", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& Name, sol::table Options) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				URCVirtualPropertyBase* Controller = CurrentPreset ? CurrentPreset->GetControllerByDisplayName(FName(UTF8_TO_TCHAR(Name.c_str()))) : nullptr;
				if (!CurrentPreset || !Controller)
				{
					return sol::lua_nil;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "ConfigureController", "NeoStack: Configure Remote Control Controller"));
				CurrentPreset->Modify();
				if (sol::optional<std::string> DisplayName = Options.get<sol::optional<std::string>>("display_name"))
				{
					CurrentPreset->SetControllerDisplayName(Controller->Id, FName(UTF8_TO_TCHAR(DisplayName->c_str())));
				}
				if (sol::optional<std::string> FieldId = Options.get<sol::optional<std::string>>("field_id"))
				{
					Controller->FieldId = FName(UTF8_TO_TCHAR(FieldId->c_str()));
				}
				if (sol::optional<int32> DisplayIndex = Options.get<sol::optional<int32>>("display_index"))
				{
					Controller->SetDisplayIndex(*DisplayIndex);
				}
				if (sol::optional<sol::table> Metadata = Options.get<sol::optional<sol::table>>("metadata"))
				{
					for (auto&& Entry : *Metadata)
					{
						Controller->SetMetadataValue(FName(UTF8_TO_TCHAR(Entry.first.as<std::string>().c_str())), UTF8_TO_TCHAR(Entry.second.as<std::string>().c_str()));
					}
				}
				ApplyControllerValue(Controller, Options["value"]);
				CurrentPreset->MarkPackageDirty();
				return sol::make_object(InnerState, BuildControllerRow(InnerState, Controller));
			});

			Handle.set_function("duplicate_controller", [PresetPtr](sol::this_state InnerS, sol::table, const std::string& Name) -> sol::object
			{
				sol::state_view InnerState(InnerS);
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				URCVirtualPropertyBase* Source = CurrentPreset ? CurrentPreset->GetControllerByDisplayName(FName(UTF8_TO_TCHAR(Name.c_str()))) : nullptr;
				URCVirtualPropertyInContainer* SourceInContainer = Cast<URCVirtualPropertyInContainer>(Source);
				if (!CurrentPreset || !SourceInContainer)
				{
					return sol::lua_nil;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "DuplicateController", "NeoStack: Duplicate Remote Control Controller"));
				CurrentPreset->Modify();
				URCVirtualPropertyInContainer* Duplicate = CurrentPreset->DuplicateController(SourceInContainer);
				if (Duplicate)
				{
					SourceInContainer->CopyCompleteValue(Duplicate);
				}
				CurrentPreset->MarkPackageDirty();
				return Duplicate ? sol::make_object(InnerState, BuildControllerRow(InnerState, Duplicate)) : sol::make_object(InnerState, sol::lua_nil);
			});

			Handle.set_function("remove_controller", [PresetPtr](sol::table, const std::string& Name) -> bool
			{
				URemoteControlPreset* CurrentPreset = PresetPtr.Get();
				if (!CurrentPreset)
				{
					return false;
				}
				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControl", "RemoveController", "NeoStack: Remove Remote Control Controller"));
				CurrentPreset->Modify();
				const bool bRemoved = CurrentPreset->RemoveController(FName(UTF8_TO_TCHAR(Name.c_str())));
				CurrentPreset->MarkPackageDirty();
				return bRemoved;
			});

			return sol::make_object(State, Handle);
		});
	}
}

class FNSAI_RemoteControlModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildRemoteControlDescriptor());
		Registrar.RegisterLuaBinding(
			RemoteControlExtensionId,
			TEXT("RemoteControl"),
			{
				{ TEXT("remote_control_preset(path)"), TEXT("Open Remote Control preset authoring handle"), TEXT("handle") },
				{ TEXT("remote_control_settings(opts?)"), TEXT("Inspect/configure Remote Control project settings"), TEXT("settings info") },
			},
			FLuaBindingFunc::CreateStatic(&BindRemoteControlLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(RemoteControlExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_RemoteControlModule, NSAI_RemoteControl_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIRemoteControlIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIRemoteControlIntegrationUnavailableModule, NSAI_RemoteControl_Integration)
#endif
