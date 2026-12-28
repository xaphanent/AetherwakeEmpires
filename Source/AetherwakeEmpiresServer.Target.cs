using UnrealBuildTool;
using System.Collections.Generic;

public class AetherwakeEmpiresServerTarget : TargetRules
{
	public AetherwakeEmpiresServerTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Server;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AetherwakeEmpires");
	}
}
