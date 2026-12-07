# TextureView and FrameTexture

CoralUI provides the pair an Android application knows as `TextureView` + `SurfaceTexture`, in
`ui/include/coral/view/` and built into `coral-ui`:

| Android | Coral |
|---|---|
| `android.view.TextureView` | `coral::view::TextureView` (`<coral/view/TextureView.h>`) |
| `android.graphics.SurfaceTexture` | `coral::view::FrameTexture` (`<coral/view/FrameTexture.h>`) |
| `SurfaceTexture.getSurface()` | `FrameTextureFrame::surface` (a `coral::FrameSurface`) |
| `SurfaceTexture.updateTexImage()` | `FrameTexture::publish()` captures the producer frame and publishes the slot atomically |
| `SurfaceTexture.getFrameNumber()` | `FrameTexture::frameSequence()` / `presentedFrameSequence()` |
| `SurfaceTexture.setOnFrameAvailableListener()` | `FrameTexture::setFrameAvailableCallback()` |
| `TextureView.setSurfaceTexture()` | `TextureView::setFrameTexture()` |

## Layering

The module consumes CoralCore's `FrameSurface`, not CoralMedia's `VideoSurface`:

```text
CoralCore     coral::FrameSurface                  platform handle, validity, size hint, kind
CoralMedia    coral::VideoSurface : FrameSurface  + getFrameSource() (a consumer queue)
CoralUI       coral::view::FrameTexture            ring/copy/import, atomics, platform sink
              coral::view::TextureView             Layer that samples the published frame
```

`VideoSurface` is a derived interface, not an alias: it adds the one piece of media semantics CoralUI
must not see -- the `SurfaceFrameSource` queue a GPU-sampled surface exposes. A `shared_ptr<VideoSurface>`
converts to `shared_ptr<FrameSurface>` implicitly, so a player hands its surface to a `FrameTexture`
without the view layer depending on CoralMedia.

The public view headers name only `coral::` and `graphics::` types. There is no `backend::Device*`,
no `backend::PixelFormat`, and no CoralMedia include in them:

- the frame description uses `graphics::ColorType`;
- a producer creates a texture through `TextureView::createFrameTexture()`, which binds it to the
  window's `RendererDevice` internally. `FrameTexture` has no public factory that names a device;
- the view's `sample()` returns a `graphics::ExternalImage`.

## Why the ring exists

A producer such as CoralPlayer's effect graph renders every frame into **one** IOSurface. The window
compositor samples a `TextureView` at its own cadence, which is not synchronized with the graph, so it
can be reading the surface while the graph starts the next frame. That is the preview jitter the old
single-surface path had; the app worked around it with a private four-buffer `MacVideoFrameRing`.

`FrameTexture` owns that ring:

```text
producer thread                         view thread
──────────────                          ───────────
publish(frame)
  └─ capture into back slot  ──copy──▶  (slot stable)
  └─ front = back   (release)  ───────▶ sample() / frameSequence()  (acquire)
  └─ frame-available callback
```

- **Double or triple buffering.** `FrameBufferCount::Triple` (the default) keeps two slots stable
  besides the one being written. `Double` is available for a producer known to run at display pace.
  The producer always writes a slot the view is not sampling, because the front index is only
  published after the copy completed.
- **Atomic texture sequence.** `front` and `sequence` are `std::atomic`. `publish()` stores the front
  slot and increments the sequence with release semantics after the capture; `sample()` and
  `frameSequence()` load them with acquire semantics. `sample()` returns the image, colour and
  sequence from one read, so a view does not pair a new image with an old colour.
- **One producer.** `publish()` and `setDefaultBufferSize()` are single-producer calls; `sample()`,
  `image()` and `release()` are the view thread's calls. A sink's `capture()` and `image()` may
  overlap on *different* slots, which is why `FrameTexture` takes a shared lock around them and a
  unique lock around configure/release.

## Producer-owned ring (zero copy)

A producer that can render into an IOSurface directly does not have to call `publish(frame)` and pay
for the sink's copy. `producerSurfaces()` exposes the ring slots as `coral::FrameSurface` handles.
The producer renders into one slot, then calls `publishProduced(slot)`:

```cpp
auto texture = view->createFrameTexture(description);
const auto slots = texture->producerSurfaces();   // one FrameSurface per ring slot
// render the graph's final frame into slots[i] on the producer thread
texture->publishProduced(i);                       // no capture, no blit
```

CoralPlayer's macOS output node uses this path: `AppleIOSurfaceOutputNode::createRing()` imports the
slots once, writes each frame into the next one, and calls `publishProduced()` after submission.
`publishProduced()` advances the same sequence and presentation state as `publish()`, so
`presentLatest()` and the deferred-presentation rules still apply. The Windows ring exposes each slot
as an `ID3D11Texture2D*` (its `GetDevice()` names the sink's Direct3D device) and the Linux ring
exposes a `VkImage` on the window's Vulkan device, so a platform output node can do the same.

## Deferred presentation

`publish()` captures and publishes immediately, which is right for a still image or a paused preview.
A video host that wants to hit a specific display refresh uses:

```cpp
texture->setDeferredPresentation(true);   // after creation, on the UI thread
...
texture->publish(frame);                  // copy into the ring, do not swap the visible slot
// later, from the display-link/frame callback when the release helper says the frame is due:
texture->presentLatest();                 // make the newest published slot visible
```

The first publish is still presented, so the view never starts blank. `sample()`, `image()` and the
view keep using the previous presented slot until `presentLatest()` runs. `presentedFrameSequence()`
reports that slot's sequence. This lets a player publish a frame as soon as the GPU has finished it,
then release it at the VSync selected by `VideoFrameReleaseHelper` instead of showing it early and
leaving the next frame with too few refreshes.

## Platform implementations

`detail::createPlatformFrameTextureSink()` (internal, `ui/src/view/FrameTextureInternal.h`) is the only
platform switch. Every sink owns the same ring policy in `FrameTexture.cpp`; only the transport that
holds a slot differs.

| Platform | Sink | Status |
|---|---|---|
| macOS (Metal) | `FrameTextureDarwin.mm`: an IOSurface ring, a Metal blit on a private command queue, lazy `importNativeTexture(IOSurface)` into the window's renderer device | **implemented and tested** |
| macOS (OpenGL) | none: an IOSurface cannot be bound as `GL_TEXTURE_2D` | `TextureView::createFrameTexture()` returns null |
| Windows (Vulkan) | `FrameTextureWin32.cpp`: a ring of Direct3D 11 shared NT-handle textures, a `CopyResource` on a private D3D11 device followed by a GPU-event wait, lazy `importNativeTexture(Direct3D11Texture)` into the window's Vulkan device | **implemented and tested** |
| Windows (OpenGL) | none: the OpenGL backend has no import for a Direct3D 11 texture | `TextureView::createFrameTexture()` returns null |
| Linux (Vulkan) | `FrameTextureLinux.cpp`: a ring of textures on the window's own `VkDevice`; `publish()` imports the producer's `VkImage` and copies it with a one-shot command buffer, `producerSurfaces()`/`publishProduced()` avoid the copy | **implemented and tested** |
| Linux (OpenGL) | none yet: the RHI has no dmabuf import on Linux, and a GL texture ring would need a context shared with the window | `TextureView::createFrameTexture()` returns null |

When `createFrameTexture()` returns null, the view keeps the direct
`setTexture(graphics::ExternalImage)` path. That path is also what a caller uses when it already owns
a stable device texture.

### Windows: a Direct3D 11 ring behind a Vulkan window

The Windows counterpart of a shared IOSurface is a Direct3D 11 texture created with
`D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX`; that is the one
Direct3D object the Vulkan backend accepts through
`importNativeTexture(NativeTextureKind::Direct3D11Texture)`. Every ring slot is such a texture, so the
same allocation is written by `publish()` and sampled by the window device with no CPU copy.

`capture()` accepts a `FrameSurfaceKind::Direct3D11Texture` frame and copies it into the back slot
with the sink's own D3D11 device. A texture already on another device is opened through its shared NT
handle first, which is why the producer must have created it with the shared flags. The copy is
followed by a `D3D11_QUERY_EVENT` wait, so a publish returns only once the slot is stable -- the same
contract the Apple sink gets from `MTLCommandBuffer::waitUntilCompleted`.

A shared NT-handle texture also carries a keyed mutex, and the sink uses key 0 as the publish token:
it acquires the producer's texture and the slot, copies, waits for the GPU, then releases both. A
producer that writes a texture it shares with the view is expected to release key 0 after its
submission (the Windows test producer does exactly that), which is what makes its writes visible to
the copying device. `publishProduced()` bypasses the copy and the mutex, so a producer that renders
into a slot directly must observe its own fence before calling it.

`producerSurfaces()` returns each slot's `ID3D11Texture2D*`. An output node can call `GetDevice()` on
it to render straight into the ring and then call `publishProduced()`, which is the zero-copy path.

### Linux: the ring lives on the window's Vulkan device

Linux has no IOSurface: the RHI's only Vulkan import is `NativeTextureKind::VulkanImage`, and a
dmabuf import does not exist. The sink therefore allocates its ring directly on the window's
`VkDevice`:

- `configure()` creates one RHI texture per slot, sampled and renderable, and `image()` returns those
  handles directly. No import is involved on the view side.
- `surface()` exposes each slot's `VkImage`, so a producer that renders with the same device can write
  the slot and publish it with `publishProduced()` -- no copy. This is the preferred Linux path.
- `publish()` accepts a `FrameSurfaceKind::VulkanImage` frame whose image belongs to the window
  device, imports it and copies it into the back slot with a transient command buffer that is
  submitted and waited on before the publish returns.

Because that copy uses the window's device, on Linux `TextureView::createFrameTexture()`, `publish()`
(and a resize through `publish()`/`setDefaultBufferSize()`) must run on the device's renderer thread,
not an arbitrary producer thread -- this matters for a window whose `RenderHostKind` is
`RenderThread`. `publishProduced()` touches only atomics and keeps the general producer-thread
contract.

Imported textures are destroyed by the explicit `FrameTexture::release()`, which the caller issues
while the window's renderer device is alive. The destructor only releases the ring's platform
surfaces: a `TextureView` belongs to the window's layer tree and can be destroyed after the platform
is gone, so the destructor must not dereference the device.

## Example

```cpp
#include <coral/view/TextureView.h>

using coral::view::FrameTexture;
using coral::view::FrameTextureDescription;
using coral::view::FrameTextureFrame;

// UI thread, after the view is mounted in a window:
FrameTextureDescription description;
description.width = videoWidth;
description.height = videoHeight;
description.format = graphics::ColorType::kBGRA_8888;
description.buffers = coral::view::FrameBufferCount::Triple;

// Creates the ring on the view's window device and makes it the view's source.
auto texture = view->createFrameTexture(description);
if (texture == nullptr) {
  // The backend cannot import the platform surface; keep the direct image path.
  return;
}

texture->setFrameAvailableCallback([window, view] {
  // Runs on the publishing thread; the layer tree is UI-thread affine.
  window->post([view] { view->notifyFrameAvailable(); });
});

// Producer thread (the effect graph's frame listener, on a fenced frame):
FrameTextureFrame frame;
frame.surface = output.surface;            // std::shared_ptr<coral::FrameSurface>
frame.width = output.width;
frame.height = output.height;
frame.format = graphics::ColorType::kBGRA_8888;
frame.color = colourOf(output.colorInfo);  // TextureColorInfo, HDR included
texture->publish(std::move(frame));
```

The Apple path is covered by `ui/tests/test_FrameTextureDarwin.cpp`, which publishes a CPU-filled
IOSurface through the ring and checks that a `TextureView` snapshot shows the red frame; a second test
publishes two frames before one window frame and checks that the view samples the latest published
slot. The Windows and Linux sinks have the equivalent end-to-end tests in
`ui/tests/test_FrameTextureWin32.cpp` and `ui/tests/test_FrameTextureLinux.cpp`: each renders a
producer frame on the platform transport, publishes it, runs one window frame and inspects the
snapshot, including the two-publishes-before-one-frame ordering case. The Linux suite is verified
under WSLg (Vulkan over the WSLg Wayland compositor).
