#ifndef ANIMATION_VALIDATOR_HPP
# define ANIMATION_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The character models move: every kind stands on its feet at a sensible
 * size, limbs swing while walking in a repeating cycle, attacks differ from
 * idling, the dead lie down, and positions stay precise far from the origin.
 * Also covers the first-person arm. */
class AnimationValidator : public IValidator
{
  public:
	AnimationValidator();
	AnimationValidator(const AnimationValidator &other);
	~AnimationValidator();
	AnimationValidator &operator=(const AnimationValidator &other);

	virtual int validate() const override;
};

#endif
