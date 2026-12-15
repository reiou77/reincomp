"""Build Global news articles from the playable offers and the English archive."""

from html import escape
import json
from pathlib import Path
import re


GEM = "c_0a0f76549d1cbb9f"
STARS = {3: "c_6d600ab6dd9fa002", 4: "c_c0591a6ed6321ab9"}
WEAPON_TYPES = {1: "1H sword", 2: "spear", 3: "2H sword", 4: "fist", 5: "staff", 6: "gun"}
ELEMENTS = {"dark": 1, "fire": 2, "light": 3, "water": 5, "wind": 6}

# Captions matched to the pinned English news pack. Look up a unique filename
# prefix, not the order of files in the ZIP. These are the original framed
# icons, including the proficiency and affinity badges.
FRAMED = {
    31000: "4da7fd95759ce73e",  # Divergent Attacker
    31004: "8bafc795b793cf67",  # Abstract Captain
    31005: "cef6a22a469bfb8b",  # Fractured Prisoner
    31008: "5377f5060a9ed81e",  # Bloodless Monster
    31009: "8a55040efdd0c48a",  # Lacrima Captain
    32000: "76202087ae75b279",  # Abstract Assassin
    32003: "09224dc8415e30ef",  # Abstract Girl
    32005: "4f451477d83820ad",  # Bloody Gunman
    33000: "611511ec74c29035",  # Abstract Hunter
    33002: "7b1ae9fd26fa8e51",  # Abstract Soldier
    33003: "25c864385e1d5752",  # Bloody Hunter
    33006: "fbb074ad204a5a1f",  # Lacrima Captive
    33009: "a53b559c953921bd",  # Fractured Soldier
    34000: "14e94f6f8d453749",  # Divergent Scanner
    34001: "f05742249df2754b",  # Mechanical Girl
    34003: "1d7a14b7e49fdda9",  # Abstract Exile
    34005: "cf7ba4de73f66c10",  # Abstract Traveler
    34015: "b2ef4ae18b7aaf16",  # Bloody Assassin
    34016: "fcf08e34dde6b658",  # Lacrima Soldier
    35003: "e30caf6e881c5dc9",  # Abstract Prisoner
    35009: "4fcc3d1d5efac85a",  # Bloodless Weapon
    310081: "edd51e29f23f6d40",  # Type-3 Blade
    310111: "261f492c6abcdeee",  # Forbidden Scrapsteel Arm
    310191: "50f7826d62c4f9b0",  # War's Chronicle IV
    310211: "c74e97dce9208436",  # Faulty Greatsword
    310221: "c685668249dd5bc2",  # Bones of Enticement
    310241: "e33c42987ec3227f",  # Trusting Trigger
    320001: "a463544d1265808e",  # Seabone Blade
    320081: "21aca40016f1e3fa",  # Silversnow Fang
    320091: "2aac77b4eebb014a",  # Machine Axe
    320111: "4dcf1ec6a6930ed9",  # Bloodroot Vase
    320141: "b542b6bf6215cc21",  # Woundcloak Gun
    330001: "fe1fca2a99be95d8",  # Wretched Blade
    330011: "a4ced6b2143792b6",  # Blade of Judgment
    330021: "4ca8e24b0e081d6b",  # Three-Wing Sword
    330171: "8b7e84b75d49a138",  # Lightsteel Rod
    330211: "e17f4f07c43e02ae",  # Iron Abandonment
    340001: "3cefd4894966f853",  # Sword of the Titan
    340011: "f0e09416b2b47628",  # Type-4O Sword
    340071: "860625ba375d7fb4",  # Core Half-Pike
    340101: "98b5fe32636346b5",  # Virtuous Treaty
    340121: "45c9c5b2ddbb1075",  # Type-4O Fists
    340161: "d285a757e5c39d96",  # Stratocratic Providence
    340301: "c154bba9bb320504",  # Goldfeather: Wing
    340321: "60e90f9196004024",  # Benevolent Ruination
    350001: "bd2daa10e9a61cdd",  # Tormented Eviscerator
    350061: "a0a207b8f51f216b",  # Antinomy Sword
    350191: "ef7317a0957770f0",  # Si'F-unnumbered
}

# Examples checked against the Global guaranteed slots, not the faces on
# Holiday's illustrations. They are neither the entire pool nor rate-ups.
HOLIDAY = {
    "fire": (310001, 310051, 310081),
    "water": (320001, 320031, 320081),
    "wind": (330001, 330031, 330151),
    "light": (340001, 340101, 340121),
    "dark": (350001, 350051, 350151),
}

def section(title, content):
    return f'<section><h3>{escape(title)}</h3>{content}</section>'


def table(headings, rows, style=""):
    head = "".join(f"<th>{escape(h)}</th>" for h in headings)
    body = "".join("<tr>" + "".join(f"<td>{c}</td>" for c in row) + "</tr>" for row in rows)
    return (f'<div class="information_table {style}"><table><thead><tr>{head}</tr></thead>'
            f'<tbody>{body}</tbody></table></div>')


def panel(key, alt):
    return f'<div class="info-largeimage"><img alt="{escape(alt)}" src="img/{key}.webp"></div>'


def label(text):
    return f'<span class="text-red">{escape(text)}</span>'


def word_list(values, join="and"):
    if len(values) == 1:
        return values[0]
    return ", ".join(values[:-1]) + ("," if len(values) > 2 else "") + f" {join} " + values[-1]


def guarantee(draw, rule):
    if not draw.get("fixed"):
        return ""
    if draw["fixed"] != 1:
        raise ValueError("unknown guaranteed slot count")
    kind, _, affinity = draw.get("guarantee", "").partition(":")
    if kind in ("", "r3w") and draw["stars"] == 3:
        return "At least one ★★★ or higher weapon is guaranteed"
    if kind not in ("r4w", "r4c", "r4") or draw["stars"] != 4:
        raise ValueError(f"unknown guaranteed slot {kind}")
    if kinds := rule.get("guaranteedTypes"):
        item = word_list([WEAPON_TYPES[k] for k in kinds], "or")
    elif kind == "r4c":
        item = "character"
    elif kind == "r4":
        item = "weapon (with or without a character)"
    else:
        item = "weapon"
    element = affinity.title() + " " if affinity else ""
    return f"At least one ★★★★ {element}{item} is guaranteed"


def doubled(rule, index):
    return rule.get("steps") and rule["steps"][index].get("rate") == 2


def validate(rule, offer):
    """Reject a stale or cross-region export before publishing prices."""
    if offer["asset"] != rule["asset"] or offer.get("medal") or not offer["draws"]:
        raise ValueError(f"wrong summon catalog for {rule['asset']}")
    expected = rule.get("featured", {})
    if set(offer.get("costumes", [])) != set(rule.get("selection", expected.get("c", []))):
        raise ValueError(f"wrong character lineup for {rule['asset']}")
    if rule.get("pickup"):
        if not offer.get("weapons"):
            raise ValueError(f"missing elemental lineup for {rule['asset']}")
    elif set(offer.get("weapons", [])) != set(expected.get("w", [])):
        raise ValueError(f"wrong weapon lineup for {rule['asset']}")
    if rule.get("native"):
        # Native offers have no synthetic steps to compare with. These
        # figures and limits are used in the English opening paragraphs.
        expected_draws = {
            70: [(1, 300, 0, 0, None), (10, 3000, 3, 1, None)],
            85: [(10, 1500, 3, 1, None)],
            160: [(10, 3000, 4, 1, 1)],
        }
        observed = [(d["n"], d["price"], d.get("stars", 0), d.get("fixed", 0), d.get("limit"))
                    for d in offer["draws"]]
        if (observed != expected_draws[rule["id"]] or
                any(d["currency"] != 3 or d.get("bonuses") for d in offer["draws"]) or
                offer["draws"][-1].get("guarantee", "r3w") != rule.get("guarantee", "r3w")):
            raise ValueError(f"wrong native terms for {rule['asset']}")
        return
    for step, draw in zip(rule["steps"], offer["draws"], strict=True):
        bonus = [(b["PossessionType"], b["PossessionId"], b["Count"]) for b in draw.get("bonuses", [])]
        terms = [(b["t"], b["id"], b["n"]) for b in step.get("items", [])]
        if (draw["price"] != step["price"] or draw["n"] != step["draws"] or
                draw["currency"] != (3 if step["cur"] == "paid" else 2) or
                draw.get("step") != step.get("step") or draw.get("limit") != step.get("limit") or
                draw.get("guarantee") != step.get("guar") or bonus != terms):
            raise ValueError(f"wrong draw terms for {rule['asset']}")


class Articles:
    def __init__(self, names, catalog, icon, descriptions, members):
        self.names = {}
        for kind in ("costume", "weapon", "material", "consumable"):
            data = json.loads((names / f"{kind}s.json").read_bytes())
            self.names[kind] = {x["id"]: x for x in data["records"] if x["name_found"]}
        self.offers = json.loads(catalog.read_bytes())
        self.events = json.loads(Path(__file__).with_name("notice_events.json").read_bytes())
        self.icon = icon
        self.descriptions = descriptions
        self.framed = {}
        for item, prefix in FRAMED.items():
            match, = [p for p in members if p.startswith("img/" + prefix) and p.endswith(".webp")]
            self.framed[item] = match

        css = Path(__file__).with_suffix(".css").read_text(encoding="utf-8")
        self.style = "<style>" + " ".join(re.sub(r"/\*.*?\*/", "", css, flags=re.S).split()) + "</style>"

    def name(self, kind, item_id):
        row = self.names[kind][item_id]
        title = row["name"].replace(r"\n", " ").strip()
        if kind == "costume":
            return f'{row["character_name"]} ({title})'
        return title

    def sprite(self, kind, item_id):
        row = self.names[kind][item_id]
        key = row.get(kind + "_actor_asset_id") or kind + str(row["lookup_key"])
        if not re.fullmatch("[a-z0-9_]+", key):
            raise ValueError(f"invalid item asset {key}")
        path = "consumable_item" if kind == "consumable" else kind
        return self.icon(f"ui){path}){key}){key}_standard")

    def thumbnail(self, kind, item_id):
        if item_id in self.framed:
            return f'<img class="weapon_icon lineup-icon" width="6%" alt="" src="{self.framed[item_id]}">'
        row = self.names[kind][item_id]
        rank = row["RarityType"] // 10
        src = self.sprite(kind, item_id)
        if kind == "costume":
            badges = [f'weapon_icon_{row["SkillfulWeaponType"]}']
        else:
            badges = [f'attribute_icon_{row["AttributeType"]}', f'weapon_icon_{row["WeaponType"]}']
        icons = "".join(f'<img class="item-mark" alt="" src="img/{self.icon(b)}.webp">' for b in badges)
        return (f'<span class="lineup-icon rank{rank}"><img class="portrait" alt="" '
                f'src="img/{src}.webp">{icons}</span>')

    def listing(self, kind, ids, pairs=None):
        body = []
        tiers = {}
        for item in dict.fromkeys(ids):
            tiers.setdefault(self.names[kind][item]["RarityType"] // 10, []).append(item)
        for rank in sorted(tiers, reverse=True):
            if body:
                body.append("<br>")
            stars = f'<img class="star" src="img/{STARS[rank]}.webp" alt="★">' * rank
            body.append(f"<p>{stars}</p>")
            for item in tiers[rank]:
                text = escape(self.name(kind, item))
                row = f'<p data-{kind}="{item}">{self.thumbnail(kind, item)} {text}'
                if pairs:
                    paired = label(self.name("weapon", pairs[str(item)]))
                    row += f"<br>* You will also receive the {paired} weapon when you get this character."
                body.append(row + "</p>")
        return "".join(body)

    def featured(self, rule, offer):
        chars = offer.get("costumes", [])
        weapons = offer.get("weapons", [])
        stats = "Information on stats, skills, and abilities can be found on the summons screen."
        if rule.get("pickup"):
            element = rule["pickup"]
            if not all(self.names["weapon"][i]["AttributeType"] == ELEMENTS[element] for i in weapons):
                raise ValueError(f"incorrect {element} pickup")
            line = label(f"following ★★★★ {element.title()} weapons have increased (featured) rates")
            return section("Featured Weapons", f"<p>In this summons, the {line}.<br>{stats}</p>"
                           + f"<h4>{element.title()} Weapons</h4>" + self.listing("weapon", weapons)
                           + "<br><p>* There are no featured characters in this summons.</p>")
        if not chars:
            return ""
        pairs = offer["pairs"]
        paired = [pairs[str(c)] for c in chars]
        if rule.get("selection"):
            heading = "Appearing ★★★★ Characters & Weapons"
            line = ("The only ★★★★ characters that appear in this summons are those listed below.<br>"
                    f"On Step 3, you are guaranteed to get {label('one of these three characters')}.")
            sub = "Characters"
        else:
            heading = "Featured Characters & Weapons"
            line = f'In this summons, the {label("following characters and weapons have increased (featured) rates")}.'
            sub = "Featured Characters" if len(chars) > 1 else "Featured Character"
        all_weapons = paired + weapons
        weapon_heading = "Weapons" if len(all_weapons) > 1 else "Weapon"
        body = (f"<p>{line}<br>{stats}</p><h4>{sub}</h4>" + self.listing("costume", chars, pairs) +
                f"<br><h4>{weapon_heading}</h4>" + self.listing("weapon", all_weapons))
        return section(heading, body)

    def introduction(self, rule, offer):
        asset = rule["asset"]
        if rule.get("featured"):
            names = [self.name("costume", cid) for cid in offer["costumes"]]
            if doubled(rule, 0):
                cast = word_list([label(n) for n in names])
                return (f"In celebration of the release of The Sun and the Moon, the {label('★★★★ appearance rate is doubled')}.<br>"
                        f"{cast} are featured in this summons.")
            items = names + [self.name("weapon", wid) for wid in offer.get("weapons", [])]
            verb = "is" if len(items) == 1 else "are"
            return f"{word_list([label(s) for s in items])} {verb} featured in this summons."
        if rule.get("pickup"):
            line = label("★★★★ " + rule["pickup"].title() + " weapons")
            text = f"In this summons, {line} have increased appearance rates."
            if asset == "limited_85":
                text += f'<br>You can perform a 10x summon for {label("1,500 paid gems")}.'
            return text
        if rule.get("allFourStarTypes"):
            return (f'Perform a 10x summon for {label("1,500 paid gems")}, and all ★★★★ weapons that appear '
                    f'will have the {label("Light affinity")}.<br>You will also get an Insignia of Quality, '
                    'a Piece: Black Pearl, and weapon skill enhancement materials as a bonus.')
        if rule.get("guaranteedTypes"):
            text = guarantee(offer["draws"][0], rule)
            return (f'Perform a 10x summon for {label("3,000 paid gems")}.<br>{label(text)}.<br>'
                    'You will also receive weapon skill enhancement materials as a bonus.')
        if asset == "limited_14":
            return (f'To celebrate 10 million downloads, you can perform {label("one 10x summon for free")}.<br>'
                    f'At least one {label("★★★ or higher weapon")} is guaranteed.')
        if asset == "limited_15":
            return (f'In celebration of 10 million downloads, you can perform a 10x summon for {label("3,000 paid gems")}.'
                    f'<br>You are guaranteed to get at least one {label("★★★★ weapon")}.')
        if asset == "limited_80":
            return f'For every 10x summon you perform, you’ll get {label("Advanced Handbook x2")} as a bonus.'
        if asset == "limited_93":
            return (f'To help new players on their journey, you can perform {label("one summon for free")}.<br>'
                    f'You are guaranteed to get a {label("★★★★ character")}.')
        if asset == "limited_127":
            return (f'In celebration of the new year, you can perform a 10x summon for {label("3,000 paid gems")}.'
                    f'<br>At least one {label("★★★ or higher weapon")} is guaranteed.')
        if asset == "limited_160":
            return (f'In this summons, you can perform a 10x summon for {label("3,000 paid gems")}.<br>'
                    f'The 10th summon is guaranteed to be a {label("★★★★ Fire weapon")}.')
        if asset == "step_up_500001":
            return (f'To celebrate the arrival of Skip Tickets, you can get {label("Skip Tickets")} as a bonus '
                    'on Steps 1 through 3.<br>The ★★★★ appearance rate is doubled on Step 3, and you are '
                    f'guaranteed to get a {label("★★★★ character")} on Step 4.')
        if asset == "step_up_502001":
            return (f'In this summons, you can perform a 10x summon for {label("3,000 paid gems")} on each step.<br>'
                    'Each step guarantees a ★★★★ weapon of a different affinity in the following order.<br>'
                    f'{label("Fire → Water → Wind → Light → Dark")}<br>'
                    f'Plus, you’ll get {label("Piece: Zenith’s Brilliance x1")} as a bonus on each step.')
        if asset == "step_up_504001":
            return (f'In this summons, you can perform a 3x summon for {label("500 paid gems")} on Step 1 '
                    f'and a 5x summon for {label("1,500 paid gems")} on Step 2.<br>'
                    f'On Step 3, you are guaranteed to get {label("one of the three ★★★★ characters")} listed below.')
        if asset == "step_up_506001":
            return (f'To celebrate NieR Day, you can perform a 10x summon for {label("5,000 gems")} on each step.<br>'
                    f'You are guaranteed to get a {label("★★★★ weapon")} on Steps 1 and 2 and a '
                    f'{label("★★★★ character")} on Step 3.')
        raise ValueError(f"no campaign text for {asset}")

    def lead(self, rule, offer, parts):
        title = rule["title"].replace("4★", "★★★★")
        heading = ("" if title.startswith("The ") else "The ") + label(title)
        art = (f'<div class="campaign-banner {rule["asset"]}">'
               f'<img class="scene" alt="" src="img/{parts.pop("mom_banner")}.webp">'
               f'<img class="headline" alt="{escape(title)}" src="img/{parts.pop("title_logo")}.webp"></div>')
        return (f'<section>{art}<p>Hello, and thank you for playing NieR Re[in]carnation.<br>'
                'This is a message from the management team.<br><br>'
                f'{heading} is now available.<br>{self.introduction(rule, offer)}</p>'
                '<h3>Duration</h3><h4>Summons</h4><div class="holding-period">Until further notice</div>'
                '<br></section>')

    def holiday(self, offer):
        body = []
        steps = offer["draws"]
        if [d["guarantee"] for d in steps] != ["r4w:" + e for e in HOLIDAY]:
            raise ValueError("unexpected Holiday sequence")
        for draw, (element, ids) in zip(steps, HOLIDAY.items(), strict=True):
            if not all(self.names["weapon"][i]["AttributeType"] == ELEMENTS[element] for i in ids):
                raise ValueError(f"incorrect {element} examples")
            affinity = element.title()
            prize = label(f"★★★★ {affinity} weapon")
            text = (f'<p>On Step {draw["step"]}, you are guaranteed to get at least one {prize}.</p>'
                    f'<h4>Examples of Appearing ★★★★ Weapons</h4>' + self.listing("weapon", ids))
            body.append(section(f"{affinity}-Elemental ★★★★ Guaranteed", text))
        body.append("<p>* Other ★★★★ weapons of the specified affinity may also appear.<br>"
                    "* Check Rates for more details on appearing weapons.</p>")
        return "".join(body)

    def special(self, rule, offer):
        """Explanations for limited slots. Examples are never counted as featured."""
        asset = rule["asset"]
        if asset == "step_up_502001":
            return self.holiday(offer)
        if asset in ("limited_14", "limited_93"):
            n = offer["draws"][0]["n"]
            text = (f'<p>From the Summons screen, select {label(rule["title"].replace("4★", "★★★★"))} '
                    f'and tap the {n}x summon button.<br>Gems and summon tickets are not required.</p>')
            if asset == "limited_93":
                text += "<h4>Some of the Appearing Characters</h4>" + self.listing("costume", [32000, 32003, 33000])
            return section("How to Use the Free Summons", text)
        if kinds := rule.get("allFourStarTypes"):
            types = word_list([WEAPON_TYPES[i] for i in kinds], "or")
            chars = list(rule["cards"])
            if asset == "limited_146":
                chars.extend((34000, 34005))
            text = (f'<p>Any ★★★★ weapon that appears will be a {label("Light " + types)}.<br>'
                    f'* {label("A ★★★★ weapon is not guaranteed")} in this summons.</p>'
                    '<h4>Appearing ★★★★ Characters</h4>' + self.listing("costume", chars))
            return section("Appearing ★★★★ Characters & Weapons", text)
        if rule.get("guaranteedTypes") or asset in ("limited_15", "limited_160"):
            draw = offer["draws"][0]
            prize = guarantee(draw, rule).removeprefix("At least one ").removesuffix(" is guaranteed")
            text = f'<p>The 10th summon will always be a {label(prize)}.'
            if rule.get("noFourStarCostumes"):
                text += "<br>* ★★★★ weapons with characters do not appear in this summons."
            if asset == "limited_160":
                text += "<br>* Weapons of other affinities may appear in the first nine summons."
                text += "</p><h4>Appearing ★★★★ Character</h4>" + self.listing("costume", [31000])
            else:
                text += "</p>"
            title = "Guaranteed Weapon Lineup" if rule.get("noFourStarCostumes") else "Some of the Appearing Weapons"
            text += f"<h4>{title}</h4>" + self.listing("weapon", rule["cards"])
            return section("About the 10th Summon", text)
        return ""

    def bonus(self, reward, size=22):
        kind = {5: "material", 6: "consumable"}[reward["PossessionType"]]
        item_id = reward["PossessionId"]
        src = self.sprite(kind, item_id)
        name = escape(self.name(kind, item_id))
        text = f'<img class="weapon_icon" width="{size}" alt="" src="img/{src}.webp"> {name}'
        prefix = "consumable_item" if kind == "consumable" else kind
        key = self.names[kind][item_id]["lookup_key"]
        return text, escape(self.descriptions[f"{prefix}.description.{key}"])

    def bonuses(self, rule, draws):
        items = {}
        for d in draws:
            for item in d.get("bonuses", []):
                items[item["PossessionType"], item["PossessionId"]] = item
        if not items:
            return ""
        if rule.get("cycles"):
            rows = [self.bonus(item, 32) for item in items.values()]
            return section("About the Bonuses", table(["Item", "Description"], rows))
        if len(items) == 1:
            item, = items.values()
            icon, description = self.bonus(item, 40)
            return section("About Advanced Handbooks", f"<p>{icon}<br>{description}</p>")
        groups = {}
        for item in items.values():
            icon, description = self.bonus(item, 32)
            groups.setdefault(description, []).append(f'{icon}&nbsp;x{item["Count"]:,}')
        rows = [("<br>".join(icons), description) for description, icons in groups.items()]
        return section("Summon Bonuses", "<p>Perform a 10x summon to receive the following items.</p>" +
                       table(["Bonus Items", "Description"], rows))

    def costs(self, rule, offer):
        draws = offer["draws"]
        multi = bool(rule.get("cycles"))
        paid = all(d["currency"] == 3 for d in draws)
        has_bonus = any(d.get("bonuses") for d in draws)
        headings = ["Type", "Required Gems"]
        if multi:
            headings.insert(0, "Step")
            headings.append("Other")
        elif has_bonus:
            headings.append("Available Bonus")
        rows = []
        for i, draw in enumerate(draws):
            cost = "Free"
            if draw["price"]:
                cost = f'<img class="gem_icon" src="img/{GEM}.webp" alt=""> {draw["price"]:,}'
            row = [f'{draw["n"]}x summon', cost]
            other = []
            if multi:
                row.insert(0, f'Step&nbsp;{draw["step"]}')
                if doubled(rule, i):
                    other.append(label("★★★★ Appearance Rate Doubled"))
                if text := guarantee(draw, rule):
                    other.append(label(text) + ".")
            rewards = draw.get("bonuses", [])
            if len(rewards) > 3:
                other.append("See Summon Bonuses below.")
            else:
                for reward in rewards:
                    icon, _ = self.bonus(reward)
                    other.append(icon + f'&nbsp;x{reward["Count"]:,}')
            if multi or has_bonus:
                row.append("<br>".join(other) or "—")
            rows.append(row)

        text = []
        if multi:
            last = len(draws)
            cycles = rule["cycles"]
            line = f"You will proceed through Steps 1 to {last} in order."
            if cycles > 1:
                line += f' After Step {last}, you will return to Step 1.<br>* You can complete all {last} steps {label(f"up to {cycles} times")}.'
            else:
                line += f'<br>* Each step can only be performed {label("once")}.'
            text.append("* " + line)
        elif limit := draws[0].get("limit"):
            count = "once" if limit == 1 else f"{limit} times"
            unit = f', and only with {label("paid gems")}' if paid else ""
            text.append(f'This summons can only be used {label(count)} during the availability period{unit}.')
        if paid and not draws[0].get("limit"):
            text.append(f'This summons can only be used with {label("paid gems")}.')
        if not multi and (detail := guarantee(draws[-1], rule)):
            if draws[-1]["n"] == 10:
                text.append(f'{label(detail)} in each {label("10x summon")}.')
            else:
                text.append(label(detail) + ".")
        return section("Summons Details", table(headings, rows, "summon-prices") +
                       "<p>" + "<br>".join(text) + "</p>")

    def resonance(self, rule, offer):
        # Quest bonus groups list *all* eligible items, including exchange
        # rewards. Never derive them by filtering down to the summon pool.
        event = self.events.get(rule["asset"])
        if not event:
            return ""
        chapter, title, currency = event["chapter"], event["event"], event["currency"]
        weapons = {int(k): v for k, v in event["weapons"].items()}
        if (not set(offer["costumes"]).issubset(event["costumes"]) or
                not (set(offer["pairs"].values()) | set(offer.get("weapons", []))).issubset(weapons) or
                any(len(amounts) != 5 for amounts in weapons.values())):
            raise ValueError(f"incomplete original event bonuses for {title}")
        src = self.icon(f"ui)quest)en)banner)event_banner_{chapter}")
        banner = (f'<div class="campaign-banner quest{chapter}">'
                  f'<img class="quest-art" alt="" src="img/{src}.webp">'
                  f'<img class="quest-name" alt="{escape(title)}" src="img/{src}.webp"></div>')
        item = self.name("consumable", currency)
        icon = self.sprite("consumable", currency)
        text = (f'<p>During the {label("original Japanese run")} of the event quest “{escape(title)},” '
                'the following quest bonuses were available.<br>'
                '* Quest bonuses may differ when an event returns. Please check the quest screen for details.</p>')
        # All four original chapters used QuestBonusEffectId 1001 for the
        # listed costumes (ability 10000005, level 1, detail 10000023).
        effect = label(self.descriptions["ability.description.long.10000023"])
        exchange_info = ""
        if character := event.get("character"):
            # The exchange costume illustrates a character-wide effect.
            # This rule also applied to their other costumes.
            exchange = event["exchange"]
            cid, wid = exchange["costume"], exchange["weapon"]
            row = self.names["costume"][cid]
            if row["CharacterId"] != character or wid not in weapons:
                raise ValueError(f"incorrect exchange reward for {title}")
            character_name = escape(row["character_name"])
            text += "<h4>Quest Bonus: Resonant Character Effect</h4>"
            text += table(["Resonant Character", "Original Event Effect"], [
                (self.thumbnail("costume", cid) + " " + character_name + " (all costumes)", effect),
            ])
            # The Global rerun uses bronze medals. Keep this outside both the
            # historical drop table and the list of items available to draw.
            bronze = exchange["globalCurrency"]
            currency_name = self.name("consumable", bronze)
            if currency_name != "Bronze " + item:
                raise ValueError(f"incorrect Global medal for {title}")
            price = (f'<img class="weapon_icon" width="30" alt="" src="img/{self.sprite("consumable", bronze)}.webp"> '
                     f'{escape(currency_name)} ×200')
            rewards = (f'{self.thumbnail("costume", cid)} {escape(self.name("costume", cid))}<br>'
                       f'{self.thumbnail("weapon", wid)} {escape(self.name("weapon", wid))}')
            exchange_info = section(escape(item) + " Exchange", (
                f'<p>When the event quest “{escape(title)}” and its exchange are open, '
                f'collect {label(currency_name + "s")} by completing event quests. '
                'Trade them in at the Exchange to receive the following character and weapon together.</p>'
                + table(["Exchange Items", "Medals Required"], [(rewards, price)])
                + '<p>* These medals cannot be obtained from this summons.</p>'))
        costumes = [(self.thumbnail("costume", c) + " " + escape(self.name("costume", c)), effect)
                    for c in event["costumes"]]
        text += "<h4>Quest Bonus: Resonant Costume Effect</h4>" + table(["Resonant Costume", "Original Event Effect"], costumes)
        text += (f'<p>The number of {label(item + "s")} dropped increased according to the '
                 'ascension count of each weapon.</p><h4>Quest Bonus: Resonant Weapons Effect List</h4>')
        text += ('<div class="information_table quest-drops"><table><thead><tr><th rowspan="2">Weapon</th>'
                 f'<th rowspan="2">{"Tickets" if "Ticket" in item else "Medals"}</th>'
                 '<th colspan="5">Ascension Count</th></tr><tr><th>None</th><th>1</th><th>2</th>'
                 '<th>3</th><th>4</th></tr></thead><tbody>')
        grouped = {}
        for wid, amounts in weapons.items():
            grouped.setdefault(tuple(amounts), []).append(wid)
        first = True
        for amounts, ids in grouped.items():
            for index, wid in enumerate(ids):
                text += f'<tr><td>{self.thumbnail("weapon", wid)} {escape(self.name("weapon", wid))}</td>'
                if first:
                    text += (f'<td rowspan="{len(weapons)}"><img class="weapon_icon" width="30" '
                             f'alt="{escape(item)}" src="img/{icon}.webp"></td>')
                    first = False
                if index == 0:
                    text += "".join(f'<td rowspan="{len(ids)}">+{v}</td>' for v in amounts)
                text += "</tr>"
        text += ('</tbody></table></div><div class="mama_balloon"><div class="mama_img">'
                 '<img src="img/c_0ac87ec6ab968f7a.webp" alt="Mama"></div>'
                 '<div class="balloon">We found these memories together.<br>'
                 'Memories slumbering in the same place within The Cage tend to interfere with one another, you see.'
                 '</div></div>')
        return section("Event Quest Bonuses", banner + text) + exchange_info

    @staticmethod
    def panels(rule, parts):
        # Keep each full-resolution game panel accessible, without pushing
        # everything below five large step images in a narrow WebView.
        if rule.get("plain"):
            return ""
        if rule.get("cycles"):
            images = [panel(parts.pop("appeal/step_up"), "Multi-Step Summons")]
            for i in range(1, len(rule["steps"]) + 1):
                images.append(f"<h4>Step {i}</h4>" + panel(parts.pop(f"appeal/{i:04d}"), f"Step {i}"))
            summary = "View individual step panels"
        else:
            images = [panel(parts.pop("appeal/0001"), rule["title"])]
            summary = "View summons image"
        return f'<details class="summon-panels"><summary>{summary}</summary>{"".join(images)}</details>'

    @staticmethod
    def closing(rule, offer):
        notes = ["Event duration and content are subject to change without notice.",
                 "Illustrations shown in notices, etc. may differ from those in-game."]
        if rule.get("featured") or rule.get("pickup"):
            notes.append('“Increased rates” means that the appearance rate is higher than that of '
                         'other characters or weapons of the same rarity.')
        else:
            notes.append("There are no featured characters or weapons in this summons.")
        if rule["asset"] == "limited_127":
            notes.append("Summon medals cannot be earned in this summons. There is no medal exchange.")
        notes += ["You cannot have more than one character with the same name in the same deck.",
                  "For more information about rates, please check the Rates button on the summons page."]
        draw = offer["draws"][-1]
        if not rule.get("cycles") and draw["n"] == 10 and draw.get("fixed"):
            result = "★★★ or higher" if draw["stars"] == 3 else "★★★★"
            notes.append(f"If you perform a summons using the 10x summon button, a {result} weapon will always "
                         "appear on the 10th summon, regardless of the results of the first 9 summons.")
        link = f'<a class="other-link-btn" href="/web/en/gacha-details?gachaId={rule["id"]}">Summon Details and Rates</a>'
        end = section("Notes", '<div class="attention_content"><ul>' +
                      "".join(f"<li>{escape(s)}</li>" for s in notes) + "</ul></div><br>")
        return link + "<!--related-summons-->" + end + (
            "<section><p>Thank you very much for your ongoing support for NieR Re[in]carnation.</p></section>")

    def render(self, rule, parts):
        offer = self.offers[str(rule["id"])]
        validate(rule, offer)
        body = [self.style, self.lead(rule, offer, parts), self.featured(rule, offer),
                self.special(rule, offer), self.costs(rule, offer), self.bonuses(rule, offer["draws"]),
                self.panels(rule, parts), self.resonance(rule, offer), self.closing(rule, offer)]
        if parts:
            raise ValueError(f"unexpected panels for {rule['asset']}")
        return "\n".join(body)
