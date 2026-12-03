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

#ifndef CORAL_UI_WIN32_TSFTEXTSTORE_H
#define CORAL_UI_WIN32_TSFTEXTSTORE_H

#include <coral/ui/Geometry.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <msctf.h>
#include <TextStor.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace coral::ui::win32detail {

/** The editor state a TSF text store reads and writes. */
class TsfTextTarget {
 public:
  virtual ~TsfTextTarget() = default;
  [[nodiscard]] virtual std::wstring text() const = 0;
  virtual void replaceText(std::wstring text) = 0;
  virtual void setSelection(LONG start, LONG end) = 0;
  [[nodiscard]] virtual Rect caretRect() const = 0;
};

/**
 * A minimal ITextStoreACP for one focused editor.
 *
 * The store keeps a UTF-16 mirror of the target, serialises edit locks through the TSF sink and
 * reports plain-text runs. Embedded objects and rich formatting are intentionally unsupported; the
 * cross-platform editor is plain text.
 */
class TsfTextStore final : public ITextStoreACP, public ITfContextOwnerCompositionSink {
 public:
  explicit TsfTextStore(std::shared_ptr<TsfTextTarget> target, HWND hwnd);
  ~TsfTextStore();

  TsfTextStore(const TsfTextStore&) = delete;
  TsfTextStore& operator=(const TsfTextStore&) = delete;

  void syncFromTarget();
  void syncTarget();
  void setCompositionCallback(std::function<void(std::wstring)> callback) {
    mCompositionCallback = std::move(callback);
  }

  // ITfContextOwnerCompositionSink
  HRESULT STDMETHODCALLTYPE OnStartComposition(ITfCompositionView* composition,
    BOOL* ok) override;
  HRESULT STDMETHODCALLTYPE OnUpdateComposition(ITfCompositionView* composition,
    ITfRange* updatedRange) override;
  HRESULT STDMETHODCALLTYPE OnEndComposition(ITfCompositionView* composition) override;

  // IUnknown
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;

  // ITextStoreACP
  HRESULT STDMETHODCALLTYPE AdviseSink(REFIID riid, IUnknown* punk, DWORD mask) override;
  HRESULT STDMETHODCALLTYPE UnadviseSink(IUnknown* punk) override;
  HRESULT STDMETHODCALLTYPE RequestLock(DWORD flags, HRESULT* session) override;
  HRESULT STDMETHODCALLTYPE GetStatus(TS_STATUS* status) override;
  HRESULT STDMETHODCALLTYPE QueryInsert(LONG start, LONG end, ULONG length, LONG* resultStart,
    LONG* resultEnd) override;
  HRESULT STDMETHODCALLTYPE GetSelection(ULONG index, ULONG count, TS_SELECTION_ACP* selection,
    ULONG* fetched) override;
  HRESULT STDMETHODCALLTYPE SetSelection(ULONG count, const TS_SELECTION_ACP* selection) override;
  HRESULT STDMETHODCALLTYPE GetText(LONG start, LONG end, WCHAR* plain, ULONG plainCapacity,
    ULONG* plainLength, TS_RUNINFO* runs, ULONG runCapacity, ULONG* runLength,
    LONG* next) override;
  HRESULT STDMETHODCALLTYPE SetText(DWORD flags, LONG start, LONG end, const WCHAR* text,
    ULONG length, TS_TEXTCHANGE* change) override;
  HRESULT STDMETHODCALLTYPE GetFormattedText(LONG start, LONG end,
    IDataObject** dataObject) override;
  HRESULT STDMETHODCALLTYPE GetEmbedded(LONG position, REFGUID service, REFIID riid,
    IUnknown** object) override;
  HRESULT STDMETHODCALLTYPE QueryInsertEmbedded(const GUID* service, const FORMATETC* format,
    BOOL* insertable) override;
  HRESULT STDMETHODCALLTYPE InsertEmbedded(DWORD flags, LONG start, LONG end,
    IDataObject* dataObject, TS_TEXTCHANGE* change) override;
  HRESULT STDMETHODCALLTYPE InsertTextAtSelection(DWORD flags, const WCHAR* text, ULONG length,
    LONG* start, LONG* end, TS_TEXTCHANGE* change) override;
  HRESULT STDMETHODCALLTYPE InsertEmbeddedAtSelection(DWORD flags, IDataObject* dataObject,
    LONG* start, LONG* end, TS_TEXTCHANGE* change) override;
  HRESULT STDMETHODCALLTYPE RequestSupportedAttrs(DWORD flags, ULONG count,
    const TS_ATTRID* attributes) override;
  HRESULT STDMETHODCALLTYPE RequestAttrsAtPosition(LONG position, ULONG count,
    const TS_ATTRID* attributes, DWORD flags) override;
  HRESULT STDMETHODCALLTYPE RequestAttrsTransitioningAtPosition(LONG position, ULONG count,
    const TS_ATTRID* attributes, DWORD flags) override;
  HRESULT STDMETHODCALLTYPE FindNextAttrTransition(LONG start, LONG halt, ULONG count,
    const TS_ATTRID* attributes, DWORD flags, LONG* next, BOOL* found, LONG* foundOffset) override;
  HRESULT STDMETHODCALLTYPE RetrieveRequestedAttrs(ULONG count, TS_ATTRVAL* attributes,
    ULONG* fetched) override;
  HRESULT STDMETHODCALLTYPE GetEndACP(LONG* end) override;
  HRESULT STDMETHODCALLTYPE GetActiveView(TsViewCookie* view) override;
  HRESULT STDMETHODCALLTYPE GetACPFromPoint(TsViewCookie view, const POINT* point, DWORD flags,
    LONG* position) override;
  HRESULT STDMETHODCALLTYPE GetTextExt(TsViewCookie view, LONG start, LONG end, RECT* rect,
    BOOL* clipped) override;
  HRESULT STDMETHODCALLTYPE GetScreenExt(TsViewCookie view, RECT* rect) override;
  HRESULT STDMETHODCALLTYPE GetWnd(TsViewCookie view, HWND* hwnd) override;

 private:
  HRESULT notifyTextChange(LONG start, LONG oldEnd, LONG newEnd);
  HRESULT notifySelectionChange();
  [[nodiscard]] LONG clampPosition(LONG position) const noexcept;
  [[nodiscard]] std::wstring compositionText(ITfCompositionView* composition) const;
  void replaceRange(LONG start, LONG end, std::wstring text);

  std::atomic<ULONG> mRefCount{ 1 };
  std::shared_ptr<TsfTextTarget> mTarget;
  HWND mHwnd = nullptr;
  ITextStoreACPSink* mSink = nullptr;
  DWORD mSinkMask = 0;
  std::wstring mText;
  TS_SELECTION_ACP mSelection{};
  bool mInLock = false;
  bool mComposing = false;
  std::function<void(std::wstring)> mCompositionCallback;
};

} // namespace coral::ui::win32detail

#endif // CORAL_UI_WIN32_TSFTEXTSTORE_H
