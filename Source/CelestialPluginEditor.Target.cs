// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CelestialPluginEditorTarget : TargetRules
{
	public CelestialPluginEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("CelestialPlugin");
	}
}