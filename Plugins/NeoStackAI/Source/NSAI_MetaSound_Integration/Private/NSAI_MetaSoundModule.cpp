#ifndef WITH_NSAI_METASOUND_INTEGRATION
#define WITH_NSAI_METASOUND_INTEGRATION 0
#endif
#if WITH_NSAI_METASOUND_INTEGRATION
#include "Modules/ModuleManager.h"
#include "NeoStackAIModule.h"
#include "Blueprint/AssetTypeAliasRegistry.h"
#include "Editor.h"
#include "Extensions/NeoStackExtensionRegistrar.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Lua/LuaBindingRegistry.h"
#include "Metasound.h"
#include "MetasoundBuilderSubsystem.h"
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
#include "DocumentTemplates/MetasoundFrontendPresetTemplate.h"
#endif
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 7)
#include "MetasoundDataTypeGetTraits.h"
#else
#include "MetasoundDataReference.h"
#endif
#include "MetasoundDocumentInterface.h"
#include "MetasoundEditorSubsystem.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundGenerator.h"
#include "MetasoundSource.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Sound/SoundGenerator.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include <sol/sol.hpp>

#include <atomic>

namespace
{
	const TCHAR* MetaSoundExtensionId = TEXT("neostack.metasound");

	TMap<FString, FString> BuildMetaSoundAssetAliases()
	{
		return {
			{ TEXT("metasoundsource"), TEXT("/Script/MetasoundEngine.MetaSoundSource") },
			{ TEXT("metasound_source"), TEXT("/Script/MetasoundEngine.MetaSoundSource") },
			{ TEXT("metasound"), TEXT("/Script/MetasoundEngine.MetaSoundSource") },
			{ TEXT("metasoundpatch"), TEXT("/Script/MetasoundEngine.MetaSoundPatch") },
			{ TEXT("metasound_patch"), TEXT("/Script/MetasoundEngine.MetaSoundPatch") }
		};
	}

	TArray<FString> BuildMetaSoundAssetAliasNames()
	{
		TArray<FString> Names;
		for (const TPair<FString, FString>& Pair : BuildMetaSoundAssetAliases())
		{
			Names.Add(Pair.Key);
		}
		return Names;
	}

	FNeoStackExtensionDescriptor BuildMetaSoundDescriptor()
	{
		FNeoStackExtensionDescriptor Descriptor;
		Descriptor.ExtensionId = MetaSoundExtensionId;
		Descriptor.DisplayName = TEXT("MetaSound");
		Descriptor.ModuleName = TEXT("NSAI_MetaSound_Integration");
		Descriptor.Vendor = TEXT("Betide Studio");
		Descriptor.Version = TEXT("0.1.0");
		Descriptor.Category = TEXT("audio");
		Descriptor.Description = TEXT("Author UE MetaSound source and patch documents.");
		Descriptor.bIsBuiltIn = false;
		Descriptor.Tags = { TEXT("lua"), TEXT("audio"), TEXT("metasound") };
		Descriptor.State = ENeoStackExtensionState::Active;
		return Descriptor;
	}

	bool SplitLongPackagePath(const FString& AssetPath, FString& OutPackagePath, FString& OutAssetName)
	{
		if (!AssetPath.StartsWith(TEXT("/Game/")) && !AssetPath.StartsWith(TEXT("/Engine/")))
		{
			return false;
		}

		int32 SlashIndex = INDEX_NONE;
		if (!AssetPath.FindLastChar(TEXT('/'), SlashIndex) || SlashIndex <= 0 || SlashIndex >= AssetPath.Len() - 1)
		{
			return false;
		}

		OutPackagePath = AssetPath.Left(SlashIndex);
		OutAssetName = AssetPath.Mid(SlashIndex + 1);
		return !OutPackagePath.IsEmpty() && !OutAssetName.IsEmpty();
	}

	bool SplitValidDestinationPath(const FString& AssetPath, FString& OutPackagePath, FString& OutAssetName)
	{
		if (!SplitLongPackagePath(AssetPath, OutPackagePath, OutAssetName))
		{
			return false;
		}

		FText InvalidReason;
		if (!FPackageName::IsValidLongPackageName(AssetPath, true, &InvalidReason))
		{
			return false;
		}

		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *AssetPath, *OutAssetName);
		return FPackageName::IsValidObjectPath(ObjectPath, &InvalidReason);
	}

	FString EnumValueToString(UEnum* Enum, int64 Value)
	{
		if (!Enum)
		{
			return FString::FromInt(Value);
		}
		FString Name = Enum->GetNameStringByValue(Value);
		return Name.IsEmpty() ? FString::FromInt(Value) : Name;
	}

	sol::table LiteralToTable(sol::state_view Lua, const FMetasoundFrontendLiteral& Literal)
	{
		sol::table Table = Lua.create_table();
		Table["type"] = TCHAR_TO_UTF8(*EnumValueToString(StaticEnum<EMetasoundFrontendLiteralType>(), static_cast<int64>(Literal.GetType())));
		Table["text"] = TCHAR_TO_UTF8(*Literal.ToString());
		Table["array_count"] = Literal.GetArrayNum();

		bool BoolValue = false;
		int32 IntValue = 0;
		float FloatValue = 0.0f;
		FString StringValue;
		UObject* ObjectValue = nullptr;
		if (Literal.TryGet(BoolValue))
		{
			Table["value"] = BoolValue;
		}
		else if (Literal.TryGet(IntValue))
		{
			Table["value"] = IntValue;
		}
		else if (Literal.TryGet(FloatValue))
		{
			Table["value"] = FloatValue;
		}
		else if (Literal.TryGet(StringValue))
		{
			Table["value"] = TCHAR_TO_UTF8(*StringValue);
		}
		else if (Literal.TryGet(ObjectValue))
		{
			Table["value"] = ObjectValue ? TCHAR_TO_UTF8(*ObjectValue->GetPathName()) : "";
		}
		return Table;
	}

	sol::table VertexToTable(sol::state_view Lua, const FMetasoundFrontendVertex& Vertex)
	{
		sol::table Table = Lua.create_table();
		Table["name"] = TCHAR_TO_UTF8(*Vertex.Name.ToString());
		Table["type"] = TCHAR_TO_UTF8(*Vertex.TypeName.ToString());
		Table["id"] = TCHAR_TO_UTF8(*Vertex.VertexID.ToString(EGuidFormats::DigitsWithHyphens));
		return Table;
	}

#if WITH_EDITORONLY_DATA
	void AddVertexMetadataToTable(sol::table& Table, const FMetasoundFrontendVertexMetadata& Metadata)
	{
		Table["display_name"] = TCHAR_TO_UTF8(*Metadata.GetDisplayName().ToString());
		Table["description"] = TCHAR_TO_UTF8(*Metadata.GetDescription().ToString());
		Table["advanced_display"] = Metadata.bIsAdvancedDisplay;
		Table["sort_order_index"] = Metadata.SortOrderIndex;
	}
#endif

	sol::table InputToTable(sol::state_view Lua, const FMetasoundFrontendClassInput& Input)
	{
		sol::table Table = VertexToTable(Lua, Input);
#if WITH_EDITORONLY_DATA
		AddVertexMetadataToTable(Table, Input.Metadata);
#endif
		if (const FMetasoundFrontendLiteral* Default = Input.FindConstDefault(Metasound::Frontend::DefaultPageID))
		{
			Table["default"] = LiteralToTable(Lua, *Default);
		}
		return Table;
	}

	sol::table OutputToTable(sol::state_view Lua, const FMetasoundFrontendClassOutput& Output)
	{
		sol::table Table = VertexToTable(Lua, Output);
#if WITH_EDITORONLY_DATA
		AddVertexMetadataToTable(Table, Output.Metadata);
#endif
		return Table;
	}

	sol::table BuildDocumentInfo(sol::state_view Lua, const UObject* Asset, const IMetaSoundDocumentInterface* DocumentInterface)
	{
		sol::table Info = Lua.create_table();
		Info["valid"] = Asset && DocumentInterface;
		if (!Asset || !DocumentInterface)
		{
			return Info;
		}

		const FMetasoundFrontendDocument& Document = DocumentInterface->GetConstDocument();
		const FMetasoundFrontendGraphClass& RootGraph = Document.RootGraph;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
		const FMetasoundFrontendClassInterface& RootInterface = RootGraph.GetDefaultInterface();
#else
		const FMetasoundFrontendClassInterface& RootInterface = RootGraph.Interface;
#endif
		const FMetasoundFrontendGraph& Graph = RootGraph.GetConstDefaultGraph();

		Info["asset_name"] = TCHAR_TO_UTF8(*Asset->GetName());
		Info["asset_path"] = TCHAR_TO_UTF8(*Asset->GetPathName());
		Info["asset_class"] = TCHAR_TO_UTF8(*Asset->GetClass()->GetName());
		Info["class_name"] = TCHAR_TO_UTF8(*RootGraph.Metadata.GetClassName().ToString());
		Info["interface_count"] = Document.Interfaces.Num();
		Info["dependency_count"] = Document.Dependencies.Num();
		Info["input_count"] = RootInterface.Inputs.Num();
		Info["output_count"] = RootInterface.Outputs.Num();
		Info["node_count"] = Graph.Nodes.Num();
		Info["edge_count"] = Graph.Edges.Num();
		Info["variable_count"] = Graph.Variables.Num();
		bool bIsPreset = RootGraph.PresetOptions.bIsPreset;
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
		if (!bIsPreset)
		{
			const UScriptStruct* TemplateStruct = Document.Template.GetScriptStruct();
			bIsPreset = TemplateStruct
				&& TemplateStruct->IsChildOf(FMetaSoundFrontendPresetTemplate::StaticStruct());
		}
#endif
		Info["is_preset"] = bIsPreset;
		Info["page_count"] = RootGraph.GetConstGraphPages().Num();

		if (const UMetaSoundSource* Source = Cast<UMetaSoundSource>(Asset))
		{
			Info["output_format"] = TCHAR_TO_UTF8(*EnumValueToString(StaticEnum<EMetaSoundOutputAudioFormat>(), static_cast<int64>(Source->OutputFormat)));
#if WITH_EDITORONLY_DATA
			Info["quality"] = TCHAR_TO_UTF8(*Source->QualitySetting.ToString());
			Info["block_rate_override"] = Source->BlockRateOverride.Default;
			Info["sample_rate_override"] = Source->SampleRateOverride.Default;
#endif
		}

		sol::table Inputs = Lua.create_table();
		for (int32 Index = 0; Index < RootInterface.Inputs.Num(); ++Index)
		{
			Inputs[Index + 1] = InputToTable(Lua, RootInterface.Inputs[Index]);
		}
		Info["inputs"] = Inputs;

		sol::table Outputs = Lua.create_table();
		for (int32 Index = 0; Index < RootInterface.Outputs.Num(); ++Index)
		{
			Outputs[Index + 1] = OutputToTable(Lua, RootInterface.Outputs[Index]);
		}
		Info["outputs"] = Outputs;

		sol::table Nodes = Lua.create_table();
		for (int32 Index = 0; Index < Graph.Nodes.Num(); ++Index)
		{
			const FMetasoundFrontendNode& Node = Graph.Nodes[Index];
			sol::table NodeInfo = Lua.create_table();
			NodeInfo["index"] = Index + 1;
			NodeInfo["name"] = TCHAR_TO_UTF8(*Node.Name.ToString());
			NodeInfo["id"] = TCHAR_TO_UTF8(*Node.GetID().ToString(EGuidFormats::DigitsWithHyphens));
			NodeInfo["input_count"] = Node.Interface.Inputs.Num();
			NodeInfo["output_count"] = Node.Interface.Outputs.Num();
			NodeInfo["default_count"] = Node.InputLiterals.Num();
#if WITH_EDITORONLY_DATA
			NodeInfo["comment"] = TCHAR_TO_UTF8(*Node.Style.Display.Comment);
			NodeInfo["comment_visible"] = Node.Style.Display.bCommentVisible;
			NodeInfo["location_count"] = Node.Style.Display.Locations.Num();
			sol::table Locations = Lua.create_table();
			int32 LocationIndex = 1;
			for (const TPair<FGuid, FVector2D>& LocationPair : Node.Style.Display.Locations)
			{
				sol::table Location = Lua.create_table();
				Location["id"] = TCHAR_TO_UTF8(*LocationPair.Key.ToString(EGuidFormats::DigitsWithHyphens));
				Location["x"] = LocationPair.Value.X;
				Location["y"] = LocationPair.Value.Y;
				Locations[LocationIndex++] = Location;
			}
			NodeInfo["locations"] = Locations;
#endif
			Nodes[Index + 1] = NodeInfo;
		}
		Info["nodes"] = Nodes;

		sol::table Variables = Lua.create_table();
		for (int32 Index = 0; Index < Graph.Variables.Num(); ++Index)
		{
			const FMetasoundFrontendVariable& Variable = Graph.Variables[Index];
			sol::table VariableInfo = Lua.create_table();
			VariableInfo["name"] = TCHAR_TO_UTF8(*Variable.Name.ToString());
			VariableInfo["type"] = TCHAR_TO_UTF8(*Variable.TypeName.ToString());
			VariableInfo["default"] = LiteralToTable(Lua, Variable.Literal);
			Variables[Index + 1] = VariableInfo;
		}
		Info["variables"] = Variables;
		return Info;
	}

	UObject* ResolveMetaSoundAsset(const FString& AssetPath)
	{
		FString ObjectPath = AssetPath;
		if (!ObjectPath.Contains(TEXT(".")))
		{
			FString AssetName;
			FString PackagePath;
			if (SplitLongPackagePath(AssetPath, PackagePath, AssetName))
			{
				ObjectPath = FString::Printf(TEXT("%s.%s"), *AssetPath, *AssetName);
			}
		}

		FText InvalidReason;
		if (!FPackageName::IsValidObjectPath(ObjectPath, &InvalidReason))
		{
			return nullptr;
		}
		return StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath);
	}

	bool MetaSoundDestinationExists(const FString& LongPackagePath, const FString& AssetName)
	{
		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *LongPackagePath, *AssetName);
		return FPackageName::DoesPackageExist(LongPackagePath)
			|| StaticFindObject(UObject::StaticClass(), nullptr, *ObjectPath) != nullptr;
	}

	FMetasoundFrontendLiteral MakeFloatLiteral(float Value)
	{
		FMetasoundFrontendLiteral Literal;
		Literal.Set(Value);
		return Literal;
	}

	FString GetStringOption(sol::table Options, const char* Key, const char* DefaultValue)
	{
		const std::string Value = Options.get_or<std::string>(Key, DefaultValue);
		return FString(UTF8_TO_TCHAR(Value.c_str()));
	}

	bool IsFiniteInRange(double Value, double Minimum, double Maximum)
	{
		return FMath::IsFinite(Value) && Value >= Minimum && Value <= Maximum;
	}

	struct FMetaSoundSweepPoint
	{
		FString Label;
		float Rpm = 0.0f;
		float Load = 0.0f;
		double DurationSeconds = 0.0;
	};

	bool SetFloatNodeDefault(
		UMetaSoundBuilderBase& Builder,
		const FMetaSoundNodeHandle& Node,
		const FName InputName,
		float Value,
		EMetaSoundBuilderResult& OutResult)
	{
		const FMetaSoundBuilderNodeInputHandle Input =
			Builder.FindNodeInputByName(Node, InputName, OutResult);
		if (OutResult != EMetaSoundBuilderResult::Succeeded || !Input.IsSet())
		{
			return false;
		}
		// Use the engine's durable handle-level API. UE 5.7 added a
		// node/name convenience overload, but 5.6 exposes only this route.
		Builder.SetNodeInputDefault(Input, MakeFloatLiteral(Value), OutResult);
		return OutResult == EMetaSoundBuilderResult::Succeeded;
	}

	bool ConnectMetaSoundNodes(
		UMetaSoundBuilderBase& Builder,
		const FMetaSoundNodeHandle& SourceNode,
		const FName OutputName,
		const FMetaSoundNodeHandle& DestinationNode,
		const FName InputName,
		EMetaSoundBuilderResult& OutResult)
	{
		const FMetaSoundBuilderNodeOutputHandle Output =
			Builder.FindNodeOutputByName(SourceNode, OutputName, OutResult);
		if (OutResult != EMetaSoundBuilderResult::Succeeded || !Output.IsSet())
		{
			return false;
		}
		const FMetaSoundBuilderNodeInputHandle Input =
			Builder.FindNodeInputByName(DestinationNode, InputName, OutResult);
		if (OutResult != EMetaSoundBuilderResult::Succeeded || !Input.IsSet())
		{
			return false;
		}
		Builder.ConnectNodes(Output, Input, OutResult);
		return OutResult == EMetaSoundBuilderResult::Succeeded;
	}

	bool ConnectMetaSoundOutput(
		UMetaSoundBuilderBase& Builder,
		const FMetaSoundNodeHandle& SourceNode,
		const FName OutputName,
		const FMetaSoundBuilderNodeInputHandle& Destination,
		EMetaSoundBuilderResult& OutResult)
	{
		const FMetaSoundBuilderNodeOutputHandle Output = Builder.FindNodeOutputByName(SourceNode, OutputName, OutResult);
		if (OutResult != EMetaSoundBuilderResult::Succeeded || !Output.IsSet())
		{
			return false;
		}
		Builder.ConnectNodes(Output, Destination, OutResult);
		return OutResult == EMetaSoundBuilderResult::Succeeded;
	}

	bool TryParseOutputFormat(const FString& Value, EMetaSoundOutputAudioFormat& OutFormat)
	{
		if (Value.Equals(TEXT("Mono"), ESearchCase::IgnoreCase))
		{
			OutFormat = EMetaSoundOutputAudioFormat::Mono;
			return true;
		}
		if (Value.Equals(TEXT("Stereo"), ESearchCase::IgnoreCase))
		{
			OutFormat = EMetaSoundOutputAudioFormat::Stereo;
			return true;
		}
		if (Value.Equals(TEXT("Quad"), ESearchCase::IgnoreCase))
		{
			OutFormat = EMetaSoundOutputAudioFormat::Quad;
			return true;
		}
		if (Value.Equals(TEXT("FiveDotOne"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("5.1")))
		{
			OutFormat = EMetaSoundOutputAudioFormat::FiveDotOne;
			return true;
		}
		if (Value.Equals(TEXT("SevenDotOne"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("7.1")))
		{
			OutFormat = EMetaSoundOutputAudioFormat::SevenDotOne;
			return true;
		}
		return false;
	}

	void BindMetaSoundLua(sol::state& Lua, FLuaSessionData& Session)
	{
		Lua.set_function("metasound_authoring", [&Lua, &Session]()
		{
			sol::table Api = Lua.create_table();

			Api["info"] = [&Session](sol::table, const std::string& PathArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				UObject* Asset = ResolveMetaSoundAsset(Path);
				IMetaSoundDocumentInterface* DocumentInterface = Cast<IMetaSoundDocumentInterface>(Asset);
				if (!Asset || !DocumentInterface)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.info('%s') -> MetaSound asset not found"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				return sol::make_object(LuaView, BuildDocumentInfo(LuaView, Asset, DocumentInterface));
			};

			Api["build_patch"] = [&Session](sol::table, const std::string& PathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				FString PackagePath;
				FString AssetName;
				if (!SplitValidDestinationPath(Path, PackagePath, AssetName))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.build_patch('%s') -> invalid package path"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (MetaSoundDestinationExists(Path, AssetName))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.build_patch('%s') -> destination already exists; choose a fresh path"),
						*Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UMetaSoundBuilderSubsystem* BuilderSubsystem = UMetaSoundBuilderSubsystem::Get();
				UMetaSoundEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
				if (!BuilderSubsystem || !EditorSubsystem)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> MetaSound builder/editor subsystem unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				const FName BuilderName(*FString::Printf(TEXT("NSAI_%s_Builder"), *AssetName));
				UMetaSoundPatchBuilder* Builder = BuilderSubsystem->CreatePatchBuilder(BuilderName, Result);
				if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> CreatePatchBuilder failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString InputName = GetStringOption(Options, "input", "Control");
				const FString OutputName = GetStringOption(Options, "output", "Result");
				const FString VariableName = GetStringOption(Options, "variable", "StoredValue");
				const float DefaultValue = static_cast<float>(Options.get_or("default", 0.5));
				const float OutputDefault = static_cast<float>(Options.get_or("output_default", 0.0));
				const float VariableDefault = static_cast<float>(Options.get_or("variable_default", 1.0));
				const FName FloatType = Metasound::GetMetasoundDataTypeName<float>();

				FMetaSoundBuilderNodeOutputHandle InputHandle = Builder->AddGraphInputNode(*InputName, FloatType, MakeFloatLiteral(DefaultValue), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !InputHandle.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> AddGraphInputNode failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITORONLY_DATA
				FMetaSoundFrontendDocumentBuilder& DocumentBuilder = Builder->GetBuilder();
				const FString InputDisplayName = GetStringOption(Options, "input_display_name", "NeoStackAI Control");
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				if (!DocumentBuilder.SetGraphInputDisplayName(*InputName, FText::FromString(InputDisplayName)))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> SetGraphInputDisplayName failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif
				const bool bInputAdvanced = Options.get_or("input_advanced", true);
				DocumentBuilder.SetGraphInputAdvancedDisplay(*InputName, bInputAdvanced);
#endif
#if WITH_EDITOR
				const FString InputComment = GetStringOption(Options, "input_comment", "NeoStackAI patch control input");
				Builder->SetNodeComment(FMetaSoundNodeHandle{ InputHandle.NodeID }, InputComment, Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> SetNodeComment failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Builder->SetNodeCommentVisible(FMetaSoundNodeHandle{ InputHandle.NodeID }, Options.get_or("input_comment_visible", true), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> SetNodeCommentVisible failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Builder->SetNodeLocation(FMetaSoundNodeHandle{ InputHandle.NodeID }, FVector2D(
					static_cast<float>(Options.get_or("input_x", -450.0)),
					static_cast<float>(Options.get_or("input_y", -120.0))), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> SetNodeLocation failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif

				FMetaSoundBuilderNodeInputHandle OutputHandle = Builder->AddGraphOutputNode(*OutputName, FloatType, MakeFloatLiteral(OutputDefault), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !OutputHandle.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> AddGraphOutputNode failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITORONLY_DATA
				const FString OutputDisplayName = GetStringOption(Options, "output_display_name", "NeoStackAI Result");
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				if (!DocumentBuilder.SetGraphOutputDisplayName(*OutputName, FText::FromString(OutputDisplayName)))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> SetGraphOutputDisplayName failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif
				const bool bOutputAdvanced = Options.get_or("output_advanced", true);
				DocumentBuilder.SetGraphOutputAdvancedDisplay(*OutputName, bOutputAdvanced);
#endif

				Builder->ConnectNodes(InputHandle, OutputHandle, Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> ConnectNodes failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				Builder->AddGraphVariable(*VariableName, FloatType, MakeFloatLiteral(VariableDefault), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> AddGraphVariable failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif

				TScriptInterface<IMetaSoundDocumentInterface> Built = EditorSubsystem->BuildToAsset(
					Builder, TEXT("NeoStackAI"), AssetName, PackagePath, Result, nullptr);
				UObject* Asset = Built.GetObject();
				if (!Asset || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_patch -> BuildToAsset failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				Asset->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] metasound_authoring.build_patch('%s')"), *Path));
				return sol::make_object(LuaView, BuildDocumentInfo(LuaView, Asset, Cast<IMetaSoundDocumentInterface>(Asset)));
			};

			Api["build_source"] = [&Session](sol::table, const std::string& PathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				FString PackagePath;
				FString AssetName;
				if (!SplitValidDestinationPath(Path, PackagePath, AssetName))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.build_source('%s') -> invalid package path"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (MetaSoundDestinationExists(Path, AssetName))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.build_source('%s') -> destination already exists; choose a fresh path"),
						*Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UMetaSoundBuilderSubsystem* BuilderSubsystem = UMetaSoundBuilderSubsystem::Get();
				UMetaSoundEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
				if (!BuilderSubsystem || !EditorSubsystem)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> MetaSound builder/editor subsystem unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
				FMetaSoundBuilderNodeInputHandle OnFinishedInput;
				TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
				const FString OutputFormatArg = GetStringOption(Options, "output_format", "Mono");
				EMetaSoundOutputAudioFormat OutputFormat = EMetaSoundOutputAudioFormat::Mono;
				if (!TryParseOutputFormat(OutputFormatArg, OutputFormat))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.build_source -> invalid output_format '%s'; valid: Mono, Stereo, Quad, FiveDotOne, SevenDotOne"),
						*OutputFormatArg));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const bool bIsOneShot = Options.get_or("one_shot", true);
				const FName BuilderName(*FString::Printf(TEXT("NSAI_%s_Builder"), *AssetName));
				UMetaSoundSourceBuilder* Builder = BuilderSubsystem->CreateSourceBuilder(
					BuilderName,
					OnPlayOutput,
					OnFinishedInput,
					AudioOutInputs,
					Result,
					OutputFormat,
					bIsOneShot);
				if (!Builder || Result != EMetaSoundBuilderResult::Succeeded || AudioOutInputs.Num() == 0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> CreateSourceBuilder failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString InputName = GetStringOption(Options, "frequency_input", "Frequency");
				const float Frequency = static_cast<float>(Options.get_or("frequency", 220.0));
				const FString Quality = GetStringOption(Options, "quality", "");
				if (!Quality.IsEmpty())
				{
					Builder->SetQuality(*Quality);
				}
				const float BlockRate = static_cast<float>(Options.get_or("block_rate", 100.0));
				const int32 SampleRate = Options.get_or("sample_rate", 48000);
#if WITH_EDITORONLY_DATA
				Builder->SetPlatformBlockRateOverride(FPerPlatformFloat(BlockRate));
				Builder->SetPlatformSampleRateOverride(FPerPlatformInt(SampleRate));
#else
				Builder->SetBlockRateOverride(BlockRate);
				Builder->SetSampleRateOverride(SampleRate);
#endif

				const FName FloatType = Metasound::GetMetasoundDataTypeName<float>();
				FMetaSoundBuilderNodeOutputHandle FrequencyOutput = Builder->AddGraphInputNode(
					*InputName, FloatType, MakeFloatLiteral(Frequency), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !FrequencyOutput.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> AddGraphInputNode failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITORONLY_DATA
				FMetaSoundFrontendDocumentBuilder& DocumentBuilder = Builder->GetBuilder();
				const FString InputDisplayName = GetStringOption(Options, "frequency_display_name", "NeoStackAI Frequency");
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				if (!DocumentBuilder.SetGraphInputDisplayName(*InputName, FText::FromString(InputDisplayName)))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> SetGraphInputDisplayName failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif
				const bool bInputAdvanced = Options.get_or("frequency_advanced", true);
				DocumentBuilder.SetGraphInputAdvancedDisplay(*InputName, bInputAdvanced);
#endif

				FMetaSoundNodeHandle SineNode = Builder->AddNodeByClassName({ TEXT("UE"), TEXT("Sine"), TEXT("Audio") }, Result, 1);
				if (Result != EMetaSoundBuilderResult::Succeeded || !SineNode.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> AddNodeByClassName UE:Sine:Audio failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITOR
				const FString SineComment = GetStringOption(Options, "sine_comment", "NeoStackAI source oscillator");
				Builder->SetNodeComment(SineNode, SineComment, Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> SetNodeComment failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Builder->SetNodeCommentVisible(SineNode, Options.get_or("sine_comment_visible", true), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> SetNodeCommentVisible failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Builder->SetNodeLocation(SineNode, FVector2D(
					static_cast<float>(Options.get_or("sine_x", 180.0)),
					static_cast<float>(Options.get_or("sine_y", 80.0))), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> SetNodeLocation failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#endif

				FMetaSoundBuilderNodeInputHandle SineFrequencyInput = Builder->FindNodeInputByName(SineNode, TEXT("Frequency"), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !SineFrequencyInput.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> FindNodeInputByName Frequency failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				Builder->ConnectNodes(FrequencyOutput, SineFrequencyInput, Result);
				if (Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> frequency connect failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				FMetaSoundBuilderNodeOutputHandle SineAudioOutput = Builder->FindNodeOutputByName(SineNode, TEXT("Audio"), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !SineAudioOutput.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> FindNodeOutputByName Audio failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				for (const FMetaSoundBuilderNodeInputHandle& AudioOutInput : AudioOutInputs)
				{
					Builder->ConnectNodes(SineAudioOutput, AudioOutInput, Result);
					if (Result != EMetaSoundBuilderResult::Succeeded)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> audio output connect failed"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}

				TScriptInterface<IMetaSoundDocumentInterface> Built = EditorSubsystem->BuildToAsset(
					Builder, TEXT("NeoStackAI"), AssetName, PackagePath, Result, nullptr);
				UObject* Asset = Built.GetObject();
				if (!Asset || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_source -> BuildToAsset failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				if (UMetaSoundSource* Source = Cast<UMetaSoundSource>(Asset))
				{
					Source->Modify();
					Source->OutputFormat = OutputFormat;
#if WITH_EDITORONLY_DATA
					Source->BlockRateOverride = FPerPlatformFloat(BlockRate);
					Source->SampleRateOverride = FPerPlatformInt(SampleRate);
#endif
				}
				Asset->MarkPackageDirty();
				Session.Log(FString::Printf(TEXT("[OK] metasound_authoring.build_source('%s')"), *Path));
				return sol::make_object(LuaView, BuildDocumentInfo(LuaView, Asset, Cast<IMetaSoundDocumentInterface>(Asset)));
			};

			Api["build_layered_source"] = [&Session](sol::table, const std::string& PathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				FString PackagePath;
				FString AssetName;
				if (!SplitValidDestinationPath(Path, PackagePath, AssetName))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.build_layered_source('%s') -> invalid package path"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (MetaSoundDestinationExists(Path, AssetName))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.build_layered_source('%s') -> destination already exists; choose a fresh path"),
						*Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString RpmInputName = GetStringOption(Options, "rpm_input", "RPM");
				const FString LoadInputName = GetStringOption(Options, "load_input", "Load");
				const FString MeterRpmName = GetStringOption(Options, "meter_rpm_output", "MeterRPM");
				const FString MeterLoadName = GetStringOption(Options, "meter_load_output", "MeterLoad");
				const FString MeterLowGainName = GetStringOption(Options, "meter_low_gain_output", "MeterLowGain");
				const FString MeterHighGainName = GetStringOption(Options, "meter_high_gain_output", "MeterHighGain");
				const FString MeterLowFrequencyName = GetStringOption(Options, "meter_low_frequency_output", "MeterLowFrequency");
				const FString MeterHighFrequencyName = GetStringOption(Options, "meter_high_frequency_output", "MeterHighFrequency");
				const TArray<FString> VertexNames = {
					RpmInputName,
					LoadInputName,
					MeterRpmName,
					MeterLoadName,
					MeterLowGainName,
					MeterHighGainName,
					MeterLowFrequencyName,
					MeterHighFrequencyName
				};
				TSet<FString> UniqueNames;
				for (const FString& Name : VertexNames)
				{
					if (Name.IsEmpty() || UniqueNames.Contains(Name))
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> input and meter names must be non-empty and unique"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					UniqueNames.Add(Name);
				}

				const double DefaultRpm = Options.get_or("default_rpm", 900.0);
				const double DefaultLoad = Options.get_or("default_load", 0.25);
				const double IdleRpm = Options.get_or("idle_rpm", 800.0);
				const double RedlineRpm = Options.get_or("redline_rpm", 7000.0);
				const double LowIdleHz = Options.get_or("low_idle_hz", 42.0);
				const double LowRedlineHz = Options.get_or("low_redline_hz", 190.0);
				const double HighIdleHz = Options.get_or("high_idle_hz", 95.0);
				const double HighRedlineHz = Options.get_or("high_redline_hz", 760.0);
				const double RpmInterpSeconds = Options.get_or("rpm_interp_seconds", 0.12);
				const double LoadInterpSeconds = Options.get_or("load_interp_seconds", 0.06);
				const double MinimumThrottleGain = Options.get_or("minimum_throttle_gain", 0.2);
				const double MaximumThrottleGain = Options.get_or("maximum_throttle_gain", 0.85);
				const double LimiterThresholdDb = Options.get_or("limiter_threshold_db", -1.0);
				const double LimiterReleaseSeconds = Options.get_or("limiter_release_seconds", 0.08);
				const double BlockRate = Options.get_or("block_rate", 100.0);
				const int32 SampleRate = Options.get_or("sample_rate", 48000);
				if (!IsFiniteInRange(IdleRpm, 1.0, 100000.0)
					|| !IsFiniteInRange(RedlineRpm, 1.0, 100000.0)
					|| IdleRpm >= RedlineRpm
					|| !IsFiniteInRange(DefaultRpm, IdleRpm, RedlineRpm)
					|| !IsFiniteInRange(DefaultLoad, 0.0, 1.0)
					|| !IsFiniteInRange(LowIdleHz, 1.0, 20000.0)
					|| !IsFiniteInRange(LowRedlineHz, 1.0, 20000.0)
					|| !IsFiniteInRange(HighIdleHz, 1.0, 20000.0)
					|| !IsFiniteInRange(HighRedlineHz, 1.0, 20000.0)
					|| LowIdleHz >= LowRedlineHz
					|| HighIdleHz >= HighRedlineHz
					|| !IsFiniteInRange(RpmInterpSeconds, 0.001, 5.0)
					|| !IsFiniteInRange(LoadInterpSeconds, 0.001, 5.0)
					|| !IsFiniteInRange(MinimumThrottleGain, 0.0, 1.0)
					|| !IsFiniteInRange(MaximumThrottleGain, 0.0, 1.0)
					|| MinimumThrottleGain > MaximumThrottleGain
					|| !IsFiniteInRange(LimiterThresholdDb, -60.0, 0.0)
					|| !IsFiniteInRange(LimiterReleaseSeconds, 0.001, 5.0)
					|| !IsFiniteInRange(BlockRate, 1.0, 1000.0)
					|| SampleRate < 8000
					|| SampleRate > 192000)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> invalid or non-finite synthesis range"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UMetaSoundBuilderSubsystem* BuilderSubsystem = UMetaSoundBuilderSubsystem::Get();
				UMetaSoundEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
				if (!BuilderSubsystem || !EditorSubsystem)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> MetaSound builder/editor subsystem unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				FMetaSoundBuilderNodeOutputHandle OnPlayOutput;
				FMetaSoundBuilderNodeInputHandle OnFinishedInput;
				TArray<FMetaSoundBuilderNodeInputHandle> AudioOutInputs;
				const FName BuilderName(*FString::Printf(TEXT("NSAI_%s_LayeredBuilder"), *AssetName));
				UMetaSoundSourceBuilder* Builder = BuilderSubsystem->CreateSourceBuilder(
					BuilderName,
					OnPlayOutput,
					OnFinishedInput,
					AudioOutInputs,
					Result,
					EMetaSoundOutputAudioFormat::Stereo,
					false);
				if (!Builder || Result != EMetaSoundBuilderResult::Succeeded || AudioOutInputs.Num() != 2)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> CreateSourceBuilder Stereo failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITORONLY_DATA
				Builder->SetPlatformBlockRateOverride(FPerPlatformFloat(static_cast<float>(BlockRate)));
				Builder->SetPlatformSampleRateOverride(FPerPlatformInt(SampleRate));
#else
				Builder->SetBlockRateOverride(static_cast<float>(BlockRate));
				Builder->SetSampleRateOverride(SampleRate);
#endif

				const FName FloatType = Metasound::GetMetasoundDataTypeName<float>();
				const FMetaSoundBuilderNodeOutputHandle RpmInput = Builder->AddGraphInputNode(
					*RpmInputName, FloatType, MakeFloatLiteral(static_cast<float>(DefaultRpm)), Result);
				const FMetaSoundBuilderNodeOutputHandle LoadInput = Builder->AddGraphInputNode(
					*LoadInputName, FloatType, MakeFloatLiteral(static_cast<float>(DefaultLoad)), Result);
				if (Result != EMetaSoundBuilderResult::Succeeded || !RpmInput.IsSet() || !LoadInput.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> graph input creation failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
#if WITH_EDITORONLY_DATA
				FMetaSoundFrontendDocumentBuilder& DocumentBuilder = Builder->GetBuilder();
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 6)
				DocumentBuilder.SetGraphInputDisplayName(*RpmInputName, FText::FromString(TEXT("Engine RPM")));
				DocumentBuilder.SetGraphInputDisplayName(*LoadInputName, FText::FromString(TEXT("Engine Load")));
#endif
				DocumentBuilder.SetGraphInputAdvancedDisplay(*RpmInputName, false);
				DocumentBuilder.SetGraphInputAdvancedDisplay(*LoadInputName, false);
#endif

				auto AddNativeNode = [&](const FMetasoundFrontendClassName& ClassName) -> FMetaSoundNodeHandle
				{
					const FMetaSoundNodeHandle Node = Builder->AddNodeByClassName(ClassName, Result, 1);
					if (Result != EMetaSoundBuilderResult::Succeeded || !Node.IsSet())
					{
						return FMetaSoundNodeHandle();
					}
					return Node;
				};
				const FMetaSoundNodeHandle RpmInterp = AddNativeNode({ TEXT("UE"), TEXT("InterpTo"), TEXT("Audio") });
				const FMetaSoundNodeHandle LoadInterp = AddNativeNode({ TEXT("UE"), TEXT("InterpTo"), TEXT("Audio") });
				const FMetaSoundNodeHandle RpmNormalized = AddNativeNode({ TEXT("MapRange"), TEXT("MapRange"), TEXT("Float") });
				const FMetaSoundNodeHandle LowFrequency = AddNativeNode({ TEXT("MapRange"), TEXT("MapRange"), TEXT("Float") });
				const FMetaSoundNodeHandle HighFrequency = AddNativeNode({ TEXT("MapRange"), TEXT("MapRange"), TEXT("Float") });
				const FMetaSoundNodeHandle OneMinusRpm = AddNativeNode({ TEXT("UE"), TEXT("Subtract"), TEXT("Float") });
				const FMetaSoundNodeHandle LowGain = AddNativeNode({ TEXT("UE"), TEXT("Power"), TEXT("Float") });
				const FMetaSoundNodeHandle HighGain = AddNativeNode({ TEXT("UE"), TEXT("Power"), TEXT("Float") });
				const FMetaSoundNodeHandle LowSine = AddNativeNode({ TEXT("UE"), TEXT("Sine"), TEXT("Audio") });
				const FMetaSoundNodeHandle HighSine = AddNativeNode({ TEXT("UE"), TEXT("Sine"), TEXT("Audio") });
				const FMetaSoundNodeHandle Mixer = AddNativeNode({ TEXT("AudioMixer"), TEXT("Audio Mixer (Mono, 2)"), FName() });
				const FMetaSoundNodeHandle ThrottleGain = AddNativeNode({ TEXT("MapRange"), TEXT("MapRange"), TEXT("Float") });
				const FMetaSoundNodeHandle ThrottleScale = AddNativeNode({ TEXT("UE"), TEXT("Multiply"), TEXT("Audio by Float") });
				const FMetaSoundNodeHandle Limiter = AddNativeNode({ TEXT("UE"), TEXT("Limiter"), TEXT("Audio") });
				const TArray<FMetaSoundNodeHandle> Nodes = {
					RpmInterp,
					LoadInterp,
					RpmNormalized,
					LowFrequency,
					HighFrequency,
					OneMinusRpm,
					LowGain,
					HighGain,
					LowSine,
					HighSine,
					Mixer,
					ThrottleGain,
					ThrottleScale,
					Limiter
				};
				for (const FMetaSoundNodeHandle& Node : Nodes)
				{
					if (!Node.IsSet())
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> required native MetaSound node is unavailable"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}

				const FMetaSoundBuilderNodeInputHandle RpmTarget = Builder->FindNodeInputByName(RpmInterp, TEXT("Target"), Result);
				Builder->ConnectNodes(RpmInput, RpmTarget, Result);
				const FMetaSoundBuilderNodeInputHandle LoadTarget = Builder->FindNodeInputByName(LoadInterp, TEXT("Target"), Result);
				Builder->ConnectNodes(LoadInput, LoadTarget, Result);
				if (Result != EMetaSoundBuilderResult::Succeeded
					|| !SetFloatNodeDefault(*Builder, RpmInterp, TEXT("Interp Time"), static_cast<float>(RpmInterpSeconds), Result)
					|| !SetFloatNodeDefault(*Builder, LoadInterp, TEXT("Interp Time"), static_cast<float>(LoadInterpSeconds), Result))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> smoothed control setup failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				auto ConfigureMap = [&](const FMetaSoundNodeHandle& Node, float InA, float InB, float OutA, float OutB) -> bool
				{
					return SetFloatNodeDefault(*Builder, Node, TEXT("In Range A"), InA, Result)
						&& SetFloatNodeDefault(*Builder, Node, TEXT("In Range B"), InB, Result)
						&& SetFloatNodeDefault(*Builder, Node, TEXT("Out Range A"), OutA, Result)
						&& SetFloatNodeDefault(*Builder, Node, TEXT("Out Range B"), OutB, Result);
				};
				if (!ConfigureMap(RpmNormalized, static_cast<float>(IdleRpm), static_cast<float>(RedlineRpm), 0.0f, 1.0f)
					|| !ConfigureMap(LowFrequency, static_cast<float>(IdleRpm), static_cast<float>(RedlineRpm), static_cast<float>(LowIdleHz), static_cast<float>(LowRedlineHz))
					|| !ConfigureMap(HighFrequency, static_cast<float>(IdleRpm), static_cast<float>(RedlineRpm), static_cast<float>(HighIdleHz), static_cast<float>(HighRedlineHz))
					|| !ConfigureMap(ThrottleGain, 0.0f, 1.0f, static_cast<float>(MinimumThrottleGain), static_cast<float>(MaximumThrottleGain)))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> continuous curve defaults failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				if (!ConnectMetaSoundNodes(*Builder, RpmInterp, TEXT("Value"), RpmNormalized, TEXT("In"), Result)
					|| !ConnectMetaSoundNodes(*Builder, RpmInterp, TEXT("Value"), LowFrequency, TEXT("In"), Result)
					|| !ConnectMetaSoundNodes(*Builder, RpmInterp, TEXT("Value"), HighFrequency, TEXT("In"), Result)
					|| !ConnectMetaSoundNodes(*Builder, LoadInterp, TEXT("Value"), ThrottleGain, TEXT("In"), Result)
					|| !SetFloatNodeDefault(*Builder, OneMinusRpm, TEXT("PrimaryOperand"), 1.0f, Result)
					|| !ConnectMetaSoundNodes(*Builder, RpmNormalized, TEXT("Out Value"), OneMinusRpm, TEXT("AdditionalOperands"), Result)
					|| !ConnectMetaSoundNodes(*Builder, OneMinusRpm, TEXT("Out"), LowGain, TEXT("PrimaryOperand"), Result)
					|| !SetFloatNodeDefault(*Builder, LowGain, TEXT("AdditionalOperands"), 0.5f, Result)
					|| !ConnectMetaSoundNodes(*Builder, RpmNormalized, TEXT("Out Value"), HighGain, TEXT("PrimaryOperand"), Result)
					|| !SetFloatNodeDefault(*Builder, HighGain, TEXT("AdditionalOperands"), 0.5f, Result)
					|| !ConnectMetaSoundNodes(*Builder, LowFrequency, TEXT("Out Value"), LowSine, TEXT("Frequency"), Result)
					|| !ConnectMetaSoundNodes(*Builder, HighFrequency, TEXT("Out Value"), HighSine, TEXT("Frequency"), Result)
					|| !ConnectMetaSoundNodes(*Builder, LowSine, TEXT("Audio"), Mixer, TEXT("In 0"), Result)
					|| !ConnectMetaSoundNodes(*Builder, LowGain, TEXT("Out"), Mixer, TEXT("Gain 0"), Result)
					|| !ConnectMetaSoundNodes(*Builder, HighSine, TEXT("Audio"), Mixer, TEXT("In 1"), Result)
					|| !ConnectMetaSoundNodes(*Builder, HighGain, TEXT("Out"), Mixer, TEXT("Gain 1"), Result)
					|| !ConnectMetaSoundNodes(*Builder, Mixer, TEXT("Out"), ThrottleScale, TEXT("PrimaryOperand"), Result)
					|| !ConnectMetaSoundNodes(*Builder, ThrottleGain, TEXT("Out Value"), ThrottleScale, TEXT("AdditionalOperands"), Result)
					|| !ConnectMetaSoundNodes(*Builder, ThrottleScale, TEXT("Out"), Limiter, TEXT("Audio"), Result)
					|| !SetFloatNodeDefault(*Builder, Limiter, TEXT("Threshold dB"), static_cast<float>(LimiterThresholdDb), Result)
					|| !SetFloatNodeDefault(*Builder, Limiter, TEXT("Release Time"), static_cast<float>(LimiterReleaseSeconds), Result))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> native graph connection failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				for (const FMetaSoundBuilderNodeInputHandle& AudioOutInput : AudioOutInputs)
				{
					if (!ConnectMetaSoundOutput(*Builder, Limiter, TEXT("Audio"), AudioOutInput, Result))
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> stereo output connection failed"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}

				auto AddMeterOutput = [&](const FString& Name, const FMetaSoundNodeHandle& Node, const FName Pin) -> bool
				{
					const FMetaSoundBuilderNodeInputHandle MeterInput = Builder->AddGraphOutputNode(
						*Name, FloatType, MakeFloatLiteral(0.0f), Result);
					return Result == EMetaSoundBuilderResult::Succeeded
						&& MeterInput.IsSet()
						&& ConnectMetaSoundOutput(*Builder, Node, Pin, MeterInput, Result);
				};
				if (!AddMeterOutput(MeterRpmName, RpmNormalized, TEXT("Out Value"))
					|| !AddMeterOutput(MeterLoadName, ThrottleGain, TEXT("Out Value"))
					|| !AddMeterOutput(MeterLowGainName, LowGain, TEXT("Out"))
					|| !AddMeterOutput(MeterHighGainName, HighGain, TEXT("Out"))
					|| !AddMeterOutput(MeterLowFrequencyName, LowFrequency, TEXT("Out Value"))
					|| !AddMeterOutput(MeterHighFrequencyName, HighFrequency, TEXT("Out Value")))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> debug meter output creation failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TScriptInterface<IMetaSoundDocumentInterface> Built = EditorSubsystem->BuildToAsset(
					Builder, TEXT("NeoStackAI"), AssetName, PackagePath, Result, nullptr);
				UObject* Asset = Built.GetObject();
				if (!Asset || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_layered_source -> BuildToAsset failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (UMetaSoundSource* Source = Cast<UMetaSoundSource>(Asset))
				{
					Source->Modify();
					Source->OutputFormat = EMetaSoundOutputAudioFormat::Stereo;
#if WITH_EDITORONLY_DATA
					Source->BlockRateOverride = FPerPlatformFloat(static_cast<float>(BlockRate));
					Source->SampleRateOverride = FPerPlatformInt(SampleRate);
#endif
				}
				Asset->MarkPackageDirty();
				sol::table Info = BuildDocumentInfo(LuaView, Asset, Cast<IMetaSoundDocumentInterface>(Asset));
				Info["profile"] = "dual_layer_equal_power";
				Info["rpm_input"] = TCHAR_TO_UTF8(*RpmInputName);
				Info["load_input"] = TCHAR_TO_UTF8(*LoadInputName);
				Info["meter_output_count"] = 6;
				Session.Log(FString::Printf(
					TEXT("[OK] metasound_authoring.build_layered_source('%s') -> dual layer, equal-power, stereo, 6 meters"),
					*Path));
				return sol::make_object(LuaView, Info);
			};

			Api["build_preset"] = [&Session](sol::table, const std::string& PathArg, const std::string& SourcePathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				const FString SourcePath(UTF8_TO_TCHAR(SourcePathArg.c_str()));
				FString PackagePath;
				FString AssetName;
				if (!SplitValidDestinationPath(Path, PackagePath, AssetName))
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.build_preset('%s') -> invalid package path"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (MetaSoundDestinationExists(Path, AssetName))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.build_preset('%s') -> destination already exists; choose a fresh path"),
						*Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				UMetaSoundSource* Source = Cast<UMetaSoundSource>(ResolveMetaSoundAsset(SourcePath));
				IMetaSoundDocumentInterface* SourceDocument = Cast<IMetaSoundDocumentInterface>(Source);
				if (!Source || !SourceDocument)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> referenced MetaSound Source not found"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const sol::object OverridesObject = Options["overrides"];
				if (!OverridesObject.valid() || OverridesObject.get_type() != sol::type::table)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> overrides must be a non-empty string-to-number table"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const sol::table Overrides = OverridesObject.as<sol::table>();
				TArray<TPair<FName, float>> ParsedOverrides;
				for (const auto& Pair : Overrides)
				{
					if (Pair.first.get_type() != sol::type::string || Pair.second.get_type() != sol::type::number)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> override keys must be strings and values numbers"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const FString Name(UTF8_TO_TCHAR(Pair.first.as<std::string>().c_str()));
					const double Value = Pair.second.as<double>();
					if (Name.IsEmpty() || !FMath::IsFinite(Value))
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> override names must be non-empty and values finite"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					ParsedOverrides.Emplace(FName(*Name), static_cast<float>(Value));
				}
				if (ParsedOverrides.IsEmpty() || ParsedOverrides.Num() > 64)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> override count must be between 1 and 64"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				UMetaSoundBuilderSubsystem* BuilderSubsystem = UMetaSoundBuilderSubsystem::Get();
				UMetaSoundEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
				if (!BuilderSubsystem || !EditorSubsystem)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> MetaSound builder/editor subsystem unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				TScriptInterface<IMetaSoundDocumentInterface> SourceInterface;
				SourceInterface.SetObject(Source);
				SourceInterface.SetInterface(SourceDocument);
				EMetaSoundBuilderResult Result = EMetaSoundBuilderResult::Failed;
				const FName BuilderName(*FString::Printf(TEXT("NSAI_%s_PresetBuilder"), *AssetName));
				UMetaSoundSourceBuilder* Builder = BuilderSubsystem->CreateSourcePresetBuilder(
					BuilderName, SourceInterface, Result);
				if (!Builder || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> CreateSourcePresetBuilder failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				for (const TPair<FName, float>& Override : ParsedOverrides)
				{
					Builder->SetGraphInputDefault(Override.Key, MakeFloatLiteral(Override.Value), Result);
					if (Result != EMetaSoundBuilderResult::Succeeded)
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] metasound_authoring.build_preset -> source has no compatible float input '%s'"),
							*Override.Key.ToString()));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}
				TScriptInterface<IMetaSoundDocumentInterface> Built = EditorSubsystem->BuildToAsset(
					Builder, TEXT("NeoStackAI"), AssetName, PackagePath, Result, nullptr);
				UObject* Asset = Built.GetObject();
				if (!Asset || Result != EMetaSoundBuilderResult::Succeeded)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.build_preset -> BuildToAsset failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Asset->MarkPackageDirty();
				sol::table Info = BuildDocumentInfo(LuaView, Asset, Cast<IMetaSoundDocumentInterface>(Asset));
				Info["referenced_source"] = TCHAR_TO_UTF8(*SourcePath);
				Info["override_count"] = ParsedOverrides.Num();
				Session.Log(FString::Printf(
					TEXT("[OK] metasound_authoring.build_preset('%s', '%s') -> %d overrides"),
					*Path,
					*SourcePath,
					ParsedOverrides.Num()));
				return sol::make_object(LuaView, Info);
			};

			Api["render_source"] = [&Session](sol::table, const std::string& PathArg, sol::optional<sol::table> OptionsArg, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const sol::table Options = OptionsArg ? *OptionsArg : LuaView.create_table();
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				UMetaSoundSource* Source = Cast<UMetaSoundSource>(ResolveMetaSoundAsset(Path));
				if (!Source)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.render_source('%s') -> MetaSound Source not found"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const int32 SampleRate = Options.get_or("sample_rate", 48000);
				const int32 BlockFrames = Options.get_or("block_frames", 1024);
				const double DurationSeconds = Options.get_or("duration_seconds", 0.25);
				const double CompileTimeoutSeconds = Options.get_or("compile_timeout_seconds", 5.0);
				if (SampleRate < 8000 || SampleRate > 192000)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> sample_rate must be between 8000 and 192000"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (BlockFrames < 64 || BlockFrames > 8192)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> block_frames must be between 64 and 8192"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (!FMath::IsFinite(DurationSeconds) || DurationSeconds < 0.05 || DurationSeconds > 5.0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> duration_seconds must be between 0.05 and 5.0"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (!FMath::IsFinite(CompileTimeoutSeconds) || CompileTimeoutSeconds < 0.1 || CompileTimeoutSeconds > 30.0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> compile_timeout_seconds must be between 0.1 and 30.0"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const int32 RequestedChannels = Source->GetOutputAudioChannelOrder().Num();
				if (RequestedChannels <= 0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> source has no output audio channels"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				Source->InitResources();
				FSoundGeneratorInitParams InitParams;
				InitParams.AudioDeviceID = INDEX_NONE;
				InitParams.AudioComponentId = 0;
				InitParams.SampleRate = static_cast<float>(SampleRate);
				InitParams.AudioMixerNumOutputFrames = BlockFrames;
				InitParams.NumChannels = RequestedChannels;
				InitParams.NumFramesPerCallback = BlockFrames;
				InitParams.InstanceID = FPlatformTime::Cycles64();
				if (InitParams.InstanceID == 0)
				{
					InitParams.InstanceID = 1;
				}
				InitParams.bIsPreviewSound = false;
				InitParams.GraphName = Path;
				InitParams.StartTime = 0.0f;

				ISoundGeneratorPtr Generator = Source->CreateSoundGenerator(InitParams, TArray<FAudioParameter>());
				if (!Generator.IsValid())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> CreateSoundGenerator failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TSharedPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MetaGenerator =
					StaticCastSharedPtr<Metasound::FMetasoundGenerator>(Generator);
				if (!MetaGenerator.IsValid())
				{
					Source->OnEndGenerate(Generator);
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> generator is not an FMetasoundGenerator"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> GraphReady =
					MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
				FDelegateHandle GraphSetHandle = MetaGenerator->AddGraphSetCallback(
					Metasound::FOnSetGraph::FDelegate::CreateLambda([GraphReady]()
					{
						GraphReady->store(true, std::memory_order_release);
					}));

				Generator->OnBeginGenerate();
				ON_SCOPE_EXIT
				{
					if (GraphSetHandle.IsValid())
					{
						MetaGenerator->RemoveGraphSetCallback(GraphSetHandle);
					}
					Generator->OnEndGenerate();
					Source->OnEndGenerate(Generator);
				};

				const int32 NumChannels =
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					Generator->GetNumChannels();
#else
					MetaGenerator->GetNumChannels();
#endif
				const int32 DesiredSamples = Generator->GetDesiredNumSamplesToRenderPerCallback();
				const int32 BlockSamples = DesiredSamples > 0 ? DesiredSamples : BlockFrames * NumChannels;
				if (NumChannels <= 0 || BlockSamples <= 0 || BlockSamples > 65536)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> generator reported invalid channel or block size"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TArray<float> Scratch;
				Scratch.SetNumZeroed(BlockSamples);
				int32 FirstReadyBlockSamples = 0;
				const double CompileDeadline = FPlatformTime::Seconds() + CompileTimeoutSeconds;
				while (!GraphReady->load(std::memory_order_acquire) && FPlatformTime::Seconds() < CompileDeadline)
				{
					FMemory::Memzero(Scratch.GetData(), Scratch.Num() * sizeof(float));
					const int32 Generated = Generator->OnGenerateAudio(Scratch.GetData(), Scratch.Num());
					if (GraphReady->load(std::memory_order_acquire))
					{
						FirstReadyBlockSamples = FMath::Clamp(Generated, 0, Scratch.Num());
					}
					else
					{
						FPlatformProcess::SleepNoStats(0.005f);
					}
				}
				if (!GraphReady->load(std::memory_order_acquire))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.render_source -> graph was not ready within %.2f seconds"),
						CompileTimeoutSeconds));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				if (GraphSetHandle.IsValid())
				{
					MetaGenerator->RemoveGraphSetCallback(GraphSetHandle);
					GraphSetHandle.Reset();
				}

				const int64 TargetFrames = FMath::Max<int64>(1, FMath::RoundToInt64(DurationSeconds * SampleRate));
				const int64 TargetSamples64 = TargetFrames * NumChannels;
				if (TargetSamples64 > MAX_int32)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> requested render is too large"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const int32 TargetSamples = static_cast<int32>(TargetSamples64);

				TArray<float> Rendered;
				Rendered.Reserve(TargetSamples);
				if (FirstReadyBlockSamples > 0)
				{
					Rendered.Append(Scratch.GetData(), FMath::Min(FirstReadyBlockSamples, TargetSamples));
				}
				while (Rendered.Num() < TargetSamples)
				{
					FMemory::Memzero(Scratch.GetData(), Scratch.Num() * sizeof(float));
					const int32 Generated = Generator->OnGenerateAudio(Scratch.GetData(), Scratch.Num());
					if (Generated <= 0)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> generator stopped before requested duration"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const int32 CopyCount = FMath::Min3(Generated, Scratch.Num(), TargetSamples - Rendered.Num());
					Rendered.Append(Scratch.GetData(), CopyCount);
				}

				int32 FiniteSamples = 0;
				int32 NonzeroSamples = 0;
				double SumSquares = 0.0;
				float Peak = 0.0f;
				TArray<int32> ChannelFiniteSamples;
				TArray<int32> ChannelNonzeroSamples;
				TArray<double> ChannelSumSquares;
				TArray<float> ChannelPeaks;
				ChannelFiniteSamples.Init(0, NumChannels);
				ChannelNonzeroSamples.Init(0, NumChannels);
				ChannelSumSquares.Init(0.0, NumChannels);
				ChannelPeaks.Init(0.0f, NumChannels);
				constexpr float NonzeroEpsilon = 1.0e-6f;
				for (int32 SampleIndex = 0; SampleIndex < Rendered.Num(); ++SampleIndex)
				{
					const float Sample = Rendered[SampleIndex];
					if (!FMath::IsFinite(Sample))
					{
						continue;
					}
					const int32 ChannelIndex = SampleIndex % NumChannels;
					++FiniteSamples;
					++ChannelFiniteSamples[ChannelIndex];
					const float Magnitude = FMath::Abs(Sample);
					Peak = FMath::Max(Peak, Magnitude);
					ChannelPeaks[ChannelIndex] = FMath::Max(ChannelPeaks[ChannelIndex], Magnitude);
					SumSquares += static_cast<double>(Sample) * static_cast<double>(Sample);
					ChannelSumSquares[ChannelIndex] += static_cast<double>(Sample) * static_cast<double>(Sample);
					if (Magnitude > NonzeroEpsilon)
					{
						++NonzeroSamples;
						++ChannelNonzeroSamples[ChannelIndex];
					}
				}
				const double Rms = FiniteSamples > 0 ? FMath::Sqrt(SumSquares / FiniteSamples) : 0.0;
				if (FiniteSamples != Rendered.Num() || NonzeroSamples == 0 || Peak <= NonzeroEpsilon || Rms <= NonzeroEpsilon)
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.render_source -> output is not finite and nonzero (finite=%d/%d, nonzero=%d, peak=%.8f, rms=%.8f)"),
						FiniteSamples, Rendered.Num(), NonzeroSamples, Peak, Rms));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
				{
					const double ChannelRms = ChannelFiniteSamples[ChannelIndex] > 0
						? FMath::Sqrt(ChannelSumSquares[ChannelIndex] / ChannelFiniteSamples[ChannelIndex])
						: 0.0;
					if (ChannelFiniteSamples[ChannelIndex] != TargetFrames
						|| ChannelNonzeroSamples[ChannelIndex] == 0
						|| ChannelPeaks[ChannelIndex] <= NonzeroEpsilon
						|| ChannelRms <= NonzeroEpsilon)
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] metasound_authoring.render_source -> channel %d is not finite and nonzero (finite=%d/%d, nonzero=%d, peak=%.8f, rms=%.8f)"),
							ChannelIndex,
							ChannelFiniteSamples[ChannelIndex],
							static_cast<int32>(TargetFrames),
							ChannelNonzeroSamples[ChannelIndex],
							ChannelPeaks[ChannelIndex],
							ChannelRms));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}

				int32 PositiveCrossings = 0;
				for (int64 Frame = 1; Frame < TargetFrames; ++Frame)
				{
					const float Previous = Rendered[static_cast<int32>((Frame - 1) * NumChannels)];
					const float Current = Rendered[static_cast<int32>(Frame * NumChannels)];
					if (Previous <= 0.0f && Current > 0.0f)
					{
						++PositiveCrossings;
					}
				}
				const double EstimatedFrequency = PositiveCrossings / (static_cast<double>(TargetFrames) / SampleRate);

				TArray<int16> Pcm;
				Pcm.SetNumUninitialized(Rendered.Num());
				for (int32 Index = 0; Index < Rendered.Num(); ++Index)
				{
					Pcm[Index] = static_cast<int16>(FMath::RoundToInt(
						FMath::Clamp(Rendered[Index], -1.0f, 1.0f) * 32767.0f));
				}

				TArray<uint8> WaveData;
				SerializeWaveFile(
					WaveData,
					reinterpret_cast<const uint8*>(Pcm.GetData()),
					Pcm.Num() * sizeof(int16),
					NumChannels,
					SampleRate);
				auto ReadUInt16LE = [&WaveData](int32 Offset) -> uint16
				{
					return static_cast<uint16>(WaveData[Offset])
						| static_cast<uint16>(WaveData[Offset + 1] << 8);
				};
				auto ReadUInt32LE = [&WaveData](int32 Offset) -> uint32
				{
					return static_cast<uint32>(WaveData[Offset])
						| (static_cast<uint32>(WaveData[Offset + 1]) << 8)
						| (static_cast<uint32>(WaveData[Offset + 2]) << 16)
						| (static_cast<uint32>(WaveData[Offset + 3]) << 24);
				};
				const int32 PcmDataBytes = Pcm.Num() * sizeof(int16);
				const bool bValidWaveHeader = WaveData.Num() >= 44
					&& WaveData[0] == 'R' && WaveData[1] == 'I' && WaveData[2] == 'F' && WaveData[3] == 'F'
					&& WaveData[8] == 'W' && WaveData[9] == 'A' && WaveData[10] == 'V' && WaveData[11] == 'E'
					&& WaveData[12] == 'f' && WaveData[13] == 'm' && WaveData[14] == 't' && WaveData[15] == ' '
					&& WaveData[36] == 'd' && WaveData[37] == 'a' && WaveData[38] == 't' && WaveData[39] == 'a'
					&& ReadUInt16LE(20) == 1
					&& ReadUInt16LE(22) == NumChannels
					&& ReadUInt32LE(24) == static_cast<uint32>(SampleRate)
					&& ReadUInt16LE(34) == 16
					&& ReadUInt32LE(40) == static_cast<uint32>(PcmDataBytes)
					&& WaveData.Num() == PcmDataBytes + 44;
				if (!bValidWaveHeader)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> serialized WAV header does not match rendered PCM"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const FString OutputDirectory = FPaths::Combine(
					FPaths::ProjectSavedDir(),
					TEXT("NeoStackAI"),
					TEXT("MetaSound"));
				if (!IFileManager::Get().MakeDirectory(*OutputDirectory, true))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> could not create output directory"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const FString OutputPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
					OutputDirectory,
					FString::Printf(
						TEXT("%s_%s.wav"),
						*Source->GetName(),
						*FGuid::NewGuid().ToString(EGuidFormats::Digits))));
				if (!FFileHelper::SaveArrayToFile(WaveData, *OutputPath))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source -> could not write WAV file"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Proof = LuaView.create_table();
				Proof["wav_path"] = TCHAR_TO_UTF8(*OutputPath);
				Proof["sample_rate"] = SampleRate;
				Proof["channels"] = NumChannels;
				Proof["frame_count"] = TargetFrames;
				Proof["sample_count"] = Rendered.Num();
				Proof["finite_samples"] = FiniteSamples;
				Proof["nonzero_samples"] = NonzeroSamples;
				Proof["peak"] = Peak;
				Proof["rms"] = Rms;
				Proof["positive_crossings"] = PositiveCrossings;
				Proof["estimated_frequency_hz"] = EstimatedFrequency;
				Proof["wav_byte_count"] = WaveData.Num();
				Proof["wav_header_bytes"] = WaveData.Num() - PcmDataBytes;
				Proof["wav_header_channels"] = ReadUInt16LE(22);
				Proof["wav_header_sample_rate"] = static_cast<int64>(ReadUInt32LE(24));
				Proof["wav_header_bits_per_sample"] = ReadUInt16LE(34);
				Proof["wav_pcm_data_bytes"] = static_cast<int64>(ReadUInt32LE(40));
				sol::table ChannelMetrics = LuaView.create_table();
				for (int32 ChannelIndex = 0; ChannelIndex < NumChannels; ++ChannelIndex)
				{
					sol::table Channel = LuaView.create_table();
					Channel["channel"] = ChannelIndex + 1;
					Channel["finite_samples"] = ChannelFiniteSamples[ChannelIndex];
					Channel["nonzero_samples"] = ChannelNonzeroSamples[ChannelIndex];
					Channel["peak"] = ChannelPeaks[ChannelIndex];
					Channel["rms"] = FMath::Sqrt(
						ChannelSumSquares[ChannelIndex] / ChannelFiniteSamples[ChannelIndex]);
					ChannelMetrics[ChannelIndex + 1] = Channel;
				}
				Proof["channel_metric_count"] = NumChannels;
				Proof["channel_metrics"] = ChannelMetrics;
				Session.Log(FString::Printf(
					TEXT("[OK] metasound_authoring.render_source('%s') -> %d frames, peak=%.6f, rms=%.6f, estimated=%.2f Hz, '%s'"),
					*Path,
					static_cast<int32>(TargetFrames),
					Peak,
					Rms,
					EstimatedFrequency,
					*OutputPath));
				return sol::make_object(LuaView, Proof);
			};

			Api["render_source_sweep"] = [&Session](sol::table, const std::string& PathArg, sol::table Options, sol::this_state S) -> sol::object
			{
				sol::state_view LuaView(S);
				const FString Path(UTF8_TO_TCHAR(PathArg.c_str()));
				UMetaSoundSource* Source = Cast<UMetaSoundSource>(ResolveMetaSoundAsset(Path));
				if (!Source)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] metasound_authoring.render_source_sweep('%s') -> MetaSound Source not found"), *Path));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const FString RpmInputName = GetStringOption(Options, "rpm_input", "RPM");
				const FString LoadInputName = GetStringOption(Options, "load_input", "Load");
				const int32 SampleRate = Options.get_or("sample_rate", 48000);
				const int32 BlockFrames = Options.get_or("block_frames", 512);
				const double CompileTimeoutSeconds = Options.get_or("compile_timeout_seconds", 5.0);
				if (RpmInputName.IsEmpty()
					|| LoadInputName.IsEmpty()
					|| RpmInputName == LoadInputName
					|| SampleRate < 8000
					|| SampleRate > 192000
					|| BlockFrames < 64
					|| BlockFrames > 8192
					|| !IsFiniteInRange(CompileTimeoutSeconds, 0.1, 30.0))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> invalid input names or render configuration"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				const sol::object PointsObject = Options["points"];
				if (!PointsObject.valid() || PointsObject.get_type() != sol::type::table)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> points must be an ordered array"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const sol::table PointTable = PointsObject.as<sol::table>();
				const int32 PointCount = static_cast<int32>(PointTable.size());
				if (PointCount < 2 || PointCount > 256)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> point count must be between 2 and 256"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				TArray<FMetaSoundSweepPoint> Points;
				Points.Reserve(PointCount);
				double TotalDurationSeconds = 0.0;
				for (int32 PointIndex = 1; PointIndex <= PointCount; ++PointIndex)
				{
					const sol::object PointObject = PointTable[PointIndex];
					if (!PointObject.valid() || PointObject.get_type() != sol::type::table)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> points must be a dense ordered array of tables"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const sol::table Point = PointObject.as<sol::table>();
					const sol::optional<double> Rpm = Point.get<sol::optional<double>>("rpm");
					const sol::optional<double> Load = Point.get<sol::optional<double>>("load");
					const sol::optional<double> Duration = Point.get<sol::optional<double>>("duration_seconds");
					if (!Rpm
						|| !Load
						|| !Duration
						|| !IsFiniteInRange(*Rpm, -1000000.0, 1000000.0)
						|| !IsFiniteInRange(*Load, -1000.0, 1000.0)
						|| !IsFiniteInRange(*Duration, 0.02, 5.0))
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] metasound_authoring.render_source_sweep -> point %d requires finite rpm/load and duration_seconds 0.02..5.0"),
							PointIndex));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const std::string DefaultLabel = "point_" + std::to_string(PointIndex);
					const std::string Label = Point.get_or<std::string>("label", DefaultLabel);
					if (Label.empty())
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> labels must be non-empty when provided"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					FMetaSoundSweepPoint Parsed;
					Parsed.Label = UTF8_TO_TCHAR(Label.c_str());
					Parsed.Rpm = static_cast<float>(*Rpm);
					Parsed.Load = static_cast<float>(*Load);
					Parsed.DurationSeconds = *Duration;
					Points.Add(MoveTemp(Parsed));
					TotalDurationSeconds += *Duration;
				}
				if (!IsFiniteInRange(TotalDurationSeconds, 0.04, 30.0))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> total duration must not exceed 30 seconds"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TArray<FName> MeterNames;
				const sol::object MeterObject = Options["meter_outputs"];
				if (MeterObject.valid() && MeterObject.get_type() != sol::type::lua_nil)
				{
					if (MeterObject.get_type() != sol::type::table)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> meter_outputs must be an ordered string array"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const sol::table Meters = MeterObject.as<sol::table>();
					if (Meters.size() > 32)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> meter output count must not exceed 32"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					for (int32 MeterIndex = 1; MeterIndex <= static_cast<int32>(Meters.size()); ++MeterIndex)
					{
						const sol::object NameObject = Meters[MeterIndex];
						if (NameObject.get_type() != sol::type::string)
						{
							Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> meter_outputs must be a dense string array"));
							return sol::make_object(LuaView, sol::lua_nil);
						}
						const FString Name(UTF8_TO_TCHAR(NameObject.as<std::string>().c_str()));
						if (Name.IsEmpty() || MeterNames.Contains(FName(*Name)))
						{
							Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> meter names must be non-empty and unique"));
							return sol::make_object(LuaView, sol::lua_nil);
						}
						MeterNames.Add(FName(*Name));
					}
				}

				const int32 RequestedChannels = Source->GetOutputAudioChannelOrder().Num();
				if (RequestedChannels <= 0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> source has no output audio channels"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Source->InitResources();
				FSoundGeneratorInitParams InitParams;
				InitParams.AudioDeviceID = INDEX_NONE;
				InitParams.AudioComponentId = 0;
				InitParams.SampleRate = static_cast<float>(SampleRate);
				InitParams.AudioMixerNumOutputFrames = BlockFrames;
				InitParams.NumChannels = RequestedChannels;
				InitParams.NumFramesPerCallback = BlockFrames;
				InitParams.InstanceID = FPlatformTime::Cycles64();
				if (InitParams.InstanceID == 0)
				{
					InitParams.InstanceID = 1;
				}
				InitParams.bIsPreviewSound = false;
				InitParams.GraphName = Path;
				InitParams.StartTime = 0.0f;
				ISoundGeneratorPtr Generator = Source->CreateSoundGenerator(InitParams, TArray<FAudioParameter>());
				if (!Generator.IsValid())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> CreateSoundGenerator failed"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				TSharedPtr<Metasound::FMetasoundGenerator, ESPMode::ThreadSafe> MetaGenerator =
					StaticCastSharedPtr<Metasound::FMetasoundGenerator>(Generator);
				if (!MetaGenerator.IsValid())
				{
					Source->OnEndGenerate(Generator);
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> generator is not an FMetasoundGenerator"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> GraphReady =
					MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
				FDelegateHandle GraphSetHandle = MetaGenerator->AddGraphSetCallback(
					Metasound::FOnSetGraph::FDelegate::CreateLambda([GraphReady]()
					{
						GraphReady->store(true, std::memory_order_release);
					}));
				Generator->OnBeginGenerate();
				ON_SCOPE_EXIT
				{
					if (GraphSetHandle.IsValid())
					{
						MetaGenerator->RemoveGraphSetCallback(GraphSetHandle);
					}
					Generator->OnEndGenerate();
					Source->OnEndGenerate(Generator);
				};

				const int32 NumChannels =
#if ENGINE_MAJOR_VERSION > 5 || (ENGINE_MAJOR_VERSION == 5 && ENGINE_MINOR_VERSION >= 8)
					Generator->GetNumChannels();
#else
					MetaGenerator->GetNumChannels();
#endif
				const int32 DesiredSamples = Generator->GetDesiredNumSamplesToRenderPerCallback();
				const int32 BlockSamples = DesiredSamples > 0 ? DesiredSamples : BlockFrames * NumChannels;
				if (NumChannels <= 0 || BlockSamples <= 0 || BlockSamples > 65536)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> generator reported invalid channel or block size"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				TArray<float> Scratch;
				Scratch.SetNumZeroed(BlockSamples);
				const double CompileDeadline = FPlatformTime::Seconds() + CompileTimeoutSeconds;
				while (!GraphReady->load(std::memory_order_acquire) && FPlatformTime::Seconds() < CompileDeadline)
				{
					FMemory::Memzero(Scratch.GetData(), Scratch.Num() * sizeof(float));
					Generator->OnGenerateAudio(Scratch.GetData(), Scratch.Num());
					if (!GraphReady->load(std::memory_order_acquire))
					{
						FPlatformProcess::SleepNoStats(0.005f);
					}
				}
				if (!GraphReady->load(std::memory_order_acquire))
				{
					Session.Log(FString::Printf(
						TEXT("[FAIL] metasound_authoring.render_source_sweep -> graph was not ready within %.2f seconds"),
						CompileTimeoutSeconds));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				if (GraphSetHandle.IsValid())
				{
					MetaGenerator->RemoveGraphSetCallback(GraphSetHandle);
					GraphSetHandle.Reset();
				}
				TOptional<Metasound::TDataWriteReference<float>> RpmInput =
					MetaGenerator->GetInputWriteReference<float>(FName(*RpmInputName));
				TOptional<Metasound::TDataWriteReference<float>> LoadInput =
					MetaGenerator->GetInputWriteReference<float>(FName(*LoadInputName));
				if (!RpmInput.IsSet() || !LoadInput.IsSet())
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> requested float graph inputs are unavailable"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				for (const FName& MeterName : MeterNames)
				{
					if (!MetaGenerator->GetOutputReadReference<float>(MeterName).IsSet())
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] metasound_authoring.render_source_sweep -> requested float meter output '%s' is unavailable"),
							*MeterName.ToString()));
						return sol::make_object(LuaView, sol::lua_nil);
					}
				}

				TArray<float> Rendered;
				const int64 EstimatedTotalFrames = FMath::RoundToInt64(TotalDurationSeconds * SampleRate);
				if (EstimatedTotalFrames <= 0 || EstimatedTotalFrames * NumChannels > MAX_int32)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> requested render is too large"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				Rendered.Reserve(static_cast<int32>(EstimatedTotalFrames * NumChannels));
				sol::table StageMetrics = LuaView.create_table();
				float PreviousStageLast = 0.0f;
				bool bHasPreviousStage = false;
				int64 TotalFrames = 0;
				for (int32 PointIndex = 0; PointIndex < Points.Num(); ++PointIndex)
				{
					const FMetaSoundSweepPoint& Point = Points[PointIndex];
					**RpmInput = Point.Rpm;
					**LoadInput = Point.Load;
					const int64 StageFrames = FMath::Max<int64>(1, FMath::RoundToInt64(Point.DurationSeconds * SampleRate));
					const int64 StageSamples64 = StageFrames * NumChannels;
					if (StageSamples64 > MAX_int32)
					{
						Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> point render is too large"));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					const int32 StageStartSample = Rendered.Num();
					const int32 StageSamples = static_cast<int32>(StageSamples64);
					while (Rendered.Num() - StageStartSample < StageSamples)
					{
						FMemory::Memzero(Scratch.GetData(), Scratch.Num() * sizeof(float));
						const int32 Generated = Generator->OnGenerateAudio(Scratch.GetData(), Scratch.Num());
						if (Generated <= 0)
						{
							Session.Log(FString::Printf(
								TEXT("[FAIL] metasound_authoring.render_source_sweep -> generator stopped at point %d"),
								PointIndex + 1));
							return sol::make_object(LuaView, sol::lua_nil);
						}
						const int32 CopyCount = FMath::Min3(
							Generated,
							Scratch.Num(),
							StageSamples - (Rendered.Num() - StageStartSample));
						Rendered.Append(Scratch.GetData(), CopyCount);
					}

					int32 FiniteSamples = 0;
					int32 NonzeroSamples = 0;
					int32 ChangedFrames = 0;
					int32 PositiveCrossings = 0;
					double SumSquares = 0.0;
					double SumAbsDelta = 0.0;
					float Peak = 0.0f;
					float MaximumAbsDelta = 0.0f;
					constexpr float Epsilon = 1.0e-6f;
					for (int32 RelativeSample = 0; RelativeSample < StageSamples; ++RelativeSample)
					{
						const float Sample = Rendered[StageStartSample + RelativeSample];
						if (FMath::IsFinite(Sample))
						{
							++FiniteSamples;
							const float Magnitude = FMath::Abs(Sample);
							Peak = FMath::Max(Peak, Magnitude);
							SumSquares += static_cast<double>(Sample) * Sample;
							if (Magnitude > Epsilon)
							{
								++NonzeroSamples;
							}
						}
					}
					for (int64 Frame = 1; Frame < StageFrames; ++Frame)
					{
						const float Previous = Rendered[StageStartSample + static_cast<int32>((Frame - 1) * NumChannels)];
						const float Current = Rendered[StageStartSample + static_cast<int32>(Frame * NumChannels)];
						const float Delta = FMath::Abs(Current - Previous);
						SumAbsDelta += Delta;
						MaximumAbsDelta = FMath::Max(MaximumAbsDelta, Delta);
						if (Delta > Epsilon)
						{
							++ChangedFrames;
						}
						if (Previous <= 0.0f && Current > 0.0f)
						{
							++PositiveCrossings;
						}
					}
					const float FirstSample = Rendered[StageStartSample];
					const float LastSample = Rendered[StageStartSample + StageSamples - NumChannels];
					const double Rms = FiniteSamples > 0 ? FMath::Sqrt(SumSquares / FiniteSamples) : 0.0;
					const double EstimatedFrequency = PositiveCrossings / (static_cast<double>(StageFrames) / SampleRate);
					const double MeanAbsDelta = StageFrames > 1 ? SumAbsDelta / (StageFrames - 1) : 0.0;
					const double BoundaryJump = bHasPreviousStage ? FMath::Abs(FirstSample - PreviousStageLast) : 0.0;
					if (FiniteSamples != StageSamples || NonzeroSamples == 0 || Peak <= Epsilon || Rms <= Epsilon)
					{
						Session.Log(FString::Printf(
							TEXT("[FAIL] metasound_authoring.render_source_sweep -> point %d output is silent or non-finite"),
							PointIndex + 1));
						return sol::make_object(LuaView, sol::lua_nil);
					}
					sol::table Stage = LuaView.create_table();
					Stage["index"] = PointIndex + 1;
					Stage["label"] = TCHAR_TO_UTF8(*Point.Label);
					Stage["rpm"] = Point.Rpm;
					Stage["load"] = Point.Load;
					Stage["start_frame"] = TotalFrames;
					Stage["frame_count"] = StageFrames;
					Stage["duration_seconds"] = Point.DurationSeconds;
					Stage["finite_samples"] = FiniteSamples;
					Stage["nonzero_samples"] = NonzeroSamples;
					Stage["changed_frames"] = ChangedFrames;
					Stage["peak"] = Peak;
					Stage["rms"] = Rms;
					Stage["estimated_frequency_hz"] = EstimatedFrequency;
					Stage["boundary_jump"] = BoundaryJump;
					Stage["mean_abs_delta"] = MeanAbsDelta;
					Stage["max_abs_delta"] = MaximumAbsDelta;
					sol::table Meters = LuaView.create_table();
					for (int32 MeterIndex = 0; MeterIndex < MeterNames.Num(); ++MeterIndex)
					{
						const TOptional<Metasound::TDataReadReference<float>> Meter =
							MetaGenerator->GetOutputReadReference<float>(MeterNames[MeterIndex]);
						if (!Meter.IsSet() || !FMath::IsFinite(**Meter))
						{
							Session.Log(FString::Printf(
								TEXT("[FAIL] metasound_authoring.render_source_sweep -> meter '%s' became unavailable or non-finite"),
								*MeterNames[MeterIndex].ToString()));
							return sol::make_object(LuaView, sol::lua_nil);
						}
						Meters[TCHAR_TO_UTF8(*MeterNames[MeterIndex].ToString())] = **Meter;
					}
					Stage["meters"] = Meters;
					StageMetrics[PointIndex + 1] = Stage;
					PreviousStageLast = LastSample;
					bHasPreviousStage = true;
					TotalFrames += StageFrames;
				}

				int32 OverallFinite = 0;
				int32 OverallNonzero = 0;
				double OverallSquares = 0.0;
				float OverallPeak = 0.0f;
				for (const float Sample : Rendered)
				{
					if (!FMath::IsFinite(Sample))
					{
						continue;
					}
					++OverallFinite;
					const float Magnitude = FMath::Abs(Sample);
					OverallPeak = FMath::Max(OverallPeak, Magnitude);
					OverallSquares += static_cast<double>(Sample) * Sample;
					if (Magnitude > 1.0e-6f)
					{
						++OverallNonzero;
					}
				}
				if (OverallFinite != Rendered.Num() || OverallNonzero == 0)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> aggregate output is silent or non-finite"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const double OverallRms = FMath::Sqrt(OverallSquares / OverallFinite);
				TArray<int16> Pcm;
				Pcm.SetNumUninitialized(Rendered.Num());
				for (int32 Index = 0; Index < Rendered.Num(); ++Index)
				{
					Pcm[Index] = static_cast<int16>(FMath::RoundToInt(
						FMath::Clamp(Rendered[Index], -1.0f, 1.0f) * 32767.0f));
				}
				TArray<uint8> WaveData;
				SerializeWaveFile(
					WaveData,
					reinterpret_cast<const uint8*>(Pcm.GetData()),
					Pcm.Num() * sizeof(int16),
					NumChannels,
					SampleRate);
				const int32 PcmDataBytes = Pcm.Num() * sizeof(int16);
				if (WaveData.Num() != PcmDataBytes + 44)
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> serialized WAV size is invalid"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const FString OutputDirectory = FPaths::Combine(
					FPaths::ProjectSavedDir(),
					TEXT("NeoStackAI"),
					TEXT("MetaSound"));
				if (!IFileManager::Get().MakeDirectory(*OutputDirectory, true))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> could not create output directory"));
					return sol::make_object(LuaView, sol::lua_nil);
				}
				const FString OutputPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
					OutputDirectory,
					FString::Printf(
						TEXT("%s_Sweep_%s.wav"),
						*Source->GetName(),
						*FGuid::NewGuid().ToString(EGuidFormats::Digits))));
				if (!FFileHelper::SaveArrayToFile(WaveData, *OutputPath))
				{
					Session.Log(TEXT("[FAIL] metasound_authoring.render_source_sweep -> could not write WAV file"));
					return sol::make_object(LuaView, sol::lua_nil);
				}

				sol::table Proof = LuaView.create_table();
				Proof["wav_path"] = TCHAR_TO_UTF8(*OutputPath);
				Proof["sample_rate"] = SampleRate;
				Proof["channels"] = NumChannels;
				Proof["point_count"] = Points.Num();
				Proof["ordered"] = true;
				Proof["single_generator"] = true;
				Proof["frame_count"] = TotalFrames;
				Proof["sample_count"] = Rendered.Num();
				Proof["finite_samples"] = OverallFinite;
				Proof["nonzero_samples"] = OverallNonzero;
				Proof["peak"] = OverallPeak;
				Proof["rms"] = OverallRms;
				Proof["wav_byte_count"] = WaveData.Num();
				Proof["stage_metrics"] = StageMetrics;
				Session.Log(FString::Printf(
					TEXT("[OK] metasound_authoring.render_source_sweep('%s') -> %d ordered points, %lld frames, peak=%.6f, rms=%.6f, '%s'"),
					*Path,
					Points.Num(),
					TotalFrames,
					OverallPeak,
					OverallRms,
					*OutputPath));
				return sol::make_object(LuaView, Proof);
			};

			return Api;
		});
	}
}

class FNSAI_MetaSoundModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		NeoAssetTypeAliases::RegisterAliases(BuildMetaSoundAssetAliases());

		FNeoStackExtensionRegistrar& Registrar = FNeoStackExtensionRegistrar::Get();
		Registrar.RegisterExtension(BuildMetaSoundDescriptor());
		Registrar.RegisterLuaBinding(
			MetaSoundExtensionId,
			TEXT("MetaSound"),
			{
				{ TEXT("metasound_authoring()"), TEXT("Return MetaSound builder authoring helpers."), TEXT("table") },
				{ TEXT("metasound_authoring():build_source(path, opts)"), TEXT("Build a MetaSound Source asset through UMetaSoundSourceBuilder and UMetaSoundEditorSubsystem."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():build_layered_source(path, opts)"), TEXT("Build a configurable stereo dual-layer MetaSound Source with smoothed RPM/load controls, equal-power crossfade, limiter, and float meter outputs."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():build_preset(path, source_path, opts)"), TEXT("Build a MetaSound Source preset and override finite float graph-input defaults without mutating the referenced source."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():build_patch(path, opts)"), TEXT("Build a MetaSound Patch asset through UMetaSoundPatchBuilder and UMetaSoundEditorSubsystem."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():render_source(path, opts?)"), TEXT("Render a MetaSound Source through its UE sound generator, reject silent/non-finite output, write a WAV, and return measured DSP metrics."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():render_source_sweep(path, opts)"), TEXT("Drive two float inputs across an ordered point array on one MetaSound generator, write one WAV, and return per-point DSP and requested meter evidence."), TEXT("table or nil") },
				{ TEXT("metasound_authoring():info(path)"), TEXT("Inspect serialized MetaSound frontend document state."), TEXT("table or nil") }
			},
			FLuaBindingFunc::CreateStatic(&BindMetaSoundLua));
	}

	virtual void ShutdownModule() override
	{
		FNeoStackExtensionRegistrar::Get().UnregisterAllForExtension(MetaSoundExtensionId);
		NeoAssetTypeAliases::UnregisterAliases(BuildMetaSoundAssetAliasNames());
	}
};

IMPLEMENT_MODULE(FNSAI_MetaSoundModule, NSAI_MetaSound_Integration)

#else
#include "Modules/ModuleManager.h"
class FNSAIMetaSoundIntegrationUnavailableModule : public IModuleInterface {};
IMPLEMENT_MODULE(FNSAIMetaSoundIntegrationUnavailableModule, NSAI_MetaSound_Integration)
#endif
