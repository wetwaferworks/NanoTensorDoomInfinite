/* build_stamp.h: the build identification the interactive
   front ends draw into the status bar (JD's version
   discipline, in-game: any screenshot or video names its
   own build). Presentation only; the headless front ends
   never read it, so it cannot reach the event log.
 *
 * The value names the source commit the shipped binaries
 * were built from. When a build is delivered, the stamp is
 * set to that commit and the binaries rebuilt from it land
 * in the following commit, together with the stamp change
 * itself. */
#ifndef BUILD_STAMP_H
#define BUILD_STAMP_H

#define BUILD_STAMP "64F14F4"

#endif
