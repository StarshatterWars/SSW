#ifndef WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
#define WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION 0
#endif
#if WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Globals: camera_place_actor, camera_place_rig_actor, camera_actor_info, camera_configure_component,
// camera_activate, camera_active_rig.

#include "GameplayCamerasExtensionBinding.h"
#include "GameplayCamerasLuaHelpers.h"

#include "Lua/LuaActorResolver.h"
#include "Lua/LuaPropertyHelper.h"
#include "Lua/NeoPlaytestWorld.h"

#include "Core/CameraAsset.h"
#include "Core/CameraAssetReference.h"
#include "Core/CameraRigAsset.h"
#include "Core/CameraRigAssetReference.h"
#include "GameFramework/GameplayCameraComponent.h"
#include "GameFramework/GameplayCameraComponentBase.h"
#include "GameFramework/GameplayCameraRigComponent.h"
#include "GameFramework/IGameplayCameraSystemHost.h"
#include "StructUtils/PropertyBag.h"
#include "Misc/EngineVersionComparison.h"

#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

namespace
{

UWorld* EditorWorld()
{
	return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

TOptional<int32> ReadPIEInstance(const sol::table& Opts)
{
	sol::object V = Opts["pie_instance"];
	if (V.is<double>()) return FMath::RoundToInt32(V.as<double>());
	return TOptional<int32>();
}

/** Actor in the editor world, or the PIE world when opts.pie / opts.pie_instance is set. */
AActor* ResolveActorArg(const sol::object& ActorArg, const sol::table& Opts, bool bForcePIE, FString& Error)
{
	FString Id;
	if (ActorArg.is<std::string>()) Id = NeoLuaStr::ToFString(ActorArg.as<std::string>());
	else if (ActorArg.is<sol::table>())
	{
		sol::table T = ActorArg.as<sol::table>();
		for (const char* Key : { "actor", "label", "name", "path" })
		{
			sol::object V = T[Key];
			if (V.is<std::string>()) { Id = NeoLuaStr::ToFString(V.as<std::string>()); break; }
		}
	}
	if (Id.IsEmpty())
	{
		Error = TEXT("actor is required (label, name or path, or the table returned by camera_place_actor)");
		return nullptr;
	}
	const bool bPIE = bForcePIE || (Opts["pie"].is<bool>() && Opts["pie"].get<bool>()) || Opts["pie_instance"].is<double>();
	UWorld* World = bPIE ? UE::NeoStack::Playtest::ResolvePIEWorld(ReadPIEInstance(Opts)) : EditorWorld();
	if (!World)
	{
		Error = bPIE ? TEXT("No active Play In Editor session. Call playtest_start() first.") : TEXT("no editor world");
		return nullptr;
	}
	AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, Id);
	if (!Actor)
	{
		// Accept full object paths too.
		Actor = FindObject<AActor>(nullptr, *Id);
		if (Actor && Actor->GetWorld() != World) Actor = nullptr;
	}
	if (!Actor)
	{
		Error = FString::Printf(TEXT("actor '%s' not found in the %s world"), *Id, bPIE ? TEXT("PIE") : TEXT("editor"));
	}
	return Actor;
}

NSAIGameplayCameras::FGraphContext ComponentContext(UObject* Owner)
{
	using namespace NSAIGameplayCameras;
	FGraphContext Ctx;
	Ctx.RootAsset = Owner;
	Ctx.Kind = EGraphKind::RigNodeTree;
	Ctx.GraphName = NAME_None;
	return Ctx;
}

FString MapComponentKey(const FString& Key)
{
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	if (Key.Equals(TEXT("run_standalone"), ESearchCase::IgnoreCase)) return TEXT("bRunStandaloneCameraSystem");
	if (Key.Equals(TEXT("default_player"), ESearchCase::IgnoreCase)) return TEXT("DefaultPlayer");
#else
	// 5.6/5.7: the bound player is AutoActivateForPlayer; 5.8 split it into DefaultPlayer + bAutoActivate.
	// bRunStandaloneCameraSystem / bPlaybackMode do not exist yet, so those keys fall through as unknown.
	if (Key.Equals(TEXT("default_player"), ESearchCase::IgnoreCase)) return TEXT("AutoActivateForPlayer");
#endif
	if (Key.Equals(TEXT("set_control_rotation"), ESearchCase::IgnoreCase)) return TEXT("bSetControlRotationWhenViewTarget");
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	if (Key.Equals(TEXT("playback_mode"), ESearchCase::IgnoreCase)) return TEXT("bPlaybackMode");
#endif
	if (Key.Equals(TEXT("run_in_editor"), ESearchCase::IgnoreCase)) return TEXT("bRunInEditor");
	if (Key.Equals(TEXT("editor_preview_rig_index"), ESearchCase::IgnoreCase)) return TEXT("EditorPreviewCameraRigIndex");
	if (Key.Equals(TEXT("auto_activate"), ESearchCase::IgnoreCase)) return TEXT("bAutoActivate");
	return Key;
}

struct FParameterEdit
{
	FName Name;
	FString Text;
};

struct FComponentEdits
{
	UCameraAsset* CameraAsset = nullptr;
	bool bSetCameraAsset = false;
	UCameraRigAsset* CameraRig = nullptr;
	bool bSetCameraRig = false;
	TArray<NSAIGameplayCameras::FStagedEdit> Properties;
	TArray<FParameterEdit> Parameters;
	int32 Count() const { return Properties.Num() + Parameters.Num() + (bSetCameraAsset ? 1 : 0) + (bSetCameraRig ? 1 : 0); }
};

// FInstancedPropertyBag on 5.6, FInstancedOverridablePropertyBag (derived) on 5.7+; the override flag is
// always reached through the reference (SetParameterOverridden/IsParameterOverridden, CameraAssetReference.h:104,
// BaseCameraObjectReference.h:94) so the same code compiles on every supported version.
FInstancedPropertyBag* ComponentParameters(UGameplayCameraComponentBase* Component)
{
	if (UGameplayCameraComponent* CameraComponent = Cast<UGameplayCameraComponent>(Component)) return &CameraComponent->CameraReference.GetParameters();
	if (UGameplayCameraRigComponent* RigComponent = Cast<UGameplayCameraRigComponent>(Component)) return &RigComponent->CameraRigReference.GetParameters();
	return nullptr;
}

void SetParameterOverridden(UGameplayCameraComponentBase* Component, const FGuid& PropertyID, bool bOverridden)
{
	if (UGameplayCameraComponent* CameraComponent = Cast<UGameplayCameraComponent>(Component)) CameraComponent->CameraReference.SetParameterOverridden(PropertyID, bOverridden);
	else if (UGameplayCameraRigComponent* RigComponent = Cast<UGameplayCameraRigComponent>(Component)) RigComponent->CameraRigReference.SetParameterOverridden(PropertyID, bOverridden);
}

bool IsParameterOverridden(UGameplayCameraComponentBase* Component, const FGuid& PropertyID)
{
	if (const UGameplayCameraComponent* CameraComponent = Cast<UGameplayCameraComponent>(Component)) return CameraComponent->CameraReference.IsParameterOverridden(PropertyID);
	if (const UGameplayCameraRigComponent* RigComponent = Cast<UGameplayCameraRigComponent>(Component)) return RigComponent->CameraRigReference.IsParameterOverridden(PropertyID);
	return false;
}

bool ComponentHasEvaluationContext(UGameplayCameraComponentBase* Component)
{
	// HasEvaluationContext() only exists on 5.8; the exported const GetEvaluationContext() is on 5.6+.
	return Component && static_cast<const UGameplayCameraComponentBase*>(Component)->GetEvaluationContext().IsValid();
}

FProperty* ReferenceProperty(UGameplayCameraComponentBase* Component)
{
	if (Component->IsA<UGameplayCameraComponent>()) return UGameplayCameraComponent::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayCameraComponent, CameraReference));
	if (Component->IsA<UGameplayCameraRigComponent>()) return UGameplayCameraRigComponent::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayCameraRigComponent, CameraRigReference));
	return nullptr;
}

/** Validates one parameter override on a copy of the bag (no writes on failure). */
bool StageParameter(const FInstancedPropertyBag& Bag, FInstancedPropertyBag& Scratch, const FString& Name, const sol::object& Value, FParameterEdit& Out, FString& Error)
{
	using namespace NSAIGameplayCamerasLua;
	const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByName(FName(*Name));
	if (!Desc || !Desc->CachedProperty)
	{
		Error = FString::Printf(TEXT("parameter '%s' is not exposed by the bound camera asset/rig (build the asset first, then re-bind)"), *Name);
		return false;
	}
	FString Text;
	if (!LuaValueToText(Value, Text, Error)) { Error = FString::Printf(TEXT("parameter '%s': %s"), *Name, *Error); return false; }
	const FPropertyBagPropertyDesc* ScratchDesc = Scratch.FindPropertyDescByName(FName(*Name));
	FStructView View = Scratch.GetMutableValue();
	if (!ScratchDesc || !ScratchDesc->CachedProperty || !View.IsValid()) { Error = TEXT("parameter bag is empty"); return false; }
	void* ValuePtr = ScratchDesc->CachedProperty->ContainerPtrToValuePtr<void>(View.GetMemory());
	FString ImportError;
	if (!NeoLuaProperty::SetPropertyValueFromStringSafe(const_cast<FProperty*>(ScratchDesc->CachedProperty), ValuePtr, nullptr, Text, ImportError))
	{
		Error = FString::Printf(TEXT("parameter '%s': %s"), *Name, *ImportError);
		return false;
	}
	Out.Name = FName(*Name);
	Out.Text = Text;
	return true;
}

/**
 * Stages every option key against a transient probe of the component class; nothing is written.
 * bPlacement: the component is a pre-spawn probe (camera_place_actor / camera_place_rig_actor), so
 * camera_asset / camera_rig / parameters are refused - the factory binds the reference and the
 * parameter bag does not exist until SpawnActor has run.
 */
bool StageComponentEdits(UGameplayCameraComponentBase* Component, const sol::table& Opts, FComponentEdits& Out, FString& Error, bool bPlacement = false)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	UClass* Class = Component->GetClass();
	const FGraphContext Ctx = ComponentContext(Component->GetOwner() ? static_cast<UObject*>(Component->GetOwner()) : Component);
	UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient);
	for (TFieldIterator<FProperty> It(Class); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Transient) && It->GetName() != TEXT("CameraReference") && It->GetName() != TEXT("CameraRigReference"))
		{
			It->CopyCompleteValue_InContainer(Probe, Component);
		}
	}
	for (const auto& Pair : Opts)
	{
		if (!Pair.first.is<std::string>()) { Error = TEXT("keys must be strings"); return false; }
		const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
		const sol::object Value = Pair.second;
		if (Key.Equals(TEXT("pie"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("pie_instance"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("label"), ESearchCase::IgnoreCase)
			|| Key.Equals(TEXT("location"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("rotation"), ESearchCase::IgnoreCase)) continue;
		if (bPlacement && (Key.Equals(TEXT("camera_asset"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("camera_rig"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("parameters"), ESearchCase::IgnoreCase)))
		{
			Error = FString::Printf(TEXT("'%s' is not a placement option: the factory binds the asset; call camera_configure_component on the placed actor for parameters"), *Key);
			return false;
		}
		if (Key.Equals(TEXT("camera_asset"), ESearchCase::IgnoreCase))
		{
			if (!Component->IsA<UGameplayCameraComponent>()) { Error = TEXT("camera_asset only applies to GameplayCameraComponent (use camera_rig for rig actors)"); return false; }
			Out.CameraAsset = ResolveAssetArg<UCameraAsset>(Value);
			if (!Out.CameraAsset && !(Value.is<bool>() && !Value.as<bool>())) { Error = FString::Printf(TEXT("camera asset '%s' not found"), *AssetPathFromLua(Value)); return false; }
			Out.bSetCameraAsset = true;
			continue;
		}
		if (Key.Equals(TEXT("camera_rig"), ESearchCase::IgnoreCase))
		{
			if (!Component->IsA<UGameplayCameraRigComponent>()) { Error = TEXT("camera_rig only applies to GameplayCameraRigComponent (use camera_asset for camera actors)"); return false; }
			Out.CameraRig = ResolveAssetArg<UCameraRigAsset>(Value);
			if (!Out.CameraRig && !(Value.is<bool>() && !Value.as<bool>())) { Error = FString::Printf(TEXT("camera rig '%s' not found"), *AssetPathFromLua(Value)); return false; }
			Out.bSetCameraRig = true;
			continue;
		}
		if (Key.Equals(TEXT("parameters"), ESearchCase::IgnoreCase))
		{
			if (!Value.is<sol::table>()) { Error = TEXT("parameters expects {Name=value}"); return false; }
			FInstancedPropertyBag* Bag = ComponentParameters(Component);
			if (!Bag) { Error = TEXT("this component has no parameter bag"); return false; }
			FInstancedPropertyBag Scratch = *Bag;
			for (const auto& ParamPair : Value.as<sol::table>())
			{
				if (!ParamPair.first.is<std::string>()) { Error = TEXT("parameters keys must be names"); return false; }
				FParameterEdit Edit;
				if (!StageParameter(*Bag, Scratch, NeoLuaStr::ToFString(ParamPair.first.as<std::string>()), ParamPair.second, Edit, Error)) return false;
				Out.Parameters.Add(Edit);
			}
			continue;
		}
		const FString PropertyName = MapComponentKey(Key);
		if (PropertyName.Equals(TEXT("CameraReference"), ESearchCase::IgnoreCase) || PropertyName.Equals(TEXT("CameraRigReference"), ESearchCase::IgnoreCase))
		{
			Error = TEXT("use camera_asset / camera_rig / parameters instead of writing the reference struct");
			return false;
		}
		FString Text;
		if (!LuaValueToText(Value, Text, Error)) { Error = FString::Printf(TEXT("'%s': %s"), *Key, *Error); return false; }
		FStagedEdit Edit;
		if (!StageEdit(Ctx, Class, Probe, PropertyName, FString(), Text, Edit, Error)) return false;
		Out.Properties.Add(Edit);
	}
	return true;
}

void ApplyComponentEdits(UGameplayCameraComponentBase* Component, const FComponentEdits& Edits)
{
	using namespace NSAIGameplayCameras;
	Component->Modify();
	ApplyEdits(Component, Edits.Properties);
	FProperty* RefProperty = ReferenceProperty(Component);
	if (Edits.bSetCameraAsset || Edits.bSetCameraRig || Edits.Parameters.Num() > 0)
	{
		Component->PreEditChange(RefProperty);
		if (Edits.bSetCameraAsset)
		{
			// FCameraAssetReference::SetCameraAsset -> RebuildParameters (CameraAssetReference.h:52-59)
			CastChecked<UGameplayCameraComponent>(Component)->CameraReference.SetCameraAsset(Edits.CameraAsset);
		}
		if (Edits.bSetCameraRig)
		{
			// FCameraRigAssetReference::SetCameraRig -> RebuildParameters (CameraRigAssetReference.h:273-280)
			CastChecked<UGameplayCameraRigComponent>(Component)->CameraRigReference.SetCameraRig(Edits.CameraRig);
		}
		if (FInstancedPropertyBag* Bag = ComponentParameters(Component))
		{
			for (const FParameterEdit& Edit : Edits.Parameters)
			{
				const FPropertyBagPropertyDesc* Desc = Bag->FindPropertyDescByName(Edit.Name);
				FStructView View = Bag->GetMutableValue();
				if (!Desc || !Desc->CachedProperty || !View.IsValid()) continue;
				void* ValuePtr = Desc->CachedProperty->ContainerPtrToValuePtr<void>(View.GetMemory());
				FString ImportError;
				NeoLuaProperty::SetPropertyValueFromStringSafe(const_cast<FProperty*>(Desc->CachedProperty), ValuePtr, Component, Edit.Text, ImportError);
				SetParameterOverridden(Component, Desc->ID, true);
			}
		}
		FPropertyChangedEvent Event(RefProperty, EPropertyChangeType::ValueSet);
		Component->PostEditChangeProperty(Event);
	}
}

sol::table DescribeComponent(sol::state_view Lua, UGameplayCameraComponentBase* Component)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	sol::table Info = Lua.create_table();
	Info["component"] = Utf8(Component->GetName());
	Info["path"] = Utf8(Component->GetPathName());
	Info["class"] = Utf8(Component->GetClass()->GetPathName());
	FString Kind;
	const FString AssetPath = GetComponentAssetPath(Component, Kind);
	if (!Kind.IsEmpty()) Info[Utf8(Kind)] = Utf8(AssetPath);
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	Info["run_standalone"] = Component->bRunStandaloneCameraSystem;
#endif
	Info["set_control_rotation"] = Component->bSetControlRotationWhenViewTarget;
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
	Info["playback_mode"] = Component->bPlaybackMode;
	if (const FProperty* PlayerProperty = UGameplayCameraComponentBase::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayCameraComponentBase, DefaultPlayer)))
#else
	if (const FProperty* PlayerProperty = UGameplayCameraComponentBase::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UGameplayCameraComponentBase, AutoActivateForPlayer)))
#endif
	{
		Info["default_player"] = Utf8(ExportPropertyText(PlayerProperty, PlayerProperty->ContainerPtrToValuePtr<void>(Component)));
	}
#if WITH_EDITORONLY_DATA
	Info["run_in_editor"] = Component->bRunInEditor;
	Info["editor_preview_rig_index"] = Component->EditorPreviewCameraRigIndex;
#endif
	Info["auto_activate"] = static_cast<bool>(Component->bAutoActivate);
	Info["has_evaluation_context"] = ComponentHasEvaluationContext(Component);
	Info["has_camera_system"] = Component->HasCameraSystem();
	sol::table Overrides = Lua.create_table();
	if (const FInstancedPropertyBag* Bag = ComponentParameters(Component))
	{
		if (const UPropertyBag* BagStruct = Bag->GetPropertyBagStruct())
		{
			FConstStructView View = Bag->GetValue();
			int32 Index = 1;
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				sol::table P = Lua.create_table();
				P["name"] = Utf8(Desc.Name.ToString());
				P["overridden"] = IsParameterOverridden(Component, Desc.ID);
				if (Desc.CachedProperty && View.IsValid())
				{
					P["value"] = Utf8(ExportPropertyText(Desc.CachedProperty, Desc.CachedProperty->ContainerPtrToValuePtr<void>(View.GetMemory())));
					P["type"] = Utf8(Desc.CachedProperty->GetCPPType());
				}
				Overrides[Index++] = P;
			}
		}
	}
	Info["parameter_overrides"] = Overrides;
	return Info;
}

/**
 * ComponentClass is the camera component the factory's actor class carries (AGameplayCameraActor ->
 * UGameplayCameraComponent, GameplayCameraActor.h:47; AGameplayCameraRigActor -> UGameplayCameraRigComponent,
 * GameplayCameraRigActor.h:47). Every option key is staged on a transient probe of that class before the
 * transaction opens, so a bad key refuses the call with nothing spawned.
 */
sol::object PlaceActor(sol::state_view Lua, FLuaSessionData& Session, const TCHAR* Verb, const TCHAR* FactoryPath, UClass* ComponentClass, UObject* Asset, const sol::table& Opts)
{
	using namespace NSAIGameplayCameras;
	using namespace NSAIGameplayCamerasLua;
	FString Error;
	UWorld* World = EditorWorld();
	if (!World) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("no editor world"));
	if (GEditor && GEditor->PlayWorld) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("stop the Play In Editor session before placing editor actors"));
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	sol::object LocationObj = Opts["location"], RotationObj = Opts["rotation"];
	if (LocationObj.valid() && !LocationObj.is<sol::lua_nil_t>() && !(LocationObj.is<sol::table>() && ReadVector(LocationObj.as<sol::table>(), Location)))
	{
		return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("location expects {x=,y=,z=}"));
	}
	if (RotationObj.valid() && !RotationObj.is<sol::lua_nil_t>() && !(RotationObj.is<sol::table>() && ReadRotator(RotationObj.as<sol::table>(), Rotation)))
	{
		return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("rotation expects {pitch=,yaw=,roll=}"));
	}
	if (!FindEditorClass(FactoryPath))
	{
		return MakeUnsupported(Lua, Session, Verb, UnsupportedReason(FactoryPath, TEXT("5.6")), TEXT("5.6"));
	}
	sol::object LabelObj = Opts["label"];
	if (LabelObj.valid() && !LabelObj.is<sol::lua_nil_t>() && !LabelObj.is<std::string>()) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("label expects a string"));
	const FString Label = LabelObj.is<std::string>() ? NeoLuaStr::ToFString(LabelObj.as<std::string>()) : FString();
	// Validate before mutate: stage every option on a transient probe of the component class the
	// factory will spawn. The staged edits hold class-level FProperty pointers plus import text, so
	// they apply unchanged to the real component after the spawn.
	FComponentEdits Edits;
	{
		if (!ComponentClass || !ComponentClass->IsChildOf(UGameplayCameraComponentBase::StaticClass())) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("internal: placement component class is not a GameplayCameraComponentBase"));
		UGameplayCameraComponentBase* Probe = NewObject<UGameplayCameraComponentBase>(GetTransientPackage(), ComponentClass, NAME_None, RF_Transient);
		if (!StageComponentEdits(Probe, Opts, Edits, Error, /*bPlacement*/ true)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, Error);
	}
	if (!Session.EnsureAssetEditable(World->PersistentLevel, TEXT("camera place actor"))) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, Session.EditAccessFailure);

	const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCPlaceActor", "Gameplay Cameras: Place Camera Actor"));
	World->GetCurrentLevel()->Modify();
	AActor* Actor = PlaceActorWithFactory(FactoryPath, Asset, World, FTransform(Rotation, Location), Error);
	if (!Actor) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, Error);
	UGameplayCameraComponentBase* Component = FindCameraComponent(Actor);
	if (!Component || !Component->IsA(ComponentClass)) return NSAIGameplayCamerasLua::MakeError(Lua, Session, Verb, TEXT("spawned actor has no GameplayCameraComponentBase of the expected class"));
	if (!Label.IsEmpty()) Actor->SetActorLabel(Label);
	if (Edits.Count() > 0) ApplyComponentEdits(Component, Edits);
	sol::table Result = MakeOk(Lua);
	Result["actor"] = Utf8(Actor->GetActorNameOrLabel());
	Result["name"] = Utf8(Actor->GetName());
	Result["path"] = Utf8(Actor->GetPathName());
	Result["class"] = Utf8(Actor->GetClass()->GetPathName());
	Result["component"] = Utf8(Component->GetName());
	FString Kind;
	const FString AssetPath = GetComponentAssetPath(Component, Kind);
	if (!Kind.IsEmpty()) Result[Utf8(Kind)] = Utf8(AssetPath);
	Session.Log(FString::Printf(TEXT("[OK] %s -> %s (%s) bound to %s"), Verb, *Actor->GetActorNameOrLabel(), *Actor->GetClass()->GetName(), *AssetPath));
	return Result;
}

sol::table HostToTable(sol::state_view Lua, const NSAIGameplayCameras::FHostReadback& Host)
{
	using namespace NSAIGameplayCamerasLua;
	sol::table T = Lua.create_table();
	T["host"] = Utf8(Host.HostPath);
	T["host_type"] = Utf8(Host.HostType);
	T["owner"] = Utf8(Host.OwnerActor);
	T["has_camera_system"] = Host.bHasCameraSystem;
	T["active_for_player"] = Host.bActiveForPlayer;
	T["contexts"] = Host.ContextCount;
	if (Host.bHasActiveRig)
	{
		sol::table Active = Lua.create_table();
		Active["rig"] = Utf8(Host.ActiveRig);
		Active["layer"] = Utf8(Host.ActiveLayer);
		Active["instance_valid"] = Host.bInstanceValid;
		Active["camera_asset"] = Utf8(Host.ActiveCameraAsset);
		if (Host.bActivePoseValid)
		{
			sol::table Pose = Lua.create_table();
			Pose["location"] = VectorToTable(Lua, Host.ActiveLocation);
			Pose["rotation"] = RotatorToTable(Lua, Host.ActiveRotation);
			Pose["fov"] = Host.ActiveFieldOfView;
			Pose["focal_length"] = Host.ActiveFocalLength;
			Pose["target_distance"] = Host.ActiveTargetDistance;
			Active["pose"] = Pose;
		}
		T["active"] = Active;
	}
	if (Host.bEvaluatedValid)
	{
		sol::table Pose = Lua.create_table();
		Pose["location"] = VectorToTable(Lua, Host.EvaluatedLocation);
		Pose["rotation"] = RotatorToTable(Lua, Host.EvaluatedRotation);
		Pose["fov"] = Host.EvaluatedFieldOfView;
		T["evaluated_pose"] = Pose;
	}
	return T;
}

} // namespace

namespace NSAIGameplayCamerasExtension
{
	void BindActorVerbs(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace NSAIGameplayCameras;
		using namespace NSAIGameplayCamerasLua;
		Lua.set_function("camera_place_actor", [&Session](sol::object AssetArg, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			UCameraAsset* Camera = ResolveAssetArg<UCameraAsset>(AssetArg);
			if (!Camera) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_place_actor"), FString::Printf(TEXT("camera asset '%s' not found"), *AssetPathFromLua(AssetArg)));
			return PlaceActor(LuaView, Session, TEXT("camera_place_actor"), GameplayCameraActorFactoryPath, UGameplayCameraComponent::StaticClass(), Camera, Opts);
		});

		Lua.set_function("camera_place_rig_actor", [&Session](sol::object RigArg, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			UCameraRigAsset* Rig = ResolveAssetArg<UCameraRigAsset>(RigArg);
			if (!Rig) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_place_rig_actor"), FString::Printf(TEXT("camera rig '%s' not found"), *AssetPathFromLua(RigArg)));
			return PlaceActor(LuaView, Session, TEXT("camera_place_rig_actor"), GameplayCameraRigActorFactoryPath, UGameplayCameraRigComponent::StaticClass(), Rig, Opts);
		});

		Lua.set_function("camera_actor_info", [&Session](sol::object ActorArg, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			FString Error;
			AActor* Actor = ResolveActorArg(ActorArg, Opts, false, Error);
			if (!Actor) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_actor_info"), Error);
			UGameplayCameraComponentBase* Component = FindCameraComponent(Actor);
			if (!Component) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_actor_info"), FString::Printf(TEXT("%s has no GameplayCameraComponentBase"), *Actor->GetActorNameOrLabel()));
			sol::table Result = DescribeComponent(LuaView, Component);
			Result["ok"] = true;
			Result["actor"] = Utf8(Actor->GetActorNameOrLabel());
			Result["actor_class"] = Utf8(Actor->GetClass()->GetPathName());
			Result["world"] = Actor->GetWorld() && Actor->GetWorld()->IsPlayInEditor() ? "pie" : "editor";
			Session.Log(FString::Printf(TEXT("[OK] camera_actor_info(\"%s\")"), *Actor->GetActorNameOrLabel()));
			return Result;
		});

		Lua.set_function("camera_configure_component", [&Session](sol::object ActorArg, sol::table Opts, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			FString Error;
			if ((Opts["pie"].is<bool>() && Opts["pie"].get<bool>()) || Opts["pie_instance"].is<double>())
			{
				return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), TEXT("PIE copies are transient; configure the editor actor and restart the session"));
			}
			AActor* Actor = ResolveActorArg(ActorArg, Opts, false, Error);
			if (!Actor) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), Error);
			UGameplayCameraComponentBase* Component = FindCameraComponent(Actor);
			if (!Component) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), FString::Printf(TEXT("%s has no GameplayCameraComponentBase"), *Actor->GetActorNameOrLabel()));
			FComponentEdits Edits;
			if (!StageComponentEdits(Component, Opts, Edits, Error)) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), Error);
			if (Edits.Count() == 0) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), TEXT("nothing to configure"));
			if (!Session.EnsureAssetEditable(Actor, TEXT("camera configure component"))) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_configure_component"), Session.EditAccessFailure);
			const FScopedTransaction Transaction(NSLOCTEXT("NSAI", "GCConfigureComponent", "Gameplay Cameras: Configure Camera Component"));
			Actor->Modify();
			ApplyComponentEdits(Component, Edits);
			sol::table Result = MakeOk(LuaView);
			Result["properties_set"] = Edits.Count();
			Session.Log(FString::Printf(TEXT("[OK] camera_configure_component(\"%s\") -> %d settings"), *Actor->GetActorNameOrLabel(), Edits.Count()));
			return Result;
		});

		Lua.set_function("camera_activate", [&Session](sol::object ActorArg, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			FString Error;
			AActor* Actor = ResolveActorArg(ActorArg, Opts, true, Error);
			if (!Actor) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_activate"), Error);
			UGameplayCameraComponentBase* Component = FindCameraComponent(Actor);
			if (!Component) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_activate"), FString::Printf(TEXT("%s has no GameplayCameraComponentBase"), *Actor->GetActorNameOrLabel()));
			const int32 PlayerIndex = Opts["player_index"].is<double>() ? FMath::RoundToInt32(Opts["player_index"].get<double>()) : 0;
			const bool bSetViewTarget = Opts["set_view_target"].is<bool>() ? Opts["set_view_target"].get<bool>() : true;
			if (PlayerIndex < 0) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_activate"), TEXT("player_index must be >= 0"));
			// UGameplayCameraComponentBase::ActivateCameraForPlayerIndex(PlayerIndex, bSetAsViewTarget) (GameplayCameraComponentBase.h, 5.6+)
			Component->ActivateCameraForPlayerIndex(PlayerIndex, bSetViewTarget);
			sol::table Result = MakeOk(LuaView);
			Result["host"] = Utf8(Component->GetPathName());
			Result["has_evaluation_context"] = ComponentHasEvaluationContext(Component);
			Result["has_camera_system"] = Component->HasCameraSystem();
			Session.Log(FString::Printf(TEXT("[OK] camera_activate(\"%s\") -> player %d, context %s"), *Actor->GetActorNameOrLabel(), PlayerIndex, ComponentHasEvaluationContext(Component) ? TEXT("yes") : TEXT("pending")));
			return Result;
		});

		Lua.set_function("camera_active_rig", [&Session](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
		{
			sol::state_view LuaView(S);
			sol::table Opts = OptsOpt.value_or(LuaView.create_table());
			const int32 PlayerIndex = Opts["player_index"].is<double>() ? FMath::RoundToInt32(Opts["player_index"].get<double>()) : 0;
			sol::object ActorObj = Opts["actor"];
			const FString ActorFilter = ActorObj.is<std::string>() ? NeoLuaStr::ToFString(ActorObj.as<std::string>()) : AssetPathFromLua(ActorObj);
			const FActiveRigReadback Readback = ReadActiveRigs(ReadPIEInstance(Opts), PlayerIndex, ActorFilter);
			if (!Readback.bOk) return NSAIGameplayCamerasLua::MakeError(LuaView, Session, TEXT("camera_active_rig"), Readback.Error);
			sol::table Result = MakeOk(LuaView);
			Result["supported"] = Readback.bSupported;
			if (!Readback.bSupported) Result["reason"] = "active-rig readback needs UE 5.7+ (FRootCameraNodeEvaluator::GetActiveCameraRigInfo is not exported in 5.6); evaluated_pose is still reported";
			Result["player_controller"] = Utf8(Readback.PlayerController);
			sol::table Hosts = LuaView.create_table();
			int32 Index = 1;
			int32 ActiveCount = 0;
			for (const FHostReadback& Host : Readback.Hosts)
			{
				if (Host.bHasActiveRig) ++ActiveCount;
				Hosts[Index++] = HostToTable(LuaView, Host);
			}
			Result["hosts"] = Hosts;
			Session.Log(FString::Printf(TEXT("[OK] camera_active_rig -> %d hosts, %d with an active rig"), Readback.Hosts.Num(), ActiveCount));
			return Result;
		});
	}
}

#endif // WITH_NSAI_GAMEPLAYCAMERAS_INTEGRATION
