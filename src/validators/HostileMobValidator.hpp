#ifndef HOSTILE_MOB_VALIDATOR_HPP
# define HOSTILE_MOB_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"
# include "../../src/entities/HostileMobSimulation.hpp"
# include "../ft_vox.hpp"

/* Monsters spawn near the player, chase when the player gets close, attack,
 * and are left behind when the player moves away. Runs the real simulation
 * against generated terrain and checks each behaviour. */
class HostileMobValidator : public IValidator
{
  private:
	struct Arena;
	static int run_arena_tests();

  public:
	HostileMobValidator();
	HostileMobValidator(const HostileMobValidator &other);
	~HostileMobValidator();
	HostileMobValidator &operator=(const HostileMobValidator &other);

	virtual int validate() const override;
};

#endif
