// Copyright 2026 Betide Studio. All Rights Reserved.
//
// epic_toolsets_matrix(opts?) — async: awaits FUEToolsetsBridgeTool
// {action='list'} (the same reflected registry path as ue_tool('list')), merges
// it with the static coverage table and optionally writes evidence files.

#include "EpicToolsetsExtensionBinding.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "EpicToolsetCoverage.h"
#include "EpicToolsetsLuaJson.h"

#include "Lua/LuaCoroutineAwait.h"
#include "Tools/UEToolsetsBridgeTool.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

namespace
{
	struct FMatrixRequest
	{
		bool bWriteEvidence = true;
		bool bIncludeTools = true;
		FString Path;
	};

	TSharedPtr<FJsonObject> FinishMatrix(const TSharedPtr<FJsonObject>& LiveList, const FMatrixRequest& Request)
	{
		NSAIEpicToolsetCoverage::FBuildOptions Options;
		Options.bIncludeTools = Request.bIncludeTools;
		TSharedPtr<FJsonObject> Matrix = NSAIEpicToolsetCoverage::BuildMatrix(LiveList, Options);
		if (Request.bWriteEvidence)
		{
			FString JsonPath, MarkdownPath, Error;
			if (NSAIEpicToolsetCoverage::WriteEvidence(Matrix, Request.Path, JsonPath, MarkdownPath, Error))
			{
				Matrix->SetStringField(TEXT("evidence_json"), JsonPath);
				Matrix->SetStringField(TEXT("evidence_markdown"), MarkdownPath);
			}
			else
			{
				Matrix->SetStringField(TEXT("evidence_error"), Error);
			}
		}
		return Matrix;
	}

	int MatrixLuaCFunc(lua_State* L)
	{
		using namespace NSAIEpicToolsetsLua;
		FMatrixRequest Request;
		if (lua_istable(L, 1))
		{
			const TSharedPtr<FJsonValue> Value = LuaToJson(L, 1);
			const TSharedPtr<FJsonObject> Opts = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : MakeShared<FJsonObject>();
			for (const TPair<FString, TSharedPtr<FJsonValue>>& Pair : Opts->Values)
			{
				if (Pair.Key == TEXT("write_evidence")) { Opts->TryGetBoolField(Pair.Key, Request.bWriteEvidence); }
				else if (Pair.Key == TEXT("include_tools")) { Opts->TryGetBoolField(Pair.Key, Request.bIncludeTools); }
				else if (Pair.Key == TEXT("path")) { Opts->TryGetStringField(Pair.Key, Request.Path); }
				else
				{
					return luaL_error(L, "epic_toolsets_matrix: unknown option '%s' (known: write_evidence, include_tools, path)", TCHAR_TO_UTF8(*Pair.Key));
				}
			}
		}

		TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("action"), TEXT("list"));
		TSharedRef<FUEToolsetsBridgeTool> Tool = MakeShared<FUEToolsetsBridgeTool>();
		return UE::NeoStack::Lua::AwaitAsync(L,
			[Tool, Args, Request](UE::NeoStack::Lua::FAwaitContinuation Continuation)
			{
				Tool->Execute(Args,
					[Tool, Request, Continuation = MoveTemp(Continuation)](const FToolResult& ToolResult) mutable
					{
						const FString Output = ToolResult.Output;
						const bool bSuccess = ToolResult.bSuccess;
						Continuation([Output, bSuccess, Request](lua_State* CoroL) -> int
						{
							TSharedPtr<FJsonObject> LiveList = ParseJsonObject(Output);
							if (!LiveList.IsValid())
							{
								LiveList = MakeShared<FJsonObject>();
								LiveList->SetBoolField(TEXT("available"), false);
								LiveList->SetStringField(TEXT("error"), bSuccess ? TEXT("ue_toolsets list returned non-JSON output") : Output);
							}
							const TSharedPtr<FJsonObject> Matrix = FinishMatrix(LiveList, Request);
							PushJson(CoroL, MakeShared<FJsonValueObject>(Matrix));
							return 1;
						});
					});
			});
	}
}

namespace NSAIEpicToolsetsExtension
{
	static TArray<FLuaFunctionDoc> MatrixDocs = {
		{ TEXT("epic_toolsets_matrix(opts?)"),
		  TEXT("Async coverage matrix of Epic's Experimental/Toolsets plugins versus NeoStack verbs. Awaits ue_tool('list') through the bridge, merges the live schemas with NeoStack's static table and returns {ok, available, generated_at, toolsets=[{name, plugin, coverage='full'|'partial'|'none'|'unmapped', tool_count, mapped_count, execution_allowed_count, tools=[{name, full_name, execution_allowed, mutating, neostack_equivalent, covered}], neostack_verbs, neostack_tests, suggested_allow}], missing_plugins=[...], summary={full, partial, none, unmapped}}. opts={write_evidence=true, include_tools=true, path=<dir>}; evidence goes to Saved/NeoStackSupportEvidence/V4/epic_toolsets/matrix.{json,md}."),
		  TEXT("table") },
	};

	const TArray<FLuaFunctionDoc>& GetMatrixLuaDocs()
	{
		return MatrixDocs;
	}

	void BindMatrixLua(sol::state& Lua, FLuaSessionData& /*Session*/)
	{
		lua_State* L = Lua.lua_state();
		lua_pushcclosure(L, &MatrixLuaCFunc, 0);
		lua_setglobal(L, "epic_toolsets_matrix");
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
