#include "package.h"
#include "reflex_ext/bootstrap/console_app.h"

Reflex::UInt8 Reflex::System::OnStart(const ArrayView<CString::View> & cmdline)
{
	const Bootstrap::CLI::TaskDef tasks[] =
	{
		Bootstrap::CLI::MakeTask("build", [](const Data::PropertySet & args, FileHandle & out)
		{
			Installer::Pack(args, out, false);
		}),
		Bootstrap::CLI::MakeTask("get-output-path", [](const Data::PropertySet & args, FileHandle & out)
		{
			Installer::Pack(args, out, true);
		})
	};
	return Bootstrap::CLI::Dispatch(cmdline, tasks, Bootstrap::CLI::kFlagPrintError);
}
