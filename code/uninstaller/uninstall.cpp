#include "uninstall.h"
#include "../common/windows/windows.h"
#include "reflex_ext/bootstrap/console_app.h"

REFLEX_BEGIN_INTERNAL(Installer)

UInt32 UninstallFiles(WString & problem, WString & caption)
{
	auto exe = File::CorrectStrokes(System::GetExecutablePath());
	auto folder = WString(File::SplitFilename(exe).a);
	auto id = File::SplitFilename(File::RemoveTrailingStroke(folder)).b;
	problem = exe;
	if (auto error = Platform::CheckUninstallRegistration(exe, id)) return error;
	auto receipt_path = Join(folder, Platform::kReceipt);
	Data::PropertySet receipt;
	problem = receipt_path;
	if (!Platform::ReadReceipt(receipt_path, receipt)) return kInvalidData;
	caption = Join(L"Uninstall ", Data::GetWString(receipt, "product"));
	for (const auto & path : Data::GetWStringArray(receipt, "files"))
	{
		problem = path;
		if (auto error = Platform::RemoveFile(path)) return error;
	}

	if (auto error = Platform::UnregisterUninstall(exe, folder, id, problem)) return error;
	problem = receipt_path;
	return Platform::RemoveFile(receipt_path);
}

REFLEX_END_INTERNAL

void Installer::RemoveProduct(const Data::PropertySet & args, System::FileHandle & out)
{
	bool silent = Bootstrap::CLI::GetBool(args, "silent");
	WString problem;
	WString caption(L"Uninstall");
	if (auto error = UninstallFiles(problem, caption))
	{
		auto message = Join(L"Uninstall could not be completed.\n\n", problem, L"\n", ErrorMessage(error));
		if (Platform::IsLocked(error)) message.Append(L"\n\nClose the application or plug-in host and run the uninstaller again.");
		Bootstrap::CLI::Print(out, message);
		if (!silent) Platform::ShowUninstallResult(caption, message, false);
		Bootstrap::CLI::ThrowError("Uninstall failed");
	}
	const WString message(L"Uninstall complete.");
	Bootstrap::CLI::Print(out, message);
	if (!silent) Platform::ShowUninstallResult(caption, message, true);
}
