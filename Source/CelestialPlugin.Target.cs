// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CelestialPluginTarget : TargetRules
{
	public CelestialPluginTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("CelestialPlugin");
	}
}