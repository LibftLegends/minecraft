#ifndef SKY_VALIDATOR_HPP
# define SKY_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The sky model: the sun crosses the sky once a day, night and day differ,
 * colours stay valid, the cycle is periodic, and the camera basis used to
 * rebuild view directions in the sky shader is orthonormal and points where
 * the camera looks. */
class SkyValidator : public IValidator
{
  public:
	SkyValidator();
	SkyValidator(const SkyValidator &other);
	~SkyValidator();
	SkyValidator &operator=(const SkyValidator &other);

	virtual int validate() const override;
};

#endif
