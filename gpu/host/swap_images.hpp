// SPDX-License-Identifier: GPL-3.0-or-later

// Whose image is whose: the swap whose present made each image the window queues.
//
// The display tells the guest when each swap's picture was on the glass and sends each frame's
// time ahead of it (display_out.hpp), so it has to know which present an image is of. Nothing
// names it: the device draws the window's picture for a present and queues the image, and the
// image carries only the time it was queued at, on the clock the presents are noted by. So the
// times tell.
//
// Presents come one at a time, each waiting for its picture before the next is posted, and each
// one drawn queues one image, in their order. An image is then of the last present posted before
// it was queued, and a present before that one whose image has not come made none.
//
// A present whose wait gave up breaks that (undrawn): its picture may still be drawn, and its
// image queued after the next present was posted. An image that may be such a one is taken for
// neither present's. It goes to the screen as no swap's, with no time, and the present that gave
// up is forgotten, so the image after it is the later present's again. (Had the present that
// gave up drawn nothing, that image was the later present's own, and its swap is told of no
// more: a swap the screen never tells of is nothing new to the guest, a wrong time would be.)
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
    presents_.push_back({swap, now_ns, not_before_ns, false});
    if (presents_.size() > kKept) presents_.pop_front();
  }

  // The present of `swap` makes no image: the device refused it.
  void refused(uint32_t swap) {
    for (auto it = presents_.begin(); it != presents_.end(); ++it)
      if (it->swap == swap) {
        presents_.erase(it);
        break;
      }
  }

  // The present of `swap` was not seen drawn for as long as it was waited for: its image may
  // come yet, after presents posted later.
  void undrawn(uint32_t swap) {
    for (Present& present : presents_)
      if (present.swap == swap) present.undrawn = true;
  }

  // The swap whose present made the image queued at `queued_ns`, taken now, at `now_ns`: 0
  // where none is known, or where it may be either of two. `*not_before_ns`: the time its
  // present gave for the frame (0: none). A queued time that cannot be one of the presents'
  // clock is not gone by; then the presents are taken in their order, no more than one of them
  // waiting for its image, and after one that gave up none of those posted so far is told:
  // nothing says which of their images are still to come.
  uint32_t image(int64_t queued_ns, int64_t now_ns, uint64_t* not_before_ns) {
    *not_before_ns = 0;
    if (presents_.empty()) return 0;
    const bool timed = queued_ns >= presents_.front().posted_ns - 1000000000LL && queued_ns <= now_ns;
    bool either = false;  // a present that gave up was passed over: the image may be its
    while (presents_.size() > 1 && (timed ? presents_[1].posted_ns <= queued_ns : presents_.size() > 2)) {
      either = either || presents_.front().undrawn;
      presents_.pop_front();
    }
    if (timed && presents_.front().posted_ns > queued_ns) return 0;  // an image of a present not noted
    if (!timed && presents_.size() > 1 && presents_.front().undrawn) {
      presents_.clear();
      return 0;
    }
    if (either) return 0;
    const uint32_t swap = presents_.front().swap;
    *not_before_ns = presents_.front().not_before_ns;
    presents_.pop_front();
    return swap;
  }

  // How many presents wait for their images.
  size_t waiting() const { return presents_.size(); }

 private:
  struct Present {
    uint32_t swap;
    int64_t posted_ns;
    uint64_t not_before_ns;
    bool undrawn;
  };
  static constexpr size_t kKept = 16;
  std::deque<Present> presents_;  // those whose images have yet to come, oldest first
};
