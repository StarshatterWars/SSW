// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Customizable Object Instance handle (_enrich_customizable_object_instance)
// and the typed parameter staging shared with the native tests. Engine surface:
// UCustomizableObjectInstance (Mutable/Source/CustomizableObject/Public/MuCO/CustomizableObjectInstance.h).
//
// Version gates: UE 5.7 sets vector parameters through FLinearColor and has no
// vector getter or ContainsColorParameter (5.7 CustomizableObjectInstance.h:493,599);
// projectors use SetProjectorValue/GetProjectorValue (5.7 :505/:532). UE 5.8 uses
// FVector4f (:514/:518) and FCustomizableObjectProjector (:562/:614). Color and
// Vector parameters are one engine type (EMutableParameterType::Color), so reads
// return {r,g,b,a} with x/y/z/w aliases and writes accept either table shape.

#include "MutableExtensionBinding.h"

#if WITH_NSAI_MUTABLE_INTEGRATION

#include "AssetRegistry/AssetRegistryModule.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaStr.h"
#include "Materials/MaterialInterface.h"
#include "Math/RandomStream.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/PackageName.h"
#include "MuCO/CustomizableObject.h"
#include "MuCO/CustomizableObjectInstance.h"
#include "MuCO/CustomizableObjectParameterTypeDefinitions.h"
#include "MuCO/CustomizableObjectSystem.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "NSAIMutableInstance"

namespace
{
	using NSAIMutableJobs::FJobSnapshot;

	bool IsTransientInstance(const UCustomizableObjectInstance* Instance)
	{
		return Instance && (Instance->HasAnyFlags(RF_Transient) || Instance->GetOutermost() == GetTransientPackage());
	}

	// ---- Lua value parsing ----

	bool ReadVectorTable(const sol::object& Value, FVector& Out, FString& Error, const TCHAR* What)
	{
		if (!Value.is<sol::table>())
		{
			Error = FString::Printf(TEXT("%s expects a {x=,y=,z=} table"), What);
			return false;
		}
		sol::table T = Value.as<sol::table>();
		const sol::object X = T["x"], Y = T["y"], Z = T["z"];
		if (!X.is<double>() || !Y.is<double>() || !Z.is<double>())
		{
			Error = FString::Printf(TEXT("%s expects numeric x, y and z"), What);
			return false;
		}
		Out = FVector(X.as<double>(), Y.as<double>(), Z.as<double>());
		if (Out.ContainsNaN())
		{
			Error = FString::Printf(TEXT("%s must be finite"), What);
			return false;
		}
		return true;
	}

	bool ReadColorTable(const sol::object& Value, FLinearColor& Out, FString& Error, const TCHAR* What)
	{
		if (!Value.is<sol::table>())
		{
			Error = FString::Printf(TEXT("%s expects a {r=,g=,b=,a=} table"), What);
			return false;
		}
		sol::table T = Value.as<sol::table>();
		const sol::object R = T["r"], G = T["g"], B = T["b"], A = T["a"];
		if (!R.is<double>() || !G.is<double>() || !B.is<double>())
		{
			Error = FString::Printf(TEXT("%s expects numeric r, g and b (a optional)"), What);
			return false;
		}
		Out = FLinearColor(static_cast<float>(R.as<double>()), static_cast<float>(G.as<double>()), static_cast<float>(B.as<double>()),
			A.is<double>() ? static_cast<float>(A.as<double>()) : 1.0f);
		return true;
	}

	bool ReadVector4Table(const sol::object& Value, FVector4f& Out, FString& Error, const TCHAR* What)
	{
		if (!Value.is<sol::table>())
		{
			Error = FString::Printf(TEXT("%s expects a {x=,y=,z=,w=} table"), What);
			return false;
		}
		sol::table T = Value.as<sol::table>();
		const sol::object X = T["x"], Y = T["y"], Z = T["z"], W = T["w"];
		if (!X.is<double>() || !Y.is<double>() || !Z.is<double>())
		{
			Error = FString::Printf(TEXT("%s expects numeric x, y and z (w optional)"), What);
			return false;
		}
		Out = FVector4f(static_cast<float>(X.as<double>()), static_cast<float>(Y.as<double>()), static_cast<float>(Z.as<double>()),
			W.is<double>() ? static_cast<float>(W.as<double>()) : 0.0f);
		return true;
	}

	bool ReadTransformTable(const sol::object& Value, FTransform& Out, FString& Error)
	{
		if (!Value.is<sol::table>())
		{
			Error = TEXT("Transform expects a {location={x,y,z}, rotation={pitch,yaw,roll}|{x,y,z}, scale={x,y,z}} table");
			return false;
		}
		sol::table T = Value.as<sol::table>();
		Out = FTransform::Identity;
		if (sol::object Location = T["location"]; Location.valid() && !Location.is<sol::lua_nil_t>())
		{
			FVector V;
			if (!ReadVectorTable(Location, V, Error, TEXT("Transform.location"))) return false;
			Out.SetLocation(V);
		}
		if (sol::object Rotation = T["rotation"]; Rotation.valid() && !Rotation.is<sol::lua_nil_t>())
		{
			if (!Rotation.is<sol::table>())
			{
				Error = TEXT("Transform.rotation expects a {pitch=,yaw=,roll=} or {x=,y=,z=} table");
				return false;
			}
			sol::table R = Rotation.as<sol::table>();
			const sol::object Pitch = R["pitch"], Yaw = R["yaw"], Roll = R["roll"];
			if (Pitch.is<double>() || Yaw.is<double>() || Roll.is<double>())
			{
				Out.SetRotation(FRotator(Pitch.is<double>() ? Pitch.as<double>() : 0.0, Yaw.is<double>() ? Yaw.as<double>() : 0.0,
					Roll.is<double>() ? Roll.as<double>() : 0.0).Quaternion());
			}
			else
			{
				FVector V;
				if (!ReadVectorTable(Rotation, V, Error, TEXT("Transform.rotation"))) return false;
				Out.SetRotation(FRotator(V.Y, V.Z, V.X).Quaternion());
			}
		}
		if (sol::object Scale = T["scale"]; Scale.valid() && !Scale.is<sol::lua_nil_t>())
		{
			FVector V;
			if (!ReadVectorTable(Scale, V, Error, TEXT("Transform.scale"))) return false;
			Out.SetScale3D(V);
		}
		return true;
	}

	template <typename T>
	bool ReadAssetValue(const sol::object& Value, const TCHAR* TypeName, TWeakObjectPtr<UObject>& Out, FString& Error)
	{
		if (!Value.is<std::string>())
		{
			Error = FString::Printf(TEXT("%s expects an asset path string"), TypeName);
			return false;
		}
		const FString Path = NeoLuaStr::ToFString(Value.as<std::string>());
		T* Asset = NeoLuaAsset::ResolveWithRegistry<T>(Path);
		if (!Asset)
		{
			Error = FString::Printf(TEXT("'%s' could not be resolved as a %s"), *Path, TypeName);
			return false;
		}
		Out = Asset;
		return true;
	}

	FString StateListForError(const UCustomizableObject* Object)
	{
		TArray<FString> Names;
		for (int32 Index = 0; Index < Object->GetStateCount(); ++Index)
		{
			Names.Add(Object->GetStateName(Index));
		}
		return Names.Num() ? FString::Join(Names, TEXT(", ")) : FString(TEXT("<none>"));
	}

	int32 ReadRangeIndex(const sol::optional<sol::table>& OptsOpt, FString& Error, const TSet<FString>& Allowed)
	{
		using namespace NSAIMutableExtension;
		if (!OptsOpt.has_value()) return -1;
		if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error)) return INDEX_NONE - 1;
		double Range = -1.0;
		if (!ReadNumber(OptsOpt.value(), "range_index", Range, Error)) return INDEX_NONE - 1;
		return static_cast<int32>(Range);
	}

	sol::object SkeletalMeshInfo(sol::state_view Lua, const USkeletalMesh* Mesh, const FName& Component)
	{
		if (!Mesh) return sol::lua_nil;
		sol::table T = Lua.create_table();
		T["path"] = NeoLuaStr::ToStdString(Mesh->GetPathName());
		T["transient"] = Mesh->HasAnyFlags(RF_Transient) || Mesh->GetOutermost() == GetTransientPackage();
		T["component"] = NeoLuaStr::ToStdString(Component.ToString());
		return T;
	}
}

namespace NSAIMutableParams
{
	sol::table ColorToTable(sol::state_view Lua, const FLinearColor& Color)
	{
		sol::table T = Lua.create_table();
		T["r"] = Color.R; T["g"] = Color.G; T["b"] = Color.B; T["a"] = Color.A;
		// Vector parameters share the Color type; expose the component aliases on the same table.
		T["x"] = Color.R; T["y"] = Color.G; T["z"] = Color.B; T["w"] = Color.A;
		return T;
	}

	sol::table VectorToTable(sol::state_view Lua, const FVector& Vector)
	{
		sol::table T = Lua.create_table();
		T["x"] = Vector.X; T["y"] = Vector.Y; T["z"] = Vector.Z;
		return T;
	}

	sol::table Vector4ToTable(sol::state_view Lua, const FVector4f& Vector)
	{
		sol::table T = Lua.create_table();
		T["x"] = Vector.X; T["y"] = Vector.Y; T["z"] = Vector.Z; T["w"] = Vector.W;
		return T;
	}

	sol::table TransformToTable(sol::state_view Lua, const FTransform& Transform)
	{
		sol::table T = Lua.create_table();
		T["location"] = VectorToTable(Lua, Transform.GetLocation());
		const FRotator Rotator = Transform.Rotator();
		sol::table R = Lua.create_table();
		R["pitch"] = Rotator.Pitch; R["yaw"] = Rotator.Yaw; R["roll"] = Rotator.Roll;
		T["rotation"] = R;
		T["scale"] = VectorToTable(Lua, Transform.GetScale3D());
		return T;
	}

	sol::table ProjectorToTable(sol::state_view Lua, const FCustomizableObjectProjector& Projector)
	{
		sol::table T = Lua.create_table();
		T["position"] = VectorToTable(Lua, FVector(Projector.Position));
		T["direction"] = VectorToTable(Lua, FVector(Projector.Direction));
		T["up"] = VectorToTable(Lua, FVector(Projector.Up));
		T["scale"] = VectorToTable(Lua, FVector(Projector.Scale));
		T["angle"] = Projector.Angle;
		T["type"] = NeoLuaStr::ToStdString(NeoLuaEnum::ToString(Projector.ProjectionType));
		return T;
	}

	sol::object AssetToLua(sol::state_view Lua, const UObject* Asset)
	{
		if (!Asset) return sol::lua_nil;
		return sol::make_object(Lua, NeoLuaStr::ToStdString(Asset->GetPathName()));
	}

	FString ParameterTypeName(const UCustomizableObject* Object, const FString& Name)
	{
		if (!Object || !Object->IsCompiled() || !Object->ContainsParameter(Name))
		{
			return FString();
		}
		const EMutableParameterType Type = Object->GetParameterTypeByName(Name);
		if (Type == EMutableParameterType::None)
		{
			return FString();
		}
		return NeoLuaEnum::ToString(Type);
	}

	int32 ValueRange(UCustomizableObjectInstance* Instance, const FString& Name, const FString& Type)
	{
		const UCustomizableObject* Object = Instance ? Instance->GetCustomizableObject() : nullptr;
		if (!Object || !Object->IsCompiled() || !Object->IsParameterMultidimensional(Name))
		{
			return -1;
		}
		if (Type == TEXT("Int")) return Instance->GetIntValueRange(Name);
		if (Type == TEXT("Float")) return Instance->GetFloatValueRange(Name);
		if (Type == TEXT("Texture")) return Instance->GetTextureValueRange(Name);
		if (Type == TEXT("Projector")) return Instance->GetProjectorValueRange(Name);
		return -1;
	}

	bool Stage(UCustomizableObjectInstance* Instance, const FString& Name, const sol::object& Value, int32 RangeIndex,
		FStagedParameter& OutStaged, FString& OutError)
	{
		if (!Instance)
		{
			OutError = TEXT("instance required");
			return false;
		}
		const UCustomizableObject* Object = Instance->GetCustomizableObject();
		if (!Object)
		{
			OutError = TEXT("the instance has no Customizable Object");
			return false;
		}
		if (!Object->IsCompiled())
		{
			OutError = FString::Printf(TEXT("Customizable Object '%s' is not compiled; parameters are only known after mutable_compile(...)"), *Object->GetPathName());
			return false;
		}
		if (Name.IsEmpty())
		{
			OutError = TEXT("parameter name required");
			return false;
		}
		const FString Type = ParameterTypeName(Object, Name);
		if (Type.IsEmpty())
		{
			OutError = FString::Printf(TEXT("unknown parameter '%s'; use list('parameters')"), *Name);
			return false;
		}
		if (RangeIndex < -1)
		{
			OutError = TEXT("range_index must be -1 or a non-negative index");
			return false;
		}
		if (RangeIndex >= 0 && !Object->IsParameterMultidimensional(Name))
		{
			OutError = FString::Printf(TEXT("parameter '%s' is not multidimensional; omit range_index"), *Name);
			return false;
		}

		OutStaged = FStagedParameter();
		OutStaged.Name = Name;
		OutStaged.Type = Type;
		OutStaged.RangeIndex = RangeIndex;

		if (Type == TEXT("Bool"))
		{
			if (!Value.is<bool>()) { OutError = FString::Printf(TEXT("parameter '%s' (Bool) expects a boolean"), *Name); return false; }
			OutStaged.bBool = Value.as<bool>();
			return true;
		}
		if (Type == TEXT("Int"))
		{
			if (!Value.is<std::string>()) { OutError = FString::Printf(TEXT("parameter '%s' (Int) expects an option name string; see list('enum_values', {parameter='%s'})"), *Name, *Name); return false; }
			OutStaged.Option = NeoLuaStr::ToFString(Value.as<std::string>());
			if (!Object->ContainsEnumParameterValue(Name, OutStaged.Option))
			{
				TArray<FString> Options;
				for (int32 Index = 0; Index < Object->GetEnumParameterNumValues(Name); ++Index)
				{
					Options.Add(Object->GetEnumParameterValue(Name, Index));
				}
				OutError = FString::Printf(TEXT("parameter '%s' has no option '%s'; options: %s"), *Name, *OutStaged.Option, *FString::Join(Options, TEXT(", ")));
				return false;
			}
			return true;
		}
		if (Type == TEXT("Float"))
		{
			if (!Value.is<double>() || !FMath::IsFinite(Value.as<double>())) { OutError = FString::Printf(TEXT("parameter '%s' (Float) expects a finite number"), *Name); return false; }
			OutStaged.Float = static_cast<float>(Value.as<double>());
			return true;
		}
		if (Type == TEXT("Color"))
		{
			// Vector parameters share the Color parameter type and storage: the engine cannot tell them apart
			// (ContainsVectorParameter and 5.8's ContainsColorParameter both test EMutableParameterType::Color,
			// CustomizableObjectInstance.cpp 5.7:2867 / 5.8:2288,2294; ContainsColorParameter does not exist on 5.7).
			// Accept either table shape and pick the matching typed setter from the value.
			if (Value.is<sol::table>())
			{
				sol::table T = Value.as<sol::table>();
				const sol::object R = T["r"], X = T["x"];
				if ((!R.valid() || R.is<sol::lua_nil_t>()) && X.valid() && !X.is<sol::lua_nil_t>())
				{
					OutStaged.bIsVector = true;
					return ReadVector4Table(Value, OutStaged.Vector, OutError, *FString::Printf(TEXT("parameter '%s' (Color as vector)"), *Name));
				}
			}
			if (!ReadColorTable(Value, OutStaged.Color, OutError, *FString::Printf(TEXT("parameter '%s' (Color)"), *Name)))
			{
				OutError += TEXT(" or a {x=,y=,z=,w=} table");
				return false;
			}
			return true;
		}
		if (Type == TEXT("Transform"))
		{
			return ReadTransformTable(Value, OutStaged.Transform, OutError);
		}
		if (Type == TEXT("Texture"))
		{
			return ReadAssetValue<UTexture>(Value, TEXT("Texture"), OutStaged.Asset, OutError);
		}
		if (Type == TEXT("SkeletalMesh"))
		{
			return ReadAssetValue<USkeletalMesh>(Value, TEXT("SkeletalMesh"), OutStaged.Asset, OutError);
		}
		if (Type == TEXT("Material"))
		{
			return ReadAssetValue<UMaterialInterface>(Value, TEXT("Material"), OutStaged.Asset, OutError);
		}
		if (Type == TEXT("Projector"))
		{
			if (!Value.is<sol::table>())
			{
				OutError = FString::Printf(TEXT("parameter '%s' (Projector) expects a {position=,direction=,up=,scale=,angle=} table"), *Name);
				return false;
			}
			sol::table T = Value.as<sol::table>();
			auto ReadOptionalVector = [&](const char* Key, FVector& Out) -> bool
			{
				sol::object V = T[Key];
				if (!V.valid() || V.is<sol::lua_nil_t>()) return true;
				return ReadVectorTable(V, Out, OutError, *FString::Printf(TEXT("Projector.%s"), UTF8_TO_TCHAR(Key)));
			};
			if (!ReadOptionalVector("position", OutStaged.ProjectorPosition)) return false;
			if (!ReadOptionalVector("direction", OutStaged.ProjectorDirection)) return false;
			if (!ReadOptionalVector("up", OutStaged.ProjectorUp)) return false;
			if (!ReadOptionalVector("scale", OutStaged.ProjectorScale)) return false;
			sol::object Angle = T["angle"];
			if (Angle.valid() && !Angle.is<sol::lua_nil_t>())
			{
				if (!Angle.is<double>()) { OutError = TEXT("Projector.angle expects a number (radians)"); return false; }
				OutStaged.ProjectorAngle = static_cast<float>(Angle.as<double>());
			}
			return true;
		}
		OutError = FString::Printf(TEXT("parameter '%s' has type %s, which this binding does not write (use invoke() for InstancedStruct parameters)"), *Name, *Type);
		return false;
	}

	void Apply(UCustomizableObjectInstance* Instance, const FStagedParameter& Staged)
	{
		if (!Instance) return;
		const FString& Name = Staged.Name;
		if (Staged.Type == TEXT("Bool"))
		{
			Instance->SetBoolParameterSelectedOption(Name, Staged.bBool);
		}
		else if (Staged.Type == TEXT("Int"))
		{
			Instance->SetEnumParameterSelectedOption(Name, Staged.Option, Staged.RangeIndex);
		}
		else if (Staged.Type == TEXT("Float"))
		{
			Instance->SetFloatParameterSelectedOption(Name, Staged.Float, Staged.RangeIndex);
		}
		else if (Staged.Type == TEXT("Color"))
		{
			if (Staged.bIsVector)
			{
#if UE_VERSION_OLDER_THAN(5, 8, 0)
				Instance->SetVectorParameterSelectedOption(Name, FLinearColor(Staged.Vector.X, Staged.Vector.Y, Staged.Vector.Z, Staged.Vector.W));
#else
				Instance->SetVectorParameterSelectedOption(Name, Staged.Vector);
#endif
			}
			else
			{
				Instance->SetColorParameterSelectedOption(Name, Staged.Color);
			}
		}
		else if (Staged.Type == TEXT("Transform"))
		{
			Instance->SetTransformParameterSelectedOption(Name, Staged.Transform);
		}
		else if (Staged.Type == TEXT("Texture"))
		{
			Instance->SetTextureParameterSelectedOption(Name, Cast<UTexture>(Staged.Asset.Get()), Staged.RangeIndex);
		}
		else if (Staged.Type == TEXT("SkeletalMesh"))
		{
			Instance->SetSkeletalMeshParameterSelectedOption(Name, Cast<USkeletalMesh>(Staged.Asset.Get()), Staged.RangeIndex);
		}
		else if (Staged.Type == TEXT("Material"))
		{
			Instance->SetMaterialParameterSelectedOption(Name, Cast<UMaterialInterface>(Staged.Asset.Get()), Staged.RangeIndex);
		}
		else if (Staged.Type == TEXT("Projector"))
		{
#if UE_VERSION_OLDER_THAN(5, 8, 0)
			Instance->SetProjectorValue(Name, Staged.ProjectorPosition, Staged.ProjectorDirection, Staged.ProjectorUp, Staged.ProjectorScale,
				Staged.ProjectorAngle, Staged.RangeIndex);
#else
			FCustomizableObjectProjector Projector = Instance->GetProjectorParameterSelectedOption(Name, Staged.RangeIndex);
			Projector.Position = FVector3f(Staged.ProjectorPosition);
			Projector.Direction = FVector3f(Staged.ProjectorDirection);
			Projector.Up = FVector3f(Staged.ProjectorUp);
			Projector.Scale = FVector3f(Staged.ProjectorScale);
			Projector.Angle = Staged.ProjectorAngle;
			Instance->SetProjectorParameterSelectedOption(Name, Projector, Staged.RangeIndex);
#endif
		}
	}

	sol::object Read(sol::state_view Lua, UCustomizableObjectInstance* Instance, const FString& Name, int32 RangeIndex, FString& OutError)
	{
		if (!Instance)
		{
			OutError = TEXT("instance required");
			return sol::make_object(Lua, sol::lua_nil);
		}
		const UCustomizableObject* Object = Instance->GetCustomizableObject();
		if (!Object)
		{
			OutError = TEXT("the instance has no Customizable Object");
			return sol::make_object(Lua, sol::lua_nil);
		}
		if (!Object->IsCompiled())
		{
			OutError = FString::Printf(TEXT("Customizable Object '%s' is not compiled; parameters are only known after mutable_compile(...)"), *Object->GetPathName());
			return sol::make_object(Lua, sol::lua_nil);
		}
		const FString Type = ParameterTypeName(Object, Name);
		if (Type.IsEmpty())
		{
			OutError = FString::Printf(TEXT("unknown parameter '%s'; use list('parameters')"), *Name);
			return sol::make_object(Lua, sol::lua_nil);
		}
		if (Type == TEXT("Bool")) return sol::make_object(Lua, Instance->GetBoolParameterSelectedOption(Name));
		if (Type == TEXT("Int")) return sol::make_object(Lua, NeoLuaStr::ToStdString(Instance->GetEnumParameterSelectedOption(Name, RangeIndex)));
		if (Type == TEXT("Float")) return sol::make_object(Lua, static_cast<double>(Instance->GetFloatParameterSelectedOption(Name, RangeIndex)));
		if (Type == TEXT("Color"))
		{
			// Color and Vector parameters read the same descriptor slot (5.8 GetVectorParameterSelectedOption is
			// Descriptor.GetVectorParameterSelectedOption, exactly what GetColorParameterSelectedOption returns,
			// CustomizableObjectInstance.cpp 5.8:2082-2085,2106-2109), so one table with r/g/b/a and x/y/z/w aliases serves both.
			return ColorToTable(Lua, Instance->GetColorParameterSelectedOption(Name));
		}
		if (Type == TEXT("Transform")) return TransformToTable(Lua, Instance->GetTransformParameterSelectedOption(Name));
		if (Type == TEXT("Texture")) return AssetToLua(Lua, Instance->GetTextureParameterSelectedOption(Name, RangeIndex));
		if (Type == TEXT("SkeletalMesh")) return AssetToLua(Lua, Instance->GetSkeletalMeshParameterSelectedOption(Name, RangeIndex));
		if (Type == TEXT("Material")) return AssetToLua(Lua, Instance->GetMaterialParameterSelectedOption(Name, RangeIndex));
		if (Type == TEXT("Projector"))
		{
#if UE_VERSION_OLDER_THAN(5, 8, 0)
			FVector Position, Direction, Up, Scale;
			float Angle = 0.0f;
			ECustomizableObjectProjectorType ProjectorType = ECustomizableObjectProjectorType::Planar;
			Instance->GetProjectorValue(Name, Position, Direction, Up, Scale, Angle, ProjectorType, RangeIndex);
			FCustomizableObjectProjector Projector;
			Projector.Position = FVector3f(Position);
			Projector.Direction = FVector3f(Direction);
			Projector.Up = FVector3f(Up);
			Projector.Scale = FVector3f(Scale);
			Projector.Angle = Angle;
			Projector.ProjectionType = ProjectorType;
			return ProjectorToTable(Lua, Projector);
#else
			return ProjectorToTable(Lua, Instance->GetProjectorParameterSelectedOption(Name, RangeIndex));
#endif
		}
		OutError = FString::Printf(TEXT("parameter '%s' has type %s, which this binding does not read (use invoke() for InstancedStruct parameters)"), *Name, *Type);
		return sol::make_object(Lua, sol::lua_nil);
	}
}

namespace NSAIMutableExtension
{
	UCustomizableObjectInstance* ResolveInstanceHandle(sol::table Self, FString& OutError)
	{
		sol::object IdObj = Self["_mutable_instance_id"];
		if (IdObj.is<double>())
		{
			const int32 Id = static_cast<int32>(IdObj.as<double>());
			UCustomizableObjectInstance* Instance = NSAIMutableJobs::FindInstance(Id);
			if (!Instance)
			{
				OutError = FString::Printf(TEXT("instance %d is no longer registered (released or module shutdown); create a new one"), Id);
			}
			return Instance;
		}
		sol::object PathObj = Self["path"];
		if (PathObj.is<std::string>())
		{
			const FString Path = NeoLuaStr::ToFString(PathObj.as<std::string>());
			UCustomizableObjectInstance* Instance = NeoLuaAsset::ResolveWithRegistry<UCustomizableObjectInstance>(Path);
			if (!Instance)
			{
				OutError = FString::Printf(TEXT("'%s' is not a loaded CustomizableObjectInstance"), *Path);
			}
			return Instance;
		}
		OutError = TEXT("not an instance handle (expected a table with _mutable_instance_id or path)");
		return nullptr;
	}

	UCustomizableObjectInstance* ResolveInstanceByIdOrPath(const sol::object& IdOrPath, FString& OutError)
	{
		if (IdOrPath.is<double>())
		{
			const int32 Id = static_cast<int32>(IdOrPath.as<double>());
			UCustomizableObjectInstance* Instance = NSAIMutableJobs::FindInstance(Id);
			if (!Instance)
			{
				OutError = FString::Printf(TEXT("unknown instance id %d (registered ids: %d)"), Id, NSAIMutableJobs::ListInstanceIds().Num());
			}
			return Instance;
		}
		if (IdOrPath.is<std::string>())
		{
			const FString Path = NeoLuaStr::ToFString(IdOrPath.as<std::string>());
			UCustomizableObjectInstance* Instance = NeoLuaAsset::ResolveWithRegistry<UCustomizableObjectInstance>(Path);
			if (!Instance)
			{
				OutError = FString::Printf(TEXT("'%s' is not a CustomizableObjectInstance asset"), *Path);
			}
			return Instance;
		}
		if (IdOrPath.is<sol::table>())
		{
			return ResolveInstanceHandle(IdOrPath.as<sol::table>(), OutError);
		}
		OutError = TEXT("expected a registry id (number), an asset path (string) or an instance handle");
		return nullptr;
	}

	sol::object MakeInstanceHandle(sol::state_view Lua, UCustomizableObjectInstance* Instance, FLuaSessionData& Session)
	{
		if (!Instance)
		{
			return sol::lua_nil;
		}
		if (!IsTransientInstance(Instance))
		{
			// Persisted asset: the generic open_asset handle (save/get/set/...) plus the enrichment.
			sol::protected_function OpenAsset = Lua["open_asset"];
			if (OpenAsset.valid())
			{
				sol::protected_function_result Opened = OpenAsset(NeoLuaStr::ToStdString(Instance->GetOutermost()->GetName()));
				if (Opened.valid() && Opened.get<sol::object>().is<sol::table>())
				{
					return Opened.get<sol::object>();
				}
			}
		}
		FString Error;
		const int32 Id = NSAIMutableJobs::RegisterInstance(Instance, Error);
		if (Id <= 0)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] instance handle -> %s"), *Error));
			return sol::lua_nil;
		}
		sol::table Handle = Lua.create_table();
		Handle["_mutable_instance_id"] = Id;
		Handle["id"] = Id;
		Handle["path"] = NeoLuaStr::ToStdString(Instance->GetPathName());
		Handle["kind"] = "customizable_object_instance";
		Handle["transient"] = true;
		sol::protected_function Enrich = Lua["_enrich_customizable_object_instance"];
		if (Enrich.valid())
		{
			sol::protected_function_result Result = Enrich(Handle);
			if (!Result.valid())
			{
				sol::error Err = Result;
				Session.Log(FString::Printf(TEXT("[FAIL] _enrich_customizable_object_instance -> %s"), UTF8_TO_TCHAR(Err.what())));
			}
		}
		return Handle;
	}

	void BindMutableInstanceLua(sol::state& Lua, FLuaSessionData& Session)
	{
		using namespace NSAIMutableParams;
		Lua.set_function("_enrich_customizable_object_instance", [&Session](sol::table Handle, sol::this_state S)
		{
			sol::state_view LuaView(S);
			FString ResolveError;
			UCustomizableObjectInstance* Instance = ResolveInstanceHandle(Handle, ResolveError);
			if (!Instance) return;
			const TWeakObjectPtr<UCustomizableObjectInstance> WeakInstance(Instance);
			const bool bTransient = IsTransientInstance(Instance);
			const int32 RegistryId = NSAIMutableJobs::FindInstanceId(Instance);

			const char* HelpText =
				"CustomizableObjectInstance (Mutable) enrichment.\n"
				"  info() — id, transient, object, state, compiled, has_any_skeletal_mesh, updating, components[], component_meshes{}\n"
				"  list('parameters') — {name, type, value, relevant, dirty, range, multidimensional}\n"
				"  get_parameter(name, {range_index=-1}) / set_parameter(name, value, opts?) — typed, validated reads and writes\n"
				"  set_parameters({name=value, ...}) — atomic: one bad key refuses the whole call\n"
				"  set_state(name) / randomize(seed?) / reset_defaults(param?)\n"
				"  update({wait=false, timeout=300, high_priority=true, allow_auto_compile=false}) — pollable update job\n"
				"  skeletal_mesh(component?) — generated mesh {path, transient, component} after an update\n"
				"  bake({output_path=..., base_name=..., wait=false, timeout=900}) — pollable bake job; saves packages to disk (not undoable)\n"
				"  clone() / save_as(path) / release()\n"
				"Parameter writes are refused until the Customizable Object is compiled (engine early-outs on uncompiled objects).\n";
			Handle["_help_text"] = HelpText;
			if (bTransient)
			{
				Handle.set_function("help", [HelpText, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
				{
					Session.Log(FString::Printf(TEXT("[OK] help()\n%s"), UTF8_TO_TCHAR(HelpText)));
					return sol::make_object(sol::state_view(S2), HelpText);
				});
			}

			auto Resolve = [WeakInstance, &Session](const TCHAR* Verb) -> UCustomizableObjectInstance*
			{
				UCustomizableObjectInstance* Live = WeakInstance.Get();
				if (!Live)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> the instance is no longer alive (released or garbage collected)"), Verb));
				}
				return Live;
			};

			// Persisted instances are transactional assets; transient ones are scratch objects.
			auto WriteScope = [bTransient, &Session](UCustomizableObjectInstance* Live, const TCHAR* Verb) -> bool
			{
				if (bTransient) return true;
				if (!Session.EnsureAssetEditable(Live, Verb))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Session.EditAccessFailure));
					return false;
				}
				return true;
			};

			Handle.set_function("info", [Resolve, bTransient, RegistryId](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("info()"));
				if (!Live) return sol::lua_nil;
				sol::table T = L2.create_table();
				if (RegistryId > 0) T["id"] = RegistryId;
				T["transient"] = bTransient;
				T["path"] = NeoLuaStr::ToStdString(Live->GetPathName());
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				T["object"] = Object ? sol::make_object(L2, NeoLuaStr::ToStdString(Object->GetPathName())) : sol::make_object(L2, sol::lua_nil);
				T["compiled"] = Object && Object->IsCompiled();
				T["state"] = NeoLuaStr::ToStdString(Live->GetCurrentState());
				T["has_any_skeletal_mesh"] = Live->HasAnySkeletalMesh();
				T["has_any_parameters"] = Live->HasAnyParameters();
				UCustomizableObjectSystem* System = UCustomizableObjectSystem::IsCreated() ? UCustomizableObjectSystem::GetInstance() : nullptr;
				T["updating"] = System && System->IsUpdating(Live);
				sol::table Components = L2.create_table();
				sol::table Meshes = L2.create_table();
				int32 Index = 1;
				for (const FName& Component : Live->GetComponentNames())
				{
					Components[Index++] = NeoLuaStr::ToStdString(Component.ToString());
					if (const USkeletalMesh* Mesh = Live->GetSkeletalMeshComponentSkeletalMesh(Component))
					{
						Meshes[NeoLuaStr::ToStdString(Component.ToString())] = NeoLuaStr::ToStdString(Mesh->GetPathName());
					}
				}
				T["components"] = Components;
				T["component_meshes"] = Meshes;
				return T;
			});

			Handle.set_function("list", [Resolve, &Session](sol::table /*self*/, const std::string& Kind, sol::optional<sol::table> /*Opts*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("list()"));
				if (!Live) return sol::lua_nil;
				const FString FKind = NeoLuaStr::ToFString(Kind).ToLower();
				if (FKind != TEXT("parameters"))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] list(\"%s\") -> only 'parameters' is supported on instances"), *FKind));
					return sol::lua_nil;
				}
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				sol::table Items = L2.create_table();
				if (!Object || !Object->IsCompiled())
				{
					Session.Log(TEXT("[WARN] list(\"parameters\") -> the Customizable Object is not compiled; nothing to list"));
					return Items;
				}
				const int32 Count = Object->GetParameterCount();
				for (int32 Index = 0; Index < Count; ++Index)
				{
					const FString Name = Object->GetParameterName(Index);
					const FString Type = ParameterTypeName(Object, Name);
					sol::table Item = L2.create_table();
					Item["name"] = NeoLuaStr::ToStdString(Name);
					Item["type"] = NeoLuaStr::ToStdString(Type);
					FString ReadError;
					sol::object Value = Read(L2, Live, Name, -1, ReadError);
					Item["value"] = Value;
					if (!ReadError.IsEmpty()) Item["value_error"] = NeoLuaStr::ToStdString(ReadError);
					Item["relevant"] = Live->IsParameterRelevant(Name);
					Item["dirty"] = Live->IsParameterDirty(Name);
					Item["multidimensional"] = Object->IsParameterMultidimensional(Name);
					Item["range"] = ValueRange(Live, Name, Type);
					Items[Index + 1] = Item;
				}
				return Items;
			});

			Handle.set_function("get_parameter", [Resolve, &Session](sol::table /*self*/, const std::string& Name, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("get_parameter()"));
				if (!Live) return sol::lua_nil;
				const FString ParamName = NeoLuaStr::ToFString(Name);
				FString Error;
				static const TSet<FString> Allowed = { TEXT("range_index") };
				const int32 RangeIndex = ReadRangeIndex(OptsOpt, Error, Allowed);
				if (!Error.IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] get_parameter(\"%s\") -> %s"), *ParamName, *Error));
					return sol::lua_nil;
				}
				sol::object Value = Read(L2, Live, ParamName, RangeIndex, Error);
				if (!Error.IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] get_parameter(\"%s\") -> %s"), *ParamName, *Error));
					return sol::lua_nil;
				}
				return Value;
			});

			Handle.set_function("set_parameter", [Resolve, WriteScope, bTransient, &Session](sol::table /*self*/, const std::string& Name, sol::object Value, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("set_parameter()"));
				if (!Live) return sol::make_object(L2, false);
				const FString ParamName = NeoLuaStr::ToFString(Name);
				FString Error;
				static const TSet<FString> Allowed = { TEXT("range_index") };
				const int32 RangeIndex = ReadRangeIndex(OptsOpt, Error, Allowed);
				FStagedParameter Staged;
				if (Error.IsEmpty())
				{
					Stage(Live, ParamName, Value, RangeIndex, Staged, Error);
				}
				if (!Error.IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_parameter(\"%s\") -> %s"), *ParamName, *Error));
					return sol::make_object(L2, false);
				}
				if (!WriteScope(Live, TEXT("set_parameter"))) return sol::make_object(L2, false);
				if (bTransient)
				{
					Apply(Live, Staged);
				}
				else
				{
					FScopedTransaction Transaction(LOCTEXT("SetMutableParameter", "Set Customizable Object Instance parameter"));
					Live->Modify();
					Apply(Live, Staged);
					Live->MarkPackageDirty();
				}
				Session.Log(FString::Printf(TEXT("[OK] set_parameter(\"%s\") -> %s written"), *ParamName, *Staged.Type));
				return sol::make_object(L2, true);
			});

			Handle.set_function("set_parameters", [Resolve, WriteScope, bTransient, &Session](sol::table /*self*/, sol::table Values, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("set_parameters()"));
				if (!Live) return sol::make_object(L2, false);
				TArray<FStagedParameter> Staged;
				for (const auto& Pair : Values)
				{
					if (!Pair.first.is<std::string>())
					{
						Session.Log(TEXT("[FAIL] set_parameters() -> values must be keyed by parameter name (nothing was changed)"));
						return sol::make_object(L2, false);
					}
					const FString Name = NeoLuaStr::ToFString(Pair.first.as<std::string>());
					FString Error;
					FStagedParameter& Entry = Staged.AddDefaulted_GetRef();
					if (!Stage(Live, Name, Pair.second, -1, Entry, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] set_parameters() -> %s (nothing was changed)"), *Error));
						return sol::make_object(L2, false);
					}
				}
				if (Staged.Num() == 0)
				{
					Session.Log(TEXT("[WARN] set_parameters() -> empty table, nothing to change"));
					return sol::make_object(L2, true);
				}
				if (!WriteScope(Live, TEXT("set_parameters"))) return sol::make_object(L2, false);
				if (bTransient)
				{
					for (const FStagedParameter& Entry : Staged) Apply(Live, Entry);
				}
				else
				{
					FScopedTransaction Transaction(LOCTEXT("SetMutableParameters", "Set Customizable Object Instance parameters"));
					Live->Modify();
					for (const FStagedParameter& Entry : Staged) Apply(Live, Entry);
					Live->MarkPackageDirty();
				}
				TArray<FString> Names;
				for (const FStagedParameter& Entry : Staged) Names.Add(Entry.Name);
				Session.Log(FString::Printf(TEXT("[OK] set_parameters() -> %d written (%s)"), Staged.Num(), *FString::Join(Names, TEXT(", "))));
				return sol::make_object(L2, true);
			});

			Handle.set_function("set_state", [Resolve, WriteScope, bTransient, &Session](sol::table /*self*/, const std::string& State, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("set_state()"));
				if (!Live) return sol::make_object(L2, false);
				const FString FState = NeoLuaStr::ToFString(State);
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				if (!Object || !Object->IsCompiled())
				{
					Session.Log(TEXT("[FAIL] set_state() -> the Customizable Object is not compiled, so no states are known"));
					return sol::make_object(L2, false);
				}
				bool bFound = false;
				for (int32 Index = 0; Index < Object->GetStateCount() && !bFound; ++Index)
				{
					bFound = Object->GetStateName(Index) == FState;
				}
				if (!bFound)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] set_state(\"%s\") -> unknown state; states: %s"), *FState, *StateListForError(Object)));
					return sol::make_object(L2, false);
				}
				if (!WriteScope(Live, TEXT("set_state"))) return sol::make_object(L2, false);
				if (bTransient)
				{
					Live->SetCurrentState(FState);
				}
				else
				{
					FScopedTransaction Transaction(LOCTEXT("SetMutableState", "Set Customizable Object Instance state"));
					Live->Modify();
					Live->SetCurrentState(FState);
					Live->MarkPackageDirty();
				}
				Session.Log(FString::Printf(TEXT("[OK] set_state(\"%s\")"), *FState));
				return sol::make_object(L2, true);
			});

			Handle.set_function("randomize", [Resolve, WriteScope, bTransient, &Session](sol::table /*self*/, sol::optional<double> SeedOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("randomize()"));
				if (!Live) return sol::make_object(L2, false);
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				if (!Object || !Object->IsCompiled())
				{
					Session.Log(TEXT("[FAIL] randomize() -> the Customizable Object is not compiled; parameters are unknown"));
					return sol::make_object(L2, false);
				}
				if (!WriteScope(Live, TEXT("randomize"))) return sol::make_object(L2, false);
				auto Do = [&]()
				{
					if (SeedOpt.has_value()) Live->SetRandomValuesFromStream(FRandomStream(static_cast<int32>(SeedOpt.value())));
					else Live->SetRandomValues();
				};
				if (bTransient)
				{
					Do();
				}
				else
				{
					FScopedTransaction Transaction(LOCTEXT("RandomizeMutableInstance", "Randomize Customizable Object Instance"));
					Live->Modify();
					Do();
					Live->MarkPackageDirty();
				}
				Session.Log(SeedOpt.has_value()
					? FString::Printf(TEXT("[OK] randomize(%d)"), static_cast<int32>(SeedOpt.value()))
					: FString(TEXT("[OK] randomize()")));
				return sol::make_object(L2, true);
			});

			Handle.set_function("reset_defaults", [Resolve, WriteScope, bTransient, &Session](sol::table /*self*/, sol::optional<std::string> ParamOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("reset_defaults()"));
				if (!Live) return sol::make_object(L2, false);
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				if (!Object || !Object->IsCompiled())
				{
					Session.Log(TEXT("[FAIL] reset_defaults() -> the Customizable Object is not compiled; parameters are unknown"));
					return sol::make_object(L2, false);
				}
				const FString Param = NeoLuaStr::ToFStringOpt(ParamOpt);
				if (!Param.IsEmpty() && ParameterTypeName(Object, Param).IsEmpty())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] reset_defaults(\"%s\") -> unknown parameter"), *Param));
					return sol::make_object(L2, false);
				}
				if (!WriteScope(Live, TEXT("reset_defaults"))) return sol::make_object(L2, false);
				auto Do = [&]()
				{
					if (Param.IsEmpty()) Live->SetDefaultValues();
					else Live->SetDefaultValue(Param);
				};
				if (bTransient)
				{
					Do();
				}
				else
				{
					FScopedTransaction Transaction(LOCTEXT("ResetMutableDefaults", "Reset Customizable Object Instance defaults"));
					Live->Modify();
					Do();
					Live->MarkPackageDirty();
				}
				Session.Log(Param.IsEmpty() ? FString(TEXT("[OK] reset_defaults() -> all parameters")) : FString::Printf(TEXT("[OK] reset_defaults(\"%s\")"), *Param));
				return sol::make_object(L2, true);
			});

			Handle.set_function("update", [Resolve, &Session](sol::table /*self*/, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("update()"));
				if (!Live) return sol::lua_nil;
				bool bWait = false;
				double Timeout = 300.0;
				bool bHighPriority = true;
				bool bAllowAutoCompile = false;
				FString Error;
				if (OptsOpt.has_value())
				{
					static const TSet<FString> Allowed = { TEXT("wait"), TEXT("timeout"), TEXT("high_priority"), TEXT("allow_auto_compile") };
					if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error)
						|| !ReadBool(OptsOpt.value(), "wait", bWait, Error)
						|| !ReadNumber(OptsOpt.value(), "timeout", Timeout, Error)
						|| !ReadBool(OptsOpt.value(), "high_priority", bHighPriority, Error)
						|| !ReadBool(OptsOpt.value(), "allow_auto_compile", bAllowAutoCompile, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] update() -> %s"), *Error));
						return sol::lua_nil;
					}
					if (Timeout <= 0.0)
					{
						Session.Log(TEXT("[FAIL] update() -> 'timeout' must be > 0 seconds"));
						return sol::lua_nil;
					}
				}
				// Refuse uncompiled objects before the engine reports ErrorUncompiled (or auto-compiles), so behaviour is deterministic.
				const UCustomizableObject* Object = Live->GetCustomizableObject();
				if (!Object)
				{
					Session.Log(TEXT("[FAIL] update() -> the instance has no Customizable Object"));
					return sol::lua_nil;
				}
				if (!Object->IsCompiled() && !bAllowAutoCompile)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] update() -> Customizable Object '%s' is not compiled; run mutable_compile(...) first or pass allow_auto_compile=true"), *Object->GetPathName()));
					return sol::lua_nil;
				}
				const TWeakObjectPtr<UCustomizableObjectInstance> WeakLive(Live);
				if (bWait)
				{
					AwaitJob(S2.lua_state(), TEXT("update()"), Timeout, [WeakLive, bHighPriority, bAllowAutoCompile](FString& StartError) -> int32
					{
						UCustomizableObjectInstance* LiveInstance = WeakLive.Get();
						if (!LiveInstance)
						{
							StartError = TEXT("the instance is no longer alive");
							return 0;
						}
						return NSAIMutableJobs::StartUpdate(LiveInstance, bHighPriority, bAllowAutoCompile, StartError);
					});
					return sol::lua_nil; // AwaitAsync long-jumps through lua_yield.
				}
				const int32 JobId = NSAIMutableJobs::StartUpdate(Live, bHighPriority, bAllowAutoCompile, Error);
				if (JobId <= 0)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] update() -> %s"), *Error));
					return sol::lua_nil;
				}
				FJobSnapshot Job;
				NSAIMutableJobs::GetSnapshot(JobId, Job);
				Session.Log(FString::Printf(TEXT("[OK] update() -> job %d (update, %s)"), Job.Id, *Job.Status));
				return JobToTable(L2, Job);
			});

			Handle.set_function("skeletal_mesh", [Resolve, &Session](sol::table /*self*/, sol::optional<std::string> ComponentOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("skeletal_mesh()"));
				if (!Live) return sol::lua_nil;
				const TArray<FName> Components = Live->GetComponentNames();
				FName Component;
				if (ComponentOpt.has_value() && !ComponentOpt.value().empty())
				{
					Component = FName(*NeoLuaStr::ToFString(ComponentOpt.value()));
				}
				else if (Components.Num() > 0)
				{
					Component = Components[0];
				}
				else
				{
					Session.Log(TEXT("[WARN] skeletal_mesh() -> no generated components; run update() first"));
					return sol::lua_nil;
				}
				const USkeletalMesh* Mesh = Live->GetSkeletalMeshComponentSkeletalMesh(Component);
				if (!Mesh)
				{
					Session.Log(FString::Printf(TEXT("[WARN] skeletal_mesh(\"%s\") -> no generated mesh for that component (components: %d)"), *Component.ToString(), Components.Num()));
					return sol::lua_nil;
				}
				Session.Log(FString::Printf(TEXT("[OK] skeletal_mesh(\"%s\") -> %s"), *Component.ToString(), *Mesh->GetPathName()));
				return SkeletalMeshInfo(L2, Mesh, Component);
			});

			Handle.set_function("bake", [Resolve, &Session](sol::table /*self*/, sol::optional<sol::table> OptsOpt, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("bake()"));
				if (!Live) return sol::lua_nil;
				NSAIMutableJobs::FBakeOptions Options;
				bool bWait = false;
				double Timeout = 900.0;
				FString Error;
				if (!OptsOpt.has_value())
				{
					Session.Log(TEXT("[FAIL] bake() -> opts table with output_path is required (e.g. bake({output_path='/Game/Baked/Hero'}))"));
					return sol::lua_nil;
				}
				static const TSet<FString> Allowed = {
					TEXT("output_path"), TEXT("base_name"), TEXT("export_all_resources"), TEXT("constant_material_instances"),
					TEXT("replace_restricted_characters"), TEXT("prefixes"), TEXT("wait"), TEXT("timeout") };
				if (!RejectUnknownKeys(OptsOpt.value(), Allowed, Error)
					|| !ReadString(OptsOpt.value(), "output_path", Options.OutputPath, Error)
					|| !ReadString(OptsOpt.value(), "base_name", Options.BaseName, Error)
					|| !ReadBool(OptsOpt.value(), "export_all_resources", Options.bExportAllResources, Error)
					|| !ReadBool(OptsOpt.value(), "constant_material_instances", Options.bConstantMaterialInstances, Error)
					|| !ReadBool(OptsOpt.value(), "replace_restricted_characters", Options.bReplaceRestrictedCharacters, Error)
					|| !ReadBool(OptsOpt.value(), "wait", bWait, Error)
					|| !ReadNumber(OptsOpt.value(), "timeout", Timeout, Error))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] bake() -> %s"), *Error));
					return sol::lua_nil;
				}
#if UE_VERSION_OLDER_THAN(5, 8, 0)
				if (OptsOpt.value()["replace_restricted_characters"].valid())
				{
					Session.Log(TEXT("[FAIL] bake() -> 'replace_restricted_characters' requires UE 5.8 (FBakingConfiguration has no such option on this engine)"));
					return sol::lua_nil;
				}
#endif
				if (Options.OutputPath.IsEmpty())
				{
					Session.Log(TEXT("[FAIL] bake() -> output_path is required (e.g. '/Game/Baked/Hero')"));
					return sol::lua_nil;
				}
				Options.OutputPath = NeoLuaAsset::NormalizePath(Options.OutputPath);
				FText Reason;
				if (!FPackageName::IsValidLongPackageName(Options.OutputPath, false, &Reason))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] bake() -> output_path '%s' is not a valid package folder: %s"), *Options.OutputPath, *Reason.ToString()));
					return sol::lua_nil;
				}
				if (Timeout <= 0.0)
				{
					Session.Log(TEXT("[FAIL] bake() -> 'timeout' must be > 0 seconds"));
					return sol::lua_nil;
				}
				sol::object PrefixesObj = OptsOpt.value()["prefixes"];
				if (PrefixesObj.valid() && !PrefixesObj.is<sol::lua_nil_t>())
				{
					if (!PrefixesObj.is<sol::table>())
					{
						Session.Log(TEXT("[FAIL] bake() -> 'prefixes' must be a table keyed by FBakingConfiguration prefix name"));
						return sol::lua_nil;
					}
					static const TSet<FString> PrefixKeys = {
						TEXT("SkeletalMeshAssetPrefix"), TEXT("SkeletonAssetPrefix"), TEXT("PhysicsAssetPrefix"), TEXT("TextureAssetPrefix"),
						TEXT("MaterialAssetPrefix"), TEXT("MaterialInstanceAssetPrefix"), TEXT("MaterialDynamicInstanceAssetPrefix"),
						TEXT("MaterialConstantInstanceAssetPrefix") };
					sol::table Prefixes = PrefixesObj.as<sol::table>();
					if (!RejectUnknownKeys(Prefixes, PrefixKeys, Error))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] bake() -> prefixes: %s"), *Error));
						return sol::lua_nil;
					}
					for (const auto& Pair : Prefixes)
					{
						if (!Pair.second.is<std::string>())
						{
							Session.Log(FString::Printf(TEXT("[FAIL] bake() -> prefix '%s' must be a string"), *NeoLuaStr::ToFString(Pair.first.as<std::string>())));
							return sol::lua_nil;
						}
						Options.Prefixes.Add(NeoLuaStr::ToFString(Pair.first.as<std::string>()), NeoLuaStr::ToFString(Pair.second.as<std::string>()));
					}
				}
				if (!Live->GetCustomizableObject())
				{
					Session.Log(TEXT("[FAIL] bake() -> the instance has no Customizable Object"));
					return sol::lua_nil;
				}
				if (NSAIMutableJobs::IsBakeInFlight())
				{
					Session.Log(TEXT("[FAIL] bake() -> another bake job is still running; the engine bakes one instance at a time"));
					return sol::lua_nil;
				}
				Session.Log(FString::Printf(TEXT("[WARN] bake() -> baked packages are saved to disk under %s and are not undoable"), *Options.OutputPath));
				const TWeakObjectPtr<UCustomizableObjectInstance> WeakLive(Live);
				if (bWait)
				{
					AwaitJob(S2.lua_state(), TEXT("bake()"), Timeout, [WeakLive, Options](FString& StartError) -> int32
					{
						UCustomizableObjectInstance* LiveInstance = WeakLive.Get();
						if (!LiveInstance)
						{
							StartError = TEXT("the instance is no longer alive");
							return 0;
						}
						return NSAIMutableJobs::StartBake(LiveInstance, Options, StartError);
					});
					return sol::lua_nil; // AwaitAsync long-jumps through lua_yield.
				}
				const int32 JobId = NSAIMutableJobs::StartBake(Live, Options, Error);
				if (JobId <= 0)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] bake() -> %s"), *Error));
					return sol::lua_nil;
				}
				FJobSnapshot Job;
				NSAIMutableJobs::GetSnapshot(JobId, Job);
				Session.Log(FString::Printf(TEXT("[OK] bake() -> job %d (bake, %s) -> %s"), Job.Id, *Job.Status, *Options.OutputPath));
				return JobToTable(L2, Job);
			});

			Handle.set_function("clone", [Resolve, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("clone()"));
				if (!Live) return sol::lua_nil;
				UCustomizableObjectInstance* Clone = Live->Clone();
				if (!Clone)
				{
					Session.Log(TEXT("[FAIL] clone() -> Clone() returned null"));
					return sol::lua_nil;
				}
				sol::object HandleObj = MakeInstanceHandle(L2, Clone, Session);
				if (HandleObj.is<sol::table>())
				{
					Session.Log(FString::Printf(TEXT("[OK] clone() -> instance %d"), NSAIMutableJobs::FindInstanceId(Clone)));
				}
				return HandleObj;
			});

			Handle.set_function("save_as", [Resolve, &Session](sol::table /*self*/, const std::string& Path, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				UCustomizableObjectInstance* Live = Resolve(TEXT("save_as()"));
				if (!Live) return sol::lua_nil;
				const FString PackagePath = NeoLuaAsset::ToPackagePath(NeoLuaStr::ToFString(Path));
				FText Reason;
				if (!FPackageName::IsValidLongPackageName(PackagePath, false, &Reason))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] save_as(\"%s\") -> invalid package path: %s"), *PackagePath, *Reason.ToString()));
					return sol::lua_nil;
				}
				if (FindPackage(nullptr, *PackagePath) || FPackageName::DoesPackageExist(PackagePath))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] save_as(\"%s\") -> a package already exists at that path"), *PackagePath));
					return sol::lua_nil;
				}
				const FString AssetName = FPackageName::GetLongPackageAssetName(PackagePath);
				// Keep the half-constructed asset out of the segment's undo record.
				const bool bSuspendSerialization = GEditor && GEditor->Trans && GEditor->IsTransactionActive();
				if (bSuspendSerialization)
				{
					GEditor->Trans->DisableObjectSerialization();
				}
				UPackage* Package = CreatePackage(*PackagePath);
				UCustomizableObjectInstance* Persisted = nullptr;
				if (Package)
				{
					Package->FullyLoad();
					Persisted = Live->CloneStatic(Package);
					if (Persisted)
					{
						Persisted->Rename(*AssetName, Package, REN_DontCreateRedirectors | REN_NonTransactional);
						Persisted->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
						Persisted->ClearFlags(RF_Transient);
					}
				}
				if (bSuspendSerialization)
				{
					GEditor->Trans->EnableObjectSerialization();
				}
				if (!Package)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] save_as(\"%s\") -> CreatePackage failed"), *PackagePath));
					return sol::lua_nil;
				}
				if (!Persisted)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] save_as(\"%s\") -> CloneStatic returned null"), *PackagePath));
					return sol::lua_nil;
				}
				FAssetRegistryModule::AssetCreated(Persisted);
				Package->MarkPackageDirty();
				Session.CreatedAssetsThisSegment.AddUnique(Persisted->GetPathName());
				Session.Log(FString::Printf(TEXT("[OK] save_as(\"%s\") -> %s (unsaved; call save() on the handle or save_asset)"), *PackagePath, *Persisted->GetPathName()));
				return MakeInstanceHandle(L2, Persisted, Session);
			});

			Handle.set_function("release", [RegistryId, &Session](sol::table /*self*/, sol::this_state S2) -> sol::object
			{
				sol::state_view L2(S2);
				const bool bOk = RegistryId > 0 && NSAIMutableJobs::ReleaseInstance(RegistryId);
				Session.Log(bOk
					? FString::Printf(TEXT("[OK] release() -> instance %d unrooted"), RegistryId)
					: FString(TEXT("[WARN] release() -> this handle is not a rooted transient instance")));
				return sol::make_object(L2, bOk);
			});
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_NSAI_MUTABLE_INTEGRATION
