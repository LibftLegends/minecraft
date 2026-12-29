#include "../../src/validators/CraftingValidator.hpp"
#include "../../Libft/Modules/Game/game_character.hpp"
#include "../../Libft/Modules/Game/game_item.hpp"
#include "../../src/app/GameSessionPersistence.hpp"
#include "../../src/entities/WorldItemStore.hpp"
#include "../../src/inventory/InventoryScreenModel.hpp"
#include "../../src/inventory/ItemNames.hpp"
#include "../../src/inventory/MinecraftItemCatalog.hpp"
#include "../../src/menu/InventoryScene.hpp"
#include "../../src/crafting/CraftingGrid.hpp"
#include <map>
#include "../../src/menu/MenuController.hpp"
#include "../../src/transactions/GameTransactionJournal.hpp"
#include "../../src/transactions/WorldEquipmentLoadoutTransaction.hpp"
#include "../../src/transactions/WorldItemCraftTransaction.hpp"
#include <cstdio>
#include <filesystem>
#include <string>
#include <memory>
#include <string>

CraftingValidator::CraftingValidator()
{
}

CraftingValidator::CraftingValidator(const CraftingValidator &other)
	: IValidator(other)
{
	*this = other;
}

CraftingValidator::~CraftingValidator()
{
}

CraftingValidator &CraftingValidator::operator=(const CraftingValidator &other)
{
	(void)other;
	return (*this);
}

namespace
{
	/* The snapshot goes in the system's temporary directory, whatever the
	 * platform calls it. */
	static const char *snapshot_path()
	{
		static const std::string path = (std::filesystem::temp_directory_path()
			/ "ft_vox_crafting_validator.snapshot").string();

		return (path.c_str());
	}

	static int fail(const char *message)
	{
		std::fprintf(stderr, "crafting: %s\n", message);
		return (1);
	}

	struct Fixture
	{
		MinecraftItemCatalog items;
		MinecraftRecipeCatalog recipes;
		game_character character;
		WorldItemStore world_items;
		GameTransactionJournal journal;
		uint64_t next_instance;

		Fixture() : next_instance(7000U)
		{
		}
	};

	struct Writer
	{
		Fixture *fixture;
	};

	static int32_t write_snapshot(void *context) noexcept
	{
		Writer *writer = static_cast<Writer *>(context);

		return (GameSessionPersistence::save_file(snapshot_path(),
			writer->fixture->character, writer->fixture->world_items,
			writer->fixture->recipes, writer->fixture->journal));
	}

	static int32_t setup(Fixture &fixture)
	{
		int32_t result = fixture.items.initialize();

		if (result == FT_ERR_SUCCESS)
			result = fixture.recipes.initialize(fixture.items);
		if (result == FT_ERR_SUCCESS)
			result = fixture.character.initialize();
		if (result == FT_ERR_SUCCESS)
			result = fixture.world_items.initialize();
		if (result == FT_ERR_SUCCESS)
			result = fixture.journal.initialize();
		if (result == FT_ERR_SUCCESS)
		{
			fixture.character.get_inventory().resize(40U);
			result = fixture.character.get_inventory().get_error();
		}
		if (result == FT_ERR_SUCCESS)
			fixture.character.get_inventory().set_weight_limit(1000000);
		return (result);
	}

	static int32_t give(Fixture &fixture, int32_t item_id, int32_t count)
	{
		ft_sharedptr<game_item> item;
		int32_t result = fixture.items.create_item(item_id, count, &item);

		if (result != FT_ERR_SUCCESS)
			return (result);
		bool physical = false;
		if (fixture.items.requires_physical_instance_id(item_id, &physical)
				== FT_ERR_SUCCESS && physical)
			item->set_instance_id(++fixture.next_instance);
		return (fixture.character.get_inventory().add_item(item));
	}

	static int32_t build(Fixture &fixture, bool workbench,
		InventoryScreenModel &model)
	{
		std::vector<game_inventory_item_snapshot> worn;
		const int32_t equipment_slots[] = {EQUIP_HEAD, EQUIP_CHEST,
			EQUIP_WEAPON, EQUIP_LEGS, EQUIP_FEET, EQUIP_OFF_HAND};

		for (int32_t slot : equipment_slots)
		{
			ft_sharedptr<game_item> *equipped
				= fixture.character.get_equipped_item(slot);

			if (equipped == nullptr)
				return (fixture.character.get_error());
			if (*equipped)
			{
				game_inventory_item_snapshot entry = {};

				entry.slot = slot;
				entry.item_id = (*equipped)->get_item_id();
				worn.push_back(entry);
			}
			(void)equipped->destroy();
			delete equipped;
		}
		return (InventoryScreenBuilder::build(fixture.recipes, fixture.items,
			fixture.character.get_inventory(), worn, workbench, 0U, model));
	}

	static const InventoryScreenRecipe *find_recipe(
		const InventoryScreenModel &model, int32_t output_item_id)
	{
		for (const InventoryScreenRecipe &recipe : model.recipes)
		{
			if (recipe.output_item_id == output_item_id)
				return (&recipe);
		}
		return (nullptr);
	}

	static int check_names(const Fixture &fixture)
	{
		for (const MinecraftContentItemRule &rule
			: fixture.items.content_item_rules())
		{
			if (ItemNames::name_for(rule.item_id).compare(0, 5, "Item ") == 0)
				return (fail("a catalogued item has no name"));
		}
		if (ItemNames::name_for(MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
				+ static_cast<int32_t>(VOXEL_GENERATOR_OAK_PLANKS_BLOCK_ID))
			!= "Oak planks")
			return (fail("block item names come from the block registry"));
		if (ItemNames::name_for(MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
				+ static_cast<int32_t>(VOXEL_GENERATOR_DIRT_BLOCK_ID))
			!= "Dirt")
			return (fail("dirt is not named Dirt"));
		if (ItemNames::name_for(MinecraftItemCatalog::BOW_ITEM_ID) != "Bow"
			|| ItemNames::name_for(987654321) != "Item 987654321")
			return (fail("item name fallbacks"));
		return (0);
	}

	static int check_hand_recipes(Fixture &fixture)
	{
		InventoryScreenModel model = {};
		const int32_t log_id = MinecraftItemCatalog::BLOCK_ITEM_ID_BASE
			+ static_cast<int32_t>(VOXEL_GENERATOR_OAK_LOG_BLOCK_ID);
		const InventoryScreenRecipe *planks;

		if (build(fixture, false, model) != FT_ERR_SUCCESS)
			return (fail("build with an empty inventory"));
		if (model.recipes.empty() || !model.items.empty())
			return (fail("an empty inventory still lists the hand recipes"));
		for (const InventoryScreenRecipe &recipe : model.recipes)
		{
			if (recipe.station_id != static_cast<uint32_t>(
					MinecraftRecipeCatalog::HAND_STATION_ID)
				|| recipe.craftable || recipe.ingredients.empty())
				return (fail("empty-handed recipes must be listed, not "
						"craftable, and show their ingredients"));
		}
		planks = find_recipe(model, MinecraftItemCatalog::OAK_PLANKS_ITEM_ID);
		if (planks == nullptr || planks->output_quantity != 4
			|| planks->ingredients.size() != 1U
			|| planks->ingredients[0].required != 1
			|| planks->ingredients[0].available != 0
			|| planks->ingredients[0].name.empty())
			return (fail("the planks recipe lists one missing log"));
		if (give(fixture, log_id, 1) != FT_ERR_SUCCESS
			|| build(fixture, false, model) != FT_ERR_SUCCESS)
			return (fail("add a log"));
		planks = find_recipe(model, MinecraftItemCatalog::OAK_PLANKS_ITEM_ID);
		if (planks == nullptr || !planks->craftable
			|| planks->ingredients[0].available != 1)
			return (fail("one log makes the planks recipe craftable"));
		if (model.items.size() != 1U || model.items[0].item_id != log_id
			|| model.items[0].quantity != 1)
			return (fail("the log shows in the backpack"));
		return (0);
	}

	static int check_craft_through_transaction(Fixture &fixture)
	{
		Writer writer = {&fixture};
		const GameSessionSnapshotWriter snapshot_writer = {&write_snapshot,
			&writer};
		MinecraftCraftActionResult result = {};
		InventoryScreenModel model = {};
		uint64_t request_id = 0U;
		uint64_t inventory_revision = 0U;
		uint64_t catalog_revision = 0U;
		uint64_t book_revision = 0U;
		const InventoryScreenRecipe *planks;

		if (fixture.journal.next_request_id(
				WorldItemCraftTransaction::journal_scope(), &request_id)
				!= FT_ERR_SUCCESS
			|| fixture.character.get_inventory().get_revision(
				&inventory_revision) != FT_ERR_SUCCESS
			|| fixture.recipes.get_catalog_revision(&catalog_revision)
				!= FT_ERR_SUCCESS
			|| fixture.recipes.recipe_book().get_revision(&book_revision)
				!= FT_ERR_SUCCESS)
			return (fail("craft revisions"));
		planks = nullptr;
		if (WorldItemCraftTransaction::execute(snapshot_path(),
				fixture.character, fixture.world_items, fixture.recipes,
				fixture.journal, request_id, 1001U, 1, inventory_revision,
				catalog_revision, book_revision,
				static_cast<uint32_t>(MinecraftRecipeCatalog::HAND_STATION_ID),
				0, 0, 0, 0U, &result, &snapshot_writer) != FT_ERR_SUCCESS)
			return (fail("crafting planks through the transaction"));
		if (build(fixture, false, model) != FT_ERR_SUCCESS)
			return (fail("build after crafting"));
		planks = find_recipe(model, MinecraftItemCatalog::OAK_PLANKS_ITEM_ID);
		if (planks == nullptr || planks->craftable
			|| planks->ingredients[0].available != 0)
			return (fail("the log is gone, so planks are no longer craftable"));
		bool seen_planks = false;
		for (const InventoryScreenItem &item : model.items)
		{
			if (item.item_id == MinecraftItemCatalog::OAK_PLANKS_ITEM_ID)
			{
				seen_planks = item.quantity == 4 && item.block_id
					== VOXEL_GENERATOR_OAK_PLANKS_BLOCK_ID;
			}
		}
		if (!seen_planks)
			return (fail("four planks that can be placed as a block"));
		return (0);
	}

	static int check_workbench(Fixture &fixture)
	{
		InventoryScreenModel hands = {};
		InventoryScreenModel bench = {};
		bool any_bench_recipe = false;

		if (give(fixture, MinecraftItemCatalog::STICKS_ITEM_ID, 4)
				!= FT_ERR_SUCCESS
			|| give(fixture, MinecraftItemCatalog::OAK_PLANKS_ITEM_ID, 8)
				!= FT_ERR_SUCCESS
			|| build(fixture, false, hands) != FT_ERR_SUCCESS
			|| build(fixture, true, bench) != FT_ERR_SUCCESS)
			return (fail("workbench setup"));
		for (const InventoryScreenRecipe &recipe : hands.recipes)
		{
			if (recipe.station_id != static_cast<uint32_t>(
					MinecraftRecipeCatalog::HAND_STATION_ID))
				return (fail("workbench recipes leak into the hand list"));
		}
		for (const InventoryScreenRecipe &recipe : bench.recipes)
		{
			if (recipe.station_id == static_cast<uint32_t>(
					MinecraftRecipeCatalog::WORKBENCH_STATION_ID))
				any_bench_recipe = true;
		}
		if (!any_bench_recipe || bench.recipes.size() <= hands.recipes.size()
			|| !bench.workbench_nearby || hands.workbench_nearby)
			return (fail("a workbench in reach adds its recipes"));
		const InventoryScreenRecipe *pickaxe = find_recipe(bench,
			MinecraftItemCatalog::WOOD_PICKAXE_ITEM_ID);
		if (pickaxe == nullptr || pickaxe->station_id != static_cast<uint32_t>(
				MinecraftRecipeCatalog::WORKBENCH_STATION_ID)
			|| !pickaxe->craftable || pickaxe->ingredients.size() != 2U)
			return (fail("wooden pickaxe is a workbench recipe, craftable "
					"from planks and sticks"));
		if (find_recipe(hands, MinecraftItemCatalog::WOOD_PICKAXE_ITEM_ID)
			!= nullptr)
			return (fail("wooden pickaxe must not be a hand recipe"));
		return (0);
	}

	static int check_equipment(Fixture &fixture)
	{
		Writer writer = {&fixture};
		const GameSessionSnapshotWriter snapshot_writer = {&write_snapshot,
			&writer};
		InventoryScreenModel model = {};
		uint64_t request_id = 0U;
		uint64_t inventory_revision = 0U;
		int32_t bow_slot = -1;

		if (give(fixture, MinecraftItemCatalog::BOW_ITEM_ID, 1)
				!= FT_ERR_SUCCESS
			|| give(fixture, MinecraftItemCatalog::ARROW_ITEM_ID, 16)
				!= FT_ERR_SUCCESS
			|| build(fixture, false, model) != FT_ERR_SUCCESS)
			return (fail("equipment setup"));
		for (const InventoryScreenItem &item : model.items)
		{
			if (item.item_id == MinecraftItemCatalog::BOW_ITEM_ID)
			{
				bow_slot = item.slot;
				if (item.equipment_slot != MINECRAFT_EQUIPMENT_MAIN_HAND)
					return (fail("the bow is held in the main hand"));
			}
			if (item.item_id == MinecraftItemCatalog::ARROW_ITEM_ID
				&& (item.equipment_slot != 0U || item.block_id != 0U))
				return (fail("arrows are neither worn nor placed"));
		}
		if (bow_slot < 0)
			return (fail("the bow is in the backpack"));
		if (fixture.journal.next_request_id(
				WorldEquipmentLoadoutTransaction::journal_scope(),
				&request_id) != FT_ERR_SUCCESS
			|| fixture.character.get_inventory().get_revision(
				&inventory_revision) != FT_ERR_SUCCESS
			|| WorldEquipmentLoadoutTransaction::equip(snapshot_path(),
				fixture.character, fixture.items, fixture.journal, request_id,
				bow_slot, inventory_revision, MINECRAFT_EQUIPMENT_MAIN_HAND,
				&snapshot_writer) != FT_ERR_SUCCESS)
			return (fail("equipping the bow"));
		if (build(fixture, false, model) != FT_ERR_SUCCESS
			|| model.equipment.size() != 1U
			|| model.equipment[0].slot != MINECRAFT_EQUIPMENT_MAIN_HAND
			|| model.equipment[0].item_id != MinecraftItemCatalog::BOW_ITEM_ID)
			return (fail("the bow shows as held"));
		for (const InventoryScreenItem &item : model.items)
		{
			if (item.item_id == MinecraftItemCatalog::BOW_ITEM_ID)
				return (fail("a held bow leaves the backpack"));
		}
		if (fixture.journal.next_request_id(
				WorldEquipmentLoadoutTransaction::journal_scope(),
				&request_id) != FT_ERR_SUCCESS
			|| fixture.character.get_inventory().get_revision(
				&inventory_revision) != FT_ERR_SUCCESS
			|| WorldEquipmentLoadoutTransaction::unequip(snapshot_path(),
				fixture.character, fixture.items, fixture.journal, request_id,
				inventory_revision, MINECRAFT_EQUIPMENT_MAIN_HAND,
				&snapshot_writer) != FT_ERR_SUCCESS)
			return (fail("taking the bow off"));
		if (build(fixture, false, model) != FT_ERR_SUCCESS
			|| !model.equipment.empty())
			return (fail("nothing is held after unequipping"));
		return (0);
	}

	static MenuCanvas::MenuInput click_at(int x, int y)
	{
		MenuCanvas::MenuInput in = {};

		in.mouse_x = x;
		in.mouse_y = y;
		in.mouse_clicked = true;
		return (in);
	}

	static int check_grid(const Fixture &fixture)
	{
		typedef MinecraftItemCatalog Items;
		CraftingGrid grid;
		CraftingGrid::Match match = {};
		const int32_t log = Items::BLOCK_ITEM_ID_BASE
			+ static_cast<int32_t>(VOXEL_GENERATOR_OAK_LOG_BLOCK_ID);
		const int32_t planks = Items::OAK_PLANKS_ITEM_ID;
		const int32_t stick = Items::STICKS_ITEM_ID;

		if (grid.initialize(fixture.recipes) != FT_ERR_SUCCESS)
			return (fail("the crafting grid reads the recipes"));
		for (const std::string &problem : grid.problems())
			std::fprintf(stderr, "crafting: grid shape: %s\n", problem.c_str());
		if (!grid.problems().empty())
			return (fail("every shaped recipe matches its ingredient counts"));
		{
			/* A log anywhere in the grid makes 4 planks. */
			const int32_t cells[9] = {0, 0, 0, 0, log, 0, 0, 0, 0};
			if (!grid.match(cells, 2, &match) || match.output_item_id != planks
				|| match.output_quantity != 4)
				return (fail("one log makes 4 planks"));
		}
		{
			/* Two planks stacked make sticks; side by side they do not. */
			const int32_t up[9] = {0, planks, 0, 0, planks, 0, 0, 0, 0};
			const int32_t side[9] = {planks, planks, 0, 0, 0, 0, 0, 0, 0};
			if (!grid.match(up, 2, &match) || match.output_item_id != stick
				|| match.output_quantity != 4)
				return (fail("two stacked planks make 4 sticks"));
			if (grid.match(side, 2, &match))
				return (fail("planks side by side make nothing"));
		}
		{
			const int32_t square[9] = {planks, planks, 0, planks, planks, 0,
				0, 0, 0};
			if (!grid.match(square, 2, &match)
				|| match.output_item_id != Items::WORKBENCH_ITEM_ID)
				return (fail("four planks in a square make a crafting table"));
		}
		{
			/* A pickaxe needs the crafting table's 3 by 3 grid. */
			const int32_t pickaxe[9] = {planks, planks, planks, 0, stick, 0,
				0, stick, 0};
			const int32_t upside_down[9] = {0, stick, 0, 0, stick, 0, planks,
				planks, planks};
			if (!grid.match(pickaxe, 3, &match)
				|| match.output_item_id != Items::WOOD_PICKAXE_ITEM_ID)
				return (fail("planks over two sticks make a wooden pickaxe"));
			if (grid.match(upside_down, 3, &match))
				return (fail("an upside-down pickaxe makes nothing"));
		}
		{
			const int32_t extra[9] = {0, planks, 0, 0, planks, 0, 0, 0, log};
			if (grid.match(extra, 3, &match))
				return (fail("a stray item spoils the recipe"));
		}
		return (0);
	}

	static int check_scene()
	{
		typedef InventoryScene::Target Target;
		MenuController controller;
		InventoryScene scene;
		InventoryScreenRequest request = {};
		InventoryScreenModel model = {};
		std::map<int32_t, int32_t> counts;
		int x = 0;
		int y = 0;

		counts[MinecraftItemCatalog::OAK_PLANKS_ITEM_ID] = 10;
		model.layout.sync(counts);
		model.crafting_table = false;
		scene.on_enter();
		scene.set_model(model);
		/* Minecraft's slot positions: hotbar under the 3 rows, the grid
		 * to the right of the player. */
		if (!scene.target_position(Target{Target::SLOT, 0}, &x, &y)
			|| y != InventoryScene::Layout::Y + 142 * 3
			|| x != InventoryScene::Layout::X + 8 * 3)
			return (fail("the hotbar sits at Minecraft's position"));
		if (!scene.target_position(Target{Target::GRID, 0}, &x, &y)
			|| x != InventoryScene::Layout::X + 98 * 3)
			return (fail("the 2 by 2 grid sits at Minecraft's position"));
		if (scene.target_position(Target{Target::GRID, 2}, &x, &y))
			return (fail("the inventory grid is only 2 wide"));
		/* Pick up the planks and put them in the grid. */
		(void)scene.target_position(Target{Target::SLOT, 0}, &x, &y);
		scene.update(click_at(x + 4, y + 4), controller);
		if (!scene.take_request(request)
			|| request.kind != InventoryScreenRequest::LAYOUT
			|| request.layout.cursor().count != 10)
			return (fail("clicking a stack picks it up"));
		(void)scene.target_position(Target{Target::GRID, 0}, &x, &y);
		scene.update(click_at(x + 4, y + 4), controller);
		if (!scene.take_request(request)
			|| request.layout.grid(0).count != 10
			|| !request.layout.cursor().empty())
			return (fail("clicking the grid puts the stack down"));
		/* The result slot asks the game to craft. */
		(void)scene.target_position(Target{Target::RESULT, 0}, &x, &y);
		MenuCanvas::MenuInput shift = click_at(x + 4, y + 4);
		shift.shift_down = true;
		scene.update(shift, controller);
		if (!scene.take_request(request)
			|| request.kind != InventoryScreenRequest::CRAFT_RESULT
			|| !request.shift)
			return (fail("shift-clicking the result crafts them all"));
		/* The crafting table: a 3 by 3 grid and no armour. */
		model.crafting_table = true;
		scene.set_model(model);
		if (!scene.target_position(Target{Target::GRID, 8}, &x, &y)
			|| scene.target_position(Target{Target::ARMOR, 0}, &x, &y))
			return (fail("the crafting table has a 3 by 3 grid"));
		MenuCanvas::MenuInput close = {};
		close.key_escape = true;
		scene.update(close, controller);
		if (!scene.wants_close() || !scene.take_request(request)
			|| request.kind != InventoryScreenRequest::CLOSE)
			return (fail("escape closes the screen"));
		scene.clear_close();
		close = MenuCanvas::MenuInput();
		close.key_inventory = true;
		scene.update(close, controller);
		if (!scene.wants_close())
			return (fail("the inventory key closes the screen"));
		scene.clear_close();
		MenuCanvas canvas;
		canvas.clear(0U);
		scene.render(canvas);
		const int probe_x = InventoryScene::Layout::X + 5;
		const int probe_y = InventoryScene::Layout::Y + 100;
		if (canvas.pixels()[probe_y * canvas.width() + probe_x] == 0U)
			return (fail("the screen paints its panel"));
		return (0);
	}
}

int CraftingValidator::validate() const
{
	std::unique_ptr<Fixture> fixture(new (std::nothrow) Fixture());
	int status;

	if (!fixture)
		return (fail("out of memory"));
	if (setup(*fixture) != FT_ERR_SUCCESS)
		return (fail("fixture setup"));
	status = check_names(*fixture);
	if (status == 0)
		status = check_hand_recipes(*fixture);
	if (status == 0)
		status = check_craft_through_transaction(*fixture);
	if (status == 0)
		status = check_workbench(*fixture);
	if (status == 0)
		status = check_equipment(*fixture);
	if (status == 0)
		status = check_grid(*fixture);
	if (status == 0)
		status = check_scene();
	std::remove(snapshot_path());
	if (status == 0)
		std::printf("crafting: names, recipes, craft, equip and screen ok\n");
	return (status);
}
