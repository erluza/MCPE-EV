
#ifndef MCPSP_WORLD_ITEM_CRAFTING_RECIPE_H
#define MCPSP_WORLD_ITEM_CRAFTING_RECIPE_H

#include "world/item/item_instance.h"
#include <map>
#include <vector>

class ItemPack {
public:
    typedef std::map<int, int> Map;

    void add(int id, int count = 1);
    int  getCount(int id) const;

    int getMaxMultipliesOf(const ItemPack& v) const;
    std::vector<ItemInstance> getItemInstances() const;

    static int getIdForItemInstance(const ItemInstance* ii);
    static ItemInstance getItemInstanceForId(int id);

private:
    Map items;
};

class Recipe {
public:
    static const int SIZE_2X2 = 0;
    static const int SIZE_3X3 = 1;
    static const int ANY_AUX_VALUE = -1;

    virtual ~Recipe() {}
    virtual const ItemPack& getItemPack() { return myItems; }
    virtual int getMaxCraftCount(const ItemPack& fromItems) = 0;
    virtual ItemInstance getResultItem() const = 0;
    virtual int getCraftingSize() = 0;
    virtual bool matchesGrid(const ItemInstance* grid, int gridW, int gridH) const = 0;

    static bool isAnyAuxValue(const ItemInstance* ii) { return isAnyAuxValue(ii->id); }
    static bool isAnyAuxValue(int id);

protected:
    ItemPack myItems;
};

class ShapedRecipe : public Recipe {
public:

    ShapedRecipe(int width, int height, ItemInstance* recipeItems, const ItemInstance& result)
        : width(width), height(height), recipeItems(recipeItems), result(result) {
        for (int i = 0; i < width * height; ++i)
            if (!recipeItems[i].isNull())
                myItems.add(ItemPack::getIdForItemInstance(&recipeItems[i]));
    }
    ~ShapedRecipe() { delete[] recipeItems; }

    int getMaxCraftCount(const ItemPack& fromItems) { return fromItems.getMaxMultipliesOf(myItems); }
    ItemInstance getResultItem() const { return result; }
    int getCraftingSize() { return (width <= 2 && height <= 2) ? SIZE_2X2 : SIZE_3X3; }

    bool matchesGrid(const ItemInstance* grid, int gridW, int gridH) const {
        if (width <= 0 || height <= 0 || width > gridW || height > gridH) return false;
        for (int oy = 0; oy <= gridH - height; ++oy)
            for (int ox = 0; ox <= gridW - width; ++ox)
                if (matchesAt(grid, gridW, gridH, ox, oy, false) ||
                    matchesAt(grid, gridW, gridH, ox, oy, true))
                    return true;
        return false;
    }

private:
    bool matchesAt(const ItemInstance* grid, int gridW, int gridH,
                   int ox, int oy, bool mirror) const {
        for (int y = 0; y < gridH; ++y) {
            for (int x = 0; x < gridW; ++x) {
                const ItemInstance* req = 0;
                int rx = mirror ? (width - 1 - (x - ox)) : (x - ox);
                int ry = y - oy;
                if (rx >= 0 && ry >= 0 && rx < width && ry < height)
                    req = &recipeItems[rx + ry * width];
                const ItemInstance& present = grid[y * gridW + x];
                bool reqNull = !req || req->isNull();
                bool presNull = present.isNull();
                if (reqNull && presNull) continue;
                if (reqNull != presNull) return false;
                if (req->id != present.id) return false;
                if (req->data != ANY_AUX_VALUE && req->data != present.data) return false;
            }
        }
        return true;
    }

    int width, height;
    ItemInstance* recipeItems;
    ItemInstance result;
};

class ShapelessRecipe : public Recipe {
public:
    ShapelessRecipe(const ItemInstance& result, const std::vector<ItemInstance>& ingredients)
        : result(result), ingredients(ingredients) {
        for (unsigned int i = 0; i < ingredients.size(); ++i)
            if (!ingredients[i].isNull())
                myItems.add(ItemPack::getIdForItemInstance(&ingredients[i]));
    }

    int getMaxCraftCount(const ItemPack& fromItems) { return fromItems.getMaxMultipliesOf(myItems); }
    ItemInstance getResultItem() const { return result; }
    int getCraftingSize() { return (ingredients.size() > 4) ? SIZE_3X3 : SIZE_2X2; }

    bool matchesGrid(const ItemInstance* grid, int gridW, int gridH) const {
        std::vector<const ItemInstance*> remaining;
        for (std::size_t i = 0; i < ingredients.size(); ++i)
            if (!ingredients[i].isNull()) remaining.push_back(&ingredients[i]);
        if (remaining.empty()) return false;
        for (int i = 0; i < gridW * gridH; ++i) {
            const ItemInstance& present = grid[i];
            if (present.isNull()) continue;
            bool found = false;
            for (std::size_t j = 0; j < remaining.size(); ++j) {
                const ItemInstance* req = remaining[j];
                if (req->id == present.id &&
                    (req->data == ANY_AUX_VALUE || req->data == present.data)) {
                    remaining.erase(remaining.begin() + j);
                    found = true;
                    break;
                }
            }
            if (!found) return false;
        }
        return remaining.empty();
    }

private:
    ItemInstance result;
    std::vector<ItemInstance> ingredients;
};

#endif
