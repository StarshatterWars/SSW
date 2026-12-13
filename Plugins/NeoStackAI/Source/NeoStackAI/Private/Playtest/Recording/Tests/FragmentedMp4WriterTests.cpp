// Copyright 2026 Betide Studio. All Rights Reserved.
#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Playtest/Recording/Mp4/AnnexB.h"
#include "Playtest/Recording/Mp4/FragmentedMp4Writer.h"

namespace
{
	struct FMp4TestBox
	{
		FString Type;
		int64 Offset = 0;
		int64 Size = 0;
		int64 PayloadOffset() const { return Offset + 8; }
		int64 PayloadSize() const { return Size - 8; }
	};

	uint32 Mp4TestReadU32(const TArray<uint8>& Bytes, int64 At)
	{
		return (static_cast<uint32>(Bytes[At]) << 24) | (static_cast<uint32>(Bytes[At + 1]) << 16)
			| (static_cast<uint32>(Bytes[At + 2]) << 8) | static_cast<uint32>(Bytes[At + 3]);
	}

	uint64 Mp4TestReadU64(const TArray<uint8>& Bytes, int64 At)
	{
		return (static_cast<uint64>(Mp4TestReadU32(Bytes, At)) << 32) | Mp4TestReadU32(Bytes, At + 4);
	}

	void Mp4TestListBoxes(const TArray<uint8>& Bytes, int64 Start, int64 End, TArray<FMp4TestBox>& Out)
	{
		int64 At = Start;
		while (At + 8 <= End)
		{
			FMp4TestBox Box;
			Box.Offset = At;
			Box.Size = Mp4TestReadU32(Bytes, At);
			Box.Type = FString::Printf(TEXT("%c%c%c%c"), Bytes[At + 4], Bytes[At + 5], Bytes[At + 6], Bytes[At + 7]);
			if (Box.Size < 8 || At + Box.Size > End)
			{
				break;
			}
			Out.Add(Box);
			At += Box.Size;
		}
	}

	bool Mp4TestFindChild(const TArray<uint8>& Bytes, const FMp4TestBox& Parent, const TCHAR* Type, int64 HeaderSkip, FMp4TestBox& Out)
	{
		TArray<FMp4TestBox> Children;
		Mp4TestListBoxes(Bytes, Parent.PayloadOffset() + HeaderSkip, Parent.Offset + Parent.Size, Children);
		for (const FMp4TestBox& Child : Children)
		{
			if (Child.Type == Type)
			{
				Out = Child;
				return true;
			}
		}
		return false;
	}

	TArray64<uint8> Mp4TestAnnexB(std::initializer_list<TArray<uint8>> Nals, bool bFourByte)
	{
		TArray64<uint8> Out;
		for (const TArray<uint8>& Nal : Nals)
		{
			if (bFourByte) Out.Add(0);
			Out.Add(0); Out.Add(0); Out.Add(1);
			Out.Append(Nal.GetData(), Nal.Num());
		}
		return Out;
	}

	const TArray<uint8> Mp4TestSps264 = { 0x67, 0x42, 0xC0, 0x1E, 0xDA, 0x02, 0x80, 0xF6, 0x80, 0x6D, 0x0A, 0x13, 0x50 };
	const TArray<uint8> Mp4TestPps264 = { 0x68, 0xCE, 0x38, 0x80 };
	const TArray<uint8> Mp4TestIdr264 = { 0x65, 0x88, 0x84, 0x00, 0x33, 0xFF, 0xAA, 0x00 };
	const TArray<uint8> Mp4TestP264 = { 0x41, 0x9A, 0x22, 0x11, 0x00, 0x00 };
	const TArray<uint8> Mp4TestAud264 = { 0x09, 0xF0 };

	FString Mp4TestTempPath(const TCHAR* Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()
			/ FString::Printf(TEXT("nsai-mp4-%s-%s.mp4"), Name, *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoAnnexBScannerTest, "NeoStack.Playtest.Recording.AnnexBScanner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoAnnexBScannerTest::RunTest(const FString&)
{
	const TArray64<uint8> Stream = Mp4TestAnnexB({ Mp4TestAud264, Mp4TestSps264, Mp4TestPps264, Mp4TestIdr264 }, true);
	TArray<NeoAnnexB::FNalUnit> Nals;
	NeoAnnexB::FindNalUnits(NeoAnnexB::ECodec::H264, Stream, Nals);
	TestEqual(TEXT("four NALs found"), Nals.Num(), 4);
	if (Nals.Num() == 4)
	{
		TestEqual(TEXT("AUD type"), static_cast<int32>(Nals[0].Type), 9);
		TestEqual(TEXT("SPS type"), static_cast<int32>(Nals[1].Type), 7);
		TestEqual(TEXT("PPS type"), static_cast<int32>(Nals[2].Type), 8);
		TestEqual(TEXT("IDR type"), static_cast<int32>(Nals[3].Type), 5);
		TestEqual(TEXT("trailing zero trimmed from IDR"), static_cast<int32>(Nals[3].Length), Mp4TestIdr264.Num() - 1);
		TestEqual(TEXT("SPS length intact"), static_cast<int32>(Nals[1].Length), Mp4TestSps264.Num());
	}

	const TArray64<uint8> ThreeByte = Mp4TestAnnexB({ Mp4TestIdr264, Mp4TestP264 }, false);
	NeoAnnexB::FindNalUnits(NeoAnnexB::ECodec::H264, ThreeByte, Nals);
	TestEqual(TEXT("three-byte start codes"), Nals.Num(), 2);

	TArray64<uint8> Prefixed;
	TArray<NeoAnnexB::FNalUnit> All;
	NeoAnnexB::FindNalUnits(NeoAnnexB::ECodec::H264, Stream, All);
	NeoAnnexB::AppendLengthPrefixed(Stream, All, NeoAnnexB::ECodec::H264, Prefixed);
	const int32 ExpectedIdr = Mp4TestIdr264.Num() - 1;
	TestEqual(TEXT("only the IDR survives length-prefixing"), static_cast<int32>(Prefixed.Num()), 4 + ExpectedIdr);
	if (Prefixed.Num() >= 4)
	{
		TestEqual(TEXT("length prefix is big-endian"), static_cast<int32>(Prefixed[3]), ExpectedIdr);
	}

	const uint8 HevcVpsByte = 0x40;
	TestEqual(TEXT("HEVC NAL type from header"), static_cast<int32>(NeoAnnexB::NalType(NeoAnnexB::ECodec::H265, HevcVpsByte)), 32);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoFragmentedMp4WriterH264Test, "NeoStack.Playtest.Recording.Mp4Writer.H264Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoFragmentedMp4WriterH264Test::RunTest(const FString&)
{
	const FString Path = Mp4TestTempPath(TEXT("h264"));
	FString Error;
	FFragmentedMp4Writer Writer;
	TestTrue(TEXT("begin"), Writer.Begin(Path, NeoAnnexB::ECodec::H264, 320, 240, 30, Error));

	const int32 SampleCount = 70;
	int64 ExpectedPayload = 0;
	for (int32 I = 0; I < SampleCount; ++I)
	{
		const bool bKey = (I % 20) == 0;
		TArray64<uint8> Au = bKey
			? Mp4TestAnnexB({ Mp4TestSps264, Mp4TestPps264, Mp4TestIdr264 }, true)
			: Mp4TestAnnexB({ Mp4TestP264 }, true);
		const double Pts = I / 30.0 + (I == 5 ? -1.0 : 0.0);
		TestTrue(TEXT("append"), Writer.AppendSample(Au, Pts, bKey, Error));
		ExpectedPayload += 4 + (bKey ? Mp4TestIdr264.Num() - 1 : Mp4TestP264.Num() - 2);
	}
	TestTrue(TEXT("finalize"), Writer.Finalize(Error));
	TestEqual(TEXT("sample count"), Writer.SampleCount(), SampleCount);

	TArray<uint8> Bytes;
	TestTrue(TEXT("file readable"), FFileHelper::LoadFileToArray(Bytes, *Path));
	IFileManager::Get().Delete(*Path);

	TArray<FMp4TestBox> Top;
	Mp4TestListBoxes(Bytes, 0, Bytes.Num(), Top);
	TestTrue(TEXT("at least ftyp, moov, moof, mdat"), Top.Num() >= 4);
	if (Top.Num() < 4)
	{
		return false;
	}
	TestEqual(TEXT("ftyp first"), Top[0].Type, FString(TEXT("ftyp")));
	TestEqual(TEXT("moov second"), Top[1].Type, FString(TEXT("moov")));

	FMp4TestBox Trak, Mdia, Minf, Stbl, Stsd, Avc1, AvcC, Mvex, Trex;
	TestTrue(TEXT("trak"), Mp4TestFindChild(Bytes, Top[1], TEXT("trak"), 0, Trak));
	TestTrue(TEXT("mvex"), Mp4TestFindChild(Bytes, Top[1], TEXT("mvex"), 0, Mvex));
	TestTrue(TEXT("trex"), Mp4TestFindChild(Bytes, Mvex, TEXT("trex"), 0, Trex));
	TestTrue(TEXT("mdia"), Mp4TestFindChild(Bytes, Trak, TEXT("mdia"), 0, Mdia));
	TestTrue(TEXT("minf"), Mp4TestFindChild(Bytes, Mdia, TEXT("minf"), 0, Minf));
	TestTrue(TEXT("stbl"), Mp4TestFindChild(Bytes, Minf, TEXT("stbl"), 0, Stbl));
	TestTrue(TEXT("stsd"), Mp4TestFindChild(Bytes, Stbl, TEXT("stsd"), 0, Stsd));
	TestTrue(TEXT("avc1"), Mp4TestFindChild(Bytes, Stsd, TEXT("avc1"), 8, Avc1));
	TestTrue(TEXT("avcC"), Mp4TestFindChild(Bytes, Avc1, TEXT("avcC"), 78, AvcC));
	if (AvcC.Size > 0)
	{
		const int64 P = AvcC.PayloadOffset();
		TestEqual(TEXT("avcC version"), static_cast<int32>(Bytes[P]), 1);
		TestEqual(TEXT("avcC profile from SPS"), static_cast<int32>(Bytes[P + 1]), static_cast<int32>(Mp4TestSps264[1]));
		TestEqual(TEXT("avcC level from SPS"), static_cast<int32>(Bytes[P + 3]), static_cast<int32>(Mp4TestSps264[3]));
		TestEqual(TEXT("avcC lengthSizeMinusOne=3"), static_cast<int32>(Bytes[P + 4] & 0x03), 3);
		TestEqual(TEXT("avcC sps length"), static_cast<int32>(Bytes[P + 7]), Mp4TestSps264.Num());
	}

	int32 SamplesSeen = 0;
	int64 MdatPayload = 0;
	uint64 LastTfdt = 0;
	bool bFirst = true;
	for (int32 I = 2; I + 1 < Top.Num(); I += 2)
	{
		TestEqual(TEXT("moof"), Top[I].Type, FString(TEXT("moof")));
		TestEqual(TEXT("mdat"), Top[I + 1].Type, FString(TEXT("mdat")));
		FMp4TestBox Traf, Tfdt, Trun;
		TestTrue(TEXT("traf"), Mp4TestFindChild(Bytes, Top[I], TEXT("traf"), 0, Traf));
		TestTrue(TEXT("tfdt"), Mp4TestFindChild(Bytes, Traf, TEXT("tfdt"), 0, Tfdt));
		TestTrue(TEXT("trun"), Mp4TestFindChild(Bytes, Traf, TEXT("trun"), 0, Trun));
		const uint64 BaseTime = Mp4TestReadU64(Bytes, Tfdt.PayloadOffset() + 4);
		TestTrue(TEXT("tfdt monotonic"), bFirst || BaseTime > LastTfdt);
		LastTfdt = BaseTime;
		bFirst = false;
		const uint32 Count = Mp4TestReadU32(Bytes, Trun.PayloadOffset() + 4);
		const uint32 DataOffset = Mp4TestReadU32(Bytes, Trun.PayloadOffset() + 8);
		TestEqual(TEXT("trun data offset points at mdat payload"), static_cast<int64>(DataOffset), Top[I].Size + 8);
		int64 SizeSum = 0;
		for (uint32 S = 0; S < Count; ++S)
		{
			const int64 Row = Trun.PayloadOffset() + 12 + S * 12;
			TestTrue(TEXT("duration positive"), Mp4TestReadU32(Bytes, Row) > 0);
			SizeSum += Mp4TestReadU32(Bytes, Row + 4);
		}
		TestEqual(TEXT("trun sizes equal mdat payload"), SizeSum, Top[I + 1].PayloadSize());
		SamplesSeen += Count;
		MdatPayload += Top[I + 1].PayloadSize();
	}
	TestEqual(TEXT("all samples written"), SamplesSeen, SampleCount);
	TestEqual(TEXT("total payload matches"), MdatPayload, ExpectedPayload);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoFragmentedMp4WriterH265Test, "NeoStack.Playtest.Recording.Mp4Writer.H265Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoFragmentedMp4WriterH265Test::RunTest(const FString&)
{
	const TArray<uint8> Vps = { 0x40, 0x01, 0x0C, 0x01, 0xFF, 0xFF, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x5D };
	const TArray<uint8> Sps = { 0x42, 0x01, 0x01, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x5D, 0xA0, 0x02 };
	const TArray<uint8> Pps = { 0x44, 0x01, 0xC1, 0x72, 0xB4, 0x62, 0x40 };
	const TArray<uint8> Idr = { 0x26, 0x01, 0xAF, 0x06, 0x11 };
	const TArray<uint8> P = { 0x02, 0x01, 0xD0, 0x22 };

	const FString Path = Mp4TestTempPath(TEXT("h265"));
	FString Error;
	FFragmentedMp4Writer Writer;
	TestTrue(TEXT("begin"), Writer.Begin(Path, NeoAnnexB::ECodec::H265, 640, 360, 60, Error));
	TestTrue(TEXT("key"), Writer.AppendSample(Mp4TestAnnexB({ Vps, Sps, Pps, Idr }, true), 0.0, true, Error));
	TestTrue(TEXT("p"), Writer.AppendSample(Mp4TestAnnexB({ P }, true), 1.0 / 60.0, false, Error));
	TestTrue(TEXT("finalize"), Writer.Finalize(Error));

	TArray<uint8> Bytes;
	TestTrue(TEXT("file readable"), FFileHelper::LoadFileToArray(Bytes, *Path));
	IFileManager::Get().Delete(*Path);
	TArray<FMp4TestBox> Top;
	Mp4TestListBoxes(Bytes, 0, Bytes.Num(), Top);
	if (Top.Num() < 4)
	{
		AddError(TEXT("expected ftyp/moov/moof/mdat"));
		return false;
	}
	FMp4TestBox Trak, Mdia, Minf, Stbl, Stsd, Hvc1, HvcC;
	TestTrue(TEXT("trak"), Mp4TestFindChild(Bytes, Top[1], TEXT("trak"), 0, Trak));
	TestTrue(TEXT("mdia"), Mp4TestFindChild(Bytes, Trak, TEXT("mdia"), 0, Mdia));
	TestTrue(TEXT("minf"), Mp4TestFindChild(Bytes, Mdia, TEXT("minf"), 0, Minf));
	TestTrue(TEXT("stbl"), Mp4TestFindChild(Bytes, Minf, TEXT("stbl"), 0, Stbl));
	TestTrue(TEXT("stsd"), Mp4TestFindChild(Bytes, Stbl, TEXT("stsd"), 0, Stsd));
	TestTrue(TEXT("hvc1"), Mp4TestFindChild(Bytes, Stsd, TEXT("hvc1"), 8, Hvc1));
	TestTrue(TEXT("hvcC"), Mp4TestFindChild(Bytes, Hvc1, TEXT("hvcC"), 78, HvcC));
	if (HvcC.Size > 0)
	{
		const int64 Pl = HvcC.PayloadOffset();
		TestEqual(TEXT("hvcC version"), static_cast<int32>(Bytes[Pl]), 1);
		TestEqual(TEXT("hvcC general_profile byte from SPS"), static_cast<int32>(Bytes[Pl + 1]), static_cast<int32>(Sps[3]));
		TestEqual(TEXT("hvcC constraint byte skips emulation prevention"), static_cast<int32>(Bytes[Pl + 5]), 0);
		TestEqual(TEXT("hvcC level from unescaped SPS"), static_cast<int32>(Bytes[Pl + 12]), 0x02);
		TestEqual(TEXT("hvcC numOfArrays"), static_cast<int32>(Bytes[Pl + 22]), 3);
		TestEqual(TEXT("hvcC first array is VPS"), static_cast<int32>(Bytes[Pl + 23] & 0x3F), 32);
	}
	TestEqual(TEXT("mdat holds both samples"), Top[3].PayloadSize(), static_cast<int64>(8 + Idr.Num() + P.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeoFragmentedMp4WriterNoParamsTest, "NeoStack.Playtest.Recording.Mp4Writer.NoParameterSets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNeoFragmentedMp4WriterNoParamsTest::RunTest(const FString&)
{
	const FString Path = Mp4TestTempPath(TEXT("noparams"));
	FString Error;
	FFragmentedMp4Writer Writer;
	TestTrue(TEXT("begin"), Writer.Begin(Path, NeoAnnexB::ECodec::H264, 64, 64, 30, Error));
	TestTrue(TEXT("append without params is tolerated"), Writer.AppendSample(Mp4TestAnnexB({ Mp4TestP264 }, true), 0.0, false, Error));
	TestEqual(TEXT("nothing buffered"), Writer.SampleCount(), 0);
	TestTrue(TEXT("finalize with nothing written succeeds"), Writer.Finalize(Error));
	IFileManager::Get().Delete(*Path);
	return true;
}
#endif
