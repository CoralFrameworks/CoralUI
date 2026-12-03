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

#ifndef CORAL_UI_WIN32_TSFINPUT_H
#define CORAL_UI_WIN32_TSFINPUT_H

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <msctf.h>

#include <functional>
#include <memory>
#include <string>

namespace coral::ui::win32detail {

class TsfTextStore;
class TsfTextTarget;

/**
 * The TSF client side of one window: thread manager, document manager and a single context.
 *
 * The class is deliberately opt-in while the IMM32 path remains the default. It owns the COM
 * references and forwards focus changes to TSF; the text store keeps the editor mirror.
 */
class TsfInput final {
 public:
  TsfInput();
  ~TsfInput();

  TsfInput(const TsfInput&) = delete;
  TsfInput& operator=(const TsfInput&) = delete;

  [[nodiscard]] bool initialize(HWND hwnd, std::shared_ptr<TsfTextTarget> target);
  void setFocus(bool focused);
  void syncFromTarget();
  void setCompositionCallback(std::function<void(std::wstring)> callback);
  [[nodiscard]] bool enabled() const noexcept { return mThreadMgr != nullptr; }

 private:
  void reset();

  ITfThreadMgr* mThreadMgr = nullptr;
  ITfDocumentMgr* mDocumentMgr = nullptr;
  ITfContext* mContext = nullptr;
  TsfTextStore* mStore = nullptr;
  TfClientId mClientId = TF_CLIENTID_NULL;
  DWORD mContextCookie = 0;
};

} // namespace coral::ui::win32detail

#endif // CORAL_UI_WIN32_TSFINPUT_H
