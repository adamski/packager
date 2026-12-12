#pragma once

#include "../common/package_format.h"

namespace Installer
{
	void Pack(const Reflex::Data::PropertySet & args, Reflex::System::FileHandle & out, bool output_path_only);
}
