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

#include "TsfInput.h"

#include "TsfTextStore.h"

#include <objbase.h>

namespace coral::ui::win32detail {

TsfInput::TsfInput() = default;

TsfInput::~TsfInput() {
  reset();
}

bool TsfInput::initialize(const HWND hwnd, std::shared_ptr<TsfTextTarget> target) {
  reset();
  if (hwnd == nullptr || target == nullptr) return false;

  if (FAILED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
      __uuidof(ITfThreadMgr), reinterpret_cast<void**>(&mThreadMgr))) ||
      mThreadMgr == nullptr) {
    reset();
    return false;
  }
  if (FAILED(mThreadMgr->Activate(&mClientId))) {
    reset();
    return false;
  }
  if (FAILED(mThreadMgr->CreateDocumentMgr(&mDocumentMgr)) || mDocumentMgr == nullptr) {
    reset();
    return false;
  }

  mStore = new TsfTextStore(std::move(target), hwnd);
  if (FAILED(mDocumentMgr->CreateContext(mClientId, 0, static_cast<ITextStoreACP*>(mStore), &mContext, &mContextCookie)) ||
      mContext == nullptr) {
    reset();
    return false;
  }
  if (FAILED(mDocumentMgr->Push(mContext))) {
    reset();
    return false;
  }
  mThreadMgr->SetFocus(mDocumentMgr);
  return true;
}

void TsfInput::setFocus(const bool focused) {
  if (mThreadMgr == nullptr) return;
  mThreadMgr->SetFocus(focused ? mDocumentMgr : nullptr);
}

void TsfInput::setCompositionCallback(std::function<void(std::wstring)> callback) {
  if (mStore != nullptr) mStore->setCompositionCallback(std::move(callback));
}
void TsfInput::syncFromTarget() {
  if (mStore != nullptr) mStore->syncFromTarget();
}

void TsfInput::reset() {
  if (mThreadMgr != nullptr) mThreadMgr->SetFocus(nullptr);
  if (mDocumentMgr != nullptr && mContext != nullptr && mContextCookie != 0) {
    mDocumentMgr->Pop(mContextCookie);
  }
  if (mStore != nullptr) {
    mStore->Release();
    mStore = nullptr;
  }
  if (mContext != nullptr) {
    mContext->Release();
    mContext = nullptr;
  }
  if (mDocumentMgr != nullptr) {
    mDocumentMgr->Release();
    mDocumentMgr = nullptr;
  }
  if (mThreadMgr != nullptr) {
    mThreadMgr->Deactivate();
    mThreadMgr->Release();
    mThreadMgr = nullptr;
  }
  mClientId = TF_CLIENTID_NULL;
  mContextCookie = 0;
}

} // namespace coral::ui::win32detail
