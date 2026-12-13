// Copyright 2026 Betide Studio. All Rights Reserved.
//
// Read-only MCP resource provider: neostack://skills/<name> -> SKILL.md (text/markdown).

#pragma once

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif
#if WITH_NSAI_EPICMCP_INTEGRATION

#include "CoreMinimal.h"
#include "IModelContextProtocolResourceProvider.h"
#include "ModelContextProtocolResources.h"

/**
 * Lists one descriptor per FNeoStackSkill (Epic-origin skills excluded) and reads the
 * SKILL.md through the registry entry, never through a path derived from the uri, so a
 * uri can never reach an arbitrary file.
 */
struct FEpicMCPSkillResourceProvider final : public IModelContextProtocolResourceProvider
{
	virtual void ListResources(FModelContextProtocolResourceDescriptorList& OutResourceDescriptors) const override;
	virtual TValueOrError<FModelContextProtocolResource, FString> ReadResource(const FString& Uri) const override;

	/** Parse "neostack://skills/<name>"; false when the prefix is wrong or the name carries path characters. */
	static bool ParseSkillUri(const FString& Uri, FString& OutSkillName);
	static FString MakeSkillUri(const FString& SkillName);
};

#endif // WITH_NSAI_EPICMCP_INTEGRATION
