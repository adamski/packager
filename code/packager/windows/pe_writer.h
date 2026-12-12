#pragma once

#include "../../common/package_format.h"

namespace Installer
{
	using AddPackageResource = Reflex::Function<void(Reflex::UInt16, Reflex::Data::Archive::View)>;

	void EmbedWindowsPackage(const Reflex::WString & staging, Reflex::Data::Archive::View icon,
		const Reflex::Function<void(const AddPackageResource &)> & write);
}
