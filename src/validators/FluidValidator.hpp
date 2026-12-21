#ifndef FLUID_VALIDATOR_HPP
# define FLUID_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Water and lava flow: spreading and thinning, falling, drying up, new
 * sources between two sources, obsidian and cobblestone where water meets
 * lava, washed-away plants, solid walls, unloaded edges and independence from
 * update order, on a synthetic grid; then the same on the real world through
 * its edit path, without using up the saved override list. */
class FluidValidator : public IValidator
{
  public:
	FluidValidator();
	FluidValidator(const FluidValidator &other);
	~FluidValidator();
	FluidValidator &operator=(const FluidValidator &other);

	virtual int validate() const override;
};

#endif
