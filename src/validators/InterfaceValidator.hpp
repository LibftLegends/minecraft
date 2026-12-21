#ifndef INTERFACE_VALIDATOR_HPP
# define INTERFACE_VALIDATOR_HPP

# include "../../src/validators/IValidator.hpp"

/* The on-screen statistics: triangle and cube counts come out right for known
 * block arrangements, and the overlay shows the new counters inside its
 * buffer. */
class InterfaceValidator : public IValidator
{
  public:
	InterfaceValidator();
	InterfaceValidator(const InterfaceValidator &other);
	~InterfaceValidator();
	InterfaceValidator &operator=(const InterfaceValidator &other);

	virtual int validate() const override;
};

#endif
