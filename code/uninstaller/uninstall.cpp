#include "uninstall.h"
#include "../common/windows/windows.h"
#include "reflex_ext/bootstrap/console_app.h"

REFLEX_BEGIN_INTERNAL(Installer)

UInt32 UninstallFiles(void * pipe, WString & problem, WString & caption)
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
	auto actions = Data::GetPropertySetArray(receipt, "custom");
	for (UInt i = actions.size; i; --i)
	{
		auto & action = actions[i - 1];
		if (auto error = Platform::RunScript(pipe, folder, action, "uninstall", Data::GetWStringArray(action, "environment"), problem);
			error && error != Platform::kRestartRequired && Data::GetBool(action, "required", true)) return error;
	}
	for (const auto & path : Data::GetWStringArray(receipt, "files"))
	{
		problem = path;
		if (auto error = Platform::RemoveFile(path)) return error;
	}
	// Deepest first. A folder that still has something in it stays.
	Array<WString> folders = Data::GetWStringArray(receipt, "folders");
	Sort(folders, [](const WString & a, const WString & b) { return a.GetSize() > b.GetSize(); });
	for (const auto & path : folders) Platform::RemoveEmptyFolder(path);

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
	auto channel = GetUTF8String(args, "setup-worker");
	auto error = Platform::UninstallWithElevation(channel, UninstallFiles, problem, caption);
	if (channel) return;
	if (error)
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
