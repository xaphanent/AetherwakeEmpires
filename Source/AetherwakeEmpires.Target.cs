using UnrealBuildTool;
using System.Collections.Generic;

public class AetherwakeEmpiresTarget : TargetRules
{
	public AetherwakeEmpiresTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("AetherwakeEmpires");
	}
}
