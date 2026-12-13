// Copyright 2026 Betide Studio. All Rights Reserved.

#include "Playtest/Recording/PlaytestMp4Sink.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

bool FPlaytestMp4Sink::Begin(const FPlaytestVideoConfig& Config, const FString& OutputDir, FString& OutError)
{
	IFileManager::Get().MakeDirectory(*OutputDir, true);
	VideoPath = OutputDir / TEXT("video.mp4");
	IndexPath = OutputDir / TEXT("video_index.json");
	const NeoAnnexB::ECodec Codec = Config.Codec.Equals(TEXT("h265"), ESearchCase::IgnoreCase)
		? NeoAnnexB::ECodec::H265 : NeoAnnexB::ECodec::H264;
	return Writer.Begin(VideoPath, Codec, Config.Width, Config.Height, Config.Framerate, OutError);
}

void FPlaytestMp4Sink::Append(const FPlaytestVideoPacket& Packet)
{
	if (!Writer.IsOpen())
	{
		return;
	}
	if (!bHaveFirst)
	{
		FirstVideoTime = Packet.VideoTime;
		bHaveFirst = true;
	}
	const int32 Before = Writer.SampleCount();
	FString Error;
	if (!Writer.AppendSample(Packet.AnnexB, Packet.VideoTime - FirstVideoTime, Packet.bKeyframe, Error))
	{
		LastError = Error;
		return;
	}
	if (Writer.SampleCount() > Before)
	{
		Index.Add({ Before, Packet.GameTime, Packet.VideoTime - FirstVideoTime, Packet.bKeyframe });
	}
}

bool FPlaytestMp4Sink::Finalize(FString& OutVideoPath, FString& OutIndexPath, int32& OutFrameCount, FString& OutError)
{
	const int32 Count = Writer.SampleCount();
	if (!Writer.Finalize(OutError))
	{
		return false;
	}
	if (!LastError.IsEmpty())
	{
		OutError = LastError;
		return false;
	}

	TArray<TSharedPtr<FJsonValue>> Entries;
	for (const FIndexEntry& Entry : Index)
	{
		TSharedRef<FJsonObject> Obj = MakeShared<FJsonObject>();
		Obj->SetNumberField(TEXT("sample"), Entry.Sample);
		Obj->SetNumberField(TEXT("game_time"), Entry.GameTime);
		Obj->SetNumberField(TEXT("video_time"), Entry.VideoTime);
		Obj->SetBoolField(TEXT("keyframe"), Entry.bKeyframe);
		Entries.Add(MakeShared<FJsonValueObject>(Obj));
	}
	FString Text;
	const TSharedRef<TJsonWriter<>> JsonWriter = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Entries, JsonWriter);
	FFileHelper::SaveStringToFile(Text, *IndexPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

	OutVideoPath = VideoPath;
	OutIndexPath = IndexPath;
	OutFrameCount = Count;
	return true;
}
