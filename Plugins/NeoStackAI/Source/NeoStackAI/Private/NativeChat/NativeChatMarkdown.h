// Copyright 2026 Betide Studio. All Rights Reserved.
#pragma once
#include "Framework/Text/BaseTextLayoutMarshaller.h"

namespace NeoStackNativeChat
{
// One bounded visible block. Normal Slate shaping/selection remains enabled.
class FNativeMarkdownMarshaller : public FBaseTextLayoutMarshaller
{
public:
	explicit FNativeMarkdownMarshaller(bool bInCode, int32 InReadingSize = 10, int32 InCodeSize = 9)
		: bCode(bInCode), ReadingSize(InReadingSize), CodeSize(InCodeSize) {}
	virtual void SetText(const FString& Source, FTextLayout& Layout) override;
	virtual void GetText(FString& Out, const FTextLayout& Layout) override { Out = Original; }
private:
	FString Original;
	bool bCode;
	int32 ReadingSize, CodeSize;
};
}
