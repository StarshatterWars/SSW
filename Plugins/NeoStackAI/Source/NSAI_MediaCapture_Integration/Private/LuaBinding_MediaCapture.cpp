#ifndef WITH_NSAI_MEDIACAPTURE_INTEGRATION
#define WITH_NSAI_MEDIACAPTURE_INTEGRATION 0
#endif
#if WITH_NSAI_MEDIACAPTURE_INTEGRATION
// Copyright 2025-2026 Betide Studio. All Rights Reserved.
//
// media_capture_* verbs over UMediaOutput / UMediaCapture.
//
// Engine surfaces (Engine/Plugins/Media/MediaIOFramework/Source/MediaIOCore/Public):
//   MediaOutput.h:44-68        UMediaOutput (NumberOfTextureBuffers, CreateMediaCapture, Validate)
//   MediaCapture.h:72-90       EMediaCaptureState; :177-267 FMediaCaptureOptions (UPROPERTYs staged by reflection)
//   MediaCapture.h:347-438     CaptureActiveSceneViewport, CaptureTextureRenderTarget2D, CaptureMediaTexture (5.8),
//                              UpdateTextureRenderTarget2D, StopCapture, GetState, GetDesiredSize, GetDesiredPixelFormat, HasFinishedProcessing
//   MediaCapture.h:451         OnStateChangedNative (subscribed by MediaCaptureJobs.cpp)
//   FileMediaOutput.h:30-85    UFileMediaOutput (WriteOptions, FilePath, BaseFileName, bOverridePixelFormat/DesiredPixelFormat)
//   FileMediaOutput.cpp:21-47  Validate rejects an empty FilePath, the 10-bit back-buffer format and non-EXR float output;
//                              the create verb therefore defaults bOverridePixelFormat=true / B8G8R8A8.
//
// Capture start/stop is runtime state, not undoable: nothing here opens a transaction.

#include "MediaCaptureExtensionBinding.h"
#include "MediaCaptureJobs.h"

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaPropertyTable.h"
#include "Lua/LuaStr.h"
#include <sol/sol.hpp>

#include "Misc/EngineVersionComparison.h"
#include "Misc/Paths.h"
#include "Engine/TextureRenderTarget2D.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "PixelFormat.h"

#include "MediaOutput.h"
#include "MediaCapture.h"
#include "FileMediaOutput.h"
#include "MediaTexture.h"

// ─── Documentation ───

static TArray<FLuaFunctionDoc> MediaCaptureDocs = {
	{ TEXT("media_capture_support()"), TEXT("Capability probe for the MediaIOFramework capture surface"), TEXT("{ok, available, plugin_enabled, engine_version, reason, features}") },
	{ TEXT("media_capture_list_outputs(filter?)"), TEXT("Non-abstract UMediaOutput classes (FileMediaOutput is always present when MediaIOFramework is on)"), TEXT("{items={{class,path,module}}, count}") },
	{ TEXT("media_capture_create_output(class, opts?)"), TEXT("Create a transient, rooted UMediaOutput. opts={properties={FilePath=\"C:/dir\", BaseFileName=, WriteOptions={Format=\"PNG\"|\"JPEG\"|\"BMP\"|\"EXR\", CompressionQuality=, bOverwriteFile=, bAsync=}, bOverrideDesiredSize=, DesiredSize={X=,Y=}, bOverridePixelFormat=, DesiredPixelFormat=\"B8G8R8A8\"|\"FloatRGBA\", NumberOfTextureBuffers=}, validate=true}. Properties are staged on a probe first; the whole call is refused on a bad key"), TEXT("output handle or {ok=false,error}") },
	{ TEXT("media_capture_outputs()"), TEXT("Registered output ids and classes"), TEXT("{items={{id,class,name,valid}}, count}") },
	{ TEXT("output:info()"), TEXT("Class, name, validity, requested size/pixel format and reflected properties"), TEXT("table") },
	{ TEXT("output:configure({properties=})"), TEXT("Validate-then-apply reflected property writes on the output"), TEXT("true or {ok=false,error}") },
	{ TEXT("output:validate()"), TEXT("UMediaOutput::Validate"), TEXT("{ok, reason}") },
	{ TEXT("output:release()"), TEXT("Drop the registry's strong reference (refused while a capture uses it)"), TEXT("true or {ok=false,error}") },
	{ TEXT("media_capture_start(output, source, opts?)"), TEXT("Start a capture. output = handle or id; source = {render_target=asset_path} | {active_viewport=true} | {media_texture=asset_path (5.8+), rotation=, scale={x=,y=}}; opts = FMediaCaptureOptions keys: crop, custom_capture_point={x=,y=}, resize_method, convert_to_desired_pixel_format, force_alpha_to_one, autostop_on_capture, number_of_frames_to_capture, capture_phase, overrun_action, apply_linear_to_srgb, disable_editor_sprites (5.8), skip_frame_when_running_expensive_tasks, auto_restart_on_source_size_change"), TEXT("job id (>0) or {ok=false,error}") },
	{ TEXT("media_capture_status(id)"), TEXT("State (Error|Capturing|Preparing|StopRequested|Stopped), finished, has_finished_processing, desired size, pixel format, output, source, elapsed_seconds, state_changes, error"), TEXT("table or {ok=false,error}") },
	{ TEXT("media_capture_stop(id, allow_pending?)"), TEXT("UMediaCapture::StopCapture(bAllowPendingFrameToBeProcess); refused for unknown or finished jobs"), TEXT("true or {ok=false,error}") },
	{ TEXT("media_capture_update_target(id, render_target_path)"), TEXT("UMediaCapture::UpdateTextureRenderTarget2D on a running render-target capture"), TEXT("true or {ok=false,error}") },
	{ TEXT("media_capture_jobs()"), TEXT("All retained capture jobs (running and recently finished)"), TEXT("{items={status...}, total, running, available}") },
};

namespace
{
	std::string ToStd(const FString& S) { return NeoLuaStr::ToStdString(S); }

	/** Defined below; used by both the handle's configure and the create verb. */
	sol::table NormalizeOutputProps(sol::state_view& Lua, const sol::table& Props);

	sol::object McFail(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error, bool bUnsupported = false)
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = ToStd(Error);
		if (bUnsupported) T["supported"] = false;
		return sol::make_object(Lua, T);
	}

	UClass* ResolveMediaOutputClass(const FString& InName)
	{
		FString Name = InName;
		Name.TrimStartAndEndInline();
		if (Name.IsEmpty()) return nullptr;
		if (Name.StartsWith(TEXT("/Script/")))
		{
			UClass* Found = FindObject<UClass>(nullptr, *Name);
			return (Found && Found->IsChildOf(UMediaOutput::StaticClass())) ? Found : nullptr;
		}
		const FString Bare = Name.StartsWith(TEXT("U")) ? Name.Mid(1) : Name;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(UMediaOutput::StaticClass())) continue;
			if (It->GetName() == Name || It->GetName() == Bare) return *It;
		}
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(UMediaOutput::StaticClass()) || It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
			if (It->GetName().Contains(Bare)) return *It;
		}
		return nullptr;
	}

	/** Stage Props on a probe of Class copied from Template; refuse on any error or unknown key. */
	bool StageOutputProperties(UClass* Class, UObject* Template, const sol::table& Props, FString& OutError)
	{
		UObject* Probe = NewObject<UObject>(GetTransientPackage(), Class, NAME_None, RF_Transient, Template);
		if (!Probe)
		{
			OutError = TEXT("could not create a probe output for validation");
			return false;
		}
		TArray<FString> Warnings;
		FString Error;
		const bool bOk = NeoLuaProperty::ApplyTable(Probe, Props, Error, &Warnings);
		Probe->MarkAsGarbage();
		if (!bOk)
		{
			OutError = Error.IsEmpty() ? TEXT("no property could be applied") : Error;
			return false;
		}
		if (Warnings.Num() > 0)
		{
			OutError = FString::Join(Warnings, TEXT("; "));
			return false;
		}
		return true;
	}

	sol::table OutputInfo(sol::state_view& Lua, int32 Id, UMediaOutput* Output)
	{
		sol::table T = Lua.create_table();
		T["id"] = Id;
		if (!Output)
		{
			T["valid"] = false;
			T["error"] = std::string("output no longer valid");
			return T;
		}
		T["class"] = ToStd(Output->GetClass()->GetName());
		T["name"] = ToStd(Output->GetName());
		FString Reason;
		const bool bValid = Output->Validate(Reason);
		T["valid"] = bValid;
		T["failure_reason"] = ToStd(Reason);
		const FIntPoint Requested = Output->GetRequestedSize();
		if (Requested == UMediaOutput::RequestCaptureSourceSize)
		{
			T["requested_size"] = std::string("source");
		}
		else
		{
			sol::table Size = Lua.create_table();
			Size["x"] = Requested.X;
			Size["y"] = Requested.Y;
			T["requested_size"] = Size;
		}
		T["requested_pixel_format"] = ToStd(FString(GetPixelFormatString(Output->GetRequestedPixelFormat())));
		T["texture_buffers"] = Output->NumberOfTextureBuffers;
		if (const UFileMediaOutput* File = Cast<UFileMediaOutput>(Output))
		{
			T["directory"] = ToStd(File->FilePath.Path);
			T["base_file_name"] = ToStd(File->BaseFileName);
		}
		T["properties"] = NeoLuaProperty::ReadAsTable(Output, Lua);
		return T;
	}

	sol::table BuildOutputHandle(sol::state_view& Lua, int32 OutputId, FLuaSessionData& Session)
	{
		sol::table H = Lua.create_table();
		H["id"] = OutputId;
		if (UMediaOutput* Output = NSAIMediaCaptureJobs::FindOutput(OutputId))
		{
			H["class"] = ToStd(Output->GetClass()->GetName());
		}
		H.set_function("help", [](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return sol::make_object(L, std::string("info(); configure({properties={...}}); validate(); release(); pass the handle (or .id) to media_capture_start"));
		});
		H.set_function("info", [OutputId](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			return sol::make_object(L, OutputInfo(L, OutputId, NSAIMediaCaptureJobs::FindOutput(OutputId)));
		});
		H.set_function("validate", [OutputId](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			sol::table T = L.create_table();
			UMediaOutput* Output = NSAIMediaCaptureJobs::FindOutput(OutputId);
			if (!Output) { T["ok"] = false; T["reason"] = std::string("output no longer valid"); return sol::make_object(L, T); }
			FString Reason;
			T["ok"] = Output->Validate(Reason);
			T["reason"] = ToStd(Reason);
			return sol::make_object(L, T);
		});
		H.set_function("configure", [OutputId, &Session](sol::table, sol::table Opts, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			UMediaOutput* Output = NSAIMediaCaptureJobs::FindOutput(OutputId);
			if (!Output) return McFail(L, Session, TEXT("output:configure"), TEXT("output no longer valid"));
			sol::optional<sol::table> RawProps = Opts.get<sol::optional<sol::table>>("properties");
			if (!RawProps.has_value()) return McFail(L, Session, TEXT("output:configure"), TEXT("opts.properties is required"));
			const sol::table Props = NormalizeOutputProps(L, *RawProps);
			FString StageError;
			if (!StageOutputProperties(Output->GetClass(), Output, Props, StageError))
			{
				return McFail(L, Session, TEXT("output:configure"), FString::Printf(TEXT("properties refused: %s"), *StageError));
			}
			FString Error;
			TArray<FString> Warnings;
			if (!NeoLuaProperty::ApplyTable(Output, Props, Error, &Warnings) || Warnings.Num() > 0)
			{
				return McFail(L, Session, TEXT("output:configure"), FString::Printf(TEXT("properties failed on the real output: %s %s"), *Error, *FString::Join(Warnings, TEXT("; "))));
			}
			Session.Log(FString::Printf(TEXT("[OK] output:configure -> %s"), *Output->GetName()));
			return sol::make_object(L, true);
		});
		H.set_function("release", [OutputId, &Session](sol::table, sol::this_state S) -> sol::object
		{
			sol::state_view L(S);
			FString Error;
			if (!NSAIMediaCaptureJobs::ReleaseOutput(OutputId, Error)) return McFail(L, Session, TEXT("output:release"), Error);
			Session.Log(FString::Printf(TEXT("[OK] output:release -> %d"), OutputId));
			return sol::make_object(L, true);
		});
		return H;
	}

	sol::table SnapshotTable(sol::state_view& Lua, const NSAIMediaCaptureJobs::FJobSnapshot& S)
	{
		sol::table T = Lua.create_table();
		T["ok"] = true;
		T["id"] = S.Id;
		T["state"] = ToStd(S.State);
		T["finished"] = S.bFinished;
		T["has_finished_processing"] = S.bHasFinishedProcessing;
		T["capture_alive"] = S.bCaptureAlive;
		sol::table Size = Lua.create_table();
		Size["x"] = S.DesiredSize.X;
		Size["y"] = S.DesiredSize.Y;
		T["desired_size"] = Size;
		T["pixel_format"] = ToStd(S.PixelFormat);
		T["output_name"] = ToStd(S.OutputName);
		T["output_class"] = ToStd(S.OutputClass);
		T["output_id"] = S.OutputId;
		T["output_directory"] = ToStd(S.OutputDirectory);
		T["source"] = ToStd(S.Source);
		T["elapsed_seconds"] = S.ElapsedSeconds;
		T["state_changes"] = S.StateChanges;
		if (!S.Error.IsEmpty()) T["error"] = ToStd(S.Error);
		return T;
	}

	struct FOptionKey { const TCHAR* Lua; const TCHAR* Property; };
	const FOptionKey OptionKeys[] = {
		{ TEXT("crop"), TEXT("Crop") },
		{ TEXT("custom_capture_point"), TEXT("CustomCapturePoint") },
		{ TEXT("resize_method"), TEXT("ResizeMethod") },
		{ TEXT("convert_to_desired_pixel_format"), TEXT("bConvertToDesiredPixelFormat") },
		{ TEXT("force_alpha_to_one"), TEXT("bForceAlphaToOneOnConversion") },
		{ TEXT("autostop_on_capture"), TEXT("bAutostopOnCapture") },
		{ TEXT("number_of_frames_to_capture"), TEXT("NumberOfFramesToCapture") },
		{ TEXT("capture_phase"), TEXT("CapturePhase") },
		{ TEXT("overrun_action"), TEXT("OverrunAction") },
		{ TEXT("apply_linear_to_srgb"), TEXT("bApplyLinearToSRGBConversion") },
		{ TEXT("disable_editor_sprites"), TEXT("bDisableEditorSpritesDuringCapture") },
		{ TEXT("skip_frame_when_running_expensive_tasks"), TEXT("bSkipFrameWhenRunningExpensiveTasks") },
		{ TEXT("auto_restart_on_source_size_change"), TEXT("bAutoRestartOnSourceSizeChange") },
	};

	/** Stage FMediaCaptureOptions from a Lua table; refuse the whole call on the first unknown key or bad value. */
	bool StageCaptureOptions(sol::optional<sol::table> OptsIn, FMediaCaptureOptions& Out, FString& OutError)
	{
		if (!OptsIn.has_value())
		{
			return true;
		}
		UScriptStruct* Struct = FMediaCaptureOptions::StaticStruct();
		for (const auto& Pair : *OptsIn)
		{
			if (!Pair.first.is<std::string>())
			{
				OutError = TEXT("option keys must be strings");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			FString PropertyName = Key;
			for (const FOptionKey& Map : OptionKeys)
			{
				if (Key.Equals(Map.Lua, ESearchCase::IgnoreCase)) { PropertyName = Map.Property; break; }
			}
			FProperty* Prop = Struct->FindPropertyByName(*PropertyName);
			if (!Prop)
			{
				OutError = FString::Printf(TEXT("unknown capture option '%s' (this engine's FMediaCaptureOptions has no %s)"), *Key, *PropertyName);
				return false;
			}
			if (PropertyName == TEXT("CustomCapturePoint"))
			{
				if (!Pair.second.is<sol::table>())
				{
					OutError = TEXT("custom_capture_point must be {x=,y=}");
					return false;
				}
				sol::table Point = Pair.second.as<sol::table>();
				sol::optional<int32> X = Point.get<sol::optional<int32>>("x");
				sol::optional<int32> Y = Point.get<sol::optional<int32>>("y");
				if (!X.has_value() || !Y.has_value() || *X < 0 || *Y < 0)
				{
					OutError = TEXT("custom_capture_point needs non-negative x and y");
					return false;
				}
				Out.CustomCapturePoint = FIntPoint(*X, *Y);
				continue;
			}
			FString Error;
			if (!NeoLuaProperty::ApplySolValueToProperty(Prop, &Out, nullptr, Pair.second, Error))
			{
				OutError = FString::Printf(TEXT("capture option '%s': %s"), *Key, *Error);
				return false;
			}
		}
		if (Out.bAutostopOnCapture && Out.NumberOfFramesToCapture <= 0)
		{
			OutError = TEXT("autostop_on_capture needs number_of_frames_to_capture > 0");
			return false;
		}
		return true;
	}

	/** Shallow copy of Props where a bare FilePath string becomes {Path=...} (FDirectoryPath is a struct). */
	sol::table NormalizeOutputProps(sol::state_view& Lua, const sol::table& Props)
	{
		sol::table Copy = Lua.create_table();
		for (const auto& Pair : Props)
		{
			if (Pair.first.is<std::string>() && Pair.first.as<std::string>() == "FilePath" && Pair.second.is<std::string>())
			{
				sol::table Dir = Lua.create_table();
				Dir["Path"] = Pair.second.as<std::string>();
				Copy["FilePath"] = Dir;
				continue;
			}
			Copy[Pair.first] = Pair.second;
		}
		return Copy;
	}

	int32 ResolveOutputArgument(sol::object Arg)
	{
		if (Arg.is<int32>()) return Arg.as<int32>();
		if (Arg.is<sol::table>())
		{
			sol::optional<int32> Id = Arg.as<sol::table>().get<sol::optional<int32>>("id");
			return Id.value_or(0);
		}
		return 0;
	}

	FString NormalizeAssetPath(const FString& In)
	{
		FString Path = In;
		Path.TrimStartAndEndInline();
		if (!Path.IsEmpty() && !Path.StartsWith(TEXT("/"))) Path = TEXT("/Game/") + Path;
		return Path;
	}
}

// ─── Binding ───

static void BindMediaCapture(sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("media_capture_support", [](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table T = L.create_table();
		T["ok"] = true;
		T["available"] = NSAIMediaCaptureJobs::IsSupported();
		T["plugin_enabled"] = true;
		T["engine_version"] = ToStd(FString::Printf(TEXT("%d.%d.%d"), ENGINE_MAJOR_VERSION, ENGINE_MINOR_VERSION, ENGINE_PATCH_VERSION));
		T["reason"] = std::string("");
		sol::table Features = L.create_table();
		Features["render_target"] = true;
		Features["active_viewport"] = true;
		Features["media_texture"] = !UE_VERSION_OLDER_THAN(5, 8, 0);
		Features["disable_editor_sprites"] = FMediaCaptureOptions::StaticStruct()->FindPropertyByName(TEXT("bDisableEditorSpritesDuringCapture")) != nullptr;
		T["features"] = Features;
		return sol::make_object(L, T);
	});

	Lua.set_function("media_capture_list_outputs", [](sol::optional<std::string> Filter, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		const FString FilterStr = Filter.has_value() ? NeoLuaStr::ToFString(*Filter) : FString();
		sol::table Result = L.create_table();
		sol::table Items = L.create_table();
		int32 Index = 1;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (!It->IsChildOf(UMediaOutput::StaticClass()) || It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)) continue;
			if (!FilterStr.IsEmpty() && !It->GetName().Contains(FilterStr)) continue;
			sol::table Entry = L.create_table();
			Entry["class"] = ToStd(It->GetName());
			Entry["path"] = ToStd(It->GetPathName());
			Entry["module"] = ToStd(It->GetOutermost()->GetName());
			Items[Index++] = Entry;
		}
		Result["items"] = Items;
		Result["count"] = Index - 1;
		return sol::make_object(L, Result);
	});

	Lua.set_function("media_capture_create_output", [&Session](const std::string& ClassName, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		UClass* OutputClass = ResolveMediaOutputClass(NeoLuaStr::ToFString(ClassName));
		if (!OutputClass) return McFail(L, Session, TEXT("media_capture_create_output"), FString::Printf(TEXT("media output class not found: %s (see media_capture_list_outputs)"), *NeoLuaStr::ToFString(ClassName)));
		if (OutputClass->HasAnyClassFlags(CLASS_Abstract)) return McFail(L, Session, TEXT("media_capture_create_output"), FString::Printf(TEXT("class %s is abstract"), *OutputClass->GetName()));

		sol::optional<sol::table> Props;
		bool bValidate = true;
		if (OptsIn.has_value())
		{
			if (sol::optional<sol::table> RawProps = OptsIn->get<sol::optional<sol::table>>("properties"))
			{
				Props = NormalizeOutputProps(L, *RawProps);
			}
			bValidate = OptsIn->get_or("validate", true);
		}

		// Template with NeoStack defaults so UFileMediaOutput::Validate passes with a 10-bit back buffer (FileMediaOutput.cpp:34-38).
		UMediaOutput* Template = NewObject<UMediaOutput>(GetTransientPackage(), OutputClass, NAME_None, RF_Transient);
		if (!Template) return McFail(L, Session, TEXT("media_capture_create_output"), TEXT("NewObject failed"));
		if (UFileMediaOutput* FileTemplate = Cast<UFileMediaOutput>(Template))
		{
			FileTemplate->bOverridePixelFormat = true;
			FileTemplate->DesiredPixelFormat = EFileMediaOutputPixelFormat::B8G8R8A8;
		}
		if (Props.has_value())
		{
			FString StageError;
			if (!StageOutputProperties(OutputClass, Template, *Props, StageError))
			{
				Template->MarkAsGarbage();
				return McFail(L, Session, TEXT("media_capture_create_output"), FString::Printf(TEXT("properties refused: %s"), *StageError));
			}
			FString Error;
			TArray<FString> Warnings;
			if (!NeoLuaProperty::ApplyTable(Template, *Props, Error, &Warnings) || Warnings.Num() > 0)
			{
				Template->MarkAsGarbage();
				return McFail(L, Session, TEXT("media_capture_create_output"), FString::Printf(TEXT("properties failed: %s %s"), *Error, *FString::Join(Warnings, TEXT("; "))));
			}
		}
		if (bValidate)
		{
			FString Reason;
			if (!Template->Validate(Reason))
			{
				Template->MarkAsGarbage();
				return McFail(L, Session, TEXT("media_capture_create_output"), FString::Printf(TEXT("output failed validation: %s (pass validate=false to keep it anyway)"), *Reason));
			}
		}
		const int32 Id = NSAIMediaCaptureJobs::RegisterOutput(Template);
		if (Id <= 0)
		{
			Template->MarkAsGarbage();
			return McFail(L, Session, TEXT("media_capture_create_output"), TEXT("output registry is full; release unused outputs first"));
		}
		Session.Log(FString::Printf(TEXT("[OK] media_capture_create_output -> #%d %s"), Id, *OutputClass->GetName()));
		return sol::make_object(L, BuildOutputHandle(L, Id, Session));
	});

	Lua.set_function("media_capture_outputs", [](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table Result = L.create_table();
		sol::table Items = L.create_table();
		int32 Index = 1;
		for (int32 Id : NSAIMediaCaptureJobs::ListOutputIds())
		{
			UMediaOutput* Output = NSAIMediaCaptureJobs::FindOutput(Id);
			sol::table Entry = L.create_table();
			Entry["id"] = Id;
			if (Output)
			{
				Entry["class"] = ToStd(Output->GetClass()->GetName());
				Entry["name"] = ToStd(Output->GetName());
				FString Reason;
				Entry["valid"] = Output->Validate(Reason);
			}
			Items[Index++] = Entry;
		}
		Result["items"] = Items;
		Result["count"] = Index - 1;
		return sol::make_object(L, Result);
	});

	Lua.set_function("media_capture_start", [&Session](sol::object OutputArg, sol::table SourceTable, sol::optional<sol::table> OptsIn, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		const int32 OutputId = ResolveOutputArgument(OutputArg);
		if (OutputId <= 0) return McFail(L, Session, TEXT("media_capture_start"), TEXT("output must be an output handle or id from media_capture_create_output"));
		if (!NSAIMediaCaptureJobs::FindOutput(OutputId)) return McFail(L, Session, TEXT("media_capture_start"), FString::Printf(TEXT("unknown output id %d"), OutputId));

		NSAIMediaCaptureJobs::FStartSource Source;
		sol::optional<std::string> RTPath = SourceTable.get<sol::optional<std::string>>("render_target");
		sol::optional<bool> ActiveViewport = SourceTable.get<sol::optional<bool>>("active_viewport");
		sol::optional<std::string> MediaTexturePath = SourceTable.get<sol::optional<std::string>>("media_texture");
		const int32 SourceCount = (RTPath.has_value() ? 1 : 0) + (ActiveViewport.value_or(false) ? 1 : 0) + (MediaTexturePath.has_value() ? 1 : 0);
		if (SourceCount != 1) return McFail(L, Session, TEXT("media_capture_start"), TEXT("source must be exactly one of {render_target=path}, {active_viewport=true}, {media_texture=path}"));
		if (RTPath.has_value())
		{
			const FString Path = NormalizeAssetPath(NeoLuaStr::ToFString(*RTPath));
			UTextureRenderTarget2D* RT = LoadObject<UTextureRenderTarget2D>(nullptr, *Path);
			if (!RT) return McFail(L, Session, TEXT("media_capture_start"), FString::Printf(TEXT("render target not found: %s"), *Path));
			Source.Kind = NSAIMediaCaptureJobs::ESourceKind::RenderTarget;
			Source.RenderTarget = RT;
			Source.Description = RT->GetPathName();
		}
		else if (MediaTexturePath.has_value())
		{
#if !UE_VERSION_OLDER_THAN(5, 8, 0)
			const FString Path = NormalizeAssetPath(NeoLuaStr::ToFString(*MediaTexturePath));
			UMediaTexture* Texture = LoadObject<UMediaTexture>(nullptr, *Path);
			if (!Texture) return McFail(L, Session, TEXT("media_capture_start"), FString::Printf(TEXT("media texture not found: %s"), *Path));
			Source.Kind = NSAIMediaCaptureJobs::ESourceKind::MediaTexture;
			Source.MediaTexture = Texture;
			Source.Description = Texture->GetPathName();
			Source.Rotation = static_cast<float>(SourceTable.get_or("rotation", 0.0));
			if (sol::optional<sol::table> Scale = SourceTable.get<sol::optional<sol::table>>("scale"))
			{
				Source.Scale = FVector2f(static_cast<float>(Scale->get_or("x", 1.0)), static_cast<float>(Scale->get_or("y", 1.0)));
			}
#else
			return McFail(L, Session, TEXT("media_capture_start"), TEXT("unsupported: media_texture sources need UE 5.8+ (UMediaCapture::CaptureMediaTexture)"), true);
#endif
		}
		else
		{
			Source.Kind = NSAIMediaCaptureJobs::ESourceKind::ActiveViewport;
			Source.Description = TEXT("active_viewport");
		}

		FMediaCaptureOptions Options;
		FString OptionsError;
		if (!StageCaptureOptions(OptsIn, Options, OptionsError)) return McFail(L, Session, TEXT("media_capture_start"), OptionsError);

		FString Error;
		const int32 JobId = NSAIMediaCaptureJobs::Start(OutputId, Source, Options, Error);
		if (JobId <= 0) return McFail(L, Session, TEXT("media_capture_start"), Error);
		Session.Log(FString::Printf(TEXT("[OK] media_capture_start -> job #%d (%s)"), JobId, *Source.Description));
		return sol::make_object(L, JobId);
	});

	Lua.set_function("media_capture_status", [&Session](int32 JobId, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		NSAIMediaCaptureJobs::FJobSnapshot Snapshot;
		if (!NSAIMediaCaptureJobs::GetSnapshot(JobId, Snapshot)) return McFail(L, Session, TEXT("media_capture_status"), FString::Printf(TEXT("unknown capture job id %d"), JobId));
		return sol::make_object(L, SnapshotTable(L, Snapshot));
	});

	Lua.set_function("media_capture_stop", [&Session](int32 JobId, sol::optional<bool> AllowPending, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		FString Error;
		if (!NSAIMediaCaptureJobs::Stop(JobId, AllowPending.value_or(true), Error)) return McFail(L, Session, TEXT("media_capture_stop"), Error);
		Session.Log(FString::Printf(TEXT("[OK] media_capture_stop -> job #%d"), JobId));
		return sol::make_object(L, true);
	});

	Lua.set_function("media_capture_update_target", [&Session](int32 JobId, const std::string& RTPath, sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		const FString Path = NormalizeAssetPath(NeoLuaStr::ToFString(RTPath));
		UTextureRenderTarget2D* RT = LoadObject<UTextureRenderTarget2D>(nullptr, *Path);
		if (!RT) return McFail(L, Session, TEXT("media_capture_update_target"), FString::Printf(TEXT("render target not found: %s"), *Path));
		FString Error;
		if (!NSAIMediaCaptureJobs::UpdateRenderTarget(JobId, RT, Error)) return McFail(L, Session, TEXT("media_capture_update_target"), Error);
		Session.Log(FString::Printf(TEXT("[OK] media_capture_update_target -> job #%d uses %s"), JobId, *Path));
		return sol::make_object(L, true);
	});

	Lua.set_function("media_capture_jobs", [](sol::this_state S) -> sol::object
	{
		sol::state_view L(S);
		sol::table Result = L.create_table();
		sol::table Items = L.create_table();
		int32 Index = 1;
		int32 Running = 0;
		for (const NSAIMediaCaptureJobs::FJobSnapshot& Snapshot : NSAIMediaCaptureJobs::List())
		{
			if (!Snapshot.bFinished) ++Running;
			Items[Index++] = SnapshotTable(L, Snapshot);
		}
		Result["items"] = Items;
		Result["total"] = Index - 1;
		Result["running"] = Running;
		Result["available"] = NSAIMediaCaptureJobs::IsSupported();
		return sol::make_object(L, Result);
	});
}

namespace NSAIMediaCaptureExtension
{
	const TArray<FLuaFunctionDoc>& GetMediaCaptureLuaDocs()
	{
		return MediaCaptureDocs;
	}

	void BindMediaCaptureLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindMediaCapture(Lua, Session);
	}
}

#endif
