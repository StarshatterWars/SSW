// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#if WITH_DEV_AUTOMATION_TESTS
#include "AgentRuntime/RuntimeHostWriter.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"

namespace NeoStackRuntimeWriterTest
{
inline bool WaitUntil(TFunctionRef<bool()> Predicate, double Seconds = 3.0)
{
	const double Deadline = FPlatformTime::Seconds() + Seconds;
	do { if (Predicate()) return true; FPlatformProcess::Sleep(0.001f); }
	while (FPlatformTime::Seconds() < Deadline);
	return Predicate();
}

/** Used after known successful admission: await all queued bytes, then read the real pipe.
 * A timeout returns what was actually read; the caller's JSON/content oracle must still pass. */
inline FString ReadAdmitted(FRuntimeHostWriter& Writer, void* ReadPipe)
{
	TArray<uint8> Bytes;
	WaitUntil([&]
	{
		TArray<uint8> Chunk;
		FPlatformProcess::ReadPipeToArray(ReadPipe, Chunk); Bytes.Append(Chunk);
		return Writer.GetSnapshot().OutstandingFrames == 0;
	});
	TArray<uint8> Tail;
	FPlatformProcess::ReadPipeToArray(ReadPipe, Tail); Bytes.Append(Tail);
	if (Bytes.IsEmpty()) return {};
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	return FString(Converted.Length(), Converted.Get());
}
}
#endif
