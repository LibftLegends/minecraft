#include "CraftingGrid.hpp"
#include "../../Libft/Modules/Voxel/voxel_types.hpp"
#include <algorithm>
#include <cstdio>

namespace
{
	typedef MinecraftItemCatalog Items;

	int32_t block_item(uint32_t block_id)
	{
		return (Items::BLOCK_ITEM_ID_BASE + static_cast<int32_t>(block_id));
	}

	/* A Minecraft shape: rows of keys; each key stands for the recipe's
	 * ingredient group holding `item` (a plank stands for any plank when
	 * the recipe takes any). */
	struct ShapeKey
	{
		char key;
		int32_t item;
	};

	struct Shape
	{
		uint32_t recipe_id;
		const char *rows[3];
		ShapeKey keys[3];
	};

	std::vector<Shape> minecraft_shapes()
	{
		const int32_t P = Items::OAK_PLANKS_ITEM_ID;
		const int32_t S = Items::STICKS_ITEM_ID;
		std::vector<Shape> shapes = {
			{1004U, {"P", "P", nullptr}, {{'P', P}, {0, 0}, {0, 0}}},
			{1005U, {"PP", "PP", nullptr}, {{'P', P}, {0, 0}, {0, 0}}},
			{1006U, {"###", "# #", "###"},
				{{'#', block_item(VOXEL_GENERATOR_STONE_BLOCK)}, {0, 0}, {0, 0}}},
			{1007U, {"PPP", "P P", "PPP"}, {{'P', P}, {0, 0}, {0, 0}}},
			{1008U, {"S S", "SSS", "S S"}, {{'S', S}, {0, 0}, {0, 0}}},
			{1009U, {"PPP", "PPP", nullptr}, {{'P', P}, {0, 0}, {0, 0}}},
			{1010U, {"##", "##", nullptr},
				{{'#', block_item(VOXEL_GENERATOR_SAND_BLOCK)}, {0, 0}, {0, 0}}},
			{1011U, {"P P", "PPP", nullptr},
				{{'P', Items::OAK_PLANKS_ITEM_ID}, {0, 0}, {0, 0}}},
			{1024U, {"P P", "PPP", nullptr},
				{{'P', Items::PINE_PLANKS_ITEM_ID}, {0, 0}, {0, 0}}},
			{1025U, {"P P", "PPP", nullptr},
				{{'P', Items::BIRCH_PLANKS_ITEM_ID}, {0, 0}, {0, 0}}},
			{1012U, {"I I", " I ", nullptr},
				{{'I', Items::IRON_BAR_ITEM_ID}, {0, 0}, {0, 0}}},
			{3001U, {"WWW", nullptr, nullptr},
				{{'W', Items::WHEAT_ITEM_ID}, {0, 0}, {0, 0}}},
			/* The string of Minecraft's bow is plant fibre here. */
			{3002U, {" SF", "S F", " SF"},
				{{'S', S}, {'F', Items::PLANT_FIBER_ITEM_ID}, {0, 0}}},
			/* Flint is gravel here. */
			{3003U, {"G", "S", "F"},
				{{'G', block_item(VOXEL_GENERATOR_GRAVEL_BLOCK)}, {'S', S},
					{'F', Items::FEATHER_ITEM_ID}}},
			{3004U, {"PIP", "PPP", " P "},
				{{'P', P}, {'I', Items::IRON_BAR_ITEM_ID}, {0, 0}}},
			{3131U, {"MM", " S", " S"}, {{'M', P}, {'S', S}, {0, 0}}}};
		const int32_t tool_materials[6] = {Items::OAK_PLANKS_ITEM_ID,
			block_item(VOXEL_GENERATOR_STONE_BLOCK), Items::IRON_BAR_ITEM_ID,
			Items::GOLD_BAR_ITEM_ID, Items::COPPER_BAR_ITEM_ID,
			Items::DIAMOND_MATERIAL_ITEM_ID};
		for (uint32_t tier = 0U; tier < 6U; ++tier)
		{
			const int32_t M = tool_materials[tier];
			shapes.push_back({3101U + tier, {"MMM", " S ", " S "},
				{{'M', M}, {'S', S}, {0, 0}}});
			shapes.push_back({3111U + tier, {"MM", "MS", " S"},
				{{'M', M}, {'S', S}, {0, 0}}});
			shapes.push_back({3121U + tier, {"M", "M", "S"},
				{{'M', M}, {'S', S}, {0, 0}}});
		}
		const int32_t armor_materials[3] = {Items::PLANT_FIBER_ITEM_ID,
			Items::LEATHER_ITEM_ID, Items::IRON_BAR_ITEM_ID};
		const char *armor_rows[4][3] = {{"MMM", "M M", nullptr},
			{"M M", "MMM", "MMM"}, {"MMM", "M M", "M M"},
			{"M M", "M M", nullptr}};
		for (uint32_t material = 0U; material < 3U; ++material)
			for (uint32_t piece = 0U; piece < 4U; ++piece)
				shapes.push_back({3201U + material * 10U + piece,
					{armor_rows[piece][0], armor_rows[piece][1],
						armor_rows[piece][2]},
					{{'M', armor_materials[material]}, {0, 0}, {0, 0}}});
		return (shapes);
	}

	bool group_has(const std::vector<int32_t> &items, int32_t item_id)
	{
		return (std::find(items.begin(), items.end(), item_id) != items.end());
	}
}

CraftingGrid::CraftingGrid() : _recipes(), _problems(), _initialized(false)
{
}

bool CraftingGrid::is_initialized() const
{
	return (_initialized);
}

const std::vector<std::string> &CraftingGrid::problems() const
{
	return (_problems);
}

int32_t CraftingGrid::initialize(const MinecraftRecipeCatalog &recipes) noexcept
{
	game_inventory empty;
	int32_t result = empty.initialize(1U, 1);

	if (result != FT_ERR_SUCCESS)
		return (result);
	try
	{
		_recipes.clear();
		_problems.clear();
		const MinecraftRecipeCatalog::StationId stations[2] = {
			MinecraftRecipeCatalog::HAND_STATION_ID,
			MinecraftRecipeCatalog::WORKBENCH_STATION_ID};
		for (int index = 0; index < 2 && result == FT_ERR_SUCCESS; ++index)
		{
			std::vector<MinecraftRecipeQueryEntry> entries;
			std::vector<MinecraftRecipeMissingGroup> groups;

			result = recipes.query_recipes(empty, 0U, stations[index], 1,
				entries, groups);
			if (result != FT_ERR_SUCCESS)
				break ;
			for (const MinecraftRecipeQueryEntry &entry : entries)
			{
				Recipe recipe;

				/* Each station lists every recipe; keep those made here. */
				if (entry.status.found != FT_TRUE
					|| entry.status.station_available != FT_TRUE
					|| entry.station_id != static_cast<uint32_t>(stations[index])
					|| entry.output.primary.item_id <= 0)
					continue ;
				recipe.recipe_id = entry.recipe_id;
				recipe.station_id = entry.station_id;
				recipe.output_item_id = entry.output.primary.item_id;
				recipe.output_quantity = entry.output.primary.quantity;
				for (const MinecraftRecipeMissingGroup &group : groups)
				{
					Group parsed;

					if (group.recipe_id != entry.recipe_id)
						continue ;
					parsed.required = group.ingredient.required_units;
					if (group.ingredient.alternative_count == 0U)
						parsed.items.push_back(group.ingredient.item_id);
					for (ft_size_t alt = 0U; alt < group.ingredient.alternative_count
						&& alt < 8U; ++alt)
						parsed.items.push_back(
							group.ingredient.alternative_item_ids[alt]);
					recipe.groups.push_back(parsed);
				}
				if (!recipe.groups.empty())
					_recipes.push_back(recipe);
			}
		}
		if (result == FT_ERR_SUCCESS)
			this->apply_shapes();
	}
	catch (const std::bad_alloc &)
	{
		result = FT_ERR_NO_MEMORY;
	}
	(void)empty.destroy();
	_initialized = result == FT_ERR_SUCCESS;
	return (result);
}

void CraftingGrid::apply_shapes()
{
	for (const Shape &shape : minecraft_shapes())
	{
		for (Recipe &recipe : _recipes)
		{
			if (recipe.recipe_id != shape.recipe_id)
				continue ;
			std::vector<std::string> rows;
			std::vector<std::pair<char, int>> keys;
			bool ok = true;

			for (int row = 0; row < 3 && shape.rows[row] != nullptr; ++row)
				rows.push_back(shape.rows[row]);
			for (const ShapeKey &key : shape.keys)
			{
				if (key.key == 0)
					continue ;
				int found = -1;
				for (std::size_t group = 0; group < recipe.groups.size(); ++group)
					if (group_has(recipe.groups[group].items, key.item))
						found = static_cast<int>(group);
				int32_t cells = 0;
				for (const std::string &row : rows)
					cells += static_cast<int32_t>(std::count(row.begin(),
						row.end(), key.key));
				if (found < 0 || recipe.groups[static_cast<std::size_t>(found)]
						.required != cells)
					ok = false;
				keys.push_back(std::make_pair(key.key, found));
			}
			if (!ok || keys.size() != recipe.groups.size())
			{
				char text[96];
				std::snprintf(text, sizeof(text),
					"recipe %u: the shape does not use its ingredients",
					recipe.recipe_id);
				_problems.push_back(text);
				continue ;
			}
			recipe.shape = rows;
			recipe.key_groups = keys;
		}
	}
}

bool CraftingGrid::shaped_match(const Recipe &recipe, const int32_t *cells,
	int width, int height)
{
	const int shape_height = static_cast<int>(recipe.shape.size());
	const int shape_width = static_cast<int>(recipe.shape[0].size());

	if (shape_width != width || shape_height != height)
		return (false);
	for (int mirror = 0; mirror < 2; ++mirror)
	{
		bool ok = true;
		for (int row = 0; row < height && ok; ++row)
			for (int column = 0; column < width && ok; ++column)
			{
				const int source = mirror ? width - 1 - column : column;
				const char key = recipe.shape[static_cast<std::size_t>(row)]
					[static_cast<std::size_t>(source)];
				const int32_t item = cells[row * width + column];

				if (key == ' ')
				{
					ok = item <= 0;
					continue ;
				}
				int group = -1;
				for (const auto &pair : recipe.key_groups)
					if (pair.first == key)
						group = pair.second;
				ok = group >= 0 && item > 0 && group_has(
					recipe.groups[static_cast<std::size_t>(group)].items, item);
			}
		if (ok)
			return (true);
	}
	return (false);
}

bool CraftingGrid::shapeless_match(const Recipe &recipe,
	const std::vector<int32_t> &items)
{
	std::vector<int32_t> left(recipe.groups.size());
	int32_t needed = 0;

	for (std::size_t group = 0; group < recipe.groups.size(); ++group)
	{
		left[group] = recipe.groups[group].required;
		needed += left[group];
	}
	if (needed != static_cast<int32_t>(items.size()))
		return (false);
	/* Each item fills a group that takes it; the groups of one recipe do
	 * not share items, so the first fit is the only fit. */
	for (const int32_t item : items)
	{
		bool placed = false;
		for (std::size_t group = 0; group < recipe.groups.size() && !placed; ++group)
			if (left[group] > 0 && group_has(recipe.groups[group].items, item))
			{
				left[group] -= 1;
				placed = true;
			}
		if (!placed)
			return (false);
	}
	return (true);
}

bool CraftingGrid::match(const int32_t cells[9], int width, Match *match_out) const
{
	int top = 3;
	int bottom = -1;
	int left = 3;
	int right = -1;
	std::vector<int32_t> items;

	if (!_initialized || match_out == nullptr || (width != 2 && width != 3))
		return (false);
	for (int row = 0; row < width; ++row)
		for (int column = 0; column < width; ++column)
		{
			const int32_t item = cells[row * 3 + column];
			if (item <= 0)
				continue ;
			items.push_back(item);
			top = std::min(top, row);
			bottom = std::max(bottom, row);
			left = std::min(left, column);
			right = std::max(right, column);
		}
	if (items.empty())
		return (false);
	const int trimmed_width = right - left + 1;
	const int trimmed_height = bottom - top + 1;
	int32_t trimmed[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
	for (int row = 0; row < trimmed_height; ++row)
		for (int column = 0; column < trimmed_width; ++column)
			trimmed[row * trimmed_width + column] =
				cells[(top + row) * 3 + left + column];
	for (const Recipe &recipe : _recipes)
	{
		/* Workbench recipes need the table's grid. */
		if (recipe.station_id != static_cast<uint32_t>(
				MinecraftRecipeCatalog::HAND_STATION_ID) && width != 3)
			continue ;
		const bool matched = recipe.shape.empty()
			? shapeless_match(recipe, items)
			: shaped_match(recipe, trimmed, trimmed_width, trimmed_height);
		if (!matched)
			continue ;
		match_out->recipe_id = recipe.recipe_id;
		match_out->station_id = recipe.station_id;
		match_out->output_item_id = recipe.output_item_id;
		match_out->output_quantity = recipe.output_quantity;
		return (true);
	}
	return (false);
}
