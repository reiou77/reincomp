"""Build a separate, configurable, data-only example for each supported Bunker setting."""
import argparse
import json
from pathlib import Path
import re
import tempfile

import mod_pack
from external_mods import effects


HELP = {
    "staminaFree": "Play without spending stamina.",
    "unlimitedDailyPlays": "Play daily quests again without counting clears toward the daily limit.",
    "freeSkips": "Skip eligible quests without spending skip tickets.",
    "staminaItemsToGold": "Receive gold when the game awards a stamina item.",
    "ticketsToGems": "Receive free gems when the game awards a premium summon ticket.",
    "shopUnlimited": "Keep restocking shop items available. Lifetime limits still apply.",
    "lostItemGems": "Receive gems when collecting Lost Items.",
    "noDuplicateFourStar": "Prefer missing four-star rewards from the same summon pool.",
    "pityRewards": "Exchange sets of 100 summon medals for the built-in gift box reward.",
    "storyFriends": "Include characters from the story among friends and Arena opponents.",
    "weaknessOnly": "Reduce damage for attacks without an elemental advantage.",
    "slowSkills": "Increase recharge times on eligible player skills.",
    "rewardMultiplier": "Scale eligible quest rewards after the game rolls the drops.",
    "expMultiplier": "Scale quest EXP for the player, characters and costumes.",
    "hardEnemies": "Raise enemy strength in eligible battles. Fixed story parties keep their normal encounters.",
    "storyCharacter": "Pick a costume to stand in for the six main roles. Use this pack or the per-character pack.",
    "storyCharacters": "Choose a costume for each story role. Keep original leaves that role alone. This replaces the whole casting list.",
    "realTimeBattles": "Use real-time combat in supported fights. Restart the game after applying.",
    "skipStartup": "Skip the splash screens and automatic startup movies on launch.",
    "skipMamaNews": "Skip the daily news at startup.",
    "hideRewardCounts": "Hide reward counts on the screens covered by the startup setting.",
    "hideRoulette": "Hide the roulette button. Restart the game after applying.",
    "freeCamera": "In a field, select CAM, press F6 or click both sticks to fly the camera.",
    "noDeath": "Keep the party alive in supported battles. Enable Story Battles for fights outside the Arena.",
    "oneHit": "Finish eligible opponents in one hit. Enable Story Battles for fights outside the Arena.",
    "zeroCooldown": "Ready the party's skills without waiting. Enable Story Battles for fights outside the Arena.",
    "storyBattles": "Extend No Death, One Hit and Zero Cooldown beyond the Arena. Pick at least one of those effects separately.",
}


def example(key):
    title = effects.LABELS[key]
    name = re.sub(r"([A-Z])", r"-\1", key).lower()
    options = {}
    if key == "storyCharacters":
        value = {}
        for actor in (*effects.MAIN, *effects.OTHERS, *effects.SIDE):
            field = f"role-{actor}".replace("--", "-side-")
            options[field] = dict(type="costume", label="{role}", default=0)
            value[str(actor)] = {"option": field}
    else:
        value = {"option": "value"}
        if key == "storyCharacter":
            control = dict(type="costume", label=title, default=0)
        elif key == "hardEnemies":
            levels = {"normal": 1, "half": 1.5, "double": 2, "triple": 3, "five": 5}
            control = dict(type="select", label="Enemy strength", default="half",
                           choices={name: f"×{factor}" for name, factor in levels.items()})
            value["choices"] = levels
        elif key in ("expMultiplier", "rewardMultiplier"):
            control = dict(type="slider", label=title, min=1, max=10, default=2)
        else:
            control = dict(type="toggle", label=title, default=True,
                           help="Off overrides the built-in switch. Disable the pack to use your own preference.")
        options["value"] = control
    return dict(api=1, id="example-" + name, name=title, version="1.0.0", author="re[in]comp",
                description=HELP[key], options=options, effects={key: value})


def build(output):
    with tempfile.TemporaryDirectory() as temp:
        source = Path(temp)
        for key in effects.LABELS:
            spec = example(key)
            (source/"mod.json").write_text(json.dumps(spec, ensure_ascii=False, indent=2) + "\n",
                                           encoding="utf-8", newline="\n")
            name = spec["id"].removeprefix("example-") + ".zip"
            reports = mod_pack.build(source, output/name)
            print(name, "checked on", len(reports), "targets")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="directory for individual importable ZIPs")
    build(parser.parse_args().output)
