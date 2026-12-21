#ifndef CLOUD_VALIDATOR_HPP
# define CLOUD_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The cloud layer is deterministic, covers a sensible share of the sky with
 * gaps, drifts at a constant speed, and its slab geometry has exactly the
 * visible faces and stays inside the build window. */
class CloudValidator : public IValidator
{
  public:
	CloudValidator();
	CloudValidator(const CloudValidator &other);
	~CloudValidator();
	CloudValidator &operator=(const CloudValidator &other);

	virtual int validate() const override;
};

#endif
