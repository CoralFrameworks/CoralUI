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

#include <coral/ui/CrashReporter.h>

#include <coral/ui/ProcessStats.h>

#include "CrashReporterPlatform.h"
#include "CrashReporterState.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace coral::ui {

namespace {

std::string timestampSuffix() {
  const auto now = std::chrono::system_clock::now().time_since_epoch();
  const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(now).count();
  return std::to_string(static_cast<long long>(seconds));
}

/** @return the local time as `YYYY-MM-DD HH:MM:SS`, or an empty string when it cannot be formatted. */
[[nodiscard]] std::string timestamp() {
  const std::time_t now = std::time(nullptr);
  const std::tm* local = std::localtime(&now);
  if (local == nullptr) return {};
  char buffer[32] = {};
  if (std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", local) == 0) return {};
  return buffer;
}

/** @return true when @p path names a file a crash reporter would have written. */
[[nodiscard]] bool isCrashReport(const std::filesystem::path& path) {
  const std::string name = path.filename().string();
  if (name.rfind("crash-", 0) != 0) return false;
  const std::string extension = path.extension().string();
  return extension == ".dmp" || extension == ".txt";
}

} // namespace

namespace detail {

std::string crashReportPath(const std::string_view extension) {
  std::string directory;
  {
    const std::lock_guard<std::mutex> lock(crashReporterState.mutex);
    directory = crashReporterState.options.directory;
  }
  std::filesystem::path path(directory);
  if (path.empty()) path = std::filesystem::current_path();
  const std::string fileName = "crash-" + std::to_string(platformProcessId()) + "-" +
    timestampSuffix() + std::string(extension);
  return (path / fileName).string();
}

} // namespace detail

bool installCrashReporter(const CrashReporterOptions& options) {
  {
    const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
    detail::crashReporterState.options = options;
  }
  const bool installed = detail::installCrashHandler();
  {
    const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
    detail::crashReporterState.installed = installed;
  }
  return installed;
}

void uninstallCrashReporter() {
  detail::uninstallCrashHandler();
  const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
  detail::crashReporterState.installed = false;
}

bool crashReporterInstalled() {
  const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
  return detail::crashReporterState.installed;
}

void setCrashContext(std::string context) {
  std::string snapshot;
  {
    const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
    detail::crashReporterState.context = std::move(context);
    snapshot = detail::crashReporterState.context;
  }
  detail::setPlatformCrashContext(snapshot);
}

std::string crashContext() {
  const std::lock_guard<std::mutex> lock(detail::crashReporterState.mutex);
  return detail::crashReporterState.context;
}

bool writeMiniDump(const std::string& path) {
  return detail::writePlatformMiniDump(path);
}

bool writeCrashTextReport(const std::string& path) {
  if (path.empty()) return false;
  const ProcessStatistics process = processStatistics();
  std::ostringstream report;
  report << "coral ui crash report\n";
  report << "pid " << detail::platformProcessId() << "\n";
  report << formatProcessStatistics(process) << "\n";
  const std::string context = crashContext();
  if (!context.empty()) report << "context\n" << context << "\n";
  std::ofstream file(std::filesystem::u8path(path), std::ios::binary);
  if (!file) return false;
  const std::string text = report.str();
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return file.good();
}

std::vector<CrashReportFile> listCrashReports(const std::string& directory) {
  std::vector<CrashReportFile> reports;
  if (directory.empty()) return reports;
  std::error_code error;
  const std::filesystem::directory_iterator entries(std::filesystem::u8path(directory), error);
  if (error) return reports;
  const auto fileTimeToSeconds = [](const std::filesystem::file_time_type time) {
    const auto system = std::chrono::time_point_cast<std::chrono::seconds>(
      std::chrono::system_clock::now() + (time - std::filesystem::file_time_type::clock::now()));
    return static_cast<std::int64_t>(system.time_since_epoch().count());
  };
  for (const std::filesystem::directory_entry& entry: entries) {
    std::error_code entryError;
    if (!entry.is_regular_file(entryError) || entryError) continue;
    const std::filesystem::path& path = entry.path();
    if (!isCrashReport(path)) continue;
    CrashReportFile report;
    report.path = path.string();
    report.bytes = static_cast<std::uint64_t>(entry.file_size(entryError));
    if (entryError) report.bytes = 0;
    report.miniDump = path.extension() == ".dmp";
    std::error_code timeError;
    report.modified = fileTimeToSeconds(entry.last_write_time(timeError));
    if (timeError) report.modified = 0;
    reports.push_back(std::move(report));
  }
  std::sort(reports.begin(), reports.end(), [](const CrashReportFile& a, const CrashReportFile& b) {
    if (a.modified != b.modified) return a.modified > b.modified;
    return a.path < b.path;
  });
  return reports;
}

bool purgeCrashReports(const std::string& directory) {
  bool removedAll = true;
  for (const CrashReportFile& report: listCrashReports(directory)) {
    std::error_code error;
    if (!std::filesystem::remove(std::filesystem::u8path(report.path), error) || error) {
      removedAll = false;
    }
  }
  return removedAll;
}

bool writeSupportBundle(const SupportBundle& bundle) {
  if (bundle.outputPath.empty()) return false;
  std::ostringstream report;
  report << "coral ui support bundle\n";
  report << "generated " << timestamp() << "\n";
  report << "application " << bundle.application << "\n";
  report << "version " << bundle.version << "\n";
  report << "commit " << bundle.commit << "\n";
  report << "system " << detail::platformSystemDescription() << "\n";
  const std::vector<CrashReportFile> reports = listCrashReports(bundle.directory);
  report << "crash reports " << reports.size() << "\n";
  for (const CrashReportFile& entry: reports) {
    report << "  " << entry.path << " " << entry.bytes << " bytes "
           << (entry.miniDump ? "minidump" : "text") << "\n";
  }
  if (!bundle.details.empty()) {
    report << "details\n";
    for (const std::string& line: bundle.details) report << "  " << line << "\n";
  }
  std::ofstream file(std::filesystem::u8path(bundle.outputPath), std::ios::binary);
  if (!file) return false;
  const std::string text = report.str();
  file.write(text.data(), static_cast<std::streamsize>(text.size()));
  return file.good();
}

} // namespace coral::ui
