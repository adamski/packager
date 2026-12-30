#pragma once

#include "../common/install.h"

namespace Installer::Platform
{
	struct WizardPresentation
	{
		WString::View retry_title;
		bool show_failure_path;
		WString::View approval_title;
		WString::View approval_headline;
	};

	extern const WizardPresentation kWizardPresentation;

	// What to do about an error that CanRetryInstall accepts.
	WString::View RetryHeadline(UInt32 error);

	bool HasPackageResources();
}
