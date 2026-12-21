#ifndef PLAYER_MOVEMENT_VALIDATOR_HPP
# define PLAYER_MOVEMENT_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Drives the real player controller against generated terrain: fly mode (no
 * gravity, flight along the view, climbing, collisions) and swimming (slow,
 * floating, diving). */
class PlayerMovementValidator : public IValidator
{
  public:
	PlayerMovementValidator();
	PlayerMovementValidator(const PlayerMovementValidator &other);
	~PlayerMovementValidator();
	PlayerMovementValidator &operator=(const PlayerMovementValidator &other);

	virtual int validate() const override;
};

#endif
