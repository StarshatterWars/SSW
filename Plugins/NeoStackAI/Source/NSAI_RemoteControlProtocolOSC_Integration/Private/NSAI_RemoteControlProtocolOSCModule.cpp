#ifndef WITH_NSAI_REMOTECONTROLPROTOCOLOSC_INTEGRATION
#define WITH_NSAI_REMOTECONTROLPROTOCOLOSC_INTEGRATION 0
#endif
#if WITH_NSAI_REMOTECONTROLPROTOCOLOSC_INTEGRATION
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
#include "ScopedTransaction.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* RemoteControlProtocolOSCExtensionId = TEXT("neostack.remote_control_protocol_osc");
	const FName OSCProtocolName(TEXT("OSC"));

	FNeoStackExtensionDescriptor BuildRemoteControlProtocolOSCDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = RemoteControlProtocolOSCExtensionId;
		Descriptor.DisplayName = TEXT("Remote Control Protocol OSC");
		Descriptor.ModuleName = TEXT("NSAI_RemoteControlProtocolOSC_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("remote-control");
		Descriptor.Description = TEXT("Author Remote Control OSC protocol bindings from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("remote-control"), TEXT("osc") };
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
			if (!Component)
			{
				continue;
			}

			if (Component->GetName().Equals(Owner, ESearchCase::IgnoreCase)
				|| Component->GetClass()->GetName().Equals(Owner, ESearchCase::IgnoreCase))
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
			if (!Property.IsValid() || !IsActorOwnedObject(Property->GetBoundObject(), Actor))
			{
				continue;
			}

			if (Property->CheckIsBoundToPropertyPath(PropertyPath) || Property->CheckIsBoundToString(PropertyPath))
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

		TWeakPtr<FRemoteControlProperty> Exposed = Preset->ExposeProperty(OwnerObject, FRCFieldPathInfo(PropertyPath), FRemoteControlPresetExposeArgs());
		return Exposed.Pin();
	}

	FString GetProtocolEntityPathName(const TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>>& EntityPtr)
	{
		if (!EntityPtr.IsValid())
		{
			return FString();
		}

		FRemoteControlProtocolEntity* Entity = EntityPtr->Cast<FRemoteControlProtocolEntity>();
		if (const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(EntityPtr->GetStruct()))
		{
			if (FNameProperty* PathNameProperty = FindFProperty<FNameProperty>(ScriptStruct, TEXT("PathName")))
			{
				return Entity ? PathNameProperty->GetPropertyValue_InContainer(Entity).ToString() : FString();
			}
		}

		return FString();
	}

	bool SetProtocolEntityPathName(const TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>>& EntityPtr, const FString& PathName)
	{
		if (!EntityPtr.IsValid() || PathName.IsEmpty())
		{
			return false;
		}

		FRemoteControlProtocolEntity* Entity = EntityPtr->Cast<FRemoteControlProtocolEntity>();
		const UScriptStruct* ScriptStruct = Cast<UScriptStruct>(EntityPtr->GetStruct());
		FNameProperty* PathNameProperty = ScriptStruct ? FindFProperty<FNameProperty>(ScriptStruct, TEXT("PathName")) : nullptr;
		if (!Entity || !PathNameProperty)
		{
			return false;
		}

		PathNameProperty->SetPropertyValue_InContainer(Entity, FName(*PathName));
		return true;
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
				if (Binding.GetProtocolName() != OSCProtocolName)
				{
					continue;
				}

				const TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Binding.GetRemoteControlProtocolEntityPtr();
				sol::table Row = Lua.create_table();
				Row["index"] = RowIndex;
				Row["binding_id"] = TCHAR_TO_UTF8(*Binding.GetId().ToString(EGuidFormats::Digits));
				Row["property_guid"] = TCHAR_TO_UTF8(*Binding.GetPropertyId().ToString(EGuidFormats::Digits));
				Row["protocol"] = "OSC";
				Row["path_name"] = TCHAR_TO_UTF8(*GetProtocolEntityPathName(EntityPtr));
				Row["field_label"] = TCHAR_TO_UTF8(*Property->GetLabel().ToString());
				Row["field_id"] = TCHAR_TO_UTF8(*Property->GetId().ToString(EGuidFormats::Digits));
				Row["field_path"] = TCHAR_TO_UTF8(*Property->FieldPathInfo.ToString());
				Row["bound_object"] = BoundObject ? TCHAR_TO_UTF8(*BoundObject->GetName()) : "";
				sol::table Mappings = Lua.create_table();
				int32 MappingIndex = 1;
				const_cast<FRemoteControlProtocolBinding&>(Binding).ForEachMapping([&](FRemoteControlProtocolMapping& Mapping)
				{
					sol::table MappingRow = Lua.create_table();
					MappingRow["id"] = TCHAR_TO_UTF8(*Mapping.GetId().ToString(EGuidFormats::Digits));
					MappingRow["range"] = Mapping.GetRangeValue<float>();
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
		Info["preset_path"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
		sol::table Bindings = BuildBindingRows(Lua, Preset, Actor);
		Info["bindings"] = Bindings;
		Info["binding_count"] = static_cast<int32>(Bindings.size());
		return Info;
	}

	UObject* GetOSCSettingsObject()
	{
		UClass* SettingsClass = FindObject<UClass>(nullptr, TEXT("/Script/RemoteControlProtocolOSC.RemoteControlProtocolOSCSettings"));
		return SettingsClass ? GetMutableDefault<UObject>(SettingsClass) : nullptr;
	}

	sol::table BuildSettingsInfo(sol::state_view Lua)
	{
		sol::table Info = Lua.create_table();
		sol::table Servers = Lua.create_table();
		Info["server_count"] = 0;
		Info["servers"] = Servers;

		UObject* Settings = GetOSCSettingsObject();
		FArrayProperty* ServersProperty = Settings ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ServersSettings")) : nullptr;
		FStructProperty* ServerStructProperty = ServersProperty ? CastField<FStructProperty>(ServersProperty->Inner) : nullptr;
		FStrProperty* ServerAddressProperty = ServerStructProperty && ServerStructProperty->Struct
			? FindFProperty<FStrProperty>(ServerStructProperty->Struct, TEXT("ServerAddress"))
			: nullptr;
		if (!Settings || !ServersProperty || !ServerStructProperty || !ServerAddressProperty)
		{
			return Info;
		}

		FScriptArrayHelper Helper(ServersProperty, ServersProperty->ContainerPtrToValuePtr<void>(Settings));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			uint8* Item = Helper.GetRawPtr(Index);
			sol::table Row = Lua.create_table();
			Row["index"] = Index + 1;
			Row["server_address"] = TCHAR_TO_UTF8(*ServerAddressProperty->GetPropertyValue_InContainer(Item));
			Servers[Index + 1] = Row;
		}

		Info["server_count"] = Helper.Num();
		return Info;
	}

	bool ConfigureOSCSettings(const TArray<FString>& ServerAddresses)
	{
		UObject* Settings = GetOSCSettingsObject();
		FArrayProperty* ServersProperty = Settings ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ServersSettings")) : nullptr;
		FStructProperty* ServerStructProperty = ServersProperty ? CastField<FStructProperty>(ServersProperty->Inner) : nullptr;
		FStrProperty* ServerAddressProperty = ServerStructProperty && ServerStructProperty->Struct
			? FindFProperty<FStrProperty>(ServerStructProperty->Struct, TEXT("ServerAddress"))
			: nullptr;
		if (!Settings || !ServersProperty || !ServerStructProperty || !ServerAddressProperty || ServerAddresses.IsEmpty())
		{
			return false;
		}

		Settings->Modify();
		FScriptArrayHelper Helper(ServersProperty, ServersProperty->ContainerPtrToValuePtr<void>(Settings));
		Helper.EmptyAndAddValues(ServerAddresses.Num());
		for (int32 Index = 0; Index < ServerAddresses.Num(); ++Index)
		{
			uint8* Item = Helper.GetRawPtr(Index);
			ServerStructProperty->InitializeValue(Item);
			ServerAddressProperty->SetPropertyValue_InContainer(Item, ServerAddresses[Index]);
		}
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
			const float Range = static_cast<float>(Entry.get_or("range", 0.0));
			const bool Value = Entry.get_or("value", false);
			FRemoteControlProtocolMapping Mapping(ReflectedProperty, Entity->GetRangePropertySize());
			Mapping.SetRangeValue<float>(Range);
			Mapping.SetMappingValueAsPrimitive<bool>(Value);
			Binding.AddMapping(Mapping);
		}
	}

	void BindRemoteControlProtocolOSCLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("remote_control_protocol_osc", [](sol::this_state S) -> sol::object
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
				const std::string OSCPathString = Options.get_or<std::string>("path", "");
				UObject* OwnerObject = ResolveOwnerObject(Actor, UTF8_TO_TCHAR(OwnerString.c_str()));
				if (!Preset || !Actor || !OwnerObject || PropertyPathString.empty() || OSCPathString.empty())
				{
					return sol::lua_nil;
				}

				TSharedPtr<IRemoteControlProtocol> Protocol = IRemoteControlProtocolModule::Get().GetProtocolByName(OSCProtocolName);
				if (!Protocol.IsValid())
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlProtocolOSC", "AddOSCBinding", "NeoStack: Add Remote Control OSC Binding"));
				Preset->Modify();
				TSharedPtr<FRemoteControlProperty> Property = ExposeOrFindProperty(Preset, Actor, OwnerObject, UTF8_TO_TCHAR(PropertyPathString.c_str()));
				FProperty* ReflectedProperty = Property.IsValid() ? Property->GetProperty() : nullptr;
				if (!Property.IsValid() || !ReflectedProperty)
				{
					return sol::lua_nil;
				}

				TSharedPtr<TStructOnScope<FRemoteControlProtocolEntity>> EntityPtr = Protocol->CreateNewProtocolEntity(ReflectedProperty, Preset, Property->GetId());
				if (!SetProtocolEntityPathName(EntityPtr, UTF8_TO_TCHAR(OSCPathString.c_str())))
				{
					return sol::lua_nil;
				}

				FRemoteControlProtocolBinding Binding(OSCProtocolName, Property->GetId(), EntityPtr);
				AddBoolMappings(Binding, ReflectedProperty, Options["mappings"]);
				Property->ProtocolBindings.Add(Binding);
				Protocol->Bind(EntityPtr);
				Preset->MarkPackageDirty();

				return sol::make_object(Lua, BuildInfo(Lua, Preset, Actor));
			});

			Handle.set_function("info", [](sol::this_state InnerS, sol::table, const std::string& PresetPath, sol::optional<std::string> ActorId) -> sol::object
			{
				sol::state_view Lua(InnerS);
				URemoteControlPreset* Preset = LoadPreset(PresetPath);
				AActor* Actor = ActorId.has_value() ? FindActor(ActorId.value()) : nullptr;
				if (!Preset)
				{
					return sol::lua_nil;
				}
				return sol::make_object(Lua, BuildInfo(Lua, Preset, Actor));
			});

			Handle.set_function("configure_settings", [](sol::this_state InnerS, sol::table, sol::table Options) -> sol::object
			{
				sol::state_view Lua(InnerS);
				TArray<FString> Addresses;
				sol::object ServersObj = Options["servers"];
				if (ServersObj.is<sol::table>())
				{
					sol::table Servers = ServersObj.as<sol::table>();
					for (int Index = 1; ; ++Index)
					{
						sol::object Value = Servers[Index];
						if (Value.is<sol::lua_nil_t>())
						{
							break;
						}
						if (Value.is<std::string>())
						{
							Addresses.Add(UTF8_TO_TCHAR(Value.as<std::string>().c_str()));
						}
					}
				}
				if (!ConfigureOSCSettings(Addresses))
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

class FNSAI_RemoteControlProtocolOSCModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildRemoteControlProtocolOSCDescriptor());
		Registrar.RegisterLuaBinding(
			RemoteControlProtocolOSCExtensionId,
			TEXT("RemoteControlProtocolOSC"),
			{
				{ TEXT("remote_control_protocol_osc()"), TEXT("Open Remote Control OSC protocol authoring handle"), TEXT("handle") },
				{ TEXT("handle:add_binding(preset_path, actor, {owner='root', property='bVisible', path='/NeoStack/Visible'})"), TEXT("Expose a property and add a persisted OSC protocol binding"), TEXT("info") },
				{ TEXT("handle:configure_settings({servers={'127.0.0.1:8001'}})"), TEXT("Configure OSC server address settings"), TEXT("settings info") }
			},
			FLuaBindingFunc::CreateStatic(&BindRemoteControlProtocolOSCLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(RemoteControlProtocolOSCExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_RemoteControlProtocolOSCModule, NSAI_RemoteControlProtocolOSC_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIRemoteControlProtocolOSCIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIRemoteControlProtocolOSCIntegrationUnavailableModule, NSAI_RemoteControlProtocolOSC_Integration)
#endif
