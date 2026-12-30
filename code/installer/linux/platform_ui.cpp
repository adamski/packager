#include "../platform_ui.h"
#include "../../common/linux/linux.h"

#include <cerrno>

const Installer::Platform::WizardPresentation Installer::Platform::kWizardPresentation =
{
	L"Could Not Write a File",
	true
};

Reflex::WString::View Installer::Platform::RetryHeadline(UInt32 error)
{
	switch (error)
	{
	case ENOSPC: return L"The disk is full. Free some space, then try again";
	case EDQUOT: return L"Your disk quota is used up. Free some space, then try again";
	case EROFS: return L"The disk is read-only. Make it writable, then try again";
	}
	return L"Permission denied. Check who owns the folder, then try again";
}

bool Installer::Platform::HasPackageResources()
{
	Linux::Trailer trailer;
	return Linux::ReadTrailer(Linux::PackagePath(), trailer) && trailer.payload_size;
}
