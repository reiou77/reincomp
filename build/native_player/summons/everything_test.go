package service

import (
	"context"
	"os"
	"testing"

	pb "lunar-tear/server/gen/proto"
	"lunar-tear/server/internal/masterdata"
	"lunar-tear/server/internal/model"
)

// Called by verify.py on each regional Everything open master, with an in-memory user.
func TestRegionalSummonEverything(t *testing.T) {
	// Export the same catalogue that a first launch of this master produces.
	if dir := os.Getenv("REINCOMP_TEST_OVERVIEW"); dir != "" {
		masterdata.SetContentDir(dir)
		defer masterdata.SetContentDir("")
	}
	h, u := harness(t)
	cat := h.Get()
	for id, ticket := range map[int32]int32{320001: 6032, 326001: 6045} {
		event := findCatalogEntry(cat.GachaEntries, id)
		if event == nil || !gachaActiveAt(*event, 1893456000000) || len(event.PricePhases) == 0 {
			t.Fatalf("crossover summon %d unavailable", id)
		}
		u.user.ConsumableItems[ticket] = 1
		result, err := cat.GachaHandler.HandleDraw(&u.user, *event, event.PricePhases[0].PhaseId, 1)
		if err != nil || len(result.Items) != 1 || u.user.ConsumableItems[ticket] != 0 {
			t.Fatalf("summon %d did not consume one ticket and return one prize: %v", id, err)
		}
	}
	shops := NewShopServiceServer(u, u, h)
	u.user.ConsumableItems[9001] = 500
	for month := int32(1); month <= 18; month++ {
		medal, shop := 7000+month, 100+month
		if month == 10 && !japaneseMaster(t) {
			shop = 98015
		}
		var offer int32
		for _, cell := range cat.Shop.ExchangeShopCells[shop] {
			item := cat.Shop.Items[cell.ShopItemId]
			if item.PriceId != medal || item.PriceType != model.PriceTypeConsumableItem {
				t.Fatalf("shop %d uses wrong currency", shop)
			}
			for _, reward := range cat.Shop.Contents[item.ShopItemId] {
				if reward.PossessionType == 6 && reward.PossessionId == 3001 && reward.Count == 10 && item.Price == 3 {
					offer = item.ShopItemId
				}
			}
		}
		if offer == 0 {
			t.Fatalf("missing stamina offer in shop %d", shop)
		}
		before := u.user.ConsumableItems[3001]
		u.user.ConsumableItems[medal] = 3
		req := &pb.BuyRequest{ShopId: shop, ShopItems: map[int32]int32{offer: 1}}
		if _, err := shops.Buy(context.Background(), req); err != nil {
			t.Fatal(err)
		}
		if u.user.ConsumableItems[medal] != 0 || u.user.ConsumableItems[9001] != 500 || u.user.ConsumableItems[3001] != before+10 {
			t.Fatalf("wrong reward or deduction in shop %d", shop)
		}
	}
}
