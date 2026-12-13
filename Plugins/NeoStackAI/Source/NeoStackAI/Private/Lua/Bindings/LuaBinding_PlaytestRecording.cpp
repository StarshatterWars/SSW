// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Lua/LuaBindingRegistry.h"
#include "Lua/LuaStr.h"

#include "HAL/FileManager.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Playtest/Recording/PlaytestRecorder.h"
#include "Playtest/Recording/PlaytestRecordingRegistry.h"
#include "Playtest/Recording/PlaytestStillEncoder.h"
#include "Tools/NeoStackToolBase.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	constexpr int32 RecReviewDefaultMaxFrames = 8;
	constexpr int32 RecReviewMaxFrames = 24;
	constexpr int32 RecReviewDefaultMaxDimension = 512;
	constexpr int64 RecReviewPerImageBudget = 2400 * 1024;
	constexpr int64 RecReviewTotalBudget = 16 * 1024 * 1024;
	constexpr int32 RecReviewJpegQuality = 85;

	sol::table RecFail(sol::state_view Lua, const FString& Status, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = false;
		Result["status"] = TCHAR_TO_UTF8(*Status);
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	sol::table RecOk(sol::state_view Lua, const FString& Message)
	{
		sol::table Result = Lua.create_table();
		Result["ok"] = true;
		Result["status"] = "ok";
		Result["message"] = TCHAR_TO_UTF8(*Message);
		return Result;
	}

	bool RecHas(const sol::table& Opts, const char* Key)
	{
		const sol::object Value = Opts[Key];
		return Value.valid() && Value != sol::lua_nil;
	}

	bool RecReadNumber(const sol::table& Opts, const char* Key, double Min, double Max, double& InOut, FString& Error)
	{
		if (!RecHas(Opts, Key))
		{
			return true;
		}
		const sol::object Value = Opts[Key];
		if (!Value.is<double>())
		{
			Error = FString::Printf(TEXT("%s must be a number."), UTF8_TO_TCHAR(Key));
			return false;
		}
		const double V = Value.as<double>();
		if (!FMath::IsFinite(V) || V < Min || V > Max)
		{
			Error = FString::Printf(TEXT("%s must be between %g and %g."), UTF8_TO_TCHAR(Key), Min, Max);
			return false;
		}
		InOut = V;
		return true;
	}

	bool RecReadInt(const sol::table& Opts, const char* Key, int32 Min, int32 Max, int32& InOut, FString& Error)
	{
		double V = InOut;
		if (!RecReadNumber(Opts, Key, Min, Max, V, Error))
		{
			return false;
		}
		if (V != FMath::TruncToDouble(V))
		{
			Error = FString::Printf(TEXT("%s must be an integer."), UTF8_TO_TCHAR(Key));
			return false;
		}
		InOut = static_cast<int32>(V);
		return true;
	}

	bool RecReadBool(const sol::table& Opts, const char* Key, bool& InOut, FString& Error)
	{
		if (!RecHas(Opts, Key))
		{
			return true;
		}
		const sol::object Value = Opts[Key];
		if (!Value.is<bool>())
		{
			Error = FString::Printf(TEXT("%s must be a boolean."), UTF8_TO_TCHAR(Key));
			return false;
		}
		InOut = Value.as<bool>();
		return true;
	}

	FString RecReadString(const sol::table& Opts, const char* Key)
	{
		return NeoLuaStr::ToFString(Opts.get_or<std::string>(Key, ""));
	}

	bool RecParseConfig(const sol::table& Opts, FPlaytestRecordConfig& Cfg, FString& Error)
	{
		int32 PIEInstance = 0;
		if (RecHas(Opts, "pie_instance"))
		{
			if (!RecReadInt(Opts, "pie_instance", 0, MAX_int32, PIEInstance, Error))
			{
				return false;
			}
			Cfg.PIEInstance = PIEInstance;
		}
		if (!RecReadNumber(Opts, "max_duration", 0.1, 900.0, Cfg.MaxDuration, Error)
			|| !RecReadInt(Opts, "max_stills", 1, 3600, Cfg.MaxStills, Error)
			|| !RecReadBool(Opts, "arm", Cfg.bArm, Error))
		{
			return false;
		}
		Cfg.Label = RecReadString(Opts, "label");

		if (RecHas(Opts, "stills"))
		{
			const sol::object StillsObj = Opts["stills"];
			if (!StillsObj.is<sol::table>())
			{
				Error = TEXT("stills must be a table.");
				return false;
			}
			const sol::table Stills = StillsObj.as<sol::table>();
			if (!RecReadNumber(Stills, "interval", 0.016, 5.0, Cfg.StillInterval, Error)
				|| !RecReadInt(Stills, "max_dimension", 64, 2048, Cfg.MaxDimension, Error))
			{
				return false;
			}
			const FString Format = RecReadString(Stills, "format").ToLower();
			if (Format == TEXT("png"))
			{
				Cfg.bJpeg = false;
			}
			else if (!Format.IsEmpty() && Format != TEXT("jpeg") && Format != TEXT("jpg"))
			{
				Error = TEXT("stills.format must be 'jpeg' or 'png'.");
				return false;
			}
			const FString Capture = RecReadString(Stills, "capture").ToLower();
			if (Capture == TEXT("scene"))
			{
				Cfg.Capture = EPlaytestRecordCapture::Scene;
			}
			else if (!Capture.IsEmpty() && Capture != TEXT("player_view"))
			{
				Error = TEXT("stills.capture must be 'player_view' or 'scene'.");
				return false;
			}
		}

		if (RecHas(Opts, "video"))
		{
			const sol::object VideoObj = Opts["video"];
			if (VideoObj.is<bool>())
			{
				Cfg.bVideo = VideoObj.as<bool>();
			}
			else if (VideoObj.is<sol::table>())
			{
				const sol::table Video = VideoObj.as<sol::table>();
				if (!RecReadBool(Video, "enabled", Cfg.bVideo, Error)
					|| !RecReadInt(Video, "framerate", 1, 120, Cfg.Framerate, Error)
					|| !RecReadInt(Video, "bitrate", 0, 200000000, Cfg.Bitrate, Error))
				{
					return false;
				}
				const FString Codec = RecReadString(Video, "codec").ToLower();
				if (Codec == TEXT("h264") || Codec == TEXT("h265"))
				{
					Cfg.Codec = Codec;
				}
				else if (!Codec.IsEmpty())
				{
					Error = TEXT("video.codec must be 'h264' or 'h265'.");
					return false;
				}
			}
			else
			{
				Error = TEXT("video must be a boolean or a table.");
				return false;
			}
		}
		return true;
	}

	sol::table RecMarkTable(sol::state_view Lua, const FPlaytestMark& Mark)
	{
		sol::table T = Lua.create_table();
		T["name"] = TCHAR_TO_UTF8(*Mark.Name);
		T["note"] = TCHAR_TO_UTF8(*Mark.Note);
		T["game_time"] = Mark.GameTime;
		T["frame"] = static_cast<double>(Mark.Frame);
		T["wall_delta"] = Mark.WallDelta;
		if (Mark.NearestStill != INDEX_NONE)
		{
			T["nearest_still"] = Mark.NearestStill;
		}
		return T;
	}

	sol::table RecStillTable(sol::state_view Lua, const FPlaytestStillRow& Row, const FString& StillsDir)
	{
		sol::table T = Lua.create_table();
		T["index"] = Row.Index;
		T["file"] = TCHAR_TO_UTF8(*(StillsDir / Row.File));
		T["game_time"] = Row.GameTime;
		T["frame"] = static_cast<double>(Row.Frame);
		T["wall_delta"] = Row.WallDelta;
		T["width"] = Row.Width;
		T["height"] = Row.Height;
		T["mean_luma"] = Row.MeanLuma;
		T["near_black_pct"] = Row.NearBlackPct;
		T["burst"] = Row.bBurst;
		return T;
	}

	sol::table RecSummaryTable(sol::state_view Lua, const FPlaytestRecordingSummary& S, bool bIncludeStills)
	{
		sol::table T = Lua.create_table();
		T["recording_id"] = TCHAR_TO_UTF8(*S.Id);
		T["label"] = TCHAR_TO_UTF8(*S.Label);
		T["pie_instance"] = S.PIEInstance;
		T["state"] = TCHAR_TO_UTF8(PlaytestRecordStateName(S.State));
		T["stopped_reason"] = TCHAR_TO_UTF8(*S.StoppedReason);
		T["map"] = TCHAR_TO_UTF8(*S.Map);
		T["net_mode"] = TCHAR_TO_UTF8(*S.NetMode);
		T["capture"] = TCHAR_TO_UTF8(*S.CaptureMode);
		T["started_game_time"] = S.Started.GameTime;
		T["duration_game"] = S.DurationGame;
		T["duration_wall"] = S.DurationWall;
		T["still_count"] = S.Stills.Num();
		T["mark_count"] = S.Marks.Num();
		T["output_dir"] = TCHAR_TO_UTF8(*S.OutputDir);
		T["stills_dir"] = TCHAR_TO_UTF8(*S.StillsDir);
		T["manifest_path"] = TCHAR_TO_UTF8(*S.ManifestPath);
		T["still_format"] = TCHAR_TO_UTF8(*S.StillFormat);

		sol::table Marks = Lua.create_table();
		for (int32 I = 0; I < S.Marks.Num(); ++I)
		{
			Marks[I + 1] = RecMarkTable(Lua, S.Marks[I]);
		}
		T["marks"] = Marks;

		if (bIncludeStills)
		{
			sol::table Stills = Lua.create_table();
			for (int32 I = 0; I < S.Stills.Num(); ++I)
			{
				Stills[I + 1] = RecStillTable(Lua, S.Stills[I], S.StillsDir);
			}
			T["stills"] = Stills;
		}

		T["video_backend"] = TCHAR_TO_UTF8(*S.Video.Backend);
		if (S.Video.bActive || !S.Video.Path.IsEmpty())
		{
			sol::table V = Lua.create_table();
			V["backend"] = TCHAR_TO_UTF8(*S.Video.Backend);
			V["codec"] = TCHAR_TO_UTF8(*S.Video.Codec);
			V["container"] = "mp4";
			V["path"] = TCHAR_TO_UTF8(*S.Video.Path);
			V["index_path"] = TCHAR_TO_UTF8(*S.Video.IndexPath);
			V["frame_count"] = S.Video.FrameCount;
			V["framerate"] = S.Video.Framerate;
			V["width"] = S.Video.Width;
			V["height"] = S.Video.Height;
			if (!S.Video.FallbackReason.IsEmpty())
			{
				V["fallback_reason"] = TCHAR_TO_UTF8(*S.Video.FallbackReason);
			}
			T["video"] = V;
		}
		else
		{
			T["video_fallback_reason"] = TCHAR_TO_UTF8(*S.Video.FallbackReason);
		}

		sol::table Stats = Lua.create_table();
		Stats["mean_luma_avg"] = S.Stills.Num() ? S.Stats.MeanLumaSum / S.Stills.Num() : 0.0;
		Stats["near_black_frames"] = S.Stats.NearBlackFrames;
		Stats["dropped_readbacks"] = S.Stats.DroppedReadbacks;
		Stats["dropped_stills"] = S.Stats.DroppedStills;
		Stats["dropped_video_frames"] = S.Stats.DroppedVideoFrames;
		T["stats"] = Stats;
		return T;
	}

	FPlaytestRecorderPtr RecResolve(const sol::optional<sol::table>& OptsOpt, sol::state_view Lua, sol::table& OutFail)
	{
		FString Id;
		if (OptsOpt.has_value())
		{
			Id = RecReadString(OptsOpt.value(), "recording_id");
		}
		FString Status;
		FString Error;
		FPlaytestRecorderPtr Recorder = FPlaytestRecordingRegistry::Get().Resolve(Id, Status, Error);
		if (!Recorder.IsValid())
		{
			OutFail = RecFail(Lua, Status, Error);
		}
		return Recorder;
	}

	bool RecSelectFrames(const sol::table& Opts, const FPlaytestRecordingSummary& S, int32 MaxFrames,
		TArray<int32>& OutIndices, FString& Error)
	{
		const int32 Count = S.Stills.Num();
		if (Count == 0)
		{
			return true;
		}
		TArray<int32> Picked;
		int32 SelectorCount = 0;

		if (RecHas(Opts, "indices"))
		{
			++SelectorCount;
			const sol::object Obj = Opts["indices"];
			if (!Obj.is<sol::table>())
			{
				Error = TEXT("indices must be an array of still indices.");
				return false;
			}
			for (const auto& Pair : Obj.as<sol::table>())
			{
				if (!Pair.second.is<double>())
				{
					continue;
				}
				const int32 Want = static_cast<int32>(Pair.second.as<double>());
				const int32 Pos = S.Stills.IndexOfByPredicate([Want](const FPlaytestStillRow& R) { return R.Index == Want; });
				if (Pos != INDEX_NONE)
				{
					Picked.AddUnique(Pos);
				}
			}
		}
		if (RecHas(Opts, "marks"))
		{
			++SelectorCount;
			double Around = 0.25;
			if (!RecReadNumber(Opts, "around", 0.0, 30.0, Around, Error))
			{
				return false;
			}
			const sol::object Obj = Opts["marks"];
			TArray<FString> Names;
			if (Obj.is<std::string>())
			{
				Names.Add(NeoLuaStr::ToFString(Obj.as<std::string>()));
			}
			else if (Obj.is<sol::table>())
			{
				for (const auto& Pair : Obj.as<sol::table>())
				{
					if (Pair.second.is<std::string>())
					{
						Names.Add(NeoLuaStr::ToFString(Pair.second.as<std::string>()));
					}
				}
			}
			for (const FPlaytestMark& Mark : S.Marks)
			{
				if (Names.Num() > 0 && !Names.Contains(Mark.Name))
				{
					continue;
				}
				for (int32 Pos = 0; Pos < Count; ++Pos)
				{
					if (FMath::Abs(S.Stills[Pos].GameTime - Mark.GameTime) <= Around)
					{
						Picked.AddUnique(Pos);
					}
				}
			}
		}
		if (RecHas(Opts, "range"))
		{
			++SelectorCount;
			const sol::object Obj = Opts["range"];
			if (!Obj.is<sol::table>())
			{
				Error = TEXT("range must be {from=, to=} in game seconds.");
				return false;
			}
			const sol::table Range = Obj.as<sol::table>();
			double From = 0.0;
			double To = TNumericLimits<double>::Max();
			if (!RecReadNumber(Range, "from", 0.0, 1e9, From, Error) || !RecReadNumber(Range, "to", 0.0, 1e9, To, Error))
			{
				return false;
			}
			for (int32 Pos = 0; Pos < Count; ++Pos)
			{
				if (S.Stills[Pos].GameTime >= From && S.Stills[Pos].GameTime <= To)
				{
					Picked.AddUnique(Pos);
				}
			}
		}
		if (RecHas(Opts, "every_nth"))
		{
			++SelectorCount;
			int32 Nth = 1;
			if (!RecReadInt(Opts, "every_nth", 1, 100000, Nth, Error))
			{
				return false;
			}
			for (int32 Pos = 0; Pos < Count; Pos += Nth)
			{
				Picked.AddUnique(Pos);
			}
		}
		bool bFirstLast = false;
		if (!RecReadBool(Opts, "first_last", bFirstLast, Error))
		{
			return false;
		}
		if (bFirstLast)
		{
			++SelectorCount;
			Picked.AddUnique(0);
			Picked.AddUnique(Count - 1);
		}
		if (SelectorCount == 0)
		{
			const int32 Step = FMath::Max(1, FMath::CeilToInt(static_cast<float>(Count) / MaxFrames));
			for (int32 Pos = 0; Pos < Count; Pos += Step)
			{
				Picked.AddUnique(Pos);
			}
			Picked.AddUnique(Count - 1);
		}
		Picked.Sort();
		if (Picked.Num() > MaxFrames)
		{
			TArray<int32> Thinned;
			const double Step = static_cast<double>(Picked.Num() - 1) / FMath::Max(1, MaxFrames - 1);
			for (int32 I = 0; I < MaxFrames; ++I)
			{
				Thinned.AddUnique(Picked[FMath::RoundToInt(I * Step)]);
			}
			Picked = MoveTemp(Thinned);
		}
		OutIndices = MoveTemp(Picked);
		return true;
	}

	bool RecLoadImage(const FString& Path, const FPlaytestStillRow& Row, int32 MaxDimension, bool bJpegSource,
		FToolResultImage& OutImage, int64& OutBytes)
	{
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path))
		{
			return false;
		}
		const bool bFits = FMath::Max(Row.Width, Row.Height) <= MaxDimension && Bytes.Num() <= RecReviewPerImageBudget;
		if (bFits)
		{
			OutImage.Base64Data = FBase64::Encode(Bytes);
			OutImage.MimeType = bJpegSource ? TEXT("image/jpeg") : TEXT("image/png");
			OutImage.Width = Row.Width;
			OutImage.Height = Row.Height;
			OutBytes = Bytes.Num();
			return true;
		}

		IImageWrapperModule& Module = FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
		const TSharedPtr<IImageWrapper> Reader = Module.CreateImageWrapper(bJpegSource ? EImageFormat::JPEG : EImageFormat::PNG);
		TArray<uint8> Raw;
		if (!Reader.IsValid() || !Reader->SetCompressed(Bytes.GetData(), Bytes.Num())
			|| !Reader->GetRaw(ERGBFormat::BGRA, 8, Raw))
		{
			return false;
		}
		int32 Width = Reader->GetWidth();
		int32 Height = Reader->GetHeight();
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(Width * Height);
		FMemory::Memcpy(Pixels.GetData(), Raw.GetData(), Pixels.Num() * sizeof(FColor));
		PlaytestDownscaleNearest(Pixels, Width, Height, MaxDimension);
		const TSharedPtr<IImageWrapper> Writer = Module.CreateImageWrapper(EImageFormat::JPEG);
		if (!Writer.IsValid() || !Writer->SetRaw(Pixels.GetData(), Pixels.Num() * sizeof(FColor), Width, Height, ERGBFormat::BGRA, 8))
		{
			return false;
		}
		const TArray64<uint8> Encoded = Writer->GetCompressed(RecReviewJpegQuality);
		if (Encoded.Num() == 0 || Encoded.Num() > RecReviewPerImageBudget)
		{
			return false;
		}
		OutImage.Base64Data = FBase64::Encode(Encoded.GetData(), static_cast<uint32>(Encoded.Num()));
		OutImage.MimeType = TEXT("image/jpeg");
		OutImage.Width = Width;
		OutImage.Height = Height;
		OutBytes = Encoded.Num();
		return true;
	}
}

static TArray<FLuaFunctionDoc> PlaytestRecordingDocs = {
	{ TEXT("playtest_record_start(opts?)"),
	  TEXT("Start a timeline recording of one PIE viewport: a still track (timestamped JPEG/PNG with luma stats) plus hardware MP4 video when a video backend is available. opts: {pie_instance=0, stills={interval=0.25, max_dimension=1024, format='jpeg'|'png', capture='player_view'|'scene'}, video=true|{enabled, framerate=30, codec='h264'|'h265', bitrate}, max_duration=120, max_stills=600, arm=false, label=''}. arm=true records from the start of the next PIE session. The recording survives across execute_script calls; keep recording_id."),
	  TEXT("table") },
	{ TEXT("playtest_record_mark(name, opts?)"),
	  TEXT("Stamp a named mark on the live recording at the current PIE time and frame. opts: {recording_id, note}."),
	  TEXT("table") },
	{ TEXT("playtest_record_burst(opts?)"),
	  TEXT("Raise the still cadence for a short window so a fast event is densely sampled. opts: {recording_id, seconds=1.0, interval=0.05}."),
	  TEXT("table") },
	{ TEXT("playtest_record_stop(opts?)"),
	  TEXT("Finish the recording, finalize video and manifest.json, and return the summary. opts: {recording_id, discard=false}."),
	  TEXT("table") },
	{ TEXT("playtest_record_status(opts?)"),
	  TEXT("Summary of one recording (opts.recording_id, include_stills=false) or the list of all known recordings when no id is given."),
	  TEXT("table") },
	{ TEXT("playtest_record_review(opts?)"),
	  TEXT("Push a bounded sample of stills into the chat as images. opts: {recording_id, marks={'a','b'}, around=0.25, range={from,to}, every_nth=N, first_last=true, indices={...}, max_frames=8, max_dimension=512}. Frames over the wire budget are listed in dropped_for_budget with their paths."),
	  TEXT("table") },
	{ TEXT("playtest_record_forget(opts)"),
	  TEXT("Drop a stopped recording from the registry. opts: {recording_id, delete_files=false}."),
	  TEXT("table") },
};

REGISTER_LUA_BINDING(PlaytestRecording, PlaytestRecordingDocs, [](sol::state& Lua, FLuaSessionData& Session)
{
	Lua.set_function("playtest_record_start", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		FPlaytestRecordConfig Cfg;
		FString Error;
		if (OptsOpt.has_value() && !RecParseConfig(OptsOpt.value(), Cfg, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		FString Status;
		FPlaytestRecorderPtr Recorder = FPlaytestRecordingRegistry::Get().Start(Cfg, Status, Error);
		if (!Recorder.IsValid())
		{
			return RecFail(LuaView, Status, Error);
		}
		const FPlaytestRecordingSummary& Summary = Recorder->GetSummary();
		sol::table Result = RecOk(LuaView, Summary.State == EPlaytestRecordState::Armed
			? TEXT("Recording armed; it starts with the next PIE session.")
			: TEXT("Recording started."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Summary.Id);
		Result["state"] = TCHAR_TO_UTF8(PlaytestRecordStateName(Summary.State));
		Result["pie_instance"] = Summary.PIEInstance;
		Result["output_dir"] = TCHAR_TO_UTF8(*Summary.OutputDir);
		Result["video_backend"] = TCHAR_TO_UTF8(*Summary.Video.Backend);
		if (!Summary.Video.FallbackReason.IsEmpty())
		{
			Result["video_fallback_reason"] = TCHAR_TO_UTF8(*Summary.Video.FallbackReason);
		}
		return Result;
	});

	Lua.set_function("playtest_record_mark", [](const std::string& Name, sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		FPlaytestRecorderPtr Recorder = RecResolve(OptsOpt, LuaView, Fail);
		if (!Recorder.IsValid())
		{
			return Fail;
		}
		const FString Note = OptsOpt.has_value() ? RecReadString(OptsOpt.value(), "note") : FString();
		FPlaytestMark Mark;
		if (!Recorder->Mark(NeoLuaStr::ToFString(Name), Note, Mark))
		{
			return RecFail(LuaView, TEXT("not_recording"), TEXT("The recording is not capturing yet; wait for PIE and the viewport to bind."));
		}
		sol::table Result = RecOk(LuaView, TEXT("Mark recorded."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Recorder->Id());
		Result["mark"] = RecMarkTable(LuaView, Mark);
		return Result;
	});

	Lua.set_function("playtest_record_burst", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		FPlaytestRecorderPtr Recorder = RecResolve(OptsOpt, LuaView, Fail);
		if (!Recorder.IsValid())
		{
			return Fail;
		}
		double Seconds = 1.0;
		double Interval = 0.05;
		FString Error;
		if (OptsOpt.has_value()
			&& (!RecReadNumber(OptsOpt.value(), "seconds", 0.1, 10.0, Seconds, Error)
				|| !RecReadNumber(OptsOpt.value(), "interval", 0.016, 1.0, Interval, Error)))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		double Until = 0.0;
		if (!Recorder->Burst(Seconds, Interval, Until))
		{
			return RecFail(LuaView, TEXT("not_recording"), TEXT("The recording is not capturing yet."));
		}
		sol::table Result = RecOk(LuaView, TEXT("Burst window open; trigger the event now."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Recorder->Id());
		Result["burst_until_game_time"] = Until;
		Result["expected_stills_max"] = FMath::CeilToInt(Seconds / Interval);
		return Result;
	});

	Lua.set_function("playtest_record_stop", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		FPlaytestRecorderPtr Recorder = RecResolve(OptsOpt, LuaView, Fail);
		if (!Recorder.IsValid())
		{
			return Fail;
		}
		bool bDiscard = false;
		FString Error;
		if (OptsOpt.has_value() && !RecReadBool(OptsOpt.value(), "discard", bDiscard, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		const bool bWasLive = Recorder->IsLive();
		if (bWasLive)
		{
			Recorder->Stop(bDiscard ? TEXT("discarded") : TEXT("manual"));
		}
		if (bDiscard)
		{
			FString Status;
			FPlaytestRecordingRegistry::Get().Forget(Recorder->Id(), true, Status, Error);
		}
		sol::table Result = RecOk(LuaView, bWasLive ? TEXT("Recording stopped.") : TEXT("Recording was already stopped."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Recorder->Id());
		Result["recording"] = RecSummaryTable(LuaView, Recorder->GetSummary(), false);
		return Result;
	});

	Lua.set_function("playtest_record_status", [](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const FString Id = OptsOpt.has_value() ? RecReadString(OptsOpt.value(), "recording_id") : FString();
		if (Id.IsEmpty())
		{
			TArray<FPlaytestRecorderPtr> All;
			FPlaytestRecordingRegistry::Get().List(All);
			sol::table Result = RecOk(LuaView, FString::Printf(TEXT("%d recording(s) known."), All.Num()));
			Result["recording_count"] = All.Num();
			sol::table List = LuaView.create_table();
			for (int32 I = 0; I < All.Num(); ++I)
			{
				List[I + 1] = RecSummaryTable(LuaView, All[I]->GetSummary(), false);
			}
			Result["recordings"] = List;
			return Result;
		}
		FString Status;
		FString Error;
		FPlaytestRecorderPtr Recorder = FPlaytestRecordingRegistry::Get().Resolve(Id, Status, Error);
		if (!Recorder.IsValid())
		{
			return RecFail(LuaView, Status, Error);
		}
		bool bIncludeStills = false;
		if (!RecReadBool(OptsOpt.value(), "include_stills", bIncludeStills, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		sol::table Result = RecOk(LuaView, TEXT("Recording status."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Recorder->Id());
		Result["recording"] = RecSummaryTable(LuaView, Recorder->GetSummary(), bIncludeStills);
		return Result;
	});

	Lua.set_function("playtest_record_review", [&Session](sol::optional<sol::table> OptsOpt, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		sol::table Fail;
		FPlaytestRecorderPtr Recorder = RecResolve(OptsOpt, LuaView, Fail);
		if (!Recorder.IsValid())
		{
			return Fail;
		}
		int32 MaxFrames = RecReviewDefaultMaxFrames;
		int32 MaxDimension = RecReviewDefaultMaxDimension;
		FString Error;
		const sol::table Opts = OptsOpt.has_value() ? OptsOpt.value() : LuaView.create_table();
		if (!RecReadInt(Opts, "max_frames", 1, RecReviewMaxFrames, MaxFrames, Error)
			|| !RecReadInt(Opts, "max_dimension", 64, 2048, MaxDimension, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		const FPlaytestRecordingSummary& Summary = Recorder->GetSummary();
		TArray<int32> Positions;
		if (!RecSelectFrames(Opts, Summary, MaxFrames, Positions, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}

		TArray<FToolResultImage> Images;
		sol::table Frames = LuaView.create_table();
		sol::table Dropped = LuaView.create_table();
		int64 BytesPushed = 0;
		int32 FrameCount = 0;
		int32 DroppedCount = 0;
		const bool bJpeg = Summary.StillFormat == TEXT("jpeg");
		for (const int32 Pos : Positions)
		{
			const FPlaytestStillRow& Row = Summary.Stills[Pos];
			const FString Path = Summary.StillsDir / Row.File;
			FToolResultImage Image;
			int64 Bytes = 0;
			const bool bLoaded = RecLoadImage(Path, Row, MaxDimension, bJpeg, Image, Bytes);
			if (!bLoaded || BytesPushed + Bytes > RecReviewTotalBudget)
			{
				Dropped[++DroppedCount] = TCHAR_TO_UTF8(*Path);
				continue;
			}
			BytesPushed += Bytes;
			Images.Add(MoveTemp(Image));
			sol::table F = RecStillTable(LuaView, Row, Summary.StillsDir);
			sol::table Nearby = LuaView.create_table();
			int32 NearbyCount = 0;
			for (const FPlaytestMark& Mark : Summary.Marks)
			{
				if (FMath::Abs(Mark.GameTime - Row.GameTime) <= 0.5)
				{
					Nearby[++NearbyCount] = TCHAR_TO_UTF8(*Mark.Name);
				}
			}
			F["marks_nearby"] = Nearby;
			Frames[++FrameCount] = F;
		}
		Session.AddImages(Images);

		sol::table Result = RecOk(LuaView, FString::Printf(TEXT("Pushed %d frame(s) from recording %s."), FrameCount, *Summary.Id));
		Result["recording_id"] = TCHAR_TO_UTF8(*Summary.Id);
		Result["frame_count"] = FrameCount;
		Result["frames"] = Frames;
		Result["bytes_pushed"] = static_cast<double>(BytesPushed);
		Result["dropped_for_budget"] = Dropped;
		Result["dropped_count"] = DroppedCount;
		return Result;
	});

	Lua.set_function("playtest_record_forget", [](sol::table Opts, sol::this_state S) -> sol::table
	{
		sol::state_view LuaView(S);
		const FString Id = RecReadString(Opts, "recording_id");
		if (Id.IsEmpty())
		{
			return RecFail(LuaView, TEXT("invalid_request"), TEXT("recording_id is required."));
		}
		bool bDelete = false;
		FString Error;
		if (!RecReadBool(Opts, "delete_files", bDelete, Error))
		{
			return RecFail(LuaView, TEXT("invalid_request"), Error);
		}
		FString Status;
		if (!FPlaytestRecordingRegistry::Get().Forget(Id, bDelete, Status, Error))
		{
			return RecFail(LuaView, Status, Error);
		}
		sol::table Result = RecOk(LuaView, TEXT("Recording forgotten."));
		Result["recording_id"] = TCHAR_TO_UTF8(*Id);
		Result["forgotten"] = true;
		Result["files_deleted"] = bDelete;
		return Result;
	});
});
