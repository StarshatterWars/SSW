// Games by Hyper - Copyright (C) 2026 by Eric Ruts.

#pragma once

#include "CoreMinimal.h"

// Shared by the MoviePlayer screen and editor preview. A temporary empty queue
// during asset loading must never latch MoviePlayer's permanent stop request.
struct FHyperPSOStartupCompletion
{
	double LoadingFinishedTime = -1.0;
	double QuietSince = -1.0;
	bool bTimedOut = false;
	bool bReady = false;

	bool Update(double Now, double DisplayStart, int32 Remaining, bool bLoadingFinished,
		float MinimumDisplayTime, float GraceTime, float SafetyTimeout)
	{
		if (bReady)
		{
			return true;
		}
		if (!bLoadingFinished)
		{
			LoadingFinishedTime = QuietSince = -1.0;
			return false;
		}
		if (LoadingFinishedTime < 0.0)
		{
			LoadingFinishedTime = Now;
		}

		const double Timeout = FMath::IsFinite(SafetyTimeout) && SafetyTimeout > 0.0f
			? FMath::Clamp(static_cast<double>(SafetyTimeout), 0.1, 600.0) : 180.0;
		const double Minimum = FMath::IsFinite(MinimumDisplayTime)
			? FMath::Clamp(static_cast<double>(MinimumDisplayTime), 0.0, Timeout) : 0.75;
		const double Grace = FMath::IsFinite(GraceTime)
			? FMath::Clamp(static_cast<double>(GraceTime), 0.0, Timeout) : 1.0;
		if (Remaining > 0)
		{
			QuietSince = -1.0;
		}
		else if (QuietSince < 0.0)
		{
			QuietSince = Now;
		}

		const bool bComplete = Remaining <= 0 && QuietSince >= 0.0
			&& Now - QuietSince >= Grace && Now - DisplayStart >= Minimum;
		bTimedOut = !bComplete && Now - LoadingFinishedTime >= Timeout;
		bReady = bComplete || bTimedOut;
		return bReady;
	}
};
