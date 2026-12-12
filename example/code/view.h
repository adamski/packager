#pragma once

#include "app.h"




//
//declarations

namespace PackagerExample
{
	
	class View;			// Main view. Root user interface container that responds to model notifications
}




//
//PackagerExample View

class PackagerExample::View : public Reflex::Bootstrap::View
{
public:

	static Reflex::Unretained <View> Create(App & app);



protected:

	using Reflex::Bootstrap::View::View;

};
