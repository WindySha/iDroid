// SPDX-License-Identifier: GPL-3.0-or-later

// Whose image is whose: the swap whose present made each image the window queues.
//
// The display tells the guest when each swap's picture was on the glass and sends each frame's
// time ahead of it (display_out.hpp), so it has to know which present an image is of. Nothing
// names it: the device draws the window's picture for a present and queues the image, and the
// image carries only the time it was queued at, on the clock the presents are noted by. So the
// presents' order and those times tell, and an image they leave to more than one present is
// told of with no time.
//
// What is certain of an image:
//
// - Presents come one at a time, each waiting for its picture before the next is posted, and
//   their images come in their order, one for a present at most.
// - An image is of a present posted before it was queued.
// - An image is not of a present before one that was seen drawn (drawn) before it was queued.
//   The device draws the window's frames one after another, each to its end: the frame's draw
//   committed and scheduled, and then its image queued (reims-vgpu's
//   rt_platform/swapchain.rs, "Each frame, in rt's order"). It says a present's picture is
//   drawn from within that present's frame or after it (gpu/patches/reims-vgpu, "The window's
//   draw says which display image it read"). So when a present is seen drawn, the image of
//   every present before it has been queued, or never will be.
//
// And a present whose picture is drawn queues its image, short of the window's own present
// failing. So an image is of the earliest present that still has its image to come, of those
// posted before it was queued and not before one seen drawn by then. How long before the image
// a present was seen drawn rules no present in or out: a frame held up between its draw and
// its image is that present's all the same.
//
// Some presents may have no image to come:
//
// - One whose wait gave up (undrawn). Its picture may still be drawn, and its image queued
//   after any number of later presents were posted, or never.
// - One seen drawn more than kDrawnLead before the image at hand was queued. The device queues
//   an image as it says the picture is drawn. **Measured** on a Pixel 9 with an iPhone guest
//   (2026-12-16, three boots of some 4650 images each): five images in six are queued after
//   their present was seen drawn, by under 0.1 ms as a rule, by more than 0.5 ms for one in
//   140 and by 2.9 ms at the most (4.0 ms in a boot of the day after), and the rest up to
//   some 0.5 ms before; and in five boots none to two images a boot were queued after the
//   next present was posted, by 2 us, 16 us and 0.5 ms where that was timed. So an image that
//   late is its present's, held up, or that present's never came (the window's present failed
//   after its draw) and this is the next one's, queued before the host saw that one drawn.
// - One an earlier image left in question (below).
//
// The presents that may have made an image are then those that may have none to come, from
// the earliest still waiting, and the first after them that has one for certain. Where that is
// one present, the image is its (`*sure`). Where it is more, nothing says which. The image is
// then told of as the earliest's, as one shown and no more: no time is given for its frame and
// none of the screen's is told of it. That present is done with, since it made this image or
// makes none (a later one's has come), and the others stay in question, the one that had an
// image to come for certain as well, since this may have been it: until an image comes that
// one present alone can have made. That is the next image where it is queued after its own
// present was seen drawn, or before the present after that one is posted. (A swap told of with
// no time is told of as every swap was before the screen's times were; a wrong time would be
// new.)
//
// What is left: an image that never comes, the next present posted at once, and that
// present's image queued before the host saw it drawn and within kDrawnLead of the first
// being seen drawn. That image is taken for the first present's, and the one after it is told
// right or with no time. It takes the window's own present failing in the one case in some
// thousands where presents follow at once; no boot here, at the wait as it is, showed a
// present seen drawn whose image did not come.
//
// No more than kKept presents are kept. One dropped may make its image yet, so it is counted,
// and an image that may be such a one's is given no swap, there being none to name.
//
// This goes by every image the window queues, shown or not: the display gives each one it
// takes (display_out.hpp).
//
// An image whose time cannot be one of the presents' clock says nothing of when it was
// queued, so the order alone tells: it is told of as the earliest present's still awaited, as
// one shown and no more, and the others it may have been of stay in question, as above.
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
      // It may make its image yet, so it is counted: until that many images have come, or one
      // that is not theirs (image).
      ++forgotten_;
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

  // The present of `swap` saw its picture drawn, at `now_ns`: its image is queued about now,
  // and the image of every present before it has been.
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

  // The swap to tell of for the image queued at `queued_ns` and taken now, at `now_ns` (0:
  // none, the image being of no present kept). `*sure`: whether the image is that swap's
  // present's for certain. Where it is, `*not_before_ns` is the time the present gave for its
  // frame (0: none), and the screen's time of the frame is the swap's. Where it is not, the
  // swap is the earliest the image may be of: one to tell of as shown, with no time.
  uint32_t image(int64_t queued_ns, int64_t now_ns, uint64_t* not_before_ns, bool* sure) {
    *not_before_ns = 0;
    *sure = false;
    // Whether the image's time is one to go by: of the presents' clock, and not after now.
    const bool timed = presents_.empty() ||
                       (queued_ns >= presents_.front().posted_ns - 1000000000LL && queued_ns <= now_ns);
    size_t posted = presents_.size();  // the first `posted` presents may have made the image
    if (timed) {
      // Those posted before it was queued.
      posted = 0;
      while (posted < presents_.size() && presents_[posted].posted_ns <= queued_ns) ++posted;
      // Not those before the last one seen drawn by then, nor any kept no longer.
      for (size_t i = posted; i-- > 0;)
        if (presents_[i].drawn_ns && presents_[i].drawn_ns <= queued_ns) {
          presents_.erase(presents_.begin(), presents_.begin() + static_cast<std::ptrdiff_t>(i));
          posted -= i;
          forgotten_ = 0;
          break;
        }
    }
    if (posted == 0) {
      // One of a present kept no longer, or of none noted.
      if (forgotten_) --forgotten_;
      return 0;
    }
    // By their order: those that may have none to come, and the first that has one for certain.
    size_t may = 0;
    while (may < posted && (presents_[may].unsure || (timed && late(presents_[may], queued_ns)))) ++may;
    if (may < posted) ++may;
    if (forgotten_) {
      // It may be one's that is kept no longer, the earliest of all: there is no swap to name.
      --forgotten_;
      for (size_t i = 0; i < may; ++i) presents_[i].unsure = true;
      return 0;
    }
    const uint32_t swap = presents_.front().swap;
    const uint64_t time = presents_.front().not_before_ns;
    // The earliest is done with: it made this image, or makes none.
    presents_.pop_front();
    if (may > 1 || !timed) {
      // The image may have been any of the others'.
      for (size_t i = 0; i + 1 < may; ++i) presents_[i].unsure = true;
      return swap;
    }
    *sure = true;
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
  // Whether an image queued at `queued_ns` comes later than the present's own is looked for.
  static bool late(const Present& present, int64_t queued_ns) {
    return present.drawn_ns && queued_ns - present.drawn_ns > kDrawnLead;
  }
  static constexpr size_t kKept = 16;
  // How long after a present is seen drawn its image is looked for: twice the longest measured
  // (see above). A later one may be its present's, held up, and is not taken for it for
  // certain where another present may have made it.
  static constexpr int64_t kDrawnLead = 6000000;
  std::deque<Present> presents_;  // those whose images may come yet, oldest first
  uint32_t forgotten_ = 0;        // those kept no longer that may have one to come, less the images since
};
