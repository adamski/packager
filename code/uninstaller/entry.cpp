#include "uninstall.h"
#include "reflex_ext/bootstrap/console_app.h"

Reflex::UInt8 Reflex::System::OnStart(const ArrayView<CString::View> & cmdline)
{
	const Bootstrap::CLI::TaskDef tasks[] = { Bootstrap::CLI::MakeTask("uninstall", &Installer::RemoveProduct) };
	return Bootstrap::CLI::Dispatch(cmdline, tasks, Bootstrap::CLI::kFlagPrintError);
}
