// Copyright 2026 Betide Studio. All Rights Reserved.

#ifndef WITH_NSAI_EPICMCP_INTEGRATION
#define WITH_NSAI_EPICMCP_INTEGRATION 0
#endif

#include "EpicMCPSkillResourceProvider.h"

#if WITH_NSAI_EPICMCP_INTEGRATION

#include "EpicMCPBuiltinTools.h"
#include "EpicMCPCommon.h"
#include "Skills/NeoStackSkillRegistry.h"

FString FEpicMCPSkillResourceProvider::MakeSkillUri(const FString& SkillName)
{
	return FString(NSAIEpicMCP::SkillUriPrefix) + SkillName;
}

bool FEpicMCPSkillResourceProvider::ParseSkillUri(const FString& Uri, FString& OutSkillName)
{
	const FString Prefix(NSAIEpicMCP::SkillUriPrefix);
	if (!Uri.StartsWith(Prefix, ESearchCase::IgnoreCase))
	{
		return false;
	}
	const FString Name = Uri.Mid(Prefix.Len());
	// The name is only ever used as a registry lookup key, but reject path-like names outright
	// so "..", separators and drive letters never even reach the registry.
	if (Name.IsEmpty()
		|| Name.Contains(TEXT("/"))
		|| Name.Contains(TEXT("\\"))
		|| Name.Contains(TEXT(".."))
		|| Name.Contains(TEXT(":"))
		|| Name.Contains(TEXT("?"))
		|| Name.Contains(TEXT("#")))
	{
		return false;
	}
	OutSkillName = Name;
	return true;
}

void FEpicMCPSkillResourceProvider::ListResources(FModelContextProtocolResourceDescriptorList& OutResourceDescriptors) const
{
	const TSharedRef<const IModelContextProtocolResourceProvider> Self =
		ConstCastSharedRef<const IModelContextProtocolResourceProvider>(this->AsShared());
	for (const FNeoStackSkill& Skill : FNeoStackSkillRegistry::Get().GetAll())
	{
		if (!Skill.IsValid() || Skill.SourceId.Equals(NSAIEpicMCP::EpicSkillSourceId, ESearchCase::IgnoreCase))
		{
			continue;
		}
		const FModelContextProtocolResourceDescriptor Descriptor(
			MakeSkillUri(Skill.Name),
			Skill.Name,
			Skill.Name,
			Skill.Description,
			FString(NSAIEpicMCP::SkillMimeType));
		OutResourceDescriptors.Add(Descriptor, Self);
	}
}

TValueOrError<FModelContextProtocolResource, FString> FEpicMCPSkillResourceProvider::ReadResource(const FString& Uri) const
{
	FString SkillName;
	if (!ParseSkillUri(Uri, SkillName))
	{
		return MakeError(FString::Printf(TEXT("Unsupported resource uri '%s'; expected %s<skill-name>."), *Uri, NSAIEpicMCP::SkillUriPrefix));
	}
	FString Text;
	FString Error;
	if (!NSAIEpicMCPBuiltin::ReadSkillMarkdown(SkillName, Text, Error))
	{
		return MakeError(Error);
	}
	return MakeValue(FModelContextProtocolResource(
		MakeSkillUri(SkillName),
		MoveTemp(Text),
		SkillName,
		SkillName,
		FString(NSAIEpicMCP::SkillMimeType)));
}

#endif // WITH_NSAI_EPICMCP_INTEGRATION
