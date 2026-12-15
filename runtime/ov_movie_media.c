// movie::MediaData for Super Mario Galaxy 2, which imports the movie library from the multimedia module (not loaded)
// instead of linking it as Bananza does (ov_movie.c). The game builds a global MediaData at boot (main+0x54f40); its
// movie player (main+0x62b000, Hagi) fills others only from an Extractor, and the base game has no movie files. So a
// MediaData here is an empty dictionary: 16 bytes (what its callers reserve on the stack) that every Find* misses.
// ponytail: an empty dictionary; a real key/value store comes with the Extractor, when a movie plays (plan F4).
#include <string.h>

#include "host.h"

static void ov_media_init(Cpu *c) { memset(arg_p(c, 0), 0, 16); }
static void ov_media_nothing(Cpu *c) { (void)c; }
static void ov_media_find(Cpu *c) { ret_x(c, 0); }

HOST_OVERRIDE("_ZN5movie9MediaDataC1Ev", ov_media_init);
HOST_OVERRIDE("_ZN5movie9MediaDataD1Ev", ov_media_nothing);
HOST_OVERRIDE("_ZN5movie9MediaData5ClearEv", ov_media_nothing);
HOST_OVERRIDE("_ZNK5movie9MediaData10FindStringEPKcPS2_", ov_media_find);
HOST_OVERRIDE("_ZNK5movie9MediaData9FindInt32EPKcPi", ov_media_find);
HOST_OVERRIDE("_ZNK5movie9MediaData9FindInt64EPKcPl", ov_media_find);
// void SetAllocator(alloc, free, realloc, void *user): the library's own allocations; there is no library here.
HOST_OVERRIDE("_ZN5movie12SetAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", ov_media_nothing);
