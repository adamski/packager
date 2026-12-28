#pragma once

#include <stdint.h>

// A Linux installer is the launcher (code/launcher/linux) followed by
//   wizard    the installer_template executable
//   payload   tar.xz holding one entry per payload file, named by its resource number
//   metadata  PropertySet with the manifest, license and theme
//   InstallerTrailer
// The uninstaller left on the machine has the same layout with an empty payload.
#define INSTALLER_MAGIC "RFXSETUP"

struct InstallerTrailer
{
	uint64_t wizard_offset;
	uint64_t payload_offset;
	uint64_t payload_size;
	uint64_t metadata_size;
	char glibc[16];		// the oldest version the wizard runs on
	char magic[8];
};
