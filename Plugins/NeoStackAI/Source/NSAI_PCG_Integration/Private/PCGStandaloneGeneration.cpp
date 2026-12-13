// Copyright 2026 Betide Studio. All Rights Reserved.

#include "PCGStandaloneGeneration.h"

#if NSAI_PCG_STANDALONE_GENERATION

#include "Containers/Ticker.h"
#include "Data/PCGBasePointData.h"
#include "Graph/PCGStackContext.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"
#include "PCGCommon.h"
#include "PCGData.h"
#include "PCGDefaultExecutionSource.h"
#include "PCGDefaultWorldObjectExecutionSource.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "Subsystems/IPCGBaseSubsystem.h"
#include "Subsystems/PCGSubsystem.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
	struct FJob
	{
		NSAIPCGStandalone::FJobSnapshot Snapshot;
		NSAIPCGStandalone::FStartOptions Options;
		/** Keeps the execution source alive until the job finishes; released (after Sunset) at completion. */
		TStrongObjectPtr<UPCGDefaultExecutionSource> Source;
		double StartSeconds = 0.0;
		double EndSeconds = 0.0;
	};

	// Retained job history is bounded so long sessions cannot grow without limit.
	constexpr int32 MaxRetainedJobs = 64;
	constexpr float TickIntervalSeconds = 0.05f;

	FCriticalSection JobsLock;
	TMap<int32, TUniquePtr<FJob>> Jobs;
	int32 NextJobId = 1;
	FTSTicker::FDelegateHandle TickHandle;

	FString UsageName(EPCGGraphUsage Usage)
	{
		if (const UEnum* Enum = StaticEnum<EPCGGraphUsage>())
		{
			return Enum->GetNameStringByValue(static_cast<int64>(Usage));
		}
		return FString::FromInt(static_cast<int32>(Usage));
	}

	FString DataTypeName(const UPCGData* Data)
	{
		if (!Data)
		{
			return TEXT("None");
		}
		if (const UEnum* Enum = StaticEnum<EPCGDataType>())
		{
			const FString Name = Enum->GetNameStringByValue(static_cast<int64>(Data->GetDataType()));
			if (!Name.IsEmpty())
			{
				return Name;
			}
		}
		return Data->GetClass()->GetName();
	}

	double ElapsedFor(const FJob& Job)
	{
		const double End = Job.Snapshot.bFinished ? Job.EndSeconds : FPlatformTime::Seconds();
		return FMath::Max(0.0, End - Job.StartSeconds);
	}

	/** Summarises every tagged data item of a collection (shared by the output hook and inspection). */
	void SummariseCollection(const FPCGDataCollection& Collection, TArray<NSAIPCGStandalone::FOutputSummary>& OutSummaries, int64& OutPointTotal)
	{
		for (const FPCGTaggedData& Tagged : Collection.TaggedData)
		{
			NSAIPCGStandalone::FOutputSummary Summary;
			Summary.Pin = Tagged.Pin.ToString();
			if (const UPCGData* Data = Tagged.Data.Get())
			{
				Summary.DataClass = Data->GetClass()->GetName();
				Summary.DataType = DataTypeName(Data);
				if (const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Data))
				{
					Summary.PointCount = Points->GetNumPoints();
					OutPointTotal += Summary.PointCount;
				}
			}
			else
			{
				Summary.DataClass = TEXT("None");
				Summary.DataType = TEXT("None");
			}
			for (const FString& Tag : Tagged.Tags)
			{
				Summary.Tags.Add(Tag);
			}
			OutSummaries.Add(MoveTemp(Summary));
		}
	}

	/** Post-process hook: runs when the graph finished producing its output collection. */
	void RecordOutputs(int32 JobId, const FPCGDataCollection& Collection)
	{
		TArray<NSAIPCGStandalone::FOutputSummary> Outputs;
		int64 PointTotal = 0;
		SummariseCollection(Collection, Outputs, PointTotal);

		FScopeLock Lock(&JobsLock);
		if (TUniquePtr<FJob>* Found = Jobs.Find(JobId))
		{
			FJob& Job = **Found;
			Job.Snapshot.Outputs = MoveTemp(Outputs);
			Job.Snapshot.PointTotal = PointTotal;
			Job.Snapshot.bOutputReceived = true;
		}
	}

#if PCG_PROFILING_ENABLED
	/**
	 * Reads the inspection cache of a finished job the way FPVEditor::GetDataFromPin does
	 * (PVEditor.cpp:450-484): stack = { execution source, graph, node, pin }. Runs on the game
	 * thread while the source (and therefore its inspection cache) is still alive.
	 */
	void CollectInspection(FJob& Job)
	{
		UPCGDefaultExecutionSource* Source = Job.Source.Get();
		UPCGGraph* Graph = Source ? Source->GetGraph() : nullptr;
		if (!Source || !Graph)
		{
			return;
		}
		const FPCGGraphExecutionInspection& Inspection = Source->GetExecutionState().GetInspection();

		FPCGStack BaseStack;
		BaseStack.PushFrame(Source);
		BaseStack.PushFrame(Graph);

		const TArray<UPCGNode*>& Nodes = Graph->GetNodes();
		for (int32 NodeIndex = 0; NodeIndex < Nodes.Num(); ++NodeIndex)
		{
			UPCGNode* Node = Nodes[NodeIndex];
			if (!Node)
			{
				continue;
			}
			if (Job.Options.InspectNodeFilter && !Job.Options.InspectNodeFilter(Node))
			{
				continue;
			}

			NSAIPCGStandalone::FInspectedNodeSummary Summary;
			Summary.NodeIndex = NodeIndex;
			Summary.NodeTitle = Node->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
			if (const UPCGSettings* Settings = Node->GetSettings())
			{
				Summary.SettingsClass = Settings->GetClass()->GetName();
			}

			auto TryPin = [&](const UPCGPin* Pin, bool bInputPin) -> bool
			{
				if (!Pin)
				{
					return false;
				}
				FPCGStack Stack = BaseStack;
				Stack.PushFrame(Node);
				Stack.PushFrame(Pin);
				const bool bFound = Inspection.InspectData(Stack, [&](const FPCGDataCollection& Collection)
				{
					SummariseCollection(Collection, Summary.Data, Summary.PointTotal);
					if (Job.Options.InspectDataExtra)
					{
						for (const FPCGTaggedData& Tagged : Collection.TaggedData)
						{
							Job.Options.InspectDataExtra(Tagged.Data.Get(), Summary.Extra);
						}
					}
				});
				if (bFound)
				{
					Summary.Pin = Pin->Properties.Label.ToString();
					Summary.bInputPin = bInputPin;
					Summary.bHasData = Summary.Data.Num() > 0;
				}
				return bFound;
			};

			bool bAny = false;
			for (const TObjectPtr<UPCGPin>& Pin : Node->GetInputPins())
			{
				if (TryPin(Pin.Get(), true))
				{
					bAny = true;
					break;
				}
			}
			if (!bAny)
			{
				for (const TObjectPtr<UPCGPin>& Pin : Node->GetOutputPins())
				{
					if (TryPin(Pin.Get(), false))
					{
						break;
					}
				}
			}
			Job.Snapshot.InspectedNodes.Add(MoveTemp(Summary));
		}
	}
#endif // PCG_PROFILING_ENABLED

	/** Marks a job finished; the caller holds JobsLock and runs on the game thread. */
	void FinishJob(FJob& Job, const TCHAR* ErrorIfNoOutput)
	{
		Job.EndSeconds = FPlatformTime::Seconds();
		Job.Snapshot.bFinished = true;
		if (Job.Snapshot.bOutputReceived)
		{
			Job.Snapshot.Status = TEXT("completed");
		}
		else if (Job.Snapshot.bCancelRequested)
		{
			Job.Snapshot.Status = TEXT("cancelled");
		}
		else
		{
			Job.Snapshot.Status = TEXT("aborted");
			if (ErrorIfNoOutput && Job.Snapshot.Error.IsEmpty())
			{
				Job.Snapshot.Error = ErrorIfNoOutput;
			}
		}
#if PCG_PROFILING_ENABLED
		if (Job.Options.bEnableInspection && !Job.Snapshot.bCancelRequested)
		{
			// Must run before Sunset()/release: the inspection cache lives on the source.
			CollectInspection(Job);
		}
#endif
		if (UPCGDefaultExecutionSource* Source = Job.Source.Get())
		{
			// Unbind graph-change tracking so later graph edits cannot re-trigger this source.
			Source->Sunset();
		}
		Job.Source.Reset();
	}

	void PruneRetainedJobs()
	{
		if (Jobs.Num() <= MaxRetainedJobs)
		{
			return;
		}
		TArray<int32> FinishedIds;
		for (const TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
		{
			if (Pair.Value->Snapshot.bFinished)
			{
				FinishedIds.Add(Pair.Key);
			}
		}
		FinishedIds.Sort();
		for (int32 Index = 0; Index < FinishedIds.Num() && Jobs.Num() > MaxRetainedJobs; ++Index)
		{
			Jobs.Remove(FinishedIds[Index]);
		}
	}

	bool Tick(float /*DeltaTime*/)
	{
		check(IsInGameThread());
		bool bAnyRunning = false;
		FScopeLock Lock(&JobsLock);
		for (TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
		{
			FJob& Job = *Pair.Value;
			if (Job.Snapshot.bFinished)
			{
				continue;
			}
			UPCGDefaultExecutionSource* Source = Job.Source.Get();
			if (Source && Source->GetExecutionState().IsGenerating())
			{
				bAnyRunning = true;
				continue;
			}
			FinishJob(Job, TEXT("PCG finished without producing an output collection (see the Output Log for graph errors)"));
		}
		PruneRetainedJobs();
		if (!bAnyRunning)
		{
			// Returning false unregisters this ticker; it is re-added by the next Start().
			TickHandle.Reset();
			return false;
		}
		return true;
	}

	void EnsureTicker()
	{
		if (!TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), TickIntervalSeconds);
		}
	}
}

namespace NSAIPCGStandalone
{
	bool IsSupported()
	{
		return true;
	}

	const TCHAR* NonStandaloneAllowedGraphClassPath()
	{
		return TEXT("/Script/ProceduralVegetation.ProceduralVegetationGraph");
	}

	int32 Start(UPCGGraphInterface* Graph, int32 Seed, FString& OutError)
	{
		FStartOptions Options;
		Options.Seed = Seed;
		return Start(Graph, Options, OutError);
	}

	int32 Start(UPCGGraphInterface* Graph, const FStartOptions& Options, FString& OutError)
	{
		check(IsInGameThread());
		if (!Graph)
		{
			OutError = TEXT("graph required");
			return 0;
		}
		if (!Graph->GetGraph())
		{
			OutError = TEXT("the graph interface has no underlying graph (instance without a base graph)");
			return 0;
		}
		const EPCGGraphUsage Usage = Graph->GetGraphUsage();
		bool bBypassedStandalone = false;
		if (!Graph->IsStandaloneGraph())
		{
			if (!Options.bAllowNonStandaloneGraph)
			{
				OutError = FString::Printf(TEXT("graph usage is '%s'; standalone generation needs GraphUsageContext Asset or Level. Retry after configure(\"graph\", { GraphUsageContext=\"Asset\" }) (no world) or { GraphUsageContext=\"Level\" } (current editor world)."), *UsageName(Usage));
				return 0;
			}
			// The bypass exists for Procedural Vegetation graphs only: their constructor forces
			// bIsStandaloneGraph=false and CanToggleStandaloneGraph() is false, yet FPVEditor runs
			// them through a plain UPCGDefaultExecutionSource. Any other class is still refused.
			UClass* AllowedClass = FindObject<UClass>(nullptr, NonStandaloneAllowedGraphClassPath());
			if (!AllowedClass || !Graph->GetGraph()->GetClass()->IsChildOf(AllowedClass))
			{
				OutError = FString::Printf(TEXT("graph usage is '%s' and the non-standalone bypass only applies to %s (this graph is %s)"),
					*UsageName(Usage), NonStandaloneAllowedGraphClassPath(), *Graph->GetGraph()->GetClass()->GetPathName());
				return 0;
			}
			bBypassedStandalone = true;
		}

		int32 JobId = 0;
		{
			FScopeLock Lock(&JobsLock);
			JobId = NextJobId++;
		}

		FPCGGenerationPostProcessCallback PostProcess = FPCGGenerationPostProcessCallback::CreateLambda(
			[JobId](const FPCGDataCollection& Collection)
			{
				RecordOutputs(JobId, Collection);
			});

		// bFireAndForgetExecution stays false: the job owns the source so it can be polled and cancelled,
		// and Generate() is invoked explicitly below.
		UPCGDefaultExecutionSource* Source = nullptr;
		if (!bBypassedStandalone && Usage == EPCGGraphUsage::Level)
		{
			// Mirrors the PCG editor's "Execute level graph" action: the current world's PCG subsystem is the world object.
			UPCGSubsystem* WorldSubsystem = UPCGSubsystem::GetSubsystemForCurrentWorld();
			if (!WorldSubsystem)
			{
				OutError = TEXT("no PCG subsystem for the current editor world; load a level before running a Level-usage graph");
				return 0;
			}
			FPCGDefaultWorldObjectExecutionSourceParams Params;
			Params.GraphInterface = Graph;
			Params.Seed = Options.Seed;
			Params.bFireAndForgetExecution = false;
			Params.PostProcessCallback = PostProcess;
			Params.WorldObject = WorldSubsystem;
			Source = IPCGBaseSubsystem::CreateExecutionSource<UPCGDefaultWorldObjectExecutionSource>(Params);
		}
		else
		{
			FPCGDefaultExecutionSourceParams Params;
			Params.GraphInterface = Graph;
			Params.Seed = Options.Seed;
			Params.bFireAndForgetExecution = false;
			Params.PostProcessCallback = PostProcess;
			Source = IPCGBaseSubsystem::CreateExecutionSource<UPCGDefaultExecutionSource>(Params);
		}
		if (!Source)
		{
			OutError = TEXT("PCG refused to create an execution source for this graph");
			return 0;
		}

#if PCG_PROFILING_ENABLED
		if (Options.bEnableInspection)
		{
			// Same switch the PCG editor flips when a component is inspected; the executor then
			// stores per-node input/output collections keyed by stack.
			Source->GetExecutionState().GetInspection().EnableInspection();
		}
#endif

		TUniquePtr<FJob> Job = MakeUnique<FJob>();
		Job->Snapshot.Id = JobId;
		Job->Snapshot.Status = TEXT("running");
		Job->Snapshot.GraphPath = Graph->GetPathName();
		Job->Snapshot.Usage = bBypassedStandalone ? TEXT("Vegetation") : UsageName(Usage);
		Job->Snapshot.Kind = Options.Kind.IsEmpty() ? TEXT("standalone") : Options.Kind;
		Job->Snapshot.Seed = Options.Seed;
		Job->Snapshot.bInspectionEnabled = Options.bEnableInspection;
		Job->Options = Options;
		Job->Source = TStrongObjectPtr<UPCGDefaultExecutionSource>(Source);
		Job->StartSeconds = FPlatformTime::Seconds();
		{
			FScopeLock Lock(&JobsLock);
			Jobs.Add(JobId, MoveTemp(Job));
		}

		Source->Generate();

		FScopeLock Lock(&JobsLock);
		FJob& Stored = *Jobs[JobId];
		if (!Source->GetExecutionState().IsGenerating())
		{
			// Scheduling failed synchronously (uncompilable graph, missing subsystem) or already completed.
			FinishJob(Stored, TEXT("PCG did not schedule the graph (check the Output Log for compile errors)"));
		}
		else
		{
			EnsureTicker();
		}
		return JobId;
	}

	bool GetSnapshot(int32 Id, FJobSnapshot& OutSnapshot)
	{
		FScopeLock Lock(&JobsLock);
		const TUniquePtr<FJob>* Found = Jobs.Find(Id);
		if (!Found)
		{
			return false;
		}
		OutSnapshot = (*Found)->Snapshot;
		OutSnapshot.ElapsedSeconds = ElapsedFor(**Found);
		return true;
	}

	bool Cancel(int32 Id, FString& OutError)
	{
		check(IsInGameThread());
		FScopeLock Lock(&JobsLock);
		TUniquePtr<FJob>* Found = Jobs.Find(Id);
		if (!Found)
		{
			OutError = FString::Printf(TEXT("unknown standalone generation job %d"), Id);
			return false;
		}
		FJob& Job = **Found;
		if (Job.Snapshot.bFinished)
		{
			OutError = FString::Printf(TEXT("job %d already finished (%s)"), Id, *Job.Snapshot.Status);
			return false;
		}
		Job.Snapshot.bCancelRequested = true;
		if (UPCGDefaultExecutionSource* Source = Job.Source.Get())
		{
			// Routes to IPCGBaseSubsystem::CancelGeneration, which aborts the scheduled tasks and
			// clears the source's generation task; the ticker then records the final status.
			Source->GetExecutionState().Cancel();
			if (!Source->GetExecutionState().IsGenerating())
			{
				FinishJob(Job, nullptr);
			}
		}
		else
		{
			FinishJob(Job, nullptr);
		}
		return true;
	}

	TArray<FJobSnapshot> List()
	{
		TArray<FJobSnapshot> Result;
		FScopeLock Lock(&JobsLock);
		TArray<int32> Ids;
		Jobs.GetKeys(Ids);
		Ids.Sort();
		for (int32 Id : Ids)
		{
			const FJob& Job = *Jobs[Id];
			FJobSnapshot Snapshot = Job.Snapshot;
			Snapshot.ElapsedSeconds = ElapsedFor(Job);
			Result.Add(MoveTemp(Snapshot));
		}
		return Result;
	}

	void Shutdown()
	{
		FScopeLock Lock(&JobsLock);
		if (TickHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
			TickHandle.Reset();
		}
		for (TPair<int32, TUniquePtr<FJob>>& Pair : Jobs)
		{
			FJob& Job = *Pair.Value;
			if (Job.Snapshot.bFinished)
			{
				continue;
			}
			Job.Snapshot.bCancelRequested = true;
			if (UPCGDefaultExecutionSource* Source = Job.Source.Get())
			{
				Source->GetExecutionState().Cancel();
			}
			FinishJob(Job, nullptr);
		}
		Jobs.Empty();
	}
}

#else // !NSAI_PCG_STANDALONE_GENERATION

namespace NSAIPCGStandalone
{
	bool IsSupported()
	{
		return false;
	}

	const TCHAR* NonStandaloneAllowedGraphClassPath()
	{
		return TEXT("/Script/ProceduralVegetation.ProceduralVegetationGraph");
	}

	int32 Start(UPCGGraphInterface* /*Graph*/, const FStartOptions& /*Options*/, FString& OutError)
	{
		OutError = TEXT("standalone graph generation requires UE 5.8+ (PCG execution sources)");
		return 0;
	}

	int32 Start(UPCGGraphInterface* /*Graph*/, int32 /*Seed*/, FString& OutError)
	{
		OutError = TEXT("standalone graph generation requires UE 5.8+ (PCG execution sources)");
		return 0;
	}

	bool GetSnapshot(int32 /*Id*/, FJobSnapshot& /*OutSnapshot*/)
	{
		return false;
	}

	bool Cancel(int32 /*Id*/, FString& OutError)
	{
		OutError = TEXT("standalone graph generation requires UE 5.8+ (PCG execution sources)");
		return false;
	}

	TArray<FJobSnapshot> List()
	{
		return {};
	}

	void Shutdown()
	{
	}
}

#endif // NSAI_PCG_STANDALONE_GENERATION
