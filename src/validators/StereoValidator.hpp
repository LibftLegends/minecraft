#ifndef STEREO_VALIDATOR_HPP
# define STEREO_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* Hearing with two ears: the far ear hears a sound later and duller, sounds
 * behind you are quieter and duller, air takes the highs from distant sounds,
 * and rock in the way muffles them. Checked on the maths, on the mixer's two
 * channels, through the audio system, and with blocks in a real world. */
class StereoValidator : public IValidator
{
  public:
	StereoValidator();
	StereoValidator(const StereoValidator &other);
	~StereoValidator();
	StereoValidator &operator=(const StereoValidator &other);

	virtual int validate() const override;
};

#endif
