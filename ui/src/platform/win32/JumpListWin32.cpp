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

#include <coral/ui/platform/win32/JumpList.h>

#include "Win32Handles.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <wrl/client.h>

#include <cstring>
#include <string>

using Microsoft::WRL::ComPtr;

namespace coral::ui {

namespace {

std::wstring utf16(const std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
    static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
  return result;
}

/** COM apartment for the duration of one shell call; an existing apartment is reused. */
class ComApartment final {
 public:
  ComApartment() {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    mUninitialize = SUCCEEDED(result);
    mUsable = SUCCEEDED(result) || result == RPC_E_CHANGED_MODE;
  }
  ~ComApartment() {
    if (mUninitialize) CoUninitialize();
  }
  ComApartment(const ComApartment&) = delete;
  ComApartment& operator=(const ComApartment&) = delete;

  [[nodiscard]] bool usable() const noexcept { return mUsable; }

 private:
  bool mUsable = false;
  bool mUninitialize = false;
};

} // namespace

bool setAppUserModelId(const std::string_view id) {
  if (id.empty()) return false;
  const std::wstring wide = utf16(id);
  return wide.empty() ? false : SetCurrentProcessExplicitAppUserModelID(wide.c_str()) == S_OK;
}

bool registerAppUserModelShortcut(const std::string_view id, const std::string_view displayName,
    const std::string_view executable, const std::string_view arguments) {
  if (id.empty()) return false;
  ComApartment apartment;
  if (!apartment.usable()) return false;

  std::wstring target = utf16(executable);
  if (target.empty()) {
    wchar_t module[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, module, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return false;
    target.assign(module, length);
  }
  std::wstring name = displayName.empty() ? utf16(id) : utf16(displayName);
  if (name.empty()) name = L"Coral UI";
  for (wchar_t& character: name) {
    if (character == L'<' || character == L'>' || character == L':' || character == L'"' ||
        character == L'/' || character == L'\\' || character == L'|' || character == L'?' ||
        character == L'*') {
      character = L'_';
    }
  }

  PWSTR programs = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs)) ||
      programs == nullptr) {
    return false;
  }
  win32detail::UniqueComMemory programsMemory(programs);
  std::wstring shortcutPath(programsMemory.get() != nullptr
    ? static_cast<const wchar_t*>(programsMemory.get()) : L"");
  if (shortcutPath.empty()) return false;
  shortcutPath += L"\\" + name + L".lnk";

  ComPtr<IShellLinkW> link;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&link))) || link == nullptr) {
    return false;
  }
  link->SetPath(target.c_str());
  link->SetIconLocation(target.c_str(), 0);
  link->SetDescription(name.c_str());
  const std::wstring wideArguments = utf16(arguments);
  if (!wideArguments.empty()) link->SetArguments(wideArguments.c_str());

  ComPtr<IPropertyStore> properties;
  if (FAILED(link.As(&properties)) || properties == nullptr) return false;
  PROPVARIANT value{};
  value.vt = VT_LPWSTR;
  const std::wstring appId = utf16(id);
  const size_t bytes = (appId.size() + 1) * sizeof(wchar_t);
  win32detail::UniqueComMemory appIdMemory(CoTaskMemAlloc(bytes));
  if (!appIdMemory) return false;
  std::memcpy(appIdMemory.get(), appId.c_str(), bytes);
  // `PropVariantClear` releases the string, so the wrapper hands it over here.
  value.pwszVal = static_cast<LPWSTR>(appIdMemory.release());
  const HRESULT set = properties->SetValue(PKEY_AppUserModel_ID, value);
  PropVariantClear(&value);
  if (FAILED(set) || FAILED(properties->Commit())) return false;

  ComPtr<IPersistFile> file;
  if (FAILED(link.As(&file)) || file == nullptr) return false;
  return SUCCEEDED(file->Save(shortcutPath.c_str(), TRUE));
}
bool setJumpListTasks(std::vector<JumpListTask> tasks) {
  ComApartment apartment;
  if (!apartment.usable()) return false;
  ComPtr<ICustomDestinationList> list;
  if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&list))) || list == nullptr) {
    return false;
  }
  ComPtr<IObjectCollection> collection;
  if (FAILED(CoCreateInstance(CLSID_EnumerableObjectCollection, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&collection))) || collection == nullptr) {
    return false;
  }
  for (const JumpListTask& task: tasks) {
    if (task.path.empty()) continue;
    ComPtr<IShellLinkW> link;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
          IID_PPV_ARGS(&link))) || link == nullptr) {
      return false;
    }
    const std::wstring path = utf16(task.path);
    const std::wstring arguments = utf16(task.arguments);
    const std::wstring icon = utf16(task.iconPath);
    const std::wstring title = utf16(task.title);
    link->SetPath(path.c_str());
    if (!arguments.empty()) link->SetArguments(arguments.c_str());
    if (!title.empty()) link->SetDescription(title.c_str());
    if (!icon.empty()) link->SetIconLocation(icon.c_str(), 0);

    ComPtr<IPropertyStore> properties;
    if (FAILED(link.As(&properties)) || properties == nullptr) return false;
    PROPVARIANT value{};
    value.vt = VT_LPWSTR;
    const size_t bytes = (title.size() + 1) * sizeof(wchar_t);
    win32detail::UniqueComMemory titleMemory(CoTaskMemAlloc(bytes));
    if (!titleMemory) return false;
    std::memcpy(titleMemory.get(), title.c_str(), bytes);
    value.pwszVal = static_cast<LPWSTR>(titleMemory.release());
    const HRESULT set = properties->SetValue(PKEY_Title, value);
    PropVariantClear(&value);
    if (FAILED(set) || FAILED(properties->Commit())) return false;

    PIDLIST_ABSOLUTE idlist = nullptr;
    if (FAILED(link->GetIDList(&idlist)) || idlist == nullptr) return false;
    win32detail::UniqueComMemory idlistMemory(idlist);
    ComPtr<IShellItem> item;
    const HRESULT created = SHCreateItemFromIDList(
      static_cast<PCIDLIST_ABSOLUTE>(idlistMemory.get()), IID_PPV_ARGS(&item));
    if (FAILED(created) || item == nullptr || FAILED(collection->AddObject(item.Get()))) {
      return false;
    }
  }

  UINT maxSlots = 0;
  ComPtr<IObjectArray> removed;
  if (FAILED(list->BeginList(&maxSlots, IID_PPV_ARGS(&removed)))) return false;
  if (tasks.empty()) {
    // BeginList/CommitList with no custom destinations removes the old task category while the
    // shell-owned recent-document list stays intact.
  } else if (FAILED(list->AddUserTasks(collection.Get()))) {
    return false;
  }
  return SUCCEEDED(list->CommitList());
}
bool addJumpListRecentDocument(const std::string_view path) {
  if (path.empty()) return false;
  const std::wstring wide = utf16(path);
  if (wide.empty()) return false;
  SHAddToRecentDocs(SHARD_PATHW, wide.c_str());
  return true;
}

bool clearJumpList() {
  ComApartment apartment;
  if (!apartment.usable()) return false;
  ComPtr<ICustomDestinationList> list;
  if (FAILED(CoCreateInstance(CLSID_DestinationList, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&list))) || list == nullptr) {
    return false;
  }
  return SUCCEEDED(list->DeleteList(nullptr));
}

} // namespace coral::ui
