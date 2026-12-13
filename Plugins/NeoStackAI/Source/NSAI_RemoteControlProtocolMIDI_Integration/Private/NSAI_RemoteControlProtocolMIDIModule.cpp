#ifndef WITH_NSAI_REMOTECONTROLPROTOCOLMIDI_INTEGRATION
#define WITH_NSAI_REMOTECONTROLPROTOCOLMIDI_INTEGRATION 0
#endif
#if WITH_NSAI_REMOTECONTROLPROTOCOLMIDI_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "IRemoteControlProtocolModule.h"
#include "RemoteControlEntity.h"
#include "RemoteControlField.h"
#include "RemoteControlFieldPath.h"
#include "RemoteControlPreset.h"
#include "RemoteControlProtocolBinding.h"
#include "RemoteControlProtocolMIDI.h"
#include "RemoteControlProtocolMIDISettings.h"
#include "ScopedTransaction.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* RemoteControlProtocolMIDIExtensionId = TEXT("neostack.remote_control_protocol_midi");
	const FName MIDIProtocolName(TEXT("MIDI"));

	FNeoStackExtensionDescriptor BuildRemoteControlProtocolMIDIDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = RemoteControlProtocolMIDIExtensionId;
		Descriptor.DisplayName = TEXT("Remote Control Protocol MIDI");
		Descriptor.ModuleName = TEXT("NSAI_RemoteControlProtocolMIDI_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("remote-control");
		Descriptor.Description = TEXT("Author Remote Control MIDI protocol bindings from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("remote-control"), TEXT("midi") };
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

	const TCHAR* MIDIEventTypeToName(EMIDIEventType EventType)
	{
		switch (EventType)
		{
		case EMIDIEventType::NoteOn: return TEXT("NoteOn");
		case EMIDIEventType::NoteOff: return TEXT("NoteOff");
		case EMIDIEventType::ControlChange: return TEXT("ControlChange");
		case EMIDIEventType::ChannelAfterTouch: return TEXT("ChannelAfterTouch");
		default: return TEXT("Unknown");
		}
	}

	EMIDIEventType ReadMIDIEventType(const std::string& Value)
	{
		const FString Text = UTF8_TO_TCHAR(Value.c_str());
		if (Text.Equals(TEXT("note_on"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("NoteOn"), ESearchCase::IgnoreCase))
		{
			return EMIDIEventType::NoteOn;
		}
		if (Text.Equals(TEXT("channel_after_touch"), ESearchCase::IgnoreCase) || Text.Equals(TEXT("ChannelAfterTouch"), ESearchCase::IgnoreCase))
		{
			return EMIDIEventType::ChannelAfterTouch;
		}
		return EMIDIEventType::ControlChange;
	}

	sol::table BuildMIDIDeviceTable(sol::state_view Lua, const FRemoteControlMIDIDevice& Device)
	{
		sol::table Row = Lua.create_table();
		Row["selector"] = static_cast<int32>(Device.DeviceSelector);
		Row["resolved_device_id"] = Device.ResolvedDeviceId;
		Row["device_name"] = TCHAR_TO_UTF8(*Device.DeviceName.ToString());
		Row["device_id"] = Device.DeviceId;
		Row["device_is_available"] = Device.bDeviceIsAvailable;
		return Row;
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
				if (Binding.GetProtocolName() != MIDIProtocolName)
				{
					continue;
				}
				const TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Binding.GetRemoteControlProtocolEntityPtr();
				const FRemoteControlMIDIProtocolEntity* Entity = EntityPtr.IsValid() ? EntityPtr->Cast<FRemoteControlMIDIProtocolEntity>() : nullptr;
				sol::table Row = Lua.create_table();
				Row["index"] = RowIndex;
				Row["binding_id"] = TCHAR_TO_UTF8(*Binding.GetId().ToString(EGuidFormats::Digits));
				Row["property_guid"] = TCHAR_TO_UTF8(*Binding.GetPropertyId().ToString(EGuidFormats::Digits));
				Row["protocol"] = "MIDI";
				Row["field_label"] = TCHAR_TO_UTF8(*Property->GetLabel().ToString());
				Row["field_id"] = TCHAR_TO_UTF8(*Property->GetId().ToString(EGuidFormats::Digits));
				Row["field_path"] = TCHAR_TO_UTF8(*Property->FieldPathInfo.ToString());
				Row["bound_object"] = BoundObject ? TCHAR_TO_UTF8(*BoundObject->GetName()) : "";
				Row["event_type"] = Entity ? TCHAR_TO_UTF8(MIDIEventTypeToName(Entity->EventType)) : "";
				Row["message_data1"] = Entity ? Entity->MessageData1 : 0;
				Row["channel"] = Entity ? Entity->Channel : 0;
				Row["device"] = Entity ? BuildMIDIDeviceTable(Lua, Entity->Device) : Lua.create_table();
				sol::table Mappings = Lua.create_table();
				int32 MappingIndex = 1;
				const_cast<FRemoteControlProtocolBinding&>(Binding).ForEachMapping([&](FRemoteControlProtocolMapping& Mapping)
				{
					sol::table MappingRow = Lua.create_table();
					MappingRow["id"] = TCHAR_TO_UTF8(*Mapping.GetId().ToString(EGuidFormats::Digits));
					MappingRow["range"] = static_cast<int32>(Mapping.GetRangeValue<uint8>());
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
		return Info;
	}

	sol::table BuildSettingsInfo(sol::state_view Lua)
	{
		URemoteControlProtocolMIDISettings* Settings = GetMutableDefault<URemoteControlProtocolMIDISettings>();
		sol::table Info = Lua.create_table();
		Info["default_device"] = BuildMIDIDeviceTable(Lua, Settings->DefaultDevice);
		return Info;
	}

	bool ConfigureDefaultDevice(int32 DeviceId, const FString& DeviceName)
	{
		URemoteControlProtocolMIDISettings* Settings = GetMutableDefault<URemoteControlProtocolMIDISettings>();
		if (!Settings || DeviceId < 0)
		{
			return false;
		}
		Settings->Modify();
		Settings->DefaultDevice.DeviceSelector = DeviceName.IsEmpty()
			? ERemoteControlMIDIDeviceSelector::DeviceId
			: ERemoteControlMIDIDeviceSelector::DeviceName;
		Settings->DefaultDevice.DeviceId = DeviceId;
		Settings->DefaultDevice.ResolvedDeviceId = DeviceId;
		Settings->DefaultDevice.DeviceName = DeviceName.IsEmpty() ? NAME_None : FName(*DeviceName);
		Settings->DefaultDevice.bDeviceIsAvailable = false;
		Settings->SaveConfig();
		return true;
	}

	void AddBoolMappings(FRemoteControlProtocolBinding& Binding, FProperty* ReflectedProperty, sol::object MappingsObject)
	{
		FBoolProperty* BoolProperty = CastField<FBoolProperty>(ReflectedProperty);
		if (!BoolProperty || !MappingsObject.is<sol::table>())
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
			const int32 Range = Entry.get_or("range", 0);
			const bool Value = Entry.get_or("value", false);
			if (Range < 0 || Range > 255)
			{
				continue;
			}

			FRemoteControlProtocolMapping Mapping(ReflectedProperty, Entity->GetRangePropertySize());
			Mapping.SetRangeValue<uint8>(static_cast<uint8>(Range));
			Mapping.SetMappingValueAsPrimitive<bool>(Value);
			Binding.AddMapping(Mapping);
		}
	}

	void BindRemoteControlProtocolMIDILua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("remote_control_protocol_midi", [](sol::this_state S) -> sol::object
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
				const std::string EventTypeString = Options.get_or<std::string>("event_type", "control_change");
				const int32 Channel = Options.get_or("channel", 1);
				const int32 MessageData1 = Options.get_or("message_data1", 0);
				const int32 DeviceId = Options.get_or("device_id", 1);
				const std::string DeviceNameString = Options.get_or<std::string>("device_name", "");
				UObject* OwnerObject = ResolveOwnerObject(Actor, UTF8_TO_TCHAR(OwnerString.c_str()));
				if (!Preset || !Actor || !OwnerObject || PropertyPathString.empty() || Channel < 0 || MessageData1 < 0 || DeviceId < 0)
				{
					return sol::lua_nil;
				}

				TSharedPtr<IRemoteControlProtocol> Protocol = IRemoteControlProtocolModule::Get().GetProtocolByName(MIDIProtocolName);
				if (!Protocol.IsValid())
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlProtocolMIDI", "AddMIDIBinding", "NeoStack: Add Remote Control MIDI Binding"));
				Preset->Modify();
				TSharedPtr<FRemoteControlProperty> Property = ExposeOrFindProperty(Preset, Actor, OwnerObject, UTF8_TO_TCHAR(PropertyPathString.c_str()));
				FProperty* ReflectedProperty = Property.IsValid() ? Property->GetProperty() : nullptr;
				if (!Property.IsValid() || !ReflectedProperty)
				{
					return sol::lua_nil;
				}

				TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Protocol->CreateNewProtocolEntity(ReflectedProperty, Preset, Property->GetId());
				FRemoteControlMIDIProtocolEntity* MIDIEntity = EntityPtr.IsValid() ? EntityPtr->Cast<FRemoteControlMIDIProtocolEntity>() : nullptr;
				if (!MIDIEntity)
				{
					return sol::lua_nil;
				}

				MIDIEntity->EventType = ReadMIDIEventType(EventTypeString);
				MIDIEntity->Channel = Channel;
				MIDIEntity->MessageData1 = MessageData1;
				MIDIEntity->Device.DeviceSelector = DeviceNameString.empty()
					? ERemoteControlMIDIDeviceSelector::DeviceId
					: ERemoteControlMIDIDeviceSelector::DeviceName;
				MIDIEntity->Device.DeviceId = DeviceId;
				MIDIEntity->Device.ResolvedDeviceId = DeviceId;
				MIDIEntity->Device.DeviceName = DeviceNameString.empty() ? NAME_None : FName(UTF8_TO_TCHAR(DeviceNameString.c_str()));
				MIDIEntity->Device.bDeviceIsAvailable = false;

				FRemoteControlProtocolBinding Binding(MIDIProtocolName, Property->GetId(), EntityPtr);
				AddBoolMappings(Binding, ReflectedProperty, Options["mappings"]);
				Property->ProtocolBindings.Add(Binding);
				Preset->MarkPackageDirty();
				return sol::make_object(Lua, BuildInfo(Lua, Preset, Actor));
			});

			Handle.set_function("info", [](sol::this_state InnerS, sol::table, const std::string& PresetPath, sol::optional<std::string> ActorId) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				AActor* Actor = ActorId.has_value() ? FindActor(ActorId.value()) : nullptr;
				return Preset ? sol::make_object(Lua, BuildInfo(Lua, Preset, Actor)) : sol::lua_nil;
			});

			Handle.set_function("configure_settings", [](sol::this_state InnerS, sol::table, sol::table Options) -> sol::object
			{
				sol::state_view Lua(InnerS);
				const int32 DeviceId = Options.get_or("device_id", 1);
				const std::string DeviceName = Options.get_or<std::string>("device_name", "");
				if (!ConfigureDefaultDevice(DeviceId, UTF8_TO_TCHAR(DeviceName.c_str())))
				{
					return sol::lua_nil;
				}
				return sol::make_object(Lua, BuildSettingsInfo(Lua));
			});

			Handle.set_function("settings_info", [](sol::this_state InnerS, sol::table) -> sol::object
			{
				sol::state_view Lua(InnerS);
				return sol::make_object(Lua, BuildSettingsInfo(Lua));
			});

			return sol::make_object(LuaView, Handle);
		});
	}
}

class FNSAI_RemoteControlProtocolMIDIModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildRemoteControlProtocolMIDIDescriptor());
		Registrar.RegisterLuaBinding(
			RemoteControlProtocolMIDIExtensionId,
			TEXT("RemoteControlProtocolMIDI"),
			{
				{ TEXT("remote_control_protocol_midi()"), TEXT("Open Remote Control MIDI protocol authoring handle"), TEXT("handle") },
				{ TEXT("handle:add_binding(preset_path, actor, {owner='root', property='bVisible', event_type='control_change', channel=1, message_data1=74})"), TEXT("Expose a property and add a persisted MIDI protocol binding"), TEXT("info") },
				{ TEXT("handle:configure_settings({device_id=1})"), TEXT("Configure default MIDI device settings"), TEXT("settings info") }
			},
			FLuaBindingFunc::CreateStatic(&BindRemoteControlProtocolMIDILua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(RemoteControlProtocolMIDIExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_RemoteControlProtocolMIDIModule, NSAI_RemoteControlProtocolMIDI_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIRemoteControlProtocolMIDIIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIRemoteControlProtocolMIDIIntegrationUnavailableModule, NSAI_RemoteControlProtocolMIDI_Integration)
#endif
