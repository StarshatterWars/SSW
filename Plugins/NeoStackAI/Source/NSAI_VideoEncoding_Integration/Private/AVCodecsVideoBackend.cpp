// Copyright 2026 Betide Studio. All Rights Reserved.

#include "AVCodecsVideoBackend.h"

#include "RHI.h"
#include "RHIResources.h"
#include "Video/Encoders/SimpleVideoEncoder.h"
#include "Video/SimpleVideo.h"

namespace
{
	constexpr int32 AVCodecsMinBitrate = 3000000;
	constexpr int32 AVCodecsMaxBitrate = 25000000;
	constexpr int32 AVCodecsSilentFrameLimit = 90;

	int32 AVCodecsDefaultBitrate(int32 Width, int32 Height, int32 Framerate)
	{
		const double Raw = static_cast<double>(Width) * Height * Framerate * 0.1;
		return static_cast<int32>(FMath::Clamp(Raw, static_cast<double>(AVCodecsMinBitrate), static_cast<double>(AVCodecsMaxBitrate)));
	}
}

FString FAVCodecsVideoBackend::DetectBackendName()
{
#if PLATFORM_MAC
	return TEXT("avcodecs:vt");
#else
	if (IsRHIDeviceNVIDIA())
	{
		return TEXT("avcodecs:nvenc");
	}
	if (IsRHIDeviceAMD())
	{
		return TEXT("avcodecs:amf");
	}
	return TEXT("avcodecs");
#endif
}

FAVCodecsVideoBackend::FAVCodecsVideoBackend()
	: BackendName(DetectBackendName())
{
	Encoder.Reset(NewObject<USimpleVideoEncoder>());
}

FAVCodecsVideoBackend::~FAVCodecsVideoBackend()
{
	Encoder.Reset();
}

bool FAVCodecsVideoBackend::Open(const FPlaytestVideoConfig& Config, FString& OutError)
{
	if (!Encoder.IsValid())
	{
		OutError = TEXT("encoder_object_missing");
		return false;
	}
	if (Config.Format != PF_B8G8R8A8 && Config.Format != PF_A2B10G10R10)
	{
		OutError = FString::Printf(TEXT("unsupported_pixel_format_%d"), static_cast<int32>(Config.Format));
		return false;
	}
	FSimpleVideoEncoderConfig Cfg;
	Cfg.Width = Config.Width;
	Cfg.Height = Config.Height;
	Cfg.TargetFramerate = Config.Framerate;
	Cfg.TargetBitrate = Config.Bitrate > 0 ? Config.Bitrate : AVCodecsDefaultBitrate(Config.Width, Config.Height, Config.Framerate);
	Cfg.MaxBitrate = Cfg.TargetBitrate + Cfg.TargetBitrate / 2;

	const bool bWantH265 = Config.Codec.Equals(TEXT("h265"), ESearchCase::IgnoreCase);
	if (bWantH265 && Encoder->Open(ESimpleVideoCodec::H265, Cfg, false))
	{
		CodecName = TEXT("h265");
		return true;
	}
	if (Encoder->Open(ESimpleVideoCodec::H264, Cfg, false))
	{
		CodecName = TEXT("h264");
		return true;
	}
	OutError = TEXT("open_failed: no hardware encoder accepted the session (enable NVCodecs, AMFCodecs or VTCodecs for this GPU)");
	return false;
}

bool FAVCodecsVideoBackend::SubmitFrame(FRHITexture* Texture, double VideoTime, bool bForceKeyframe)
{
	if (!Encoder.IsValid() || !Encoder->IsOpen() || !Texture)
	{
		return false;
	}
	const bool bSent = Encoder->SendFrame(FTextureRHIRef(Texture), VideoTime, bForceKeyframe);
	if (bSent)
	{
		++FramesSent;
	}
	PullPackets_RenderThread();
	return bSent;
}

void FAVCodecsVideoBackend::PullPackets_RenderThread()
{
	TArray<FSimpleVideoPacket> Raw;
	Encoder->ReceivePackets(Raw);
	if (Raw.Num() == 0)
	{
		if (!bProducedBytes && ++PresentsWithoutBytes > AVCodecsSilentFrameLimit)
		{
			Encoder->Close();
		}
		return;
	}
	FScopeLock Guard(&PacketLock);
	for (const FSimpleVideoPacket& P : Raw)
	{
		const TArrayView64<uint8> Data = P.RawPacket.GetData();
		if (Data.Num() == 0)
		{
			continue;
		}
		bProducedBytes = true;
		FPlaytestVideoPacket Packet;
		Packet.AnnexB.Append(Data.GetData(), Data.Num());
		Packet.VideoTime = static_cast<double>(P.RawPacket.Timestamp) / 1000.0;
		Packet.Index = NextIndex++;
		Packet.bKeyframe = P.RawPacket.bIsKeyframe != 0;
		Packets.Add(MoveTemp(Packet));
	}
}

void FAVCodecsVideoBackend::DrainPackets(TArray<FPlaytestVideoPacket>& OutPackets)
{
	FScopeLock Guard(&PacketLock);
	OutPackets.Append(MoveTemp(Packets));
	Packets.Reset();
}

void FAVCodecsVideoBackend::Close()
{
	if (Encoder.IsValid() && Encoder->IsOpen())
	{
		PullPackets_RenderThread();
		Encoder->Close();
	}
}
