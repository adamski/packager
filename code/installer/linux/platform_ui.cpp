#include "../platform_ui.h"
#include "../../common/linux/linux.h"

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Setup Paused",
	L"Check the folder's permissions and the free disk space, then select Retry.",
	true
};

bool Installer::Platform::HasPackageResources()
{
	InstallerTrailer trailer;
	return Linux::ReadTrailer(Linux::PackagePath(), trailer) && trailer.payload_size;
}
