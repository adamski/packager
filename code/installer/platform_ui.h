#pragma once

#include "../common/install.h"

namespace Installer::Platform
{
	struct WizardPresentation
	{
		WString::View retry_title;
		WString::View retry_headline;
		bool show_failure_path;
	};

	extern const WizardPresentation kWizardPresentation;

	bool HasPackageResources();
}
