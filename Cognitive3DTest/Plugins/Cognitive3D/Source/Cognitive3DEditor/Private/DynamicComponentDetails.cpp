#pragma once

/*
** Copyright (c) 2024 Cognitive3D, Inc. All rights reserved.
*/

#include "DynamicComponentDetails.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "Cognitive3D/Public/C3DRigUtil.h"

TSharedRef<IDetailCustomization> IDynamicObjectComponentDetails::MakeInstance()
{
	return MakeShareable( new IDynamicObjectComponentDetails);
}

void IDynamicObjectComponentDetails::CustomizeDetails( IDetailLayoutBuilder& DetailLayout )
{
	TArray< TWeakObjectPtr<UObject> > SelectedObjects; //= DetailLayout.GetSelectedObjects();
	DetailLayout.GetObjectsBeingCustomized(SelectedObjects);

	for( int32 ObjectIndex = 0; ObjectIndex < SelectedObjects.Num(); ++ObjectIndex )
	{
		TWeakObjectPtr<UObject> CurrentObject = SelectedObjects[ObjectIndex];
		if ( CurrentObject.IsValid() )
		{
			UDynamicObject* CurrentCaptureActor = Cast<UDynamicObject>(CurrentObject.Get());
			if (CurrentCaptureActor != NULL)
			{
				SelectedDynamicObject = CurrentCaptureActor;
				break;
			}
		}
	}

	// Track Skeleton: how many joints the runtime will send (C3DRig, the same list the export checks).
	DetailLayout.EditCategory( "DynamicObject" )
	.AddCustomRow( NSLOCTEXT("Cognitive3DEditor", "RigJoints", "Rig Joints") )
	.Visibility(TAttribute<EVisibility>::Create([this]()
	{
		return SelectedDynamicObject.IsValid() && SelectedDynamicObject->bTrackSkeleton ? EVisibility::Visible : EVisibility::Collapsed;
	}))
	.NameContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.Text(NSLOCTEXT("Cognitive3DEditor", "RigJointsLabel", "Rig Joints"))
	]
	.ValueContent()
	[
		SNew(STextBlock)
		.Font(IDetailLayoutBuilder::GetDetailFont())
		.ToolTipText(NSLOCTEXT("Cognitive3DEditor", "RigJointsTooltip", "Bones of the visible skinned meshes at and below the component this Dynamic Object is attached to, each name once. 0: nothing to track."))
		.Text(TAttribute<FText>::Create([this]()
		{
			TArray<FC3DRigJoint> Joints;
			if (SelectedDynamicObject.IsValid())
			{
				C3DRig::BuildJointList(SelectedDynamicObject.Get(), Joints);
			}
			return FText::AsNumber(Joints.Num());
		}))
	];

	DetailLayout.EditCategory( "DynamicObject" )
	.AddCustomRow( NSLOCTEXT("Cognitive3DEditor", "RefreshDynamicObject", "Refresh Dynamic Object") )
	.ValueContent()
	.MaxDesiredWidth(200.f)
	.MinDesiredWidth(200.f)
	[
		SNew(SButton)
		.ContentPadding(1)
		.IsEnabled_Raw(this, &IDynamicObjectComponentDetails::HasOwnerAndExportDirAndName)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		.ToolTipText(this, &IDynamicObjectComponentDetails::GetExportTooltip)
		.OnClicked(this, &IDynamicObjectComponentDetails::Export)
		[
			SNew( STextBlock )
			.Font( IDetailLayoutBuilder::GetDetailFont() )
			.Text(FText::FromString("Export Mesh") )
		]
	];
	DetailLayout.EditCategory( "DynamicObject" )
	.AddCustomRow( NSLOCTEXT("Cognitive3DEditor", "RefreshDynamicObject", "Refresh Dynamic Object") )
	.ValueContent()
	.MaxDesiredWidth(200.f)
	.MinDesiredWidth(200.f)
	[
		SNew(SButton)
		.ContentPadding(1)
		.IsEnabled_Raw(this, &IDynamicObjectComponentDetails::HasOwnerAndMeshExportDirAndName)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		.ToolTipText(this, &IDynamicObjectComponentDetails::GetScreenshotTooltip)
		.OnClicked(this, &IDynamicObjectComponentDetails::TakeScreenshot)
		[
			SNew( STextBlock )
			.Font( IDetailLayoutBuilder::GetDetailFont() )
			.Text(FText::FromString("Take Screenshot") )
		]
	];
	DetailLayout.EditCategory( "DynamicObject" )
	.AddCustomRow( NSLOCTEXT("Cognitive3DEditor", "RefreshDynamicObject", "Refresh Dynamic Object") )
	.ValueContent()
	.MaxDesiredWidth(200.f)
	.MinDesiredWidth(200.f)
	[
		SNew(SButton)
		.ContentPadding(1)
		.IsEnabled_Raw(this, &IDynamicObjectComponentDetails::HasExportAndValidSceneData)
		.VAlign(VAlign_Center)
		.HAlign(HAlign_Center)
		.ToolTipText(this,&IDynamicObjectComponentDetails::GetUploadTooltip)
		.OnClicked(this, &IDynamicObjectComponentDetails::Upload)
		[
			SNew( STextBlock )
			.Font( IDetailLayoutBuilder::GetDetailFont() )
			.Text(FText::FromString("Upload Mesh") )
		]
	];
	DetailLayout.EditCategory( "DynamicObject" )
	.AddCustomRow( NSLOCTEXT("Cognitive3DEditor", "RefreshDynamicObject", "Refresh Dynamic Object") )
	.ValueContent()
	.MaxDesiredWidth(200.f)
	.MinDesiredWidth(200.f)
	[
		SNew(SHorizontalBox)		
		+SHorizontalBox::Slot()
		[
			SNew(SButton)
			.ContentPadding(1)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			.ToolTipText(this, &IDynamicObjectComponentDetails::HandSetupText)
			.OnClicked(this, &IDynamicObjectComponentDetails::SetLeftHand)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromString("Set Left Hand"))
			]
		]
		+ SHorizontalBox::Slot()
		[
			SNew(SButton)
			.ContentPadding(1)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			.ToolTipText(this, &IDynamicObjectComponentDetails::HandSetupText)
			.OnClicked(this, &IDynamicObjectComponentDetails::SetRightHand)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(FText::FromString("Set Right Hand"))
			]
		]		
	];
}

bool IDynamicObjectComponentDetails::HasOwner() const
{
	return SelectedDynamicObject.Get() != NULL && (SelectedDynamicObject.Get()->GetAttachParent() != NULL);
}

bool IDynamicObjectComponentDetails::HasOwnerAndExportDirAndName() const
{
	if (!HasOwner()) { return false; }
	if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return false; }
	if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return false; }
	return true;
}

bool IDynamicObjectComponentDetails::HasOwnerAndMeshExportDirAndName() const
{
	if (!HasOwner()) { return false; }
	if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return false; }
	if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return false; }
	if (!FCognitiveEditorTools::GetInstance()->DynamicMeshDirectoryExists(SelectedDynamicObject.Get()->MeshName)) { return false; } //mesh directory exists
	return true;
}

bool IDynamicObjectComponentDetails::HasExportAndValidSceneData() const
{
	return false;

	//if (!HasOwner()) { return false; }
	//if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return false; } //base export directory exists
	//if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return false; } //mesh name is valid
	//if (!FCognitiveEditorTools::GetInstance()->DynamicMeshDirectoryExists(SelectedDynamicObject.Get()->MeshName)) { return false; } //mesh directory exists
	//if (!FCognitiveEditorTools::GetInstance()->GetCurrentSceneData().IsValid()) { return false; } //scene is valid
	//return true;
}

FText IDynamicObjectComponentDetails::GetUploadTooltip() const
{
	return FText::FromString("Use the Dynamic Object Window from the Cognitive3D Menu to Upload Dynamic Objects");

	//if (!HasOwner()) { return FText::FromString(""); }
	//if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return FText::FromString("Export Directory doesn't exist"); }
	//if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return FText::FromString("MeshName should not be empty"); }
	//if (!FCognitiveEditorTools::GetInstance()->GetCurrentSceneData().IsValid()) { return FText::FromString("Scene Data is invalid"); }
	//return FText::FromString("Upload the Dynamic Object Mesh to the current scene");
}

FText IDynamicObjectComponentDetails::HandSetupText() const
{
	return FText::FromString("This will configure the Dynamic Object for a specific hand. Make sure to select the Controller Type!");
}

FText IDynamicObjectComponentDetails::GetExportTooltip() const
{
	if (!HasOwner()) { return FText::FromString(""); }
	if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return FText::FromString("Export Directory doesn't exist"); } //base export directory exists
	if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return FText::FromString("MeshName should not be empty"); } //mesh name is valid
	if (!FCognitiveEditorTools::GetInstance()->DynamicMeshDirectoryExists(SelectedDynamicObject.Get()->MeshName)) { return FText::FromString("Export Directory doesn't exist"); } //mesh directory exists
	return FText::FromString("Exports the Dynamic Object Mesh to a temporary folder");
}

FText IDynamicObjectComponentDetails::GetScreenshotTooltip() const
{
	if (!HasOwner()) { return FText::FromString(""); }
	if (FCognitiveEditorTools::GetInstance()->GetBaseExportDirectory().IsEmpty()) { return FText::FromString("Export Directory doesn't exist"); } //base export directory exists
	if (SelectedDynamicObject.Get()->MeshName.IsEmpty()) { return FText::FromString("MeshName should not be empty"); } //mesh name is valid
	if (!FCognitiveEditorTools::GetInstance()->DynamicMeshDirectoryExists(SelectedDynamicObject.Get()->MeshName)) { return FText::FromString("Export Directory doesn't exist"); } //mesh directory exists
	return FText::FromString("Saves a screenshot of this Dynamic Object Mesh from the level viewport to a temporary folder");
}

FReply IDynamicObjectComponentDetails::SetRightHand()
{
	SelectedDynamicObject.Get()->IsController = true;
	SelectedDynamicObject.Get()->IsRightController = true;
	SelectedDynamicObject.Get()->SyncUpdateWithPlayer = true;
	SelectedDynamicObject.Get()->IdSourceType = EIdSourceType::GeneratedId;
	SelectedDynamicObject.Get()->MeshName = "RightHandMesh";
	SelectedDynamicObject.Get()->ResetRelativeTransform();

	//mark package to be saved
	UWorld* world = SelectedDynamicObject.Get()->GetWorld();
	if (world != NULL)
	{
		world->MarkPackageDirty();
	}
	else
	{
		SelectedDynamicObject.Get()->MarkPackageDirty();
	}
	return FReply::Handled();
}

FReply IDynamicObjectComponentDetails::SetLeftHand()
{
	SelectedDynamicObject.Get()->IsController = true;
	SelectedDynamicObject.Get()->IsRightController = false;
	SelectedDynamicObject.Get()->SyncUpdateWithPlayer = true;
	SelectedDynamicObject.Get()->IdSourceType = EIdSourceType::GeneratedId;
	SelectedDynamicObject.Get()->MeshName = "LeftHandMesh";
	SelectedDynamicObject.Get()->ResetRelativeTransform();

	//mark package to be saved
	UWorld* world = SelectedDynamicObject.Get()->GetWorld();
	if (world != NULL)
	{
		world->MarkPackageDirty();
	}
	else
	{
		SelectedDynamicObject.Get()->MarkPackageDirty();
	}
	return FReply::Handled();
}

FReply IDynamicObjectComponentDetails::TakeScreenshot()
{
	FCognitiveEditorTools::GetInstance()->TakeDynamicScreenshot(SelectedDynamicObject->MeshName);
	return FReply::Handled();
}

FReply IDynamicObjectComponentDetails::Export()
{
	GEditor->SelectNone(false, true, false);	
	GEditor->SelectActor(SelectedDynamicObject->GetOwner(), true, false, true);	
	FCognitiveEditorTools::GetInstance()->ExportSelectedDynamics();
	return FReply::Handled();
}

FReply IDynamicObjectComponentDetails::Upload()
{
	//needs to pass in target scene. this seems too bulky for a component, so guiding devs to Dynamic Object Window for now
	//FCognitiveEditorTools::GetInstance()->UploadDynamic(SelectedDynamicObject->MeshName);

	return FReply::Handled();
}
