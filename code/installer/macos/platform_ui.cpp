#include "../platform_ui.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Installation Paused",
	L"Review the details below, then select Retry.",
	true,
	L"Your Mac password is needed",
	L"Select Try Again, then enter your Mac login password."
};

bool Installer::Platform::HasPackageResources()
{
	return Resource(kLicense).size;
}
