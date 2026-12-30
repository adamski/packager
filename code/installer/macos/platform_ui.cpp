#include "../platform_ui.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Installation Paused",
	true,
	L"Your Mac password is needed",
	L"Select Try Again, then enter your Mac login password."
};

Reflex::WString::View Installer::Platform::RetryHeadline(Reflex::UInt32)
{
	return L"Review the details below, then select Retry.";
}

bool Installer::Platform::HasPackageResources()
{
	return Resource(kLicense).size;
}
