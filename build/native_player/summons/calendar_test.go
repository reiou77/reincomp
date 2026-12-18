package questflow

import (
	"io"
	"log"
	"maps"
	"os"
	"testing"

	"lunar-tear/server/internal/masterdata"
	"lunar-tear/server/internal/masterdata/memorydb"
	"lunar-tear/server/internal/model"
	"lunar-tear/server/internal/store"
)

// The result screen reads the copied quest's bonus tables. A skip also uses
// those tables, since it doesn't start a battle or set CurrentQuestId.
func TestCalendarAutomataMedals(t *testing.T) {
	if err := memorydb.Init(os.Getenv("REINCOMP_TEST_CALENDAR")); err != nil {
		t.Fatal(err)
	}
	parts, err := masterdata.LoadPartsCatalog()
	if err != nil {
		t.Fatal(err)
	}
	h := testHandler()
	h.QuestCatalog, err = masterdata.LoadQuestCatalog(parts)
	if err != nil {
		t.Fatal(err)
	}
	u := testUser()
	u.Weapons["w1"] = store.WeaponState{UserWeaponUuid: "w1", WeaponId: 310081, LimitBreakCount: 4}
	deck := u.Decks[store.DeckKey{DeckType: model.DeckTypeQuest, UserDeckNumber: 1}]
	const first = 1_000_200_273
	for _, tc := range []struct{ quest, medal, count int32 }{
		{first, 25, 15}, {1_010_200_273, 46, 20}, {200273, 149, 20},
	} {
		got := medals(h.questBonusDrops(u, h.QuestById[tc.quest], deck, 0))
		if len(got) != 1 || got[tc.medal] != tc.count {
			t.Errorf("quest %d shows %v, want %d of medal %d", tc.quest, got, tc.count, tc.medal)
		}
	}

	// Only pickups travel in the result. Both types of clear must credit
	// the resonant bonus once, including the two skip batches in the report.
	u.Status.StaminaMilliValue = 2_000_000
	h.HandleEventQuestStart(u, 510, first, true, 1, 0)
	win := h.HandleEventQuestFinish(u, 510, first, false, false, 0)
	if medals(win.DropRewards)[25] != 7 || u.ConsumableItems[25] != 7+15 || u.ConsumableItems[149] != 0 {
		t.Fatalf("battle: pickups %v, Automata %d, Bronze %d", medals(win.DropRewards), u.ConsumableItems[25], u.ConsumableItems[149])
	}
	for _, skips := range []int32{6, 100} {
		before := u.ConsumableItems[25]
		u.ConsumableItems[h.Config.ConsumableItemIdForQuestSkipTicket] = skips
		out, err := h.HandleQuestSkip(u, first, 510, skips, 1, 0)
		if err != nil {
			t.Fatal(err)
		}
		got := u.ConsumableItems[25] - before
		if medals(out.DropRewards)[25] != skips*7 || got != skips*(7+15) || u.ConsumableItems[149] != 0 {
			t.Fatalf("%d skips: pickups %v, Automata %d, Bronze %d", skips, medals(out.DropRewards), got, u.ConsumableItems[149])
		}
	}

	// Unequal ascensions across main and secondary slots must stack.
	u.Weapons["w2"] = store.WeaponState{UserWeaponUuid: "w2", WeaponId: 240011, LimitBreakCount: 4}
	u.Weapons["w3"] = store.WeaponState{UserWeaponUuid: "w3", WeaponId: 250021, LimitBreakCount: 1}
	u.DeckSubWeapons["d1"] = []string{"w2", "w3"}
	before := u.ConsumableItems[25]
	h.HandleEventQuestStart(u, 510, first, true, 1, 0)
	h.HandleEventQuestFinish(u, 510, first, false, false, 0)
	u.ConsumableItems[h.Config.ConsumableItemIdForQuestSkipTicket] = 1
	if _, err := h.HandleQuestSkip(u, first, 510, 1, 1, 0); err != nil {
		t.Fatal(err)
	}
	if got := u.ConsumableItems[25] - before; got != 2*(7+15+10+3) || u.ConsumableItems[149] != 0 {
		t.Fatalf("stacked rewards: Automata %d, Bronze %d", got, u.ConsumableItems[149])
	}
}

// Exercise both grant paths against the same pickup and effect rows the
// result screen uses, for each weapon at every recorded ascension level.
func TestCalendarEventRewards(t *testing.T) {
	if err := memorydb.Init(os.Getenv("REINCOMP_TEST_CALENDAR")); err != nil {
		t.Fatal(err)
	}
	parts, err := masterdata.LoadPartsCatalog()
	if err != nil {
		t.Fatal(err)
	}
	h := testHandler()
	h.QuestCatalog, err = masterdata.LoadQuestCatalog(parts)
	if err != nil {
		t.Fatal(err)
	}
	defer log.SetOutput(log.Writer())
	log.SetOutput(io.Discard)
	u := testUser()
	qb := h.QuestBonus
	chapters := map[int32]bool{}
	// Independent expectations for the regional exchanges and the
	// Variation ticket quest that inherited Town of Deceit's weapon group.
	currency := map[int32]int32{503: 35, 10_000_512: 93015, 307: 6007, 300: 1007, 301: 6001}
	if os.Getenv("REINCOMP_CALENDAR_REGION") == "jp" {
		currency[503], currency[10_000_512] = 11, 28
	}
	var quests, battles, skips int
	for id, spans := range skipLookupsOf(h).eventChapters {
		q := h.QuestById[id]
		for _, ch := range spans {
			if ch.start >= ch.end || chapterLinkOf(h, ch.id) == 0 {
				continue
			}
			chapters[ch.id] = true
			quests++
			base := map[int32]int32{}
			for _, did := range h.PickupRewardIdsByGroupId[q.QuestPickupRewardGroupId] {
				d := h.BattleDropRewardById[did]
				if d.PossessionType == 6 {
					base[d.PossessionId] += d.Count
				}
			}
			u.Quests[id] = store.UserQuestState{QuestId: id, QuestStateType: model.UserQuestStateTypeCleared, ClearCount: 1, IsRewardGranted: true}
			check := func(weapon, lb, effect int32, now int64) {
				want := maps.Clone(base)
				for _, d := range qb.DropRewards(effect) {
					want[d.PossessionId] += d.AdditionalCount
				}
				if item := currency[ch.id]; item != 0 && (len(want) != 1 || want[item] <= 0) {
					t.Fatalf("chapter %d quest %d pays %v, expected item %d", ch.id, id, want, item)
				}
				u.Weapons["w1"] = store.WeaponState{UserWeaponUuid: "w1", WeaponId: weapon, LimitBreakCount: lb}
				u.Status.StaminaMilliValue = 2_000_000
				clear(u.ConsumableItems)
				h.HandleEventQuestStart(u, ch.id, id, true, 1, now)
				h.HandleEventQuestFinish(u, ch.id, id, false, false, now)
				battles++
				delete(u.ConsumableItems, h.Config.ConsumableItemIdForGold)
				if !maps.Equal(u.ConsumableItems, want) {
					t.Fatalf("battle chapter %d quest %d weapon %d +%d got %v want %v", ch.id, id, weapon, lb, u.ConsumableItems, want)
				}
				if !q.IsUsableSkipTicket {
					return
				}
				clear(u.ConsumableItems)
				ticket := h.Config.ConsumableItemIdForQuestSkipTicket
				u.ConsumableItems[ticket] = 1
				if _, err := h.HandleQuestSkip(u, id, ch.id, 1, 1, now); err != nil {
					t.Fatalf("chapter %d quest %d skip: %v", ch.id, id, err)
				}
				skips++
				delete(u.ConsumableItems, ticket)
				delete(u.ConsumableItems, h.Config.ConsumableItemIdForGold)
				if !maps.Equal(u.ConsumableItems, want) {
					t.Fatalf("skip chapter %d quest %d weapon %d +%d got %v want %v", ch.id, id, weapon, lb, u.ConsumableItems, want)
				}
			}
			check(0, 0, 0, ch.start)
			for _, r := range qb.WeaponGroups[qb.BonusById[q.QuestBonusId].QuestBonusWeaponGroupId] {
				now := ch.start
				for _, term := range qb.TermsByGroup[r.QuestBonusTermGroupId] {
					if term.StartDatetime <= ch.end && term.EndDatetime >= now {
						now = max(now, term.StartDatetime)
						break
					}
				}
				if !qb.InTerm(r.QuestBonusTermGroupId, now) {
					t.Fatalf("quest %d weapon %d outside event", id, r.WeaponId)
				}
				check(r.WeaponId, r.LimitBreakCountLowerLimit, r.QuestBonusEffectGroupId, now)
			}
		}
	}
	t.Logf("%d chapters, %d quests, %d battles, %d skips", len(chapters), quests, battles, skips)
	if len(chapters) < 117 || quests < 3064 || battles < 179484 || skips < 178696 {
		t.Fatal("missing event rewards")
	}
}
