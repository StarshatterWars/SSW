// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/PlaytestRecordingManifest.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	TSharedRef<FJsonObject> PlaytestStampJson(const FPlaytestStamp& Stamp)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("game_time"), Stamp.GameTime);
		Obj->SetNumberField(TEXT("frame"), static_cast<double>(Stamp.Frame));
		Obj->SetNumberField(TEXT("wall"), Stamp.Wall);
		return Obj;
	}
}

TSharedRef<FJsonObject> PlaytestRecordingManifest::ToJson(const FPlaytestRecordingSummary& S)
{
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schema"), 1);
	Root->SetStringField(TEXT("recording_id"), S.Id);
	Root->SetStringField(TEXT("label"), S.Label);
	Root->SetNumberField(TEXT("pie_instance"), S.PIEInstance);
	Root->SetStringField(TEXT("state"), PlaytestRecordStateName(S.State));
	Root->SetStringField(TEXT("stopped_reason"), S.StoppedReason);
	Root->SetStringField(TEXT("map"), S.Map);
	Root->SetStringField(TEXT("net_mode"), S.NetMode);
	Root->SetStringField(TEXT("capture"), S.CaptureMode);
	Root->SetObjectField(TEXT("started"), PlaytestStampJson(S.Started));
	Root->SetObjectField(TEXT("stopped"), PlaytestStampJson(S.Stopped));
	Root->SetNumberField(TEXT("duration_game"), S.DurationGame);
	Root->SetNumberField(TEXT("duration_wall"), S.DurationWall);
	Root->SetStringField(TEXT("output_dir"), S.OutputDir);

	TSharedRef<FJsonObject> Stills = MakeShared<FJsonObject>();
	Stills->SetStringField(TEXT("format"), S.StillFormat);
	Stills->SetNumberField(TEXT("interval"), S.StillInterval);
	Stills->SetNumberField(TEXT("max_dimension"), S.MaxDimension);
	Stills->SetStringField(TEXT("dir"), S.StillsDir);
	Stills->SetNumberField(TEXT("count"), S.Stills.Num());
	TArray<TSharedPtr<FJsonValue>> Frames;
	for (const FPlaytestStillRow& Row : S.Stills)
	{
		TSharedRef<FJsonObject> F = MakeShared<FJsonObject>();
		F->SetNumberField(TEXT("index"), Row.Index);
		F->SetStringField(TEXT("file"), Row.File);
		F->SetNumberField(TEXT("game_time"), Row.GameTime);
		F->SetNumberField(TEXT("frame"), static_cast<double>(Row.Frame));
		F->SetNumberField(TEXT("wall_delta"), Row.WallDelta);
		F->SetNumberField(TEXT("width"), Row.Width);
		F->SetNumberField(TEXT("height"), Row.Height);
		F->SetNumberField(TEXT("mean_luma"), Row.MeanLuma);
		F->SetNumberField(TEXT("near_black_pct"), Row.NearBlackPct);
		F->SetBoolField(TEXT("burst"), Row.bBurst);
		Frames.Add(MakeShared<FJsonValueObject>(F));
	}
	Stills->SetArrayField(TEXT("frames"), Frames);
	Root->SetObjectField(TEXT("stills"), Stills);

	TArray<TSharedPtr<FJsonValue>> Marks;
	for (const FPlaytestMark& Mark : S.Marks)
	{
		TSharedRef<FJsonObject> M = MakeShared<FJsonObject>();
		M->SetStringField(TEXT("name"), Mark.Name);
		M->SetStringField(TEXT("note"), Mark.Note);
		M->SetNumberField(TEXT("game_time"), Mark.GameTime);
		M->SetNumberField(TEXT("frame"), static_cast<double>(Mark.Frame));
		M->SetNumberField(TEXT("wall_delta"), Mark.WallDelta);
		M->SetNumberField(TEXT("nearest_still"), Mark.NearestStill);
		Marks.Add(MakeShared<FJsonValueObject>(M));
	}
	Root->SetArrayField(TEXT("marks"), Marks);

	if (S.Video.bActive || !S.Video.Path.IsEmpty())
	{
		TSharedRef<FJsonObject> V = MakeShared<FJsonObject>();
		V->SetStringField(TEXT("backend"), S.Video.Backend);
		V->SetStringField(TEXT("codec"), S.Video.Codec);
		V->SetStringField(TEXT("container"), TEXT("mp4"));
		V->SetStringField(TEXT("path"), S.Video.Path);
		V->SetStringField(TEXT("index_path"), S.Video.IndexPath);
		V->SetNumberField(TEXT("framerate"), S.Video.Framerate);
		V->SetNumberField(TEXT("width"), S.Video.Width);
		V->SetNumberField(TEXT("height"), S.Video.Height);
		V->SetNumberField(TEXT("frame_count"), S.Video.FrameCount);
		V->SetStringField(TEXT("fallback_reason"), S.Video.FallbackReason);
		Root->SetObjectField(TEXT("video"), V);
	}
	else
	{
		Root->SetField(TEXT("video"), MakeShared<FJsonValueNull>());
		Root->SetStringField(TEXT("video_backend"), S.Video.Backend);
		Root->SetStringField(TEXT("video_fallback_reason"), S.Video.FallbackReason);
	}

	TSharedRef<FJsonObject> Stats = MakeShared<FJsonObject>();
	Stats->SetNumberField(TEXT("mean_luma_avg"), S.Stills.Num() ? S.Stats.MeanLumaSum / S.Stills.Num() : 0.0);
	Stats->SetNumberField(TEXT("near_black_frames"), S.Stats.NearBlackFrames);
	Stats->SetNumberField(TEXT("dropped_readbacks"), S.Stats.DroppedReadbacks);
	Stats->SetNumberField(TEXT("dropped_stills"), S.Stats.DroppedStills);
	Stats->SetNumberField(TEXT("dropped_video_frames"), S.Stats.DroppedVideoFrames);
	Root->SetObjectField(TEXT("stats"), Stats);
	return Root;
}

bool PlaytestRecordingManifest::Save(const FPlaytestRecordingSummary& Summary, FString& OutError)
{
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	if (!FJsonSerializer::Serialize(ToJson(Summary), Writer))
	{
		OutError = TEXT("JSON serialization failed.");
		return false;
	}
	if (!FFileHelper::SaveStringToFile(Text, *Summary.ManifestPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Could not write %s"), *Summary.ManifestPath);
		return false;
	}
	return true;
}
