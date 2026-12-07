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

#include "view/FrameTextureInternal.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace {

using coral::view::FrameBufferCount;
using coral::view::FrameTexture;
using coral::view::FrameTextureDescription;
using coral::view::FrameTextureFrame;

/** The producer-side frame surface the fake sink accepts without touching a device. */
class FakeFrameSurface final : public coral::FrameSurface {
 public:
  [[nodiscard]] void* getInstance() const override {
    return const_cast<FakeFrameSurface*>(this);
  }
  [[nodiscard]] bool isValid() const override { return true; }
  void release() override {}
};

struct SinkState {
  FrameTextureDescription description;
  std::vector<uint32_t> captures;
  uint32_t configureCount = 0;
  uint32_t clearCount = 0;
  uint32_t releaseCount = 0;
  bool rejectNextCapture = false;
  bool rejectNextConfigure = false;
  uint32_t slotCount = 0;
};

class FakeSink final : public coral::view::detail::FrameTextureSink {
 public:
  explicit FakeSink(std::shared_ptr<SinkState> state) : mState(std::move(state)) {}

  bool configure(const FrameTextureDescription& description) override {
    if (!description.isValid()) return false;
    if (mState->rejectNextConfigure) {
      mState->rejectNextConfigure = false;
      return false;
    }
    mState->description = description;
    mState->configureCount += 1;
    mState->slotCount = static_cast<uint32_t>(description.buffers);
    return true;
  }

  bool capture(const uint32_t slot, const FrameTextureFrame&) override {
    if (mState->rejectNextCapture) {
      mState->rejectNextCapture = false;
      return false;
    }
    if (slot >= mState->slotCount) return false;
    mState->captures.push_back(slot);
    return true;
  }

  [[nodiscard]] graphics::ExternalImage image(const uint32_t slot) override {
    if (slot >= mState->slotCount) return {};
    graphics::ExternalImage image;
    image.texture = backend::TextureHandle { slot + 1, 1 };
    image.width = mState->description.width;
    image.height = mState->description.height;
    image.format = backend::PixelFormat::B8G8R8A8_UNORM;
    return image;
  }

  void clear() override { mState->clearCount += 1; }

  void release(bool) override { mState->releaseCount += 1; }

 private:
  std::shared_ptr<SinkState> mState;
};

struct Fixture {
  std::shared_ptr<SinkState> state = std::make_shared<SinkState>();
  std::shared_ptr<FrameTexture> texture;

  explicit Fixture(const FrameBufferCount buffers = FrameBufferCount::Triple) {
    FrameTextureDescription description;
    description.width = 16;
    description.height = 8;
    description.format = graphics::ColorType::kBGRA_8888;
    description.buffers = buffers;
    texture = coral::view::detail::createFrameTextureWithSink(
            std::make_unique<FakeSink>(state), description);
  }
};

FrameTextureFrame makeFrame(const uint32_t width = 16, const uint32_t height = 8,
        const graphics::ColorType format = graphics::ColorType::kBGRA_8888) {
  FrameTextureFrame frame;
  frame.surface = std::make_shared<FakeFrameSurface>();
  frame.width = width;
  frame.height = height;
  frame.format = format;
  return frame;
}

TEST(FrameTexture, APublishAdvancesTheAtomicSequence) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  EXPECT_EQ(fixture.texture->frameSequence(), 0u);
  EXPECT_FALSE(fixture.texture->hasFrame());

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_EQ(fixture.texture->frameSequence(), 1u);
  EXPECT_TRUE(fixture.texture->hasFrame());

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_EQ(fixture.texture->frameSequence(), 2u);
}

TEST(FrameTexture, ATripleRingRotatesThreeSlots) {
  Fixture fixture(FrameBufferCount::Triple);
  ASSERT_NE(fixture.texture, nullptr);
  for (int index = 0; index < 5; ++index) EXPECT_TRUE(fixture.texture->publish(makeFrame()));

  const std::vector<uint32_t> expected { 0, 1, 2, 0, 1 };
  EXPECT_EQ(fixture.state->captures, expected);
  EXPECT_EQ(fixture.texture->bufferCount(), 3u);
}

TEST(FrameTexture, AQuadRingRotatesFourSlots) {
  Fixture fixture(FrameBufferCount::Quad);
  ASSERT_NE(fixture.texture, nullptr);
  for (int index = 0; index < 6; ++index) EXPECT_TRUE(fixture.texture->publish(makeFrame()));

  const std::vector<uint32_t> expected { 0, 1, 2, 3, 0, 1 };
  EXPECT_EQ(fixture.state->captures, expected);
  EXPECT_EQ(fixture.texture->bufferCount(), 4u);
}

TEST(FrameTexture, ADoubleRingRotatesTwoSlots) {
  Fixture fixture(FrameBufferCount::Double);
  ASSERT_NE(fixture.texture, nullptr);
  for (int index = 0; index < 4; ++index) EXPECT_TRUE(fixture.texture->publish(makeFrame()));

  const std::vector<uint32_t> expected { 0, 1, 0, 1 };
  EXPECT_EQ(fixture.state->captures, expected);
  EXPECT_EQ(fixture.texture->bufferCount(), 2u);
}

TEST(FrameTexture, ThePublishedSlotIsWhatTheViewSamples) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));

  graphics::ExternalImage image = fixture.texture->image();
  ASSERT_TRUE(image.isValid());
  EXPECT_EQ(image.texture.index, 1u) << "the first publish lands in slot 0";
  EXPECT_EQ(image.width, 16u);
  EXPECT_EQ(image.height, 8u);

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  image = fixture.texture->image();
  ASSERT_TRUE(image.isValid());
  EXPECT_EQ(image.texture.index, 2u) << "the second publish lands in slot 1";

  const coral::view::FrameTextureSample sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.sequence, fixture.texture->frameSequence());
  EXPECT_EQ(sample.image.texture.index, 2u) << "sample() reads the same atomic front as image()";
}

TEST(FrameTexture, ProducerCanPublishAnAlreadyRenderedSlot) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  fixture.texture->setDeferredPresentation(true);

  EXPECT_TRUE(fixture.texture->publishProduced(0));
  coral::view::FrameTextureSample sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 1u);
  EXPECT_EQ(sample.sequence, 1u);

  EXPECT_TRUE(fixture.texture->presentLatest());
  EXPECT_TRUE(fixture.texture->publishProduced(1));
  EXPECT_TRUE(fixture.texture->presentLatest());
  sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 2u);
  EXPECT_EQ(sample.sequence, 2u);
  EXPECT_TRUE(fixture.state->captures.empty()) << "a produced slot must not be copied";
}

TEST(FrameTexture, ProducerSurfacesExposeTheRingSlots) {
  Fixture fixture(FrameBufferCount::Triple);
  ASSERT_NE(fixture.texture, nullptr);
  const auto surfaces = fixture.texture->producerSurfaces();
  EXPECT_EQ(surfaces.size(), 3u);
}

TEST(FrameTexture, DeferredPresentationHoldsThePreviousSlotUntilPresented) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  fixture.texture->setDeferredPresentation(true);

  // The first publish is still presented immediately so the view never starts blank.
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  coral::view::FrameTextureSample sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 1u);
  EXPECT_EQ(sample.sequence, 1u);

  // The second publish is captured into the ring but not shown until the host presents it.
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 1u);
  EXPECT_EQ(sample.sequence, 1u);
  EXPECT_EQ(fixture.texture->frameSequence(), 2u);
  EXPECT_EQ(fixture.texture->presentedFrameSequence(), 1u);

  EXPECT_TRUE(fixture.texture->presentLatest());
  sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 2u);
  EXPECT_EQ(sample.sequence, 2u);
  EXPECT_EQ(fixture.texture->presentedFrameSequence(), 2u);
}

TEST(FrameTexture, DisablingDeferredPresentationShowsTheLatestFrame) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  fixture.texture->setDeferredPresentation(true);
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));

  fixture.texture->setDeferredPresentation(false);
  const coral::view::FrameTextureSample sample = fixture.texture->sample();
  ASSERT_TRUE(sample.valid());
  EXPECT_EQ(sample.image.texture.index, 2u);
  EXPECT_EQ(sample.sequence, 2u);
}

TEST(FrameTexture, ASampleOfAnEmptyTextureIsInvalid) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  EXPECT_FALSE(fixture.texture->sample().valid());
  EXPECT_EQ(fixture.texture->sample().sequence, 0u);
}

TEST(FrameTexture, AFailedCaptureDoesNotAdvanceTheSequence) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  ASSERT_TRUE(fixture.texture->publish(makeFrame()));
  fixture.state->rejectNextCapture = true;

  EXPECT_FALSE(fixture.texture->publish(makeFrame()));
  EXPECT_EQ(fixture.texture->frameSequence(), 1u);
  EXPECT_EQ(fixture.texture->droppedFrameCount(), 1u);
  EXPECT_EQ(fixture.texture->image().texture.index, 1u) << "the view keeps the last good frame";
}

TEST(FrameTexture, AnInvalidFrameIsDropped) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  FrameTextureFrame frame = makeFrame();
  frame.surface.reset();

  EXPECT_FALSE(fixture.texture->publish(std::move(frame)));
  EXPECT_EQ(fixture.texture->frameSequence(), 0u);
  EXPECT_EQ(fixture.texture->droppedFrameCount(), 1u);
}

TEST(FrameTexture, AResizeReconfiguresTheRing) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  ASSERT_EQ(fixture.state->configureCount, 1u);

  EXPECT_TRUE(fixture.texture->publish(makeFrame(32, 16)));
  EXPECT_EQ(fixture.state->configureCount, 2u) << "a different size has to rebuild the slots";
  EXPECT_EQ(fixture.texture->description().width, 32u);
  EXPECT_EQ(fixture.texture->description().height, 16u);
}

TEST(FrameTexture, AFailedResizeLeavesTheTextureReconfigurable) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  ASSERT_TRUE(fixture.texture->publish(makeFrame()));
  ASSERT_EQ(fixture.texture->frameSequence(), 1u);

  fixture.state->rejectNextConfigure = true;
  EXPECT_FALSE(fixture.texture->publish(makeFrame(32, 16)))
          << "the sink refused the reconfigure, so the frame must be dropped";
  EXPECT_FALSE(fixture.texture->hasFrame()) << "the old ring no longer exists";
  EXPECT_EQ(fixture.texture->droppedFrameCount(), 1u);

  // The failed configure must not leave the texture believing it still has the old ring: the next
  // publish has to try again, and once the sink accepts it the sequence continues.
  EXPECT_TRUE(fixture.texture->publish(makeFrame(32, 16)));
  EXPECT_EQ(fixture.state->configureCount, 2u) << "the retry is the second successful configure";
  EXPECT_TRUE(fixture.texture->hasFrame());
  EXPECT_EQ(fixture.texture->frameSequence(), 2u);
}

TEST(FrameTexture, TheFrameAvailableCallbackRunsAfterEveryPublish) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  int calls = 0;
  fixture.texture->setFrameAvailableCallback([&calls] { ++calls; });

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_EQ(calls, 2);
}

TEST(FrameTexture, ClearKeepsTheSequenceMonotonic) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  ASSERT_TRUE(fixture.texture->publish(makeFrame()));
  const uint64_t sequence = fixture.texture->frameSequence();

  fixture.texture->clear();
  EXPECT_FALSE(fixture.texture->hasFrame());
  EXPECT_EQ(fixture.texture->frameSequence(), sequence);
  EXPECT_EQ(fixture.state->clearCount, 1u);

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_GT(fixture.texture->frameSequence(), sequence);
}

TEST(FrameTexture, AColorHintSurvivesFramesWithoutTheirOwnColor) {
  Fixture fixture;
  ASSERT_NE(fixture.texture, nullptr);
  coral::ui::TextureColorInfo hdr;
  hdr.transfer = coral::ui::TextureTransfer::Hlg;
  hdr.headroom = 1000.0f;
  fixture.texture->setColorInfo(hdr);

  EXPECT_TRUE(fixture.texture->publish(makeFrame()));
  EXPECT_TRUE(fixture.texture->colorInfo().isHdr());

  coral::ui::TextureColorInfo sdr;
  FrameTextureFrame frame = makeFrame();
  frame.color = sdr;
  EXPECT_TRUE(fixture.texture->publish(std::move(frame)));
  EXPECT_TRUE(fixture.texture->colorInfo().isHdr())
          << "a default frame colour must not erase the producer's HDR hint";
}

} // namespace
