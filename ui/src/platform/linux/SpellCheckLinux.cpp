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

#include <coral/ui/SpellCheck.h>

#include "LinuxHandles.h"

#include <dlfcn.h>
#include <sys/types.h>

#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace coral::ui {

namespace {

/**
 * The Enchant C API, declared locally.
 *
 * Enchant is an optional runtime dependency: a desktop image may have it, a server or a minimal
 * container may not, and a toolkit must not fail to link because of a spelling dictionary. The
 * library is therefore loaded with `dlopen` and every entry point is resolved lazily. The ABI below
 * is the stable Enchant 2 C interface; the headers are not needed to call it.
 */
struct EnchantBroker;
struct EnchantDict;

using BrokerInit = EnchantBroker* (*)();
using BrokerFree = void (*)(EnchantBroker*);
using BrokerRequestDict = EnchantDict* (*)(EnchantBroker*, const char*);
using BrokerFreeDict = void (*)(EnchantBroker*, EnchantDict*);
using DictCheck = int (*)(EnchantDict*, const char*, ssize_t);
using DictSuggest = char** (*)(EnchantDict*, const char*, ssize_t, size_t*);
using DictFreeStringList = void (*)(EnchantDict*, char**);

struct EnchantApi {
  /**
   * The provider library, and everything that came out of it.
   *
   * The dictionaries are cached per language for the life of the process, which is what makes them
   * the API's to free: releasing them (then the broker, then the library) in one destructor means the
   * cache can never outlive the entry points that would free it.
   */
  linuxdetail::UniqueDlHandle library;
  BrokerInit brokerInit = nullptr;
  BrokerFree brokerFree = nullptr;
  BrokerRequestDict requestDict = nullptr;
  BrokerFreeDict freeDict = nullptr;
  DictCheck check = nullptr;
  DictSuggest suggest = nullptr;
  DictFreeStringList freeStringList = nullptr;
  EnchantBroker* broker = nullptr;
  std::map<std::string, EnchantDict*> dictionaries;
  bool initialized = false;

  ~EnchantApi() {
    if (broker != nullptr && freeDict != nullptr) {
      for (const std::pair<const std::string, EnchantDict*>& entry: dictionaries) {
        if (entry.second != nullptr) freeDict(broker, entry.second);
      }
    }
    dictionaries.clear();
    if (broker != nullptr && brokerFree != nullptr) brokerFree(broker);
    broker = nullptr;
    // `library` closes itself after this body: the destructor of the member declared first runs last,
    // so the entry points above are still valid while they are called.
  }
};

EnchantApi& api() {
  static EnchantApi instance;
  return instance;
}

template <typename Function>
Function resolve(void* library, const char* name) {
  if (library == nullptr) return nullptr;
  return reinterpret_cast<Function>(dlsym(library, name));
}

bool ensureLoaded() {
  static std::once_flag once;
  static bool loaded = false;
  std::call_once(once, [] {
    EnchantApi& enchant = api();
    for (const char* name: { "libenchant-2.so.2", "libenchant-2.so", "libenchant.so.1" }) {
      enchant.library.reset(dlopen(name, RTLD_LAZY | RTLD_LOCAL));
      if (enchant.library) break;
    }
    if (!enchant.library) return;

    enchant.brokerInit = resolve<BrokerInit>(enchant.library.get(), "enchant_broker_init");
    enchant.brokerFree = resolve<BrokerFree>(enchant.library.get(), "enchant_broker_free");
    enchant.requestDict = resolve<BrokerRequestDict>(enchant.library.get(),
      "enchant_broker_request_dict");
    enchant.freeDict = resolve<BrokerFreeDict>(enchant.library.get(), "enchant_broker_free_dict");
    enchant.check = resolve<DictCheck>(enchant.library.get(), "enchant_dict_check");
    enchant.suggest = resolve<DictSuggest>(enchant.library.get(), "enchant_dict_suggest");
    enchant.freeStringList = resolve<DictFreeStringList>(enchant.library.get(),
      "enchant_dict_free_string_list");
    if (enchant.brokerInit == nullptr || enchant.requestDict == nullptr ||
        enchant.check == nullptr) {
      return;
    }
    enchant.broker = enchant.brokerInit();
    loaded = enchant.broker != nullptr;
  });
  return loaded;
}

std::string normalizeLanguage(std::string language) {
  if (language.empty()) {
    for (const char* name: { "LC_ALL", "LC_MESSAGES", "LANG" }) {
      const char* value = std::getenv(name);
      if (value == nullptr || *value == '\0') continue;
      language = value;
      break;
    }
  }
  if (const std::size_t cut = language.find('.'); cut != std::string::npos) {
    language.resize(cut);
  }
  if (const std::size_t cut = language.find('@'); cut != std::string::npos) {
    language.resize(cut);
  }
  for (char& character: language) {
    if (character == '-') character = '_';
  }
  return language;
}

EnchantDict* dictionaryFor(const std::string& language) {
  if (!ensureLoaded()) return nullptr;
  const bool explicitLanguage = !language.empty();

  static std::mutex mutex;
  const std::lock_guard lock(mutex);

  EnchantApi& enchant = api();
  const auto found = enchant.dictionaries.find(language);
  if (found != enchant.dictionaries.end()) return found->second;
  std::vector<std::string> candidates;
  if (!language.empty()) candidates.push_back(language);
  if (const std::size_t separator = language.find('_'); separator != std::string::npos) {
    candidates.push_back(language.substr(0, separator));
  }
  // An explicitly requested language that Enchant cannot provide is an unsupported language, not a
  // request to silently spell-check in another language: callers use the empty result to keep the
  // control's own fallback. Only an empty request follows the process locale and then en_US.
  if (!explicitLanguage) {
    const std::string current = normalizeLanguage({});
    if (!current.empty()) candidates.push_back(current);
    candidates.emplace_back("en_US");
    candidates.emplace_back("en");
  }

  EnchantDict* dictionary = nullptr;
  for (const std::string& candidate: candidates) {
    if (std::getenv("CORAL_SPELLCHECK_DEBUG") != nullptr) {
      std::fprintf(stderr, "coral spellcheck: trying dictionary '%s' for '%s'\n",
        candidate.c_str(), language.c_str());
    }
    dictionary = enchant.requestDict(enchant.broker, candidate.c_str());
    if (dictionary != nullptr) break;
  }
  enchant.dictionaries[language] = dictionary;
  return dictionary;
}

std::string trimDictionaryName(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
  std::size_t start = 0;
  while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
  if (start > 0) value.erase(0, start);
  return value;
}

bool isWordByte(const unsigned char character) {
  return character >= 0x80 || std::isalnum(character) != 0 || character == '\'';
}

} // namespace

std::vector<SpellIssue> spellCheck(const std::string_view utf8, const std::string_view language) {
  std::vector<SpellIssue> issues;
  if (utf8.empty()) return issues;
  EnchantDict* dictionary = language.empty()
    ? dictionaryFor({}) : dictionaryFor(normalizeLanguage(std::string(language)));
  if (dictionary == nullptr) return issues;
  EnchantApi& enchant = api();

  std::size_t position = 0;
  while (position < utf8.size()) {
    while (position < utf8.size() &&
        !isWordByte(static_cast<unsigned char>(utf8[position]))) {
      ++position;
    }
    const std::size_t begin = position;
    bool hasLetter = false;
    while (position < utf8.size() && isWordByte(static_cast<unsigned char>(utf8[position]))) {
      const unsigned char character = static_cast<unsigned char>(utf8[position]);
      if (character >= 0x80 || std::isalpha(character) != 0) hasLetter = true;
      ++position;
    }
    if (!hasLetter || begin == position) continue;
    const std::string word(utf8.substr(begin, position - begin));
    if (enchant.check(dictionary, word.c_str(), static_cast<ssize_t>(word.size())) != 0) {
      issues.push_back({ begin, position });
    }
  }
  return issues;
}

std::vector<std::string> spellSuggestions(const std::string_view word,
    const std::string_view language) {
  std::vector<std::string> suggestions;
  if (word.empty()) return suggestions;
  EnchantDict* dictionary = language.empty()
    ? dictionaryFor({}) : dictionaryFor(normalizeLanguage(std::string(language)));
  if (dictionary == nullptr) return suggestions;
  EnchantApi& enchant = api();
  if (enchant.suggest == nullptr) return suggestions;

  const std::string text = trimDictionaryName(std::string(word));
  std::size_t count = 0;
  char** result = enchant.suggest(dictionary, text.c_str(), static_cast<ssize_t>(text.size()),
    &count);
  if (result == nullptr) return suggestions;
  suggestions.reserve(count);
  for (std::size_t index = 0; index < count; ++index) {
    if (result[index] != nullptr) suggestions.emplace_back(result[index]);
  }
  if (enchant.freeStringList != nullptr) enchant.freeStringList(dictionary, result);
  return suggestions;
}

std::string spellCorrection(const std::string_view word, const std::string_view language) {
  const std::vector<std::string> suggestions = spellSuggestions(word, language);
  for (const std::string& suggestion: suggestions) {
    if (!suggestion.empty() && suggestion != word) return suggestion;
  }
  return {};
}

bool supportsSpellChecking() noexcept {
  if (!ensureLoaded()) return false;
  const bool supported = dictionaryFor({}) != nullptr;
  if (std::getenv("CORAL_SPELLCHECK_DEBUG") != nullptr) {
    std::fprintf(stderr, "coral spellcheck: loaded=%d supported=%d\n", ensureLoaded() ? 1 : 0,
      supported ? 1 : 0);
  }
  return supported;
}

} // namespace coral::ui
