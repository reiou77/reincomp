// Apply the pinned Bunker modules to the selected APK's code before lifting it
// (build/native_release.py for Windows, build/linux_player/build_game_assembly.py for Linux).
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "camera_edge.h"
#include "gimmick_capacity.h"
#include "remain_days.h"
#include "text_buffer.h"
#include "game_region.h"

#ifdef REINCOMP_JP
int bunker_game_japanese = 1;
#else
int bunker_game_japanese = 0;
#endif

static int write_word(uint32_t *at, uint32_t value) {
    *at = value;
    return 0;
}

#ifdef _WIN32
#define BUNKER_EXPORT __declspec(dllexport)
#else
#define BUNKER_EXPORT __attribute__((visibility("default")))
#endif

BUNKER_EXPORT const char *apply_bunker_library_patches(uint8_t *image) {
    // The Japanese client has no IronSource roulette entry.
    static const uint32_t roulette[] = {0xa9be4ff4, 0xa9017bfd, 0x910043fd, 0xd00237f4};
    static const uint32_t timetable[] = {0xa9427bfd, 0xa9414ff4, 0xfc4307e8, 0xd65f03c0};
    static const uint32_t changing[] = {0xa9ba6ffc, 0xa90167fa, 0xa9025ff8, 0xa90357f6};
    static const uint32_t entering[] = {0xf81d0ff5, 0xa9014ff4, 0xa9027bfd, 0x910083fd};
    if (!bunker_game_japanese && memcmp(image + 0x3291fb4, roulette, sizeof roulette)) return "Special Gift Roulette";
    if (memcmp(image + game_rva(0x2b01f88), timetable, sizeof timetable)) return "Guerrilla timetable";
    if (memcmp(image + game_rva(0x3a0ecf8), changing, sizeof changing)) return "story state change";
    if (memcmp(image + game_rva(0x363082c), entering, sizeof entering)) return "story collision";
    // LibrarySecretReportPresenter.ChangeSelectSeason supplies the starting
    // row to RecycleListSetup.Setup. Its -1 sentinel reuses the old season's
    // position even though the new list opens at the top. Start at row zero.
    const uint32_t report_setup[] = {0x12800002, 0xaa1f03e3, 0xaa1f03e5, bunker_game_japanese ? 0x941838ef : 0x940c3d98};
    uint8_t *report = image + (bunker_game_japanese ? 0x2da827c : 0x2dc6d50);
    if (memcmp(report, report_setup, sizeof report_setup)) return "Hidden Stories season list";
    write_word((uint32_t *)report, 0x2a1f03e2); // mov w2, wzr
    if (text_buffer_fix(image, write_word)) return "ArtStringBuilder capacity";
    if (remain_days_cap(image, write_word)) return "remaining days";
    if (gimmick_capacity_raise(image, write_word)) return "world map gimmick capacity";
    if (camera_edge_fix(image, write_word)) return "widescreen story camera";
    return NULL;
}
