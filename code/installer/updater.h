#pragma once

#include "../common/install.h"

namespace Installer
{
	// Lets a build of the wizard offer a newer installer than itself. Where to look is the product's business, so its
	// build supplies the source file, in the UPDATER_SOURCE variable. updater_none.cpp never finds one.
	class Updater : public Object
	{
	public:
		enum Phase : UInt8 { kNone, kAvailable, kDownloading, kReady, kFailed };

		struct Status
		{
			Phase phase = kNone;
			WString version;
			UInt percent = 0;
		};

		// Starts looking, in the background, for something newer than this version.
		[[nodiscard]] static Unretained<Updater> Create(WString::View version);

		virtual Status GetStatus() = 0;
		virtual void Download() = 0;

		// Starts the downloaded installer. The wizard quits when it does.
		virtual bool Open() = 0;
	};
}
