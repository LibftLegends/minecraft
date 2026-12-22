#ifndef BOW_VALIDATOR_HPP
# define BOW_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The bow: the pull and release rules, the power of the pull in the launch
 * transaction, arrows flying, hitting mobs, blocks and the player, skeletons
 * shooting, the arrow's and the held bow's models, and the new sounds. */
class BowValidator : public IValidator
{
  public:
	BowValidator();
	BowValidator(const BowValidator &other);
	~BowValidator();
	BowValidator &operator=(const BowValidator &other);

	virtual int validate() const override;
};

#endif
