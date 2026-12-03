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

#include "TsfTextStore.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace coral::ui::win32detail {

TsfTextStore::TsfTextStore(std::shared_ptr<TsfTextTarget> target, const HWND hwnd)
    : mTarget(std::move(target)), mHwnd(hwnd), mText(mTarget != nullptr ? mTarget->text() : L"") {
  mSelection.style.ase = TS_AE_NONE;
  mSelection.style.fInterimChar = FALSE;
  mSelection.acpEnd = static_cast<LONG>(mText.size());
}

TsfTextStore::~TsfTextStore() {
  if (mSink != nullptr) mSink->Release();
}

void TsfTextStore::syncFromTarget() {
  if (mTarget == nullptr) return;
  mText = mTarget->text();
  mSelection.acpStart = clampPosition(mSelection.acpStart);
  mSelection.acpEnd = clampPosition(mSelection.acpEnd);
}

HRESULT STDMETHODCALLTYPE TsfTextStore::QueryInterface(REFIID riid, void** out) {
  if (out == nullptr) return E_INVALIDARG;
  *out = nullptr;
  if (riid == __uuidof(IUnknown) || riid == __uuidof(ITextStoreACP)) {
    *out = static_cast<ITextStoreACP*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(ITfContextOwnerCompositionSink)) {
    *out = static_cast<ITfContextOwnerCompositionSink*>(this);
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE TsfTextStore::AddRef() {
  return ++mRefCount;
}

ULONG STDMETHODCALLTYPE TsfTextStore::Release() {
  const ULONG count = --mRefCount;
  if (count == 0) delete this;
  return count;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::AdviseSink(REFIID riid, IUnknown* punk,
    const DWORD mask) {
  if (punk == nullptr) return E_INVALIDARG;
  if (riid != __uuidof(ITextStoreACPSink)) return E_NOINTERFACE;
  ITextStoreACPSink* sink = nullptr;
  if (FAILED(punk->QueryInterface(__uuidof(ITextStoreACPSink), reinterpret_cast<void**>(&sink))) ||
      sink == nullptr) {
    return E_NOINTERFACE;
  }
  if (mSink != nullptr) mSink->Release();
  mSink = sink;
  mSinkMask = mask;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::UnadviseSink(IUnknown* punk) {
  if (punk == nullptr) return E_INVALIDARG;
  if (mSink != nullptr) {
    mSink->Release();
    mSink = nullptr;
    mSinkMask = 0;
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::RequestLock(const DWORD flags, HRESULT* session) {
  if (session == nullptr) return E_INVALIDARG;
  if (mSink == nullptr) return E_FAIL;
  mInLock = true;
  *session = mSink->OnLockGranted(flags);
  mInLock = false;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetStatus(TS_STATUS* status) {
  if (status == nullptr) return E_INVALIDARG;
  status->dwDynamicFlags = 0;
  status->dwStaticFlags = TS_SS_NOHIDDENTEXT;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::QueryInsert(const LONG start, const LONG end,
    const ULONG length, LONG* resultStart, LONG* resultEnd) {
  if (resultStart == nullptr || resultEnd == nullptr) return E_INVALIDARG;
  const LONG begin = clampPosition(start);
  const LONG finish = clampPosition(end);
  *resultStart = begin;
  *resultEnd = std::min(static_cast<LONG>(mText.size()), begin + static_cast<LONG>(length));
  (void)finish;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetSelection(const ULONG index, const ULONG count,
    TS_SELECTION_ACP* selection, ULONG* fetched) {
  if (selection == nullptr || fetched == nullptr) return E_INVALIDARG;
  if (index != 0 && index != TS_DEFAULT_SELECTION) return E_INVALIDARG;
  if (count > 0) selection[0] = mSelection;
  *fetched = 1;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::SetSelection(const ULONG count,
    const TS_SELECTION_ACP* selection) {
  if (selection == nullptr || count == 0) return E_INVALIDARG;
  mSelection = selection[0];
  mSelection.acpStart = clampPosition(mSelection.acpStart);
  mSelection.acpEnd = clampPosition(mSelection.acpEnd);
  if (mTarget != nullptr) mTarget->setSelection(mSelection.acpStart, mSelection.acpEnd);
  return notifySelectionChange();
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetText(const LONG start, const LONG end, WCHAR* plain,
    const ULONG plainCapacity, ULONG* plainLength, TS_RUNINFO* runs, const ULONG runCapacity,
    ULONG* runLength, LONG* next) {
  if (plainLength == nullptr || runLength == nullptr || next == nullptr) return E_INVALIDARG;
  const LONG begin = clampPosition(start);
  const LONG finish = end < 0 ? static_cast<LONG>(mText.size()) : clampPosition(end);
  const ULONG available = finish > begin ? static_cast<ULONG>(finish - begin) : 0;
  const ULONG copied = std::min(available, plainCapacity);
  if (plain != nullptr && copied > 0) std::memcpy(plain, mText.data() + begin, copied * sizeof(WCHAR));
  *plainLength = copied;
  if (runs != nullptr && runCapacity > 0) {
    runs[0].uCount = copied;
    runs[0].type = TS_RT_PLAIN;
    *runLength = 1;
  } else {
    *runLength = 0;
  }
  *next = begin + static_cast<LONG>(copied);
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::SetText(const DWORD flags, const LONG start,
    const LONG end, const WCHAR* text, const ULONG length, TS_TEXTCHANGE* change) {
  (void)flags;
  const LONG begin = clampPosition(start);
  const LONG finish = clampPosition(end);
  const std::wstring replacement = text != nullptr && length > 0 ? std::wstring(text, length) : L"";
  replaceRange(begin, finish, replacement);
  if (change != nullptr) {
    change->acpStart = begin;
    change->acpOldEnd = finish;
    change->acpNewEnd = begin + static_cast<LONG>(replacement.size());
  }
  return notifyTextChange(begin, finish, begin + static_cast<LONG>(replacement.size()));
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetFormattedText(LONG, LONG, IDataObject** dataObject) {
  if (dataObject != nullptr) *dataObject = nullptr;
  return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetEmbedded(LONG, REFGUID, REFIID, IUnknown** object) {
  if (object != nullptr) *object = nullptr;
  return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::QueryInsertEmbedded(const GUID*, const FORMATETC*,
    BOOL* insertable) {
  if (insertable != nullptr) *insertable = FALSE;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::InsertEmbedded(DWORD, LONG, LONG, IDataObject*,
    TS_TEXTCHANGE* change) {
  (void)change;
  return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::InsertTextAtSelection(const DWORD flags,
    const WCHAR* text, const ULONG length, LONG* start, LONG* end, TS_TEXTCHANGE* change) {
  const LONG begin = mSelection.acpStart;
  const LONG finish = mSelection.acpEnd;
  if (start != nullptr) *start = begin;
  if (end != nullptr) *end = begin + static_cast<LONG>(length);
  if ((flags & TS_IAS_QUERYONLY) != 0) return S_OK;
  const std::wstring replacement = text != nullptr && length > 0 ? std::wstring(text, length) : L"";
  replaceRange(begin, finish, replacement);
  mSelection.acpStart = begin + static_cast<LONG>(replacement.size());
  mSelection.acpEnd = mSelection.acpStart;
  if (mTarget != nullptr) mTarget->setSelection(mSelection.acpStart, mSelection.acpEnd);
  if (change != nullptr) {
    change->acpStart = begin;
    change->acpOldEnd = finish;
    change->acpNewEnd = mSelection.acpStart;
  }
  return notifyTextChange(begin, finish, mSelection.acpStart);
}

HRESULT STDMETHODCALLTYPE TsfTextStore::InsertEmbeddedAtSelection(DWORD, IDataObject*, LONG*,
    LONG*, TS_TEXTCHANGE*) {
  return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::RequestSupportedAttrs(DWORD, ULONG, const TS_ATTRID*) {
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::RequestAttrsAtPosition(LONG, ULONG, const TS_ATTRID*,
    DWORD) {
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::RequestAttrsTransitioningAtPosition(LONG, ULONG,
    const TS_ATTRID*, DWORD) {
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::FindNextAttrTransition(LONG, LONG, ULONG, const TS_ATTRID*,
    DWORD, LONG* next, BOOL* found, LONG* foundOffset) {
  if (next != nullptr) *next = 0;
  if (found != nullptr) *found = FALSE;
  if (foundOffset != nullptr) *foundOffset = 0;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::RetrieveRequestedAttrs(ULONG, TS_ATTRVAL* attributes,
    ULONG* fetched) {
  (void)attributes;
  if (fetched != nullptr) *fetched = 0;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetEndACP(LONG* end) {
  if (end == nullptr) return E_INVALIDARG;
  *end = static_cast<LONG>(mText.size());
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetActiveView(TsViewCookie* view) {
  if (view == nullptr) return E_INVALIDARG;
  *view = 0;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetACPFromPoint(TsViewCookie, const POINT* point,
    DWORD, LONG* position) {
  if (position == nullptr) return E_INVALIDARG;
  (void)point;
  *position = mSelection.acpStart;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetTextExt(TsViewCookie, LONG, LONG, RECT* rect,
    BOOL* clipped) {
  if (rect == nullptr || clipped == nullptr) return E_INVALIDARG;
  const Rect caret = mTarget != nullptr ? mTarget->caretRect() : Rect{};
  rect->left = static_cast<LONG>(caret.getLeft());
  rect->top = static_cast<LONG>(caret.getTop());
  rect->right = static_cast<LONG>(caret.getRight());
  rect->bottom = static_cast<LONG>(caret.getBottom());
  *clipped = FALSE;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetScreenExt(TsViewCookie, RECT* rect) {
  if (rect == nullptr) return E_INVALIDARG;
  if (mHwnd == nullptr || GetClientRect(mHwnd, rect) == FALSE) {
    *rect = RECT{};
    return E_FAIL;
  }
  POINT origin{ rect->left, rect->top };
  ClientToScreen(mHwnd, &origin);
  rect->left = origin.x;
  rect->top = origin.y;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::GetWnd(TsViewCookie, HWND* hwnd) {
  if (hwnd == nullptr) return E_INVALIDARG;
  *hwnd = mHwnd;
  return S_OK;
}

LONG TsfTextStore::clampPosition(const LONG position) const noexcept {
  return std::clamp<LONG>(position, 0, static_cast<LONG>(mText.size()));
}

void TsfTextStore::replaceRange(const LONG start, const LONG end, std::wstring text) {
  mText.replace(static_cast<size_t>(start), static_cast<size_t>(end - start), text);
  if (!mComposing) syncTarget();
}

void TsfTextStore::syncTarget() {
  if (mTarget == nullptr) return;
  mTarget->replaceText(mText);
  mTarget->setSelection(mSelection.acpStart, mSelection.acpEnd);
}

std::wstring TsfTextStore::compositionText(ITfCompositionView* composition) const {
  if (composition == nullptr) return {};
  ITfRange* range = nullptr;
  if (FAILED(composition->GetRange(&range)) || range == nullptr) return {};
  ITfRangeACP* acp = nullptr;
  std::wstring text;
  if (SUCCEEDED(range->QueryInterface(__uuidof(ITfRangeACP), reinterpret_cast<void**>(&acp))) &&
      acp != nullptr) {
    LONG start = 0;
    LONG length = 0;
    if (SUCCEEDED(acp->GetExtent(&start, &length)) && start >= 0 && length > 0) {
      const size_t begin = static_cast<size_t>(start);
      if (begin < mText.size()) {
        text = mText.substr(begin, std::min<size_t>(static_cast<size_t>(length),
          mText.size() - begin));
      }
    }
    acp->Release();
  }
  range->Release();
  return text;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::OnStartComposition(ITfCompositionView* composition,
    BOOL* ok) {
  mComposing = true;
  if (mCompositionCallback) mCompositionCallback(compositionText(composition));
  if (ok != nullptr) *ok = TRUE;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::OnUpdateComposition(ITfCompositionView* composition,
    ITfRange*) {
  if (mCompositionCallback) mCompositionCallback(compositionText(composition));
  return S_OK;
}

HRESULT STDMETHODCALLTYPE TsfTextStore::OnEndComposition(ITfCompositionView*) {
  mComposing = false;
  if (mCompositionCallback) mCompositionCallback({});
  syncTarget();
  return S_OK;
}

HRESULT TsfTextStore::notifyTextChange(const LONG start, const LONG oldEnd, const LONG newEnd) {
  if (mSink == nullptr || (mSinkMask & TS_AS_TEXT_CHANGE) == 0) return S_OK;
  TS_TEXTCHANGE change{ start, oldEnd, newEnd };
  return mSink->OnTextChange(0, &change);
}

HRESULT TsfTextStore::notifySelectionChange() {
  if (mSink == nullptr || (mSinkMask & TS_AS_SEL_CHANGE) == 0) return S_OK;
  return mSink->OnSelectionChange();
}

} // namespace coral::ui::win32detail
