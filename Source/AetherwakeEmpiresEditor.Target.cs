using UnrealBuildTool;
using System.Collections.Generic;

public class AetherwakeEmpiresEditorTarget : TargetRules
{
	public AetherwakeEmpiresEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AetherwakeEmpires");
	}
}
