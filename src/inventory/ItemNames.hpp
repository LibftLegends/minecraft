#ifndef ITEM_NAMES_HPP
# define ITEM_NAMES_HPP

# include <cstddef>
# include <cstdint>
# include <string>

/* Player-facing names for every item the catalogue knows: the tools, food and
 * materials from a table, the block items from the block registry. */
class ItemNames
{
  public:
	/* Always returns text; unknown ids come back as "Item <id>". */
	static std::string name_for(int32_t item_id);
	/* "Oak planks" from "voxel:oak_planks". Empty when the block is unknown. */
	static std::string block_display_name(uint32_t block_id);
	/* Name of an ingredient group: the shared name of a tagged family
	 * ("Planks", "Logs") or the first alternative's own name. */
	static std::string group_name(const int32_t *item_ids, size_t count);

  private:
	ItemNames();
	ItemNames(const ItemNames &other);
	~ItemNames();
	ItemNames &operator=(const ItemNames &other);
};

#endif
