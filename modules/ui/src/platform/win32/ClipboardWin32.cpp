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

#include "../../ClipboardPlatform.h"

#include <ui/Clipboard.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coral::ui::detail {

namespace {

/** Closes the Win32 clipboard in every return path. */
class ClipboardOpenScope final {
public:
  ClipboardOpenScope() : mOpen(OpenClipboard(nullptr) != FALSE) {
  }

  ~ClipboardOpenScope() {
    if (mOpen) {
      CloseClipboard();
    }
  }

  ClipboardOpenScope(const ClipboardOpenScope&) = delete;
  ClipboardOpenScope& operator=(const ClipboardOpenScope&) = delete;

  [[nodiscard]] bool isOpen() const noexcept {
    return mOpen;
  }

private:
  bool mOpen;
};

/** Locks an HGLOBAL and unlocks it on destruction. */
class GlobalLockScope final {
public:
  explicit GlobalLockScope(const HGLOBAL handle) : mHandle(handle) {
    if (mHandle != nullptr) {
      mData = GlobalLock(mHandle);
    }
  }

  ~GlobalLockScope() {
    if (mData != nullptr) {
      GlobalUnlock(mHandle);
    }
  }

  GlobalLockScope(const GlobalLockScope&) = delete;
  GlobalLockScope& operator=(const GlobalLockScope&) = delete;

  [[nodiscard]] bool valid() const noexcept {
    return mData != nullptr;
  }

  template<class T>
  [[nodiscard]] T* as() const noexcept {
    return static_cast<T*>(mData);
  }

private:
  HGLOBAL mHandle = nullptr;
  void* mData = nullptr;
};

/** Frees an HGLOBAL unless ownership was transferred to the clipboard. */
class GlobalFreeScope final {
public:
  explicit GlobalFreeScope(const HGLOBAL handle) : mHandle(handle) {
  }

  ~GlobalFreeScope() {
    if (mHandle != nullptr) {
      GlobalFree(mHandle);
    }
  }

  GlobalFreeScope(const GlobalFreeScope&) = delete;
  GlobalFreeScope& operator=(const GlobalFreeScope&) = delete;

  [[nodiscard]] HGLOBAL release() noexcept {
    const HGLOBAL handle = mHandle;
    mHandle = nullptr;
    return handle;
  }

private:
  HGLOBAL mHandle;
};

std::string utf16ToUtf8(const wchar_t* text, const size_t length) {
  if (text == nullptr || length == 0) {
    return {};
  }
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0,
    nullptr, nullptr);
  if (bytes <= 0) {
    return {};
  }
  std::string result(static_cast<size_t>(bytes), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), result.data(), bytes, nullptr,
    nullptr);
  return result;
}

std::wstring utf8ToUtf16(const std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int characters = MultiByteToWideChar(CP_UTF8, 0, text.data(),
    static_cast<int>(text.size()), nullptr, 0);
  if (characters <= 0) {
    return {};
  }
  std::wstring result(static_cast<size_t>(characters), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
    characters);
  return result;
}

/** The CF_HDROP header (same layout as shellapi's DROPFILES, which is not always visible). */
struct DropFilesHeader {
  DWORD pFiles;
  POINT pt;
  BOOL fNC;
  BOOL fWide;
};

/** Delayed-render IDataObject for CFSTR_FILEDESCRIPTORW / CFSTR_FILECONTENTS. */
class VirtualFileDataObject final : public IDataObject {
 public:
  struct File {
    std::string name;
    std::string contents;
  };

  explicit VirtualFileDataObject(std::vector<File> files) : mFiles(std::move(files)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (out == nullptr) return E_INVALIDARG;
    *out = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDataObject)) {
      *out = static_cast<IDataObject*>(this);
      AddRef();
      return S_OK;
    }
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++mRefCount; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG count = --mRefCount;
    if (count == 0) delete this;
    return count;
  }

  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
    if (format == nullptr || medium == nullptr) return E_INVALIDARG;
    std::memset(medium, 0, sizeof(*medium));
    if (format->cfFormat == descriptorFormat() && (format->tymed & TYMED_HGLOBAL) != 0) {
      return descriptor(*medium);
    }
    if (format->cfFormat == contentsFormat() && (format->tymed & TYMED_ISTREAM) != 0 &&
        format->lindex >= 0 && static_cast<size_t>(format->lindex) < mFiles.size()) {
      const File& file = mFiles[static_cast<size_t>(format->lindex)];
      IStream* stream = SHCreateMemStream(reinterpret_cast<const BYTE*>(file.contents.data()),
        static_cast<UINT>(file.contents.size()));
      if (stream == nullptr) return E_OUTOFMEMORY;
      medium->tymed = TYMED_ISTREAM;
      medium->pstm = stream;
      return S_OK;
    }
    return DV_E_FORMATETC;
  }

  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
    if (format == nullptr) return E_INVALIDARG;
    if (format->cfFormat == descriptorFormat()) return (format->tymed & TYMED_HGLOBAL) ? S_OK : DV_E_TYMED;
    if (format->cfFormat == contentsFormat()) {
      if ((format->tymed & TYMED_ISTREAM) == 0) return DV_E_TYMED;
      if (format->lindex < 0 || static_cast<size_t>(format->lindex) >= mFiles.size()) {
        return DV_E_LINDEX;
      }
      return S_OK;
    }
    return DV_E_FORMATETC;
  }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    if (out != nullptr) *out = FORMATETC{};
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** out) override {
    if (direction != DATADIR_GET || out == nullptr) return E_NOTIMPL;
    FORMATETC formats[2]{};
    formats[0].cfFormat = descriptorFormat();
    formats[0].dwAspect = DVASPECT_CONTENT;
    formats[0].lindex = -1;
    formats[0].tymed = TYMED_HGLOBAL;
    formats[1].cfFormat = contentsFormat();
    formats[1].dwAspect = DVASPECT_CONTENT;
    formats[1].lindex = -1;
    formats[1].tymed = TYMED_ISTREAM;
    return SHCreateStdEnumFmtEtc(2, formats, out);
  }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }

 private:
  static UINT descriptorFormat() {
    static const UINT format = RegisterClipboardFormatW(L"FileGroupDescriptorW");
    return format;
  }
  static UINT contentsFormat() {
    static const UINT format = RegisterClipboardFormatW(L"FileContents");
    return format;
  }

  HRESULT descriptor(STGMEDIUM& medium) const {
    if (mFiles.empty()) return E_FAIL;
    const size_t count = mFiles.size();
    const size_t bytes = sizeof(FILEGROUPDESCRIPTORW) +
      (count - 1) * sizeof(FILEDESCRIPTORW);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (memory == nullptr) return E_OUTOFMEMORY;
    void* locked = GlobalLock(memory);
    if (locked == nullptr) {
      GlobalFree(memory);
      return E_OUTOFMEMORY;
    }
    auto* group = static_cast<FILEGROUPDESCRIPTORW*>(locked);
    group->cItems = static_cast<UINT>(count);
    for (size_t index = 0; index < count; ++index) {
      FILEDESCRIPTORW& entry = group->fgd[index];
      entry.dwFlags = FD_ATTRIBUTES | FD_FILESIZE;
      entry.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
      entry.nFileSizeHigh = static_cast<DWORD>(mFiles[index].contents.size() >> 32);
      entry.nFileSizeLow = static_cast<DWORD>(mFiles[index].contents.size() & 0xFFFFFFFFu);
      const std::wstring name = utf8ToUtf16(mFiles[index].name);
      const size_t length = std::min<size_t>(name.size(), std::size(entry.cFileName) - 1);
      std::copy_n(name.data(), length, entry.cFileName);
      entry.cFileName[length] = L'\0';
    }
    GlobalUnlock(memory);
    medium.tymed = TYMED_HGLOBAL;
    medium.hGlobal = memory;
    return S_OK;
  }

  std::atomic<ULONG> mRefCount{ 1 };
  std::vector<File> mFiles;
};
class Win32Clipboard final : public Clipboard {
public:
  bool setVirtualFiles(std::vector<VirtualFile> files) override {
    std::vector<VirtualFileDataObject::File> entries;
    for (VirtualFile& file: files) {
      if (file.name.empty()) continue;
      entries.push_back({ std::move(file.name), std::move(file.contents) });
    }
    if (entries.empty()) return false;
    auto* data = new VirtualFileDataObject(std::move(entries));
    const HRESULT result = OleSetClipboard(data);
    data->Release();
    return SUCCEEDED(result);
  }
  [[nodiscard]] std::string get(const std::string& mime) const override {
    if (mime == "text/plain") return readText();
    if (mime == "text/uri-list") return readFiles();
    if (mime == "text/html") return readHtml();
    if (mime == "image/png") return readPng();
    if (mime == "text/rtf") return readRaw(rtfFormat());
    if (mime.find("/") != std::string::npos) return readRaw(customFormat(mime));
    return {};
  }

  bool setFormats(const std::vector<Format>& formats) override {
    if (formats.empty()) return false;
    OleSetClipboard(nullptr);
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return false;
    for (const Format& format: formats) {
      bool written = false;
      if (format.mime == "text/plain") {
        written = writeTextLocked(format.data);
      } else if (format.mime == "text/html") {
        written = writeHtmlLocked(format.data);
      } else if (format.mime == "image/png") {
        written = writePngLocked(format.data);
      } else if (format.mime == "text/rtf") {
        written = writeRawLocked(rtfFormat(), format.data);
      } else if (format.mime.find("/") != std::string::npos) {
        written = writeRawLocked(customFormat(format.mime), format.data);
      } else if (format.mime == "text/uri-list") {
        std::vector<std::string> paths;
        size_t offset = 0;
        while (offset < format.data.size()) {
          size_t end = format.data.find('\n', offset);
          if (end == std::string::npos) end = format.data.size();
          std::string line = format.data.substr(offset, end - offset);
          offset = end + 1;
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (!line.empty() && line.front() != '#') paths.push_back(std::move(line));
        }
        written = writeFilesLocked(paths);
      }
      if (!written) return false;
    }
    notifyChanged();
    return true;
  }
  bool set(const std::string& mime, std::string data) override {
    OleSetClipboard(nullptr);
    if (mime == "text/plain") {
      writeText(std::move(data));
      notifyChanged();
      return true;
    }
    if (mime == "text/uri-list") {
      std::vector<std::string> paths;
      size_t offset = 0;
      while (offset < data.size()) {
        size_t end = data.find('\n', offset);
        if (end == std::string::npos) end = data.size();
        std::string line = data.substr(offset, end - offset);
        offset = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty() && line.front() != '#') paths.push_back(std::move(line));
      }
      writeFiles(paths);
      notifyChanged();
      return true;
    }
    if (mime == "text/html") {
      writeHtml(std::move(data));
      notifyChanged();
      return true;
    }
    if (mime == "image/png") {
      writePng(std::move(data));
      notifyChanged();
      return true;
    }
    if (mime == "text/rtf") {
      writeRaw(rtfFormat(), std::move(data));
      notifyChanged();
      return true;
    }
    if (mime.find("/") != std::string::npos) {
      writeRaw(customFormat(mime), std::move(data));
      notifyChanged();
      return true;
    }
    return false;
  }

  [[nodiscard]] std::vector<std::string> formats() const override {
    std::vector<std::string> result;
    if (IsClipboardFormatAvailable(CF_UNICODETEXT) != FALSE) result.emplace_back("text/plain");
    if (IsClipboardFormatAvailable(CF_HDROP) != FALSE) result.emplace_back("text/uri-list");
    if (IsClipboardFormatAvailable(htmlFormat()) != FALSE) result.emplace_back("text/html");
    if (IsClipboardFormatAvailable(pngFormat()) != FALSE) result.emplace_back("image/png");
    if (IsClipboardFormatAvailable(rtfFormat()) != FALSE) result.emplace_back("text/rtf");
    ClipboardOpenScope clip;
    if (clip.isOpen()) {
      UINT format = 0;
      while ((format = EnumClipboardFormats(format)) != 0) {
        if (format < 0xC000) continue;
        wchar_t name[256]{};
        const int length = GetClipboardFormatNameW(format, name, static_cast<int>(std::size(name)));
        if (length <= 0) continue;
        std::string mime = utf16ToUtf8(name, static_cast<size_t>(length));
        if (mime.find("/") != std::string::npos &&
            std::find(result.begin(), result.end(), mime) == result.end()) {
          result.push_back(std::move(mime));
        }
      }
    }
    return result;
  }

private:
  static UINT rtfFormat() {
    static const UINT format = RegisterClipboardFormatW(L"Rich Text Format");
    return format;
  }

  static UINT customFormat(const std::string_view mime) {
    const std::wstring wide = utf8ToUtf16(mime);
    return wide.empty() ? 0 : RegisterClipboardFormatW(wide.c_str());
  }

  [[nodiscard]] static std::string readRaw(const UINT format) {
    if (format == 0) return {};
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen()) return {};
    const HANDLE data = GetClipboardData(format);
    if (data == nullptr) return {};
    GlobalLockScope lock(static_cast<HGLOBAL>(data));
    if (!lock.valid()) return {};
    const auto* bytes = lock.as<char>();
    const SIZE_T size = GlobalSize(static_cast<HGLOBAL>(data));
    if (bytes == nullptr || size == 0) return {};
    return std::string(bytes, size);
  }

  static bool writeRawLocked(const UINT format, const std::string& data) {
    if (format == 0 || data.empty()) return false;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, data.size());
    if (memory == nullptr) return false;
    GlobalFreeScope freeScope(memory);
    {
      GlobalLockScope lock(memory);
      if (!lock.valid()) return false;
      std::memcpy(lock.as<char>(), data.data(), data.size());
    }
    if (SetClipboardData(format, memory) == nullptr) return false;
    freeScope.release();
    return true;
  }

  static void writeRaw(const UINT format, std::string data) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writeRawLocked(format, data);
  }

  static uint32_t readU32(const char* bytes) {
    uint32_t value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
  }

  static uint32_t dibPaletteBytes(const std::string& dib) {
    if (dib.size() < 40) return 0;
    const uint32_t header = readU32(dib.data());
    if (header < 40) return 0;
    const uint32_t bitCount = readU32(dib.data() + 14);
    uint32_t colors = readU32(dib.data() + 32);
    if (colors == 0 && bitCount <= 8) colors = 1u << bitCount;
    return colors * 4;
  }

  [[nodiscard]] static std::string readBitmap() {
    std::string dib = readRaw(CF_DIBV5);
    UINT format = CF_DIBV5;
    if (dib.empty()) {
      dib = readRaw(CF_DIB);
      format = CF_DIB;
    }
    (void)format;
    if (dib.size() < 40) return {};
    const uint32_t header = readU32(dib.data());
    if (header < 40 || header > dib.size()) return {};
    uint32_t palette = dibPaletteBytes(dib);
    if (palette > dib.size() - header) palette = static_cast<uint32_t>(dib.size() - header);
    const uint32_t offset = 14u + header + palette;
    if (offset > 14u + dib.size()) return {};
    BITMAPFILEHEADER file{};
    file.bfType = 0x4D42;
    file.bfSize = static_cast<DWORD>(14u + dib.size());
    file.bfOffBits = offset;
    std::string bmp(sizeof(BITMAPFILEHEADER), '\0');
    std::memcpy(bmp.data(), &file, sizeof(file));
    bmp += dib;
    return bmp;
  }

  static bool writeBitmapLocked(const std::string& bmp) {
    if (bmp.size() < sizeof(BITMAPFILEHEADER) + 40) return false;
    BITMAPFILEHEADER file{};
    std::memcpy(&file, bmp.data(), sizeof(file));
    if (file.bfType != 0x4D42 || file.bfOffBits < 14) return false;
    std::string dib = bmp.substr(14);
    if (dib.size() < 40) return false;
    const uint32_t header = readU32(dib.data());
    UINT format = header >= 124 ? CF_DIBV5 : CF_DIB;
    return writeRawLocked(format, dib);
  }

  static void writeBitmap(std::string bmp) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writeBitmapLocked(bmp);
  }

  static UINT htmlFormat() {
    static const UINT format = RegisterClipboardFormatW(L"HTML Format");
    return format;
  }

  [[nodiscard]] static std::string readText() {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen()) {
      return {};
    }
    const HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data == nullptr) {
      return {};
    }
    GlobalLockScope lock(static_cast<HGLOBAL>(data));
    if (!lock.valid()) {
      return {};
    }
    const wchar_t* text = lock.as<wchar_t>();
    return utf16ToUtf8(text, std::wcslen(text));
  }

  /** The registered "PNG" format; browsers and editors use it for a lossless image clip. */
  [[nodiscard]] static UINT pngFormat() {
    static const UINT format = ::RegisterClipboardFormatW(L"PNG");
    return format;
  }

  [[nodiscard]] static std::string readPng() {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen()) return {};
    const HANDLE data = GetClipboardData(pngFormat());
    if (data == nullptr) return {};
    GlobalLockScope lock(static_cast<HGLOBAL>(data));
    if (!lock.valid()) return {};
    const auto* bytes = lock.as<char>();
    const SIZE_T size = GlobalSize(static_cast<HGLOBAL>(data));
    if (bytes == nullptr || size == 0) return {};
    // PNG is binary and may legitimately contain NUL bytes, so the whole block is the payload.
    return std::string(bytes, size);
  }

  static bool writePngLocked(std::string png) {
    if (png.empty()) return false;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, png.size());
    if (memory == nullptr) return false;
    GlobalFreeScope freeScope(memory);
    {
      GlobalLockScope lock(memory);
      if (!lock.valid()) return false;
      std::memcpy(lock.as<char>(), png.data(), png.size());
    }
    if (SetClipboardData(pngFormat(), memory) == nullptr) return false;
    freeScope.release();
    return true;
  }

  static void writePng(std::string png) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writePngLocked(std::move(png));
  }
  [[nodiscard]] static std::string readHtml() {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen()) {
      return {};
    }
    const HANDLE data = GetClipboardData(htmlFormat());
    if (data == nullptr) {
      return {};
    }
    GlobalLockScope lock(static_cast<HGLOBAL>(data));
    if (!lock.valid()) {
      return {};
    }
    // CF_HTML is a byte stream (a header plus the fragment); it is already UTF-8 in practice.
    const auto* bytes = lock.as<char>();
    const SIZE_T size = GlobalSize(static_cast<HGLOBAL>(data));
    if (bytes == nullptr || size == 0) return {};
    size_t length = 0;
    while (length < size && bytes[length] != '\0') ++length;
    return std::string(bytes, length);
  }

  [[nodiscard]] static std::string readFiles() {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen()) {
      return {};
    }
    const HANDLE data = GetClipboardData(CF_HDROP);
    if (data == nullptr) {
      return {};
    }
    const auto drop = static_cast<HDROP>(data);
    const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
    std::string list;
    for (UINT index = 0; index < count; ++index) {
      const UINT length = DragQueryFileW(drop, index, nullptr, 0);
      if (length == 0) continue;
      std::wstring path(static_cast<size_t>(length) + 1, L'\0');
      if (DragQueryFileW(drop, index, path.data(), length + 1) == 0) continue;
      path.resize(length);
      if (!list.empty()) list += "\r\n";
      list += utf16ToUtf8(path.c_str(), path.size());
    }
    return list;
  }

  static bool writeFilesLocked(const std::vector<std::string>& paths) {
    std::wstring block;
    for (const std::string& path: paths) {
      const std::wstring wide = utf8ToUtf16(path);
      if (wide.empty()) continue;
      block += wide;
      block.push_back(L'\0');
    }
    if (block.empty()) return false;
    block.push_back(L'\0');
    const size_t bytes = sizeof(DropFilesHeader) + block.size() * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr) return false;
    GlobalFreeScope freeScope(memory);
    {
      GlobalLockScope lock(memory);
      if (!lock.valid()) return false;
      auto* drop = lock.as<DropFilesHeader>();
      drop->pFiles = static_cast<DWORD>(sizeof(DropFilesHeader));
      drop->fWide = TRUE;
      std::memcpy(reinterpret_cast<char*>(drop) + sizeof(DropFilesHeader), block.data(),
        block.size() * sizeof(wchar_t));
    }
    if (SetClipboardData(CF_HDROP, memory) == nullptr) return false;
    freeScope.release();
    return true;
  }

  static void writeFiles(const std::vector<std::string>& paths) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writeFilesLocked(paths);
  }

  static bool writeHtmlLocked(std::string html) {
    const size_t bytes = html.size() + 1;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr) return false;
    GlobalFreeScope freeScope(memory);
    {
      GlobalLockScope lock(memory);
      if (!lock.valid()) return false;
      std::memcpy(lock.as<char>(), html.c_str(), bytes);
    }
    if (SetClipboardData(htmlFormat(), memory) == nullptr) return false;
    freeScope.release();
    return true;
  }

  static void writeHtml(std::string html) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writeHtmlLocked(std::move(html));
  }

  static bool writeTextLocked(std::string text) {
    const std::wstring wide = utf8ToUtf16(text);
    const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory == nullptr) return false;
    GlobalFreeScope freeScope(memory);
    {
      GlobalLockScope lock(memory);
      if (!lock.valid()) return false;
      std::memcpy(lock.as<wchar_t>(), wide.c_str(), bytes);
    }
    // On success the clipboard owns the handle; on failure the scope frees it.
    if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) return false;
    freeScope.release();
    return true;
  }

  static void writeText(std::string text) {
    ClipboardOpenScope clipboard;
    if (!clipboard.isOpen() || EmptyClipboard() == FALSE) return;
    (void)writeTextLocked(std::move(text));
  }
};

} // namespace anonymous

std::shared_ptr<Clipboard> createPlatformClipboard() {
  return std::make_shared<Win32Clipboard>();
}

uint64_t platformClipboardChangeCount() {
  // GetClipboardSequenceNumber is cheap (a per-thread cached counter) and needs no open handle. It
  // counts writes from any process, so it is the pull-side twin of WM_CLIPBOARDUPDATE.
  return static_cast<uint64_t>(::GetClipboardSequenceNumber());
}

} // namespace coral::ui::detail
