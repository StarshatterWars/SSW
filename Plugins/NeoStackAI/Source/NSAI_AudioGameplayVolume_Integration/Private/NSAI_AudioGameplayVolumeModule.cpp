#ifndef WITH_NSAI_AUDIOGAMEPLAYVOLUME_INTEGRATION
#define WITH_NSAI_AUDIOGAMEPLAYVOLUME_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOGAMEPLAYVOLUME_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"
#include "AudioGameplayVolumeComponent.h"
#include "AudioGameplayVolumeProxy.h"
#include "Components/PrimitiveComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* AudioGameplayVolumeExtensionId = TEXT("neostack.audio-gameplay-volume");

	FNeoStackExtensionDescriptor BuildAudioGameplayVolumeDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioGameplayVolumeExtensionId;
		Descriptor.DisplayName = TEXT("Audio Gameplay Volume");
		Descriptor.ModuleName = TEXT("NSAI_AudioGameplayVolume_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Audio Gameplay Volume actors and components.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("volume"), TEXT("reverb"), TEXT("submix") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	AActor* FindActorByNameOrLabel(UWorld* World, const FString& Id)
	{
		if (!World)
		{
			return nullptr;
		}

		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (!Actor)
			{
				continue;
			}

			if (Actor->GetName().Equals(Id, ESearchCase::IgnoreCase)
#if WITH_EDITOR
				|| Actor->GetActorLabel().Equals(Id, ESearchCase::IgnoreCase)
#endif
				)
			{
				return Actor;
			}
		}

		return nullptr;
	}

	UActorComponent* FindComponentByName(AActor* Actor, const FString& ComponentName)
	{
		if (!Actor)
		{
			return nullptr;
		}

		TArray<UActorComponent*> Components;
		Actor->GetComponents(Components);
		for (UActorComponent* Component : Components)
		{
			if (Component && Component->GetName().Equals(ComponentName, ESearchCase::IgnoreCase))
			{
				return Component;
			}
		}

		return nullptr;
	}

	UClass* ResolveProxyClass(const FString& Type)
	{
		if (Type.Equals(TEXT("primitive"), ESearchCase::IgnoreCase) ||
			Type.Equals(TEXT("primitives"), ESearchCase::IgnoreCase) ||
			Type.Equals(TEXT("AudioListenerInPrimitives"), ESearchCase::IgnoreCase) ||
			Type.Equals(TEXT("AGVPrimitiveComponentProxy"), ESearchCase::IgnoreCase))
		{
			return UAGVPrimitiveComponentProxy::StaticClass();
		}

		if (Type.Equals(TEXT("condition"), ESearchCase::IgnoreCase) ||
			Type.Equals(TEXT("arbitrary"), ESearchCase::IgnoreCase) ||
			Type.Equals(TEXT("AGVConditionProxy"), ESearchCase::IgnoreCase))
		{
			return UAGVConditionProxy::StaticClass();
		}

		return nullptr;
	}

	int32 CountReflectedObjectArray(UObject* Object, const TCHAR* PropertyName, sol::state_view Lua, sol::table* OutNames = nullptr)
	{
		if (!Object)
		{
			return 0;
		}

		FArrayProperty* ArrayProperty = CastField<FArrayProperty>(Object->GetClass()->FindPropertyByName(PropertyName));
		FObjectPropertyBase* InnerObject = ArrayProperty ? CastField<FObjectPropertyBase>(ArrayProperty->Inner) : nullptr;
		if (!ArrayProperty || !InnerObject)
		{
			return 0;
		}

		FScriptArrayHelper Helper(ArrayProperty, ArrayProperty->ContainerPtrToValuePtr<void>(Object));
		if (OutNames)
		{
			int32 OutIndex = 1;
			for (int32 Index = 0; Index < Helper.Num(); ++Index)
			{
				UObject* EntryObject = InnerObject->GetObjectPropertyValue(Helper.GetRawPtr(Index));
				if (EntryObject)
				{
					(*OutNames)[OutIndex++] = TCHAR_TO_UTF8(*EntryObject->GetName());
				}
			}
		}

		return Helper.Num();
	}

	UObject* GetReflectedObjectProperty(UObject* Object, const TCHAR* PropertyName)
	{
		if (!Object)
		{
			return nullptr;
		}

		FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Object->GetClass()->FindPropertyByName(PropertyName));
		return ObjectProperty ? ObjectProperty->GetObjectPropertyValue_InContainer(Object) : nullptr;
	}

	sol::table BuildProxyInfo(sol::state_view Lua, UAudioGameplayVolumeComponent* Component)
	{
		sol::table Info = Lua.create_table();
		Info["component_name"] = Component ? TCHAR_TO_UTF8(*Component->GetName()) : "";
		Info["component_class"] = Component ? TCHAR_TO_UTF8(*Component->GetClass()->GetName()) : "";

		UAudioGameplayVolumeProxy* Proxy = Component ? Component->GetProxy() : nullptr;
		Info["has_proxy"] = Proxy != nullptr;
		Info["proxy_class"] = Proxy ? TCHAR_TO_UTF8(*Proxy->GetClass()->GetName()) : "";
		Info["proxy_outer"] = Proxy && Proxy->GetOuter() ? TCHAR_TO_UTF8(*Proxy->GetOuter()->GetName()) : "";
		Info["volume_id"] = Proxy ? static_cast<double>(Proxy->GetVolumeID()) : 0.0;
		Info["world_id"] = Proxy ? static_cast<double>(Proxy->GetWorldID()) : 0.0;

		sol::table PrimitiveNames = Lua.create_table();
		Info["primitive_count"] = CountReflectedObjectArray(Proxy, TEXT("Primitives"), Lua, &PrimitiveNames);
		Info["primitives"] = PrimitiveNames;

		UObject* ConditionObject = GetReflectedObjectProperty(Proxy, TEXT("ObjectPtr"));
		Info["condition_object_name"] = ConditionObject ? TCHAR_TO_UTF8(*ConditionObject->GetName()) : "";
		Info["condition_object_class"] = ConditionObject ? TCHAR_TO_UTF8(*ConditionObject->GetClass()->GetName()) : "";
		return Info;
	}

	void BindAudioGameplayVolumeLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("audio_gameplay_volume_toggle", [&Lua, &Session](const std::string& ActorArg, const std::string& ComponentArg, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString ActorId(UTF8_TO_TCHAR(ActorArg.c_str()));
			const FString ComponentName(UTF8_TO_TCHAR(ComponentArg.c_str()));

			AActor* Actor = FindActorByNameOrLabel(GetEditorWorld(), ActorId);
			if (!Actor)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] audio_gameplay_volume_toggle -> actor '%s' not found"), *ActorId));
				return sol::make_object(LuaView, sol::lua_nil);
			}

			UAudioGameplayVolumeComponent* Component = Cast<UAudioGameplayVolumeComponent>(FindComponentByName(Actor, ComponentName));
			if (!Component)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] audio_gameplay_volume_toggle -> component '%s' is not UAudioGameplayVolumeComponent"), *ComponentName));
				return sol::make_object(LuaView, sol::lua_nil);
			}

			sol::table Handle = LuaView.create_table();
			TWeakObjectPtr<UAudioGameplayVolumeComponent> WeakComponent(Component);

			Handle.set_function("info", [WeakComponent](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioGameplayVolumeComponent* Current = WeakComponent.Get();
				if (!Current)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				return sol::make_object(InnerLua, BuildProxyInfo(InnerLua, Current));
			});

			Handle.set_function("set_proxy", [WeakComponent, &Session](sol::table, const std::string& TypeArg, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioGameplayVolumeComponent* Current = WeakComponent.Get();
				if (!Current)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				const FString Type(UTF8_TO_TCHAR(TypeArg.c_str()));
				UClass* ProxyClass = ResolveProxyClass(Type);
				if (!ProxyClass)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_gameplay_volume_toggle.set_proxy -> unknown proxy '%s'. Valid: primitive, condition"), *Type));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				UAudioGameplayVolumeProxy* Proxy = NewObject<UAudioGameplayVolumeProxy>(Current, ProxyClass, NAME_None, RF_Transactional);
				if (!Proxy)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_gameplay_volume_toggle.set_proxy -> failed to create '%s'"), *ProxyClass->GetName()));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				Current->Modify();
				Current->SetProxy(Proxy);
				Proxy->InitFromComponent(Current);
				Current->OnComponentDataChanged();
				Current->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildProxyInfo(InnerLua, Current));
			});

			Handle.set_function("clear_proxy", [WeakComponent](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioGameplayVolumeComponent* Current = WeakComponent.Get();
				if (!Current)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				Current->Modify();
				Current->SetProxy(nullptr);
				Current->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildProxyInfo(InnerLua, Current));
			});

			return sol::make_object(LuaView, Handle);
		});
	}
}

class FNSAI_AudioGameplayVolumeModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildAudioGameplayVolumeDescriptor());
		Registrar.RegisterLuaBinding(
			AudioGameplayVolumeExtensionId,
			TEXT("AudioGameplayVolume"),
			{
				{ TEXT("audio_gameplay_volume_toggle(actor_label, component_name)"), TEXT("Open an Audio Toggle proxy-condition authoring handle."), TEXT("handle or nil") },
				{ TEXT("audio_gameplay_volume_toggle(...):set_proxy('primitive'|'condition')"), TEXT("Create and initialize a built-in Audio Gameplay Volume proxy condition."), TEXT("proxy info") },
				{ TEXT("audio_gameplay_volume_toggle(...):clear_proxy()"), TEXT("Clear the Audio Toggle proxy condition."), TEXT("proxy info") }
			},
			FLuaBindingFunc::CreateStatic(&BindAudioGameplayVolumeLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioGameplayVolumeExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_AudioGameplayVolumeModule, NSAI_AudioGameplayVolume_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioGameplayVolumeIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioGameplayVolumeIntegrationUnavailableModule, NSAI_AudioGameplayVolume_Integration)
#endif
