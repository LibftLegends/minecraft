#ifndef AUDIO_VALIDATOR_HPP
# define AUDIO_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The audio engine without a device: the mixer plays, loops, pans, glides and
 * limits correctly, distance fades and pans sounds from the listener's point
 * of view, and the system mixes positional sounds as expected. */
class AudioValidator : public IValidator
{
  public:
	AudioValidator();
	AudioValidator(const AudioValidator &other);
	~AudioValidator();
	AudioValidator &operator=(const AudioValidator &other);

	virtual int validate() const override;
};

#endif
