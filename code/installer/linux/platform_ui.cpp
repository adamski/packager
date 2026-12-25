#include "../platform_ui.h"
#include "../../common/linux/linux.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Could Not Write a File",
	L"Free some disk space or check the folder's permissions, then try again",
	true
};

bool Installer::Platform::HasPackageResources()
{
	Linux::Trailer trailer;
	return Linux::ReadTrailer(Linux::PackagePath(), trailer) && trailer.payload_size;
}
