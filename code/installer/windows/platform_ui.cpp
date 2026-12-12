#include "../platform_ui.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"File in Use",
	L"Close the application and all plug-in hosts before trying again",
	false
};

bool Installer::Platform::HasPackageResources()
{
	return Resource(kLicense).size && Resource(kUninstaller).size;
}
