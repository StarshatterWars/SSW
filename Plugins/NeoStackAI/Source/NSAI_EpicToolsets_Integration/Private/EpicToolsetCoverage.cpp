// Copyright 2026 Betide Studio. All Rights Reserved.

#include "EpicToolsetCoverage.h"

#if WITH_NSAI_EPICTOOLSETS_INTEGRATION

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace NSAIEpicToolsetCoverage
{
	namespace
	{
		FToolMapping Map(const TCHAR* Pattern, const TCHAR* Equivalent)
		{
			FToolMapping Mapping;
			Mapping.ToolPattern = Pattern;
			Mapping.NeoStackEquivalent = Equivalent;
			return Mapping;
		}

		FStaticRow Row(
			const TCHAR* Plugin,
			TArray<FString> Qualifiers,
			bool bNoRedist,
			bool bPythonOnly,
			const TCHAR* DeclaredCoverage,
			TArray<FString> Verbs,
			TArray<FString> Modules,
			TArray<FString> Tests,
			TArray<FToolMapping> Tools,
			TArray<FString> SuggestedAllow,
			const TCHAR* Notes)
		{
			FStaticRow R;
			R.Plugin = Plugin;
			R.Qualifiers = MoveTemp(Qualifiers);
			R.bNoRedist = bNoRedist;
			R.bPythonOnly = bPythonOnly;
			R.DeclaredCoverage = DeclaredCoverage;
			R.NeoStackVerbs = MoveTemp(Verbs);
			R.NeoStackModules = MoveTemp(Modules);
			R.NeoStackTests = MoveTemp(Tests);
			R.Tools = MoveTemp(Tools);
			R.SuggestedAllow = MoveTemp(SuggestedAllow);
			R.Notes = Notes;
			return R;
		}

		FString FirstSegment(const FString& Name)
		{
			int32 DotIndex = INDEX_NONE;
			return Name.FindChar(TEXT('.'), DotIndex) ? Name.Left(DotIndex) : Name;
		}

		TArray<FStaticRow> BuildStaticTable()
		{
			TArray<FStaticRow> Table;

			// Not one of the 27 but always present live: Epic's own AgentSkill toolset.
			Table.Add(Row(TEXT("ToolsetRegistry"), { TEXT("ToolsetRegistry"), TEXT("toolset_registry") }, true, false, TEXT("full"),
				{ TEXT("epic_skills():list"), TEXT("epic_skills():get"), TEXT("epic_skills():add"), TEXT("epic_skills():configure"), TEXT("ue_tool('skill_list')"), TEXT("ue_tool('skill_details')") },
				{ TEXT("NSAI_EpicToolsets_Integration"), TEXT("NeoStackAI (ue_toolsets bridge)") },
				{ TEXT("NeoStack.EpicToolsets.SkillCreateUpdateRefusals"), TEXT("NeoStack.Toolsets.*"), TEXT("test_epic_toolsets.lua"), TEXT("test_ue_toolsets.lua") },
				{ Map(TEXT("ListSkills"), TEXT("epic_skills():list('epic') / ue_tool('skill_list')")),
				  Map(TEXT("GetSkills"), TEXT("epic_skills():get(paths) / ue_tool('skill_details')")),
				  Map(TEXT("CreateSkill"), TEXT("epic_skills():add(opts) [gated by bAllowSkillWriteThrough]")),
				  Map(TEXT("UpdateSkill"), TEXT("epic_skills():configure(path, opts) [gated]")) },
				{ TEXT("ToolsetRegistry.AgentSkillToolset.ListSkills"), TEXT("ToolsetRegistry.AgentSkillToolset.GetSkills") },
				TEXT("Create/Update stay blocked in the bridge; write-through goes through the native gated path.")));

			Table.Add(Row(TEXT("AIModuleToolset"), { TEXT("AIModuleToolset"), TEXT("aimodule_toolset") }, true, true, TEXT("partial"),
				{ TEXT("open_asset(BehaviorTree/Blackboard) handle"), TEXT("add_node"), TEXT("connect") }, { TEXT("NeoStackAI (BehaviorTree graph bindings)") },
				{ TEXT("test_behaviortree.lua") },
				{ Map(TEXT("*behavior_tree*"), TEXT("BehaviorTree graph verbs")), Map(TEXT("*blackboard*"), TEXT("Blackboard asset verbs")) },
				{}, TEXT("Python-defined BehaviorTreeTools; tool-level parity judged from the live schema.")));

			Table.Add(Row(TEXT("AllToolsets"), {}, true, false, TEXT("none"), {}, {}, {}, {}, {},
				TEXT("Meta plugin with no modules or tools; it only enables 21 sibling toolsets.")));

			Table.Add(Row(TEXT("AnimationAssistantToolset"), { TEXT("AnimationAssistantToolset"), TEXT("animation_toolset") }, false, true, TEXT("partial"),
				{ TEXT("sequencer_* verbs"), TEXT("cr_* Control Rig verbs"), TEXT("open_asset(LevelSequence) handle") },
				{ TEXT("NSAI_ControlRig_Integration"), TEXT("NeoStackAI (Sequencer bindings)") },
				{ TEXT("test_sequencer.lua"), TEXT("test_controlrig*.lua") },
				{ Map(TEXT("*Sequencer*"), TEXT("sequencer_* / LevelSequence handle")), Map(TEXT("*ControlRig*"), TEXT("cr_* verbs")),
				  Map(TEXT("*Keyframe*"), TEXT("sequencer keyframing verbs")), Map(TEXT("*Import*"), TEXT("import_asset / sequencer export")) },
				{}, TEXT("Large Python sequencer/control-rig surface; per-tool mapping is coarse.")));

			Table.Add(Row(TEXT("AutomationTestToolset"), { TEXT("AutomationTestToolset") }, true, false, TEXT("full"),
				{ TEXT("test_run"), TEXT("test_list"), TEXT("test_stop"), TEXT("test_get_summary"), TEXT("test_get_results"), TEXT("test_get_report_path") },
				{ TEXT("NeoStackAI (LuaBinding_AutomationTesting.cpp)") }, { TEXT("test_automationtesting.lua") },
				{ Map(TEXT("ListTests"), TEXT("test_list")), Map(TEXT("DiscoverTests"), TEXT("test_list")), Map(TEXT("RunTests"), TEXT("test_run")),
				  Map(TEXT("RunTestsByFilter"), TEXT("test_run(filters)")), Map(TEXT("GetTestStatus"), TEXT("test_get_summary")),
				  Map(TEXT("GetTestResults"), TEXT("test_get_results")), Map(TEXT("StopTests"), TEXT("test_stop")) },
				{ TEXT("*AutomationTestToolset*.ListTests"), TEXT("*AutomationTestToolset*.DiscoverTests"), TEXT("*AutomationTestToolset*.GetTestStatus"), TEXT("*AutomationTestToolset*.GetTestResults") },
				TEXT("")));

			Table.Add(Row(TEXT("ChaosClothAssetToolset"), { TEXT("ChaosClothAssetToolset") }, false, false, TEXT("partial"),
				{ TEXT("clothing_create"), TEXT("clothing_bind"), TEXT("clothing_unbind"), TEXT("clothing_list_assets"), TEXT("clothing_list_bindings"), TEXT("clothing_configure") },
				{ TEXT("NeoStackAI (clothing_* verbs)"), TEXT("NSAI_ChaosOutfit_Integration") }, { TEXT("test_clothing.lua") },
				{ Map(TEXT("CreateClothingAsset"), TEXT("clothing_create")), Map(TEXT("AssignClothingToSection"), TEXT("clothing_bind")),
				  Map(TEXT("RemoveClothingFromSection"), TEXT("clothing_unbind")), Map(TEXT("ListClothingAssets"), TEXT("clothing_list_assets")),
				  Map(TEXT("GetSectionClothing"), TEXT("clothing_list_bindings")), Map(TEXT("ConvertClothingAssetCommonToChaosClothAsset"), TEXT("")) },
				{ TEXT("*ChaosClothAssetToolset*.ListClothingAssets"), TEXT("*ChaosClothAssetToolset*.GetSectionClothing") }, TEXT("")));

			Table.Add(Row(TEXT("ConfigSettingsToolset"), { TEXT("ConfigSettingsToolset") }, false, false, TEXT("full"),
				{ TEXT("list_settings"), TEXT("get_setting"), TEXT("search_settings"), TEXT("find_plugin_settings"), TEXT("read_config"), TEXT("write_config") },
				{ TEXT("NeoStackAI (LuaBinding_Settings.cpp)") }, { TEXT("test_settings.lua") },
				{ Map(TEXT("ListContainers"), TEXT("list_settings")), Map(TEXT("ListCategories"), TEXT("list_settings(container)")),
				  Map(TEXT("ListSections"), TEXT("list_settings(container)")), Map(TEXT("GetSectionSchema"), TEXT("get_setting():list_properties()")),
				  Map(TEXT("GetSectionPropertyValues"), TEXT("get_setting():get(name)")), Map(TEXT("SetSectionProperties"), TEXT("get_setting():set(name, value)")),
				  Map(TEXT("SaveSection"), TEXT("get_setting():save()")), Map(TEXT("ResetSectionToDefaults"), TEXT("get_setting():reset()")) },
				{ TEXT("*ConfigSettingsToolset*.List*"), TEXT("*ConfigSettingsToolset*.Get*") }, TEXT("")));

			Table.Add(Row(TEXT("ConversationToolset"), { TEXT("ConversationToolset"), TEXT("conversation_toolset") }, true, true, TEXT("none"),
				{}, {}, {}, {}, {}, TEXT("CommonConversation graphs have no NeoStack verbs yet.")));

			Table.Add(Row(TEXT("DataRegistryToolset"), { TEXT("DataRegistryToolset") }, true, false, TEXT("partial"),
				{ TEXT("open_asset(DataRegistry) handle: info/list/configure") }, { TEXT("NSAI_DataRegistry_Integration") }, { TEXT("test_data_registry.lua") },
				{ Map(TEXT("ListRegistries"), TEXT("find_assets('DataRegistry')")), Map(TEXT("GetRegistryInfo"), TEXT("open_asset(registry):info()")),
				  Map(TEXT("GetSchema"), TEXT("open_asset(registry):info()")), Map(TEXT("ListItems"), TEXT("open_asset(registry):list('items')")),
				  Map(TEXT("ListDataSources"), TEXT("open_asset(registry):list('sources')")), Map(TEXT("ListRuntimeSources"), TEXT("")), Map(TEXT("GetItems"), TEXT("")) },
				{ TEXT("*DataRegistryToolset*.*") }, TEXT("Every DataRegistry tool is a read.")));

			Table.Add(Row(TEXT("DataflowAgent"), { TEXT("DataflowAgent") }, true, false, TEXT("partial"),
				{ TEXT("open_asset(Dataflow) handle"), TEXT("add_node"), TEXT("connect"), TEXT("disconnect"), TEXT("delete_node") },
				{ TEXT("NSAI_Dataflow_Integration") }, { TEXT("test_dataflow.lua") },
				{ Map(TEXT("CreateGraph"), TEXT("create_asset(path, 'Dataflow')")), Map(TEXT("GetGraphStructure"), TEXT("read_graph")),
				  Map(TEXT("ListNodeTypes"), TEXT("find_nodes")), Map(TEXT("GetNodeTypeSchema"), TEXT("find_nodes")), Map(TEXT("UpdateNode"), TEXT("set_pin / configure")),
				  Map(TEXT("GetNodeInfo"), TEXT("read_graph")), Map(TEXT("RepositionNode"), TEXT("move_node")), Map(TEXT("RemoveNode"), TEXT("delete_node")),
				  Map(TEXT("ConnectNodePins"), TEXT("connect")), Map(TEXT("DisconnectNodePins"), TEXT("disconnect")), Map(TEXT("ListVariables"), TEXT("dataflow handle list('variables')")),
				  Map(TEXT("AddVariable"), TEXT("dataflow handle add('variable')")), Map(TEXT("RemoveVariable"), TEXT("dataflow handle remove('variable')")), Map(TEXT("SetVariable"), TEXT("dataflow handle configure")),
				  Map(TEXT("*CommentBox"), TEXT("")), Map(TEXT("*DataflowCompatible*"), TEXT("")), Map(TEXT("*Template*"), TEXT("")) },
				{ TEXT("*DataflowAgent*.GetGraphStructure"), TEXT("*DataflowAgent*.ListNodeTypes"), TEXT("*DataflowAgent*.GetNodeTypeSchema"), TEXT("*DataflowAgent*.GetNodeInfo"), TEXT("*DataflowAgent*.ListVariables") },
				TEXT("")));

			Table.Add(Row(TEXT("EditorToolset"), { TEXT("EditorToolset"), TEXT("editor_toolset") }, false, false, TEXT("partial"),
				{ TEXT("screenshot"), TEXT("select_actor"), TEXT("select_all_actors"), TEXT("deselect_all"), TEXT("get_selected_actors"), TEXT("open_asset"), TEXT("read_log"), TEXT("find_cvars"), TEXT("playtest_status"), TEXT("create_asset"), TEXT("spawn_actor"), TEXT("add_node"), TEXT("connect") },
				{ TEXT("NeoStackAI core bindings") }, { TEXT("test_global_functions.lua"), TEXT("test_level_design.lua"), TEXT("test_blueprint*.lua"), TEXT("test_material*.lua") },
				{ Map(TEXT("SearchCVars"), TEXT("find_cvars")), Map(TEXT("CaptureEditorImage"), TEXT("screenshot")), Map(TEXT("CaptureViewport"), TEXT("screenshot")),
				  Map(TEXT("SelectActors"), TEXT("select_actor")), Map(TEXT("GetCameraTransform"), TEXT("")), Map(TEXT("SetCameraTransform"), TEXT("")),
				  Map(TEXT("FocusOnActors"), TEXT("")), Map(TEXT("WorldPosToScreenCoords"), TEXT("")), Map(TEXT("ScreenCoordsToWorld"), TEXT("")),
				  Map(TEXT("GetSelectedAssets"), TEXT("")), Map(TEXT("GetContentBrowserPath"), TEXT("")), Map(TEXT("SetContentBrowserPath"), TEXT("")),
				  Map(TEXT("OpenEditorForAsset"), TEXT("open_asset")), Map(TEXT("GetOpenAssets"), TEXT("")), Map(TEXT("IsPIERunning"), TEXT("playtest_status")),
				  Map(TEXT("GetLogEntries"), TEXT("read_log")), Map(TEXT("GetLogCategories"), TEXT("")), Map(TEXT("GetVerbosity"), TEXT("")), Map(TEXT("SetVerbosity"), TEXT("")),
				  Map(TEXT("*Actor*"), TEXT("spawn_actor / set_actor_property / level design verbs")), Map(TEXT("*Asset*"), TEXT("create_asset / open_asset / find_assets")),
				  Map(TEXT("*Blueprint*"), TEXT("Blueprint graph verbs (add_node/connect/compile)")), Map(TEXT("*Material*"), TEXT("Material graph verbs")),
				  Map(TEXT("*Texture*"), TEXT("import_asset / texture handle")), Map(TEXT("*DataTable*"), TEXT("DataTable handle")), Map(TEXT("*StringTable*"), TEXT("stringtable_* verbs")),
				  Map(TEXT("*StaticMesh*"), TEXT("static mesh handle")), Map(TEXT("*SkeletalMesh*"), TEXT("skeletal mesh handle")), Map(TEXT("*Scene*"), TEXT("level design verbs")) },
				{ TEXT("*EditorToolset*.Get*"), TEXT("*EditorToolset*.Capture*"), TEXT("*EditorToolset*.SearchCVars"), TEXT("*EditorToolset*.IsPIERunning") },
				TEXT("C++ EditorAppToolset/LogsToolset plus a large Python editor_toolset package (actor/asset/blueprint/material/...).")));

			Table.Add(Row(TEXT("GASToolsets"), { TEXT("GASToolsets") }, true, false, TEXT("partial"),
				{ TEXT("gameplay ability verbs"), TEXT("open_asset(GameplayAbility/GameplayEffect) handle") }, { TEXT("NSAI_GameplayAbilities_Integration") }, { TEXT("test_gameplay_ability.lua") },
				{ Map(TEXT("FindAttributeSetClasses"), TEXT("find_classes('AttributeSet')")), Map(TEXT("ListAttributes"), TEXT("attribute set handle")),
				  Map(TEXT("GetAttributeValues"), TEXT("playtest_read_state")), Map(TEXT("GetActiveEffects"), TEXT("")), Map(TEXT("GetGrantedAbilities"), TEXT("")), Map(TEXT("GetActiveTags"), TEXT("")),
				  Map(TEXT("ListCues"), TEXT("")), Map(TEXT("GetCueInfo"), TEXT("")), Map(TEXT("ExecuteCueOnSelectedActor"), TEXT("")), Map(TEXT("FindCueNotifyAssets"), TEXT("find_assets")),
				  Map(TEXT("CreateCueNotifyAsset"), TEXT("create_asset")), Map(TEXT("AddCueTag"), TEXT("")), Map(TEXT("RemoveCueTag"), TEXT("")), Map(TEXT("FindCueTagsWithoutNotifies"), TEXT("")) },
				{ TEXT("*GASToolsets*.Find*"), TEXT("*GASToolsets*.List*"), TEXT("*GASToolsets*.Get*") }, TEXT("")));

			Table.Add(Row(TEXT("GameFeaturesToolset"), { TEXT("GameFeaturesToolset") }, false, false, TEXT("none"),
				{ TEXT("list_plugins (partial)") }, {}, {},
				{ Map(TEXT("ListEnabledGameFeaturePlugins"), TEXT("")), Map(TEXT("ListDiscoveredGameFeaturePlugins"), TEXT("")), Map(TEXT("IsGameFeaturePlugin"), TEXT("")),
				  Map(TEXT("IsGameFeatureActive"), TEXT("")), Map(TEXT("GetGameFeatureState"), TEXT("")), Map(TEXT("RequestActivateGameFeature"), TEXT("")), Map(TEXT("RequestDeactivateGameFeature"), TEXT("")) },
				{ TEXT("*GameFeaturesToolset*.List*"), TEXT("*GameFeaturesToolset*.Is*"), TEXT("*GameFeaturesToolset*.Get*") }, TEXT("No Game Features verbs in NeoStack.")));

			Table.Add(Row(TEXT("GameplayTagsToolset"), { TEXT("GameplayTagsToolset") }, true, false, TEXT("none"),
				{}, {}, {},
				{ Map(TEXT("ListTags"), TEXT("")), Map(TEXT("GetTagInfo"), TEXT("")), Map(TEXT("AddTag"), TEXT("")), Map(TEXT("RemoveTag"), TEXT("")), Map(TEXT("RenameTag"), TEXT("")), Map(TEXT("FindReferencersByTag"), TEXT("")) },
				{ TEXT("*GameplayTagsToolset*.ListTags"), TEXT("*GameplayTagsToolset*.GetTagInfo"), TEXT("*GameplayTagsToolset*.FindReferencersByTag") }, TEXT("Gap: no gameplay-tag verbs in NeoStack.")));

			Table.Add(Row(TEXT("LiveCodingToolset"), { TEXT("LiveCodingToolset") }, true, false, TEXT("none"),
				{}, { TEXT("NeoStackAI links LiveCoding on Win64 but exposes no compile verb") }, {},
				{ Map(TEXT("CompileLiveCoding"), TEXT("")) }, {}, TEXT("Gap: no live-coding compile verb; mutating, never suggested for the allow list.")));

			Table.Add(Row(TEXT("MCPClientToolset"), { TEXT("MCPClientToolset") }, false, false, TEXT("none"),
				{ TEXT("epic_mcp") }, { TEXT("NSAI_EpicMCP_Integration") }, {}, {}, {},
				TEXT("Registers one FToolset per configured remote MCP server; no static tools.")));

			Table.Add(Row(TEXT("MVVMToolset"), { TEXT("MVVMToolset") }, true, false, TEXT("none"),
				{}, {}, {},
				{ Map(TEXT("AddViewModelProperty"), TEXT("")), Map(TEXT("AddViewModelToWidget"), TEXT("")), Map(TEXT("ListWidgetViewBindings"), TEXT("")),
				  Map(TEXT("RemoveWidgetViewBinding"), TEXT("")), Map(TEXT("CreateViewBinding"), TEXT("")), Map(TEXT("ListConversionFunctions"), TEXT("")) },
				{ TEXT("*MVVMToolset*.List*") }, TEXT("Gap: no MVVM verbs.")));

			Table.Add(Row(TEXT("MetaHumanGenerator"), { TEXT("MetaHumanGenerator"), TEXT("metahuman_toolset") }, false, true, TEXT("partial"),
				{ TEXT("metahuman_* verbs") }, { TEXT("NSAI_MetaHuman_Integration") }, { TEXT("test_metahuman.lua") },
				{ Map(TEXT("*"), TEXT("metahuman_* verbs (Creator editing)")) }, {}, TEXT("Python toolset; parity judged from the live schema.")));

			Table.Add(Row(TEXT("NiagaraToolsets"), { TEXT("NiagaraToolsets") }, false, false, TEXT("partial"),
				{ TEXT("open_asset(NiagaraSystem) handle"), TEXT("niagara_module_schema"), TEXT("niagara_* verbs") }, { TEXT("NSAI_Niagara_Integration") }, { TEXT("test_niagara.lua") },
				{ Map(TEXT("Get*Schema*"), TEXT("niagara_module_schema / handle info")), Map(TEXT("Get*Summary"), TEXT("handle info()")), Map(TEXT("Get*Topology"), TEXT("handle list()")),
				  Map(TEXT("Get*Data"), TEXT("handle list()/get")), Map(TEXT("Get*Values"), TEXT("handle list('inputs')")), Map(TEXT("GetDynamicInputChain"), TEXT("")), Map(TEXT("GetSystemDependencies"), TEXT("")),
				  Map(TEXT("Set*"), TEXT("handle configure()")), Map(TEXT("AddEmitter"), TEXT("handle add('emitter')")), Map(TEXT("RemoveEmitter"), TEXT("handle remove('emitter')")),
				  Map(TEXT("AddRenderer"), TEXT("handle add('renderer')")), Map(TEXT("RemoveRenderer"), TEXT("handle remove('renderer')")), Map(TEXT("AddModule"), TEXT("handle add('module')")),
				  Map(TEXT("RemoveModule"), TEXT("handle remove('module')")), Map(TEXT("*UserVariables"), TEXT("handle user parameters")), Map(TEXT("*SetParameter*"), TEXT("")),
				  Map(TEXT("GetAssetDiscoveryInfo"), TEXT("find_assets")), Map(TEXT("FindNiagaraScripts"), TEXT("find_assets('NiagaraScript')")), Map(TEXT("GetNiagaraScriptDigest"), TEXT("niagara_module_schema")),
				  Map(TEXT("GetUserVariables"), TEXT("component handle")), Map(TEXT("GetVariable"), TEXT("")), Map(TEXT("SetVariable"), TEXT("")), Map(TEXT("SetSystem"), TEXT("")), Map(TEXT("UEnum_Info"), TEXT("")) },
				{ TEXT("*NiagaraToolsets*.Get*"), TEXT("*NiagaraToolsets*.Find*") }, TEXT("56 C++ tools plus Python skills under Content/Python/skills.")));

			Table.Add(Row(TEXT("PCGToolset"), { TEXT("PCGToolset") }, false, false, TEXT("partial"),
				{ TEXT("open_asset(PCGGraph) handle"), TEXT("add_node"), TEXT("connect"), TEXT("generate_standalone"), TEXT("pcg_generation_status") }, { TEXT("NSAI_PCG_Integration") }, { TEXT("test_pcg.lua") },
				{ Map(TEXT("GetGraphStructure"), TEXT("read_graph")), Map(TEXT("SetGraphParams"), TEXT("pcg handle configure('params')")), Map(TEXT("RemoveGraphParams"), TEXT("pcg handle remove('param')")),
				  Map(TEXT("GetGraphSchema"), TEXT("pcg handle info()")), Map(TEXT("GetGraphDescription"), TEXT("pcg handle info()")), Map(TEXT("SetGraphDescription"), TEXT("")),
				  Map(TEXT("ListGraphInstances"), TEXT("find_assets('PCGGraphInstance')")), Map(TEXT("SpawnGraphInstance"), TEXT("create_asset(path, 'PCGGraphInstance')")),
				  Map(TEXT("GetGraphInstanceParams"), TEXT("instance handle list('overrides')")), Map(TEXT("SetGraphInstanceParams"), TEXT("instance handle configure")), Map(TEXT("ResetGraphInstanceParams"), TEXT("")),
				  Map(TEXT("ListNativeNodes"), TEXT("find_nodes")), Map(TEXT("ListAvailableSubgraphs"), TEXT("find_assets('PCGGraph')")), Map(TEXT("GetNativeNodeSchema"), TEXT("find_nodes")),
				  Map(TEXT("UpdateNode"), TEXT("set_pin / configure")), Map(TEXT("SetNodeComment"), TEXT("")), Map(TEXT("GetNodeInfo"), TEXT("read_graph")), Map(TEXT("RepositionNode"), TEXT("move_node")),
				  Map(TEXT("RemoveNode"), TEXT("delete_node")), Map(TEXT("DisconnectNodePins"), TEXT("disconnect")), Map(TEXT("GetNodeDataView"), TEXT("")), Map(TEXT("*CommentBox"), TEXT("")),
				  Map(TEXT("*Spatial*"), TEXT("")) },
				{ TEXT("*PCGToolset*.Get*"), TEXT("*PCGToolset*.List*") }, TEXT("")));

			Table.Add(Row(TEXT("PhysicsToolsets"), { TEXT("PhysicsToolsets") }, true, false, TEXT("partial"),
				{ TEXT("open_asset(PhysicsAsset) handle"), TEXT("physics asset verbs") }, { TEXT("NeoStackAI (physics asset bindings)") }, { TEXT("test_physicsasset.lua") },
				{ Map(TEXT("GetBodyNames"), TEXT("physics asset handle list('bodies')")), Map(TEXT("GetBodyShapes"), TEXT("physics asset handle list('shapes')")),
				  Map(TEXT("SetSphere"), TEXT("physics asset handle add/configure shape")), Map(TEXT("SetCapsule"), TEXT("physics asset handle add/configure shape")), Map(TEXT("SetBox"), TEXT("physics asset handle add/configure shape")),
				  Map(TEXT("RemoveShape"), TEXT("physics asset handle remove('shape')")), Map(TEXT("AddBody"), TEXT("physics asset handle add('body')")), Map(TEXT("RemoveBody"), TEXT("physics asset handle remove('body')")),
				  Map(TEXT("GetBodyPhysicsMode"), TEXT("")), Map(TEXT("SetBodyPhysicsMode"), TEXT("")), Map(TEXT("GetBodyMassScale"), TEXT("")), Map(TEXT("SetBodyMassScale"), TEXT("")),
				  Map(TEXT("GetConstraints"), TEXT("physics asset handle list('constraints')")), Map(TEXT("AddConstraint"), TEXT("physics asset handle add('constraint')")),
				  Map(TEXT("SetConstraintLimits"), TEXT("physics asset handle configure('constraint')")), Map(TEXT("RemoveConstraint"), TEXT("physics asset handle remove('constraint')")) },
				{ TEXT("*PhysicsToolsets*.Get*") }, TEXT("")));

			Table.Add(Row(TEXT("PluginToolset"), { TEXT("PluginToolset") }, false, false, TEXT("partial"),
				{ TEXT("list_plugins"), TEXT("get_plugin"), TEXT("set_plugin_enabled") }, { TEXT("NeoStackAI (LuaBinding_Settings.cpp)") }, { TEXT("test_settings.lua") },
				{ Map(TEXT("ListEnabledPlugins"), TEXT("list_plugins('enabled')")), Map(TEXT("ListDiscoveredPlugins"), TEXT("list_plugins('all')")), Map(TEXT("GetPluginInfo"), TEXT("get_plugin")),
				  Map(TEXT("IsEnabled"), TEXT("get_plugin(name).enabled")), Map(TEXT("GetPluginDependencies"), TEXT("get_plugin(name).dependencies")), Map(TEXT("GetPluginDependents"), TEXT("")),
				  Map(TEXT("GetPluginForAsset"), TEXT("")), Map(TEXT("GetPluginTemplateDescriptions"), TEXT("")), Map(TEXT("IsPluginCreationAllowed"), TEXT("")),
				  Map(TEXT("ValidateNewPluginNameAndLocation"), TEXT("")), Map(TEXT("CreatePlugin"), TEXT("")), Map(TEXT("IsPluginModificationAllowed"), TEXT("")),
				  Map(TEXT("SetPluginEnabled"), TEXT("set_plugin_enabled")), Map(TEXT("GetPluginDescriptor"), TEXT("get_plugin")), Map(TEXT("UpdatePluginDescriptor"), TEXT("")),
				  Map(TEXT("AddPluginDependency"), TEXT("")), Map(TEXT("RemovePluginDependency"), TEXT("")) },
				{ TEXT("*PluginToolset*.List*"), TEXT("*PluginToolset*.Get*"), TEXT("*PluginToolset*.Is*") }, TEXT("No CreatePlugin / descriptor editing equivalent.")));

			Table.Add(Row(TEXT("SemanticSearchToolset"), { TEXT("SemanticSearchToolset") }, false, false, TEXT("none"),
				{}, {}, {},
				{ Map(TEXT("Search"), TEXT("")), Map(TEXT("FindSimilar"), TEXT("")) },
				{ TEXT("*SemanticSearchToolset*.Search"), TEXT("*SemanticSearchToolset*.FindSimilar") }, TEXT("Gap: no semantic search verb; both tools are reads.")));

			Table.Add(Row(TEXT("SequencerAnimMixerToolset"), { TEXT("SequencerAnimMixerToolset"), TEXT("sequencer_animmixer_toolset") }, false, true, TEXT("none"),
				{}, {}, {}, {}, {}, TEXT("Content-only Python plugin (no modules); no anim-mixer verbs in NeoStack.")));

			Table.Add(Row(TEXT("SlateInspectorToolset"), { TEXT("SlateInspectorToolset") }, true, false, TEXT("partial"),
				{ TEXT("screenshot") }, { TEXT("NeoStackAI (ScreenshotViewportTool)") }, {},
				{ Map(TEXT("Snapshot"), TEXT("")), Map(TEXT("Observe"), TEXT("")), Map(TEXT("Unobserve"), TEXT("")), Map(TEXT("ListObservers"), TEXT("")), Map(TEXT("Screenshot"), TEXT("screenshot")),
				  Map(TEXT("Click"), TEXT("")), Map(TEXT("Hover"), TEXT("")), Map(TEXT("Type"), TEXT("")), Map(TEXT("PressKey"), TEXT("")), Map(TEXT("SelectOption"), TEXT("")),
				  Map(TEXT("Drag"), TEXT("")), Map(TEXT("Windows"), TEXT("")), Map(TEXT("WaitFor"), TEXT("")), Map(TEXT("FillForm"), TEXT("")) },
				{ TEXT("*SlateInspectorToolset*.Snapshot"), TEXT("*SlateInspectorToolset*.Windows"), TEXT("*SlateInspectorToolset*.ListObservers") },
				TEXT("playtest_click/playtest_key are PIE-side, not Slate; UI driving is a gap.")));

			Table.Add(Row(TEXT("StateTreeToolset"), { TEXT("StateTreeToolset"), TEXT("state_tree_toolset") }, true, true, TEXT("partial"),
				{ TEXT("open_asset(StateTree) handle"), TEXT("statetree_* verbs") }, { TEXT("NSAI_StateTree_Integration") }, { TEXT("test_statetree*.lua") },
				{ Map(TEXT("*"), TEXT("StateTree handle (states/tasks/transitions/schema)")) }, {}, TEXT("Python toolset; parity judged from the live schema.")));

			Table.Add(Row(TEXT("UMGToolSet"), { TEXT("UMGToolSet") }, false, false, TEXT("partial"),
				{ TEXT("open_asset(WidgetBlueprint) handle"), TEXT("widget verbs") }, { TEXT("NeoStackAI (LuaBinding_WidgetBlueprint.cpp)") }, { TEXT("test_widget_blueprint.lua") },
				{ Map(TEXT("AddWidget"), TEXT("widget handle add('widget')")), Map(TEXT("SetNamedSlotContent"), TEXT("")), Map(TEXT("GetWidgets"), TEXT("widget handle list('widgets')")),
				  Map(TEXT("GetNamedSlots"), TEXT("")), Map(TEXT("ListWidgetBlueprints"), TEXT("find_assets('WidgetBlueprint')")), Map(TEXT("ListWidgetClasses"), TEXT("find_classes")),
				  Map(TEXT("GetWidgetClassInfo"), TEXT("")), Map(TEXT("MoveWidget"), TEXT("widget handle move")), Map(TEXT("RemoveWidget"), TEXT("widget handle remove")),
				  Map(TEXT("RenameWidget"), TEXT("widget handle rename")), Map(TEXT("ToggleWidgetAsVariable"), TEXT("widget handle configure")), Map(TEXT("BindToEventProperty"), TEXT("")),
				  Map(TEXT("WrapWidgets"), TEXT("")), Map(TEXT("GetWidgetDescription"), TEXT("widget handle info()")), Map(TEXT("GetWidgetTreeDepth"), TEXT("")),
				  Map(TEXT("*UIComponent"), TEXT("")), Map(TEXT("ReplaceWidget*"), TEXT("")), Map(TEXT("CompileWidgetBlueprint"), TEXT("compile_blueprint")) },
				{ TEXT("*UMGToolSet*.Get*"), TEXT("*UMGToolSet*.List*") }, TEXT("")));

			Table.Add(Row(TEXT("WorldConditionsToolset"), { TEXT("WorldConditionsToolset") }, true, false, TEXT("none"),
				{}, {}, {},
				{ Map(TEXT("GetQueryDescription"), TEXT("")), Map(TEXT("GetConditionDescription"), TEXT("")) },
				{ TEXT("*WorldConditionsToolset*.*") }, TEXT("Both tools are reads; no NeoStack equivalent.")));

			return Table;
		}
	}

	const TArray<FStaticRow>& GetStaticTable()
	{
		static const TArray<FStaticRow> Table = BuildStaticTable();
		return Table;
	}

	const TArray<FString>& GetKnownToolsetPlugins()
	{
		static const TArray<FString> Plugins = {
			TEXT("AIModuleToolset"), TEXT("AllToolsets"), TEXT("AnimationAssistantToolset"), TEXT("AutomationTestToolset"),
			TEXT("ChaosClothAssetToolset"), TEXT("ConfigSettingsToolset"), TEXT("ConversationToolset"), TEXT("DataRegistryToolset"),
			TEXT("DataflowAgent"), TEXT("EditorToolset"), TEXT("GASToolsets"), TEXT("GameFeaturesToolset"), TEXT("GameplayTagsToolset"),
			TEXT("LiveCodingToolset"), TEXT("MCPClientToolset"), TEXT("MVVMToolset"), TEXT("MetaHumanGenerator"), TEXT("NiagaraToolsets"),
			TEXT("PCGToolset"), TEXT("PhysicsToolsets"), TEXT("PluginToolset"), TEXT("SemanticSearchToolset"), TEXT("SequencerAnimMixerToolset"),
			TEXT("SlateInspectorToolset"), TEXT("StateTreeToolset"), TEXT("UMGToolSet"), TEXT("WorldConditionsToolset")
		};
		return Plugins;
	}

	const FStaticRow* FindRowForToolsetName(const FString& ToolsetName)
	{
		const FString Qualifier = FirstSegment(ToolsetName);
		for (const FStaticRow& R : GetStaticTable())
		{
			for (const FString& Candidate : R.Qualifiers)
			{
				if (Candidate.Equals(Qualifier, ESearchCase::IgnoreCase) || ToolsetName.Equals(Candidate, ESearchCase::IgnoreCase))
				{
					return &R;
				}
			}
		}
		return nullptr;
	}

	FString FindEquivalent(const FStaticRow& R, const FString& LocalToolName)
	{
		// Exact (case-insensitive) match wins over wildcard patterns.
		for (const FToolMapping& Mapping : R.Tools)
		{
			if (!Mapping.ToolPattern.Contains(TEXT("*")) && Mapping.ToolPattern.Equals(LocalToolName, ESearchCase::IgnoreCase))
			{
				return Mapping.NeoStackEquivalent;
			}
		}
		for (const FToolMapping& Mapping : R.Tools)
		{
			if (Mapping.ToolPattern.Contains(TEXT("*")) && LocalToolName.MatchesWildcard(Mapping.ToolPattern, ESearchCase::IgnoreCase))
			{
				return Mapping.NeoStackEquivalent;
			}
		}
		return FString();
	}

	bool IsMutatingPattern(const FString& Pattern)
	{
		static const TCHAR* MutatingVerbs[] = {
			TEXT("Create"), TEXT("Update"), TEXT("Set"), TEXT("Remove"), TEXT("Delete"), TEXT("Compile"), TEXT("Run"), TEXT("Add"),
			TEXT("Execute"), TEXT("Spawn"), TEXT("Rename"), TEXT("Move"), TEXT("Reset"), TEXT("Save"), TEXT("Stop"), TEXT("Request"),
			TEXT("Click"), TEXT("Type"), TEXT("Press"), TEXT("Drag"), TEXT("Fill"), TEXT("Hover"), TEXT("Assign"), TEXT("Convert"),
			TEXT("Replace"), TEXT("Wrap"), TEXT("Toggle"), TEXT("Bind"), TEXT("Connect"), TEXT("Disconnect"), TEXT("Reposition"), TEXT("Observe")
		};
		int32 LastDot = INDEX_NONE;
		const FString Local = Pattern.FindLastChar(TEXT('.'), LastDot) ? Pattern.RightChop(LastDot + 1) : Pattern;
		if (Local == TEXT("*"))
		{
			// "Toolset.*" is only safe when the static row says every tool is a read; the
			// table authors those rows deliberately (DataRegistry, WorldConditions).
			return false;
		}
		for (const TCHAR* Verb : MutatingVerbs)
		{
			if (Local.StartsWith(Verb, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}
		return false;
	}

	namespace
	{
		TArray<TSharedPtr<FJsonValue>> ToJsonArray(const TArray<FString>& Values)
		{
			TArray<TSharedPtr<FJsonValue>> Array;
			for (const FString& Value : Values)
			{
				Array.Add(MakeShared<FJsonValueString>(Value));
			}
			return Array;
		}

		TSharedPtr<FJsonObject> RowToJson(const FStaticRow& R)
		{
			TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
			Json->SetStringField(TEXT("plugin"), R.Plugin);
			Json->SetArrayField(TEXT("qualifiers"), ToJsonArray(R.Qualifiers));
			Json->SetBoolField(TEXT("no_redist"), R.bNoRedist);
			Json->SetBoolField(TEXT("python_only"), R.bPythonOnly);
			Json->SetStringField(TEXT("declared_coverage"), R.DeclaredCoverage);
			Json->SetArrayField(TEXT("neostack_verbs"), ToJsonArray(R.NeoStackVerbs));
			Json->SetArrayField(TEXT("neostack_modules"), ToJsonArray(R.NeoStackModules));
			Json->SetArrayField(TEXT("neostack_tests"), ToJsonArray(R.NeoStackTests));
			TArray<FString> SafeAllow;
			for (const FString& Pattern : R.SuggestedAllow)
			{
				if (!IsMutatingPattern(Pattern))
				{
					SafeAllow.Add(Pattern);
				}
			}
			Json->SetArrayField(TEXT("suggested_allow"), ToJsonArray(SafeAllow));
			Json->SetStringField(TEXT("notes"), R.Notes);
			return Json;
		}
	}

	TSharedPtr<FJsonObject> BuildMatrix(const TSharedPtr<FJsonObject>& LiveList, const FBuildOptions& Options)
	{
		TSharedPtr<FJsonObject> Matrix = MakeShared<FJsonObject>();
		Matrix->SetBoolField(TEXT("ok"), true);
		Matrix->SetStringField(TEXT("generated_at"), FDateTime::UtcNow().ToIso8601());
		bool bLive = false;
		if (LiveList.IsValid())
		{
			LiveList->TryGetBoolField(TEXT("available"), bLive);
		}
		Matrix->SetBoolField(TEXT("available"), bLive);
		if (LiveList.IsValid())
		{
			FString LiveError;
			if (LiveList->TryGetStringField(TEXT("error"), LiveError) && !LiveError.IsEmpty())
			{
				Matrix->SetStringField(TEXT("live_error"), LiveError);
			}
		}

		int32 Full = 0, Partial = 0, None = 0, Unmapped = 0;
		TSet<FString> SeenPlugins;
		TArray<TSharedPtr<FJsonValue>> ToolsetsJson;

		const TArray<TSharedPtr<FJsonValue>>* LiveToolsets = nullptr;
		if (bLive && LiveList->TryGetArrayField(TEXT("toolsets"), LiveToolsets) && LiveToolsets)
		{
			for (const TSharedPtr<FJsonValue>& Value : *LiveToolsets)
			{
				const TSharedPtr<FJsonObject> Live = Value.IsValid() && Value->Type == EJson::Object ? Value->AsObject() : nullptr;
				FString Name;
				if (!Live.IsValid() || !Live->TryGetStringField(TEXT("name"), Name) || Name.IsEmpty())
				{
					continue;
				}
				const FStaticRow* R = FindRowForToolsetName(Name);
				TSharedPtr<FJsonObject> Entry = R ? RowToJson(*R) : MakeShared<FJsonObject>();
				Entry->SetStringField(TEXT("name"), Name);
				FString Version, Description;
				Live->TryGetStringField(TEXT("version"), Version);
				Live->TryGetStringField(TEXT("description"), Description);
				Entry->SetStringField(TEXT("version"), Version);
				Entry->SetStringField(TEXT("description"), Description);
				Entry->SetBoolField(TEXT("live"), true);
				if (R)
				{
					SeenPlugins.Add(R->Plugin);
				}

				int32 ToolCount = 0;
				int32 MappedCount = 0;
				int32 AllowedCount = 0;
				TArray<TSharedPtr<FJsonValue>> ToolsJson;
				const TArray<TSharedPtr<FJsonValue>>* LiveTools = nullptr;
				if (Live->TryGetArrayField(TEXT("tools"), LiveTools) && LiveTools)
				{
					for (const TSharedPtr<FJsonValue>& ToolValue : *LiveTools)
					{
						const TSharedPtr<FJsonObject> Tool = ToolValue.IsValid() && ToolValue->Type == EJson::Object ? ToolValue->AsObject() : nullptr;
						FString ToolName;
						if (!Tool.IsValid() || !Tool->TryGetStringField(TEXT("name"), ToolName))
						{
							continue;
						}
						++ToolCount;
						const FString Equivalent = R ? FindEquivalent(*R, ToolName) : FString();
						if (!Equivalent.IsEmpty())
						{
							++MappedCount;
						}
						bool bAllowed = false;
						Tool->TryGetBoolField(TEXT("execution_allowed"), bAllowed);
						if (bAllowed)
						{
							++AllowedCount;
						}
						if (Options.bIncludeTools)
						{
							TSharedPtr<FJsonObject> ToolJson = MakeShared<FJsonObject>();
							ToolJson->SetStringField(TEXT("name"), ToolName);
							FString FullName;
							Tool->TryGetStringField(TEXT("full_name"), FullName);
							ToolJson->SetStringField(TEXT("full_name"), FullName.IsEmpty() ? Name + TEXT(".") + ToolName : FullName);
							ToolJson->SetBoolField(TEXT("execution_allowed"), bAllowed);
							ToolJson->SetBoolField(TEXT("mutating"), IsMutatingPattern(ToolName));
							ToolJson->SetStringField(TEXT("neostack_equivalent"), Equivalent);
							ToolJson->SetBoolField(TEXT("covered"), !Equivalent.IsEmpty());
							ToolsJson.Add(MakeShared<FJsonValueObject>(ToolJson));
						}
					}
				}
				FString Coverage;
				if (!R)
				{
					Coverage = TEXT("unmapped");
					++Unmapped;
				}
				else if (ToolCount > 0 && MappedCount == ToolCount)
				{
					Coverage = TEXT("full");
					++Full;
				}
				else if (MappedCount > 0)
				{
					Coverage = TEXT("partial");
					++Partial;
				}
				else if (ToolCount == 0 && R->DeclaredCoverage != TEXT("none"))
				{
					// No tools exposed live (e.g. MCPClient without servers): fall back to the declared grade.
					Coverage = R->DeclaredCoverage;
					if (Coverage == TEXT("full")) { ++Full; } else if (Coverage == TEXT("partial")) { ++Partial; } else { ++None; }
				}
				else
				{
					Coverage = TEXT("none");
					++None;
				}
				Entry->SetStringField(TEXT("coverage"), Coverage);
				Entry->SetNumberField(TEXT("tool_count"), ToolCount);
				Entry->SetNumberField(TEXT("mapped_count"), MappedCount);
				Entry->SetNumberField(TEXT("execution_allowed_count"), AllowedCount);
				if (Options.bIncludeTools)
				{
					Entry->SetArrayField(TEXT("tools"), MoveTemp(ToolsJson));
				}
				ToolsetsJson.Add(MakeShared<FJsonValueObject>(Entry));
			}
		}

		// Static rows with no live toolset: report them so the report records which plugins were enabled.
		TArray<TSharedPtr<FJsonValue>> MissingJson;
		for (const FStaticRow& R : GetStaticTable())
		{
			if (SeenPlugins.Contains(R.Plugin))
			{
				continue;
			}
			TSharedPtr<FJsonObject> Entry = RowToJson(R);
			Entry->SetBoolField(TEXT("live"), false);
			Entry->SetStringField(TEXT("coverage"), R.DeclaredCoverage);
			MissingJson.Add(MakeShared<FJsonValueObject>(Entry));
		}

		Matrix->SetArrayField(TEXT("toolsets"), MoveTemp(ToolsetsJson));
		Matrix->SetArrayField(TEXT("missing_plugins"), MoveTemp(MissingJson));
		TSharedPtr<FJsonObject> Summary = MakeShared<FJsonObject>();
		Summary->SetNumberField(TEXT("full"), Full);
		Summary->SetNumberField(TEXT("partial"), Partial);
		Summary->SetNumberField(TEXT("none"), None);
		Summary->SetNumberField(TEXT("unmapped"), Unmapped);
		Summary->SetNumberField(TEXT("live_toolsets"), Full + Partial + None + Unmapped);
		Summary->SetNumberField(TEXT("static_rows"), GetStaticTable().Num());
		Summary->SetNumberField(TEXT("known_plugins"), GetKnownToolsetPlugins().Num());
		Matrix->SetObjectField(TEXT("summary"), Summary);
		return Matrix;
	}

	FString RenderMarkdown(const TSharedPtr<FJsonObject>& Matrix)
	{
		FString Out;
		if (!Matrix.IsValid())
		{
			return Out;
		}
		bool bAvailable = false;
		Matrix->TryGetBoolField(TEXT("available"), bAvailable);
		Out += TEXT("# Epic toolsets coverage matrix\n\n");
		Out += FString::Printf(TEXT("Generated %s. Live registry: %s. Grades are computed from the live tool list merged with NeoStack's static table; rows under 'Not enabled' carry the declared grade only.\n\n"),
			*Matrix->GetStringField(TEXT("generated_at")), bAvailable ? TEXT("available") : TEXT("unavailable"));
		const TSharedPtr<FJsonObject>* Summary = nullptr;
		if (Matrix->TryGetObjectField(TEXT("summary"), Summary) && Summary)
		{
			Out += FString::Printf(TEXT("Summary: full %d, partial %d, none %d, unmapped %d.\n\n"),
				static_cast<int32>((*Summary)->GetNumberField(TEXT("full"))), static_cast<int32>((*Summary)->GetNumberField(TEXT("partial"))),
				static_cast<int32>((*Summary)->GetNumberField(TEXT("none"))), static_cast<int32>((*Summary)->GetNumberField(TEXT("unmapped"))));
		}
		Out += TEXT("| Toolset | Plugin | Tools | Mapped | Coverage | Exec allowed | NeoStack verbs | Suggested read-only allow |\n|---|---|---|---|---|---|---|---|\n");
		const TArray<TSharedPtr<FJsonValue>>* Toolsets = nullptr;
		if (Matrix->TryGetArrayField(TEXT("toolsets"), Toolsets) && Toolsets)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Toolsets)
			{
				const TSharedPtr<FJsonObject> Entry = Value->AsObject();
				TArray<FString> Verbs, Allow;
				const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
				if (Entry->TryGetArrayField(TEXT("neostack_verbs"), Array) && Array) { for (const auto& V : *Array) { Verbs.Add(V->AsString()); } }
				if (Entry->TryGetArrayField(TEXT("suggested_allow"), Array) && Array) { for (const auto& V : *Array) { Allow.Add(V->AsString()); } }
				FString Plugin;
				Entry->TryGetStringField(TEXT("plugin"), Plugin);
				Out += FString::Printf(TEXT("| `%s` | %s | %d | %d | %s | %d | %s | %s |\n"),
					*Entry->GetStringField(TEXT("name")), *Plugin,
					static_cast<int32>(Entry->GetNumberField(TEXT("tool_count"))), static_cast<int32>(Entry->GetNumberField(TEXT("mapped_count"))),
					*Entry->GetStringField(TEXT("coverage")), static_cast<int32>(Entry->GetNumberField(TEXT("execution_allowed_count"))),
					*FString::Join(Verbs, TEXT(", ")), *FString::Join(Allow, TEXT(", ")));
			}
		}
		Out += TEXT("\n## Not enabled in this editor (declared grade only)\n\n| Plugin | NoRedist | Declared coverage | Notes |\n|---|---|---|---|\n");
		const TArray<TSharedPtr<FJsonValue>>* Missing = nullptr;
		if (Matrix->TryGetArrayField(TEXT("missing_plugins"), Missing) && Missing)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Missing)
			{
				const TSharedPtr<FJsonObject> Entry = Value->AsObject();
				bool bNoRedist = false;
				Entry->TryGetBoolField(TEXT("no_redist"), bNoRedist);
				Out += FString::Printf(TEXT("| %s | %s | %s | %s |\n"), *Entry->GetStringField(TEXT("plugin")), bNoRedist ? TEXT("yes") : TEXT("no"),
					*Entry->GetStringField(TEXT("coverage")), *Entry->GetStringField(TEXT("notes")));
			}
		}
		Out += TEXT("\n## Tools\n\n");
		if (Toolsets)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Toolsets)
			{
				const TSharedPtr<FJsonObject> Entry = Value->AsObject();
				const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
				if (!Entry->TryGetArrayField(TEXT("tools"), Tools) || !Tools || Tools->IsEmpty())
				{
					continue;
				}
				Out += FString::Printf(TEXT("### `%s`\n\n| Tool | Mutating | Exec allowed | NeoStack equivalent |\n|---|---|---|---|\n"), *Entry->GetStringField(TEXT("name")));
				for (const TSharedPtr<FJsonValue>& ToolValue : *Tools)
				{
					const TSharedPtr<FJsonObject> Tool = ToolValue->AsObject();
					bool bMutating = false, bAllowed = false;
					Tool->TryGetBoolField(TEXT("mutating"), bMutating);
					Tool->TryGetBoolField(TEXT("execution_allowed"), bAllowed);
					Out += FString::Printf(TEXT("| `%s` | %s | %s | %s |\n"), *Tool->GetStringField(TEXT("full_name")),
						bMutating ? TEXT("yes") : TEXT("no"), bAllowed ? TEXT("yes") : TEXT("no"), *Tool->GetStringField(TEXT("neostack_equivalent")));
				}
				Out += TEXT("\n");
			}
		}
		return Out;
	}

	FString GetDefaultEvidenceDirectory()
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("NeoStackSupportEvidence"), TEXT("V4"), TEXT("epic_toolsets")));
	}

	bool WriteEvidence(const TSharedPtr<FJsonObject>& Matrix, const FString& InDirectory, FString& OutJsonPath, FString& OutMarkdownPath, FString& OutError)
	{
		const FString Directory = InDirectory.IsEmpty() ? GetDefaultEvidenceDirectory() : FPaths::ConvertRelativePathToFull(InDirectory);
		IFileManager& Files = IFileManager::Get();
		if (!Files.DirectoryExists(*Directory) && !Files.MakeDirectory(*Directory, true))
		{
			OutError = FString::Printf(TEXT("Unable to create %s"), *Directory);
			return false;
		}
		OutJsonPath = FPaths::Combine(Directory, TEXT("matrix.json"));
		OutMarkdownPath = FPaths::Combine(Directory, TEXT("matrix.md"));
		FString JsonText;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&JsonText);
		FJsonSerializer::Serialize(Matrix.ToSharedRef(), Writer);
		if (!FFileHelper::SaveStringToFile(JsonText, *OutJsonPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("Unable to write %s"), *OutJsonPath);
			return false;
		}
		if (!FFileHelper::SaveStringToFile(RenderMarkdown(Matrix), *OutMarkdownPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			OutError = FString::Printf(TEXT("Unable to write %s"), *OutMarkdownPath);
			return false;
		}
		return true;
	}
}

#endif // WITH_NSAI_EPICTOOLSETS_INTEGRATION
