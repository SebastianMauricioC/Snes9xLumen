/****************************************************************************
 * Snes9x Lumen
 *
 * gamemeta.h
 *
 * Game information (developer, publisher, year, genre, players) from the
 * libretro database (GitHub), matched by the ROM's CRC32. One download for
 * the whole system, kept on the SD card in a small file.
 ***************************************************************************/

#ifndef _GAMEMETA_H_
#define _GAMEMETA_H_

#include <gctypes.h>

struct GameMeta
{
	char developer[48];
	char publisher[48];
	char genre[32];
	int year;      // 0 unknown
	int players;   // 0 unknown
};

// CRC32 of the ROM data (copier header removed), as the databases list it.
u32 Meta_CRC32(const u8 *data, u32 size);

// Is there a downloaded database on the card?
bool Meta_HaveCache();

// The game with that CRC in the downloaded database.
bool Meta_Lookup(u32 crc, GameMeta &out);

// Downloads the database and saves it. Shows its own progress and errors.
bool Meta_Download();

#endif
