/* Load real staged settings before engine discovery. Run in a temporary directory. */
#include <assert.h>
#include <stdio.h>
#include "controller_actions.c"
#include "battle_mods.h"
#include "free_cam.h"

static void *unavailable(const char *name) {
    (void)name;
    return NULL;
}

static void write_config(const char *name, const char *text) {
    FILE *file = fopen(name,"w");
    assert(file);
    assert(fputs(text,file) >= 0);
    assert(!fclose(file));
}

static void load_config(void) {
    bunker_startup_load("./skip_startup.conf");
    // The API resolver deliberately reports no Unity engine in this test.
    assert(battle_mods_init(unavailable,NULL,"./battle_mods.conf") == -1);
    assert(free_cam_init(unavailable,NULL,"./free_cam.conf",0) == -1);
}

int main(void) {
    write_config("battle_mods.conf","no_death=off\none_hit=on\nstory=off\nzero_cooldown=off\n");
    write_config("external-player.conf",
        "skipStartup=1\nskipMamaNews=1\nhideRewardCounts=1\nhideRoulette=1\n"
        "noDeath=1\noneHit=0\nstoryBattles=1\nfreeCamera=1\nfollow.distance=425\n");
    load_config();
    assert(startup.splash && startup.movies && startup.news && startup.hide_counts && startup.hide_roulette);
    assert(external_follow_available());
    BattleMods now=battle_mods_get();
    assert(now.no_death && !now.one_hit && now.story && !now.zero_cooldown);
    now.zero_cooldown=1;
    battle_mods_set(now);
    // The player changed a switch the pack did not own.
    BattleMods own;
    battle_mods_load("./battle_mods.conf",&own);
    assert(!own.no_death && own.one_hit && !own.story && own.zero_cooldown);
    now.story=0;
    battle_mods_set(now);
    assert(!battle_mods_get().story);
    load_config();
    assert(battle_mods_get().story);
    write_config("skip_startup.conf","enabled=on\nhide_roulette=on\n");
    write_config("external-player.conf","skipStartup=0\nhideRewardCounts=1\n");
    load_config();
    assert(!external_follow_available());
    assert(!startup.splash && !startup.movies && !startup.news && startup.hide_counts && startup.hide_roulette);
    assert(!remove("external-player.conf"));
    load_config();
    now=battle_mods_get();
    assert(!now.no_death && now.one_hit && !now.story && now.zero_cooldown);
    assert(startup.splash && startup.movies && !startup.news && !startup.hide_counts && startup.hide_roulette);
    puts("PASS startup, optional profile and battle menu preference isolation");
}
