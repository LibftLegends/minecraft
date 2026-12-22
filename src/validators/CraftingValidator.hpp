#ifndef CRAFTING_VALIDATOR_HPP
# define CRAFTING_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The inventory and crafting screen: every item has a player-facing name, the
 * screen's model lists hand and workbench recipes with the right ingredients
 * and craftable state, crafting and equipping through the real transactions
 * change what the model shows, and the scene turns clicks into requests. */
class CraftingValidator : public IValidator
{
  public:
	CraftingValidator();
	CraftingValidator(const CraftingValidator &other);
	~CraftingValidator();
	CraftingValidator &operator=(const CraftingValidator &other);

	virtual int validate() const override;
};

#endif
