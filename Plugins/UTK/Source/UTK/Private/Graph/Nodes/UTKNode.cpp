#include "Graph/Nodes/UTKNode.h"

#include "Graph/Nodes/UTKNodeFactory.h"
#include "UI/Toolkit/UTKEditorApp.h"

UUTKNode::UUTKNode()
{
	NodeGuid = FGuid::NewGuid();
}

void UUTKNode::PostLoad()
{
	Super::PostLoad();
	RebuildDefinitionFromType();
}

void UUTKNode::PostDuplicate(bool bDuplicateForPIE)
{
	Super::PostDuplicate(bDuplicateForPIE);
	RebuildDefinitionFromType();
}

void UUTKNode::PostPasteNode()
{
	Super::PostPasteNode();
	RebuildDefinitionFromType();
}

void UUTKNode::AllocateDefaultPins()
{
	for (const auto& PinDef : NodeDefinition.Pins)
	{
		const EEdGraphPinDirection Direction = PinDef.bInput ? EGPD_Input : EGPD_Output;

		if (!FindPin(PinDef.Name, Direction))
			CreatePin(Direction, NAME_None, PinDef.Name);
	}
}

FText UUTKNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return NodeDefinition.DisplayName;
}

void UUTKNode::SetDefinition(const FUTKNodeDefinition& InDefinition)
{
	NodeDefinition = InDefinition;
	NodeType = InDefinition.TypeId;
	EnsureSettingsInstance(InDefinition);
}

const FUTKNodeDefinition& UUTKNode::GetDefinition() const
{
	return NodeDefinition;
}

const FUTKNodePinDefinition* UUTKNode::FindPinDefinition(FName PinName, EEdGraphPinDirection Direction) const
{
	const bool bInput = Direction == EGPD_Input;

	for (const FUTKNodePinDefinition& Pin : NodeDefinition.Pins)
	{
		if (Pin.Name == PinName && Pin.bInput == bInput)
		{
			return &Pin;
		}
	}

	return nullptr;
}

void UUTKNode::InvalidateCache()
{
	OutputCache.Reset();
}

void UUTKNode::InvalidateOutputCache(FName OutputPinName)
{
	OutputCache.Remove(OutputPinName);
}

FUTKNodeCacheEntry* UUTKNode::FindCacheEntry(FName OutputPinName)
{
	return OutputCache.Find(OutputPinName);
}

const FUTKNodeCacheEntry* UUTKNode::FindCacheEntry(FName OutputPinName) const
{
	return OutputCache.Find(OutputPinName);
}

FUTKNodeCacheEntry& UUTKNode::GetOrAddCacheEntry(FName OutputPinName)
{
	return OutputCache.FindOrAdd(OutputPinName);
}

void UUTKNode::EnsureSettingsInstance(const FUTKNodeDefinition& Definition)
{
	if (Settings && Definition.SettingsClass && Settings->IsA(Definition.SettingsClass))
		return;

	Settings = nullptr;

	if (Definition.SettingsClass && Definition.SettingsClass->IsChildOf(UUTKNodeSettings::StaticClass()))
	{
		Settings = NewObject<UUTKNodeSettings>(
			this,
			Definition.SettingsClass,
			NAME_None,
			RF_Transactional
		);
	}
}

void UUTKNode::RebuildDefinitionFromType()
{
	if (NodeType.IsNone())
		return;

	FUTKNodeDefinition Definition;

	if (FUTKNodeFactory::Get().GetDefinition(NodeType, Definition))
	{
		SetDefinition(Definition);
		AllocateDefaultPins();
	}
}