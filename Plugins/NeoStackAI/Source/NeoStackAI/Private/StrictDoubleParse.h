// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdlib>
#include <string>
#include <system_error>

namespace NeoStackStrictDouble
{
	/**
	 * std::from_chars(double) semantics on every platform: no leading whitespace or '+', the whole
	 * [First, Last) range consumed, and out-of-range values refused. Out is written only on success.
	 */
	inline bool Parse(const char* First, const char* Last, double& Out)
	{
#if PLATFORM_MAC
		// Apple's libc++ marks floating-point std::from_chars unavailable before macOS 26, so strtod
		// with the same acceptance rules stands in.
		if (First == Last || *First == '+' || std::isspace(static_cast<unsigned char>(*First))) return false;
		const std::string Text(First, Last);
		char* Stop = nullptr;
		errno = 0;
		const double Value = std::strtod(Text.c_str(), &Stop);
		if (errno == ERANGE || Stop != Text.c_str() + Text.size()) return false;
		Out = Value;
		return true;
#else
		const auto Result = std::from_chars(First, Last, Out);
		return Result.ec == std::errc() && Result.ptr == Last;
#endif
	}
}
