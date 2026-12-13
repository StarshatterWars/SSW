#ifndef WITH_NSAI_REMOTECONTROLCOMPONENTS_INTEGRATION
#define WITH_NSAI_REMOTECONTROLCOMPONENTS_INTEGRATION 0
#endif
#if WITH_NSAI_REMOTECONTROLCOMPONENTS_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "RemoteControlField.h"
#include "RemoteControlFieldPath.h"
#include "RemoteControlPreset.h"
#include "RemoteControlPropertyIdRegistry.h"
#include "RemoteControlTrackerComponent.h"
#include "RemoteControlComponentsUtils.h"
#include "ScopedTransaction.h"
#include "Subsystems/RemoteControlComponentsSubsystem.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* RemoteControlComponentsExtensionId = TEXT("neostack.remote_control_components");
	TWeakObjectPtr<URemoteControlPreset> RegisteredPresetWeak;

	FNeoStackExtensionDescriptor BuildRemoteControlComponentsDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = RemoteControlComponentsExtensionId;
		Descriptor.DisplayName = TEXT("Remote Control Components");
		Descriptor.ModuleName = TEXT("NSAI_RemoteControlComponents_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("remote-control");
		Descriptor.Description = TEXT("Author Remote Control tracker components from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("remote-control"), TEXT("experimental") };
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

	URemoteControlPreset* CreateRegisteredPreset(bool bReplaceExisting)
	{
		UWorld* World = GetEditorWorld();
		URemoteControlComponentsSubsystem* Subsystem = URemoteControlComponentsSubsystem::Get();
		if (!World || !Subsystem)
		{
			return nullptr;
		}

		if (bReplaceExisting)
		{
			if (URemoteControlPreset* ExistingTrackedPreset = RegisteredPresetWeak.Get())
			{
				if (ExistingTrackedPreset->GetTypedOuter<UWorld>() == World)
				{
					Subsystem->UnregisterPreset(ExistingTrackedPreset);
				}
			}
			RegisteredPresetWeak.Reset();
		}

		if (URemoteControlPreset* ExistingPreset = RegisteredPresetWeak.Get())
		{
			if (ExistingPreset->GetTypedOuter<UWorld>() == World)
			{
				Subsystem->RegisterPreset(ExistingPreset);
				return ExistingPreset;
			}
		}

		URemoteControlPreset* Preset = NewObject<URemoteControlPreset>(
			World,
			URemoteControlPreset::StaticClass(),
			MakeUniqueObjectName(World, URemoteControlPreset::StaticClass(), TEXT("NeoStackRCComponentsPreset")),
			RF_Transactional);
		RegisteredPresetWeak = Preset;
		Subsystem->RegisterPreset(Preset);
		return Preset;
	}

	URemoteControlPreset* EnsureRegisteredPreset()
	{
		return CreateRegisteredPreset(false);
	}

	URemoteControlPreset* ResolveActivePresetForActor(AActor* Actor)
	{
		if (Actor)
		{
			if (const URemoteControlTrackerComponent* TrackerComponent = Actor->FindComponentByClass<URemoteControlTrackerComponent>())
			{
				if (URemoteControlPreset* CurrentPreset = TrackerComponent->GetCurrentPreset())
				{
					return CurrentPreset;
				}
			}
		}
		return EnsureRegisteredPreset();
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

	sol::table BuildTrackedPropertyInfo(sol::state_view Lua, URemoteControlTrackerComponent* TrackerComponent)
	{
		sol::table Rows = Lua.create_table();
		if (!TrackerComponent)
		{
			return Rows;
		}

		FArrayProperty* TrackedPropertiesProperty = FindFProperty<FArrayProperty>(URemoteControlTrackerComponent::StaticClass(), TEXT("TrackedProperties"));
		FStructProperty* TrackedPropertyStruct = TrackedPropertiesProperty ? CastField<FStructProperty>(TrackedPropertiesProperty->Inner) : nullptr;
		if (!TrackedPropertiesProperty || !TrackedPropertyStruct || !TrackedPropertyStruct->Struct)
		{
			return Rows;
		}

		FScriptArrayHelper Helper(TrackedPropertiesProperty, TrackedPropertiesProperty->ContainerPtrToValuePtr<void>(TrackerComponent));
		FStructProperty* FieldPathProperty = FindFProperty<FStructProperty>(TrackedPropertyStruct->Struct, TEXT("FieldPathInfo"));
		FNameProperty* PropertyIdProperty = FindFProperty<FNameProperty>(TrackedPropertyStruct->Struct, TEXT("PropertyId"));
		FBoolProperty* ExposedProperty = FindFProperty<FBoolProperty>(TrackedPropertyStruct->Struct, TEXT("bIsExposed"));

		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			uint8* Item = Helper.GetRawPtr(Index);
			sol::table Row = Lua.create_table();
			Row["index"] = Index + 1;
			Row["path"] = "";
			Row["property_id"] = "";
			Row["is_exposed"] = false;

			if (FieldPathProperty)
			{
				if (const FRCFieldPathInfo* FieldPathInfo = FieldPathProperty->ContainerPtrToValuePtr<FRCFieldPathInfo>(Item))
				{
					Row["path"] = TCHAR_TO_UTF8(*FieldPathInfo->ToString());
				}
			}
			if (PropertyIdProperty)
			{
				Row["property_id"] = TCHAR_TO_UTF8(*PropertyIdProperty->GetPropertyValue_InContainer(Item).ToString());
			}
			if (ExposedProperty)
			{
				Row["is_exposed"] = ExposedProperty->GetPropertyValue_InContainer(Item);
			}
			Rows[Index + 1] = Row;
		}

		return Rows;
	}

	bool IsActorOwnedObject(const UObject* Object, const AActor* Actor)
	{
		return Object && Actor && (Object == Actor || Object->GetTypedOuter<AActor>() == Actor);
	}

	sol::table BuildExposedPropertyInfo(sol::state_view Lua, URemoteControlPreset* Preset, AActor* Actor)
	{
		sol::table Rows = Lua.create_table();
		if (!Preset || !Actor)
		{
			return Rows;
		}

		int32 RowIndex = 1;
		for (const TWeakPtr<FRemoteControlProperty>& PropertyWeak : Preset->GetExposedEntities<FRemoteControlProperty>())
		{
			const TSharedPtr<FRemoteControlProperty> Property = PropertyWeak.Pin();
			UObject* BoundObject = Property.IsValid() ? Property->GetBoundObject() : nullptr;
			if (!Property.IsValid() || !IsActorOwnedObject(BoundObject, Actor))
			{
				continue;
			}

			sol::table Row = Lua.create_table();
			Row["index"] = RowIndex;
			Row["label"] = TCHAR_TO_UTF8(*Property->GetLabel().ToString());
			Row["path"] = TCHAR_TO_UTF8(*Property->FieldPathInfo.ToString());
			Row["field_name"] = TCHAR_TO_UTF8(*Property->FieldName.ToString());
			Row["property_id"] = TCHAR_TO_UTF8(*Property->PropertyId.ToString());
			Row["owner"] = BoundObject ? TCHAR_TO_UTF8(*BoundObject->GetName()) : "";
			Rows[RowIndex++] = Row;
		}

		return Rows;
	}

	int32 CountExposedPropertiesForActor(URemoteControlPreset* Preset, AActor* Actor)
	{
		if (!Preset || !Actor)
		{
			return 0;
		}

		int32 Count = 0;
		for (const TWeakPtr<FRemoteControlProperty>& PropertyWeak : Preset->GetExposedEntities<FRemoteControlProperty>())
		{
			const TSharedPtr<FRemoteControlProperty> Property = PropertyWeak.Pin();
			UObject* BoundObject = Property.IsValid() ? Property->GetBoundObject() : nullptr;
			if (IsActorOwnedObject(BoundObject, Actor))
			{
				++Count;
			}
		}
		return Count;
	}

	TSharedPtr<FRemoteControlProperty> FindActorProperty(URemoteControlPreset* Preset, AActor* Actor, UObject* OwnerObject, const FString& PropertyPath)
	{
		if (!Preset || !Actor || !OwnerObject || PropertyPath.IsEmpty())
		{
			return nullptr;
		}

		const FString WantedPath = FRCFieldPathInfo(PropertyPath).ToString();
		for (const TWeakPtr<FRemoteControlProperty>& PropertyWeak : Preset->GetExposedEntities<FRemoteControlProperty>())
		{
			const TSharedPtr<FRemoteControlProperty> Property = PropertyWeak.Pin();
			if (!Property.IsValid())
			{
				continue;
			}
			UObject* BoundObject = Property->GetBoundObject();
			if (BoundObject == OwnerObject && Property->FieldPathInfo.ToString().Equals(WantedPath, ESearchCase::CaseSensitive))
			{
				return Property;
			}
		}

		return nullptr;
	}

	void SetPropertyId(URemoteControlPreset* Preset, const TSharedPtr<FRemoteControlProperty>& Property, const FName& PropertyId)
	{
		if (!Preset || !Property.IsValid())
		{
			return;
		}

		Property->PropertyId = PropertyId;
		if (const TObjectPtr<URemoteControlPropertyIdRegistry>& Registry = Preset->GetPropertyIdRegistry())
		{
			Registry->UpdateIdentifiedField(StaticCastSharedRef<FRemoteControlField>(Property.ToSharedRef()));
			Registry->OnPropertyIdUpdated().Broadcast();
		}
	}

	sol::table BuildInfo(sol::state_view Lua, AActor* Actor, bool bEnsurePreset = true)
	{
		sol::table Result = Lua.create_table();
		URemoteControlPreset* RegisteredPreset = bEnsurePreset ? EnsureRegisteredPreset() : RegisteredPresetWeak.Get();
		URemoteControlPreset* ActivePreset = nullptr;
		if (Actor)
		{
			if (const URemoteControlTrackerComponent* TrackerComponent = Actor->FindComponentByClass<URemoteControlTrackerComponent>())
			{
				ActivePreset = TrackerComponent->GetCurrentPreset();
			}
		}
		if (!ActivePreset && bEnsurePreset)
		{
			ActivePreset = RegisteredPreset;
		}
		URemoteControlComponentsSubsystem* Subsystem = URemoteControlComponentsSubsystem::Get();
		URemoteControlTrackerComponent* TrackerComponent = Actor ? Actor->FindComponentByClass<URemoteControlTrackerComponent>() : nullptr;
		const sol::table TrackedProperties = BuildTrackedPropertyInfo(Lua, TrackerComponent);
		const sol::table ExposedProperties = BuildExposedPropertyInfo(Lua, ActivePreset, Actor);

		Result["valid"] = Actor != nullptr;
		Result["actor"] = Actor ? TCHAR_TO_UTF8(*Actor->GetActorLabel()) : "";
		Result["has_tracker"] = TrackerComponent != nullptr;
		Result["tracker_class"] = TrackerComponent ? TCHAR_TO_UTF8(*TrackerComponent->GetClass()->GetName()) : "";
		Result["tracker_current_preset"] = TrackerComponent && TrackerComponent->GetCurrentPreset()
			? TCHAR_TO_UTF8(*TrackerComponent->GetCurrentPreset()->GetPathName())
			: "";
		Result["has_tracked_properties"] = TrackerComponent ? TrackerComponent->HasTrackedProperties() : false;
		Result["tracked_property_count"] = TrackedProperties.size();
		Result["tracked_properties"] = TrackedProperties;
		Result["registration_attempted"] = Subsystem && RegisteredPreset;
		Result["preset"] = RegisteredPreset ? TCHAR_TO_UTF8(*RegisteredPreset->GetPathName()) : "";
		Result["active_preset"] = ActivePreset ? TCHAR_TO_UTF8(*ActivePreset->GetPathName()) : "";
		Result["actor_exposed_property_count"] = CountExposedPropertiesForActor(ActivePreset, Actor);
		Result["exposed_properties"] = ExposedProperties;
		return Result;
	}

	void BindRemoteControlComponentsLua(sol::state& Lua, FLuaSessionData&)
	{
		Lua.set_function("remote_control_components", [](sol::this_state S) -> sol::object
		{
			sol::state_view State(S);
			sol::table Handle = State.create_table();

			Handle.set_function("register_preset", [](sol::this_state InnerS, sol::table, sol::optional<sol::table> Options) -> sol::object
			{
				sol::state_view LuaView(InnerS);
				sol::table Result = LuaView.create_table();
				const bool bReplaceExisting = Options.has_value() ? Options->get_or("replace", false) : false;
				URemoteControlPreset* Preset = CreateRegisteredPreset(bReplaceExisting);
				URemoteControlComponentsSubsystem* Subsystem = URemoteControlComponentsSubsystem::Get();
				Result["valid"] = Preset != nullptr;
				Result["preset"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
				Result["active_preset"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
				Result["replaced"] = bReplaceExisting;
				Result["registration_attempted"] = Subsystem && Preset;
				return sol::make_object(InnerS, Result);
			});

			Handle.set_function("unregister_preset", [](sol::this_state InnerS, sol::table) -> sol::object
			{
				sol::state_view LuaView(InnerS);
				sol::table Result = LuaView.create_table();
				URemoteControlComponentsSubsystem* Subsystem = URemoteControlComponentsSubsystem::Get();
				URemoteControlPreset* Preset = RegisteredPresetWeak.Get();
				Result["valid"] = Preset != nullptr;
				Result["unregistered_preset"] = Preset ? TCHAR_TO_UTF8(*Preset->GetPathName()) : "";
				if (Subsystem && Preset)
				{
					Subsystem->UnregisterPreset(Preset);
					if (RegisteredPresetWeak.Get() == Preset)
					{
						RegisteredPresetWeak.Reset();
					}
				}
				Result["active_preset"] = "";
				Result["has_active_preset"] = false;
				return sol::make_object(InnerS, Result);
			});

			Handle.set_function("info", [](sol::this_state InnerS, sol::table, const std::string& ActorId) -> sol::object
			{
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), FindActor(ActorId)));
			});

			Handle.set_function("info_no_register", [](sol::this_state InnerS, sol::table, const std::string& ActorId) -> sol::object
			{
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), FindActor(ActorId), false));
			});

			Handle.set_function("add_tracker", [](sol::this_state InnerS, sol::table, const std::string& ActorId) -> sol::object
			{
				AActor* Actor = FindActor(ActorId);
				if (!Actor || !EnsureRegisteredPreset())
				{
					return sol::lua_nil;
				}
				FRemoteControlComponentsUtils::AddTrackerComponent({Actor}, true);
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
			});

			Handle.set_function("remove_tracker", [](sol::this_state InnerS, sol::table, const std::string& ActorId) -> sol::object
			{
				AActor* Actor = FindActor(ActorId);
				if (!Actor)
				{
					return sol::lua_nil;
				}
				FRemoteControlComponentsUtils::RemoveTrackerComponent({Actor});
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
			});

			Handle.set_function("expose_property", [](sol::this_state InnerS, sol::table, const std::string& ActorId, sol::table Options) -> sol::object
			{
					AActor* Actor = FindActor(ActorId);
					URemoteControlPreset* Preset = ResolveActivePresetForActor(Actor);
				const FString OwnerName = UTF8_TO_TCHAR(Options.get_or<std::string>("owner", "root").c_str());
				const FString PropertyPath = UTF8_TO_TCHAR(Options.get_or<std::string>("property", "").c_str());
				UObject* OwnerObject = ResolveOwnerObject(Actor, OwnerName);
				if (!Actor || !Preset || !OwnerObject || PropertyPath.IsEmpty())
				{
					return sol::lua_nil;
				}
				if (FindActorProperty(Preset, Actor, OwnerObject, PropertyPath).IsValid())
				{
					return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlComponents", "ExposeTrackedProperty", "NeoStack: Expose Remote Control Component Property"));
				Preset->Modify();
				Preset->ExposeProperty(OwnerObject, FRCFieldPathInfo(PropertyPath), FRemoteControlPresetExposeArgs());
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
			});

			Handle.set_function("set_property_id", [](sol::this_state InnerS, sol::table, const std::string& ActorId, sol::table Options) -> sol::object
			{
				AActor* Actor = FindActor(ActorId);
				URemoteControlPreset* Preset = ResolveActivePresetForActor(Actor);
				const FString OwnerName = UTF8_TO_TCHAR(Options.get_or<std::string>("owner", "root").c_str());
				const FString PropertyPath = UTF8_TO_TCHAR(Options.get_or<std::string>("property", "").c_str());
				const FString PropertyIdString = UTF8_TO_TCHAR(Options.get_or<std::string>("property_id", "").c_str());
				UObject* OwnerObject = ResolveOwnerObject(Actor, OwnerName);
				if (!Actor || !Preset || !OwnerObject || PropertyPath.IsEmpty() || PropertyIdString.IsEmpty())
				{
					return sol::lua_nil;
				}

				const TSharedPtr<FRemoteControlProperty> Property = FindActorProperty(Preset, Actor, OwnerObject, PropertyPath);
				if (!Property.IsValid())
				{
					return sol::lua_nil;
				}

				FScopedTransaction Tx(NSLOCTEXT("NSAI_RemoteControlComponents", "SetTrackedPropertyId", "NeoStack: Set Remote Control Component Property Id"));
				Preset->Modify();
				SetPropertyId(Preset, Property, FName(*PropertyIdString));
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
			});

			Handle.set_function("unexpose_all", [](sol::this_state InnerS, sol::table, const std::string& ActorId) -> sol::object
			{
				AActor* Actor = FindActor(ActorId);
				if (!Actor)
				{
					return sol::lua_nil;
				}
				FRemoteControlComponentsUtils::UnexposeAllProperties(Actor);
				return sol::make_object(InnerS, BuildInfo(sol::state_view(InnerS), Actor));
			});

			return sol::make_object(S, Handle);
		});
	}
}

class FNSAI_RemoteControlComponentsModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildRemoteControlComponentsDescriptor());
		Registrar.RegisterLuaBinding(
			RemoteControlComponentsExtensionId,
			TEXT("RemoteControlComponents"),
			{
				{ TEXT("remote_control_components()"), TEXT("Open Remote Control tracker component authoring handle"), TEXT("handle") },
				{ TEXT("handle:register_preset({replace?=false}) / unregister_preset()"), TEXT("Create, replace, or unregister a transient Remote Control preset for the editor world"), TEXT("preset info") },
				{ TEXT("handle:add_tracker(actor) / remove_tracker(actor)"), TEXT("Add or remove URemoteControlTrackerComponent through engine utilities"), TEXT("tracker info or nil") },
				{ TEXT("handle:expose_property(actor, {owner='root', property='bVisible'})"), TEXT("Expose a tracked actor/component property through the registered preset"), TEXT("tracker info or nil") },
				{ TEXT("handle:set_property_id(actor, {owner='root', property='bVisible', property_id='MyId'})"), TEXT("Mutate a preset property id and refresh tracker readback through the public registry delegate"), TEXT("tracker info or nil") },
				{ TEXT("handle:unexpose_all(actor) / info(actor) / info_no_register(actor)"), TEXT("Unexpose or inspect tracker/preset state without faking registration"), TEXT("tracker info or nil") },
			},
			FLuaBindingFunc::CreateStatic(&BindRemoteControlComponentsLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterExtension(RemoteControlComponentsExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_RemoteControlComponentsModule, NSAI_RemoteControlComponents_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIRemoteControlComponentsIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIRemoteControlComponentsIntegrationUnavailableModule, NSAI_RemoteControlComponents_Integration)
#endif
