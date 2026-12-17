// SPDX-License-Identifier: GPL-3.0-or-later

// Whose image is whose: the swap whose present made each image the window queues.
//
// The display tells the guest when each swap's picture was on the glass and sends each frame's
// time ahead of it (display_out.hpp), so it has to know which present an image is of. Nothing
// names it: the device draws the window's picture for a present and queues the image, and the
// image carries only the time it was queued at, on the clock the presents are noted by. So the
// presents' order and those times tell.
//
// Presents come one at a time, each waiting for its picture before the next is posted, and
// each one drawn queues one image, in their order. So an image is of a present posted before it
// was queued, and of the earliest of those that still has its image to come.
//
// A present that saw its picture drawn (drawn) has one to come until it is taken, but not for
// long: the device says a picture is drawn as its draw is scheduled and queues the image then.
// An image queued more than kDrawnLead after a present was seen drawn is not that present's,
// whose own was queued before (and never taken, if the present still waits), nor is it any
// earlier present's. The image's time alone does not say as much. Where the next present
// follows at once, the image of the one before can be queued after it was posted. **Measured**
// on a Pixel 9 with an iPhone guest (2026-12-16, three boots of some 4650 images each): an
// image is queued within 0.1 ms of its present being seen drawn as a rule, before or after,
// more than 0.5 ms after for one in 140, and 2.9 ms after at the most; and in five boots none
// to two images a boot were queued after the next present was posted, by 2 us, 16 us and 0.5 ms
// where that was timed.
//
// A present whose wait gave up (undrawn) may have an image to come or not: its picture may
// still be drawn, and its image queued after any number of later presents were posted, or
// never. So the presents that may have made an image are those that may have none to come,
// from the earliest still waiting, and the first after them that has one for certain. Where
// that is one present, the image is its. Where it is more, the image is given to none of them:
// it goes to the screen as no swap's, with no time. The earliest of them is then done with,
// since it made this image or makes none (a later one's has come). The others stay in
// question, the one that had an image to come for certain as well, since this may have been
// it: until an image comes that only one present can have made, or one queued too long after
// they were seen drawn to be theirs. Where presents are a refresh or more apart that is the
// next image, so a present that gave up costs one image its swap, and several in a row as
// many; and no image is given a swap that the order and the times leave another's. (A swap the
// screen never tells of is nothing new to the guest; a wrong time would be.)
//
// This goes by every image the window queues, shown or not: the display gives each one it
// takes (display_out.hpp). One it never takes leaves its present waiting until an image is
// queued too long after that present was seen drawn, which the next one is, but for one that
// follows within kDrawnLead.
//
// An image whose time cannot be one of the presents' clock says nothing of when it was
// queued. The oldest present still awaited is then given as one shown and no more (`*by_time`
// false), with no time for its frame: the display reports its swap with no time of the
// screen's, so that swaps go on being reported where no image's time can be gone by.
//
// Plain C++ with nothing of Android's, so its test builds it alone
// (tests/host/swapimagestest.cpp). Every time is CLOCK_MONOTONIC nanoseconds. Not locked: the
// display's lock is held around it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>

class SwapImages {
 public:
  // A present of swap `swap` is posted at `now_ns`. `not_before_ns`: the time the screen is not
  // to show its frame before (0: none).
  void posted(uint32_t swap, int64_t now_ns, uint64_t not_before_ns) {
    presents_.push_back({swap, now_ns, not_before_ns, 0, false});
    if (presents_.size() > kKept) {
      // One that gave up may make its image after it is forgotten, so it is counted.
      if (presents_.front().unsure) ++forgotten_;
      presents_.pop_front();
    }
  }

  // The present of `swap` makes no image: the device refused it.
  void refused(uint32_t swap) {
    for (auto it = presents_.begin(); it != presents_.end(); ++it)
      if (it->swap == swap) {
        presents_.erase(it);
        break;
      }
  }

  // The present of `swap` saw its picture drawn, at `now_ns`: its image is queued about now.
  void drawn(uint32_t swap, int64_t now_ns) {
    for (Present& present : presents_)
      if (present.swap == swap) present.drawn_ns = now_ns;
  }

  // The present of `swap` was not seen drawn for as long as it was waited for: its image may
  // come yet, after presents posted later, or never.
  void undrawn(uint32_t swap) {
    for (Present& present : presents_)
      if (present.swap == swap) present.unsure = true;
  }

  // The swap of the image queued at `queued_ns`, taken now, at `now_ns`, and through
  // `*not_before_ns` the time its present gave for the frame (0: none). `*by_time`: whether the
  // image's time is one to go by. Where it is, the swap is the one whose present made the
  // image, or 0: no present noted made it, or more than one may have. Where it is not, the swap
  // is the oldest one still awaited (0: none is), no more than one of them waiting behind the
  // newest: one to report as shown, with no time.
  uint32_t image(int64_t queued_ns, int64_t now_ns, uint64_t* not_before_ns, bool* by_time) {
    *not_before_ns = 0;
    *by_time = presents_.empty() ||
               (queued_ns >= presents_.front().posted_ns - 1000000000LL && queued_ns <= now_ns);
    size_t posted = 0;  // the first `posted` presents may have made the image, by its time
    if (*by_time) {
      // Those posted before it was queued.
      while (posted < presents_.size() && presents_[posted].posted_ns <= queued_ns) ++posted;
      // Not those up to the last whose picture was seen drawn too long before.
      size_t before = 0;
      for (size_t i = 0; i < posted; ++i)
        if (presents_[i].drawn_ns && queued_ns - presents_[i].drawn_ns > kDrawnLead) before = i + 1;
      if (before) {
        presents_.erase(presents_.begin(), presents_.begin() + static_cast<std::ptrdiff_t>(before));
        posted -= before;
        forgotten_ = 0;
      }
      if (posted == 0) {
        // One of a present no longer kept, or of none noted.
        if (forgotten_) --forgotten_;
        return 0;
      }
    } else {
      while (presents_.size() > 2) presents_.pop_front();
      posted = presents_.size();
    }
    // By their order: those that may have none to come, and the first that has one for certain.
    size_t may = 0;
    while (may < posted && presents_[may].unsure) ++may;
    if (may < posted) ++may;
    const bool one = may == 1 && !(*by_time && forgotten_);
    const uint32_t swap = presents_.front().swap;
    const uint64_t time = presents_.front().not_before_ns;
    // The earliest is done with, where it is one that is kept.
    if (*by_time && !one && forgotten_) {
      --forgotten_;
    } else {
      presents_.pop_front();
      --may;
    }
    // The image may have been any of the others'.
    if (!one)
      for (size_t i = 0; i < may; ++i) presents_[i].unsure = true;
    if (!*by_time) return swap;
    if (!one) return 0;
    *not_before_ns = time;
    return swap;
  }

  // How many presents wait for their images.
  size_t waiting() const { return presents_.size(); }

 private:
  struct Present {
    uint32_t swap;
    int64_t posted_ns;
    uint64_t not_before_ns;
    int64_t drawn_ns;  // when its picture was seen drawn (0: not, or not yet)
    bool unsure;       // it may have no image to come: it gave up (undrawn), or one that came may have been its
  };
  static constexpr size_t kKept = 16;
  // How long after a present is seen drawn its image may still be queued: twice the longest
  // measured (see above), and under the time from one present seen drawn to the next one's
  // image at 120 Hz, so that a present whose image is never taken is passed over by the next.
  static constexpr int64_t kDrawnLead = 6000000;
  std::deque<Present> presents_;  // those whose images may come yet, oldest first
  uint32_t forgotten_ = 0;        // those kept no longer that may have one to come, less the images since
};
