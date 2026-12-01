/****************************************************************************
 * Snes9x Lumen
 *
 * coverdownload.h
 *
 * Downloads box covers from the libretro thumbnails (GitHub) into the
 * covers folder, matched by ROM name.
 ***************************************************************************/

#ifndef _COVERDOWNLOAD_H_
#define _COVERDOWNLOAD_H_

// Cover of the selected game (wholeFolder false) or of every game of the
// current folder without one. Shows its own progress and messages.
// Returns true when at least one cover was saved.
bool DownloadCovers(bool wholeFolder);

#endif
