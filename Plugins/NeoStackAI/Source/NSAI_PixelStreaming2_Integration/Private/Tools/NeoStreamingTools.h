// Copyright 2026 Betide Studio. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tools/NeoStackToolBase.h"

/**
 * streaming_start_multi — tool entry point. Args:
 * `{ "sessions": [{ "stream_id", "url" }], "net_mode"? }`. Output JSON:
 * `{ ok, supported, message? }`.
 */
class FNeoStreamingStartMultiTool : public FNeoStackToolBase
{
public:
	virtual FString GetName() const override { return TEXT("streaming_start_multi"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete) override;
};

/** streaming_stop — end the multi-stream PIE session (editor stays open). */
class FNeoStreamingStopTool : public FNeoStackToolBase
{
public:
	virtual FString GetName() const override { return TEXT("streaming_stop"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete) override;
};

/** streaming_status — read-only per-slot streamer state. */
class FNeoStreamingStatusTool : public FNeoStackToolBase
{
public:
	virtual FString GetName() const override { return TEXT("streaming_status"); }
	virtual FString GetDescription() const override;
	virtual TSharedPtr<FJsonObject> GetInputSchema() const override;
	virtual bool IsReadOnly() const override { return true; }
	virtual void Execute(const TSharedPtr<FJsonObject>& Args, const FResultCallback& OnComplete) override;
};
