#include "../platform_ui.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"File in Use",
	true
};

Reflex::WString::View Installer::Platform::RetryHeadline(Reflex::UInt32)
{
	return L"Close the application and all plug-in hosts before trying again";
}

bool Installer::Platform::HasPackageResources()
{
	return Resource(kLicense).size && Resource(kUninstaller).size;
}
