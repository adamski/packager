#include "../platform_ui.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Installation Paused",
	L"Review the details below, then select Retry.",
	true
};

bool Installer::Platform::HasPackageResources()
{
	return Resource(kLicense).size;
}
