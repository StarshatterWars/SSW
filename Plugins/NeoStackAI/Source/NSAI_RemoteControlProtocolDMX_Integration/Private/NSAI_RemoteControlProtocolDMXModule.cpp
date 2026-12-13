#ifndef WITH_NSAI_REMOTECONTROLPROTOCOLDMX_INTEGRATION
#define WITH_NSAI_REMOTECONTROLPROTOCOLDMX_INTEGRATION 0
#endif
#if WITH_NSAI_REMOTECONTROLPROTOCOLDMX_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "IRemoteControlProtocolModule.h"
#include "Library/DMXEntityFixturePatch.h"
#include "Library/DMXEntityFixtureType.h"
#include "Library/DMXLibrary.h"
#include "Library/RemoteControlDMXLibraryProxy.h"
#include "RemoteControlEntity.h"
#include "RemoteControlField.h"
#include "RemoteControlFieldPath.h"
#include "RemoteControlDMXUserData.h"
#include "RemoteControlPreset.h"
#include "RemoteControlProtocolBinding.h"
#include "RemoteControlProtocolDMX.h"
#include "ScopedTransaction.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* RemoteControlProtocolDMXExtensionId = TEXT("neostack.remote_control_protocol_dmx");
	const FName DMXProtocolName(TEXT("DMX"));

	FNeoStackExtensionDescriptor BuildRemoteControlProtocolDMXDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = RemoteControlProtocolDMXExtensionId;
		Descriptor.DisplayName = TEXT("Remote Control Protocol DMX");
		Descriptor.ModuleName = TEXT("NSAI_RemoteControlProtocolDMX_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("remote-control");
		Descriptor.Description = TEXT("Author Remote Control DMX protocol bindings from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("remote-control"), TEXT("dmx") };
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

	TSharedPtr<FRemoteControlProperty> FindExposedProperty(URemoteControlPreset* Preset, AActor* Actor, UObject* OwnerObject, const FString& PropertyPath)
	{
		if (!Preset || !Actor || !OwnerObject)
		{
			return nullptr;
		}
		for (const TWeakPtr<FRemoteControlProperty>& PropertyWeak : Preset->GetExposedEntities<FRemoteControlProperty>())
		{
			const TSharedPtr<FRemoteControlProperty> Property = PropertyWeak.Pin();
			if (Property.IsValid()
				&& IsActorOwnedObject(Property->GetBoundObject(), Actor)
				&& (Property->CheckIsBoundToPropertyPath(PropertyPath) || Property->CheckIsBoundToString(PropertyPath)))
			{
				return Property;
			}
		}
		return nullptr;
	}

	TSharedPtr<FRemoteControlProperty> ExposeOrFindProperty(URemoteControlPreset* Preset, AActor* Actor, UObject* OwnerObject, const FString& PropertyPath)
	{
		if (TSharedPtr<FRemoteControlProperty> Existing = FindExposedProperty(Preset, Actor, OwnerObject, PropertyPath))
		{
			return Existing;
		}
		if (!Preset || !OwnerObject || PropertyPath.IsEmpty())
		{
			return nullptr;
		}
		return Preset->ExposeProperty(OwnerObject, FRCFieldPathInfo(PropertyPath), FRemoteControlPresetExposeArgs()).Pin();
	}

	EDMXFixtureSignalFormat ReadSignalFormat(const std::string& Value)
	{
		const FString Text = UTF8_TO_TCHAR(Value.c_str());
		if (Text.Equals(TEXT("16bit"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("E16Bit"), ESearchCase::IgnoreCase))
		{
			return EDMXFixtureSignalFormat::E16Bit;
		}
		if (Text.Equals(TEXT("24bit"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("E24Bit"), ESearchCase::IgnoreCase))
		{
			return EDMXFixtureSignalFormat::E24Bit;
		}
		if (Text.Equals(TEXT("32bit"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("E32Bit"), ESearchCase::IgnoreCase))
		{
			return EDMXFixtureSignalFormat::E32Bit;
		}
		return EDMXFixtureSignalFormat::E8Bit;
	}

	const TCHAR* SignalFormatToName(EDMXFixtureSignalFormat Format)
	{
		switch (Format)
		{
		case EDMXFixtureSignalFormat::E16Bit: return TEXT("E16Bit");
		case EDMXFixtureSignalFormat::E24Bit: return TEXT("E24Bit");
		case EDMXFixtureSignalFormat::E32Bit: return TEXT("E32Bit");
		case EDMXFixtureSignalFormat::E8Bit:
		default:
			return TEXT("E8Bit");
		}
	}

	ERemoteControlDMXPatchGroupMode ReadPatchGroupMode(const FString& Value, ERemoteControlDMXPatchGroupMode DefaultValue)
	{
		if (Value.Equals(TEXT("property"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("GroupByProperty"), ESearchCase::IgnoreCase))
		{
			return ERemoteControlDMXPatchGroupMode::GroupByProperty;
		}
		if (Value.Equals(TEXT("owner"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("GroupByOwner"), ESearchCase::IgnoreCase))
		{
			return ERemoteControlDMXPatchGroupMode::GroupByOwner;
		}
		return DefaultValue;
	}

	const TCHAR* PatchGroupModeToName(ERemoteControlDMXPatchGroupMode Mode)
	{
		switch (Mode)
		{
		case ERemoteControlDMXPatchGroupMode::GroupByProperty:
			return TEXT("GroupByProperty");
		case ERemoteControlDMXPatchGroupMode::GroupByOwner:
		default:
			return TEXT("GroupByOwner");
		}
	}

	void AddBoolMappings(FRemoteControlProtocolBinding& Binding, FProperty* ReflectedProperty, sol::object MappingsObject)
	{
		if (!CastField<FBoolProperty>(ReflectedProperty) || !MappingsObject.is<sol::table>())
		{
			return;
		}

		FRemoteControlProtocolEntity* Entity = Binding.GetRemoteControlProtocolEntityPtr().IsValid()
			? Binding.GetRemoteControlProtocolEntityPtr()->Get()
			: nullptr;
		if (!Entity)
		{
			return;
		}

		Binding.ClearMappings();
		sol::table Mappings = MappingsObject.as<sol::table>();
		for (int Index = 1; ; ++Index)
		{
			sol::object EntryObject = Mappings[Index];
			if (EntryObject.is<sol::lua_nil_t>())
			{
				break;
			}
			if (!EntryObject.is<sol::table>())
			{
				continue;
			}

			sol::table Entry = EntryObject.as<sol::table>();
			const double RawRange = Entry.get_or("range", 0.0);
			const uint32 Range = RawRange < 0.0 ? 0u : static_cast<uint32>(RawRange);
			const bool Value = Entry.get_or("value", false);
			FRemoteControlProtocolMapping Mapping(ReflectedProperty, Entity->GetRangePropertySize());
			switch (Entity->GetRangePropertySize())
			{
			case sizeof(uint8):
				Mapping.SetRangeValue<uint8>(static_cast<uint8>(FMath::Min<uint32>(Range, TNumericLimits<uint8>::Max())));
				break;
			case sizeof(uint16):
				Mapping.SetRangeValue<uint16>(static_cast<uint16>(FMath::Min<uint32>(Range, TNumericLimits<uint16>::Max())));
				break;
			case sizeof(uint32):
			default:
				Mapping.SetRangeValue<uint32>(Range);
				break;
			}
			Mapping.SetMappingValueAsPrimitive<bool>(Value);
			Binding.AddMapping(Mapping);
		}
	}

	double GetMappingRangeAsDouble(FRemoteControlProtocolMapping& Mapping, const FRemoteControlProtocolEntity* Entity)
	{
		if (!Entity)
		{
			return 0.0;
		}

		switch (Entity->GetRangePropertySize())
		{
		case sizeof(uint8):
			return static_cast<double>(Mapping.GetRangeValue<uint8>());
		case sizeof(uint16):
			return static_cast<double>(Mapping.GetRangeValue<uint16>());
		case sizeof(uint32):
		default:
			return static_cast<double>(Mapping.GetRangeValue<uint32>());
		}
	}

	sol::table BuildDMXLibraryInfo(sol::state_view Lua, UDMXLibrary* Library)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Library != nullptr;
		Info["path"] = Library ? TCHAR_TO_UTF8(*Library->GetPathName()) : "";
		Info["fixture_type_count"] = 0;
		Info["fixture_patch_count"] = 0;
		Info["fixture_types"] = Lua.create_table();
		Info["fixture_patches"] = Lua.create_table();
		if (!Library)
		{
			return Info;
		}

		TArray<UDMXEntityFixtureType*> FixtureTypes = Library->GetEntitiesTypeCast<UDMXEntityFixtureType>();
		TArray<UDMXEntityFixturePatch*> FixturePatches = Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>();
		Info["fixture_type_count"] = FixtureTypes.Num();
		Info["fixture_patch_count"] = FixturePatches.Num();

		sol::table Types = Lua.create_table();
		for (int32 TypeIndex = 0; TypeIndex < FixtureTypes.Num(); ++TypeIndex)
		{
			const UDMXEntityFixtureType* FixtureType = FixtureTypes[TypeIndex];
			sol::table Row = Lua.create_table();
			Row["name"] = FixtureType ? TCHAR_TO_UTF8(*FixtureType->Name) : "";
			Row["mode_count"] = FixtureType ? FixtureType->Modes.Num() : 0;
			sol::table Modes = Lua.create_table();
			if (FixtureType)
			{
				for (int32 ModeIndex = 0; ModeIndex < FixtureType->Modes.Num(); ++ModeIndex)
				{
					const FDMXFixtureMode& Mode = FixtureType->Modes[ModeIndex];
					sol::table ModeRow = Lua.create_table();
					ModeRow["index"] = ModeIndex;
					ModeRow["name"] = TCHAR_TO_UTF8(*Mode.ModeName);
					ModeRow["function_count"] = Mode.Functions.Num();
					ModeRow["channel_span"] = Mode.ChannelSpan;
					sol::table Functions = Lua.create_table();
					for (int32 FunctionIndex = 0; FunctionIndex < Mode.Functions.Num(); ++FunctionIndex)
					{
						const FDMXFixtureFunction& Function = Mode.Functions[FunctionIndex];
						sol::table FunctionRow = Lua.create_table();
						FunctionRow["index"] = FunctionIndex;
						FunctionRow["name"] = TCHAR_TO_UTF8(*Function.FunctionName);
						FunctionRow["attribute"] = TCHAR_TO_UTF8(*Function.Attribute.Name.ToString());
						FunctionRow["channel"] = Function.Channel;
						FunctionRow["last_channel"] = Function.GetLastChannel();
						FunctionRow["data_type"] = TCHAR_TO_UTF8(SignalFormatToName(Function.DataType));
						FunctionRow["use_lsb"] = Function.bUseLSBMode;
						Functions[FunctionIndex + 1] = FunctionRow;
					}
					ModeRow["functions"] = Functions;
					Modes[ModeIndex + 1] = ModeRow;
				}
			}
			Row["modes"] = Modes;
			Types[TypeIndex + 1] = Row;
		}
		Info["fixture_types"] = Types;

		sol::table Patches = Lua.create_table();
		for (int32 PatchIndex = 0; PatchIndex < FixturePatches.Num(); ++PatchIndex)
		{
			const UDMXEntityFixturePatch* Patch = FixturePatches[PatchIndex];
			sol::table Row = Lua.create_table();
			Row["name"] = Patch ? TCHAR_TO_UTF8(*Patch->Name) : "";
			Row["fixture_type"] = Patch && Patch->GetFixtureType() ? TCHAR_TO_UTF8(*Patch->GetFixtureType()->Name) : "";
			Row["universe"] = Patch ? Patch->GetUniverseID() : 0;
			Row["starting_channel"] = Patch ? Patch->GetStartingChannel() : 0;
			Row["ending_channel"] = Patch ? Patch->GetEndingChannel() : 0;
			Row["channel_span"] = Patch ? Patch->GetChannelSpan() : 0;
			Row["fixture_id"] = Patch ? Patch->GetFixtureID() : 0;
			Row["mvr_fixture_uuid"] = Patch ? TCHAR_TO_UTF8(*Patch->GetMVRFixtureUUID().ToString(EGuidFormats::Digits)) : "";
			sol::table Tags = Lua.create_table();
			if (Patch)
			{
				for (int32 TagIndex = 0; TagIndex < Patch->CustomTags.Num(); ++TagIndex)
				{
					Tags[TagIndex + 1] = TCHAR_TO_UTF8(*Patch->CustomTags[TagIndex].ToString());
				}
			}
			Row["tags"] = Tags;
			Row["tag_count"] = Patch ? Patch->CustomTags.Num() : 0;
			Patches[PatchIndex + 1] = Row;
		}
		Info["fixture_patches"] = Patches;
		return Info;
	}

	sol::table BuildUserDataInfo(sol::state_view Lua, URemoteControlPreset* Preset)
	{
		sol::table Info = Lua.create_table();
		URemoteControlDMXUserData* UserData = URemoteControlDMXUserData::GetOrCreateDMXUserData(Preset);
		URemoteControlDMXLibraryProxy* Proxy = UserData ? UserData->GetDMXLibraryProxy() : nullptr;
		Info["valid"] = UserData != nullptr;
		Info["patch_group_mode"] = UserData ? TCHAR_TO_UTF8(PatchGroupModeToName(UserData->GetPatchGroupMode())) : "";
		Info["auto_patch"] = UserData ? UserData->IsAutoPatch() : false;
		Info["auto_assign_from_universe"] = UserData ? UserData->GetAutoAssignFromUniverse() : 0;
		Info["proxy_patch_count"] = Proxy ? Proxy->GetPropertyPatches().Num() : 0;
		Info["dmx_library"] = BuildDMXLibraryInfo(Lua, UserData ? UserData->GetDMXLibrary() : nullptr);
		return Info;
	}

	sol::table BuildBindingRows(sol::state_view Lua, URemoteControlPreset* Preset, AActor* Actor)
	{
		sol::table Rows = Lua.create_table();
		if (!Preset)
		{
			return Rows;
		}

		int32 RowIndex = 1;
		for (const TWeakPtr<FRemoteControlProperty>& PropertyWeak : Preset->GetExposedEntities<FRemoteControlProperty>())
		{
			const TSharedPtr<FRemoteControlProperty> Property = PropertyWeak.Pin();
			if (!Property.IsValid())
			{
				continue;
			}
			UObject* BoundObject = Property->GetBoundObject();
			if (Actor && !IsActorOwnedObject(BoundObject, Actor))
			{
				continue;
			}
			for (const FRemoteControlProtocolBinding& Binding : Property->ProtocolBindings)
			{
				if (Binding.GetProtocolName() != DMXProtocolName)
				{
					continue;
				}
				const TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Binding.GetRemoteControlProtocolEntityPtr();
				const FRemoteControlDMXProtocolEntity* Entity = EntityPtr.IsValid() ? EntityPtr->Cast<FRemoteControlDMXProtocolEntity>() : nullptr;
				sol::table Row = Lua.create_table();
				Row["index"] = RowIndex;
				Row["binding_id"] = TCHAR_TO_UTF8(*Binding.GetId().ToString(EGuidFormats::Digits));
				Row["property_guid"] = TCHAR_TO_UTF8(*Binding.GetPropertyId().ToString(EGuidFormats::Digits));
				Row["protocol"] = "DMX";
				Row["field_label"] = TCHAR_TO_UTF8(*Property->GetLabel().ToString());
				Row["field_id"] = TCHAR_TO_UTF8(*Property->GetId().ToString(EGuidFormats::Digits));
				Row["field_path"] = TCHAR_TO_UTF8(*Property->FieldPathInfo.ToString());
				Row["bound_object"] = BoundObject ? TCHAR_TO_UTF8(*BoundObject->GetName()) : "";
				Row["attribute_name"] = Entity ? TCHAR_TO_UTF8(*Entity->ExtraSetting.AttributeName.ToString()) : "";
				Row["function_index"] = Entity ? Entity->ExtraSetting.FunctionIndex : INDEX_NONE;
				Row["use_lsb"] = Entity ? Entity->ExtraSetting.bUseLSB : false;
				Row["data_type"] = Entity ? TCHAR_TO_UTF8(SignalFormatToName(Entity->ExtraSetting.DataType)) : "";
				Row["is_primary_patch"] = Entity ? Entity->ExtraSetting.bIsPrimaryPatch : false;
				Row["range_property_size"] = Entity ? Entity->GetRangePropertySize() : 0;
				Row["range_property_max"] = Entity ? TCHAR_TO_UTF8(*Entity->GetRangePropertyMaxValue()) : "";
				UDMXEntityFixturePatch* FixturePatch = Entity ? Entity->ExtraSetting.FixturePatchReference.GetFixturePatch() : nullptr;
				Row["fixture_patch"] = FixturePatch ? TCHAR_TO_UTF8(*FixturePatch->Name) : "";
				Row["fixture_patch_universe"] = FixturePatch ? FixturePatch->GetUniverseID() : 0;
				Row["fixture_patch_starting_channel"] = FixturePatch ? FixturePatch->GetStartingChannel() : 0;
				sol::table Mappings = Lua.create_table();
				int32 MappingIndex = 1;
				const_cast<FRemoteControlProtocolBinding&>(Binding).ForEachMapping([&](FRemoteControlProtocolMapping& Mapping)
				{
					sol::table MappingRow = Lua.create_table();
					MappingRow["id"] = TCHAR_TO_UTF8(*Mapping.GetId().ToString(EGuidFormats::Digits));
					MappingRow["range"] = GetMappingRangeAsDouble(Mapping, Entity);
					if (CastField<FBoolProperty>(Property->GetProperty()))
					{
						MappingRow["value"] = Mapping.GetMappingValueAsPrimitive<bool>();
					}
					Mappings[MappingIndex++] = MappingRow;
				});
				Row["mappings"] = Mappings;
				Row["mapping_count"] = MappingIndex - 1;
				Rows[RowIndex++] = Row;
			}
		}
		return Rows;
	}

	sol::table BuildInfo(sol::state_view Lua, URemoteControlPreset* Preset, AActor* Actor)
	{
		sol::table Info = Lua.create_table();
		sol::table Bindings = BuildBindingRows(Lua, Preset, Actor);
		Info["preset_path"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
		Info["bindings"] = Bindings;
		Info["binding_count"] = static_cast<int32>(Bindings.size());
		Info["user_data"] = BuildUserDataInfo(Lua, Preset);
		return Info;
	}

	void BindRemoteControlProtocolDMXLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("remote_control_protocol_dmx", [](sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Handle = LuaView.create_table();

			Handle.set_function("add_binding", [](sol::this_state InnerS, sol::table, const std::string& PresetPath, const std::string& ActorId, sol::table Options) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				AActor* Actor = FindActor(ActorId);
				const std::string OwnerString = Options.get_or<std::string>("owner", "root");
				const std::string PropertyPathString = Options.get_or<std::string>("property", "");
				const std::string AttributeNameString = Options.get_or<std::string>("attribute", "NeoStack");
				const std::string DataTypeString = Options.get_or<std::string>("data_type", "8bit");
				const int32 FunctionIndex = Options.get_or("function_index", 0);
				const bool bUseLSB = Options.get_or("use_lsb", false);
				const bool bIsPrimaryPatch = Options.get_or("is_primary_patch", true);
				const bool bBindProtocol = Options.get_or("bind", false);
				UObject* OwnerObject = ResolveOwnerObject(Actor, UTF8_TO_TCHAR(OwnerString.c_str()));
				if (!Preset || !Actor || !OwnerObject || PropertyPathString.empty() || AttributeNameString.empty() || FunctionIndex < 0)
				{
					return sol::lua_nil;
				}

				TSharedPtr<IRemoteControlProtocol> Protocol = IRemoteControlProtocolModule::Get().GetProtocolByName(DMXProtocolName);
				if (!Protocol.IsValid())
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlProtocolDMX", "AddDMXBinding", "NeoStack: Add Remote Control DMX Binding"));
				Preset->Modify();
				TSharedPtr<FRemoteControlProperty> Property = ExposeOrFindProperty(Preset, Actor, OwnerObject, UTF8_TO_TCHAR(PropertyPathString.c_str()));
				FProperty* ReflectedProperty = Property.IsValid() ? Property->GetProperty() : nullptr;
				if (!Property.IsValid() || !ReflectedProperty)
				{
					return sol::lua_nil;
				}

				TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Protocol->CreateNewProtocolEntity(ReflectedProperty, Preset, Property->GetId());
				FRemoteControlDMXProtocolEntity* DMXEntity = EntityPtr.IsValid() ? EntityPtr->Cast<FRemoteControlDMXProtocolEntity>() : nullptr;
				if (!DMXEntity)
				{
					return sol::lua_nil;
				}

				DMXEntity->ExtraSetting.AttributeName = FName(UTF8_TO_TCHAR(AttributeNameString.c_str()));
				DMXEntity->ExtraSetting.FunctionIndex = FunctionIndex;
				DMXEntity->ExtraSetting.bUseLSB = bUseLSB;
				DMXEntity->ExtraSetting.DataType = ReadSignalFormat(DataTypeString);
				DMXEntity->ExtraSetting.bIsPrimaryPatch = bIsPrimaryPatch;

				FRemoteControlProtocolBinding Binding(DMXProtocolName, Property->GetId(), EntityPtr);
				AddBoolMappings(Binding, ReflectedProperty, Options.get<sol::object>("mappings"));
				Property->ProtocolBindings.Add(Binding);
				if (bBindProtocol)
				{
					Protocol->Bind(EntityPtr);
				}
				Preset->MarkPackageDirty();
				return sol::make_object(Lua, BuildInfo(Lua, Preset, Actor));
			});

			Handle.set_function("configure_user_data", [](sol::this_state InnerS, sol::table, const std::string& PresetPath, sol::table Options) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				URemoteControlDMXUserData* UserData = URemoteControlDMXUserData::GetOrCreateDMXUserData(Preset);
				if (!Preset || !UserData)
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlProtocolDMX", "ConfigureDMXUserData", "NeoStack: Configure Remote Control DMX User Data"));
				Preset->Modify();
				UserData->Modify();
				if (sol::optional<std::string> Mode = Options.get<sol::optional<std::string>>("patch_group_mode"))
				{
					UserData->SetPatchGroupMode(ReadPatchGroupMode(UTF8_TO_TCHAR(Mode->c_str()), UserData->GetPatchGroupMode()));
				}
				if (Options.get<sol::optional<bool>>("auto_patch"))
				{
					UserData->SetAutoPatchEnabled(Options.get_or("auto_patch", UserData->IsAutoPatch()));
				}
				if (Options.get<sol::optional<double>>("auto_assign_from_universe"))
				{
					UserData->SetAutoAssignFromUniverse(static_cast<int32>(Options.get_or("auto_assign_from_universe", static_cast<double>(UserData->GetAutoAssignFromUniverse()))));
				}
				if (Options.get_or("refresh", false))
				{
					if (URemoteControlDMXLibraryProxy* Proxy = UserData->GetDMXLibraryProxy())
					{
						Proxy->Refresh();
					}
				}
				Preset->MarkPackageDirty();
				return sol::make_object(Lua, BuildInfo(Lua, Preset, nullptr));
			});

			Handle.set_function("info", [](sol::this_state InnerS, sol::table, const std::string& PresetPath, sol::optional<std::string> ActorId) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				AActor* Actor = ActorId.has_value() ? FindActor(ActorId.value()) : nullptr;
				return Preset ? sol::make_object(Lua, BuildInfo(Lua, Preset, Actor)) : sol::lua_nil;
			});

			Handle.set_function("refresh", [](sol::this_state InnerS, sol::table, const std::string& PresetPath) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				URemoteControlDMXUserData* UserData = URemoteControlDMXUserData::GetOrCreateDMXUserData(Preset);
				if (!Preset || !UserData || !UserData->GetDMXLibraryProxy())
				{
					return sol::lua_nil;
				}
				Preset->Modify();
				UserData->GetDMXLibraryProxy()->Refresh();
				Preset->MarkPackageDirty();
				return sol::make_object(Lua, BuildInfo(Lua, Preset, nullptr));
			});

			return sol::make_object(LuaView, Handle);
		});
	}
}

class FNSAI_RemoteControlProtocolDMXModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildRemoteControlProtocolDMXDescriptor());
		Registrar.RegisterLuaBinding(
			RemoteControlProtocolDMXExtensionId,
			TEXT("RemoteControlProtocolDMX"),
			{
				{ TEXT("remote_control_protocol_dmx()"), TEXT("Open Remote Control DMX protocol authoring handle"), TEXT("handle") },
				{ TEXT("handle:add_binding(preset_path, actor, {owner='root', property='bVisible', attribute='Dimmer', data_type='16bit'})"), TEXT("Expose a property and add a persisted DMX protocol binding"), TEXT("info") },
				{ TEXT("handle:configure_user_data(preset_path, params)"), TEXT("Configure per-preset DMX user data and refresh generated library state"), TEXT("info") }
			},
			FLuaBindingFunc::CreateStatic(&BindRemoteControlProtocolDMXLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(RemoteControlProtocolDMXExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_RemoteControlProtocolDMXModule, NSAI_RemoteControlProtocolDMX_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIRemoteControlProtocolDMXIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIRemoteControlProtocolDMXIntegrationUnavailableModule, NSAI_RemoteControlProtocolDMX_Integration)
#endif
