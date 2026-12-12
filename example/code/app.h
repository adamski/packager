#pragma once

#include "reflex_ext.h"




//
//declarations

namespace PackagerExample
{
	
	class App;							// Application model. Exposes the main interface, manages core state, and dispatches state change notifications

	
	extern Reflex::Output output;		// Debug output node for this namespace
	
}




//
//PackagerExample App

class PackagerExample::App : public Reflex::Bootstrap::App
{
public:

	static constexpr Reflex::WString::View kFileExt = L"packagerexample";



	//ctr for abstract class

	static Reflex::Unretained <App> Create();



	//put your app interface here



protected:

	using Reflex::Bootstrap::App::App;

};
