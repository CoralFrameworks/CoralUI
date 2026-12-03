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
 *
 * The API is a COM service backed by per-language packs. On an image where the factory is registered
 * but the requested language pack is incomplete, the service can raise an access violation inside
 * `Check`/`Next` instead of returning an error. Spelling is an optional service, so the calls that
 * cross into it are isolated behind SEH and degrade to "no issues" rather than terminating the
 * process.
 */

#include <coral/ui/SpellCheck.h>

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

// The service boundary. Each helper has only POD locals because a function that needs C++
// unwinding cannot use `__try`; the owning ComPtr/BSTR objects stay in their callers.

bool createFactoryRaw(ISpellCheckerFactory** factory) {
  if (factory == nullptr) return false;
  __try {
    return SUCCEEDED(CoCreateInstance(__uuidof(SpellCheckerFactory), nullptr, CLSCTX_INPROC_SERVER,
             __uuidof(ISpellCheckerFactory), reinterpret_cast<void**>(factory))) &&
      *factory != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *factory = nullptr;
    return false;
  }
}

bool isLanguageSupported(ISpellCheckerFactory* factory, const wchar_t* tag) {
  if (factory == nullptr || tag == nullptr) return false;
  __try {
    BOOL supported = FALSE;
    return SUCCEEDED(factory->IsSupported(tag, &supported)) && supported;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }}

bool createCheckerRaw(ISpellCheckerFactory* factory, const wchar_t* tag,
    ISpellChecker** checker) {
  if (factory == nullptr) return false;
  __try {
    return SUCCEEDED(factory->CreateSpellChecker(tag, checker)) && *checker != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *checker = nullptr;
    return false;
  }
}

bool checkText(ISpellChecker* checker, const wchar_t* text, IEnumSpellingError** errors) {
  if (checker == nullptr || text == nullptr || errors == nullptr) return false;
  __try {
    return SUCCEEDED(checker->Check(text, errors)) && *errors != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *errors = nullptr;
    return false;
  }
}

bool nextError(IEnumSpellingError* errors, ISpellingError** error) {
  if (errors == nullptr || error == nullptr) return false;
  __try {
    return errors->Next(error) == S_OK && *error != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *error = nullptr;
    return false;
  }
}

bool errorRange(ISpellingError* error, ULONG* start, ULONG* length) {
  if (error == nullptr || start == nullptr || length == nullptr) return false;
  __try {
    return SUCCEEDED(error->get_StartIndex(start)) && SUCCEEDED(error->get_Length(length));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *start = 0;
    *length = 0;
    return false;
  }
}

bool nextSuggestion(IEnumString* values, LPOLESTR* value, ULONG* fetched) {
  if (values == nullptr || value == nullptr || fetched == nullptr) return false;
  __try {
    return values->Next(1, value, fetched) == S_OK && *fetched == 1 && *value != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *value = nullptr;
    *fetched = 0;
    return false;
  }
}

bool suggestRaw(ISpellChecker* checker, const wchar_t* word, IEnumString** values) {
  if (checker == nullptr || word == nullptr || values == nullptr) return false;
  __try {
    return SUCCEEDED(checker->Suggest(word, values)) && *values != nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *values = nullptr;
    return false;
  }
}

bool correctionFor(ISpellingError* error, BSTR* replacement) {
  if (error == nullptr || replacement == nullptr) return false;
  __try {
    CORRECTIVE_ACTION action = CORRECTIVE_ACTION_NONE;
    return SUCCEEDED(error->get_CorrectiveAction(&action)) &&
      action == CORRECTIVE_ACTION_REPLACE &&
      SUCCEEDED(error->get_Replacement(replacement));
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    *replacement = nullptr;
    return false;
  }
}

ComPtr<ISpellChecker> createChecker(const std::string_view language) {
  ComPtr<ISpellCheckerFactory> factory;
  if (!createFactoryRaw(factory.GetAddressOf())) return {};
  const std::wstring languageWide = utf16(language);
  const wchar_t* tag = language.empty() ? nullptr : languageWide.c_str();
  // Ask the factory first: creating a checker for a language whose pack is not installed is what
  // reaches the broken state this file guards against.
  if (tag != nullptr && !isLanguageSupported(factory.Get(), tag)) return {};
  ComPtr<ISpellChecker> checker;
  if (!createCheckerRaw(factory.Get(), tag, checker.GetAddressOf())) return {};
  return checker;
}

} // namespace

namespace {

void spellCheckImpl(std::vector<SpellIssue>* out, const std::string_view text,
    const std::string_view language) {
  out->clear();
  if (text.empty()) return;
  ComApartment apartment;
  if (!apartment.usable()) return;
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return;
  const std::wstring wide = utf16(text);
  if (wide.empty()) return;
  ComPtr<IEnumSpellingError> errors;
  if (!checkText(checker.Get(), wide.c_str(), errors.GetAddressOf())) return;
  for (;;) {
    ComPtr<ISpellingError> error;
    if (!nextError(errors.Get(), error.GetAddressOf())) break;
    ULONG start = 0;
    ULONG length = 0;
    if (!errorRange(error.Get(), &start, &length)) continue;
    const std::size_t begin = utf8Offset(wide, start);
    const std::size_t end = utf8Offset(wide, start + length);
    if (end > begin) out->push_back({ begin, end });
  }
}

void spellSuggestionsImpl(std::vector<std::string>* out, const std::string_view word,
    const std::string_view language) {
  out->clear();
  if (word.empty()) return;
  ComApartment apartment;
  if (!apartment.usable()) return;
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return;
  const std::wstring wide = utf16(word);
  if (wide.empty()) return;
  ComPtr<IEnumString> values;
  if (!suggestRaw(checker.Get(), wide.c_str(), values.GetAddressOf())) return;
  for (;;) {
    LPOLESTR value = nullptr;
    ULONG fetched = 0;
    if (!nextSuggestion(values.Get(), &value, &fetched)) break;
    out->push_back(fromBstr(value));
    CoTaskMemFree(value);
    if (out->size() >= 8) break;
  }
}

void spellCorrectionImpl(std::string* out, const std::string_view word,
    const std::string_view language) {
  out->clear();
  if (word.empty()) return;
  ComApartment apartment;
  if (!apartment.usable()) return;
  const ComPtr<ISpellChecker> checker = createChecker(language);
  if (checker == nullptr) return;
  const std::wstring wide = utf16(word);
  if (wide.empty()) return;
  ComPtr<IEnumSpellingError> errors;
  if (!checkText(checker.Get(), wide.c_str(), errors.GetAddressOf())) return;
  ComPtr<ISpellingError> error;
  if (!nextError(errors.Get(), error.GetAddressOf())) return;
  BstrOwner correction;
  if (!correctionFor(error.Get(), correction.address())) return;
  *out = fromBstr(correction.get());
}

// The public entry points add a last-resort SEH boundary around the whole call. The spell-checking
// service can AV after a partially successful COM call, including while the COM objects are being
// released; guarding only the individual API call would then crash in a destructor outside that
// guard. SEH does not run the C++ destructors of the nested call, so a COM object that may be
// corrupt is leaked instead of being released through a broken vtable.

void spellCheckSafe(std::vector<SpellIssue>* out, const std::string_view text,
    const std::string_view language) {
  __try {
    spellCheckImpl(out, text, language);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void spellSuggestionsSafe(std::vector<std::string>* out, const std::string_view word,
    const std::string_view language) {
  __try {
    spellSuggestionsImpl(out, word, language);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

void spellCorrectionSafe(std::string* out, const std::string_view word,
    const std::string_view language) {
  __try {
    spellCorrectionImpl(out, word, language);
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
}

bool supportsSpellCheckingImpl() noexcept {
  ComApartment apartment;
  if (!apartment.usable()) return false;
  ComPtr<ISpellCheckerFactory> factory;
  return createFactoryRaw(factory.GetAddressOf());
}

bool supportsSpellCheckingSafe() noexcept {
  __try {
    return supportsSpellCheckingImpl();
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

} // namespace

std::vector<SpellIssue> spellCheck(const std::string_view text, const std::string_view language) {
  std::vector<SpellIssue> issues;
  spellCheckSafe(&issues, text, language);
  return issues;
}

std::vector<std::string> spellSuggestions(const std::string_view word,
    const std::string_view language) {
  std::vector<std::string> suggestions;
  spellSuggestionsSafe(&suggestions, word, language);
  return suggestions;
}

std::string spellCorrection(const std::string_view word, const std::string_view language) {
  std::string correction;
  spellCorrectionSafe(&correction, word, language);
  return correction;
}

bool supportsSpellChecking() noexcept {
  return supportsSpellCheckingSafe();
}

} // namespace coral::ui
