#ifndef WITH_NSAI_SVGIMPORTER_INTEGRATION
#define WITH_NSAI_SVGIMPORTER_INTEGRATION 0
#endif
#if WITH_NSAI_SVGIMPORTER_INTEGRATION
#include "Modules/ModuleManager.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "Lua/LuaActorResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyHelper.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorFramework/AssetImportData.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Components/DynamicMeshComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modifiers/ActorModifierCoreStack.h"
#include "ProceduralMeshes/JoinedSVGDynamicMeshComponent.h"
#include "ProceduralMeshes/SVGDynamicMeshComponent.h"
#include "Subsystems/ActorModifierCoreSubsystem.h"
#include "SVGActor.h"
#include "SVGBakedActor.h"
#include "SVGData.h"
#include "SVGDynamicMeshesContainerActor.h"
#include "SVGEngineSubsystem.h"
#include "SVGImporterUtils.h"
#include "SVGShapesParentActor.h"
#include "UDynamicMesh.h"
#include "UObject/UnrealType.h"

#include <sol/sol.hpp>

namespace
{
	const TCHAR* SVGImporterExtensionId = TEXT("neostack.svg_importer");

	FNeoStackExtensionDescriptor BuildSVGImporterDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = SVGImporterExtensionId;
		Descriptor.DisplayName = TEXT("SVG Importer");
		Descriptor.ModuleName = TEXT("NSAI_SVGImporter_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("motion-design");
		Descriptor.Description = TEXT("Author SVG Importer editor workflows from Lua.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("motion-design"), TEXT("svg") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	AActor* ResolveActor(UWorld* World, const FString& ActorId)
	{
		if (!World || ActorId.IsEmpty())
		{
			return nullptr;
		}

		if (AActor* Actor = NeoLuaActor::FindByNameOrLabel(World, ActorId))
		{
			return Actor;
		}
		return FindObject<AActor>(nullptr, *ActorId);
	}

	ASVGActor* ResolveSVGActor(const FString& ActorId)
	{
		return Cast<ASVGActor>(ResolveActor(GetEditorWorld(), ActorId));
	}

	ASVGShapesParentActor* ResolveShapesParentActor(const FString& ActorId)
	{
		return Cast<ASVGShapesParentActor>(ResolveActor(GetEditorWorld(), ActorId));
	}

	AActor* ResolveJoinedActor(const FString& ActorId)
	{
		AActor* Actor = ResolveActor(GetEditorWorld(), ActorId);
		return Actor && Actor->GetClass()->GetName() == TEXT("SVGJoinedShapesActor") ? Actor : nullptr;
	}

	USVGData* ResolveSVGData(const FString& AssetPath)
	{
		if (AssetPath.IsEmpty())
		{
			return nullptr;
		}
		return LoadObject<USVGData>(nullptr, *AssetPath);
	}

	int32 CountComponentsByClassName(const AActor* Actor, const TCHAR* ClassName)
	{
		if (!Actor)
		{
			return 0;
		}

		int32 Count = 0;
		TArray<UActorComponent*> Components;
		Actor->GetComponents(Components);
		for (const UActorComponent* Component : Components)
		{
			if (Component && Component->GetClass()->GetName() == ClassName)
			{
				++Count;
			}
		}
		return Count;
	}

	TSet<FString> SnapshotActorPaths(UWorld* World)
	{
		TSet<FString> Paths;
		if (!World)
		{
			return Paths;
		}

		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (AActor* Actor = *It)
			{
				Paths.Add(Actor->GetPathName());
			}
		}
		return Paths;
	}

	AActor* FindNewJoinedActor(UWorld* World, const TSet<FString>& BeforePaths)
	{
		if (!World)
		{
			return nullptr;
		}

		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* Actor = *It;
			if (Actor
				&& Actor->GetClass()->GetName() == TEXT("SVGJoinedShapesActor")
				&& !BeforePaths.Contains(Actor->GetPathName()))
			{
				return Actor;
			}
		}
		return nullptr;
	}

	bool SetReflectedProperty(UObject* Object, const TCHAR* PropertyName, const FString& Value, FLuaSessionData& Session, const TCHAR* Context)
	{
		if (!Object)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> object not found"), Context));
			return false;
		}

		FProperty* Property = Object->GetClass()->FindPropertyByName(PropertyName);
		if (!Property)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> property '%s' not found on %s"), Context, PropertyName, *Object->GetClass()->GetName()));
			return false;
		}

		Object->Modify();
		Object->PreEditChange(Property);
		NeoLuaProperty::FPropertyValueInput Input;
		Input.StringValue = Value;
		Input.bIsString = true;
		FString Error;
		if (!NeoLuaProperty::SetPropertyValue(Property, Property->ContainerPtrToValuePtr<void>(Object), Object, Input, Error))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> failed to set '%s': %s"), Context, PropertyName, *Error));
			return false;
		}
		FPropertyChangedEvent ChangeEvent(Property);
		Object->PostEditChangeProperty(ChangeEvent);
		return true;
	}

	sol::table BuildDynamicMeshInfo(sol::state_view Lua, UDynamicMeshComponent* Component)
	{
		sol::table Row = Lua.create_table();
		Row["name"] = TCHAR_TO_UTF8(*GetNameSafe(Component));
		Row["class"] = Component ? TCHAR_TO_UTF8(*Component->GetClass()->GetName()) : "";
		Row["triangle_count"] = Component && Component->GetDynamicMesh()
			? Component->GetDynamicMesh()->GetTriangleCount()
			: 0;

		if (USVGDynamicMeshComponent* SVGMesh = Cast<USVGDynamicMeshComponent>(Component))
		{
			Row["shape_type"] = TCHAR_TO_UTF8(*SVGMesh->GetShapeType().ToString());
			Row["extrude_depth"] = SVGMesh->GetExtrudeDepth();
			Row["extrude"] = SVGMesh->Extrude;
			Row["bevel"] = SVGMesh->Bevel;
			Row["color"] = TCHAR_TO_UTF8(*SVGMesh->Color.ToString());
		}
		return Row;
	}

	sol::table BuildSVGActorInfo(sol::state_view Lua, ASVGActor* Actor)
	{
		sol::table Info = Lua.create_table();
		Info["exists"] = Actor != nullptr;
		if (!Actor)
		{
			return Info;
		}

		Info["label"] = TCHAR_TO_UTF8(*Actor->GetActorNameOrLabel());
		Info["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
		Info["scale"] = Actor->GetScale();
		Info["shapes_offset"] = Actor->GetShapesOffset();
		Info["fills_extrude"] = Actor->GetFillsExtrude();
		Info["strokes_extrude"] = Actor->GetStrokesExtrude();
		Info["bevel_distance"] = Actor->GetBevelDistance();
		Info["strokes_width"] = Actor->GetStrokesWidth();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		// ASVGActor::GetVisible (and the bVisible property behind it) arrived in 5.6.
		Info["visible"] = Actor->GetVisible();
#else
		Info["visible"] = !Actor->IsHidden();
#endif
		Info["fill_count"] = CountComponentsByClassName(Actor, TEXT("SVGFillComponent"));
		Info["stroke_count"] = CountComponentsByClassName(Actor, TEXT("SVGStrokeComponent"));

		TArray<UDynamicMeshComponent*> Meshes = Actor->GetSVGDynamicMeshes();
		Info["dynamic_mesh_count"] = Meshes.Num();
		sol::table MeshRows = Lua.create_table();
		int32 RowIndex = 1;
		for (UDynamicMeshComponent* Mesh : Meshes)
		{
			MeshRows[RowIndex++] = BuildDynamicMeshInfo(Lua, Mesh);
		}
		Info["dynamic_meshes"] = MeshRows;
		return Info;
	}

	sol::table BuildSVGDataInfo(sol::state_view Lua, USVGData* SVGData)
	{
		sol::table Info = Lua.create_table();
		Info["exists"] = SVGData != nullptr;
		if (!SVGData)
		{
			return Info;
		}

		Info["path"] = TCHAR_TO_UTF8(*SVGData->GetPathName());
		Info["class"] = TCHAR_TO_UTF8(*SVGData->GetClass()->GetName());
		Info["source_file_path"] = TCHAR_TO_UTF8(*UAssetImportData::ResolveImportFilename(SVGData->SourceFilePath, SVGData->GetOutermost()));
		Info["svg_file_content"] = TCHAR_TO_UTF8(*SVGData->SVGFileContent);
		Info["shape_count"] = SVGData->Shapes.Num();
		Info["has_texture"] = SVGData->SVGTexture != nullptr;
		Info["override_quality_enabled"] = SVGData->bEnableOverrideQuality;
		Info["override_quality"] = TCHAR_TO_UTF8(*StaticEnum<ESVGSplineConversionQuality>()->GetNameStringByValue(static_cast<int64>(SVGData->OverrideQuality)));
		return Info;
	}

	sol::table BuildShapesParentInfo(sol::state_view Lua, ASVGShapesParentActor* Parent)
	{
		sol::table Info = Lua.create_table();
		Info["exists"] = Parent != nullptr;
		if (!Parent)
		{
			return Info;
		}

		Info["label"] = TCHAR_TO_UTF8(*Parent->GetActorNameOrLabel());
		Info["class"] = TCHAR_TO_UTF8(*Parent->GetClass()->GetName());

		TMap<TObjectPtr<AActor>, TObjectPtr<USVGDynamicMeshComponent>> Shapes;
		Parent->GetShapes(Shapes);
		Info["shape_count"] = Shapes.Num();

		sol::table ShapeRows = Lua.create_table();
		int32 RowIndex = 1;
		for (const TPair<TObjectPtr<AActor>, TObjectPtr<USVGDynamicMeshComponent>>& Shape : Shapes)
		{
			sol::table Row = Lua.create_table();
			AActor* ShapeActor = Shape.Key.Get();
			USVGDynamicMeshComponent* ShapeComponent = Shape.Value.Get();
			Row["actor"] = ShapeActor ? TCHAR_TO_UTF8(*ShapeActor->GetActorNameOrLabel()) : "";
			Row["actor_class"] = ShapeActor ? TCHAR_TO_UTF8(*ShapeActor->GetClass()->GetName()) : "";
			Row["component"] = BuildDynamicMeshInfo(Lua, ShapeComponent);
			ShapeRows[RowIndex++] = Row;
		}
		Info["shapes"] = ShapeRows;

		TArray<UDynamicMeshComponent*> Meshes = Parent->GetSVGDynamicMeshes();
		Info["dynamic_mesh_count"] = Meshes.Num();
		return Info;
	}

	USVGDynamicMeshComponent* FindShapeComponentByIndex(ASVGShapesParentActor* Parent, int32 OneBasedIndex, AActor** OutShapeActor = nullptr)
	{
		if (OutShapeActor)
		{
			*OutShapeActor = nullptr;
		}
		if (!Parent || OneBasedIndex < 1)
		{
			return nullptr;
		}

		TMap<TObjectPtr<AActor>, TObjectPtr<USVGDynamicMeshComponent>> Shapes;
		Parent->GetShapes(Shapes);
		int32 RowIndex = 1;
		for (const TPair<TObjectPtr<AActor>, TObjectPtr<USVGDynamicMeshComponent>>& Shape : Shapes)
		{
			if (RowIndex == OneBasedIndex)
			{
				if (OutShapeActor)
				{
					*OutShapeActor = Shape.Key.Get();
				}
				return Shape.Value.Get();
			}
			++RowIndex;
		}
		return nullptr;
	}

	sol::table RefreshShapeMeshAndNotify(sol::state_view Lua, ASVGShapesParentActor* Parent, int32 OneBasedIndex, const sol::optional<sol::table>& Options, FLuaSessionData& Session)
	{
		sol::table Result = Lua.create_table();
		Result["exists"] = false;

		AActor* ShapeActor = nullptr;
		USVGDynamicMeshComponent* ShapeComponent = FindShapeComponentByIndex(Parent, OneBasedIndex, &ShapeActor);
		if (!ShapeActor || !ShapeComponent)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] svg_parent:refresh_shape_mesh(%d) -> shape not found"), OneBasedIndex));
			return Result;
		}

		if (Options.has_value())
		{
			sol::table Params = Options.value();
			sol::object ExtrudeValue = Params["extrude"];
			if (ExtrudeValue.is<double>() || ExtrudeValue.is<int>())
			{
				const FString Value = FString::Printf(TEXT("%0.6f"), static_cast<float>(ExtrudeValue.as<double>()));
				SetReflectedProperty(ShapeComponent, TEXT("Extrude"), Value, Session, TEXT("svg_parent:refresh_shape_mesh"));
			}

			sol::object ColorValue = Params["color"];
			if (ColorValue.is<std::string>())
			{
				SetReflectedProperty(ShapeComponent, TEXT("Color"), UTF8_TO_TCHAR(ColorValue.as<std::string>().c_str()), Session, TEXT("svg_parent:refresh_shape_mesh"));
			}
		}

		ShapeComponent->Modify();
		static_cast<UObject*>(ShapeComponent)->PostEditImport();
		ShapeComponent->ReregisterComponent();
		const bool bShapeUpdateDelegateBound = USVGEngineSubsystem::OnSVGShapesUpdated().IsBound();
		bool bStackDirtyAfterShapeUpdate = false;
		UActorModifierCoreStack* ModifierStack = nullptr;
		if (const UActorModifierCoreSubsystem* ModifierSubsystem = UActorModifierCoreSubsystem::Get())
		{
			ModifierStack = ModifierSubsystem->GetActorModifierStack(ShapeActor);
		}
		if (bShapeUpdateDelegateBound && ModifierStack)
		{
			ModifierStack->ProcessLockFunction([ModifierStack, ShapeActor, &bStackDirtyAfterShapeUpdate]()
			{
				USVGEngineSubsystem::OnSVGShapesUpdated().Execute(ShapeActor);
				bStackDirtyAfterShapeUpdate = ModifierStack->IsModifierDirty();
			});
		}

		Result["exists"] = true;
		Result["shape_update_delegate_bound"] = bShapeUpdateDelegateBound;
		Result["actor"] = TCHAR_TO_UTF8(*ShapeActor->GetActorNameOrLabel());
		Result["actor_class"] = TCHAR_TO_UTF8(*ShapeActor->GetClass()->GetName());
		Result["component"] = BuildDynamicMeshInfo(Lua, ShapeComponent);
		Result["stack_dirty_after_shape_update"] = bStackDirtyAfterShapeUpdate;
		return Result;
	}

	sol::table BuildJoinedActorInfo(sol::state_view Lua, AActor* Actor)
	{
		sol::table Info = Lua.create_table();
		Info["exists"] = Actor != nullptr;
		if (!Actor)
		{
			return Info;
		}

		Info["label"] = TCHAR_TO_UTF8(*Actor->GetActorNameOrLabel());
		Info["class"] = TCHAR_TO_UTF8(*Actor->GetClass()->GetName());
		Info["location"] = Actor->GetActorLocation();

		UJoinedSVGDynamicMeshComponent* JoinedComponent = Actor->FindComponentByClass<UJoinedSVGDynamicMeshComponent>();
		Info["has_joined_component"] = JoinedComponent != nullptr;
		if (!JoinedComponent)
		{
			return Info;
		}

		Info["component"] = BuildDynamicMeshInfo(Lua, JoinedComponent);
		Info["triangle_count"] = JoinedComponent->GetDynamicMesh() ? JoinedComponent->GetDynamicMesh()->GetTriangleCount() : 0;
		Info["material_count"] = JoinedComponent->GetNumMaterials();
		Info["svg_is_unlit"] = JoinedComponent->IsSVGUnlit();
		Info["main_color"] = TCHAR_TO_UTF8(*JoinedComponent->GetMainColor().ToString());

		if (FProperty* ColoringProperty = JoinedComponent->GetClass()->FindPropertyByName(TEXT("Coloring")))
		{
			FString ColoringValue;
			ColoringProperty->ExportTextItem_InContainer(ColoringValue, JoinedComponent, nullptr, nullptr, PPF_None);
			Info["coloring"] = TCHAR_TO_UTF8(*ColoringValue);
		}

		if (FSetProperty* ShapeSetProperty = CastField<FSetProperty>(JoinedComponent->GetClass()->FindPropertyByName(TEXT("ShapeParametersList"))))
		{
			void* SetMemory = ShapeSetProperty->ContainerPtrToValuePtr<void>(JoinedComponent);
			FScriptSetHelper SetHelper(ShapeSetProperty, SetMemory);
			int32 ValidCount = 0;
			sol::table ShapeRows = Lua.create_table();
			for (int32 Index = 0; Index < SetHelper.GetMaxIndex(); ++Index)
			{
				if (!SetHelper.IsValidIndex(Index))
				{
					continue;
				}

				++ValidCount;
				void* ElementMemory = SetHelper.GetElementPtr(Index);
				sol::table Row = Lua.create_table();
				if (FStructProperty* StructProperty = CastField<FStructProperty>(ShapeSetProperty->ElementProp))
				{
					for (TFieldIterator<FProperty> FieldIt(StructProperty->Struct); FieldIt; ++FieldIt)
					{
						FProperty* Field = *FieldIt;
						FString Value;
						Field->ExportTextItem_Direct(Value, Field->ContainerPtrToValuePtr<void>(ElementMemory), nullptr, nullptr, PPF_None);
						Row[TCHAR_TO_UTF8(*Field->GetName())] = TCHAR_TO_UTF8(*Value);
					}
				}
				ShapeRows[ValidCount] = Row;
			}
			Info["shape_parameter_count"] = ValidCount;
			Info["shape_parameters"] = ShapeRows;
		}
		return Info;
	}

	bool InvokeSVGEditorAction(ASVGActor* Actor, const FName FunctionName, FLuaSessionData& Session)
	{
		if (!Actor)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:%s -> actor not found"), *FunctionName.ToString()));
			return false;
		}

		UFunction* Function = Actor->FindFunction(FunctionName);
		if (!Function)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:%s -> UFunction not found"), *FunctionName.ToString()));
			return false;
		}

		Actor->ProcessEvent(Function, nullptr);
		return true;
	}

	bool GetAvailableBakeFolderPath(const FString& BaseAssetPath, FString& OutFolderPath)
	{
		if (BaseAssetPath.IsEmpty())
		{
			return false;
		}

		IPlatformFile& FileManager = FPlatformFileManager::Get().GetPlatformFile();
		FString CandidatePath = BaseAssetPath;
		FString CandidateDirectory = FPackageName::LongPackageNameToFilename(CandidatePath);
		if (FileManager.DirectoryExists(*CandidateDirectory))
		{
			constexpr int32 MaxTries = 100;
			for (int32 Count = 1; Count <= MaxTries; ++Count)
			{
				CandidatePath = BaseAssetPath + TEXT("_") + FString::FromInt(Count);
				CandidateDirectory = FPackageName::LongPackageNameToFilename(CandidatePath);
				if (!FileManager.DirectoryExists(*CandidateDirectory))
				{
					break;
				}
			}

			if (FileManager.DirectoryExists(*CandidateDirectory))
			{
				return false;
			}
		}

		OutFolderPath = CandidatePath + TEXT("/");
		return true;
	}

	sol::table BuildBakeResult(sol::state_view Lua, const FString& FolderPath, const FString& BlueprintPackagePath)
	{
		sol::table Result = Lua.create_table();
		Result["folder"] = TCHAR_TO_UTF8(*FolderPath);
		Result["blueprint_path"] = TCHAR_TO_UTF8(*BlueprintPackagePath);
		Result["blueprint_exists"] = false;
		Result["baked_actor_parent"] = false;
		Result["bake_element_count"] = 0;
		Result["static_mesh_count"] = 0;

		const FString BlueprintObjectPath = BlueprintPackagePath + TEXT(".") + FPackageName::GetLongPackageAssetName(BlueprintPackagePath);
		if (UBlueprint* Blueprint = LoadObject<UBlueprint>(nullptr, *BlueprintObjectPath))
		{
			Result["blueprint_exists"] = true;
			Result["blueprint_class"] = Blueprint->GeneratedClass ? TCHAR_TO_UTF8(*Blueprint->GeneratedClass->GetName()) : "";
			Result["baked_actor_parent"] = Blueprint->GeneratedClass && Blueprint->GeneratedClass->IsChildOf(ASVGBakedActor::StaticClass());

			if (Blueprint->GeneratedClass)
			{
				if (const ASVGBakedActor* CDO = Cast<ASVGBakedActor>(Blueprint->GeneratedClass->GetDefaultObject()))
				{
					Result["bake_element_count"] = CDO->SVGBakeElements.Num();
					sol::table Elements = Lua.create_table();
					int32 ElementIndex = 1;
					for (const FSVGBakeElement& Element : CDO->SVGBakeElements)
					{
						sol::table Row = Lua.create_table();
						Row["name"] = TCHAR_TO_UTF8(*Element.Name);
						Row["mesh_path"] = Element.Mesh ? TCHAR_TO_UTF8(*Element.Mesh->GetPathName()) : "";
						Row["has_mesh"] = Element.Mesh != nullptr;
						Elements[ElementIndex++] = Row;
					}
					Result["bake_elements"] = Elements;
				}
			}
		}

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"));
		AssetRegistryModule.Get().ScanPathsSynchronous({ FolderPath }, true);

		FARFilter Filter;
		Filter.PackagePaths.Add(*FolderPath);
		Filter.bRecursivePaths = true;
		Filter.ClassPaths.Add(UStaticMesh::StaticClass()->GetClassPathName());

		TArray<FAssetData> MeshAssets;
		AssetRegistryModule.Get().GetAssets(Filter, MeshAssets);
		Result["static_mesh_count"] = MeshAssets.Num();

		sol::table MeshRows = Lua.create_table();
		int32 MeshIndex = 1;
		for (const FAssetData& MeshAsset : MeshAssets)
		{
			sol::table Row = Lua.create_table();
			Row["name"] = TCHAR_TO_UTF8(*MeshAsset.AssetName.ToString());
			Row["path"] = TCHAR_TO_UTF8(*MeshAsset.GetObjectPathString());
			MeshRows[MeshIndex++] = Row;
		}
		Result["static_meshes"] = MeshRows;
		return Result;
	}

	void BindSVGImporterLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("svg_importer_data",
			[&Session](const std::string& AssetPath, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString AssetPathString = UTF8_TO_TCHAR(AssetPath.c_str());
				if (!ResolveSVGData(AssetPathString))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_data(\"%s\") -> SVGData asset not found"), *AssetPathString));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Handle = LuaView.create_table();
				Handle["path"] = AssetPath;
				Handle["info"] = [AssetPathString](sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					return BuildSVGDataInfo(InnerLua, ResolveSVGData(AssetPathString));
				};
				Handle["set_source_file"] = [&Session, AssetPathString](sol::table, const std::string& SourcePath, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					USVGData* SVGData = ResolveSVGData(AssetPathString);
					if (!SVGData)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:set_source_file(\"%s\") -> SVGData asset not found"), *AssetPathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					const FString SourcePathString = UTF8_TO_TCHAR(SourcePath.c_str());
					if (!FPaths::GetExtension(SourcePathString).Equals(TEXT("svg"), ESearchCase::IgnoreCase))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:set_source_file(\"%s\") -> source must be an .svg file"), *SourcePathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					if (!FPlatformFileManager::Get().GetPlatformFile().FileExists(*SourcePathString))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:set_source_file(\"%s\") -> file not found"), *SourcePathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					SVGData->Modify();
					SVGData->SourceFilePath = UAssetImportData::SanitizeImportFilename(SourcePathString, SVGData->GetOutermost());
					SVGData->MarkPackageDirty();
					return sol::make_object(InnerLua, BuildSVGDataInfo(InnerLua, SVGData));
				};
				Handle["reimport"] = [&Session, AssetPathString](sol::table, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					USVGData* SVGData = ResolveSVGData(AssetPathString);
					if (!SVGData)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:reimport(\"%s\") -> SVGData asset not found"), *AssetPathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					const FString SourceFilePath = UAssetImportData::ResolveImportFilename(SVGData->SourceFilePath, SVGData->GetOutermost());
					if (!FPaths::GetExtension(SourceFilePath).Equals(TEXT("svg"), ESearchCase::IgnoreCase)
						|| !FPlatformFileManager::Get().GetPlatformFile().FileExists(*SourceFilePath))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:reimport(\"%s\") -> valid source SVG file not found"), *AssetPathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					const FString PreviousContent = SVGData->SVGFileContent;
					const TArray<FSVGShape> PreviousShapes = SVGData->Shapes;
					UTexture2D* PreviousTexture = SVGData->SVGTexture;
					SVGData->Reset();
					SVGData->Reimport();
					if (SVGData->SVGFileContent.IsEmpty())
					{
						SVGData->SVGFileContent = PreviousContent;
						SVGData->Shapes = PreviousShapes;
						SVGData->SVGTexture = PreviousTexture;
						Session.Log(FString::Printf(TEXT("[FAIL] svg_data:reimport(\"%s\") -> reimport did not refresh SVG content"), *AssetPathString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, BuildSVGDataInfo(InnerLua, SVGData));
				};

				Session.Log(FString::Printf(TEXT("[OK] svg_importer_data(\"%s\")"), *AssetPathString));
				return sol::make_object(LuaView, Handle);
			});

		Lua.set_function("svg_importer_actor",
			[&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString ActorIdString = UTF8_TO_TCHAR(ActorId.c_str());
				if (!ResolveSVGActor(ActorIdString))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor(\"%s\") -> SVG actor not found"), *ActorIdString));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Handle = LuaView.create_table();
				Handle["label"] = ActorId;
				Handle["info"] = [ActorIdString](sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					return BuildSVGActorInfo(InnerLua, ResolveSVGActor(ActorIdString));
				};
				Handle["reset_geometry"] = [&Session, ActorIdString](sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					ASVGActor* Actor = ResolveSVGActor(ActorIdString);
					if (!InvokeSVGEditorAction(Actor, TEXT("ResetGeometry"), Session))
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, BuildSVGActorInfo(InnerLua, Actor));
				};
				Handle["split"] = [&Session, ActorIdString](sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					ASVGActor* Actor = ResolveSVGActor(ActorIdString);
					const FString ExpectedParentLabel = Actor ? Actor->GetActorNameOrLabel() + TEXT("_Split") : ActorIdString + TEXT("_Split");
					if (!InvokeSVGEditorAction(Actor, TEXT("Split"), Session))
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					ASVGShapesParentActor* Parent = ResolveShapesParentActor(ExpectedParentLabel);
					sol::table Result = BuildShapesParentInfo(InnerLua, Parent);
					Result["source_exists"] = ResolveSVGActor(ActorIdString) != nullptr;
					return sol::make_object(InnerLua, Result);
				};
				Handle["consolidate"] = [&Session, ActorIdString](sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UWorld* World = GetEditorWorld();
					const TSet<FString> BeforePaths = SnapshotActorPaths(World);
					ASVGActor* Actor = ResolveSVGActor(ActorIdString);
					if (!Actor)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:consolidate(\"%s\") -> actor not found"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					if (!FSVGImporterUtils::ConsolidateSVGActor(Actor))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:consolidate(\"%s\") -> consolidate failed"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					AActor* JoinedActor = FindNewJoinedActor(World, BeforePaths);
					sol::table Result = BuildJoinedActorInfo(InnerLua, JoinedActor);
					Result["source_exists"] = ResolveSVGActor(ActorIdString) != nullptr;
					return sol::make_object(InnerLua, Result);
				};
				Handle["bake_to_blueprint"] = [&Session, ActorIdString](sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					ASVGActor* Actor = ResolveSVGActor(ActorIdString);
					if (!Actor)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:bake_to_blueprint(\"%s\") -> actor not found"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					FString BaseSavePath;
					if (Actor->SVGData)
					{
						BaseSavePath = Actor->SVGData->GetPackage()->GetPathName() + TEXT("_Baked");
					}
					else
					{
						BaseSavePath = TEXT("/Game/Baked_SVGs/") + Actor->GetSVGName() + TEXT("_Baked");
					}

					FString FolderPath;
					if (!GetAvailableBakeFolderPath(BaseSavePath, FolderPath))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_importer_actor:bake_to_blueprint(\"%s\") -> no available bake folder"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					const FString BakedName = Actor->GetSVGName() + TEXT("_Baked");
					const FString BlueprintPackagePath = FolderPath + TEXT("BP_") + BakedName;
					if (!InvokeSVGEditorAction(Actor, TEXT("BakeToBlueprint"), Session))
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, BuildBakeResult(InnerLua, FolderPath, BlueprintPackagePath));
				};

				Session.Log(FString::Printf(TEXT("[OK] svg_importer_actor(\"%s\")"), *ActorIdString));
				return sol::make_object(LuaView, Handle);
			});

		Lua.set_function("svg_shapes_parent",
			[&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString ActorIdString = UTF8_TO_TCHAR(ActorId.c_str());
				ASVGShapesParentActor* Parent = ResolveShapesParentActor(ActorIdString);
				if (!Parent)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] svg_shapes_parent(\"%s\") -> parent actor not found"), *ActorIdString));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Handle = LuaView.create_table();
				Handle["label"] = ActorId;
				Handle["info"] = [ActorIdString](sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					return BuildShapesParentInfo(InnerLua, ResolveShapesParentActor(ActorIdString));
				};
				Handle["join"] = [&Session, ActorIdString](sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					UWorld* World = GetEditorWorld();
					const TSet<FString> BeforePaths = SnapshotActorPaths(World);
					ASVGShapesParentActor* Parent = ResolveShapesParentActor(ActorIdString);
					if (!Parent)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_parent:join(\"%s\") -> parent actor not found"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					TArray<ASVGDynamicMeshesContainerActor*> Owners;
					Owners.Add(Parent);
					if (!FSVGImporterUtils::JoinSVGDynamicMeshOwners(Owners))
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_parent:join(\"%s\") -> join failed"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					AActor* JoinedActor = FindNewJoinedActor(World, BeforePaths);
					sol::table Result = BuildJoinedActorInfo(InnerLua, JoinedActor);
					Result["source_exists"] = ResolveShapesParentActor(ActorIdString) != nullptr;
					return sol::make_object(InnerLua, Result);
				};
				Handle["refresh_shape_mesh"] = [&Session, ActorIdString](sol::table, int32 OneBasedIndex, sol::optional<sol::table> Options, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					ASVGShapesParentActor* Parent = ResolveShapesParentActor(ActorIdString);
					if (!Parent)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_parent:refresh_shape_mesh(\"%s\") -> parent actor not found"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					sol::table Result = RefreshShapeMeshAndNotify(InnerLua, Parent, OneBasedIndex, Options, Session);
					if (!Result["exists"].get<bool>())
					{
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, Result);
				};
				Session.Log(FString::Printf(TEXT("[OK] svg_shapes_parent(\"%s\")"), *ActorIdString));
				return sol::make_object(LuaView, Handle);
			});

		Lua.set_function("svg_joined_actor",
			[&Session](const std::string& ActorId, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString ActorIdString = UTF8_TO_TCHAR(ActorId.c_str());
				if (!ResolveJoinedActor(ActorIdString))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] svg_joined_actor(\"%s\") -> joined actor not found"), *ActorIdString));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Handle = LuaView.create_table();
				Handle["label"] = ActorId;
				Handle["info"] = [ActorIdString](sol::this_state InnerState) -> sol::table
				{
					sol::state_view InnerLua(InnerState);
					return BuildJoinedActorInfo(InnerLua, ResolveJoinedActor(ActorIdString));
				};
				Handle["configure"] = [&Session, ActorIdString](sol::table, sol::table Options, sol::this_state InnerState) -> sol::object
				{
					sol::state_view InnerLua(InnerState);
					AActor* Actor = ResolveJoinedActor(ActorIdString);
					UJoinedSVGDynamicMeshComponent* Component = Actor ? Actor->FindComponentByClass<UJoinedSVGDynamicMeshComponent>() : nullptr;
					if (!Component)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_joined_actor:configure(\"%s\") -> joined component not found"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}

					bool bApplied = false;
					sol::object UnlitValue = Options["svg_is_unlit"];
					if (UnlitValue.is<bool>())
					{
						bApplied |= SetReflectedProperty(
							Component,
							TEXT("bSVGIsUnlit"),
							UnlitValue.as<bool>() ? TEXT("True") : TEXT("False"),
							Session,
							TEXT("svg_joined_actor:configure"));
					}

					sol::object ColoringValue = Options["coloring"];
					if (ColoringValue.is<std::string>())
					{
						bApplied |= SetReflectedProperty(Component, TEXT("Coloring"), UTF8_TO_TCHAR(ColoringValue.as<std::string>().c_str()), Session, TEXT("svg_joined_actor:configure"));
					}

					sol::object MainColorValue = Options["main_color"];
					if (MainColorValue.is<std::string>())
					{
						bApplied |= SetReflectedProperty(Component, TEXT("MainColor"), UTF8_TO_TCHAR(MainColorValue.as<std::string>().c_str()), Session, TEXT("svg_joined_actor:configure"));
					}

					if (!bApplied)
					{
						Session.Log(FString::Printf(TEXT("[FAIL] svg_joined_actor:configure(\"%s\") -> no supported options applied"), *ActorIdString));
						return sol::make_object(InnerLua, sol::lua_nil);
					}
					return sol::make_object(InnerLua, BuildJoinedActorInfo(InnerLua, Actor));
				};
				Session.Log(FString::Printf(TEXT("[OK] svg_joined_actor(\"%s\")"), *ActorIdString));
				return sol::make_object(LuaView, Handle);
			});
	}
}

class FNSAI_SVGImporterModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildSVGImporterDescriptor());
		Registrar.RegisterLuaBinding(
			SVGImporterExtensionId,
			TEXT("SVGImporter"),
			{
				{ TEXT("svg_importer_actor(actor)"), TEXT("Open an SVG actor handle by label/name"), TEXT("handle or nil") },
				{ TEXT("svg_actor:info()"), TEXT("Inspect SVG actor properties and generated dynamic mesh component state"), TEXT("{fill_count, stroke_count, dynamic_mesh_count, dynamic_meshes[]} table") },
				{ TEXT("svg_actor:reset_geometry()"), TEXT("Invoke ASVGActor ResetGeometry CallInEditor action"), TEXT("updated actor info or nil") },
				{ TEXT("svg_actor:split()"), TEXT("Invoke ASVGActor Split CallInEditor action and inspect the generated parent actor"), TEXT("parent info table or nil") },
				{ TEXT("svg_actor:consolidate()"), TEXT("Invoke SVG actor consolidation and inspect the joined actor output"), TEXT("joined actor info or nil") },
				{ TEXT("svg_actor:bake_to_blueprint()"), TEXT("Invoke ASVGActor BakeToBlueprint CallInEditor action and inspect generated assets"), TEXT("bake result table or nil") },
				{ TEXT("svg_importer_data(asset_path)"), TEXT("Open an SVGData asset handle for source path, parsed shape, and reimport workflows"), TEXT("handle or nil") },
				{ TEXT("svg_data:info()"), TEXT("Inspect SVGData source path, content, parsed shape count, texture, and override quality state"), TEXT("{source_file_path, svg_file_content, shape_count} table") },
				{ TEXT("svg_data:set_source_file(path)"), TEXT("Set the SVGData reimport source file to an existing .svg path"), TEXT("updated data info or nil") },
				{ TEXT("svg_data:reimport()"), TEXT("Invoke USVGData::Reimport and inspect refreshed asset state"), TEXT("updated data info or nil") },
				{ TEXT("svg_shapes_parent(actor)"), TEXT("Open an SVG split parent actor handle by label/name"), TEXT("handle or nil") },
				{ TEXT("svg_parent:info()"), TEXT("Inspect split parent shape actor/component state"), TEXT("{shape_count, shapes[]} table") },
				{ TEXT("svg_parent:refresh_shape_mesh(index, opts?)"), TEXT("Reload a split shape component mesh and rereregister it so SVG shape-update notifications run"), TEXT("shape row or nil") },
				{ TEXT("svg_parent:join()"), TEXT("Join a split parent actor into an SVGJoinedShapesActor and inspect output"), TEXT("joined actor info or nil") },
				{ TEXT("svg_joined_actor(actor)"), TEXT("Open an SVG joined actor handle by label/name"), TEXT("handle or nil") },
				{ TEXT("svg_joined:info()"), TEXT("Inspect joined dynamic mesh triangle/material/shape-parameter state"), TEXT("{triangle_count, shape_parameter_count} table") },
				{ TEXT("svg_joined:configure(opts)"), TEXT("Configure joined component svg_is_unlit, coloring, or main_color"), TEXT("updated joined actor info or nil") },
			},
			FLuaBindingFunc::CreateStatic(&BindSVGImporterLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(SVGImporterExtensionId);
	}
};

IMPLEMENT_MODULE(FNSAI_SVGImporterModule, NSAI_SVGImporter_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAISVGImporterIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAISVGImporterIntegrationUnavailableModule, NSAI_SVGImporter_Integration)
#endif
