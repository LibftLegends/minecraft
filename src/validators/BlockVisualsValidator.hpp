#ifndef BLOCK_VISUALS_VALIDATOR_HPP
# define BLOCK_VISUALS_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Every block can be drawn: its tile exists inside the atlas, only plants,
 * glass and ladders are cut out, the GPU block table covers all ids and
 * marks exactly the water, and plants and flowing water mesh the way the
 * renderer expects. */
class BlockVisualsValidator : public IValidator
{
  public:
	BlockVisualsValidator();
	BlockVisualsValidator(const BlockVisualsValidator &other);
	~BlockVisualsValidator();
	BlockVisualsValidator &operator=(const BlockVisualsValidator &other);

	virtual int validate() const override;
};

#endif
