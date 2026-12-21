#ifndef PLANT_VALIDATOR_HPP
# define PLANT_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Plants grow: saplings become different trees of their own species given
 * soil, light and room, wither without soil, grass spreads and is smothered,
 * leaves drop saplings, and it all works in the real world too. */
class PlantValidator : public IValidator
{
  public:
	PlantValidator();
	PlantValidator(const PlantValidator &other);
	~PlantValidator();
	PlantValidator &operator=(const PlantValidator &other);

	virtual int validate() const override;
};

#endif
