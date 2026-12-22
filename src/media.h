#pragma once

#define SD_ROOT "sdmc:/3ds/Deckwalk/"
#if defined(BUNDLED_MEDIA) && defined(__3DS__)
#define MEDIA_ROOT "romfs:/"
#elif defined(BUNDLED_MEDIA)
#define MEDIA_ROOT "./"
#else
#define MEDIA_ROOT SD_ROOT
#endif
