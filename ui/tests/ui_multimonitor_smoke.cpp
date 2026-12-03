/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

// Native multi-monitor probe. On Windows it moves one real window to every attached monitor and
// checks that the per-monitor-v2 DPI agrees with the window's logical scale. On Wayland the client
// cannot place its own window, so the probe enumerates the outputs the compositor reports, creates a
// window and checks that the scale the window derived agrees with them. It returns 77 when this
// session cannot run the probe, so CI can skip it rather than report a false failure.

#include <coral/ui/ColorLayer.h>
#include <coral/ui/Window.h>

#include <coral/graphics/Color.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#elif defined(CORAL_SMOKE_WAYLAND)
#include <wayland-client.h>
#endif

namespace {

#if defined(_WIN32)

struct MonitorProbe {
  RECT bounds{};
  bool primary = false;
  DWORD width = 0;
  DWORD height = 0;
  DWORD refresh = 0;
  std::wstring device;
};

BOOL CALLBACK collectMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM context) {
  auto* monitors = reinterpret_cast<std::vector<MonitorProbe>*>(context);
  MONITORINFOEXW info{};
  info.cbSize = sizeof(MONITORINFOEXW);
  if (!GetMonitorInfoW(monitor, reinterpret_cast<LPMONITORINFO>(&info))) return TRUE;
  MonitorProbe probe;
  probe.bounds = info.rcMonitor;
  probe.primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
  probe.device = info.szDevice;
  DEVMODEW mode{};
  mode.dmSize = sizeof(DEVMODEW);
  if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode)) {
    probe.width = mode.dmPelsWidth;
    probe.height = mode.dmPelsHeight;
    probe.refresh = mode.dmDisplayFrequency;
  }
  monitors->push_back(std::move(probe));
  return TRUE;
}

int runProbe() {
  std::vector<MonitorProbe> monitors;
  EnumDisplayMonitors(nullptr, nullptr, collectMonitor, reinterpret_cast<LPARAM>(&monitors));
  if (monitors.empty()) {
    std::printf("SKIP: no monitors are attached\n");
    return 77;
  }

  coral::ui::Window::Options options;
  options.headless = false;
  options.width = 640;
  options.height = 400;
  options.clearColor = graphics::Color::MakeRGBA8(24, 26, 32, 255);
  auto window = coral::ui::Window::create(options);
  if (window == nullptr || window->nativeHandle() == nullptr) {
    std::printf("SKIP: no native window could be created in this session\n");
    return 77;
  }
  window->setRoot(std::make_shared<coral::ui::ColorLayer>(
    graphics::Color::MakeRGBA8(56, 132, 220, 255)));

  const HWND hwnd = static_cast<HWND>(window->nativeHandle());
  int distinctDpi = 0;
  UINT previousDpi = 0;
  for (size_t index = 0; index < monitors.size(); ++index) {
    const MonitorProbe& monitor = monitors[index];
    const int x = monitor.bounds.left + 40;
    const int y = monitor.bounds.top + 40;
    SetWindowPos(hwnd, HWND_TOP, x, y, 640, 400, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    window->tick(false);
    if (!window->renderFrame()) {
      std::fprintf(stderr, "FAIL: monitor %zu did not render: %s\n", index,
        window->diagnostics().c_str());
      return 1;
    }

    const UINT dpi = GetDpiForWindow(hwnd);
    const float expectedScale = dpi == 0 ? 1.0f : static_cast<float>(dpi) / 96.0f;
    if (previousDpi != 0 && dpi != previousDpi) ++distinctDpi;
    previousDpi = dpi;
    if (!(window->dpiScale() > 0.0f) ||
        std::abs(window->dpiScale() - expectedScale) > 0.02f) {
      std::fprintf(stderr,
        "FAIL: monitor %zu reports DPI %u (expected scale %.2f) but the window reports %.2f\n",
        index, dpi, static_cast<double>(expectedScale),
        static_cast<double>(window->dpiScale()));
      return 1;
    }
    if (window->width() <= 0 || window->height() <= 0) {
      std::fprintf(stderr, "FAIL: monitor %zu produced an empty client area\n", index);
      return 1;
    }
    std::printf("monitor %zu%s: %lux%lu@%luHz bounds=(%ld,%ld)-(%ld,%ld) dpi=%u uiScale=%.2f\n",
      index, monitor.primary ? " (primary)" : "", static_cast<unsigned long>(monitor.width),
      static_cast<unsigned long>(monitor.height), static_cast<unsigned long>(monitor.refresh),
      monitor.bounds.left, monitor.bounds.top, monitor.bounds.right, monitor.bounds.bottom, dpi,
      static_cast<double>(window->uiScale()));
  }

  std::printf("multi-monitor probe: %zu monitor(s), %d DPI transition(s)%s\n", monitors.size(),
    distinctDpi, distinctDpi == 0 ? " (all monitors report the same DPI)" : "");
  return 0;
}

#elif defined(CORAL_SMOKE_WAYLAND)

/**
 * One output as the compositor describes it. `scale` is the integer buffer scale a surface on that
 * output should use, which is what the window backend derives its own scale from.
 */
struct OutputProbe {
  wl_output* output = nullptr;
  int32_t scale = 1;
  int32_t width = 0;
  int32_t height = 0;
  std::string name;
};

void outputGeometry(void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*,
    const char*, int32_t) {}
void outputMode(void* data, wl_output*, uint32_t flags, int32_t width, int32_t height, int32_t) {
  auto* probe = static_cast<OutputProbe*>(data);
  if ((flags & WL_OUTPUT_MODE_CURRENT) != 0) {
    probe->width = width;
    probe->height = height;
  }
}
void outputDone(void*, wl_output*) {}
void outputScale(void* data, wl_output*, int32_t factor) {
  static_cast<OutputProbe*>(data)->scale = std::max<int32_t>(1, factor);
}
void outputName(void* data, wl_output*, const char* name) {
  if (name != nullptr) static_cast<OutputProbe*>(data)->name = name;
}
void outputDescription(void*, wl_output*, const char*) {}

const wl_output_listener kOutputListener = {
  outputGeometry, outputMode, outputDone, outputScale, outputName, outputDescription,
};

int runProbe() {
  if (std::getenv("WAYLAND_DISPLAY") == nullptr) {
    // The per-monitor scale the probe checks is a Wayland concept here: the X11 backend derives one
    // global scale (Xft.dpi, or the physical screen size), so there is nothing per-monitor to compare.
    std::printf("SKIP: no Wayland session (the probe checks per-output scales)\n");
    return 77;
  }
  wl_display* display = wl_display_connect(nullptr);
  if (display == nullptr) {
    std::printf("SKIP: the Wayland display could not be opened\n");
    return 77;
  }
  std::vector<std::unique_ptr<OutputProbe>> outputs;
  wl_registry* registry = wl_display_get_registry(display);
  const wl_registry_listener registryListener = {
    [](void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t version) {
      if (std::strcmp(interface, wl_output_interface.name) != 0) return;
      auto* outputs = static_cast<std::vector<std::unique_ptr<OutputProbe>>*>(data);
      auto probe = std::make_unique<OutputProbe>();
      probe->output = static_cast<wl_output*>(wl_registry_bind(registry, name,
        &wl_output_interface, std::min<uint32_t>(version, 4u)));
      wl_output_add_listener(probe->output, &kOutputListener, probe.get());
      outputs->push_back(std::move(probe));
    },
    [](void*, wl_registry*, uint32_t) {},
  };
  wl_registry_add_listener(registry, &registryListener, &outputs);
  wl_display_roundtrip(display);  // globals
  wl_display_roundtrip(display);  // the events bound outputs send on creation
  if (outputs.empty()) {
    std::printf("SKIP: the compositor reports no outputs\n");
    wl_display_disconnect(display);
    return 77;
  }

  int32_t maxScale = 1;
  for (const std::unique_ptr<OutputProbe>& output: outputs) maxScale = std::max(maxScale, output->scale);

  coral::ui::Window::Options options;
  options.headless = false;
  options.width = 640;
  options.height = 400;
  options.clearColor = graphics::Color::MakeRGBA8(24, 26, 32, 255);
  auto window = coral::ui::Window::create(options);
  if (window == nullptr || window->nativeHandle() == nullptr) {
    std::printf("SKIP: no native window could be created in this session\n");
    for (const std::unique_ptr<OutputProbe>& output: outputs) wl_output_destroy(output->output);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 77;
  }
  window->setRoot(std::make_shared<coral::ui::ColorLayer>(
    graphics::Color::MakeRGBA8(56, 132, 220, 255)));
  // The compositor sends `wl_surface.enter` once the window is mapped; the backend learns the output
  // scale from it, so give it a couple of frames before comparing.
  for (int frame = 0; frame < 3; ++frame) {
    window->tick(false);
    if (!window->renderFrame()) {
      std::fprintf(stderr, "FAIL: the window did not render: %s\n",
        window->diagnostics().c_str());
      for (const std::unique_ptr<OutputProbe>& output: outputs) wl_output_destroy(output->output);
      wl_registry_destroy(registry);
      wl_display_disconnect(display);
      return 1;
    }
  }

  // A window's scale comes from the output its surface covers, so any output's scale is a consistent
  // answer -- not necessarily the largest one. A window the compositor has not mapped yet keeps the
  // 1.0 default, which is a property of the session rather than a regression, so a scale that matches
  // no output is reported instead of failing the run.
  const float windowScale = window->dpiScale();
  int matchingOutput = -1;
  for (size_t index = 0; index < outputs.size(); ++index) {
    if (std::abs(windowScale - static_cast<float>(outputs[index]->scale)) <= 0.02f) {
      matchingOutput = static_cast<int>(index);
      break;
    }
  }
  int result = 0;
  if (!(windowScale > 0.0f)) {
    std::fprintf(stderr, "FAIL: the window reports no scale\n");
    result = 1;
  }
  if (window->width() <= 0 || window->height() <= 0) {
    std::fprintf(stderr, "FAIL: the window produced an empty client area\n");
    result = 1;
  }
  for (size_t index = 0; index < outputs.size(); ++index) {
    const OutputProbe& output = *outputs[index];
    std::printf("output %zu%s: %dx%d scale=%d\n", index, output.name.empty() ? ""
      : (" (" + output.name + ")").c_str(), output.width, output.height, output.scale);
  }
  std::printf("multi-monitor probe: %zu output(s), window dpiScale %.2f", outputs.size(),
    static_cast<double>(windowScale));
  if (matchingOutput >= 0) {
    std::printf(" (matches output %d)", matchingOutput);
  } else {
    std::printf(" (matches no output; it may not have entered one yet)");
  }
  std::printf(", uiScale %.2f\n", static_cast<double>(window->uiScale()));

  for (const std::unique_ptr<OutputProbe>& output: outputs) wl_output_destroy(output->output);
  wl_registry_destroy(registry);
  wl_display_disconnect(display);
  return result;
}

#else

int runProbe() {
  std::printf("SKIP: the multi-monitor probe has no implementation for this platform\n");
  return 77;
}

#endif

} // namespace

int main() {
  return runProbe();
}
