#ifndef WITH_NSAI_METAHUMAN_INTEGRATION
#define WITH_NSAI_METAHUMAN_INTEGRATION 0
#endif
#if WITH_NSAI_METAHUMAN_INTEGRATION
// Copyright 2026 Betide Studio. All Rights Reserved.
//
// MetaHuman Animator Performance verbs: job-style processing over
// UMetaHumanPerformance (StartPipeline / CancelPipeline / IsProcessing /
// CanProcess / SetProcessingRange / SetFootageCaptureData / SetIdentity /
// SetAudio) plus GetAnimationData readback and
// UMetaHumanPerformanceExportUtils::ExportAnimationSequence / ExportLevelSequence.
//
// Engine references (UE 5.8, MetaHuman/MetaHumanAnimator/Source/MetaHumanPerformance):
//   Public/MetaHumanPerformance.h:485-531 (processing API), :547 (AnimationData),
//   :550-575 (readback), :605-608 (curve names / cannot-process reason)
//   Public/MetaHumanPerformanceExportUtils.h:47-167 (animation settings), :172-284
//   (level sequence settings), :308-314 (export entry points)
//   Private/MetaHumanPerformance.cpp:3213-3226 (GetAnimationData has no bounds check)
//   Private/MetaHumanPerformanceExportUtils.cpp:885-1070 (ExportAnimationSequence),
//   :1051-1055 (PromptBodyCompatibilitySkeleton modal on body export)

#include "MetaHumanExtensionBinding.h"
#include "MetaHumanPerformanceJobs.h"
#include "Lua/LuaAssetResolver.h"
#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaEnumReflection.h"
#include "Lua/LuaStr.h"
#include "Misc/EngineVersionComparison.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

// ============================================================================
// DOCS (always visible so help("metahuman_performance_start") works)
// ============================================================================

static TArray<FLuaFunctionDoc> MetaHumanPerformanceDocs = {
	{ TEXT("metahuman_performance_info(asset)"), TEXT("Snapshot of a UMetaHumanPerformance: input_type, footage, audio, identity, camera, timecode_alignment, start_frame/end_frame, limit_start/limit_end, frame_rate, solve_type, head_movement_mode, processing flags, is_processing, can_process (+ cannot_process_reason), frame_count, processed_frames, has_animation_data, can_export, curve_count/curve_names, pipeline_stage/total_stages, current_job"), TEXT("table or nil") },
	{ TEXT("metahuman_performance_configure(asset, opts)"), TEXT("Validate-then-apply performance inputs in one transaction. opts: input_type ('DepthFootage'|'Audio'|'MonoFootage'), footage (UFootageCaptureData path or '' to clear), audio (USoundWave path), identity (UMetaHumanIdentity path), start_frame/end_frame (>= 0), camera, timecode_alignment ('None'|'Absolute'|'Relative'), solve_type ('Preview'|'Standard'|'AdditionalTweakers'|'AdditionalTweakersPlusChinCompress'), head_movement_mode ('TransformTrack'|'ControlRig'|'Disabled'), skip_filtering, skip_preview, skip_tongue_solve, skip_per_vertex_solve, skip_diagnostics, realtime_audio, downmix_channels, generate_blinks, audio_channel_index, head_stabilization, show_frames_as_processed; UE 5.8 only: easy_to_edit_curves, body_tracking, face_tracking, auto_body_height, body_height, control_rig (Control Rig Blueprint path). Refuses the whole call on the first unknown key or bad value, and while a job is running."), TEXT("{ok=true, applied={...}} or {ok=false, error}") },
	{ TEXT("metahuman_performance_start(asset, opts?)"), TEXT("Start processing (StartPipeline). opts: blocking (default false; true runs the whole pipeline synchronously), any metahuman_performance_configure key (applied first). Only one performance can process at a time."), TEXT("{ok=true, id, status='running'} or {ok=false, error, code='Disabled'|'NoFrames'|'AlreadyProcessing'|'InvalidAsset'|'Unsupported'}") },
	{ TEXT("metahuman_performance_status(id)"), TEXT("Job snapshot: id, status ('running'|'completed'|'aborted'|'cancelled'), finished, asset, elapsed_seconds, frames_processed, last_frame, stage, total_stages (estimated from input_type/solve_type/skip_filtering/body_tracking; 0 before UE 5.8), frame_range_index, frame_ranges, last_stage_finished, exit_status, error. nil (+[FAIL]) for an unknown or non-integer id."), TEXT("table or nil") },
	{ TEXT("metahuman_performance_cancel(id)"), TEXT("Request CancelPipeline on the job's performance. false (+[FAIL]) when the id is unknown, not an integer, or already finished."), TEXT("bool") },
	{ TEXT("metahuman_performance_jobs()"), TEXT("List retained jobs (bounded to 64) with the same shape as metahuman_performance_status. available=false when the MetaHuman Animator Performance module is not compiled in."), TEXT("{items, total, available, running_id}") },
	{ TEXT("metahuman_performance_get_animation_data(asset, opts?)"), TEXT("Bounds-clamped readback of processed frames. opts: start_frame (default 0), end_frame (exclusive, default all), limit (default 32, max 2048), curves (array of curve-name filters), include_pose (default true), include_curves (default true), include_body (UE 5.8, default false). Returns frame_count (total frames on the asset), start_frame, end_frame, truncated, curve_names, frames={ {index, quality, has_data, pose={location,rotation,scale}, curves={name=value}, body={bone={location,rotation,scale}}} }."), TEXT("table or nil") },
	{ TEXT("metahuman_performance_export(asset, opts?)"), TEXT("Export processed animation. opts.kind='animation' (default) -> ExportAnimationSequence with bShowExportDialog=false: package_path (default: the performance's folder), asset_name (default AS_<name>), export_range ('ProcessingRange' default | 'WholeSequence'), target_skeleton (USkeleton/USkeletalMesh path; default /MetaHuman/IdentityTemplate/Face_Archetype_Skeleton), enable_head_movement, auto_save (default false), curve_interpolation ('Linear'|'Constant'|'Cubic'), remove_redundant_keys (UE 5.7+), allow_missing_curves (default false: refuses when the target skeleton lacks the performance curves); UE 5.8 only: export_face, export_body, export_skeleton ('PerformerSkeleton'|'ExistingSkeleton'|'Raw'), body_retargeter (UIKRetargeter path), unsolved_frame_behavior ('LastValidFrame'|'NeutralPose'), allow_modal (export_body with a non-Raw skeleton opens an engine dialog; refused unless true). kind='level_sequence' -> ExportLevelSequence: package_path, asset_name, export_range, export_video_track, export_depth_track, export_audio_track, export_image_plane, export_depth_mesh, export_camera, apply_lens_distortion, export_identity, export_control_rig_track, enable_control_rig_head_movement, export_transform_track, keep_frame_range, curve_interpolation, remove_redundant_keys (UE 5.7+). Refuses when the performance has no animation data (code='NoAnimationData') or when package_path/asset_name already names an asset on disk or in memory (code='Exists'; pick another asset_name or delete it first, the verb never overwrites)."), TEXT("{ok=true, path, package_path, asset_name, kind, ...} or {ok=false, error, code}") },
};

namespace
{
	/**
	 * Job ids arrive as sol::object so status(nil) / status("7") log [FAIL] and
	 * return nil/false instead of raising a sol type error. Only finite integral
	 * Lua numbers are accepted.
	 */
	bool ReadJobId(const sol::object& IdObj, int32& OutId)
	{
		if (!IdObj.is<double>() || IdObj.is<bool>())
		{
			return false;
		}
		const double D = IdObj.as<double>();
		if (!FMath::IsFinite(D) || D != FMath::Floor(D)
			|| D < static_cast<double>(TNumericLimits<int32>::Min()) || D > static_cast<double>(TNumericLimits<int32>::Max()))
		{
			return false;
		}
		OutId = static_cast<int32>(D);
		return true;
	}
}

#if NSAI_METAHUMAN_PERFORMANCE_JOBS

#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "CaptureData.h"
#include "Curves/RealCurve.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "FrameAnimationData.h"
#include "LevelSequence.h"
#include "MetaHumanPerformance.h"
#include "MetaHumanPerformanceExportUtils.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Sound/SoundWave.h"
#include "UObject/UnrealType.h"
#if __has_include("MetaHumanIdentity.h")
#include "MetaHumanIdentity.h"
#define NSAI_MH_PERF_HAS_IDENTITY 1
#else
#define NSAI_MH_PERF_HAS_IDENTITY 0
#endif
// ControlRig.h on every engine: UMetaHumanPerformance::ControlRigClass (TSubclassOf<UControlRig>) is read on 5.6+ too.
#include "ControlRig.h"
#if NSAI_MH_PERF_58
#include "Engine/Blueprint.h"
// UImgMediaSource::FrameRateOverride (ImgMediaSource.h:63). ImgMedia is only a
// PRIVATE dependency of CaptureDataCore (CaptureDataCore.Build.cs:19, inside the
// private list at :14-25), so the header does not propagate; the module Build.cs
// lists "ImgMedia" explicitly under the Performance branch.
#include "ImgMediaSource.h"
#include "Retargeter/IKRetargeter.h"
#endif

namespace
{
	const TCHAR* DefaultFaceSkeletonPath = TEXT("/MetaHuman/IdentityTemplate/Face_Archetype_Skeleton.Face_Archetype_Skeleton");

	// ------------------------------------------------------------------
	// Lua helpers
	// ------------------------------------------------------------------

	sol::table MakeFail(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Error, const FString& Code = FString())
	{
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Error));
		sol::table T = Lua.create_table();
		T["ok"] = false;
		T["error"] = TCHAR_TO_UTF8(*Error);
		if (!Code.IsEmpty())
		{
			T["code"] = TCHAR_TO_UTF8(*Code);
		}
		return T;
	}

	UMetaHumanPerformance* ResolvePerformance(const sol::object& AssetObj, FLuaSessionData& Session, const TCHAR* Verb)
	{
		UMetaHumanPerformance* Perf = nullptr;
		if (AssetObj.is<std::string>())
		{
			Perf = NeoLuaAsset::ResolveWithRegistry<UMetaHumanPerformance>(NeoLuaStr::ToFString(AssetObj.as<std::string>()));
		}
		else if (AssetObj.is<sol::table>())
		{
			sol::optional<std::string> PathOpt = AssetObj.as<sol::table>()["path"];
			if (PathOpt.has_value())
			{
				Perf = NeoLuaAsset::ResolveWithRegistry<UMetaHumanPerformance>(NeoLuaStr::ToFStringOpt(PathOpt));
			}
		}
		else if (AssetObj.is<UObject*>())
		{
			Perf = Cast<UMetaHumanPerformance>(AssetObj.as<UObject*>());
		}
		if (!Perf)
		{
			Session.Log(FString::Printf(TEXT("[FAIL] %s -> could not resolve a MetaHumanPerformance asset"), Verb));
		}
		return Perf;
	}

	bool ReadBool(const sol::object& O, const FString& Key, bool& Out, FString& Err)
	{
		if (!O.is<bool>())
		{
			Err = FString::Printf(TEXT("'%s' must be a boolean"), *Key);
			return false;
		}
		Out = O.as<bool>();
		return true;
	}

	bool ReadNumber(const sol::object& O, const FString& Key, double& Out, FString& Err)
	{
		if (!O.is<double>() || O.is<bool>())
		{
			Err = FString::Printf(TEXT("'%s' must be a number"), *Key);
			return false;
		}
		Out = O.as<double>();
		if (!FMath::IsFinite(Out))
		{
			Err = FString::Printf(TEXT("'%s' must be finite"), *Key);
			return false;
		}
		return true;
	}

	bool ReadNonNegativeInt(const sol::object& O, const FString& Key, int32& Out, FString& Err)
	{
		double D = 0.0;
		if (!ReadNumber(O, Key, D, Err))
		{
			return false;
		}
		if (D < 0.0 || D != FMath::Floor(D) || D > static_cast<double>(TNumericLimits<int32>::Max()))
		{
			Err = FString::Printf(TEXT("'%s' must be a non-negative integer"), *Key);
			return false;
		}
		Out = static_cast<int32>(D);
		return true;
	}

	bool ReadString(const sol::object& O, const FString& Key, FString& Out, FString& Err)
	{
		if (!O.is<std::string>())
		{
			Err = FString::Printf(TEXT("'%s' must be a string"), *Key);
			return false;
		}
		Out = NeoLuaStr::ToFString(O.as<std::string>());
		return true;
	}

	template <typename TEnum>
	bool ReadEnum(const sol::object& O, const FString& Key, TEnum& Out, FString& Err, const TMap<FString, TEnum>* Aliases = nullptr)
	{
		FString S;
		if (!ReadString(O, Key, S, Err))
		{
			return false;
		}
		TOptional<TEnum> Parsed = NeoLuaEnum::Parse<TEnum>(S, Aliases);
		if (!Parsed.IsSet())
		{
			Err = FString::Printf(TEXT("'%s' has unknown value '%s' (valid: %s)"), *Key, *S, *NeoLuaEnum::JoinValueNames<TEnum>());
			return false;
		}
		Out = *Parsed;
		return true;
	}

	sol::table VectorTable(sol::state_view& Lua, const FVector& V)
	{
		sol::table T = Lua.create_table();
		T["x"] = V.X; T["y"] = V.Y; T["z"] = V.Z;
		return T;
	}

	sol::table RotatorTable(sol::state_view& Lua, const FRotator& R)
	{
		sol::table T = Lua.create_table();
		T["pitch"] = R.Pitch; T["yaw"] = R.Yaw; T["roll"] = R.Roll;
		return T;
	}

	sol::table TransformTable(sol::state_view& Lua, const FTransform& X)
	{
		sol::table T = Lua.create_table();
		T["location"] = VectorTable(Lua, X.GetLocation());
		T["rotation"] = RotatorTable(Lua, X.Rotator());
		T["scale"] = VectorTable(Lua, X.GetScale3D());
		return T;
	}

	sol::table JobToTable(sol::state_view& Lua, const NSAIMetaHumanPerformanceJobs::FJobSnapshot& Job)
	{
		sol::table T = Lua.create_table();
		T["id"] = Job.Id;
		T["status"] = TCHAR_TO_UTF8(*Job.Status);
		T["finished"] = Job.bFinished;
		T["cancel_requested"] = Job.bCancelRequested;
		T["blocking"] = Job.bBlocking;
		T["asset"] = TCHAR_TO_UTF8(*Job.AssetPath);
		T["elapsed_seconds"] = Job.ElapsedSeconds;
		T["frames_processed"] = Job.FramesProcessed;
		T["last_frame"] = Job.LastFrame;
		T["stage"] = Job.Stage;
		T["total_stages"] = Job.TotalStages;
		T["frame_range_index"] = Job.FrameRangeIndex;
		T["frame_ranges"] = Job.FrameRanges;
		T["last_stage_finished"] = Job.LastStageFinished;
		if (!Job.ExitStatus.IsEmpty())
		{
			T["exit_status"] = TCHAR_TO_UTF8(*Job.ExitStatus);
		}
		if (!Job.Error.IsEmpty())
		{
			T["error"] = TCHAR_TO_UTF8(*Job.Error);
		}
		return T;
	}

#if NSAI_MH_PERF_58
	/**
	 * Same predicate as UMetaHumanPerformance::HasFrameRateNominatorEqualZero
	 * (MetaHumanPerformance.cpp:193-215): SetFootageCaptureData (:327-345) uses it
	 * to reject and null the assignment after the write. Checking it while staging
	 * means ApplyPerfConfig never has to roll back a footage write.
	 */
	bool FootageFrameRateIsValid(const UFootageCaptureData* Footage, FString& Why)
	{
		if (FMath::IsNearlyZero(Footage->Metadata.FrameRate))
		{
			Why = TEXT("Metadata.FrameRate is zero");
			return false;
		}
		for (int32 Index = 0; Index < Footage->ImageSequences.Num(); ++Index)
		{
			const UImgMediaSource* ImageSequence = Footage->ImageSequences[Index];
			if (IsValid(ImageSequence) && ImageSequence->FrameRateOverride.Numerator == 0)
			{
				Why = FString::Printf(TEXT("ImageSequences[%d].FrameRateOverride numerator is zero"), Index);
				return false;
			}
		}
		return true;
	}
#endif

	void NotifyPropertyChanged(UMetaHumanPerformance* Perf, const TCHAR* PropertyName)
	{
		FProperty* Prop = FindFProperty<FProperty>(UMetaHumanPerformance::StaticClass(), PropertyName);
		if (!Prop)
		{
			return;
		}
		FPropertyChangedEvent Event(Prop, EPropertyChangeType::ValueSet);
		Perf->PostEditChangeProperty(Event);
	}

	// ------------------------------------------------------------------
	// Configure staging (validate everything, then write)
	// ------------------------------------------------------------------

	struct FPerfConfig
	{
		TOptional<EDataInputType> InputType;
		TOptional<UFootageCaptureData*> Footage;
		TOptional<USoundWave*> Audio;
#if NSAI_MH_PERF_HAS_IDENTITY
		TOptional<UMetaHumanIdentity*> Identity;
#endif
		TOptional<int32> StartFrame;
		TOptional<int32> EndFrame;
		TOptional<FString> Camera;
		TOptional<ETimecodeAlignment> Timecode;
		TOptional<ESolveType> SolveType;
		TOptional<EPerformanceHeadMovementMode> HeadMovementMode;
		TOptional<bool> SkipFiltering;
		TOptional<bool> SkipPreview;
		TOptional<bool> EasyToEditCurves;
		TOptional<bool> SkipTongueSolve;
		TOptional<bool> SkipPerVertexSolve;
		TOptional<bool> SkipDiagnostics;
		TOptional<bool> RealtimeAudio;
		TOptional<bool> DownmixChannels;
		TOptional<bool> GenerateBlinks;
		TOptional<int32> AudioChannelIndex;
		TOptional<bool> HeadStabilization;
		TOptional<bool> ShowFramesAsProcessed;
#if NSAI_MH_PERF_58
		TOptional<bool> BodyTracking;
		TOptional<bool> FaceTracking;
		TOptional<bool> AutoBodyHeight;
		TOptional<float> BodyHeight;
		TOptional<TSubclassOf<UControlRig>> ControlRigClass;
#endif
		TArray<FString> Applied;

		bool IsEmpty() const { return Applied.Num() == 0; }
	};

	bool StagePerfConfig(const sol::table& Opts, FPerfConfig& Out, FString& Err)
	{
		for (const auto& Pair : Opts)
		{
			if (!Pair.first.is<std::string>())
			{
				Err = TEXT("configure keys must be strings");
				return false;
			}
			const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
			const sol::object& Value = Pair.second;
			bool B = false;
			int32 I = 0;
			FString S;

			if (Key == TEXT("input_type"))
			{
				EDataInputType E;
				if (!ReadEnum<EDataInputType>(Value, Key, E, Err)) return false;
				Out.InputType = E;
			}
			else if (Key == TEXT("footage"))
			{
				if (!ReadString(Value, Key, S, Err)) return false;
				if (S.IsEmpty())
				{
					Out.Footage = static_cast<UFootageCaptureData*>(nullptr);
				}
				else
				{
					UFootageCaptureData* Footage = NeoLuaAsset::ResolveWithRegistry<UFootageCaptureData>(S);
					if (!Footage)
					{
						Err = FString::Printf(TEXT("'footage' could not be resolved to a FootageCaptureData asset: %s"), *S);
						return false;
					}
#if NSAI_MH_PERF_58
					// Validate before mutate: the engine would otherwise accept the write and
					// then reject it inside SetFootageCaptureData (MetaHumanPerformance.cpp:337-345).
					FString Why;
					if (!FootageFrameRateIsValid(Footage, Why))
					{
						Err = FString::Printf(TEXT("'footage' has an invalid frame rate (%s); SetFootageCaptureData would reject it: %s"), *Why, *S);
						return false;
					}
#endif
					Out.Footage = Footage;
				}
			}
			else if (Key == TEXT("audio"))
			{
				if (!ReadString(Value, Key, S, Err)) return false;
				if (S.IsEmpty())
				{
					Out.Audio = static_cast<USoundWave*>(nullptr);
				}
				else
				{
					USoundWave* Wave = NeoLuaAsset::ResolveWithRegistry<USoundWave>(S);
					if (!Wave)
					{
						Err = FString::Printf(TEXT("'audio' could not be resolved to a SoundWave asset: %s"), *S);
						return false;
					}
					Out.Audio = Wave;
				}
			}
			else if (Key == TEXT("identity"))
			{
#if NSAI_MH_PERF_HAS_IDENTITY
				if (!ReadString(Value, Key, S, Err)) return false;
				if (S.IsEmpty())
				{
					Out.Identity = static_cast<UMetaHumanIdentity*>(nullptr);
				}
				else
				{
					UMetaHumanIdentity* Identity = NeoLuaAsset::ResolveWithRegistry<UMetaHumanIdentity>(S);
					if (!Identity)
					{
						Err = FString::Printf(TEXT("'identity' could not be resolved to a MetaHumanIdentity asset: %s"), *S);
						return false;
					}
					Out.Identity = Identity;
				}
#else
				Err = TEXT("'identity' is unsupported: MetaHumanIdentity module not compiled in");
				return false;
#endif
			}
			else if (Key == TEXT("start_frame"))
			{
				if (!ReadNonNegativeInt(Value, Key, I, Err)) return false;
				Out.StartFrame = I;
			}
			else if (Key == TEXT("end_frame"))
			{
				if (!ReadNonNegativeInt(Value, Key, I, Err)) return false;
				Out.EndFrame = I;
			}
			else if (Key == TEXT("camera"))
			{
				if (!ReadString(Value, Key, S, Err)) return false;
				Out.Camera = S;
			}
			else if (Key == TEXT("timecode_alignment"))
			{
				ETimecodeAlignment E;
				if (!ReadEnum<ETimecodeAlignment>(Value, Key, E, Err)) return false;
				Out.Timecode = E;
			}
			else if (Key == TEXT("solve_type"))
			{
				ESolveType E;
				if (!ReadEnum<ESolveType>(Value, Key, E, Err)) return false;
				Out.SolveType = E;
			}
			else if (Key == TEXT("head_movement_mode"))
			{
				EPerformanceHeadMovementMode E;
				if (!ReadEnum<EPerformanceHeadMovementMode>(Value, Key, E, Err)) return false;
				Out.HeadMovementMode = E;
			}
			else if (Key == TEXT("skip_filtering")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.SkipFiltering = B; }
			else if (Key == TEXT("skip_preview")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.SkipPreview = B; }
			else if (Key == TEXT("skip_tongue_solve")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.SkipTongueSolve = B; }
			else if (Key == TEXT("skip_per_vertex_solve")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.SkipPerVertexSolve = B; }
			else if (Key == TEXT("skip_diagnostics")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.SkipDiagnostics = B; }
			else if (Key == TEXT("realtime_audio")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.RealtimeAudio = B; }
			else if (Key == TEXT("downmix_channels")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.DownmixChannels = B; }
			else if (Key == TEXT("generate_blinks")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.GenerateBlinks = B; }
			else if (Key == TEXT("head_stabilization")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.HeadStabilization = B; }
			else if (Key == TEXT("show_frames_as_processed")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.ShowFramesAsProcessed = B; }
			else if (Key == TEXT("audio_channel_index"))
			{
				if (!ReadNonNegativeInt(Value, Key, I, Err)) return false;
				if (I > 64)
				{
					Err = TEXT("'audio_channel_index' must be in 0..64");
					return false;
				}
				Out.AudioChannelIndex = I;
			}
#if NSAI_MH_PERF_58
			else if (Key == TEXT("easy_to_edit_curves")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.EasyToEditCurves = B; }
			else if (Key == TEXT("body_tracking")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.BodyTracking = B; }
			else if (Key == TEXT("face_tracking")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.FaceTracking = B; }
			else if (Key == TEXT("auto_body_height")) { if (!ReadBool(Value, Key, B, Err)) return false; Out.AutoBodyHeight = B; }
			else if (Key == TEXT("body_height"))
			{
				double D = 0.0;
				if (!ReadNumber(Value, Key, D, Err)) return false;
				if (D < 1.0 || D > 1000.0)
				{
					Err = TEXT("'body_height' must be in 1..1000 centimeters");
					return false;
				}
				Out.BodyHeight = static_cast<float>(D);
			}
			else if (Key == TEXT("control_rig"))
			{
				if (!ReadString(Value, Key, S, Err)) return false;
				UObject* Obj = NeoLuaAsset::ResolveWithRegistry<UObject>(S);
				UClass* RigClass = nullptr;
				if (UBlueprint* BP = Cast<UBlueprint>(Obj))
				{
					RigClass = BP->GeneratedClass;
				}
				else if (UClass* AsClass = Cast<UClass>(Obj))
				{
					RigClass = AsClass;
				}
				if (!RigClass || !RigClass->IsChildOf(UControlRig::StaticClass()))
				{
					Err = FString::Printf(TEXT("'control_rig' must be a Control Rig Blueprint path (got %s)"), *S);
					return false;
				}
				Out.ControlRigClass = TSubclassOf<UControlRig>(RigClass);
			}
#else
			else if (Key == TEXT("easy_to_edit_curves") || Key == TEXT("body_tracking") || Key == TEXT("face_tracking") ||
				Key == TEXT("auto_body_height") || Key == TEXT("body_height") || Key == TEXT("control_rig"))
			{
				Err = FString::Printf(TEXT("'%s' requires UE 5.8 (easy-to-edit curves, MetaHuman Animator body tracking, Control Rig asset reference)"), *Key);
				return false;
			}
#endif
			else
			{
				Err = FString::Printf(TEXT("unknown configure key '%s'"), *Key);
				return false;
			}
			Out.Applied.Add(Key);
		}

		if (Out.StartFrame.IsSet() && Out.EndFrame.IsSet() && *Out.StartFrame > *Out.EndFrame)
		{
			Err = TEXT("'start_frame' must be <= 'end_frame'");
			return false;
		}
		return true;
	}

	/**
	 * Writes a staged config. Returns false with Err when the engine rejected a
	 * value after the write (only SetFootageCaptureData can do that, 5.8
	 * MetaHumanPerformance.cpp:337-345). StagePerfConfig already applies the same
	 * frame-rate predicate, so this is a defensive re-check; the caller owns the
	 * transaction decision.
	 */
	bool ApplyPerfConfig(UMetaHumanPerformance* Perf, const FPerfConfig& C, FString& Err)
	{
		Perf->Modify();

#if NSAI_MH_PERF_58
		if (C.InputType.IsSet())
		{
			Perf->SetInputType(*C.InputType);
		}
		if (C.Footage.IsSet())
		{
			Perf->SetFootageCaptureData(*C.Footage);
			if (*C.Footage != nullptr && Perf->FootageCaptureData == nullptr)
			{
				Err = TEXT("engine rejected 'footage': the capture data has an invalid frame rate (SetFootageCaptureData reset it to none)");
				return false;
			}
		}
		if (C.Audio.IsSet())
		{
			Perf->SetAudio(*C.Audio);
		}
#if NSAI_MH_PERF_HAS_IDENTITY
		if (C.Identity.IsSet())
		{
			// SetIdentity calls ResetOutput(true): processed results are wiped.
			Perf->SetIdentity(*C.Identity);
		}
#endif
#else
		if (C.InputType.IsSet())
		{
			Perf->InputType = *C.InputType;
			NotifyPropertyChanged(Perf, TEXT("InputType"));
		}
		if (C.Footage.IsSet())
		{
			Perf->FootageCaptureData = *C.Footage;
			NotifyPropertyChanged(Perf, TEXT("FootageCaptureData"));
		}
		if (C.Audio.IsSet())
		{
			Perf->Audio = *C.Audio;
			NotifyPropertyChanged(Perf, TEXT("Audio"));
		}
#if NSAI_MH_PERF_HAS_IDENTITY
		if (C.Identity.IsSet())
		{
			Perf->Identity = *C.Identity;
			NotifyPropertyChanged(Perf, TEXT("Identity"));
		}
#endif
#endif

		if (C.Camera.IsSet())
		{
			Perf->Camera = *C.Camera;
			NotifyPropertyChanged(Perf, TEXT("Camera"));
		}
		if (C.Timecode.IsSet())
		{
			Perf->TimecodeAlignment = *C.Timecode;
			NotifyPropertyChanged(Perf, TEXT("TimecodeAlignment"));
		}

		if (C.StartFrame.IsSet() || C.EndFrame.IsSet())
		{
			const int32 Start = C.StartFrame.IsSet() ? *C.StartFrame : static_cast<int32>(Perf->StartFrameToProcess);
			const int32 End = C.EndFrame.IsSet() ? *C.EndFrame : static_cast<int32>(Perf->EndFrameToProcess);
#if NSAI_MH_PERF_58
			// Clamps to ProcessingLimitFrameRange or stashes a pending range when no
			// source data is loaded yet (MetaHumanPerformance.cpp:434-470).
			Perf->SetProcessingRange(Start, End);
#else
			Perf->StartFrameToProcess = static_cast<uint32>(Start);
			Perf->EndFrameToProcess = static_cast<uint32>(End);
			NotifyPropertyChanged(Perf, TEXT("StartFrameToProcess"));
			NotifyPropertyChanged(Perf, TEXT("EndFrameToProcess"));
#endif
		}

		if (C.SolveType.IsSet()) { Perf->SolveType = *C.SolveType; NotifyPropertyChanged(Perf, TEXT("SolveType")); }
		if (C.HeadMovementMode.IsSet()) { Perf->HeadMovementMode = *C.HeadMovementMode; NotifyPropertyChanged(Perf, TEXT("HeadMovementMode")); }
		if (C.SkipFiltering.IsSet()) { Perf->bSkipFiltering = *C.SkipFiltering; NotifyPropertyChanged(Perf, TEXT("bSkipFiltering")); }
		if (C.SkipPreview.IsSet()) { Perf->bSkipPreview = *C.SkipPreview; NotifyPropertyChanged(Perf, TEXT("bSkipPreview")); }
#if NSAI_MH_PERF_58
		if (C.EasyToEditCurves.IsSet()) { Perf->bEasyToEditControlCurves = *C.EasyToEditCurves; NotifyPropertyChanged(Perf, TEXT("bEasyToEditControlCurves")); }
#endif
		if (C.SkipTongueSolve.IsSet()) { Perf->bSkipTongueSolve = *C.SkipTongueSolve; NotifyPropertyChanged(Perf, TEXT("bSkipTongueSolve")); }
		if (C.SkipPerVertexSolve.IsSet()) { Perf->bSkipPerVertexSolve = *C.SkipPerVertexSolve; NotifyPropertyChanged(Perf, TEXT("bSkipPerVertexSolve")); }
		if (C.SkipDiagnostics.IsSet()) { Perf->bSkipDiagnostics = *C.SkipDiagnostics; NotifyPropertyChanged(Perf, TEXT("bSkipDiagnostics")); }
		if (C.RealtimeAudio.IsSet()) { Perf->bRealtimeAudio = *C.RealtimeAudio; NotifyPropertyChanged(Perf, TEXT("bRealtimeAudio")); }
		if (C.DownmixChannels.IsSet()) { Perf->bDownmixChannels = *C.DownmixChannels; NotifyPropertyChanged(Perf, TEXT("bDownmixChannels")); }
		if (C.GenerateBlinks.IsSet()) { Perf->bGenerateBlinks = *C.GenerateBlinks; NotifyPropertyChanged(Perf, TEXT("bGenerateBlinks")); }
		if (C.AudioChannelIndex.IsSet()) { Perf->AudioChannelIndex = static_cast<uint32>(*C.AudioChannelIndex); NotifyPropertyChanged(Perf, TEXT("AudioChannelIndex")); }
		if (C.HeadStabilization.IsSet()) { Perf->bHeadStabilization = *C.HeadStabilization; NotifyPropertyChanged(Perf, TEXT("bHeadStabilization")); }
		if (C.ShowFramesAsProcessed.IsSet()) { Perf->bShowFramesAsTheyAreProcessed = *C.ShowFramesAsProcessed; NotifyPropertyChanged(Perf, TEXT("bShowFramesAsTheyAreProcessed")); }
#if NSAI_MH_PERF_58
		if (C.FaceTracking.IsSet()) { Perf->bFaceTracking = *C.FaceTracking; NotifyPropertyChanged(Perf, TEXT("bFaceTracking")); }
		if (C.BodyTracking.IsSet()) { Perf->SetBodyTracking(*C.BodyTracking); }
		if (C.AutoBodyHeight.IsSet()) { Perf->bAutoBodyHeight = *C.AutoBodyHeight; NotifyPropertyChanged(Perf, TEXT("bAutoBodyHeight")); }
		if (C.BodyHeight.IsSet()) { Perf->BodyHeight = *C.BodyHeight; NotifyPropertyChanged(Perf, TEXT("BodyHeight")); }
		if (C.ControlRigClass.IsSet())
		{
			FControlRigAssetStrongReference Ref;
			Ref.Set(*C.ControlRigClass);
			Perf->SetControlRigAssetReference(Ref);
		}
#endif
		Perf->MarkPackageDirty();
		return true;
	}

	/** Configure with its own (or an outer) transaction. */
	sol::table ConfigureInTransaction(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb,
		UMetaHumanPerformance* Perf, const FPerfConfig& Config)
	{
		if (Perf->IsProcessing() || NSAIMetaHumanPerformanceJobs::RunningJobId() != 0)
		{
			return MakeFail(Lua, Session, Verb, TEXT("refused: a processing job is running; cancel it or wait for it to finish before configuring"), TEXT("AlreadyProcessing"));
		}
		if (!Session.EnsureAssetEditable(Perf, Verb))
		{
			return MakeFail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? FString(TEXT("asset is not editable")) : Session.EditAccessFailure);
		}

		// Never cancel a transaction this verb did not open.
		const bool bOwnTransaction = GEditor && !GEditor->IsTransactionActive();
		FScopedTransaction Transaction(FText::FromString(TEXT("NeoStack MetaHuman Performance Configure")));
		FString Err;
		if (!ApplyPerfConfig(Perf, Config, Err))
		{
			if (bOwnTransaction)
			{
				Transaction.Cancel();
				Err += TEXT(" (no changes kept)");
			}
			else
			{
				Err += TEXT(" (partial changes kept inside the caller's transaction)");
			}
			return MakeFail(Lua, Session, Verb, Err, TEXT("Rejected"));
		}

		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		sol::table Applied = Lua.create_table();
		int32 Index = 1;
		for (const FString& Key : Config.Applied)
		{
			Applied[Index++] = TCHAR_TO_UTF8(*Key);
		}
		Result["applied"] = Applied;
		Result["start_frame"] = static_cast<double>(Perf->StartFrameToProcess);
		Result["end_frame"] = static_cast<double>(Perf->EndFrameToProcess);
		Result["can_process"] = Perf->CanProcess();
		Session.Log(FString::Printf(TEXT("[OK] %s -> applied %d key(s) on %s"), Verb, Config.Applied.Num(), *Perf->GetName()));
		return Result;
	}

	// ------------------------------------------------------------------
	// Export settings staging
	// ------------------------------------------------------------------

	const TMap<FString, ERichCurveInterpMode>& CurveInterpAliases()
	{
		static const TMap<FString, ERichCurveInterpMode> Aliases = {
			{ TEXT("Linear"), RCIM_Linear },
			{ TEXT("Constant"), RCIM_Constant },
			{ TEXT("Cubic"), RCIM_Cubic },
			{ TEXT("None"), RCIM_None },
		};
		return Aliases;
	}

	bool ReadTargetSkeleton(const sol::object& O, const FString& Key, UObject*& Out, FString& Err)
	{
		FString S;
		if (!ReadString(O, Key, S, Err))
		{
			return false;
		}
		UObject* Obj = NeoLuaAsset::ResolveWithRegistry<UObject>(S);
		if (!Obj || !(Obj->IsA<USkeleton>() || Obj->IsA<USkeletalMesh>()))
		{
			Err = FString::Printf(TEXT("'%s' must be a USkeleton or USkeletalMesh path (got %s)"), *Key, *S);
			return false;
		}
		Out = Obj;
		return true;
	}

	bool ValidatePackagePath(const FString& PackagePath, FString& Err)
	{
		if (!FPackageName::IsValidLongPackageName(PackagePath))
		{
			Err = FString::Printf(TEXT("'package_path' must be a long package path such as /Game/Anim (got %s)"), *PackagePath);
			return false;
		}
		return true;
	}

	bool ValidateAssetName(const FString& AssetName, FString& Err)
	{
		FText Reason;
		if (AssetName.IsEmpty() || !FName::IsValidXName(*AssetName, FString(INVALID_OBJECTNAME_CHARACTERS), &Reason))
		{
			Err = FString::Printf(TEXT("'asset_name' is not a valid object name: %s"), *Reason.ToString());
			return false;
		}
		return true;
	}

	/**
	 * Both export kinds create through IAssetTools::CreateAsset with bShowExportDialog=false
	 * (MetaHumanPerformanceExportUtils.cpp:939 animation, :1306 level sequence) ->
	 * UAssetToolsImpl::CanCreateAsset (Developer/AssetTools/Private/AssetTools.cpp): an
	 * existing object opens a modal "Overwrite Existing Object" SMessageDialog in an
	 * attended editor, or logs `LogAssetTools: Error: The asset ... already exists` and
	 * returns false when unattended. Refuse before the engine call instead.
	 */
	bool TargetAssetExists(const FString& PackagePath, const FString& AssetName, FString& OutExisting)
	{
		const FString PackageName = PackagePath / AssetName;
		const FString ObjectPath = PackageName + TEXT(".") + AssetName;
		if (FindObject<UObject>(nullptr, *ObjectPath) || FPackageName::DoesPackageExist(PackageName))
		{
			OutExisting = ObjectPath;
			return true;
		}
		return false;
	}

	sol::table ExistsFailure(sol::state_view& Lua, FLuaSessionData& Session, const TCHAR* Verb, const FString& Existing)
	{
		sol::table T = MakeFail(Lua, Session, Verb,
			FString::Printf(TEXT("target asset already exists: %s (choose another asset_name or delete it first; the export never overwrites, and the engine would otherwise open an overwrite dialog or fail unattended)"), *Existing),
			TEXT("Exists"));
		T["existing"] = TCHAR_TO_UTF8(*Existing);
		return T;
	}

	sol::table ExportAnimation(sol::state_view& Lua, FLuaSessionData& Session, UMetaHumanPerformance* Perf, const sol::table* Opts)
	{
		const TCHAR* Verb = TEXT("metahuman_performance_export");
		if (!Perf->CanExportAnimation())
		{
			return MakeFail(Lua, Session, Verb, TEXT("no animation data: process the performance first (CanExportAnimation() is false)"), TEXT("NoAnimationData"));
		}

		// Never use GetExportAnimationSequenceSettings(): it returns and mutates the CDO
		// (MetaHumanPerformanceExportUtils.cpp:801). Stage everything on a fresh instance.
		UMetaHumanPerformanceExportAnimationSettings* Settings = NewObject<UMetaHumanPerformanceExportAnimationSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->bShowExportDialog = false;
		Settings->bAutoSaveAnimSequence = false;
		Settings->ExportRange = EPerformanceExportRange::ProcessingRange;
		Settings->bEnableHeadMovement = UMetaHumanPerformanceExportUtils::CanExportHeadMovement(Perf) && Perf->HeadMovementMode != EPerformanceHeadMovementMode::Disabled;
		Settings->PackagePath = FPackageName::GetLongPackagePath(Perf->GetPathName());
		Settings->AssetName = FString::Printf(TEXT("AS_%s"), *Perf->GetName());
#if NSAI_MH_PERF_58
		Settings->bExportFace = true;
		Settings->bExportBody = false;
		Settings->ExportSkeleton = EPerformanceExportSkeleton::PerformerSkeleton;
#endif

		bool bAllowMissingCurves = false;
		bool bAllowModal = false;
		UObject* TargetSkeleton = nullptr;
		FString Err;
		if (Opts)
		{
			for (const auto& Pair : *Opts)
			{
				if (!Pair.first.is<std::string>())
				{
					return MakeFail(Lua, Session, Verb, TEXT("export option keys must be strings"));
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				const sol::object& Value = Pair.second;
				bool B = false;
				FString S;
				if (Key == TEXT("kind"))
				{
					continue;
				}
				else if (Key == TEXT("package_path"))
				{
					if (!ReadString(Value, Key, S, Err) || !ValidatePackagePath(S, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->PackagePath = S;
				}
				else if (Key == TEXT("asset_name"))
				{
					if (!ReadString(Value, Key, S, Err) || !ValidateAssetName(S, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->AssetName = S;
				}
				else if (Key == TEXT("export_range"))
				{
					EPerformanceExportRange E;
					if (!ReadEnum<EPerformanceExportRange>(Value, Key, E, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->ExportRange = E;
				}
				else if (Key == TEXT("target_skeleton"))
				{
					if (!ReadTargetSkeleton(Value, Key, TargetSkeleton, Err)) return MakeFail(Lua, Session, Verb, Err);
				}
				else if (Key == TEXT("enable_head_movement")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bEnableHeadMovement = B; }
				else if (Key == TEXT("auto_save")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bAutoSaveAnimSequence = B; }
				else if (Key == TEXT("remove_redundant_keys"))
				{
					if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err);
#if NSAI_MH_PERF_58
					Settings->bRemoveRedundantCurveKeys = B;
#elif NSAI_MH_PERF_57
					Settings->bRemoveRedundantKeys = B;
#else
					return MakeFail(Lua, Session, Verb, TEXT("'remove_redundant_keys' requires UE 5.7 (UMetaHumanPerformanceExportAnimationSettings has no redundant-key option on this engine)"));
#endif
				}
				else if (Key == TEXT("curve_interpolation"))
				{
					ERichCurveInterpMode E;
					if (!ReadEnum<ERichCurveInterpMode>(Value, Key, E, Err, &CurveInterpAliases())) return MakeFail(Lua, Session, Verb, Err);
					Settings->CurveInterpolation = E;
				}
				else if (Key == TEXT("allow_missing_curves")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); bAllowMissingCurves = B; }
				else if (Key == TEXT("allow_modal")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); bAllowModal = B; }
#if NSAI_MH_PERF_58
				else if (Key == TEXT("export_face")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportFace = B; }
				else if (Key == TEXT("export_body")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportBody = B; }
				else if (Key == TEXT("export_skeleton"))
				{
					EPerformanceExportSkeleton E;
					if (!ReadEnum<EPerformanceExportSkeleton>(Value, Key, E, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->ExportSkeleton = E;
				}
				else if (Key == TEXT("unsolved_frame_behavior"))
				{
					EBodyUnsolvedFrameBehavior E;
					if (!ReadEnum<EBodyUnsolvedFrameBehavior>(Value, Key, E, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->BodyUnsolvedBehavior = E;
				}
				else if (Key == TEXT("body_retargeter"))
				{
					if (!ReadString(Value, Key, S, Err)) return MakeFail(Lua, Session, Verb, Err);
					UIKRetargeter* Retargeter = NeoLuaAsset::ResolveWithRegistry<UIKRetargeter>(S);
					if (!Retargeter)
					{
						return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("'body_retargeter' could not be resolved to an IKRetargeter: %s"), *S));
					}
					Settings->BodyRetargeter = Retargeter;
				}
#else
				else if (Key == TEXT("export_face") || Key == TEXT("export_body") || Key == TEXT("export_skeleton") ||
					Key == TEXT("unsolved_frame_behavior") || Key == TEXT("body_retargeter"))
				{
					return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("'%s' requires UE 5.8 (body animation export)"), *Key), TEXT("Unsupported"));
				}
#endif
				else
				{
					return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("unknown export option '%s'"), *Key));
				}
			}
		}

		if (!TargetSkeleton)
		{
			TargetSkeleton = LoadObject<USkeleton>(nullptr, DefaultFaceSkeletonPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!TargetSkeleton)
			{
				return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("'target_skeleton' is required: the default %s is not available"), DefaultFaceSkeletonPath));
			}
		}
		Settings->TargetSkeletonOrSkeletalMesh = TargetSkeleton;
		if (!Settings->GetTargetSkeleton())
		{
			return MakeFail(Lua, Session, Verb, TEXT("target skeleton is invalid (the skeletal mesh has no skeleton)"));
		}

#if NSAI_MH_PERF_58
		if (!Settings->bExportFace && !Settings->bExportBody)
		{
			return MakeFail(Lua, Session, Verb, TEXT("nothing to export: export_face and export_body are both false"));
		}
		if (Settings->bExportBody)
		{
			if (!UMetaHumanPerformanceExportUtils::CanExportBodyAnimation(Perf))
			{
				return MakeFail(Lua, Session, Verb, TEXT("export_body=true but the performance has no body animation data"));
			}
			if (Settings->ExportSkeleton != EPerformanceExportSkeleton::Raw && !bAllowModal)
			{
				// MetaHumanPerformanceExportUtils.cpp:1051-1055 -> PromptBodyCompatibilitySkeleton -> FSuppressableWarningDialog::ShowModal
				return MakeFail(Lua, Session, Verb, TEXT("export_body with export_skeleton != 'Raw' opens a modal skeleton-compatibility dialog; pass allow_modal=true to accept that or use export_skeleton='Raw'"), TEXT("ModalRequired"));
			}
		}
#endif

		TArray<FString> MissingCurves;
		const bool bCompatible = Settings->IsTargetSkeletonCompatible(Perf->GetAnimationCurveNames(), MissingCurves);
		if (!bCompatible && !bAllowMissingCurves)
		{
			FString Sample;
			for (int32 Index = 0; Index < MissingCurves.Num() && Index < 5; ++Index)
			{
				Sample += (Index ? TEXT(", ") : TEXT("")) + MissingCurves[Index];
			}
			sol::table T = MakeFail(Lua, Session, Verb,
				FString::Printf(TEXT("target skeleton '%s' is missing %d of the performance curves (%s%s); pass allow_missing_curves=true to export anyway"),
					*TargetSkeleton->GetName(), MissingCurves.Num(), *Sample, MissingCurves.Num() > 5 ? TEXT(", ...") : TEXT("")),
				TEXT("MissingCurves"));
			T["missing_curves"] = MissingCurves.Num();
			return T;
		}

		FString Existing;
		if (TargetAssetExists(Settings->PackagePath, Settings->AssetName, Existing))
		{
			return ExistsFailure(Lua, Session, Verb, Existing);
		}
		if (!Session.EnsurePackageNameEditable(Settings->PackagePath / Settings->AssetName, Verb))
		{
			return MakeFail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? FString(TEXT("target package is not editable")) : Session.EditAccessFailure);
		}

		UAnimSequence* Anim = UMetaHumanPerformanceExportUtils::ExportAnimationSequence(Perf, Settings);
		if (!Anim)
		{
			return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("ExportAnimationSequence returned null for %s/%s (see LogMetaHumanPerformance)"), *Settings->PackagePath, *Settings->AssetName), TEXT("EngineFailed"));
		}
		Session.CreatedAssetsThisSegment.Add(Anim->GetPathName());

		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		Result["kind"] = "animation";
		Result["path"] = TCHAR_TO_UTF8(*Anim->GetPathName());
		Result["package_path"] = TCHAR_TO_UTF8(*Settings->PackagePath);
		Result["asset_name"] = TCHAR_TO_UTF8(*Anim->GetName());
		Result["target_skeleton"] = TCHAR_TO_UTF8(*TargetSkeleton->GetPathName());
		Result["missing_curves"] = MissingCurves.Num();
		Result["saved"] = static_cast<bool>(Settings->bAutoSaveAnimSequence);
		if (const IAnimationDataModel* Model = Anim->GetDataModel())
		{
			Result["curve_count"] = Model->GetNumberOfFloatCurves();
			Result["frame_count"] = Model->GetNumberOfFrames();
		}
		Result["play_length"] = Anim->GetPlayLength();
		Session.Log(FString::Printf(TEXT("[OK] %s -> %s"), Verb, *Anim->GetPathName()));
		return Result;
	}

	sol::table ExportLevelSequence(sol::state_view& Lua, FLuaSessionData& Session, UMetaHumanPerformance* Perf, const sol::table* Opts)
	{
		const TCHAR* Verb = TEXT("metahuman_performance_export");
		if (!Perf->CanExportAnimation())
		{
			return MakeFail(Lua, Session, Verb, TEXT("no animation data: process the performance first (CanExportAnimation() is false)"), TEXT("NoAnimationData"));
		}

		UMetaHumanPerformanceExportLevelSequenceSettings* Settings = NewObject<UMetaHumanPerformanceExportLevelSequenceSettings>(GetTransientPackage(), NAME_None, RF_Transient);
		Settings->bShowExportDialog = false;
		Settings->ExportRange = EPerformanceExportRange::ProcessingRange;
		Settings->PackagePath = FPackageName::GetLongPackagePath(Perf->GetPathName());
		Settings->AssetName = FString::Printf(TEXT("LS_%s"), *Perf->GetName());
		Settings->bExportVideoTrack = UMetaHumanPerformanceExportUtils::CanExportVideoTrack(Perf);
		Settings->bExportDepthTrack = false;
		Settings->bExportAudioTrack = UMetaHumanPerformanceExportUtils::CanExportAudioTrack(Perf);
		Settings->bExportIdentity = UMetaHumanPerformanceExportUtils::CanExportIdentity(Perf);
		Settings->bApplyLensDistortion = false;

		FString Err;
		if (Opts)
		{
			for (const auto& Pair : *Opts)
			{
				if (!Pair.first.is<std::string>())
				{
					return MakeFail(Lua, Session, Verb, TEXT("export option keys must be strings"));
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				const sol::object& Value = Pair.second;
				bool B = false;
				FString S;
				if (Key == TEXT("kind")) { continue; }
				else if (Key == TEXT("package_path"))
				{
					if (!ReadString(Value, Key, S, Err) || !ValidatePackagePath(S, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->PackagePath = S;
				}
				else if (Key == TEXT("asset_name"))
				{
					if (!ReadString(Value, Key, S, Err) || !ValidateAssetName(S, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->AssetName = S;
				}
				else if (Key == TEXT("export_range"))
				{
					EPerformanceExportRange E;
					if (!ReadEnum<EPerformanceExportRange>(Value, Key, E, Err)) return MakeFail(Lua, Session, Verb, Err);
					Settings->ExportRange = E;
				}
				else if (Key == TEXT("curve_interpolation"))
				{
					ERichCurveInterpMode E;
					if (!ReadEnum<ERichCurveInterpMode>(Value, Key, E, Err, &CurveInterpAliases())) return MakeFail(Lua, Session, Verb, Err);
					Settings->CurveInterpolation = E;
				}
				else if (Key == TEXT("export_video_track")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportVideoTrack = B; }
				else if (Key == TEXT("export_depth_track")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportDepthTrack = B; }
				else if (Key == TEXT("export_audio_track")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportAudioTrack = B; }
				else if (Key == TEXT("export_image_plane")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportImagePlane = B; }
				else if (Key == TEXT("export_depth_mesh")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportDepthMesh = B; }
				else if (Key == TEXT("export_camera")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportCamera = B; }
				else if (Key == TEXT("apply_lens_distortion")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bApplyLensDistortion = B; }
				else if (Key == TEXT("export_identity")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportIdentity = B; }
				else if (Key == TEXT("export_control_rig_track")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportControlRigTrack = B; }
				else if (Key == TEXT("enable_control_rig_head_movement")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bEnableControlRigHeadMovement = B; }
				else if (Key == TEXT("export_transform_track")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bExportTransformTrack = B; }
				else if (Key == TEXT("keep_frame_range")) { if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err); Settings->bKeepFrameRange = B; }
				else if (Key == TEXT("remove_redundant_keys"))
				{
					if (!ReadBool(Value, Key, B, Err)) return MakeFail(Lua, Session, Verb, Err);
#if NSAI_MH_PERF_57
					Settings->bRemoveRedundantKeys = B;
#else
					return MakeFail(Lua, Session, Verb, TEXT("'remove_redundant_keys' requires UE 5.7 (UMetaHumanPerformanceExportLevelSequenceSettings has no redundant-key option on this engine)"));
#endif
				}
				else
				{
					return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("unknown level_sequence export option '%s'"), *Key));
				}
			}
		}

		FString Existing;
		if (TargetAssetExists(Settings->PackagePath, Settings->AssetName, Existing))
		{
			return ExistsFailure(Lua, Session, Verb, Existing);
		}
		if (!Session.EnsurePackageNameEditable(Settings->PackagePath / Settings->AssetName, Verb))
		{
			return MakeFail(Lua, Session, Verb, Session.EditAccessFailure.IsEmpty() ? FString(TEXT("target package is not editable")) : Session.EditAccessFailure);
		}

		ULevelSequence* Sequence = UMetaHumanPerformanceExportUtils::ExportLevelSequence(Perf, Settings);
		if (!Sequence)
		{
			return MakeFail(Lua, Session, Verb, FString::Printf(TEXT("ExportLevelSequence returned null for %s/%s (see LogMetaHumanPerformance)"), *Settings->PackagePath, *Settings->AssetName), TEXT("EngineFailed"));
		}
		Session.CreatedAssetsThisSegment.Add(Sequence->GetPathName());

		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		Result["kind"] = "level_sequence";
		Result["path"] = TCHAR_TO_UTF8(*Sequence->GetPathName());
		Result["package_path"] = TCHAR_TO_UTF8(*Settings->PackagePath);
		Result["asset_name"] = TCHAR_TO_UTF8(*Sequence->GetName());
		Session.Log(FString::Printf(TEXT("[OK] %s -> %s"), Verb, *Sequence->GetPathName()));
		return Result;
	}
}

// ============================================================================
// BINDING
// ============================================================================

static void BindMetaHumanPerformance(sol::state& Lua, FLuaSessionData& Session)
{
	// ---- metahuman_performance_info(asset) ----
	Lua.set_function("metahuman_performance_info", [&Session](sol::object AssetObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		UMetaHumanPerformance* Perf = ResolvePerformance(AssetObj, Session, TEXT("metahuman_performance_info"));
		if (!Perf)
		{
			return sol::lua_nil;
		}

		sol::table T = LuaView.create_table();
		T["name"] = TCHAR_TO_UTF8(*Perf->GetName());
		T["path"] = TCHAR_TO_UTF8(*Perf->GetPathName());
		T["input_type"] = TCHAR_TO_UTF8(*NeoLuaEnum::ToString(Perf->InputType));
		T["footage"] = Perf->FootageCaptureData ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Perf->FootageCaptureData->GetPathName())) : sol::make_object(LuaView, sol::lua_nil);
		T["audio"] = Perf->Audio ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Perf->Audio->GetPathName())) : sol::make_object(LuaView, sol::lua_nil);
#if NSAI_MH_PERF_HAS_IDENTITY
		T["identity"] = Perf->Identity ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Perf->Identity->GetPathName())) : sol::make_object(LuaView, sol::lua_nil);
#else
		T["identity"] = sol::make_object(LuaView, sol::lua_nil);
#endif
		T["camera"] = TCHAR_TO_UTF8(*Perf->Camera);
		T["timecode_alignment"] = TCHAR_TO_UTF8(*NeoLuaEnum::ToString(Perf->TimecodeAlignment));
		T["start_frame"] = static_cast<double>(Perf->StartFrameToProcess);
		T["end_frame"] = static_cast<double>(Perf->EndFrameToProcess);
		const TRange<FFrameNumber>& Limit = Perf->GetProcessingLimitFrameRange();
		T["limit_start"] = Limit.GetLowerBoundValue().Value;
		T["limit_end"] = Limit.GetUpperBoundValue().Value;
		const FFrameRate FrameRate = Perf->GetFrameRate();
		T["frame_rate"] = FrameRate.AsDecimal();
		T["frame_rate_numerator"] = FrameRate.Numerator;
		T["frame_rate_denominator"] = FrameRate.Denominator;
		T["solve_type"] = TCHAR_TO_UTF8(*NeoLuaEnum::ToString(Perf->SolveType));
		T["head_movement_mode"] = TCHAR_TO_UTF8(*NeoLuaEnum::ToString(Perf->HeadMovementMode));
		T["skip_filtering"] = Perf->bSkipFiltering;
		T["skip_preview"] = Perf->bSkipPreview;
#if NSAI_MH_PERF_58
		T["easy_to_edit_curves"] = Perf->bEasyToEditControlCurves;
#endif
		T["skip_tongue_solve"] = Perf->bSkipTongueSolve;
		T["skip_per_vertex_solve"] = Perf->bSkipPerVertexSolve;
		T["skip_diagnostics"] = Perf->bSkipDiagnostics;
		T["realtime_audio"] = Perf->bRealtimeAudio;
		T["downmix_channels"] = Perf->bDownmixChannels;
		T["generate_blinks"] = Perf->bGenerateBlinks;
		T["audio_channel_index"] = static_cast<double>(Perf->AudioChannelIndex);
		T["head_stabilization"] = Perf->bHeadStabilization;
		T["show_frames_as_processed"] = Perf->bShowFramesAsTheyAreProcessed;
		T["user_excluded_frame_ranges"] = Perf->UserExcludedFrames.Num();
		T["processing_excluded_frame_ranges"] = Perf->ProcessingExcludedFrames.Num();
#if NSAI_MH_PERF_58
		T["body_tracking"] = Perf->bBodyTracking;
		T["face_tracking"] = Perf->bFaceTracking;
		T["auto_body_height"] = Perf->bAutoBodyHeight;
		T["body_height"] = Perf->BodyHeight;
		T["control_rig"] = Perf->ControlRigAssetReference.IsValid() ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Perf->ControlRigAssetReference.GetPathName())) : sol::make_object(LuaView, sol::lua_nil);
		// GetTotalPipelineStage() is unexported (h:575); local replica in MetaHumanPerformanceJobs.
		T["total_stages"] = NSAIMetaHumanPerformanceJobs::EstimateTotalPipelineStages(Perf);
		T["pipeline_frame_range_index"] = Perf->GetPipelineFrameRange();
		T["pipeline_frame_ranges"] = Perf->GetPipelineFrameRanges();
		T["has_animation_data"] = Perf->ContainsAnimationDataType(EFrameAnimationDataType::Any);
		T["has_face_animation_data"] = Perf->ContainsAnimationDataType(EFrameAnimationDataType::Face);
		T["has_body_animation_data"] = Perf->ContainsAnimationDataType(EFrameAnimationDataType::Body);
		T["can_export_body"] = UMetaHumanPerformanceExportUtils::CanExportBodyAnimation(Perf);
#else
		T["control_rig"] = Perf->ControlRigClass.Get() ? sol::make_object(LuaView, NeoLuaStr::ToStdString(Perf->ControlRigClass.Get()->GetPathName())) : sol::make_object(LuaView, sol::lua_nil);
		T["has_animation_data"] = Perf->ContainsAnimationData();
#endif
		T["pipeline_stage"] = Perf->GetPipelineStage();
		T["is_processing"] = Perf->IsProcessing();
		const bool bCanProcess = Perf->CanProcess();
		T["can_process"] = bCanProcess;
		if (!bCanProcess)
		{
			T["cannot_process_reason"] = TCHAR_TO_UTF8(*Perf->GetCannotProcessTooltipText().ToString());
		}
		T["frame_count"] = static_cast<double>(Perf->AnimationData.Num());
		T["processed_frames"] = Perf->GetNumberOfProcessedFrames();
		T["can_export"] = Perf->CanExportAnimation();
		T["can_export_head_movement"] = UMetaHumanPerformanceExportUtils::CanExportHeadMovement(Perf);
		const TSet<FString> Curves = Perf->GetAnimationCurveNames();
		T["curve_count"] = Curves.Num();
		sol::table CurveNames = LuaView.create_table();
		int32 Index = 1;
		for (const FString& Curve : Curves)
		{
			CurveNames[Index++] = TCHAR_TO_UTF8(*Curve);
		}
		T["curve_names"] = CurveNames;
		T["current_job"] = NSAIMetaHumanPerformanceJobs::RunningJobId();
		T["available"] = true;
		return T;
	});

	// ---- metahuman_performance_configure(asset, opts) ----
	Lua.set_function("metahuman_performance_configure", [&Session](sol::object AssetObj, sol::object OptsObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_performance_configure");
		UMetaHumanPerformance* Perf = ResolvePerformance(AssetObj, Session, Verb);
		if (!Perf)
		{
			return MakeFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanPerformance asset"), TEXT("InvalidAsset"));
		}
		if (!OptsObj.is<sol::table>())
		{
			return MakeFail(LuaView, Session, Verb, TEXT("opts must be a table"));
		}
		FPerfConfig Config;
		FString Err;
		if (!StagePerfConfig(OptsObj.as<sol::table>(), Config, Err))
		{
			return MakeFail(LuaView, Session, Verb, Err, TEXT("Rejected"));
		}
		if (Config.IsEmpty())
		{
			return MakeFail(LuaView, Session, Verb, TEXT("opts has no keys to apply"));
		}
		return ConfigureInTransaction(LuaView, Session, Verb, Perf, Config);
	});

	// ---- metahuman_performance_start(asset, opts?) ----
	Lua.set_function("metahuman_performance_start", [&Session](sol::object AssetObj, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_performance_start");
		UMetaHumanPerformance* Perf = ResolvePerformance(AssetObj, Session, Verb);
		if (!Perf)
		{
			return MakeFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanPerformance asset"), TEXT("InvalidAsset"));
		}

		bool bBlocking = false;
		if (OptsOpt.has_value())
		{
			sol::table Opts = OptsOpt.value();
			sol::table ConfigureOpts = LuaView.create_table();
			bool bHasConfigure = false;
			for (const auto& Pair : Opts)
			{
				if (!Pair.first.is<std::string>())
				{
					return MakeFail(LuaView, Session, Verb, TEXT("opts keys must be strings"));
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				if (Key == TEXT("blocking"))
				{
					FString Err;
					if (!ReadBool(Pair.second, Key, bBlocking, Err))
					{
						return MakeFail(LuaView, Session, Verb, Err);
					}
				}
				else
				{
					ConfigureOpts[Pair.first] = Pair.second;
					bHasConfigure = true;
				}
			}
			if (bHasConfigure)
			{
				FPerfConfig Config;
				FString Err;
				if (!StagePerfConfig(ConfigureOpts, Config, Err))
				{
					return MakeFail(LuaView, Session, Verb, Err, TEXT("Rejected"));
				}
				sol::table Applied = ConfigureInTransaction(LuaView, Session, Verb, Perf, Config);
				if (!Applied["ok"].get_or(false))
				{
					return Applied;
				}
			}
		}

		FString Error;
		FString Code;
		const int32 JobId = NSAIMetaHumanPerformanceJobs::Start(Perf, bBlocking, Error, Code);
		if (JobId <= 0)
		{
			return MakeFail(LuaView, Session, Verb, Error, Code);
		}
		NSAIMetaHumanPerformanceJobs::FJobSnapshot Job;
		NSAIMetaHumanPerformanceJobs::GetSnapshot(JobId, Job);
		sol::table Result = JobToTable(LuaView, Job);
		Result["ok"] = true;
		Session.Log(FString::Printf(TEXT("[OK] %s(%s, blocking=%s) -> job %d (%s)"), Verb, *Perf->GetName(), bBlocking ? TEXT("true") : TEXT("false"), JobId, *Job.Status));
		return Result;
	});

	// ---- metahuman_performance_status(id) ----
	Lua.set_function("metahuman_performance_status", [&Session](sol::object IdObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		int32 Id = 0;
		if (!ReadJobId(IdObj, Id))
		{
			Session.Log(TEXT("[FAIL] metahuman_performance_status -> id must be an integer job id returned by metahuman_performance_start()"));
			return sol::lua_nil;
		}
		NSAIMetaHumanPerformanceJobs::FJobSnapshot Job;
		if (!NSAIMetaHumanPerformanceJobs::GetSnapshot(Id, Job))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_status(%d) -> unknown job. Retry with an id returned by metahuman_performance_start()."), Id));
			return sol::lua_nil;
		}
		return JobToTable(LuaView, Job);
	});

	// ---- metahuman_performance_cancel(id) ----
	Lua.set_function("metahuman_performance_cancel", [&Session](sol::object IdObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		int32 Id = 0;
		if (!ReadJobId(IdObj, Id))
		{
			Session.Log(TEXT("[FAIL] metahuman_performance_cancel -> id must be an integer job id returned by metahuman_performance_start()"));
			return sol::make_object(LuaView, false);
		}
		FString Error;
		const bool bOk = NSAIMetaHumanPerformanceJobs::Cancel(Id, Error);
		if (bOk)
		{
			Session.Log(FString::Printf(TEXT("[OK] metahuman_performance_cancel(%d) -> cancel requested"), Id));
		}
		else
		{
			Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_cancel(%d) -> %s"), Id, *Error));
		}
		return sol::make_object(LuaView, bOk);
	});

	// ---- metahuman_performance_jobs() ----
	Lua.set_function("metahuman_performance_jobs", [](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		sol::table Result = LuaView.create_table();
		sol::table Items = LuaView.create_table();
		int32 Index = 1;
		for (const NSAIMetaHumanPerformanceJobs::FJobSnapshot& Job : NSAIMetaHumanPerformanceJobs::List())
		{
			Items[Index++] = JobToTable(LuaView, Job);
		}
		Result["items"] = Items;
		Result["total"] = Index - 1;
		Result["available"] = NSAIMetaHumanPerformanceJobs::IsSupported();
		Result["running_id"] = NSAIMetaHumanPerformanceJobs::RunningJobId();
		return Result;
	});

	// ---- metahuman_performance_get_animation_data(asset, opts?) ----
	Lua.set_function("metahuman_performance_get_animation_data", [&Session](sol::object AssetObj, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_performance_get_animation_data");
		UMetaHumanPerformance* Perf = ResolvePerformance(AssetObj, Session, Verb);
		if (!Perf)
		{
			return sol::lua_nil;
		}

		int32 Start = 0;
		int32 End = -1;
		int32 Limit = 32;
		bool bIncludePose = true;
		bool bIncludeCurves = true;
		bool bIncludeBody = false;
		TSet<FString> CurveFilter;
		if (OptsOpt.has_value())
		{
			FString Err;
			for (const auto& Pair : OptsOpt.value())
			{
				if (!Pair.first.is<std::string>())
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> opts keys must be strings"), Verb));
					return sol::lua_nil;
				}
				const FString Key = NeoLuaStr::ToFString(Pair.first.as<std::string>());
				const sol::object& Value = Pair.second;
				bool bOk = true;
				if (Key == TEXT("start_frame")) bOk = ReadNonNegativeInt(Value, Key, Start, Err);
				else if (Key == TEXT("end_frame")) bOk = ReadNonNegativeInt(Value, Key, End, Err);
				else if (Key == TEXT("limit")) bOk = ReadNonNegativeInt(Value, Key, Limit, Err);
				else if (Key == TEXT("include_pose")) bOk = ReadBool(Value, Key, bIncludePose, Err);
				else if (Key == TEXT("include_curves")) bOk = ReadBool(Value, Key, bIncludeCurves, Err);
				else if (Key == TEXT("include_body"))
				{
					bOk = ReadBool(Value, Key, bIncludeBody, Err);
#if !NSAI_MH_PERF_58
					if (bOk && bIncludeBody)
					{
						bOk = false;
						Err = TEXT("'include_body' requires UE 5.8 (body animation data)");
					}
#endif
				}
				else if (Key == TEXT("curves"))
				{
					if (!Value.is<sol::table>())
					{
						bOk = false;
						Err = TEXT("'curves' must be an array of curve names");
					}
					else
					{
						for (const auto& CurvePair : Value.as<sol::table>())
						{
							if (!CurvePair.second.is<std::string>())
							{
								bOk = false;
								Err = TEXT("'curves' entries must be strings");
								break;
							}
							CurveFilter.Add(NeoLuaStr::ToFString(CurvePair.second.as<std::string>()));
						}
					}
				}
				else
				{
					bOk = false;
					Err = FString::Printf(TEXT("unknown option '%s'"), *Key);
				}
				if (!bOk)
				{
					Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), Verb, *Err));
					return sol::lua_nil;
				}
			}
		}

		// UMetaHumanPerformance::GetAnimationData indexes AnimationData[Index] with no
		// bounds check (MetaHumanPerformance.cpp:3213-3226); clamp before calling.
		const int64 Total64 = Perf->AnimationData.Num();
		const int32 Total = static_cast<int32>(FMath::Min<int64>(Total64, TNumericLimits<int32>::Max()));
		const int32 ClampedStart = FMath::Clamp(Start, 0, Total);
		int32 ClampedEnd = (End < 0) ? Total : FMath::Clamp(End, ClampedStart, Total);
		Limit = FMath::Clamp(Limit, 0, 2048);
		bool bTruncated = false;
		if (ClampedEnd - ClampedStart > Limit)
		{
			ClampedEnd = ClampedStart + Limit;
			bTruncated = true;
		}
		const TArray<FFrameAnimationData> Frames = (ClampedEnd > ClampedStart)
			? Perf->GetAnimationData(ClampedStart, ClampedEnd)
			: TArray<FFrameAnimationData>();

		sol::table Result = LuaView.create_table();
		Result["ok"] = true;
		Result["frame_count"] = static_cast<double>(Total64);
		Result["start_frame"] = ClampedStart;
		Result["end_frame"] = ClampedEnd;
		Result["returned"] = Frames.Num();
		Result["truncated"] = bTruncated;
		Result["processed_frames"] = Perf->GetNumberOfProcessedFrames();

		sol::table CurveNames = LuaView.create_table();
		int32 NameIndex = 1;
		for (const FString& Curve : Perf->GetAnimationCurveNames())
		{
			CurveNames[NameIndex++] = TCHAR_TO_UTF8(*Curve);
		}
		Result["curve_names"] = CurveNames;

		sol::table FramesTable = LuaView.create_table();
		for (int32 Offset = 0; Offset < Frames.Num(); ++Offset)
		{
			const FFrameAnimationData& Frame = Frames[Offset];
			sol::table F = LuaView.create_table();
			F["index"] = ClampedStart + Offset;
			F["quality"] = TCHAR_TO_UTF8(*NeoLuaEnum::ToString(Frame.AnimationQuality));
#if NSAI_MH_PERF_58
			F["has_data"] = Frame.ContainsData(EFrameAnimationDataType::Any);
			F["has_face_data"] = Frame.ContainsData(EFrameAnimationDataType::Face);
			F["has_body_data"] = Frame.ContainsData(EFrameAnimationDataType::Body);
#else
			F["has_data"] = !Frame.AnimationData.IsEmpty();
#endif
			if (bIncludePose)
			{
				F["pose"] = TransformTable(LuaView, Frame.Pose);
			}
			if (bIncludeCurves)
			{
				sol::table Curves = LuaView.create_table();
				for (const TPair<FString, float>& Pair : Frame.AnimationData)
				{
					if (CurveFilter.Num() == 0 || CurveFilter.Contains(Pair.Key))
					{
						Curves[TCHAR_TO_UTF8(*Pair.Key)] = Pair.Value;
					}
				}
				F["curves"] = Curves;
				F["curve_count"] = Frame.AnimationData.Num();
			}
#if NSAI_MH_PERF_58
			if (bIncludeBody)
			{
				sol::table Body = LuaView.create_table();
				for (const TPair<FString, FTransform>& Pair : Frame.BodyAnimationData)
				{
					Body[TCHAR_TO_UTF8(*Pair.Key)] = TransformTable(LuaView, Pair.Value);
				}
				F["body"] = Body;
				F["body_bone_count"] = Frame.BodyAnimationData.Num();
			}
#endif
			FramesTable[Offset + 1] = F;
		}
		Result["frames"] = FramesTable;
		Session.Log(FString::Printf(TEXT("[OK] %s -> %d frame(s) of %lld (start=%d, end=%d%s)"), Verb, Frames.Num(), Total64, ClampedStart, ClampedEnd, bTruncated ? TEXT(", truncated") : TEXT("")));
		return Result;
	});

	// ---- metahuman_performance_export(asset, opts?) ----
	Lua.set_function("metahuman_performance_export", [&Session](sol::object AssetObj, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		const TCHAR* Verb = TEXT("metahuman_performance_export");
		UMetaHumanPerformance* Perf = ResolvePerformance(AssetObj, Session, Verb);
		if (!Perf)
		{
			return MakeFail(LuaView, Session, Verb, TEXT("could not resolve a MetaHumanPerformance asset"), TEXT("InvalidAsset"));
		}
		if (Perf->IsProcessing())
		{
			return MakeFail(LuaView, Session, Verb, TEXT("refused: the performance is still processing"), TEXT("AlreadyProcessing"));
		}
		FString Kind = TEXT("animation");
		if (OptsOpt.has_value())
		{
			sol::object KindObj = OptsOpt.value()["kind"];
			if (KindObj.valid() && !KindObj.is<sol::lua_nil_t>())
			{
				FString Err;
				if (!ReadString(KindObj, TEXT("kind"), Kind, Err))
				{
					return MakeFail(LuaView, Session, Verb, Err);
				}
			}
		}
		const sol::table* Opts = OptsOpt.has_value() ? &OptsOpt.value() : nullptr;
		if (Kind.Equals(TEXT("animation"), ESearchCase::IgnoreCase) || Kind.Equals(TEXT("anim_sequence"), ESearchCase::IgnoreCase))
		{
			return ExportAnimation(LuaView, Session, Perf, Opts);
		}
		if (Kind.Equals(TEXT("level_sequence"), ESearchCase::IgnoreCase))
		{
			return ExportLevelSequence(LuaView, Session, Perf, Opts);
		}
		return MakeFail(LuaView, Session, Verb, FString::Printf(TEXT("unknown kind '%s' (expected 'animation' or 'level_sequence')"), *Kind));
	});
}

#else // !NSAI_METAHUMAN_PERFORMANCE_JOBS

static void BindMetaHumanPerformance(sol::state& Lua, FLuaSessionData& Session)
{
	// Structured "unsupported" surface: same verb names, no missing symbols.
	static const char* UnsupportedMessage =
		"unsupported: MetaHuman Performance processing needs the MetaHuman (Animator) plugin with the MetaHumanPerformance module compiled into NSAI_MetaHuman_Integration";

	auto Unsupported = [&Session](const char* Verb, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		Session.Log(FString::Printf(TEXT("[FAIL] %s -> %s"), UTF8_TO_TCHAR(Verb), UTF8_TO_TCHAR(UnsupportedMessage)));
		sol::table T = LuaView.create_table();
		T["ok"] = false;
		T["error"] = UnsupportedMessage;
		T["code"] = "Unsupported";
		T["supported"] = false;
		return T;
	};

	Lua.set_function("metahuman_performance_info", [Unsupported](sol::object, sol::this_state S) -> sol::object { Unsupported("metahuman_performance_info", S); return sol::lua_nil; });
	Lua.set_function("metahuman_performance_configure", [Unsupported](sol::object, sol::object, sol::this_state S) -> sol::object { return Unsupported("metahuman_performance_configure", S); });
	Lua.set_function("metahuman_performance_start", [Unsupported](sol::object, sol::optional<sol::table>, sol::this_state S) -> sol::object { return Unsupported("metahuman_performance_start", S); });
	Lua.set_function("metahuman_performance_status", [&Session](sol::object IdObj, sol::this_state) -> sol::object
	{
		int32 Id = 0;
		if (!ReadJobId(IdObj, Id))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_status -> id must be an integer (%s)"), UTF8_TO_TCHAR(UnsupportedMessage)));
			return sol::lua_nil;
		}
		Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_status(%d) -> unknown job (%s)"), Id, UTF8_TO_TCHAR(UnsupportedMessage)));
		return sol::lua_nil;
	});
	Lua.set_function("metahuman_performance_cancel", [&Session](sol::object IdObj, sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		int32 Id = 0;
		if (!ReadJobId(IdObj, Id))
		{
			Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_cancel -> id must be an integer (%s)"), UTF8_TO_TCHAR(UnsupportedMessage)));
			return sol::make_object(LuaView, false);
		}
		Session.Log(FString::Printf(TEXT("[FAIL] metahuman_performance_cancel(%d) -> unknown job (%s)"), Id, UTF8_TO_TCHAR(UnsupportedMessage)));
		return sol::make_object(LuaView, false);
	});
	Lua.set_function("metahuman_performance_jobs", [](sol::this_state S) -> sol::object
	{
		sol::state_view LuaView(S);
		sol::table Result = LuaView.create_table();
		Result["items"] = LuaView.create_table();
		Result["total"] = 0;
		Result["available"] = false;
		Result["running_id"] = 0;
		Result["error"] = UnsupportedMessage;
		return Result;
	});
	Lua.set_function("metahuman_performance_get_animation_data", [Unsupported](sol::object, sol::optional<sol::table>, sol::this_state S) -> sol::object { Unsupported("metahuman_performance_get_animation_data", S); return sol::lua_nil; });
	Lua.set_function("metahuman_performance_export", [Unsupported](sol::object, sol::optional<sol::table>, sol::this_state S) -> sol::object { return Unsupported("metahuman_performance_export", S); });
}

#endif // NSAI_METAHUMAN_PERFORMANCE_JOBS

namespace NSAIMetaHumanExtension
{
	const TArray<FLuaFunctionDoc>& GetMetaHumanPerformanceLuaDocs()
	{
		return MetaHumanPerformanceDocs;
	}

	void BindMetaHumanPerformanceLua(sol::state& Lua, FLuaSessionData& Session)
	{
		BindMetaHumanPerformance(Lua, Session);
	}
}

#endif // WITH_NSAI_METAHUMAN_INTEGRATION
