// Copyright 2026 Betide Studio. All Rights Reserved.

#include "MCPLaunchConfig.h"

#include "Misc/Parse.h"

namespace UE::NeoStack::MCP
{
	FLaunchPortResolution ResolveLaunchPort(
		const TCHAR* CommandLine,
		int32 ConfiguredPort)
	{
		FLaunchPortResolution Result;
		Result.Port = FMath::Clamp(ConfiguredPort, 1, 65535);

		const TCHAR* SafeCommandLine = CommandLine ? CommandLine : TEXT("");
		const TCHAR* PortKey = TEXT("ModelContextProtocolPort=");
		Result.bOverridePresent =
			FCString::Strifind(SafeCommandLine, PortKey) != nullptr;
		if (!Result.bOverridePresent)
		{
			return Result;
		}

		FString PortText;
		int32 RequestedPort = 0;
		if (!FParse::Value(SafeCommandLine, PortKey, PortText)
			|| !LexTryParseString(RequestedPort, *PortText)
			|| RequestedPort < 1
			|| RequestedPort > 65535)
		{
			Result.Diagnostic = FString::Printf(
				TEXT("Ignoring invalid -ModelContextProtocolPort value '%s'; expected an integer from 1 through 65535. Using configured port %d."),
				*PortText,
				Result.Port);
			return Result;
		}

		Result.Port = RequestedPort;
		Result.bOverrideValid = true;
		Result.Diagnostic = FString::Printf(
			TEXT("Using command-line MCP port override %d."),
			Result.Port);
		return Result;
	}
}
