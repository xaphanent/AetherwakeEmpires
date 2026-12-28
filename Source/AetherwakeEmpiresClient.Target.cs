using UnrealBuildTool;
using System.Collections.Generic;

public class AetherwakeEmpiresClientTarget : TargetRules
{
	public AetherwakeEmpiresClientTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Client;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AetherwakeEmpires");
	}
}
