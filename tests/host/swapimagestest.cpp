// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of whose image is whose (gpu/host/swap_images.hpp): the swap each image the window
// queues is taken to be of, by the times its presents were posted and the image queued.
//   scripts/test-host.sh
#include <cstdint>
#include <cstdio>

#include "../../gpu/host/swap_images.hpp"

namespace {

int failures;

void check(bool ok, const char* what) {
  printf("%s %s\n", ok ? "ok" : "FAIL", what);
  if (!ok) ++failures;
}

constexpr int64_t kMs = 1000000;
constexpr int64_t kStart = 5000 * kMs;

// The image queued at `queued` ms after the start and taken a millisecond later: its swap, and
// through `time` the time its present gave.
uint32_t image(SwapImages& images, int64_t queued, uint64_t* time = nullptr) {
  uint64_t not_before = 0;
  const uint32_t swap = images.image(kStart + queued * kMs, kStart + (queued + 1) * kMs, &not_before);
  if (time) *time = not_before;
  return swap;
}

void posted(SwapImages& images, uint32_t swap, int64_t at) { images.posted(swap, kStart + at * kMs, 1000 + swap); }

}  // namespace

int main() {
  // Presents in turn, each drawn before the next is posted: an image is its present's.
  {
    SwapImages images;
    uint64_t time = 0;
    check(image(images, 0) == 0, "an image with no present noted is no swap's");
    posted(images, 1, 0);
    check(image(images, 4, &time) == 1 && time == 1001, "an image is of the present posted before it, with its time");
    posted(images, 2, 16);
    posted(images, 3, 33);
    check(image(images, 20, &time) == 2 && time == 1002, "one queued before the next present was posted is the earlier one's");
    check(image(images, 37) == 3 && images.waiting() == 0, "and the next image the next present's");
  }

  // A present whose image never came (the device drew none) is passed over.
  {
    SwapImages images;
    posted(images, 1, 0);
    posted(images, 2, 16);
    check(image(images, 20) == 2 && images.waiting() == 0, "a present with no image is passed over for the next one's");
    posted(images, 3, 33);
    check(image(images, 30) == 0 && images.waiting() == 1, "an image queued before its present was noted is no swap's");
    check(image(images, 36) == 3, "and leaves the present its own image");
    posted(images, 4, 50);
    images.refused(4);
    posted(images, 5, 66);
    check(image(images, 70) == 5, "a refused present makes no image");
  }

  // A present whose wait gave up, and whose image comes after the next present was posted: that
  // image is taken for neither's, and the next one is the later present's.
  {
    SwapImages images;
    uint64_t time = 9;
    posted(images, 1, 0);
    images.undrawn(1);  // not drawn within its 50 ms
    posted(images, 2, 60);
    check(image(images, 70, &time) == 0 && time == 0, "a late image after the next present was posted is no swap's, with no time");
    check(image(images, 75, &time) == 2 && time == 1002, "the image after it is the later present's, with its own time");
    check(images.waiting() == 0, "and nothing is left waiting");
  }

  // The same present, never drawn at all: the image that comes is the next present's, which
  // cannot be told from the late one, so it is no swap's either; the one after is told again.
  {
    SwapImages images;
    posted(images, 1, 0);
    images.undrawn(1);
    posted(images, 2, 60);
    check(image(images, 64) == 0, "an image that may be the present's that gave up is no swap's");
    posted(images, 3, 80);
    check(image(images, 84) == 3 && images.waiting() == 0, "the present after it is told by its image again");
  }

  // A present that gave up but whose image comes before the next is posted is still its own.
  {
    SwapImages images;
    posted(images, 1, 0);
    images.undrawn(1);
    check(image(images, 55) == 1, "a late image with no present after it is its own present's");
    posted(images, 2, 60);
    images.undrawn(2);
    posted(images, 3, 120);
    check(image(images, 110) == 2, "as is one queued before the next present was posted");
    check(image(images, 124) == 3, "and the next present's image is then its own");
  }

  // Two presents that gave up in a row: no image is told until one can be.
  {
    SwapImages images;
    posted(images, 1, 0);
    images.undrawn(1);
    posted(images, 2, 60);
    images.undrawn(2);
    posted(images, 3, 120);
    check(image(images, 125) == 0, "after two presents gave up, the first image is no swap's");
    check(image(images, 126) == 3, "and with none that gave up left before it, the next is the last present's");
  }

  // Marking a present whose image already came, or one never noted, changes nothing.
  {
    SwapImages images;
    posted(images, 1, 0);
    check(image(images, 3) == 1, "an image in time");
    images.undrawn(1);
    images.undrawn(7);
    posted(images, 2, 60);
    check(image(images, 64) == 2, "a present marked after its image came is not in the way of the next");
  }

  // An image whose time is not of the presents' clock: the presents are taken in their order.
  {
    SwapImages images;
    uint64_t not_before = 0;
    posted(images, 1, 0);
    posted(images, 2, 16);
    check(images.image(0, kStart + 20 * kMs, &not_before) == 1, "with no time to go by, the earlier present's first");
    check(images.image(kStart + 3600000 * kMs, kStart + 21 * kMs, &not_before) == 2, "then the later one's");
    posted(images, 3, 33);
    images.undrawn(3);
    posted(images, 4, 90);
    check(images.image(0, kStart + 95 * kMs, &not_before) == 0 && not_before == 0,
          "with no time to go by, an image after a present gave up is no swap's");
    check(images.image(0, kStart + 96 * kMs, &not_before) == 0 && images.waiting() == 0,
          "nor is the one after it: either may be the later present's");
    posted(images, 5, 120);
    check(images.image(0, kStart + 125 * kMs, &not_before) == 5 && not_before == 1005,
          "and a present posted after them is told by its image again");
  }

  // No more presents are kept than could wait for an image.
  {
    SwapImages images;
    for (uint32_t swap = 1; swap <= 40; ++swap) posted(images, swap, swap);
    check(images.waiting() == 16, "presents whose images never come are not kept for ever");
    check(image(images, 41) == 40, "and the newest is still told");
  }

  printf("%s\n", failures ? "FAILED" : "done");
  return failures ? 1 : 0;
}
