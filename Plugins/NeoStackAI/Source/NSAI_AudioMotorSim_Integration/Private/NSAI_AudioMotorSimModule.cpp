#ifndef WITH_NSAI_AUDIOMOTORSIM_INTEGRATION
#define WITH_NSAI_AUDIOMOTORSIM_INTEGRATION 0
#endif
#if WITH_NSAI_AUDIOMOTORSIM_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaBindingRegistry.h"
#include "AudioMotorModelComponent.h"
#include "IAudioMotorSim.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
#include "StandardAudioMotorSimConfigDataTypes.h"
#endif
#include "Curves/CurveFloat.h"
#include "Engine/World.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "EngineUtils.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* AudioMotorSimExtensionId = TEXT("neostack.audio-motor-sim");

	FNeoStackExtensionDescriptor BuildAudioMotorSimDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = AudioMotorSimExtensionId;
		Descriptor.DisplayName = TEXT("Audio Motor Sim");
		Descriptor.ModuleName = TEXT("NSAI_AudioMotorSim_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE Audio Motor Sim level components.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("motor-sim"), TEXT("vehicle-audio") };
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

	IAudioMotorSim* GetAudioMotorSimInterface(UActorComponent* Component)
	{
		if (!Component)
		{
			return nullptr;
		}
	#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		return Cast<IAudioMotorSim>(Component);
	#else
		// UE 5.5's UAudioMotorSim generated class is not exported from its module.
		// Resolve the interface class dynamically to avoid an unusable StaticClass link.
		UClass* InterfaceClass = FindObject<UClass>(nullptr, TEXT("/Script/AudioMotorSim.AudioMotorSim"));
		return InterfaceClass
			? static_cast<IAudioMotorSim*>(Component->GetInterfaceAddress(InterfaceClass))
			: nullptr;
	#endif
	}

	bool SetFloatProperty(UObject* Object, const FName PropertyName, float Value)
	{
		if (FFloatProperty* Property = Object ? FindFProperty<FFloatProperty>(Object->GetClass(), PropertyName) : nullptr)
		{
			Property->SetPropertyValue_InContainer(Object, Value);
			return true;
		}
		return false;
	}

	sol::table BuildInputInfo(sol::state_view Lua, const FAudioMotorSimInputContext& Input)
	{
		sol::table Info = Lua.create_table();
		Info["delta_time"] = Input.DeltaTime;
		Info["speed"] = Input.Speed;
		Info["forward_speed"] = Input.ForwardSpeed;
		Info["side_speed"] = Input.SideSpeed;
		Info["up_speed"] = Input.UpSpeed;
		Info["throttle"] = Input.Throttle;
		Info["brake"] = Input.Brake;
		Info["surface_friction_modifier"] = Input.SurfaceFrictionModifier;
		Info["motor_friction_modifier"] = Input.MotorFrictionModifier;
		Info["boost"] = Input.Boost;
		Info["driving"] = Input.bDriving;
		Info["grounded"] = Input.bGrounded;
		Info["can_shift"] = Input.bCanShift;
		Info["clutch_engaged"] = Input.bClutchEngaged;
		return Info;
	}

	sol::table BuildRuntimeInfo(sol::state_view Lua, const FAudioMotorSimRuntimeContext& Runtime)
	{
		sol::table Info = Lua.create_table();
		Info["shifting"] = Runtime.bShifting;
		Info["gear"] = Runtime.Gear;
#if ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7
		Info["virtual_speed_kmh"] = Runtime.VirtualSpeedKmh;
#endif
		Info["rpm"] = Runtime.Rpm;
		Info["volume"] = Runtime.Volume;
		Info["pitch"] = Runtime.Pitch;
		return Info;
	}

	sol::table BuildCurveInfo(sol::state_view Lua, const FRuntimeFloatCurve& Curve, sol::table Samples)
	{
		sol::table Info = Lua.create_table();
		const FRichCurve* RichCurve = Curve.GetRichCurveConst();
		Info["key_count"] = RichCurve ? RichCurve->Keys.Num() : 0;

		sol::table Keys = Lua.create_table();
		if (RichCurve)
		{
			for (int32 Index = 0; Index < RichCurve->Keys.Num(); ++Index)
			{
				const FRichCurveKey& Key = RichCurve->Keys[Index];
				sol::table Row = Lua.create_table();
				Row["time"] = Key.Time;
				Row["value"] = Key.Value;
				Keys[Index + 1] = Row;
			}
		}
		Info["keys"] = Keys;

		sol::table Evaluations = Lua.create_table();
		if (RichCurve)
		{
			int32 OutIndex = 0;
			for (int Index = 1; ; ++Index)
			{
				sol::object Entry = Samples[Index];
				if (!Entry.valid() || Entry.get_type() == sol::type::lua_nil)
				{
					break;
				}

				if (Entry.is<double>() || Entry.is<int>())
				{
					const float Time = Entry.is<int>() ? static_cast<float>(Entry.as<int>()) : static_cast<float>(Entry.as<double>());
					sol::table Row = Lua.create_table();
					Row["time"] = Time;
					Row["value"] = RichCurve->Eval(Time);
					Evaluations[++OutIndex] = Row;
				}
			}
		}
		Info["evaluations"] = Evaluations;
		return Info;
	}

	sol::table BuildModelInfo(sol::state_view Lua, UAudioMotorModelComponent* Model)
	{
		sol::table Info = Lua.create_table();
		Info["class"] = Model ? TCHAR_TO_UTF8(*Model->GetClass()->GetName()) : "";
		Info["name"] = Model ? TCHAR_TO_UTF8(*Model->GetName()) : "";
		Info["sim_component_count"] = Model ? Model->SimComponents.Num() : 0;

		sol::table Entries = Lua.create_table();
		if (Model)
		{
			for (int32 Index = 0; Index < Model->SimComponents.Num(); ++Index)
			{
				const FMotorSimEntry& Entry = Model->SimComponents[Index];
				UObject* SimObject = Entry.Sim.GetObject();
				sol::table Row = Lua.create_table();
				Row["index"] = Index + 1;
				Row["sort_order"] = Entry.SortOrder;
				Row["name"] = SimObject ? TCHAR_TO_UTF8(*SimObject->GetName()) : "";
				Row["class"] = SimObject ? TCHAR_TO_UTF8(*SimObject->GetClass()->GetName()) : "";
				Row["is_valid"] = Entry.Sim.GetInterface() != nullptr && SimObject != nullptr;
				Entries[Index + 1] = Row;
			}

			Info["cached_input"] = BuildInputInfo(Lua, Model->GetCachedInputData());
			Info["runtime"] = BuildRuntimeInfo(Lua, Model->GetRuntimeInfo());
		}
		else
		{
			Info["cached_input"] = Lua.create_table();
			Info["runtime"] = Lua.create_table();
		}

		Info["sim_components"] = Entries;
		return Info;
	}

	FAudioMotorSimInputContext InputFromTable(sol::table Options)
	{
		FAudioMotorSimInputContext Input;
		Input.DeltaTime = static_cast<float>(Options.get_or("delta_time", 0.0));
		Input.Speed = static_cast<float>(Options.get_or("speed", 0.0));
		Input.ForwardSpeed = static_cast<float>(Options.get_or("forward_speed", 0.0));
		Input.SideSpeed = static_cast<float>(Options.get_or("side_speed", 0.0));
		Input.UpSpeed = static_cast<float>(Options.get_or("up_speed", 0.0));
		Input.Throttle = static_cast<float>(Options.get_or("throttle", 0.0));
		Input.Brake = static_cast<float>(Options.get_or("brake", 0.0));
		Input.SurfaceFrictionModifier = static_cast<float>(Options.get_or("surface_friction_modifier", 1.0));
		Input.MotorFrictionModifier = static_cast<float>(Options.get_or("motor_friction_modifier", 1.0));
		Input.Boost = static_cast<float>(Options.get_or("boost", 0.0));
		Input.bDriving = Options.get_or("driving", false);
		Input.bGrounded = Options.get_or("grounded", false);
		Input.bCanShift = Options.get_or("can_shift", false);
		Input.bClutchEngaged = Options.get_or("clutch_engaged", false);
		return Input;
	}

	void BindAudioMotorSimLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("audio_motor_sim_model", [&Lua, &Session](const std::string& ActorLabelArg, const std::string& ModelComponentArg, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			const FString ActorLabel(UTF8_TO_TCHAR(ActorLabelArg.c_str()));
			const FString ModelComponentName(UTF8_TO_TCHAR(ModelComponentArg.c_str()));

			AActor* Actor = FindActorByNameOrLabel(GetEditorWorld(), ActorLabel);
			if (!Actor)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model -> actor '%s' not found"), *ActorLabel));
				return sol::make_object(LuaView, sol::lua_nil);
			}

			UAudioMotorModelComponent* Model = Cast<UAudioMotorModelComponent>(FindComponentByName(Actor, ModelComponentName));
			if (!Model)
			{
				Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model -> component '%s' is not UAudioMotorModelComponent"), *ModelComponentName));
				return sol::make_object(LuaView, sol::lua_nil);
			}

			sol::table Handle = LuaView.create_table();
			TWeakObjectPtr<AActor> WeakActor(Actor);
			TWeakObjectPtr<UAudioMotorModelComponent> WeakModel(Model);

			Handle.set_function("info", [WeakModel](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("add_sim", [WeakActor, WeakModel, &Session](sol::table, const std::string& SimComponentArg, sol::optional<int32> SortOrderOpt, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				AActor* CurrentActor = WeakActor.Get();
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentActor || !CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				const FString SimComponentName(UTF8_TO_TCHAR(SimComponentArg.c_str()));
				UActorComponent* Component = FindComponentByName(CurrentActor, SimComponentName);
				IAudioMotorSim* SimInterface = GetAudioMotorSimInterface(Component);
				if (!Component || !SimInterface)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.add_sim -> '%s' does not implement IAudioMotorSim"), *SimComponentName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				TScriptInterface<IAudioMotorSim> ScriptInterface;
				ScriptInterface.SetObject(Component);
				ScriptInterface.SetInterface(SimInterface);
				CurrentModel->Modify();
				CurrentModel->AddMotorSimComponent(ScriptInterface, SortOrderOpt.value_or(0));
				CurrentModel->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("remove_sim", [WeakActor, WeakModel, &Session](sol::table, const std::string& SimComponentArg, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				AActor* CurrentActor = WeakActor.Get();
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentActor || !CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				const FString SimComponentName(UTF8_TO_TCHAR(SimComponentArg.c_str()));
				UActorComponent* Component = FindComponentByName(CurrentActor, SimComponentName);
				IAudioMotorSim* SimInterface = GetAudioMotorSimInterface(Component);
				if (!Component || !SimInterface)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.remove_sim -> '%s' does not implement IAudioMotorSim"), *SimComponentName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				TScriptInterface<IAudioMotorSim> ScriptInterface;
				ScriptInterface.SetObject(Component);
				ScriptInterface.SetInterface(SimInterface);
				CurrentModel->Modify();
				CurrentModel->RemoveMotorSimComponent(ScriptInterface);
				CurrentModel->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("remove_all", [WeakModel](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				CurrentModel->Modify();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				CurrentModel->RemoveAllMotorSimComponents();
#else
				CurrentModel->SimComponents.Reset();
#endif
				CurrentModel->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("configure_motor_physics", [WeakModel, &Session](sol::table, sol::table Options, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				const float Weight = static_cast<float>(Options.get_or("weight", 900.0));
				const float EngineTorque = static_cast<float>(Options.get_or("engine_torque", 2500.0));
				const float BrakingHorsePower = static_cast<float>(Options.get_or("braking_horse_power", 6000.0));
				if (Weight <= 0.0f)
				{
					Session.Log(TEXT("[FAIL] audio_motor_sim_model.configure_motor_physics -> weight must be greater than zero"));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				CurrentModel->Modify();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				FMotorPhysicsSimConfigData ConfigData;
				ConfigData.Weight = Weight;
				ConfigData.EngineTorque = EngineTorque;
				ConfigData.BrakingHorsePower = BrakingHorsePower;
				TArray<FInstancedStruct> Configs;
				Configs.Add(FInstancedStruct::Make(ConfigData));
				CurrentModel->ConfigureMotorSimComponents(Configs);
#else
				int32 ConfiguredCount = 0;
				for (FMotorSimEntry& Entry : CurrentModel->SimComponents)
				{
					if (UObject* PhysicsSim = Entry.Sim.GetObject())
					{
						PhysicsSim->Modify();
						const bool bSetWeight = SetFloatProperty(PhysicsSim, TEXT("Weight"), Weight);
						const bool bSetTorque = SetFloatProperty(PhysicsSim, TEXT("EngineTorque"), EngineTorque);
						const bool bSetBraking = SetFloatProperty(PhysicsSim, TEXT("BrakingHorsePower"), BrakingHorsePower);
						if (bSetWeight && bSetTorque && bSetBraking)
						{
							PhysicsSim->MarkPackageDirty();
							++ConfiguredCount;
						}
					}
				}
				if (ConfiguredCount == 0)
				{
					Session.Log(TEXT("[FAIL] audio_motor_sim_model.configure_motor_physics -> no MotorPhysicsSim component is registered"));
					return sol::make_object(InnerLua, sol::lua_nil);
				}
#endif
				CurrentModel->MarkPackageDirty();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("set_curve", [WeakActor, &Session](sol::table, const std::string& ComponentArg, const std::string& PropertyArg, sol::table Keys, sol::optional<sol::table> SamplesOpt, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				AActor* CurrentActor = WeakActor.Get();
				if (!CurrentActor)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				const FString ComponentName(UTF8_TO_TCHAR(ComponentArg.c_str()));
				const FString PropertyName(UTF8_TO_TCHAR(PropertyArg.c_str()));
				UActorComponent* Component = FindComponentByName(CurrentActor, ComponentName);
				if (!Component)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.set_curve -> component '%s' not found"), *ComponentName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				FProperty* Property = Component->GetClass()->FindPropertyByName(FName(*PropertyName));
				FStructProperty* StructProperty = CastField<FStructProperty>(Property);
				if (!StructProperty || StructProperty->Struct != FRuntimeFloatCurve::StaticStruct())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.set_curve -> property '%s' is not FRuntimeFloatCurve"), *PropertyName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				FRuntimeFloatCurve* Curve = StructProperty->ContainerPtrToValuePtr<FRuntimeFloatCurve>(Component);
				if (!Curve)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.set_curve -> property '%s' is unavailable"), *PropertyName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				FRichCurve* RichCurve = Curve->GetRichCurve();
				if (!RichCurve)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.set_curve -> property '%s' has no rich curve"), *PropertyName));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				TArray<TPair<float, float>> ParsedKeys;
				for (int Index = 1; ; ++Index)
				{
					sol::object Entry = Keys[Index];
					if (!Entry.valid() || Entry.get_type() == sol::type::lua_nil)
					{
						break;
					}
					if (!Entry.is<sol::table>())
					{
						Session.Log(FString::Printf(TEXT("[FAIL] audio_motor_sim_model.set_curve -> keys[%d] must be {time,value}"), Index));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					sol::table Row = Entry.as<sol::table>();
					const float Time = static_cast<float>(Row.get_or("time", 0.0));
					const float Value = static_cast<float>(Row.get_or("value", 0.0));
					ParsedKeys.Emplace(Time, Value);
				}

				if (ParsedKeys.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] audio_motor_sim_model.set_curve -> at least one key is required"));
					return sol::make_object(InnerLua, sol::lua_nil);
				}

				Component->Modify();
				RichCurve->Reset();
				for (const TPair<float, float>& Key : ParsedKeys)
				{
					RichCurve->AddKey(Key.Key, Key.Value);
				}
				Component->MarkPackageDirty();

				sol::table Samples = SamplesOpt.value_or(InnerLua.create_table());
				return sol::make_object(InnerLua, BuildCurveInfo(InnerLua, *Curve, Samples));
			});

			Handle.set_function("update", [WeakModel](sol::table, sol::table Options, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				FAudioMotorSimInputContext Input = InputFromTable(Options);
				CurrentModel->Update(Input);
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("reset", [WeakModel](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				CurrentModel->Reset();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("start_output", [WeakModel](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				CurrentModel->StartOutput();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			Handle.set_function("stop_output", [WeakModel](sol::table, sol::this_state InnerS) -> sol::object
			{
				sol::state_view InnerLua(InnerS);
				UAudioMotorModelComponent* CurrentModel = WeakModel.Get();
				if (!CurrentModel)
				{
					return sol::make_object(InnerLua, sol::lua_nil);
				}
				CurrentModel->StopOutput();
				return sol::make_object(InnerLua, BuildModelInfo(InnerLua, CurrentModel));
			});

			return sol::make_object(LuaView, Handle);
		});
	}
}

class FNSAI_AudioMotorSimModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildAudioMotorSimDescriptor());
		Registrar.RegisterLuaBinding(
			AudioMotorSimExtensionId,
			TEXT("AudioMotorSim"),
			{
				{ TEXT("audio_motor_sim_model(actor_label, model_component)"), TEXT("Open a model handle for Audio Motor Sim chain APIs."), TEXT("handle or nil") },
				{ TEXT("audio_motor_sim_model(...):add_sim(component, sort_order?)"), TEXT("Register an existing IAudioMotorSim component with the model."), TEXT("model info") },
				{ TEXT("audio_motor_sim_model(...):remove_sim(component)"), TEXT("Remove an existing IAudioMotorSim component from the model."), TEXT("model info") },
				{ TEXT("audio_motor_sim_model(...):configure_motor_physics(opts)"), TEXT("Apply FMotorPhysicsSimConfigData through ConfigureMotorSimComponents."), TEXT("model info") },
				{ TEXT("audio_motor_sim_model(...):set_curve(component, property, keys, samples?)"), TEXT("Author an FRuntimeFloatCurve property and inspect key/sample state."), TEXT("curve info") },
				{ TEXT("audio_motor_sim_model(...):update(input)"), TEXT("Run UAudioMotorModelComponent::Update with a typed input context."), TEXT("model info") }
			},
			FLuaBindingFunc::CreateStatic(&BindAudioMotorSimLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(AudioMotorSimExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_AudioMotorSimModule, NSAI_AudioMotorSim_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIAudioMotorSimIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIAudioMotorSimIntegrationUnavailableModule, NSAI_AudioMotorSim_Integration)
#endif
