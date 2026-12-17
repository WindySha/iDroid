// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of whose image is whose (gpu/host/swap_images.hpp): the swap each image the window
// queues is taken to be of, by the presents' order, the times they were posted and seen drawn,
// and the time the image was queued.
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

// Times are microseconds after the start.
constexpr int64_t kUs = 1000;
constexpr int64_t kStart = 5000000 * kUs;

// The image queued at `queued` and taken 100 us later: its swap, and through `time` the time its
// present gave. Its time is one of the presents' clock.
uint32_t image(SwapImages& images, int64_t queued, uint64_t* time = nullptr) {
  uint64_t not_before = 0;
  bool by_time = false;
  const uint32_t swap = images.image(kStart + queued * kUs, kStart + (queued + 100) * kUs, &not_before, &by_time);
  if (!by_time) check(false, "an image queued on the presents' clock is told by its time");
  if (time) *time = not_before;
  return swap;
}

// An image and nothing else: no swap's, and no time for its frame.
bool none(SwapImages& images, int64_t queued) {
  uint64_t time = 9;
  return image(images, queued, &time) == 0 && time == 0;
}

void posted(SwapImages& images, uint32_t swap, int64_t at) { images.posted(swap, kStart + at * kUs, 1000 + swap); }
void drawn(SwapImages& images, uint32_t swap, int64_t at) { images.drawn(swap, kStart + at * kUs); }

// A present whose wait gave up, 50 ms after it was posted.
void gave_up(SwapImages& images, uint32_t swap, int64_t at) {
  posted(images, swap, at);
  images.undrawn(swap);
}

}  // namespace

int main() {
  // Presents in turn, each drawn before the next is posted: an image is its present's.
  {
    SwapImages images;
    uint64_t time = 0;
    check(image(images, 0) == 0, "an image with no present noted is no swap's");
    posted(images, 1, 0);
    check(image(images, 700, &time) == 1 && time == 1001, "an image is of the present posted before it, with its time");
    drawn(images, 1, 750);  // seen drawn after its image was taken: nothing to it
    posted(images, 2, 16000);
    drawn(images, 2, 16800);
    posted(images, 3, 33000);
    check(image(images, 16750, &time) == 2 && time == 1002,
          "one taken after the next present was posted, and queued before, is the earlier one's");
    check(image(images, 33900) == 3 && images.waiting() == 0, "and the next image the next present's");
    posted(images, 4, 50000);
    check(image(images, 49000) == 0 && images.waiting() == 1, "an image queued before its present was noted is no swap's");
    check(image(images, 50800) == 4, "and leaves the present its own image");
    posted(images, 5, 66000);
    images.refused(5);
    posted(images, 6, 82000);
    check(image(images, 82700) == 6, "a refused present makes no image");
  }

  // The device says a picture is drawn and then queues the image, so with the next present
  // posted at once the image's time falls after that present's: it is still the earlier one's,
  // which has not had its image, and the image after it is the later one's. (The times of two
  // such images on a Pixel 9.)
  {
    SwapImages images;
    uint64_t time = 0;
    posted(images, 1, 0);
    drawn(images, 1, 440);
    posted(images, 2, 449);
    check(image(images, 451, &time) == 1 && time == 1001,
          "an image queued 2 us after the next present was posted is the present's that was seen drawn before");
    drawn(images, 2, 990);
    check(image(images, 1022, &time) == 2 && time == 1002 && images.waiting() == 0,
          "and the image after it is the later present's");
    posted(images, 3, 20000);
    drawn(images, 3, 22600);
    posted(images, 4, 22629);
    check(image(images, 23166, &time) == 3 && time == 1003, "as is one queued half a millisecond after it");
    drawn(images, 4, 24300);
    check(image(images, 24329, &time) == 4 && time == 1004 && images.waiting() == 0, "with the next image the next present's");
  }

  // A present seen drawn whose image is never taken is passed over by an image queued too long
  // after it was seen drawn to be its own.
  {
    SwapImages images;
    uint64_t time = 0;
    posted(images, 1, 0);
    drawn(images, 1, 700);
    posted(images, 2, 16000);
    check(image(images, 16800, &time) == 2 && time == 1002 && images.waiting() == 0,
          "an image queued long after a present was seen drawn is the next present's");
    // The same with the next present posted at once: its image cannot be told from the late one
    // of the present before, and is taken for that one's; the present left waiting is passed
    // over in its turn.
    posted(images, 3, 30000);
    drawn(images, 3, 30700);
    posted(images, 4, 30800);
    drawn(images, 4, 31500);
    check(image(images, 31550) == 3 && images.waiting() == 1,
          "within the time a late image may take, an image is the earlier present's");
    posted(images, 5, 46000);
    check(image(images, 46800, &time) == 5 && time == 1005 && images.waiting() == 0,
          "and the present left waiting is passed over by the next image");
  }

  // A present whose wait gave up, and whose image comes after the next present was posted: that
  // image is taken for neither's, and the next one is the later present's.
  {
    SwapImages images;
    uint64_t time = 9;
    gave_up(images, 1, 0);
    posted(images, 2, 60000);
    check(none(images, 60500), "a late image after the next present was posted is no swap's, with no time");
    drawn(images, 2, 61150);
    check(image(images, 61200, &time) == 2 && time == 1002, "the image after it is the later present's, with its own time");
    check(images.waiting() == 0, "and nothing is left waiting");
  }

  // The same present, never drawn at all: the image that comes is the next present's, which
  // cannot be told from the late one, so it is no swap's either; the one after is told again.
  {
    SwapImages images;
    gave_up(images, 1, 0);
    posted(images, 2, 60000);
    check(none(images, 60700), "an image that may be the present's that gave up is no swap's");
    drawn(images, 2, 60650);
    posted(images, 3, 76000);
    check(image(images, 76700) == 3 && images.waiting() == 0, "the present after it is told by its image again");
  }

  // A present that gave up but whose image comes before the next is posted is still its own.
  {
    SwapImages images;
    gave_up(images, 1, 0);
    check(image(images, 55000) == 1, "a late image with no present after it is its own present's");
    gave_up(images, 2, 60000);
    posted(images, 3, 120000);
    check(image(images, 110000) == 2, "as is one queued before the next present was posted");
    check(image(images, 120700) == 3, "and the next present's image is then its own");
  }

  // Two presents that gave up in a row, the images of all three queued after the third was
  // posted: neither late image is the third's, which keeps its own.
  {
    SwapImages images;
    uint64_t time = 0;
    gave_up(images, 1, 0);
    gave_up(images, 2, 60000);
    posted(images, 3, 120000);
    check(none(images, 120300), "after two presents gave up, the first image is no swap's");
    check(none(images, 120600) && images.waiting() == 1, "nor is the second: it may be the second's that gave up");
    drawn(images, 3, 120850);
    check(image(images, 120900, &time) == 3 && time == 1003, "the third image is the third present's, with its time");
    check(images.waiting() == 0, "and nothing is left waiting");
  }

  // The same two, of which only the second drew, late: two images, the later present's last.
  {
    SwapImages images;
    gave_up(images, 1, 0);
    gave_up(images, 2, 60000);
    posted(images, 3, 120000);
    check(none(images, 120300), "with one of the two drawn late, its image is no swap's");
    check(none(images, 120900), "nor is the third present's own, which may be the other's late one");
    drawn(images, 3, 120850);
    posted(images, 4, 136000);
    check(image(images, 136700) == 4 && images.waiting() == 0, "the present after them is told by its image again");
  }

  // The same two, neither ever drawn: one image is not told, and the next is.
  {
    SwapImages images;
    gave_up(images, 1, 0);
    gave_up(images, 2, 60000);
    posted(images, 3, 120000);
    check(none(images, 120900), "with neither drawn, the third present's image is no swap's");
    drawn(images, 3, 120850);
    posted(images, 4, 136000);
    check(image(images, 136700) == 4 && images.waiting() == 0, "and the next present is told by its image");
  }

  // Presents that gave up with one between them that did not.
  {
    SwapImages images;
    gave_up(images, 1, 0);
    posted(images, 2, 60000);
    check(none(images, 60700), "an image that may be the earlier present's late one is no swap's");
    drawn(images, 2, 60650);
    gave_up(images, 3, 80000);
    posted(images, 4, 140000);
    check(none(images, 140300) && images.waiting() == 1, "one that may be the later one's that gave up is no swap's");
    drawn(images, 4, 140850);
    check(image(images, 140900) == 4, "and the image after it is the last present's");
  }
  {
    SwapImages images;
    gave_up(images, 1, 0);
    posted(images, 2, 60000);
    drawn(images, 2, 60700);
    posted(images, 3, 80000);
    check(image(images, 80700) == 3 && images.waiting() == 0,
          "a present seen drawn long before an image was queued rules out those before it too");
  }

  // More presents giving up in a row than are kept: the images of those forgotten are counted,
  // and none of them is the last present's.
  {
    SwapImages images;
    uint64_t time = 0;
    for (uint32_t swap = 1; swap <= 18; ++swap) gave_up(images, swap, swap * 60000);
    posted(images, 19, 19 * 60000);
    check(images.waiting() == 16, "no more presents are kept than sixteen");
    bool all_none = true;
    for (int late = 0; late < 18; ++late) all_none = none(images, 19 * 60000 + 100 + late * 10) && all_none;
    check(all_none, "the late images of eighteen presents that gave up are no swap's, though three are kept no longer");
    drawn(images, 19, 19 * 60000 + 650);
    check(image(images, 19 * 60000 + 700, &time) == 19 && time == 1019, "and the image after them is the last present's");
  }
  {
    SwapImages images;
    for (uint32_t swap = 1; swap <= 18; ++swap) gave_up(images, swap, swap * 60000);
    posted(images, 19, 19 * 60000);
    check(none(images, 19 * 60000 + 700), "after as many that drew nothing, the last present's image is no swap's");
    drawn(images, 19, 19 * 60000 + 650);
    posted(images, 20, 20 * 60000);
    check(image(images, 20 * 60000 + 700) == 20 && images.waiting() == 0, "and the next present is told by its image");
  }
  {
    SwapImages images;
    for (uint32_t swap = 1; swap <= 17; ++swap) gave_up(images, swap, swap * 60000);
    check(none(images, 30000), "an image queued before every present kept is no swap's");
    check(images.waiting() == 16, "and takes none of them");
  }

  // Marking a present whose image already came, or one never noted, changes nothing.
  {
    SwapImages images;
    posted(images, 1, 0);
    check(image(images, 700) == 1, "an image in time");
    images.undrawn(1);
    images.undrawn(7);
    drawn(images, 1, 800);
    drawn(images, 8, 800);
    posted(images, 2, 60000);
    check(image(images, 60700) == 2, "a present marked after its image came is not in the way of the next");
  }

  // An image whose time is not of the presents' clock: nothing says when it was queued. The
  // oldest present still awaited is given as shown, with no time.
  {
    SwapImages images;
    uint64_t not_before = 9;
    bool by_time = true;
    posted(images, 1, 0);
    posted(images, 2, 16000);
    check(images.image(0, kStart + 20000 * kUs, &not_before, &by_time) == 1 && !by_time && not_before == 0,
          "with no time to go by, the earlier present is given as shown, with no time");
    not_before = 9, by_time = true;
    check(images.image(kStart + 3600000000LL * kUs, kStart + 21000 * kUs, &not_before, &by_time) == 2 && !by_time &&
              not_before == 0,
          "then the later one, the same");
    gave_up(images, 3, 33000);
    posted(images, 4, 90000);
    check(images.image(0, kStart + 95000 * kUs, &not_before, &by_time) == 3 && !by_time && not_before == 0,
          "as is one that gave up, in its turn");
    check(images.image(0, kStart + 96000 * kUs, &not_before, &by_time) == 4 && !by_time && images.waiting() == 0,
          "and the one after it");
    for (uint32_t swap = 5; swap <= 8; ++swap) posted(images, swap, 100000 + swap * 1000);
    check(images.image(0, kStart + 120000 * kUs, &not_before, &by_time) == 7 && !by_time && images.waiting() == 1,
          "no more than one present waits behind the newest");
    check(image(images, 125000, &not_before) == 8 && not_before == 1008 && images.waiting() == 0,
          "and an image of the presents' clock after it is its present's again, with its time");
  }

  // No more presents are kept than could wait for an image.
  {
    SwapImages images;
    for (uint32_t swap = 1; swap <= 40; ++swap) {
      posted(images, swap, swap * 16000);
      if (swap < 40) drawn(images, swap, swap * 16000 + 700);
    }
    check(images.waiting() == 16, "presents whose images never come are not kept for ever");
    check(image(images, 40 * 16000 + 700) == 40 && images.waiting() == 0, "and the newest is still told");
  }

  printf("%s\n", failures ? "FAILED" : "done");
  return failures ? 1 : 0;
}
