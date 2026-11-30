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

/**
 * @file SpellCheckWin32.cpp
 *
 * Windows Spell Checking API (ISpellCheckerFactory). COM failures map to "unsupported/no issues";
 * every COM pointer, BSTR and apartment is released by an RAII owner, including early returns.
 */

#include <ui/SpellCheck.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <spellcheck.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace coral::ui {

namespace {

/** Initialise COM for the lifetime of one call; RPC_E_CHANGED_MODE keeps the existing apartment. */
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

std::wstring utf16(const std::string_view utf8) {
  if (utf8.empty()) return {};
  const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
    nullptr, 0);
  if (size <= 0) return {};
  std::wstring result(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), size);
  return result;
}

std::size_t utf8Offset(const std::wstring& text, const ULONG utf16Index) {
  const int prefix = static_cast<int>(std::min<size_t>(utf16Index, text.size()));
  if (prefix <= 0) return 0;
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, text.data(), prefix, nullptr, 0, nullptr,
    nullptr);
  return bytes > 0 ? static_cast<std::size_t>(bytes) : 0;
}

std::string fromBstr(const BSTR value) {
  if (value == nullptr) return {};
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, value, static_cast<int>(SysStringLen(value)),
    nullptr, 0, nullptr, nullptr);
  if (bytes <= 0) return {};
  std::string result(static_cast<size_t>(bytes), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value, static_cast<int>(SysStringLen(value)), result.data(),
    bytes, nullptr, nullptr);
  return result;
}

/** A BSTR owner, because every ISpellingError/ISpellChecker out-parameter is caller-owned. */
class BstrOwner final {
 public:
  BstrOwner() = default;
  ~BstrOwner() {
    if (mValue != nullptr) SysFreeString(mValue);
  }
  BstrOwner(const BstrOwner&) = delete;
  BstrOwner& operator=(const BstrOwner&) = delete;

  [[nodiscard]] BSTR* address() noexcept { return &mValue; }
  [[nodiscard]] BSTR get() const noexcept { return mValue; }

 private:
  BSTR mValue = nullptr;
};

ComPtr<ISpellChecker> createChecker(const std::string_view language) {
  ComPtr<ISpellCheckerFactory> factory;
  if (FAILED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory))) || factory == nullptr) {
    return {};
  }
  const std::wstring languageWide = utf16(language);
  const wchar_t* tag = language.empty() ? nullptr : languageWide.c_str();
  ComPtr<ISpellChecker> checker;
  if (FAILED(factory->CreateSpellChecker(tag, &checker)) || checker == nullptr) {
    return {};
  }
  return checker;
}

} // namespace

std::vector<SpellIssue> spellCheck(const std::string_view text, const std::string_view language) {
  std::vector<SpellIssue> issues;
  if (text.empty()) return issues;
  ComApartment apartment;
  if (!apartment.usable()) return issues;
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return issues;
  const std::wstring wide = utf16(text);
  if (wide.empty()) return issues;
  ComPtr<IEnumSpellingError> errors;
  if (FAILED(checker->Check(wide.c_str(), &errors)) || errors == nullptr) return issues;
  for (;;) {
    ComPtr<ISpellingError> error;
    if (errors->Next(&error) != S_OK || error == nullptr) break;
    ULONG start = 0;
    ULONG length = 0;
    if (FAILED(error->get_StartIndex(&start)) || FAILED(error->get_Length(&length))) continue;
    const std::size_t begin = utf8Offset(wide, start);
    const std::size_t end = utf8Offset(wide, start + length);
    if (end > begin) issues.push_back({ begin, end });
  }
  return issues;
}

std::vector<std::string> spellSuggestions(const std::string_view word,
    const std::string_view language) {
  std::vector<std::string> suggestions;
  if (word.empty()) return suggestions;
  ComApartment apartment;
  if (!apartment.usable()) return suggestions;
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return suggestions;
  const std::wstring wide = utf16(word);
  if (wide.empty()) return suggestions;
  ComPtr<IEnumString> values;
  if (FAILED(checker->Suggest(wide.c_str(), &values)) || values == nullptr) return suggestions;
  for (;;) {
    LPOLESTR value = nullptr;
    ULONG fetched = 0;
    if (values->Next(1, &value, &fetched) != S_OK || fetched != 1 || value == nullptr) break;
    suggestions.push_back(fromBstr(value));
    CoTaskMemFree(value);
    if (suggestions.size() >= 8) break;
  }
  return suggestions;
}

std::string spellCorrection(const std::string_view word, const std::string_view language) {
  if (word.empty()) return {};
  ComApartment apartment;
  if (!apartment.usable()) return {};
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return {};
  const std::wstring wide = utf16(word);
  if (wide.empty()) return {};
  ComPtr<IEnumSpellingError> errors;
  if (FAILED(checker->Check(wide.c_str(), &errors)) || errors == nullptr) return {};
  ComPtr<ISpellingError> error;
  if (errors->Next(&error) != S_OK || error == nullptr) return {};
  CORRECTIVE_ACTION action = CORRECTIVE_ACTION_NONE;
  if (FAILED(error->get_CorrectiveAction(&action)) || action != CORRECTIVE_ACTION_REPLACE) return {};
  BstrOwner correction;
  if (FAILED(error->get_Replacement(correction.address()))) return {};
  return fromBstr(correction.get());
}

bool supportsSpellChecking() noexcept {
  ComApartment apartment;
  if (!apartment.usable()) return false;
  ComPtr<ISpellCheckerFactory> factory;
  return SUCCEEDED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
           IID_PPV_ARGS(&factory))) && factory != nullptr;
}

} // namespace coral::ui
