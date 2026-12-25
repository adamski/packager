#include "updater.h"

REFLEX_BEGIN_INTERNAL(Installer)

class NoUpdater final : public Updater
{
	Status GetStatus() override { return {}; }
	void Download() override {}
	bool Open() override { return false; }
};

REFLEX_END_INTERNAL

Reflex::Unretained<Installer::Updater> Installer::Updater::Create(WString::View)
{
	return New<NoUpdater>();
}
