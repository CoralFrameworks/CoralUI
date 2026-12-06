/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef CORAL_UI_UI_H
#define CORAL_UI_UI_H

/**
 * The SDK umbrella header.
 *
 * A consumer of the installed package can write `#include <coral/ui/UI.h>` and get the retained tree, the
 * element/reconciler pair, the styling and component model, the common controls, the layout
 * containers and the animation helpers. Individual headers stay usable for a minimal include set;
 * this one exists so an application does not have to enumerate a dozen paths to get started.
 */

#include <coral/ui/Animation.h>
#include <coral/ui/Application.h>
#include <coral/ui/Button.h>
#include <coral/ui/CheckBox.h>
#include <coral/ui/Clipboard.h>
#include <coral/ui/ColorButton.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/Command.h>
#include <coral/ui/Component.h>
#include <coral/ui/Curve.h>
#include <coral/ui/DateFormat.h>
#include <coral/ui/DockView.h>
#include <coral/ui/DragDrop.h>
#include <coral/ui/Element.h>
#include <coral/ui/ElementRegistry.h>
#include <coral/ui/ElementSpec.h>
#include <coral/ui/Flex.h>
#include <coral/ui/FrameStatsOverlay.h>
#include <coral/ui/HotReload.h>
#include <coral/ui/ProcessStats.h>
#include <coral/ui/DSL.h>
#include <coral/ui/DSLOverlay.h>
#include <coral/ui/Grid.h>
#include <coral/ui/IconButton.h>
#include <coral/ui/Layer.h>
#include <coral/ui/Motion.h>
#include <coral/ui/NumberFormat.h>
#include <coral/ui/Overlay.h>
#include <coral/ui/OverlayHost.h>
#include <coral/ui/ProgressBar.h>
#include <coral/ui/RadioButton.h>
#include <coral/ui/Reconciler.h>
#include <coral/ui/RecyclingListView.h>
#include <coral/ui/ScrollView.h>
#include <coral/ui/SegmentedControl.h>
#include <coral/ui/Slider.h>
#include <coral/ui/Spinner.h>
#include <coral/ui/Style.h>
#include <coral/ui/TableView.h>
#include <coral/ui/Table.h>
#include <coral/ui/TextInput.h>
#include <coral/ui/TitleBar.h>
#include <coral/ui/Theme.h>
#include <coral/ui/Translation.h>
#include <coral/ui/Toggle.h>
#include <coral/view/FrameTexture.h>
#include <coral/view/TextureView.h>
#include <coral/ui/Window.h>

#endif // CORAL_UI_UI_H
