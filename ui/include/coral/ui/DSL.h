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

#ifndef CORAL_UI_DSL_H
#define CORAL_UI_DSL_H

/**
 * Umbrella header for the DSL.
 *
 * `DSLCore.h` is the stable API contract (`dsl::kStage == Stage::Stable`); `DSLOverlay.h` and
 * `DSLStyle.h` are its stable companions. `DSLAlpha.h` holds the `dsl::alpha` forwarders, which are
 * one step below the core (`dsl::kForwardersStage == Stage::Alpha`); `DSLExperimental.h` is the
 * compatibility alias for their old namespace.
 */
#include <coral/ui/DSLCore.h>
#include <coral/ui/DSLAlpha.h>
#include <coral/ui/DSLExperimental.h>
#include <coral/ui/DSLOverlay.h>
#include <coral/ui/DSLStyle.h>

#endif // CORAL_UI_DSL_H