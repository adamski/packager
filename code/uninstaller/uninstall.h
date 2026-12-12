#pragma once

#include "../common/package_format.h"

namespace Installer
{
	void RemoveProduct(const Data::PropertySet & args, System::FileHandle & out);
}

namespace Installer::Platform
{
	void ShowUninstallResult(const WString & caption, const WString & message, bool success);
}
