#ifndef VILLAGE_VALIDATOR_HPP
# define VILLAGE_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Villages and their people: where villages are and that they never overlap,
 * what each chunk builds (on flat, wet and steep land, and the same every
 * time), that the real world generator puts them in the world, that villagers
 * appear, wander and stay home, and the trades, the trade screen and the
 * villager model and sounds. */
class VillageValidator : public IValidator
{
  public:
	VillageValidator();
	VillageValidator(const VillageValidator &other);
	~VillageValidator();
	VillageValidator &operator=(const VillageValidator &other);

	virtual int validate() const override;
};

#endif
